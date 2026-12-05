// SPDX-License-Identifier: GPL-3.0-or-later
// M26.3: the legal moves shown through the seams. Selecting a piece marks its targets on
// the copies the moves actually travel into, a click on such a copy plays the move, and
// the move is drawn as one slide across the tiled plane - no portal, no cut.
#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <tuple>

#include <catch2/catch_test_macros.hpp>

#include "app/session.hpp"
#include "io/fen.hpp"
#include "support/variants.hpp"
#include "view/adjacent.hpp"

using namespace cb;
using namespace cb::app;

namespace {

constexpr float kW = 1600.0f, kH = 900.0f;

std::unique_ptr<Session> open(const char* variantName) {
  auto s = Session::create(test::loadAny(variantName));
  REQUIRE(s.has_value());
  return std::move(*s);
}

CellId cell(const Session& s, std::initializer_list<int> at) {
  return s.variant().dims.toCell(Coord::of(at));
}

CellId cell(const Session& s, const std::array<int, 2>& at) {
  return s.variant().dims.toCell(Coord::of({at[0], at[1]}));
}

void click(Session& s, CellId c) {
  Action a;
  a.kind = ActionKind::ClickCell;
  a.cell = c;
  REQUIRE(s.apply(a).has_value());
}

Session::AdjacentView on() {
  Session::AdjacentView a;
  a.on = true;
  return a;
}

/// The pixel at which the copy at (su, sv) draws the cell whose source is `local`.
std::pair<float, float> pixelOf(const Session& s, int su, int sv, CellId local) {
  const auto copies =
      view::adjacentCopies(s.variant(), s.viewConfig(), view::kAdjacentRings);
  for (const auto& copy : copies) {
    if (copy.stepU != su || copy.stepV != sv) continue;
    for (const auto& pl : s.placements()) {
      if (pl.cell != local) continue;
      const auto at = view::copyPlacement(copy, pl, s.variant(), s.viewConfig());
      const auto sp = s.camera().project(view::Vec3{at.x, at.y, at.z}, kW / kH, kW, kH);
      return {sp.x, sp.y};
    }
  }
  FAIL("no such copy");
  return {};
}

using Highlight = std::tuple<int, int, CellId>;

std::vector<Highlight> highlights(const Session& s) {
  std::vector<Highlight> out;
  // M26.3's cases below inspect route targets on copies only. M26.7b adds central-board
  // and intermediate-step cues; its own test below inspects the complete role-bearing
  // set.
  for (const view::CopyHighlight& h : s.copyHighlights())
    if ((h.stepU != 0 || h.stepV != 0) && h.target)
      out.emplace_back(h.stepU, h.stepV, h.source);
  std::sort(out.begin(), out.end());
  return out;
}

/// A route that leaves through a seam, and the copy it is drawn into: the engine's own
/// destination and the drawable set are stated here by hand, one per gluing.
struct Crossing {
  const char* variant;
  const char* fen;
  std::array<int, 2> from;
  int stepU;
  int stepV;
  std::vector<std::array<int, 2>> targets;  ///< central cells, by hand
};

}  // namespace

