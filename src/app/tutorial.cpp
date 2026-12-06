// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/tutorial.hpp"
#include <algorithm>
#include <cstdlib>
#include <string>
#include "app/session.hpp"
#include "app/settings.hpp"
#include "app/shell.hpp"
#include "io/fen.hpp"
#include "io/notation.hpp"
namespace cb::app {
namespace {
std::optional<PieceTypeId> pieceNamed(const VariantSpec& v, std::string_view name) {
  for (std::size_t i = 1; i < v.pieces.size(); ++i)
    if (v.pieces[i].name == name) return static_cast<PieceTypeId>(i);
  return std::nullopt;
}
bool crossesTime(const VariantSpec& v, const Move& m) {
  const Coord a = v.dims.toCoord(m.from);
  const Coord b = v.dims.toCoord(m.to);
  for (std::uint8_t i = 0; i < v.dims.dims(); ++i)
    if (v.dims.kind(i) != AxisKind::Spatial && a.c[i] != b.c[i]) return true;
  return false;
}
const Move* findMove(const Game& g, std::string_view text) {
  for (const Move& m : g.legalMoves())
    if (moveText(g.variant(), m) == text) return &m;
  return nullptr;
}
Result<void> bad(const std::string& field, const std::string& message) {
  return fail(ErrorCode::ValidationError, field + ": " + message);
}
}  // namespace
bool goalSatisfied(const VariantSpec& v, const Position& before, const Move& move,
                   const Game& after, const io::TutorialStep& step) {
  const auto mover = [&](CellId c) { return before.at(c).type; };
  const auto pieceOk = [&](CellId c) {
    if (step.piece.empty()) return true;
    const auto want = pieceNamed(v, step.piece);
    return want && mover(c) == *want;
  };
  switch (step.goal) {
    case io::TutorGoal::Move:
      return std::find(step.moves.begin(), step.moves.end(), moveText(v, move)) !=
             step.moves.end();
    case io::TutorGoal::Capture: {
      const auto cell = parseCell(v.dims, step.cell);
      return cell && move.isCapture() && move.captureCell == *cell && pieceOk(move.from);
    }
    case io::TutorGoal::Reach: {
      const auto cell = parseCell(v.dims, step.cell);
      return cell && move.to == *cell && pieceOk(move.from);
    }
    case io::TutorGoal::Mate: {
      const GameResult want = before.sideToMove() == Color::White ? GameResult::WhiteWins
                                                                  : GameResult::BlackWins;
      return after.result() == want && after.endReason() == EndReason::Checkmate;
    }
    case io::TutorGoal::TimeTravel:
      return crossesTime(v, move);
    case io::TutorGoal::Press:
    case io::TutorGoal::Play:
      return false;
  }
  return false;
}
std::vector<Move> goalMoves(const Game& game, const io::TutorialStep& step) {
  std::vector<Move> out;
  if (!io::isMoveGoal(step.goal)) return out;
  const VariantSpec& v = game.variant();
  const Position before = game.position();
  for (const Move& m : game.legalMoves()) {
    // A scratch game replayed to the same point: the caller's is never touched.
    Game scratch(v);
    scratch.setStartPosition(game.startPosition());
    bool ok = true;
    for (const Move& h : game.moveHistory()) ok = ok && scratch.play(h).has_value();
    if (ok && scratch.play(m).has_value() && goalSatisfied(v, before, m, scratch, step))
      out.push_back(m);
  }
  return out;
}
Result<void> validateLevel(const io::TutorialLevelDoc& doc, const VariantSpec& v) {
  const std::string who = doc.id;
  if (doc.variant != v.name)
    return bad(who + " variant",
               "the lesson is for variant '" + doc.variant + "', not '" + v.name + "'");
  Game g(v);
  if (doc.start != "variant") {
    auto p = fromFen(v, doc.start);
    if (!p) return bad(who + " start", p.error().message);
    g.setStartPosition(std::move(*p));
  }
  for (const std::string& text : doc.prelude) {
    const Move* m = findMove(g, text);
    if (m == nullptr)
      return bad(who + " prelude", "move '" + text + "' is not legal in this position");
    const Move copy = *m;
    if (auto ok = g.play(copy); !ok) return bad(who + " prelude", ok.error().message);
  }
  if (!g.isTemporal()) {
    const bool royals = std::any_of(v.pieces.begin(), v.pieces.end(),
                                    [](const PieceTypeDef& d) { return d.royal; });
    if (royals) {
      for (Color c : {Color::White, Color::Black})
        if (g.position().findRoyal(c) == kInvalidCell)
          return bad(who + " start",
                     std::string(c == Color::White ? "White" : "Black") + " has no king");
      const Color waiting =
          g.position().sideToMove() == Color::White ? Color::Black : Color::White;
      if (g.moveGen().inCheck(g.position(), waiting))
        return bad(who + " start", "the side not to move is in check");
    }
  }
  for (const std::string& term : doc.terms)
    if (glossaryFor(term).empty())
      return bad(who + " terms", "unknown term '" + term + "' (not in the glossary)");
  bool sawAxes = false;
  for (std::size_t i = 0; i < doc.steps.size(); ++i) {
    const io::TutorialStep& s = doc.steps[i];
    const std::string at = who + " step " + std::to_string(i + 1);
    if ((s.goal == io::TutorGoal::Capture || s.goal == io::TutorGoal::Reach) &&
        !parseCell(v.dims, s.cell))
      return bad(at + " cell", "'" + s.cell + "' is not a cell of this board");
    if (!s.piece.empty() && !pieceNamed(v, s.piece))
      return bad(at + " piece", "'" + s.piece + "' is not a piece of this variant");
    if (!s.seam.empty()) {
      const int axis = v.dims.axisIndex(s.seam);
      const bool glued =
          axis >= 0 && v.geom.boundaryKind(static_cast<std::uint8_t>(axis), Side::Max) ==
                           BoundaryKind::Periodic;
      if (!glued) return bad(at + " seam", "axis '" + s.seam + "' has no seam to light");
    }
    if (s.goal == io::TutorGoal::TimeTravel && !g.isTemporal())
      return bad(at + " goal", "timetravel needs a temporal variant");
    if (s.goal == io::TutorGoal::Move) {
      for (const std::string& text : s.moves)
        if (findMove(g, text) == nullptr)
          return bad(at + " moves",
                     "'" + text + "' is not legal in the lesson's position");
    }
    if (io::isMoveGoal(s.goal) && goalMoves(g, s).empty())
      return bad(at + " goal", "no legal move satisfies the goal");
    if (s.goal == io::TutorGoal::Press) {
      if (s.control == "AXES") sawAxes = true;
      if (s.control == "INITIAL") {
        if (!sawAxes) return bad(at + " control", "INITIAL must follow an AXES step");
      } else {
        const auto& view = doc.view;
        const bool already = (s.control == "ADJ" && view.adjacent) ||
                             (s.control == "SHAPE" && view.shape) ||
                             (s.control == "CAMERA" && view.camera != "off") ||
                             (s.control == "AXES" && view.axes != "initial") ||
                             (s.control == "2D" && view.flat) ||
                             (s.control == "3D" && !view.flat);
        if (already)
          return bad(at + " control",
                     s.control + " already holds in the lesson's starting view");
      }
    }
  }
  return {};
}
bool pressSatisfied(std::string_view control, const Session& session,
                    const Settings& st) {
  if (control == "ADJ") return st.showAdjacent;
  if (control == "SHAPE") return st.geometryView;
  if (control == "CAMERA") return st.cameraMode != "off";
  if (control == "AXES") return !session.atInitialView();
  if (control == "INITIAL") return session.atInitialView();
  if (control == "2D") return session.flatView();
  if (control == "3D") return !session.flatView();
  return false;
}

bool idListHas(std::string_view list, std::string_view id) {
  std::size_t at = 0;
  while (at <= list.size()) {
    std::size_t end = list.find(',', at);
    if (end == std::string_view::npos) end = list.size();
    if (list.substr(at, end - at) == id) return true;
    at = end + 1;
  }
  return false;
}

void idListAdd(std::string& list, std::string_view id) {
  if (id.empty() || idListHas(list, id)) return;
  if (!list.empty()) list += ',';
  list += id;
}

const io::TutorialLevelDoc* Tutorial::doc() const noexcept {
  if (!current_ || *current_ >= levels_.size()) return nullptr;
  return levels_[*current_].doc ? &*levels_[*current_].doc : nullptr;
}

const io::TutorialStep* Tutorial::currentStep() const noexcept {
  const auto* d = doc();
  return d != nullptr && step_ < d->steps.size() ? &d->steps[step_] : nullptr;
}

void Tutorial::arm(const Session& s) {
  armed_ = s.game().position();
  armedPly_ = s.game().plyCount();
}

void Tutorial::clearHelp(Session& s) {
  s.setSeamHoverPin(std::nullopt);
  s.setTutorFocus(std::nullopt);
}

void Tutorial::applyHelp(Session& s) {
  const io::TutorialStep* st = currentStep();
  if (st == nullptr || phase_ != TutorPhase::Playing) {
    clearHelp(s);
    return;
  }
  std::optional<std::uint8_t> pin;
  if (rung_ >= 2 && !st->seam.empty()) {
    const int axis = s.variant().dims.axisIndex(st->seam);
    if (axis >= 0) pin = static_cast<std::uint8_t>(axis);
  }
  s.setSeamHoverPin(pin);
  std::optional<TutorFocus> focus;
  if (rung_ >= 3 && io::isMoveGoal(st->goal)) {
    const std::vector<Move> goal = goalMoves(s.game(), *st);
    if (!goal.empty()) {
      TutorFocus f;
      f.from = goal.front().from;
      for (const Move& m : goal)
        if (m.from == f.from) f.targets.push_back(m.to);
      // In a stack of boards (a third spatial axis or more) most of a lower board is
      // hidden: mark the whole board the first target is on (M31.7).
      const DimSpec& d = s.variant().dims;
      if (d.dims() >= 3 && !s.game().isTemporal() && !f.targets.empty()) {
        const Coord want = d.toCoord(f.targets.front());
        for (CellId c = 0; c < d.cellCount(); ++c) {
          const Coord at = d.toCoord(c);
          bool same = true;
          for (std::uint8_t i = 2; i < d.dims(); ++i) same = same && at.c[i] == want.c[i];
          if (same) f.board.push_back(c);
        }
      }
      focus = std::move(f);
    }
  }
  s.setTutorFocus(std::move(focus));
}

void Tutorial::begin(std::size_t level, Session& s, Settings& st) {
  current_ = level;
  step_ = 0;
  phase_ = TutorPhase::Playing;
  rung_ = 0;
  failures_ = 0;
  clock_ = 0.0f;
  wrongClock_ = 0.0f;
  s.setTutorLock(false);
  arm(s);
  const io::TutorialStep* step = currentStep();
  if (step != nullptr && step->goal == io::TutorGoal::Play) {
    st.vsComputer = true;
    st.computerPlaysWhite = false;
    const std::size_t colon = step->opponent.find(':');
    int level1 = 1;
    if (colon != std::string::npos)
      level1 = std::atoi(step->opponent.c_str() + colon + 1);
    st.computerLevel = level1 < 1 ? 1 : (level1 > 5 ? 5 : level1);
  }
  applyHelp(s);
}

void Tutorial::nextStep(Session& s) {
  const io::TutorialLevelDoc* d = doc();
  clock_ = 0.0f;
  rung_ = 0;
  if (d == nullptr || step_ + 1 >= d->steps.size()) {
    phase_ = TutorPhase::Solved;
    s.setTutorLock(true);
    clearHelp(s);
    return;
  }
  ++step_;
  arm(s);
  applyHelp(s);
}

void Tutorial::advance(float dt, Session& s, Settings& st) {
  if (phase_ == TutorPhase::Off || phase_ == TutorPhase::Solved ||
      phase_ == TutorPhase::Complete)
    return;
  const io::TutorialStep* step = currentStep();
  if (step == nullptr) return;
  std::size_t ply = s.game().plyCount();
  if (step->goal == io::TutorGoal::Play) {
    clock_ += dt;
    // HINT's answer (M31.6): the computer's choice for the player, lit once the search
    // is back; any move played since the question makes it stale.
    if (rung_ > 0 && ply != hintPly_) {
      rung_ = 0;
      s.setTutorFocus(std::nullopt);
    } else if (rung_ > 0 && s.hintSearching()) {
      if (const std::optional<Move> hint = s.pollHintSearch()) {
        TutorFocus f;
        f.from = hint->from;
        f.targets.push_back(hint->to);
        f.advisory = true;
        s.setTutorFocus(std::move(f));
        rung_ = 3;
      } else if (!s.hintSearching()) {
        rung_ = 0;  // the answer was stale or there was none
      }
    }
    const std::size_t want =
        armedPly_ + static_cast<std::size_t>(std::max(step->plies, 0));
    if (s.game().result() != GameResult::InProgress || ply >= want)
      phase_ = TutorPhase::Complete;
    return;
  }
  if (phase_ == TutorPhase::Wrong) {
    wrongClock_ += dt;
    if (wrongClock_ >= 4.0f && ply > armedPly_) {
      Action undo;
      undo.kind = ActionKind::Undo;
      (void)s.apply(undo);
      ply = s.game().plyCount();
    }
    if (ply <= armedPly_) {  // taken back, by the player or by the tutor
      phase_ = TutorPhase::Playing;
      ++failures_;
      rung_ = std::max(rung_, std::min(3, failures_ + 1));
      s.setTutorLock(false);
      arm(s);
      applyHelp(s);
    }
    return;
  }
  if (ply > armedPly_) {
    const Move move = s.game().moveHistory().back();
    const bool ok = io::isMoveGoal(step->goal) && armed_ &&
                    goalSatisfied(s.variant(), *armed_, move, s.game(), *step);
    if (ok) {
      nextStep(s);
    } else {
      phase_ = TutorPhase::Wrong;
      wrongClock_ = 0.0f;
      s.setTutorLock(true);
      clearHelp(s);
    }
    return;
  }
  if (ply < armedPly_) arm(s);  // the history shrank under us (a reset): the new baseline
  if (step->goal == io::TutorGoal::Press && pressSatisfied(step->control, s, st)) {
    nextStep(s);
    return;
  }
  const auto& after = doc()->hintAfter;
  clock_ += dt;
  bool raised = false;
  while (rung_ < 3 &&
         clock_ >= static_cast<float>(after[static_cast<std::size_t>(rung_)])) {
    ++rung_;
    raised = true;
  }
  if (raised) applyHelp(s);
}

void Tutorial::requestHint(Session& s) {
  if (const io::TutorialStep* step = currentStep();
      step != nullptr && step->goal == io::TutorGoal::Play) {
    // A game has no goal move to show: ask a level-3 search what it would play for the
    // player, on the worker, and light that.
    if (phase_ != TutorPhase::Playing || s.game().result() != GameResult::InProgress ||
        s.engineToMove())
      return;
    s.setTutorFocus(std::nullopt);
    s.startHintSearch(s.hintLevel());
    hintPly_ = s.game().plyCount();
    rung_ = 1;
    return;
  }
  if (phase_ != TutorPhase::Playing || rung_ >= 3) return;
  ++rung_;
  applyHelp(s);
}

void Tutorial::end() noexcept {
  current_.reset();
  step_ = 0;
  phase_ = TutorPhase::Off;
  rung_ = 0;
  failures_ = 0;
  clock_ = 0.0f;
  armed_.reset();
}

}  // namespace cb::app
