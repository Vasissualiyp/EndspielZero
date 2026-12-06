// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/session.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <sstream>

#include "app/captured.hpp"
#include "audio/audio.hpp"
#include "io/fen.hpp"
#include "io/game_file.hpp"
#include "io/notation.hpp"
#include "view/adjacent.hpp"
#include "view/board_boot.hpp"
#include "view/cell_distances.hpp"

namespace cb::app {
namespace {

/// Shortest signed difference between two angles, so a shot offset that wraps from just
/// under pi to just over it does not spin the camera the long way round.
float wrapAngle(float a) noexcept {
  constexpr float kPi = 3.14159265358979f;
  constexpr float kTwoPi = 2.0f * kPi;
  while (a > kPi) a -= kTwoPi;
  while (a < -kPi) a += kTwoPi;
  return a;
}

/// Half-extent of a cell's pick box. Slightly over half a cell, so neighbouring boxes
/// overlap and there is no dead strip on a divider line: the nearer cell wins, which puts
/// the switch at the middle of the line. (It was 0.45, leaving a 0.1 gap where nothing
/// was picked, and the hover flickered off between two squares.)
const view::Vec3 kPickHalfExtent{0.505f, 0.505f, 0.06f};

}  // namespace

ResultText resultText(EndReason reason, GameResult result, std::size_t plies) {
  ResultText text;
  switch (reason) {
    case EndReason::None:
      break;
    case EndReason::Checkmate:
      text.title = "CHECKMATE";
      break;
    case EndReason::Stalemate:
      text.title = "STALEMATE";
      break;
    case EndReason::DrawClock:
    case EndReason::Repetition:
    case EndReason::Agreement:
      text.title = "DRAW";
      break;
    case EndReason::NoLegalMoves:
      text.title = "NO LEGAL MOVES";
      break;
    case EndReason::RuleDeclared:
      text.title = "RULE";
      break;
    case EndReason::Resignation:
      text.title = "RESIGNATION";
      break;
  }
  text.subtitle = result == GameResult::WhiteWins   ? "WHITE WINS"
                  : result == GameResult::BlackWins ? "BLACK WINS"
                                                    : "DRAWN";
  const auto moves = (plies + 1) / 2;
  text.detail = "in " + std::to_string(moves) + (moves == 1 ? " move" : " moves");
  if (reason == EndReason::DrawClock || reason == EndReason::Repetition ||
      reason == EndReason::Agreement || reason == EndReason::RuleDeclared ||
      reason == EndReason::NoLegalMoves)
    text.detail += " · " + std::string(toString(reason));
  return text;
}

bool Session::canReview() const {
  if (watching_ || game_->plyCount() == 0 || game_->isTemporal()) return false;
  const ReplayCache key{presentationEpoch_, game_->currentHash(), game_->plyCount(),
                        false};
  if (replayCache_.epoch != key.epoch || replayCache_.hash != key.hash ||
      replayCache_.ply != key.ply) {
    replayCache_ = key;
    replayCache_.ok = replayable(*game_);
  }
  return replayCache_.ok;
}

std::optional<std::pair<CellId, CellId>> Session::shownLastMove() const {
  const std::size_t ply = reviewPly_.value_or(game_->plyCount());
  if (ply == 0 || ply > game_->plyCount()) return std::nullopt;
  const Move& m = game_->moveHistory()[ply - 1];
  return std::make_pair(m.from, m.to);
}

Result<void> Session::reviewTo(std::size_t ply, bool animate) {
  if (!canReview())
    return fail(ErrorCode::ValidationError, "this game cannot be reviewed");
  if (ply > game_->plyCount()) {
    return fail(ErrorCode::ValidationError,
                "ply " + std::to_string(ply) + " is past the end of the game");
  }
  auto next = positionAtPly(*game_, ply);
  if (!next) return fail(ErrorCode::Internal, "the history cannot be replayed");
  // One step forward plays the move on the board; anything else is a cut.
  const bool forward = animate && reviewPly_ && ply == *reviewPly_ + 1 && reviewPos_;
  view::MovePath path;
  bool animating = false;
  if (forward && animSeconds_ > 0.0f) {
    const Move& m = game_->moveHistory()[*reviewPly_];
    const Piece mover = reviewPos_->at(m.from);
    if (!mover.empty()) {
      path = view::tracePath(*variant_, *reviewPos_, mover.type,
                             orientationOf(*variant_, mover), m);
      animating = true;
    }
  }
  if (!reviewPly_) resultCollapsed_ = true;  // the panel gives way to the RESULT tab
  reviewPly_ = ply;
  reviewPos_ = std::move(next);
  selected_ = kInvalidCell;
  pending_ = PendingPromotion{};
  pendingMove_ = PendingMove{};
  if (animating) {
    beginAnimation(path);
  } else {
    anim_.clear();
    lastRoute_.clear();
    tiledLanding_ = view::CopyHighlight{};
    pathValid_ = false;
  }
  message_ =
      "review: ply " + std::to_string(ply) + " of " + std::to_string(game_->plyCount());
  refreshSnapshot();
  return {};
}

void Session::endReview() {
  if (!reviewPly_) return;
  reviewPly_.reset();
  reviewPos_.reset();
  anim_.clear();
  lastRoute_.clear();
  tiledLanding_ = view::CopyHighlight{};
  pathValid_ = false;
  message_ = "review ended";
  refreshSnapshot();
}

bool Session::showResult() noexcept {
  if (game_->result() == GameResult::InProgress) return false;
  resultRequested_ = true;
  resultCollapsed_ = false;
  return true;
}

Result<Action> parseAction(const VariantSpec& v, std::string_view line) {
  std::istringstream in{std::string(line)};
  std::string verb;
  in >> verb;
  Action a;
  if (verb.empty() || verb[0] == '#') return a;  // blank or comment

  if (verb == "click") {
    std::string where;
    in >> where;
    auto cell = parseCell(v.dims, where);
    if (!cell.has_value()) return fail(cell.error().code, cell.error().message);
    a.kind = ActionKind::ClickCell;
    a.cell = *cell;
    return a;
  }
  if (verb == "hover") {
    std::string where;
    in >> where;
    a.kind = ActionKind::Hover;
    if (where == "off") return a;
    auto cell = parseCell(v.dims, where);
    if (!cell.has_value()) return fail(cell.error().code, cell.error().message);
    a.cell = *cell;
    // `hover <cell> [ctrl] [copy <u> <v>]`: the optional copy is the tiled view's board
    // under the pointer, as its step from the central one (M22.5).
    std::string mod;
    while (in >> mod) {
      if (mod == "ctrl") {
        a.ctrl = true;
      } else if (mod == "copy") {
        int u = 0, w = 0;
        if (!(in >> u >> w) || u < -3 || u > 3 || w < -3 || w > 3) {
          return fail(ErrorCode::ParseError, "hover: copy needs two steps, -3 to 3");
        }
        a.copyU = static_cast<std::int8_t>(u);
        a.copyV = static_cast<std::int8_t>(w);
      } else {
        return fail(ErrorCode::ParseError, "hover: unexpected '" + mod + "'");
      }
    }
    return a;
  }
  if (verb == "undo") {
    a.kind = ActionKind::Undo;
    return a;
  }
  if (verb == "engine") {
    a.kind = ActionKind::EngineMove;
    return a;
  }
  if (verb == "review") {
    // review | review <ply> | review next | review prev | review off
    std::string arg;
    in >> arg;
    if (arg.empty()) {
      a.kind = ActionKind::ReviewStart;
    } else if (arg == "off") {
      a.kind = ActionKind::ReviewEnd;
    } else if (arg == "next" || arg == "prev") {
      a.kind = ActionKind::ReviewStep;
      a.dx = arg == "next" ? 1.0f : -1.0f;
    } else {
      a.kind = ActionKind::ReviewJump;
      a.text = arg;
    }
    return a;
  }
  if (verb == "reset") {
    a.kind = ActionKind::Reset;
    return a;
  }
  if (verb == "confirm") {
    a.kind = ActionKind::Confirm;
    return a;
  }
  if (verb == "cancel") {
    a.kind = ActionKind::Cancel;
    return a;
  }
  if (verb == "resign") {
    a.kind = ActionKind::Resign;
    return a;
  }
  if (verb == "draw") {
    a.kind = ActionKind::AgreeDraw;
    return a;
  }
  if (verb == "orbit") {
    a.kind = ActionKind::Orbit;
    in >> a.dx >> a.dy;
    return a;
  }
  if (verb == "pan") {
    a.kind = ActionKind::Pan;
    in >> a.dx >> a.dy;
    return a;
  }
  if (verb == "zoom") {
    a.kind = ActionKind::Zoom;
    in >> a.dx;
    return a;
  }
  if (verb == "axes") {
    a.kind = ActionKind::SetScreenAxes;
    in >> a.text;
    std::string mode;
    if (in >> mode && mode == "vertical") a.gridVertical = true;
    return a;
  }
  if (verb == "promote") {
    a.kind = ActionKind::SetPromotion;
    in >> a.text;
    return a;
  }
  return fail(ErrorCode::ParseError, "unknown action '" + verb + "'");
}

Result<std::unique_ptr<Session>> Session::create(VariantSpec variant) {
  if (!variant.finalized()) {
    return fail(ErrorCode::Internal, "a session needs a finalized variant");
  }
  static std::atomic<std::uint64_t> nextId{1};
  auto s = std::unique_ptr<Session>(new Session());
  s->id_ = nextId.fetch_add(1);
  s->variant_ = std::make_unique<VariantSpec>(std::move(variant));
  s->game_ = std::make_unique<Game>(*s->variant_);
  s->chosenCfg_ = view::ViewConfig::forBoard(s->variant_->dims);
  s->initialCfg_ = s->chosenCfg_;
  if (auto ok = s->chosenCfg_.validate(s->variant_->dims); !ok.has_value()) {
    return fail(ok.error().code, ok.error().message);
  }
  s->refreshView();
  s->refreshSnapshot();
  return s;
}

bool Session::atInitialView() const noexcept {
  const auto same = [](const auto& a, const auto& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
      if (a[i] != b[i]) return false;
    return true;
  };
  return flat_ == initialFlat_ && same(chosenCfg_.screenAxes, initialCfg_.screenAxes) &&
         same(chosenCfg_.gridAxes, initialCfg_.gridAxes) &&
         chosenCfg_.gridVertical == initialCfg_.gridVertical &&
         chosenCfg_.gridGap == initialCfg_.gridGap &&
         chosenCfg_.depthSpacing == initialCfg_.depthSpacing;
}

view::ViewConfig Session::effectiveViewConfig() const {
  view::ViewConfig cfg = chosenCfg_;
  if (!flat_) return cfg;
  // A depth axis is invisible from straight above: the layers would sit exactly on top
  // of one another and only the top board would show. Demote any third screen axis to a
  // grid axis so the boards spread across the screen instead, and never stack them.
  if (cfg.screenAxes.size() > 2) {
    SmallVec<std::uint8_t, 3> screen;
    SmallVec<std::uint8_t, kMaxDims> grid;
    for (std::size_t i = 0; i < cfg.screenAxes.size(); ++i) {
      if (i < 2) {
        screen.push(cfg.screenAxes[i]);
      } else {
        grid.push(cfg.screenAxes[i]);
      }
    }
    for (std::uint8_t a : cfg.gridAxes) grid.push(a);
    cfg.screenAxes = screen;
    cfg.gridAxes = grid;
  }
  cfg.gridVertical = false;
  return cfg;
}

bool Session::boardVisible(CellId c) const {
  return game_ == nullptr || game_->boardVisible(c);
}

std::vector<view::TimelineLink> Session::timelineLinks() const {
  std::vector<view::TimelineLink> out;
  if (game_ == nullptr) return out;
  const temporal::Multiverse* m = game_->multiverse();
  if (m == nullptr) return out;
  for (const temporal::Timeline& t : m->timelines().timelines()) {
    if (t.parentTurn < 0) continue;  // the original timeline came from nowhere
    out.push_back(view::TimelineLink{t.parentLine, t.id, t.parentTurn});
  }
  return out;
}

void Session::refreshView() {
  viewCfg_ = effectiveViewConfig();
  placements_ = view::layout(variant_->dims, viewCfg_);
  // A temporal variant's lattice is mostly space the multiverse has not filled yet:
  // show only the boards that exist, so the game opens on one board, not a grid of
  // empty ones.
  placements_.erase(
      std::remove_if(placements_.begin(), placements_.end(),
                     [&](const view::Placement& p) { return !boardVisible(p.cell); }),
      placements_.end());
  seams_ = view::SeamMap::build(*variant_, viewCfg_, theme_);
  bridges_ = bridgesOn_ ? view::lightBridges(*variant_, viewCfg_, placements_, theme_)
                        : std::vector<view::LightBridge>{};
  // Framed for the shape of the area the board is drawn into, which the interface
  // narrows with its rails - not for the whole window.
  camera_ = framedCamera(view::boundsOf(placements_), 1.4f);
  applyViewMode();
}

void Session::setLightBridges(bool on) {
  if (on == bridgesOn_) return;
  bridgesOn_ = on;
  bridges_ = on ? view::lightBridges(*variant_, viewCfg_, placements_, theme_)
                : std::vector<view::LightBridge>{};
}

void Session::attachBridge(const view::MovePath& path) {
  if (bridges_.empty() || !anim_.active()) return;
  const auto at = [&](CellId c) -> const view::Placement* {
    for (const auto& p : placements_)
      if (p.cell == c) return &p;
    return nullptr;
  };
  const std::size_t drawn = std::min<std::size_t>(viewCfg_.screenAxes.size(), 2);
  for (const view::PathStep& step : path.steps) {
    if (step.kind != view::StepKind::Portal) continue;
    bool onScreen = false;
    for (std::size_t i = 0; i < drawn; ++i)
      onScreen = onScreen || viewCfg_.screenAxes[i] == step.faceAxis;
    if (onScreen) continue;
    const auto* a = at(step.from);
    const auto* b = at(step.to);
    const auto* start = at(path.from);
    const auto* end = at(path.to);
    if (!a || !b || !start || !end) return;
    const auto on = [](const view::Placement& p, std::uint32_t slice,
                       const view::Vec3& e) {
      return p.slice == slice && std::abs(p.z - e.z) < 1e-3f;
    };
    for (const auto& br : bridges_) {
      view::BridgeRide ride;
      if (on(*a, br.sliceA, br.a) && on(*b, br.sliceB, br.b)) {
        ride.a = br.a;
        ride.b = br.b;
      } else if (on(*a, br.sliceB, br.b) && on(*b, br.sliceA, br.a)) {
        ride.a = br.b;
        ride.b = br.a;
      } else {
        continue;
      }
      ride.control = br.control;
      ride.start = {start->x, start->y, start->z};
      ride.end = {end->x, end->y, end->z};
      anim_.setBridge(ride);
      return;
    }
  }
}

void Session::beginAnimation(const view::MovePath& path) {
  lastRoute_.clear();
  tiledLanding_ = view::CopyHighlight{};
  // M26.3: with the copies drawn and arrived, a move is walked through the tiled plane -
  // one continuous slide into the copy it lands in, with no portal and no cut. Its own
  // route is what the camera follows too, so the two agree by construction.
  if (adjacent_.on && adjacent_.amount >= 1.0f) {
    const auto copies =
        view::fitAdjacent(view::adjacentCopies(*variant_, viewCfg_, view::kAdjacentRings),
                          2 * placements_.size());
    if (!copies.empty()) {
      const view::TiledPath tiled =
          view::tiledPath(*variant_, viewCfg_, copies, placements_, path);
      if (!tiled.route.empty()) {
        anim_.start(viewCfg_, tiled.route, seams_, theme_, tiled.path, animSeconds_,
                    &tiled.route);
        // The board's own route still names the light bridge a temporal move rides.
        attachBridge(path);
        lastPath_ = tiled.path;
        lastRoute_ = tiled.route;
        tiledLanding_ = view::CopyHighlight{tiled.stepU, tiled.stepV, path.to};
        pathValid_ = true;
        return;
      }
    }
  }
  anim_.start(viewCfg_, placements_, seams_, theme_, path, animSeconds_);
  attachBridge(path);
  lastPath_ = path;
  pathValid_ = true;
}

void Session::refreshTemporalView() {
  if (game_ == nullptr || !game_->isTemporal()) return;
  const float yaw = camera_.yaw;
  const float pitch = camera_.pitch;
  const float distance = camera_.distance;
  refreshView();
  // Center on the board(s) to answer on, so the newly created board the player must move
  // on is in view rather than off to the side. The zoom is the player's: a new board must
  // not pull the camera back, or every turn reads as a zoom-out.
  float cx = 0.0f;
  float cy = 0.0f;
  float cz = 0.0f;
  int n = 0;
  for (const view::Placement& p : placements_) {
    if (game_->cellInPresent(p.cell)) {
      cx += p.x;
      cy += p.y;
      cz += p.z;
      ++n;
    }
  }
  if (n > 0)
    camera_.target = view::Vec3{cx / static_cast<float>(n), cy / static_cast<float>(n),
                                cz / static_cast<float>(n)};
  if (!flat_) {
    camera_.yaw = yaw;
    camera_.pitch = pitch;
  }
  camera_.distance = distance;
}

void Session::setTheme(const view::Theme& t) {
  theme_ = t;
  // The seam colours come out of the palette, so they are rebuilt with it.
  seams_ = view::SeamMap::build(*variant_, viewCfg_, theme_);
  if (bridgesOn_) bridges_ = view::lightBridges(*variant_, viewCfg_, placements_, theme_);
}

void Session::setFlatView(bool flat) {
  if (flat == flat_) return;
  flat_ = flat;
  // The layout itself changes: flat mode moves a depth axis out of the way, so the
  // board has to be re-laid and re-framed, not merely re-aimed.
  refreshView();
}

bool Session::feedHotSeat(char key) {
  if (!hotSeatEnabled_ || game_ == nullptr) return false;
  const bool cancel = key == HotSeat::whiteCancel() || key == HotSeat::blackCancel();
  if (!cancel && !HotSeat::ownerOf(key).has_value()) return false;

  const std::optional<CellId> square =
      hotSeatKeys_.feed(key, variant_->dims, game_->position().sideToMove());
  if (square.has_value()) {
    Action a;
    a.kind = ActionKind::ClickCell;
    a.cell = *square;
    (void)apply(a);
  }
  return true;
}

void Session::applyViewMode() {
  camera_.orthographic = flat_;
  if (flat_) {
    // Straight down. The camera's own up-vector fallback handles the degenerate basis,
    // so this needs no nudge off the pole to avoid a singularity.
    camera_.pitch = 1.5707963f;
    camera_.yaw = 0.0f;
  } else {
    // Coming back from a flat view the pitch is still at the pole; pull it into the
    // solid range so the board is read from above rather than edge-on or underneath.
    camera_.pitch = std::clamp(camera_.pitch, 0.05f, 1.5207963f);
  }
}

view::OrbitCamera Session::camera() const noexcept {
  // M26.3 while a move runs through the tiled plane, the camera plans its shot from that
  // same plane - the widest scene is still the board's own, so the settled pose and the
  // player's framing are unchanged.
  if (!lastRoute_.empty())
    return cameraOver(lastRoute_, view::boundsOf(placements_), viewCfg_);
  return cameraOver(placements_, view::boundsOf(placements_), viewCfg_);
}

view::OrbitCamera Session::playerCamera() const noexcept {
  view::OrbitCamera out = camera_;
  out.distance *= 1.0f + 0.18f * pullBack_;
  return out;
}

view::OrbitCamera Session::cameraOver(const std::vector<view::Placement>& placements,
                                      const view::Bounds& scene,
                                      const view::ViewConfig& cfg) const noexcept {
  view::OrbitCamera out = camera_;
  out.distance *= 1.0f + 0.18f * pullBack_;
  if (!shotInFlight()) return out;

  // The move camera is a time-varying contribution to this one accessor, so the board,
  // the picking ray and every label drawn over it agree by construction - which is why it
  // is folded in here rather than kept as a second camera elsewhere.
  //
  // The shot is applied as an **offset in its own frame**: the pose it would use with
  // following off is subtracted first, so the player's own orbit, pan and zoom survive
  // and the move camera only leads them. A player who turned the board keeps that turn.
  //
  // `placements`/`scene`/`cfg` are parameters so the geometry view can ask for the same
  // blend against its own surface placements (M17.16); the flat board passes the
  // session's own layout, so this is the one definition either way.
  view::CameraPolicy off = cameraPolicy_;
  off.follow = view::FollowMode::Off;
  const view::CameraPose settled =
      view::moveCamera(lastPath_, placements, cfg, scene, off, 1.0f);
  const view::CameraPose shot = view::moveCamera(lastPath_, placements, cfg, scene,
                                                 cameraPolicy_, anim_.progress());
  const float k = followStrength_ * view::shotEnvelope(anim_.progress());
  out.target = out.target + (shot.target - settled.target) * k;
  out.yaw = out.yaw + wrapAngle(shot.yaw - settled.yaw) * k;
  out.pitch = std::clamp(out.pitch + (shot.pitch - settled.pitch) * k, 0.10f, 1.53f);
  out.distance = std::max(1.0f, out.distance + (shot.distance - settled.distance) * k);
  return out;
}

bool Session::advanceAnimation(float dt) {
  anim_.advance(dt);
  if (!anim_.active()) {
    pathValid_ = false;
    lastRoute_.clear();
    tiledLanding_ = view::CopyHighlight{};
  }
  return anim_.active();
}

void Session::setCameraMode(std::string_view mode) noexcept {
  if (mode == "piece") {
    cameraPolicy_.follow = view::FollowMode::Piece;
  } else if (mode == "route") {
    cameraPolicy_.follow = view::FollowMode::Route;
  } else {
    cameraPolicy_.follow = view::FollowMode::Off;  // the default, and the pre-M11 look
  }
}

bool Session::shotInFlight() const noexcept {
  return pathValid_ && anim_.active() && cameraPolicy_.follow != view::FollowMode::Off &&
         followStrength_ > 0.0f;
}

void Session::setBoardAspect(float aspect) {
  if (aspect <= 0.0f || std::abs(aspect - boardAspect_) < 0.01f) return;
  boardAspect_ = aspect;
  const view::Vec3 keptTarget = camera_.target;
  const float keptDistance = camera_.distance;
  const float keptYaw = camera_.yaw;
  const float keptPitch = camera_.pitch;
  camera_ = framedCamera(view::boundsOf(placements_), 1.4f);
  // A resize re-frames, but whatever the player had turned, panned or zoomed to is
  // theirs to keep. A temporal board has just been centered on the present board, so it
  // keeps that target even on the first framing.
  if (framedOnce_ || (game_ != nullptr && game_->isTemporal())) {
    camera_.target = keptTarget;
    camera_.distance = keptDistance;
    camera_.yaw = keptYaw;
    camera_.pitch = keptPitch;
  }
  framedOnce_ = true;
  applyViewMode();
}

bool Session::setFramingArea(float widthFraction, float heightFraction) {
  const float w = std::clamp(widthFraction, .01f, 1.0f);
  const float h = std::clamp(heightFraction, .01f, 1.0f);
  if (std::abs(w - stageWidth_) < .001f && std::abs(h - stageHeight_) < .001f)
    return false;
  stageWidth_ = w;
  stageHeight_ = h;
  return true;
}

view::OrbitCamera Session::framedCamera(const view::Bounds& b, float headroom) const {
  auto cam =
      view::OrbitCamera::frame(b, boardAspect_ * stageWidth_ / stageHeight_, headroom);
  const float old = cam.distance;
  cam.distance /= stageHeight_;
  cam.farZ += cam.distance - old;
  return cam;
}

void Session::frameOn(const view::Bounds& b, float headroom) {
  const float yaw = camera_.yaw;
  const float pitch = camera_.pitch;
  camera_ = framedCamera(b, headroom);
  camera_.yaw = yaw;
  camera_.pitch = pitch;
  framedOnce_ = true;
  applyViewMode();
}

void Session::easeFrameOn(const view::Bounds& b, float headroom, float k) {
  const view::OrbitCamera want = framedCamera(b, headroom);
  const float t = std::clamp(k, 0.0f, 1.0f);
  // Only the frame moves toward the box; the angle, roll and field of view stay the
  // player's, exactly as `frameOn` promises.
  camera_.target = camera_.target + (want.target - camera_.target) * t;
  camera_.distance = camera_.distance + (want.distance - camera_.distance) * t;
  framedOnce_ = true;
  applyViewMode();
}

view::OrbitCamera Session::framedPoints(const view::Vec3& target,
                                        const std::vector<view::Vec3>& points) const {
  auto cam = view::OrbitCamera::framePoints(camera_, target, points,
                                            boardAspect_ * stageWidth_ / stageHeight_);
  const float old = cam.distance;
  cam.distance /= stageHeight_;
  cam.farZ += cam.distance - old;
  return cam;
}

void Session::frameOnPoints(const view::Vec3& target,
                            const std::vector<view::Vec3>& points) {
  camera_ = framedPoints(target, points);
  framedOnce_ = true;
  applyViewMode();
}

void Session::easeFrameOnPoints(const view::Vec3& target,
                                const std::vector<view::Vec3>& points, float k) {
  const view::OrbitCamera want = framedPoints(target, points);
  const float t = std::clamp(k, 0.0f, 1.0f);
  camera_.target = camera_.target + (want.target - camera_.target) * t;
  camera_.distance = camera_.distance + (want.distance - camera_.distance) * t;
  framedOnce_ = true;
  applyViewMode();
}

const Move* Session::findMove(CellId from, CellId to) const {
  const Move* best = nullptr;
  for (const Move& m : game_->legalMoves()) {
    if (m.from != from || m.to != to) continue;
    if (best == nullptr) {
      best = &m;
      continue;
    }
    // Several moves can share from/to: the promotion choices. Prefer the piece the user
    // asked for, and otherwise the last one declared, which is the strongest by
    // convention in every variant that ships here.
    if (!promotionPreference_.empty() && m.promoteTo != kNoPiece &&
        variant_->pieces[m.promoteTo].name == promotionPreference_) {
      best = &m;
    } else if (promotionPreference_.empty() && m.promoteTo > best->promoteTo) {
      best = &m;
    }
  }
  return best;
}

std::vector<PieceTypeId> Session::promotionChoicesFor(CellId from, CellId to) const {
  std::vector<PieceTypeId> out;
  for (const Move& m : game_->legalMoves()) {
    if (m.from != from || m.to != to || m.promoteTo == kNoPiece) continue;
    if (std::find(out.begin(), out.end(), m.promoteTo) == out.end())
      out.push_back(m.promoteTo);
  }
  return out;
}

Result<void> Session::playChecked(const Move& m) {
  const Move chosen = m;  // play() invalidates the legal-move cache the move points into
  // The route is traced against the position the piece set off from, before the move is
  // applied: occupancy decides which way round a glued board the piece actually went,
  // and after play() the blocker it avoided and the mover itself are both gone.
  const Piece mover = game_->position().at(chosen.from);
  view::MovePath path;
  const bool animating = animSeconds_ > 0.0f && !mover.empty();
  if (animating) {
    // The piece's orientation, not its colour: a pawn a seam has turned round walks the
    // other colour's forward directions (Piece::flipped), and so does its route.
    path = view::tracePath(*variant_, game_->position(), mover.type,
                           orientationOf(*variant_, mover), chosen);
  }
  if (auto ok = game_->play(chosen); !ok.has_value()) {
    return fail(ok.error().code, ok.error().message);
  }
  // One sound for the move that landed - a capture is a sharper, lower version of it -
  // and a second, distinct one the moment the new side to move is in check (M18.5). The
  // whole call is a no-op when no sink is installed, which is every capture and every
  // test: playing a sound must never require a device.
  audio::play(chosen.isCapture() ? audio::Sound::Capture : audio::Sound::Move);
  if (game_->inCheck()) audio::play(audio::Sound::Check);
  if (animating) {
    beginAnimation(path);
  } else {
    anim_.clear();
    lastRoute_.clear();
    tiledLanding_ = view::CopyHighlight{};
    pathValid_ = false;
  }
  message_ = moveText(*variant_, chosen);
  selected_ = kInvalidCell;
  pending_ = PendingPromotion{};
  refreshSnapshot();
  refreshTemporalView();
  return {};
}

Result<void> Session::choosePromotion(PieceTypeId piece) {
  if (!pending_.active) return fail(ErrorCode::Internal, "no promotion is pending");
  for (const Move& m : game_->legalMoves()) {
    if (m.from == pending_.from && m.to == pending_.to && m.promoteTo == piece) {
      return playChecked(m);
    }
  }
  return fail(ErrorCode::ValidationError, "that is not one of the promotion choices");
}

void Session::cancelPromotion() {
  pending_ = PendingPromotion{};
  selected_ = kInvalidCell;
  message_ = "promotion cancelled";
  refreshSnapshot();
}

Result<void> Session::confirmMove() {
  if (!pendingMove_.active) {
    return fail(ErrorCode::Internal, "no move is waiting for confirmation");
  }
  const CellId from = pendingMove_.from;
  const CellId to = pendingMove_.to;
  pendingMove_ = PendingMove{};
  const Move* m = findMove(from, to);
  if (m == nullptr) {
    message_ = "that move is no longer legal";
    selected_ = kInvalidCell;
    refreshSnapshot();
    return fail(ErrorCode::ValidationError, "that move is no longer legal");
  }
  return playChecked(*m);
}

void Session::cancelMove() {
  if (!pendingMove_.active) return;
  pendingMove_ = PendingMove{};
  message_ = "cancelled";
  refreshSnapshot();
}

void Session::refreshSnapshot() {
  // A piece that arrives on the square under the pointer (the player's own move, the
  // computer's, an undo) is not hover-tinted until the pointer leaves the square and
  // comes back: the tint would otherwise sit on the piece that just landed.
  Piece before{};
  if (hoverCell_ < snapshot_.cellCount()) before = snapshot_.at(hoverCell_);
  if (reviewPly_ && (!canReview() || *reviewPly_ > game_->plyCount())) {
    reviewPly_.reset();  // the history it browsed has gone (a load, a watch)
    reviewPos_.reset();
  }
  snapshot_ = view::PositionView::capture(reviewPos_ ? *reviewPos_ : game_->position());
  if (hoverCell_ < snapshot_.cellCount()) {
    const Piece after = snapshot_.at(hoverCell_);
    if (!after.empty() &&
        (after.type != before.type || after.colorOf() != before.colorOf())) {
      suppressedHover_ = hoverCell_;
    }
  }
  snapshot_.setSelected(selected_);

  std::vector<CellId> targets;
  if (selected_ != kInvalidCell && !reviewPly_) {
    for (const Move& m : game_->legalMoves()) {
      if (m.from == selected_ && tutorAllows(m.from, m.to)) targets.push_back(m.to);
    }
    std::sort(targets.begin(), targets.end());
    targets.erase(std::unique(targets.begin(), targets.end()), targets.end());
  }
  snapshot_.setHighlighted(std::move(targets));
  refreshHints();
  trackEvents();
  refreshCopyHighlights();
}

bool Session::tutorAllows(CellId from, CellId to) const {
  if (!tutorFocus_ || tutorFocus_->advisory || tutorFocus_->from != from) return true;
  const auto& t = tutorFocus_->targets;
  return std::find(t.begin(), t.end(), to) != t.end();
}

void Session::refreshCopyHighlights() {
  copyHighlights_.clear();
  snapshot_.setPathCells({});
  if (game_ == nullptr || reviewPly_ || selected_ == kInvalidCell) return;
  // Only copies that are actually drawn and arrived carry a mark: a ghost in flight is
  // not a target, the same rule picking uses (M22.5).
  if (!adjacent_.on || adjacent_.amount < 1.0f) return;
  const auto copies =
      view::fitAdjacent(view::adjacentCopies(*variant_, viewCfg_, view::kAdjacentRings),
                        2 * placements_.size());
  if (copies.empty()) return;
  std::vector<CellId> centralPath;
  for (const Move& m : game_->legalMoves()) {
    if (m.from != selected_ || !tutorAllows(m.from, m.to)) continue;
    const Piece mover = game_->position().at(m.from);
    if (mover.empty()) continue;
    // The route is traced against the position before the move, exactly as the animation
    // traces it, so the mark and the flight cannot disagree about which way round a glued
    // board the piece goes.
    const view::MovePath path = view::tracePath(*variant_, game_->position(), mover.type,
                                                orientationOf(*variant_, mover), m);
    if (path.unexplained || path.steps.empty()) continue;
    const view::TiledPath tiled =
        view::tiledPath(*variant_, viewCfg_, copies, placements_, path);
    // M26.3 recorded only the final copy/target. M26.7b keeps every step: intermediate
    // cells use the lighter path cue and the target keeps its legal-target/capture cue.
    for (const view::CopyHighlight& cue : tiled.cues) {
      if (cue.stepU == 0 && cue.stepV == 0 && !cue.target)
        centralPath.push_back(cue.source);
      const auto duplicate =
          std::find_if(copyHighlights_.begin(), copyHighlights_.end(),
                       [&](const view::CopyHighlight& old) {
                         return old.stepU == cue.stepU && old.stepV == cue.stepV &&
                                old.source == cue.source && old.target == cue.target;
                       });
      if (duplicate == copyHighlights_.end()) copyHighlights_.push_back(cue);
    }
  }
  std::sort(centralPath.begin(), centralPath.end());
  centralPath.erase(std::unique(centralPath.begin(), centralPath.end()),
                    centralPath.end());
  snapshot_.setPathCells(std::move(centralPath));
}

void Session::setAdjacent(const AdjacentView& a) noexcept {
  // The marks live on the copies, so they come and go with them: switched off, or back to
  // mid-arrival, there is nowhere to draw them (M26.3).
  const bool was = adjacent_.on && adjacent_.amount >= 1.0f;
  adjacent_ = a;
  const bool now = adjacent_.on && adjacent_.amount >= 1.0f;
  if (was != now) refreshCopyHighlights();
}

void Session::trackEvents() {
  if (!eventsPrimed_) endDecided_ = false;  // a (re)load is a baseline, not an event
  const std::size_t ply = game_->plyCount();
  const bool moved = eventsPrimed_ && ply > lastPly_;
  const bool changed = !eventsPrimed_ || ply != lastPly_ || endEventDirty_;
  lastPly_ = ply;
  const Color side = game_->position().sideToMove();
  if (eventsPrimed_ && side != lastSide_) ++turnSerial_;
  lastSide_ = side;
  if (moved) ++moveSerial_;
  if (capturePly_ && ply < *capturePly_) capturePly_.reset();
  if (moved && !game_->moveHistory().empty() && game_->moveHistory().back().isCapture()) {
    ++captureSerial_;
    capturePly_ = ply;
  }
  if (!changed) return;
  endEventDirty_ = false;
  // A move that gives check; undo, a load and a stay-in-check never do.
  if (moved && game_->inCheck()) {
    const CellId king = game_->position().findRoyal(game_->position().sideToMove());
    if (king != kInvalidCell) {
      checkEvent_ = king;
      ++checkSerial_;
    }
  }
  const GameResult r = game_->result();
  const bool decided = r != GameResult::InProgress;
  if (!decided) {
    resultRequested_ = false;
    resultCollapsed_ = false;
  }
  if (decided && !endDecided_ && eventsPrimed_) {
    view::EndFx fx;
    if (r == GameResult::Draw) {
      fx.kind = view::EndKind::Draw;
      fx.origin = game_->position().findRoyal(game_->position().sideToMove());
      fx.loser = game_->position().sideToMove();
    } else {
      fx.loser = r == GameResult::WhiteWins ? Color::Black : Color::White;
      fx.origin = game_->position().findRoyal(fx.loser);
      fx.mated = game_->endReason() == EndReason::Checkmate && fx.origin != kInvalidCell;
      if (fx.origin == kInvalidCell) {
        // No royal: the loser's last-moved piece that still stands.
        const auto& moves = game_->moveHistory();
        for (auto it = moves.rbegin(); it != moves.rend() && fx.origin == kInvalidCell;
             ++it) {
          const Piece p = snapshot_.at(it->to);
          if (!p.empty() && p.colorOf() == fx.loser) fx.origin = it->to;
        }
        if (fx.origin == kInvalidCell) {
          for (CellId c = 0; c < snapshot_.cellCount(); ++c) {
            const Piece p = snapshot_.at(c);
            if (!p.empty() && p.colorOf() == fx.loser) {
              fx.origin = c;
              break;
            }
          }
        }
      }
    }
    if (fx.origin == kInvalidCell && snapshot_.cellCount() > 0) fx.origin = 0;
    endEvent_ = fx;
    ++endSerial_;
  } else if (!decided && endDecided_) {
    endEvent_.reset();
    ++powerUpSerial_;
  }
  endDecided_ = decided;
  eventsPrimed_ = true;
}

const std::vector<int>& Session::distancesFrom(CellId origin) const {
  for (const auto& e : distanceCache_) {
    if (e.first == origin) return e.second;
  }
  if (distanceCache_.size() >= 4) distanceCache_.erase(distanceCache_.begin());
  const CellId src[] = {origin};
  distanceCache_.emplace_back(origin, view::cellDistances(*variant_, src));
  return distanceCache_.back().second;
}

bool Session::cancelSelection() {
  if (boardLocked()) return false;
  if (pending_.active) {
    cancelPromotion();
    return true;
  }
  if (pendingMove_.active) {
    cancelMove();
    return true;
  }
  if (selected_ == kInvalidCell) return false;
  selected_ = kInvalidCell;
  refreshSnapshot();
  return true;
}

void Session::setHintOptions(const HintOptions& o) {
  if (o.ctrlPeek == hints_.ctrlPeek && o.attackHints == hints_.attackHints) return;
  hints_ = o;
  refreshHints();
}

void Session::setHover(CellId cell, bool ctrl, std::int8_t copyU, std::int8_t copyV) {
  if (cell == kInvalidCell) copyU = copyV = 0;
  if (cell == hoverCell_ && ctrl == hoverCtrl_ && copyU == hoverCopyU_ &&
      copyV == hoverCopyV_) {
    return;
  }
  hoverCell_ = cell;
  hoverCtrl_ = ctrl;
  hoverCopyU_ = copyU;
  hoverCopyV_ = copyV;
  if (cell != suppressedHover_) suppressedHover_ = kInvalidCell;
  refreshHints();
}

void Session::refreshHints() {
  snapshot_.setPeekMoves({});
  if (tutorFocus_ && tutorFocus_->advisory && !reviewPly_) {
    // An advisory hint marks the piece and the cell it suggests, and nothing else.
    std::vector<CellId> marks{tutorFocus_->from};
    marks.insert(marks.end(), tutorFocus_->targets.begin(), tutorFocus_->targets.end());
    snapshot_.setPeekMoves(std::move(marks));
  } else if (tutorFocus_ && !tutorFocus_->board.empty() && !reviewPly_) {
    snapshot_.setPeekMoves(tutorFocus_->board);
  }
  snapshot_.setHint({}, {}, {}, {});
  snapshot_.setHover(kInvalidCell);
  const CellId cell = hoverCell_;
  if (cell >= variant_->dims.cellCount()) return;
  if (shotInFlight() || watching_ || reviewPly_ || cell == suppressedHover_) return;
  // The hovered square is always marked, whatever the options say.
  snapshot_.setHover(cell);
  // The attack, defence and peek hints are Ctrl-only.
  if (!hoverCtrl_ || game_->isTemporal() || game_->result() != GameResult::InProgress ||
      pending_.active || pendingMove_.active) {
    return;
  }
  const Position& pos = game_->position();
  const MoveGen& gen = game_->moveGen();
  const auto distinct = [](std::vector<CellId> v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
  };
  const auto fold = [&](const std::vector<MoveGen::Attacker>& as,
                        std::vector<CellId>& from, std::vector<CellId>& path) {
    for (const auto& a : as) {
      from.push_back(a.from);
      path.insert(path.end(), a.path.begin(), a.path.end());
    }
    from = distinct(std::move(from));
    path = distinct(std::move(path));
  };

  const auto highlighted = snapshot_.highlighted();
  const bool isTarget =
      std::find(highlighted.begin(), highlighted.end(), cell) != highlighted.end();
  std::vector<CellId> af, ap, df, dp;
  if (hints_.attackHints && isTarget && selected_ != kInvalidCell) {
    // A legal destination: judged on the position after the move.
    const Move* m = findMove(selected_, cell);
    if (m == nullptr) return;
    const Color mover = pos.sideToMove();
    Game after = *game_;
    if (!after.play(*m).has_value()) return;
    fold(after.moveGen().attackers(after.position(), cell, opponent(mover)), af, ap);
    fold(after.moveGen().attackers(after.position(), cell, mover), df, dp);
  } else if (!pos.at(cell).empty()) {
    // Ctrl over a piece: its moves (either side's), and who attacks and who defends it.
    if (hints_.ctrlPeek) {
      std::vector<CellId> to;
      if (pos.at(cell).colorOf() == pos.sideToMove()) {
        for (const Move& m : game_->legalMoves()) {
          if (m.from == cell) to.push_back(m.to);
        }
      } else {
        MoveList l(variant_->moveUpperBound());
        gen.movesFrom(pos, cell, l);
        for (const Move& m : l) to.push_back(m.to);
      }
      snapshot_.setPeekMoves(distinct(std::move(to)));
    }
    if (!hints_.attackHints) return;
    // The piece's own square: the other side's attackers, and its own side's defenders
    // (the probe lifts the piece itself off its square, so it never defends itself).
    const Color own = pos.at(cell).colorOf();
    fold(gen.attackers(pos, cell, opponent(own)), af, ap);
    fold(gen.attackers(pos, cell, own), df, dp);
  } else if (hints_.attackHints) {
    // An empty square: who attacks it, and who could recapture there.
    fold(gen.attackers(pos, cell, opponent(pos.sideToMove())), af, ap);
    fold(gen.attackers(pos, cell, pos.sideToMove()), df, dp);
  } else {
    return;
  }
  snapshot_.setHint(std::move(af), std::move(ap), std::move(df), std::move(dp));
}

Result<void> Session::apply(const Action& a) {
  // While the engine plays a game for a watcher (M12.8), the board is not the player's:
  // the actions that would move, select, undo or end the game are refused outright. The
  // view controls - orbit, pan, zoom, axes, promotion preference - still pass through, so
  // a watcher can look around the board while it plays.
  if (watching_) {
    switch (a.kind) {
      case ActionKind::ClickCell:
      case ActionKind::Undo:
      case ActionKind::Reset:
      case ActionKind::Resign:
      case ActionKind::AgreeDraw:
      case ActionKind::Confirm:
      case ActionKind::Cancel:
      case ActionKind::EngineMove:
        return {};
      default:
        break;
    }
  }
  // The computer's turn: its pieces are not the player's to move. Undo is still the
  // player's - it takes back to the player's own last turn (below).
  if ((engineToMove() || tutorLock_) &&
      (a.kind == ActionKind::ClickCell || a.kind == ActionKind::Confirm)) {
    return {};
  }
  // From the past nothing can be played: review is a read-only view of the history. A
  // rematch is the one way out besides leaving review itself.
  if (reviewPly_) {
    switch (a.kind) {
      case ActionKind::ClickCell:
      case ActionKind::Undo:
      case ActionKind::Resign:
      case ActionKind::AgreeDraw:
      case ActionKind::Confirm:
      case ActionKind::EngineMove:
        return {};
      case ActionKind::Reset:
        reviewPly_.reset();
        reviewPos_.reset();
        break;
      default:
        break;
    }
  }
  switch (a.kind) {
    case ActionKind::None:
      return {};

    case ActionKind::ReviewStart:
    case ActionKind::ReviewJump: {
      std::size_t ply = game_->plyCount();
      if (!a.text.empty()) {
        std::size_t used = 0;
        try {
          ply = static_cast<std::size_t>(std::stoul(a.text, &used));
        } catch (...) {
          used = 0;
        }
        if (used != a.text.size())
          return fail(ErrorCode::ParseError, "'" + a.text + "' is not a ply number");
      }
      return reviewTo(ply, false);
    }
    case ActionKind::ReviewEnd:
      endReview();
      return {};
    case ActionKind::ReviewStep: {
      if (!reviewPly_) return {};
      const long target = static_cast<long>(*reviewPly_) + (a.dx < 0 ? -1 : 1);
      const long clamped = std::clamp(target, 0L, static_cast<long>(game_->plyCount()));
      if (static_cast<std::size_t>(clamped) == *reviewPly_) return {};
      return reviewTo(static_cast<std::size_t>(clamped), true);
    }

    case ActionKind::Hover:
      setHover(a.cell, a.ctrl, a.copyU, a.copyV);
      return {};

    case ActionKind::ClickCell: {
      if (a.cell >= variant_->dims.cellCount()) {
        return fail(ErrorCode::OutOfRange, "clicked cell is off the board");
      }
      // While a promotion is pending the board is frozen: the player has already
      // committed to the move and owes only the choice of piece.
      if (pending_.active || pendingMove_.active) return {};
      const Piece piece = game_->position().at(a.cell);
      const bool ownPiece =
          !piece.empty() && piece.colorOf() == game_->position().sideToMove();

      if (selected_ != kInvalidCell) {
        // The tutor's focused piece moves only to what it lights (M31.2).
        if (tutorFocus_ && tutorFocus_->from == selected_ &&
            !tutorAllows(selected_, a.cell)) {
          selected_ = kInvalidCell;
          message_ = "deselected";
          refreshSnapshot();
          return {};
        }
        if (const Move* m = findMove(selected_, a.cell); m != nullptr) {
          auto choices = promotionChoicesFor(selected_, a.cell);
          if (choices.size() > 1 && promotionPreference_.empty()) {
            // More than one thing the pawn could become and no standing preference:
            // ask, rather than picking for the player.
            pending_ = PendingPromotion{true, selected_, a.cell, std::move(choices)};
            message_ = "choose a piece";
            refreshSnapshot();
            return {};
          }
          if (confirmMoves_) {
            pendingMove_ = PendingMove{true, selected_, a.cell};
            message_ = "confirm the move?";
            refreshSnapshot();
            return {};
          }
          return playChecked(*m);
        }
        if (a.cell == selected_) {
          selected_ = kInvalidCell;
          message_ = "deselected";
          refreshSnapshot();
          return {};
        }
      }

      if (ownPiece) {
        selected_ = a.cell;
        message_ = "selected " + cellName(variant_->dims, a.cell);
      } else {
        selected_ = kInvalidCell;
        // Clicking an empty cell or an enemy piece with nothing selected is an ordinary
        // part of using a board, not an error.
        message_ = piece.empty() ? "" : "that piece is not yours to move";
      }
      refreshSnapshot();
      return {};
    }

    case ActionKind::Resign:
      game_->resign(game_->position().sideToMove());
      endEventDirty_ = true;
      selected_ = kInvalidCell;
      message_ = "resigned";
      refreshSnapshot();
      return {};

    case ActionKind::AgreeDraw:
      game_->agreeDraw();
      endEventDirty_ = true;
      selected_ = kInvalidCell;
      message_ = "a draw was agreed";
      refreshSnapshot();
      return {};

    case ActionKind::Confirm:
      return confirmMove();

    case ActionKind::Cancel:
      cancelMove();
      return {};

    case ActionKind::EngineMove: {
      // Synchronous, for scripts and captures: the same search the opponent runs, for
      // whichever side is to move.
      stopEngine();
      if (game_->result() != GameResult::InProgress) return {};
      if (!engineEval_) engineEval_ = std::make_unique<ai::Evaluator>(*variant_);
      const ai::SearchResult r = ai::chooseMove(*game_, *engineEval_, engineOptions_);
      if (!r.found) return {};
      return playChecked(r.best);
    }

    case ActionKind::Undo:
      pending_ = PendingPromotion{};
      pendingMove_ = PendingMove{};
      stopEngine();
      if (game_->plyCount() <= undoFloor_ || !game_->undo()) {
        message_ = "nothing to undo";
        return {};
      }
      // Against the computer, undo goes back to the player's own turn: taking back only
      // the computer's reply would just have it play the same reply again.
      while (engineSide_ && game_->position().sideToMove() == *engineSide_ &&
             game_->plyCount() > undoFloor_ && game_->undo()) {
      }
      selected_ = kInvalidCell;
      message_ = "undone";
      refreshSnapshot();
      refreshTemporalView();
      return {};

    case ActionKind::Reset:
      stopEngine();
      game_->reset();
      ++presentationEpoch_;
      ++bootSerial_;
      capturePly_.reset();
      // The board boots instead of powering up: the end is forgotten without an event.
      endDecided_ = false;
      endEvent_.reset();
      pending_ = PendingPromotion{};
      pendingMove_ = PendingMove{};
      selected_ = kInvalidCell;
      message_ = "reset";
      refreshSnapshot();
      refreshTemporalView();
      return {};

    case ActionKind::Orbit:
      camera_.yaw += a.dx;
      // A flat view is always straight down. A solid one may tilt, but never so far as
      // to look up at the board's underside: elevation stays strictly between the
      // horizon and the pole, so the top face is always the one being read.
      if (flat_) {
        camera_.pitch = 1.5707963f;
      } else {
        camera_.pitch = std::clamp(camera_.pitch + a.dy, 0.05f, 1.5207963f);
      }
      return {};

    case ActionKind::Pan: {
      // Slide the look-at point in the plane the camera is facing, so the board moves
      // with the mouse and the viewing angle does not change.
      const view::Vec3 forward = view::normalize(camera_.target - camera_.eye());
      const view::Vec3 right = view::normalize(view::cross(forward, camera_.upHint()));
      const view::Vec3 up = view::cross(right, forward);
      camera_.target = camera_.target + right * a.dx + up * a.dy;
      return {};
    }

    case ActionKind::Zoom:
      if (a.dx > 0)
        camera_.distance = std::clamp(camera_.distance * a.dx, 1.0f, 10000.0f);
      return {};

    case ActionKind::SetScreenAxes: {
      view::ViewConfig cfg;
      if (a.text == "initial") {
        // The arrangement the session started in, whatever it was (M25.2).
        cfg = initialCfg_;
        flat_ = initialFlat_;  // the 2D/3D view too (M27 item 1); refreshView re-lays it
      } else if (a.text == "default") {
        // The board's own view: every axis it can draw, with the rest as a grid.
        cfg = view::ViewConfig::forBoard(variant_->dims);
      } else {
        std::stringstream ss(a.text);
        std::string name;
        std::vector<bool> used(variant_->dims.dims(), false);
        while (std::getline(ss, name, ',')) {
          const int idx = variant_->dims.axisIndex(name);
          if (idx < 0) {
            return fail(ErrorCode::ValidationError, "no axis is called '" + name + "'");
          }
          cfg.screenAxes.push(static_cast<std::uint8_t>(idx));
          used[static_cast<std::size_t>(idx)] = true;
        }
        for (std::uint8_t ax = 0; ax < variant_->dims.dims(); ++ax) {
          if (!used[ax]) cfg.gridAxes.push(ax);
        }
        cfg.gridVertical = a.gridVertical;
      }
      if (auto ok = cfg.validate(variant_->dims); !ok.has_value()) {
        return fail(ok.error().code, ok.error().message);
      }
      chosenCfg_ = cfg;
      refreshView();
      message_ = "view: " + a.text;
      return {};
    }

    case ActionKind::SetPromotion:
      if (variant_->findPiece(a.text) == kNoPiece) {
        return fail(ErrorCode::ValidationError, "no piece is called '" + a.text + "'");
      }
      promotionPreference_ = a.text;
      message_ = "promoting to " + a.text;
      return {};
  }
  return {};
}

Result<void> Session::loadFen(std::string_view fen) {
  auto p = fromFen(*variant_, fen);
  if (!p.has_value()) return fail(p.error().code, p.error().message);
  game_ = std::make_unique<Game>(*variant_);
  game_->position() = std::move(*p);
  positionReplaced("position set");
  return {};
}

Result<void> Session::startFrom(std::string_view fen) {
  auto p = fromFen(*variant_, fen);
  if (!p.has_value()) return fail(p.error().code, p.error().message);
  game_ = std::make_unique<Game>(*variant_);
  game_->setStartPosition(std::move(*p));  // Reset, review and save all start here
  ++bootSerial_;                           // the board powers on
  positionReplaced("position set");
  return {};
}

void Session::restartFromVariantStart() {
  game_ = std::make_unique<Game>(*variant_);
  ++bootSerial_;
  positionReplaced("position set");
}

void Session::setTutorFocus(std::optional<TutorFocus> focus) {
  tutorFocus_ = std::move(focus);
  if (tutorFocus_ && !tutorFocus_->advisory && tutorFocus_->from != kInvalidCell)
    selected_ = tutorFocus_->from;
  refreshSnapshot();
}

void Session::positionReplaced(const char* message) {
  undoFloor_ = 0;
  tutorFocus_.reset();
  tutorLock_ = false;
  ++presentationEpoch_;
  reviewPly_.reset();
  reviewPos_.reset();
  selected_ = kInvalidCell;
  eventsPrimed_ = false;  // the new position is the baseline for the next events
  if (endEvent_) {
    endEvent_.reset();
    ++endSerial_;
  }
  // A position entry replaces the game, so no move can still be in flight: a stale
  // animation would otherwise let the move camera keep shooting the old route.
  anim_.clear();
  lastRoute_.clear();
  tiledLanding_ = view::CopyHighlight{};
  pathValid_ = false;
  message_ = message;
  refreshSnapshot();
}

Result<void> Session::saveGame(const std::filesystem::path& path) const {
  const std::string text = toGameFileText(*variant_, *game_);
  std::ofstream out(path, std::ios::trunc);
  if (!out) return fail(ErrorCode::Internal, "cannot write '" + path.string() + "'");
  out << text;
  if (!out) return fail(ErrorCode::Internal, "writing '" + path.string() + "' failed");
  return {};
}

Result<void> Session::loadGame(const GameFile& file) {
  if (!file.variant.empty() && file.variant != variant_->name) {
    return fail(ErrorCode::ValidationError, "game file is for variant '" + file.variant +
                                                "', not '" + variant_->name + "'");
  }
  // applyGameFile can replace the start and play several moves before failing.
  ++presentationEpoch_;
  reviewPly_.reset();
  reviewPos_.reset();
  if (auto ok = applyGameFile(file, *game_); !ok.has_value()) return ok;
  selected_ = kInvalidCell;
  pending_ = PendingPromotion{};
  message_ = "game loaded";
  refreshSnapshot();
  refreshTemporalView();
  return {};
}

Result<void> Session::playMoveText(std::string_view text) {
  for (const Move& m : game_->legalMoves()) {
    if (moveText(*variant_, m) == text) return playChecked(m);
  }
  return fail(ErrorCode::ValidationError,
              "'" + std::string(text) + "' is not legal in this position");
}

const std::vector<float>& Session::bootOrder() const {
  if (bootOrder_.empty()) bootOrder_ = view::bootCellOrder(*variant_);
  return bootOrder_;
}

Result<void> Session::releaseWatch() {
  if (!watchHeld_) return {};
  watchHeld_ = false;
  if (!watching_ || watchRunner_ == nullptr || watchRunner_->done()) return {};
  if (auto ok = watchRunner_->step(); !ok.has_value()) {
    const ErrorCode code = ok.error().code;
    const std::string text = ok.error().format();
    stopWatching();
    message_ = text;
    return fail(code, ok.error().message);
  }
  message_ = "watching " + watchFile_->variant + "  -  move 1 of " +
             std::to_string(watchRunner_->count());
  return {};
}

Result<void> Session::startWatching(GameFile file, float dwellSeconds,
                                    float previewSeconds, bool holdFirstMove) {
  stopWatching();  // replace any watch already running
  ++bootSerial_;   // each watched game boots
  watchFile_ = std::make_unique<GameFile>(std::move(file));
  watchRunner_ = std::make_unique<GameRunner>(*watchFile_, *this);
  if (auto ok = watchRunner_->reset(); !ok.has_value()) {
    stopWatching();
    return ok;
  }
  watchDwell_ = std::max(0.0f, dwellSeconds);
  watchPreview_ = std::max(0.0f, previewSeconds);
  watchClock_ = 0.0f;
  previewing_ = false;
  selected_ = kInvalidCell;
  pending_ = PendingPromotion{};
  pendingMove_ = PendingMove{};
  watching_ = true;
  if (watchRunner_->done()) {  // a file with no moves is nothing to watch
    message_ = "nothing to watch";
    stopWatching();
    return {};
  }
  watchHeld_ = true;
  if (holdFirstMove) {
    message_ = "watching " + watchFile_->variant;
    return {};
  }
  return releaseWatch();
}

void Session::stopWatching() noexcept {
  watching_ = false;
  watchHeld_ = false;
  watchClock_ = 0.0f;
  watchDwell_ = 0.0f;
  watchPreview_ = 0.0f;
  previewing_ = false;
  watchRunner_.reset();
  watchFile_.reset();
}

bool Session::advanceWatching(float dt) {
  if (!watching_ || watchRunner_ == nullptr) return false;
  if (watchHeld_) return true;  // the first move is waiting for `releaseWatch`
  // Still drawing the move: on a flat board that is the move animation, and on a shape
  // the follow choreography keeps it active until the board has morphed home, so this one
  // test covers both. Hold the dwell clock while anything is moving.
  if (anim_.active()) {
    watchClock_ = 0.0f;
    return true;
  }
  watchClock_ += dt;
  if (watchClock_ < watchDwell_) return true;
  if (watchPreview_ > 0.0f && !watchRunner_->done()) {
    if (!previewing_) {
      // Show the move before it happens: select the piece that is about to go, so the
      // board lights where it can go, for `watchPreview_` seconds.
      const std::string next = watchRunner_->nextMoveText();
      for (const Move& m : game_->legalMoves()) {
        if (moveText(*variant_, m) == next) {
          selected_ = m.from;
          refreshSnapshot();
          previewing_ = true;
          previewClock_ = 0.0f;
          return true;
        }
      }
    } else {
      previewClock_ += dt;
      if (previewClock_ < watchPreview_) return true;
      previewing_ = false;
    }
  }
  watchClock_ = 0.0f;
  if (watchRunner_->done()) {
    // The last move has settled and been held. Leave the mode; the caller returns to the
    // menu. The board is deliberately not left sitting on the final position.
    stopWatching();
    return false;
  }
  if (auto ok = watchRunner_->step(); !ok.has_value()) {
    message_ = ok.error().format();
    stopWatching();
    return false;
  }
  message_ = "watching " + watchFile_->variant + "  -  move " +
             std::to_string(watchRunner_->index()) + " of " +
             std::to_string(watchRunner_->count());
  return true;
}

std::size_t Session::watchIndex() const noexcept {
  return watchRunner_ != nullptr ? watchRunner_->index() : 0;
}

std::size_t Session::watchCount() const noexcept {
  return watchRunner_ != nullptr ? watchRunner_->count() : 0;
}

bool Session::watchStep() {
  if (!watching_ || watchRunner_ == nullptr || watchRunner_->done()) return false;
  previewing_ = false;
  if (auto ok = watchRunner_->step(); !ok.has_value()) {
    message_ = ok.error().format();
    return false;
  }
  watchClock_ = 0.0f;
  return true;
}

Result<void> Session::watchSeek(std::size_t index) {
  if (!watching_ || watchRunner_ == nullptr) {
    return fail(ErrorCode::OutOfRange, "no watched game to seek in");
  }
  if (index > watchRunner_->count()) {
    return fail(ErrorCode::OutOfRange, "seek past the last move");
  }
  if (auto ok = watchRunner_->reset(); !ok.has_value()) return ok;
  previewing_ = false;
  selected_ = kInvalidCell;
  for (std::size_t i = 0; i < index; ++i) {
    if (auto ok = watchRunner_->step(); !ok.has_value()) return ok;
  }
  (void)advanceAnimation(1.0e6f);  // settle: a seek is a jump, not a move to watch
  watchClock_ = 0.0f;
  return {};
}

Session::Pick Session::pick(float px, float py, float width, float height) const {
  if (boardLocked()) return {};
  // The effective camera, as `clickPixel` has always used.
  const auto ray = camera().pickRay(px, py, width, height);
  // M22.5 the tiled view: the nearest hit over the board and every copy it draws wins,
  // and a hit on a copy names the central cell it shows. With the switch off, mid-reveal
  // or with copies ignored this is exactly the single-board test.
  if (adjacent_.on && adjacent_.pick && adjacent_.amount >= 1.0f) {
    const auto copies =
        view::fitAdjacent(view::adjacentCopies(*variant_, viewCfg_, view::kAdjacentRings),
                          2 * placements_.size());
    if (!copies.empty()) {
      std::vector<view::Placement> boxes = placements_;
      std::vector<std::pair<std::int8_t, std::int8_t>> steps(boxes.size(), {0, 0});
      for (const view::AdjacentCopy& copy : copies) {
        if (copy.order == 0) continue;
        for (const view::Placement& pl : placements_) {
          boxes.push_back(view::copyPlacement(copy, pl, *variant_, viewCfg_));
          steps.emplace_back(copy.stepU, copy.stepV);
        }
      }
      const int hit = view::pickBox(ray, boxes, kPickHalfExtent);
      if (hit < 0) return {};
      const auto i = static_cast<std::size_t>(hit);
      return {boxes[i].cell, steps[i].first, steps[i].second};
    }
  }
  const int hit = view::pickBox(ray, placements_, kPickHalfExtent);
  if (hit < 0) return {};
  return {placements_[static_cast<std::size_t>(hit)].cell, 0, 0};
}

CellId Session::clickPixel(float px, float py, float width, float height) {
  // While a shot owns the view, or while the engine is playing a game for a watcher, the
  // board is locked: the pose may be moving, and in either case the position is not the
  // player's to touch. One gate, `boardLocked`, so the two cases cannot drift apart.
  if (boardLocked()) return kInvalidCell;
  // The effective camera, not the raw member: the pause pull-back moves the board, and
  // the ray has to move with it or a click lands beside the cell under the cursor.
  // On a copy of the tiled view the click acts on the central cell it shows (M22.5).
  const CellId cell = pick(px, py, width, height).cell;
  if (cell == kInvalidCell) {
    selected_ = kInvalidCell;
    refreshSnapshot();
    return kInvalidCell;
  }
  Action a;
  a.kind = ActionKind::ClickCell;
  a.cell = cell;
  (void)apply(a);
  return cell;
}

Result<void> Session::applyScript(std::string_view script) {
  std::istringstream in{std::string(script)};
  std::string line;
  int lineNumber = 0;
  while (std::getline(in, line)) {
    ++lineNumber;
    auto action = parseAction(*variant_, line);
    if (!action.has_value()) {
      return fail(action.error().code, action.error().message, lineNumber);
    }
    if (auto ok = apply(*action); !ok.has_value()) {
      return fail(ok.error().code, ok.error().message, lineNumber);
    }
  }
  return {};
}

std::string Session::statusLine() const {
  std::string s = game_->statusLine();
  if (!message_.empty()) s += "  |  " + message_;
  return s;
}

// ---- the computer opponent (M10.2-M10.3) ------------------------------------------

Session::~Session() {
  stopHint();
  stopEngine();
}

void Session::setEngineSide(std::optional<Color> side) {
  if (side == engineSide_) return;
  stopEngine();
  engineSide_ = side;
  engineClock_ = 0.0f;
}

bool Session::engineToMove() const noexcept {
  return engineSide_.has_value() && !watching_ && game_ != nullptr &&
         game_->result() == GameResult::InProgress &&
         game_->position().sideToMove() == *engineSide_;
}

void Session::stopEngine() {
  if (!engineJob_.valid()) return;
  if (engineStop_) engineStop_->store(true);
  engineJob_.wait();
  engineJob_ = {};
}

void Session::startEngine() {
  if (!engineEval_) engineEval_ = std::make_unique<ai::Evaluator>(*variant_);
  engineStop_ = std::make_shared<std::atomic<bool>>(false);
  engineAskedHash_ = game_->position().hash();
  engineAskedPly_ = game_->plyCount();
  ai::SearchOptions opts = engineOptions_;
  opts.stop = engineStop_.get();
  // The worker owns a copy of the game and of the stop flag; the evaluator and the
  // variant are the session's and outlive it, because stopEngine() waits for it.
  engineJob_ = std::async(std::launch::async, [game = *game_, eval = engineEval_.get(),
                                               opts, stop = engineStop_]() {
    (void)stop;  // held so the flag outlives an abandoned search
    return ai::chooseMove(game, *eval, opts);
  });
}

void Session::takeEngineAnswer(const ai::SearchResult& r) {
  // The question was about a position that is no longer on the board: drop the answer.
  if (!r.found || game_->position().hash() != engineAskedHash_ ||
      game_->plyCount() != engineAskedPly_ || !engineToMove()) {
    return;
  }
  (void)playChecked(r.best);
}

bool Session::advanceEngine(float dt) {
  if (engineJob_.valid()) {
    if (engineJob_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
      return true;
    const ai::SearchResult r = engineJob_.get();
    engineJob_ = {};
    takeEngineAnswer(r);
    engineClock_ = 0.0f;
    return true;
  }
  if (!engineToMove()) {
    engineClock_ = 0.0f;
    return false;
  }
  // Let the player's move land and be seen before the reply starts moving.
  if (anim_.active()) return true;
  engineClock_ += dt;
  if (engineClock_ < 0.25f) return true;
  startEngine();
  return true;
}

void Session::stopHint() {
  if (!hintJob_.valid()) return;
  if (hintStop_) hintStop_->store(true);
  hintJob_.wait();
  hintJob_ = {};
}

void Session::startHintSearch(int level) {
  stopHint();
  if (game_ == nullptr || game_->result() != GameResult::InProgress) return;
  if (!hintEval_) hintEval_ = std::make_unique<ai::Evaluator>(*variant_);
  hintStop_ = std::make_shared<std::atomic<bool>>(false);
  hintAskedHash_ = game_->position().hash();
  hintAskedPly_ = game_->plyCount();
  ai::SearchOptions opts = ai::optionsForLevel(level);
  opts.stop = hintStop_.get();
  // A copy of the game and an evaluator of its own: the opponent's worker may be running.
  // Both outlive the worker, because stopHint() (and so the destructor) waits for it.
  hintJob_ = std::async(std::launch::async, [game = *game_, eval = hintEval_.get(), opts,
                                             stop = hintStop_]() {
    (void)stop;  // held so the flag outlives an abandoned search
    return ai::chooseMove(game, *eval, opts);
  });
}

std::optional<Move> Session::takeHintAnswer(const ai::SearchResult& r) {
  if (!r.found || game_ == nullptr || game_->position().hash() != hintAskedHash_ ||
      game_->plyCount() != hintAskedPly_)
    return std::nullopt;
  return r.best;
}

std::optional<Move> Session::pollHintSearch() {
  if (!hintJob_.valid()) return std::nullopt;
  if (hintJob_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    return std::nullopt;
  const ai::SearchResult r = hintJob_.get();
  hintJob_ = {};
  return takeHintAnswer(r);
}

std::optional<Move> Session::finishHintSearch() {
  if (!hintJob_.valid()) return std::nullopt;
  const ai::SearchResult r = hintJob_.get();
  hintJob_ = {};
  return takeHintAnswer(r);
}

void Session::finishEngineMove() {
  if (!engineJob_.valid()) {
    if (!engineToMove()) return;
    startEngine();
  }
  const ai::SearchResult r = engineJob_.get();
  engineJob_ = {};
  takeEngineAnswer(r);
}

}  // namespace cb::app