TEST_CASE("a piece's targets are marked on the copies its moves reach (M26.3)",
          "[unit][app]") {
  // Each position blocks the ordinary route with the mover's own piece, so every target
  // below has exactly one route - the one through the seam - and the expected set is the
  // path walk's own answer, not a guess.
  const Crossing cases[] = {
      // A cylinder: the file seam only, so the copy to the right shows the rank. The
      // pawn on g1 blocks the shorter way round, so every target has one route.
      {"cylinder",
       "8/8/8/8/8/8/8/6PR w - - 0 1",
       {7, 0},
       1,
       0,
       std::vector<std::array<int, 2>>{{0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 0}}},
      // A torus: the rank seam, up into the copy above; the pawns close both other ways
      // round.
      {"torus8",
       "RP5P/P7/8/8/8/8/8/8 w - - 0 1",
       {0, 7},
       0,
       1,
       std::vector<std::array<int, 2>>{{0, 0}, {0, 1}, {0, 2}, {0, 3}, {0, 4}, {0, 5}}},
      // A Mobius band: the seam reverses the rank, so the targets are the mirrored rank.
      {"mobius_files",
       "8/8/8/8/7R/8/8/8 w - - 0 1",
       {7, 3},
       1,
       0,
       std::vector<std::array<int, 2>>{
           {0, 4}, {1, 4}, {2, 4}, {3, 4}, {4, 4}, {5, 4}, {6, 4}}},
      // A Klein bottle: the seam reverses the file. The knights beside the rook close the
      // file, which would otherwise have a tied way round.
      {"klein8",
       "2NRN3/8/8/8/8/8/8/8 w - - 0 1",
       {3, 7},
       0,
       1,
       std::vector<std::array<int, 2>>{
           {4, 0}, {4, 1}, {4, 2}, {4, 3}, {4, 4}, {4, 5}, {4, 6}}},
  };
  for (const Crossing& c : cases) {
    CAPTURE(c.variant);
    auto s = open(c.variant);
    REQUIRE(s->loadFen(c.fen).has_value());
    s->setAdjacent(on());
    click(*s, cell(*s, c.from));
    std::vector<Highlight> want;
    for (const auto& t : c.targets) want.emplace_back(c.stepU, c.stepV, cell(*s, t));
    std::sort(want.begin(), want.end());
    CHECK(highlights(*s) == want);
  }
}

TEST_CASE("no mark on a copy the move does not reach (M26.3)", "[unit][app]") {
  // A knight in the middle of a torus never leaves the board: not one of its targets is
  // drawn on a copy.
  auto s = open("torus8");
  REQUIRE(s->loadFen("8/8/8/8/3N4/8/8/8 w - - 0 1").has_value());
  s->setAdjacent(on());
  click(*s, cell(*s, {3, 3}));
  CHECK(highlights(*s).empty());

  // An ordinary one-step move on a box has no copies at all.
  auto box = open("standard");
  REQUIRE(box->loadFen("8/8/8/8/8/8/4P3/8 w - - 0 1").has_value());
  box->setAdjacent(on());
  click(*box, cell(*box, {4, 1}));
  CHECK(box->copyHighlights().empty());

  // A different piece whose moves stay on the board clears what was there.
  auto cylinder = open("cylinder");
  REQUIRE(cylinder->loadFen("8/8/8/8/8/8/8/6PR w - - 0 1").has_value());
  cylinder->setAdjacent(on());
  click(*cylinder, cell(*cylinder, {7, 0}));
  REQUIRE_FALSE(cylinder->copyHighlights().empty());
  click(*cylinder, cell(*cylinder, {6, 1}));
  CHECK(cylinder->copyHighlights().empty());
}

TEST_CASE("the copies' marks are only shown while the copies are (M26.3)",
          "[unit][app]") {
  auto s = open("cylinder");
  REQUIRE(s->loadFen("8/8/8/8/8/8/8/6PR w - - 0 1").has_value());
  s->setAdjacent(on());
  click(*s, cell(*s, {7, 0}));
  REQUIRE_FALSE(s->copyHighlights().empty());

  // Switched off: nothing.
  Session::AdjacentView off = on();
  off.on = false;
  s->setAdjacent(off);
  CHECK(s->copyHighlights().empty());
  // Mid-arrival the copies are moving ghosts; a target on them is not shown yet.
  Session::AdjacentView reveal = on();
  reveal.amount = 0.5f;
  s->setAdjacent(reveal);
  CHECK(s->copyHighlights().empty());
  // Arrived again: shown again without the selection changing.
  s->setAdjacent(on());
  CHECK_FALSE(s->copyHighlights().empty());
}

TEST_CASE("clicking a marked copy cell plays the move, and it slides into the copy",
          "[unit][app]") {
  auto s = open("torus8");
  REQUIRE(s->loadFen("R7/P7/8/8/8/8/8/8 w - - 0 1").has_value());
  s->setAnimationSeconds(0.3f);
  s->setAdjacent(on());
  const CellId from = cell(*s, {0, 7});
  click(*s, from);
  const CellId target = cell(*s, {0, 0});
  const auto [x, y] = pixelOf(*s, 0, 1, cell(*s, {0, 0}));
  CHECK(s->clickPixel(x, y, kW, kH) == cell(*s, {0, 0}));
  // The click acted on the source cell, so the move played.
  REQUIRE(s->game().moveHistory().size() == 1);
  CHECK(s->game().moveHistory().back().from == from);
  CHECK(s->game().moveHistory().back().to == target);
  REQUIRE(s->animation().active());
  // ...and it knows the copy it will land on, for the hand-over at the end.
  const view::CopyHighlight landing = s->tiledLanding();
  CHECK(landing.stepU == 0);
  CHECK(landing.stepV == 1);
  CHECK(landing.source == target);

  // The route is one continuous run in the tiled plane: the seam steps are interior.
  const view::MovePath& path = s->animation().path();
  REQUIRE_FALSE(path.steps.empty());
  for (const view::PathStep& step : path.steps)
    CHECK(step.kind != view::StepKind::Portal);
  // No portal ever opens.
  bool portal = false;
  for (int i = 0; i <= 40; ++i) {
    s->setMoveProgress(static_cast<float>(i) / 40.0f);
    portal = portal || !s->animation().openPortals().empty();
  }
  CHECK_FALSE(portal);

  // The route's cells are drawn in the copy above; the flight ends on its a1 cell.
  const auto central = s->placements();
  const CellId localA1 = cell(*s, {0, 0});
  const auto copies =
      view::adjacentCopies(s->variant(), s->viewConfig(), view::kAdjacentRings);
  const view::Placement above = view::copyPlacement(
      *std::find_if(copies.begin(), copies.end(),
                    [](const auto& c) { return c.stepU == 0 && c.stepV == 1; }),
      *std::find_if(central.begin(), central.end(),
                    [&](const auto& pl) { return pl.cell == localA1; }),
      s->variant(), s->viewConfig());
  s->setMoveProgress(1.0f);
  const view::MoveAnimation::Sample at = s->animation().sample();
  CHECK(at.x == above.x);
  CHECK(at.y == above.y);
  // And it is a slide, not a jump: its drawn x stays on the board and its y only ever
  // grows from the board's last rank into the copy.
  float last = -1.0f;
  for (int i = 0; i <= 20; ++i) {
    s->setMoveProgress(static_cast<float>(i) / 20.0f);
    const auto now = s->animation().sample();
    CHECK(now.y >= last - 1e-4f);
    last = now.y;
  }
}

TEST_CASE("with the copies off a seam move still opens its portal (M26.3)",
          "[unit][app]") {
  auto s = open("torus8");
  REQUIRE(s->loadFen("R7/P7/8/8/8/8/8/8 w - - 0 1").has_value());
  s->setAnimationSeconds(0.3f);
  Session::AdjacentView off = on();
  off.on = false;
  s->setAdjacent(off);
  click(*s, cell(*s, {0, 7}));
  click(*s, cell(*s, {0, 1}));
  REQUIRE(s->animation().active());
  bool portalStep = false;
  for (const view::PathStep& step : s->animation().path().steps)
    portalStep = portalStep || step.kind == view::StepKind::Portal;
  CHECK(portalStep);
  bool opened = false;
  for (int i = 0; i <= 200 && s->animation().active() && !opened; ++i) {
    opened = !s->animation().openPortals().empty();
    s->advanceAnimation(0.01f);
  }
  CHECK(opened);
  CHECK(s->animation().routePlacements().empty());
}

TEST_CASE("every marked copy agrees with the path walk it came from (M26.3)",
          "[unit][app]") {
  // A queen in the middle of a torus has single-seam routes in every direction. On a
  // torus each seam is a plain translation, so the copy a move ends in is the sum of the
  // faces it left through - counted independently here from the traced path.
  auto s = open("torus8");
  REQUIRE(s->loadFen("3Q4/8/8/8/8/8/8/8 w - - 0 1").has_value());
  s->setAdjacent(on());
  const CellId queen = cell(*s, {3, 7});
  click(*s, queen);
  std::vector<Highlight> want;
  for (const Move& m : s->game().legalMoves()) {
    if (m.from != queen) continue;
    const view::MovePath path =
        view::tracePath(s->variant(), s->game().position(),
                        s->variant().findPiece("queen"), Color::White, m);
    int su = 0;
    int sv = 0;
    for (const view::PathStep& step : path.steps) {
      if (step.kind != view::StepKind::Portal) continue;
      const int d = step.faceSide == Side::Max ? 1 : -1;
      if (step.faceAxis == s->viewConfig().screenAxes[0]) su += d;
      if (step.faceAxis == s->viewConfig().screenAxes[1]) sv += d;
    }
    if (su != 0 || sv != 0) want.emplace_back(su, sv, m.to);
  }
  std::sort(want.begin(), want.end());
  want.erase(std::unique(want.begin(), want.end()), want.end());
  REQUIRE_FALSE(want.empty());
  CHECK(highlights(*s) == want);
  // And nothing is marked on a copy the walk never entered.
  for (const Highlight& h : highlights(*s)) {
    CHECK(std::abs(std::get<0>(h)) <= 1);
    CHECK(std::abs(std::get<1>(h)) <= 1);
    CHECK(h != Highlight{0, 0, std::get<2>(h)});
  }
}

TEST_CASE("every selected move path step is lit on its own board (M26.7b)",
          "[unit][app]") {
  auto s = open("torus8");
  // a8 touches both seams. g2 is a capture through the corner: a8 -> h1 -> g2.
  REQUIRE(s->loadFen("Q7/8/8/8/8/8/6p1/8 w - - 0 1").has_value());
  s->setAdjacent(on());
  const CellId queen = cell(*s, {0, 7});
  click(*s, queen);

  using Cue = std::tuple<int, int, CellId, bool>;
  std::vector<Cue> want;
  bool captureThroughCorner = false;
  for (const Move& m : s->game().legalMoves()) {
    if (m.from != queen) continue;
    const Piece mover = s->game().position().at(m.from);
    const view::MovePath path =
        view::tracePath(s->variant(), s->game().position(), mover.type, Color::White, m);
    const auto copies = view::fitAdjacent(
        view::adjacentCopies(s->variant(), s->viewConfig(), view::kAdjacentRings),
        2 * s->placements().size());
    const view::TiledPath tiled =
        view::tiledPath(s->variant(), s->viewConfig(), copies, s->placements(), path);
    for (const view::CopyHighlight& cue : tiled.cues) {
      want.emplace_back(cue.stepU, cue.stepV, cue.source, cue.target);
      if (cue.target && m.to == cell(*s, {6, 1}) && cue.stepU == -1 && cue.stepV == 1)
        captureThroughCorner = true;
    }
  }
  std::sort(want.begin(), want.end());
  want.erase(std::unique(want.begin(), want.end()), want.end());
  REQUIRE(captureThroughCorner);

  std::vector<Cue> got;
  std::vector<CellId> centralPath;
  for (const view::CopyHighlight& cue : s->copyHighlights()) {
    got.emplace_back(cue.stepU, cue.stepV, cue.source, cue.target);
    if (cue.stepU == 0 && cue.stepV == 0 && !cue.target)
      centralPath.push_back(cue.source);
  }
  std::sort(got.begin(), got.end());
  got.erase(std::unique(got.begin(), got.end()), got.end());
  CHECK(got == want);
  std::sort(centralPath.begin(), centralPath.end());
  centralPath.erase(std::unique(centralPath.begin(), centralPath.end()),
                    centralPath.end());
  CHECK(std::vector<CellId>(s->snapshot().pathCells().begin(),
                            s->snapshot().pathCells().end()) == centralPath);
  CHECK(std::any_of(got.begin(), got.end(), [](const Cue& cue) {
    return std::get<0>(cue) != 0 && !std::get<3>(cue);
  }));

  // Every copy a ray enters has at least one lit cell, capture or not (review round 1).
  std::set<std::pair<int, int>> litCopies;
  for (const Cue& cue : got)
    if (std::get<0>(cue) != 0 || std::get<1>(cue) != 0)
      litCopies.emplace(std::get<0>(cue), std::get<1>(cue));
  std::set<std::pair<int, int>> entered;
  for (const Move& m : s->game().legalMoves()) {
    if (m.from != queen) continue;
    const view::MovePath path =
        view::tracePath(s->variant(), s->game().position(),
                        s->game().position().at(m.from).type, Color::White, m);
    int su = 0;
    int sv = 0;
    for (const view::PathStep& step : path.steps) {
      if (step.kind != view::StepKind::Portal) continue;
      const int d = step.faceSide == Side::Max ? 1 : -1;
      if (step.faceAxis == s->viewConfig().screenAxes[0]) su += d;
      if (step.faceAxis == s->viewConfig().screenAxes[1]) sv += d;
      if ((su != 0 || sv != 0) && std::abs(su) <= 1 && std::abs(sv) <= 1)
        entered.emplace(su, sv);
    }
  }
  REQUIRE(entered.size() >= 2);  // a8 reaches the side and the top copy at least
  CHECK(
      std::includes(litCopies.begin(), litCopies.end(), entered.begin(), entered.end()));
  // The capture through the corner lights a cell on the diagonal copy it lands on too.
  CHECK(litCopies.count({-1, 1}) == 1);
}

TEST_CASE("a tied queen route that leaves the ring falls back to its twin (M33)",
          "[unit][app]") {
  // Q a1 -> d3 on the 8x14 Klein bottle is two equal 12-step diagonals: one ends inside
  // the ring of copies, the other outside it. The cue must be drawn from the first.
  auto s = open("klein");
  REQUIRE(s->loadFen("8/8/8/8/8/8/8/8/8/8/8/8/8/Q7 w - - 0 1").has_value());
  s->setAdjacent(on());
  const CellId a1 = cell(*s, {0, 0});
  const CellId d3 = cell(*s, {3, 2});
  click(*s, a1);
  bool legal = false;
  for (const Move& m : s->game().legalMoves())
    legal = legal || (m.from == a1 && m.to == d3);
  REQUIRE(legal);
  bool onCopy = false;
  for (const view::CopyHighlight& h : s->copyHighlights()) {
    if (h.target && h.source == d3 && (h.stepU != 0 || h.stepV != 0)) onCopy = true;
  }
  CHECK(onCopy);
}

TEST_CASE("every cue on the Klein copies names a legal target (M33)", "[unit][app]") {
  // The tied-route fallback must never invent a cue: each target cue's source is a
  // destination of a legal move of the selected queen.
  auto s = open("klein");
  REQUIRE(s->loadFen("8/8/8/8/8/8/8/8/8/8/8/8/8/Q7 w - - 0 1").has_value());
  s->setAdjacent(on());
  const CellId a1 = cell(*s, {0, 0});
  click(*s, a1);
  std::set<CellId> legal;
  for (const Move& m : s->game().legalMoves())
    if (m.from == a1) legal.insert(m.to);
  for (const view::CopyHighlight& h : s->copyHighlights()) {
    if (h.target) CHECK(legal.count(h.source) == 1);
  }
}

TEST_CASE("the Klein copy cues are exact for a lone Q, N and K on every cell (M33)",
          "[unit][app]") {
  // The Klein audit's sweep (M33 review): a lone piece on each cell, selected with the
  // tiled view on. Every target cue names a legal target; its drawn displacement, walked
  // with the engine's own transport, lands on the cued cell; and no legal target that an
  // in-ring straight route reaches goes without a cue. 4700 cues sit on copies.
  auto probe = open("klein");
  const VariantSpec& v = probe->variant();
  const int nx = static_cast<int>(v.dims.extent(0)),
            nz = static_cast<int>(v.dims.extent(1));
  int onCopy = 0, extra = 0, wrong = 0, missingInRing = 0;
  for (const char sym : {'Q', 'N', 'K'}) {
    for (CellId c = 0; c < v.dims.cellCount(); ++c) {
      const Coord co = v.dims.toCoord(c);
      std::string fen;
      for (int r = nz - 1; r >= 0; --r) {
        if (r != co.c[1]) {
          fen += "8";
        } else {
          if (co.c[0] > 0) fen += std::to_string(co.c[0]);
          fen += sym;
          if (co.c[0] < nx - 1) fen += std::to_string(nx - 1 - co.c[0]);
        }
        if (r > 0) fen += "/";
      }
      fen += " w - - 0 1";
      auto s = open("klein");
      REQUIRE(s->loadFen(fen).has_value());
      s->setAdjacent(on());
      click(*s, c);
      const auto copies =
          view::adjacentCopies(s->variant(), s->viewConfig(), view::kAdjacentRings);
      const auto placeOf = [&](CellId id) {
        for (const auto& p : s->placements())
          if (p.cell == id) return p;
        FAIL("no placement");
        return view::Placement{};
      };
      const view::Placement from = placeOf(c);
      std::set<CellId> legal, cued;
      for (const Move& m : s->game().legalMoves())
        if (m.from == c) legal.insert(m.to);
      for (const view::CopyHighlight& h : s->copyHighlights()) {
        if (!h.target) continue;
        cued.insert(h.source);
        if (!legal.count(h.source)) {
          ++extra;
          continue;
        }
        const view::AdjacentCopy* copy = nullptr;
        for (const auto& cp : copies)
          if (cp.stepU == h.stepU && cp.stepV == h.stepV) copy = &cp;
        REQUIRE(copy != nullptr);
        if (h.stepU || h.stepV) ++onCopy;
        const view::Placement at = view::copyPlacement(
            *copy, placeOf(view::copyLocalCell(*copy, h.source, s->variant())),
            s->variant(), s->viewConfig());
        int dx = static_cast<int>(std::lround(at.x - from.x));
        int dy = static_cast<int>(std::lround(at.y - from.y));
        const bool knight = (std::abs(dx) == 1 && std::abs(dy) == 2) ||
                            (std::abs(dx) == 2 && std::abs(dy) == 1);
        int n = std::max(std::abs(dx), std::abs(dy));
        int sx = (dx > 0) - (dx < 0), sy = (dy > 0) - (dy < 0);
        if (knight) {
          sx = dx;
          sy = dy;
          n = 1;
        } else if (!(dx == 0 || dy == 0 || std::abs(dx) == std::abs(dy))) {
          ++wrong;
          continue;
        }
        std::array<std::int16_t, kMaxDims> vec{};
        vec[0] = static_cast<std::int16_t>(sx);
        vec[1] = static_cast<std::int16_t>(sy);
        Walker w = v.geom.start(c, Direction::make(vec, 2));
        for (int k = 0; k < n; ++k) v.geom.step(w);
        if (w.cell != h.source) ++wrong;
      }
      for (CellId t : legal) {
        if (cued.count(t)) continue;
        bool inRing = false;
        for (int ddx = -1; ddx <= 1 && !inRing; ++ddx) {
          for (int ddy = -1; ddy <= 1 && !inRing; ++ddy) {
            if (!ddx && !ddy) continue;
            std::array<std::int16_t, kMaxDims> vv{};
            vv[0] = static_cast<std::int16_t>(ddx);
            vv[1] = static_cast<std::int16_t>(ddy);
            Walker w = v.geom.start(c, Direction::make(vv, 2));
            for (int k = 1; k <= 30; ++k) {
              v.geom.step(w);
              const int ex = co.c[0] + ddx * k, ey = co.c[1] + ddy * k;
              if (ex < -nx || ex >= 2 * nx || ey < -nz || ey >= 2 * nz) break;
              if (w.cell == t && (sym == 'Q' || k == 1)) inRing = true;
            }
          }
        }
        if (inRing) ++missingInRing;
      }
    }
  }
  CHECK(extra == 0);
  CHECK(wrong == 0);
  CHECK(missingInRing == 0);
  CHECK(onCopy == 4700);
}
