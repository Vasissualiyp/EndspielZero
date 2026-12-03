// SPDX-License-Identifier: GPL-3.0-or-later
//
// The tiled view draws a board's neighbours through its glued edges. These tests pin the
// one thing that makes the picture honest: what a copy shows across an edge is what the
// engine says is across that edge.
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "io/fen.hpp"
#include "support/variants.hpp"
#include "view/adjacent.hpp"
#include "view/snapshot.hpp"

using namespace cb;
using namespace cb::view;

namespace {

const AdjacentCopy* find(const std::vector<AdjacentCopy>& cs, int u, int v) {
  for (const AdjacentCopy& c : cs)
    if (c.stepU == u && c.stepV == v) return &c;
  return nullptr;
}

std::vector<AdjacentCopy> copiesOf(const VariantSpec& v, int rings) {
  return adjacentCopies(v, ViewConfig::forBoard(v.dims), rings);
}

}  // namespace

TEST_CASE("a cylinder repeats along its glued axis only", "[unit][view]") {
  const VariantSpec v = test::loadAny("cylinder");
  const auto one = copiesOf(v, 1);
  REQUIRE(one.size() == 3);
  CHECK(find(one, 0, 0) != nullptr);
  CHECK(find(one, -1, 0) != nullptr);
  CHECK(find(one, 1, 0) != nullptr);

  const auto two = copiesOf(v, 2);
  REQUIRE(two.size() == 5);
  // Farthest first, so translucent rings blend correctly; the centre is last.
  for (std::size_t i = 1; i < two.size(); ++i) CHECK(two[i - 1].order >= two[i].order);
  CHECK(two.back().order == 0);
  CHECK(two.back().stepU == 0);
  CHECK(two.front().order == 2);

  const AdjacentCopy* right = find(one, 1, 0);
  REQUIRE(right != nullptr);
  CHECK(right->order == 1);
  // A translation gluing: the copy shows the same cell, so the seams cancel the shift.
  CHECK(right->viaSeams.isIdentity());
  for (int j = 0; j < v.dims.extent(1); ++j) {
    const Coord local = Coord::of({2, j});
    CHECK(right->viaSeams.applyToCoord(local) == local);
    CHECK(sourceCell(*right, v.dims.toCell(local), v) == v.dims.toCell(local));
  }
  CHECK(find(one, 0, 0)->viaSeams.isIdentity());
}

TEST_CASE("a torus repeats in the plane", "[unit][view]") {
  const VariantSpec v = test::loadAny("torus8");
  CHECK(copiesOf(v, 1).size() == 9);
  CHECK(copiesOf(v, 2).size() == 25);
  CHECK(copiesOf(v, 3).size() == 49);
  for (const AdjacentCopy& c : copiesOf(v, 2)) {
    CHECK(c.order == std::max(std::abs(c.stepU), std::abs(c.stepV)));
    CHECK(c.viaSeams.reversesOrientation() == false);
  }
}

TEST_CASE("a mobius copy is rank-reversed, and two files on is the centre again",
          "[unit][view]") {
  const VariantSpec v = test::loadAny("mobius_files");
  const auto cs = copiesOf(v, 2);
  REQUIRE(cs.size() == 5);
  const std::int16_t ny = v.dims.extent(1);
  for (int u : {-1, 1}) {
    const AdjacentCopy* c = find(cs, u, 0);
    REQUIRE(c != nullptr);
    CHECK(c->viaSeams.reversesOrientation());
    const CellId local = v.dims.toCell(Coord::of({3, 1}));
    const Coord src = v.dims.toCoord(sourceCell(*c, local, v));
    CHECK(src.c[0] == 3);
    CHECK(src.c[1] == ny - 1 - 1);
  }
  for (int u : {-2, 2}) {
    const AdjacentCopy* c = find(cs, u, 0);
    REQUIRE(c != nullptr);
    CHECK_FALSE(c->viaSeams.reversesOrientation());
    const CellId local = v.dims.toCell(Coord::of({3, 1}));
    CHECK(sourceCell(*c, local, v) == local);
  }
}

TEST_CASE("a klein bottle flips across its twisted axis", "[unit][view]") {
  const VariantSpec v = test::loadAny("klein8");
  const auto cs = copiesOf(v, 1);
  REQUIRE(cs.size() == 9);
  const std::int16_t nx = v.dims.extent(0);
  const AdjacentCopy* up = find(cs, 0, 1);
  REQUIRE(up != nullptr);
  CHECK(up->viaSeams.reversesOrientation());
  const Coord src = v.dims.toCoord(sourceCell(*up, v.dims.toCell(Coord::of({2, 5})), v));
  CHECK(src.c[0] == nx - 1 - 2);
  CHECK(src.c[1] == 5);
  CHECK(find(cs, 1, 0)->viaSeams.reversesOrientation() == false);
}

TEST_CASE("boards with no periodic drawn face, or too many axes, have no copies",
          "[unit][view]") {
  for (const char* name : {"standard", "mirrorbox", "cube5", "hyper4", "t6", "torus3d"}) {
    CAPTURE(name);
    CHECK(copiesOf(test::loadAny(name), 2).empty());
  }
}

TEST_CASE("copyPlacement shifts by the board's own extent and shows the source cell",
          "[unit][view]") {
  const VariantSpec v = test::loadAny("mobius_files");
  const ViewConfig cfg = ViewConfig::forBoard(v.dims);
  const auto cs = adjacentCopies(v, cfg, 1);
  const AdjacentCopy* right = find(cs, 1, 0);
  REQUIRE(right != nullptr);
  Placement central;
  central.cell = v.dims.toCell(Coord::of({2, 1}));
  central.x = 2;
  central.y = 1;
  central.z = 0.5f;
  central.slice = 3;
  const Placement p = copyPlacement(*right, central, v, cfg);
  CHECK(p.x == 2 + static_cast<float>(v.dims.extent(0)));
  CHECK(p.y == 1);
  CHECK(p.z == 0.5f);
  CHECK(p.slice == 3);
  CHECK(p.cell == sourceCell(*right, central.cell, v));
  CHECK(p.cell != central.cell);
}

TEST_CASE("the picture and the engine agree about what is across an edge",
          "[property][view]") {
  int checked = 0;
  for (const auto& entry :
       std::filesystem::directory_iterator(test::repoRoot() / "variants")) {
    if (entry.path().extension() != ".toml") continue;
    const VariantSpec v = test::loadAny(entry.path().stem().string());
    const ViewConfig cfg = ViewConfig::forBoard(v.dims);
    const auto cs = adjacentCopies(v, cfg, 1);
    if (cs.empty()) continue;
    CAPTURE(entry.path().stem().string());
    ++checked;
    const DimSpec& d = v.dims;
    for (CellId cell = 0; cell < d.cellCount(); ++cell) {
      const Coord c = d.toCoord(cell);
      // Every one-cell step, orthogonal and diagonal, that leaves the board on a drawn
      // axis.
      for (int du = -1; du <= 1; ++du) {
        for (int dv = -1; dv <= 1; ++dv) {
          if (du == 0 && dv == 0) continue;
          const int qu = c.c[cfg.screenAxes[0]] + du;
          const int qv = c.c[cfg.screenAxes[1]] + dv;
          const int nu = d.extent(cfg.screenAxes[0]);
          const int nv = d.extent(cfg.screenAxes[1]);
          const int su = qu < 0 ? -1 : (qu >= nu ? 1 : 0);
          const int sv = qv < 0 ? -1 : (qv >= nv ? 1 : 0);
          if (su == 0 && sv == 0) continue;
          std::array<std::int16_t, kMaxDims> vec{};
          vec[cfg.screenAxes[0]] = static_cast<std::int16_t>(du);
          vec[cfg.screenAxes[1]] = static_cast<std::int16_t>(dv);
          Walker w = v.geom.start(cell, Direction::make(vec, d.dims()));
          const bool engine = v.geom.step(w);
          const AdjacentCopy* copy = find(cs, su, sv);
          if (copy == nullptr) {
            // No copy there: the engine must not carry the step across either.
            CHECK_FALSE(engine);
            continue;
          }
          REQUIRE(engine);
          Coord local = c;
          local.c[cfg.screenAxes[0]] = static_cast<std::int16_t>(qu - su * nu);
          local.c[cfg.screenAxes[1]] = static_cast<std::int16_t>(qv - sv * nv);
          CHECK(sourceCell(*copy, d.toCell(local), v) == w.cell);
        }
      }
    }
  }
  CHECK(checked >= 4);
}

// M22.2/M26.4: the drawing's shared rules - the projector's per-cell strength, the
// instance budget, and the flat tokens - are pure here so the 3-D board and the flat
// tokens cannot disagree.

TEST_CASE("the projector falls off as inverse-square Euclidean distance (M26.7b)",
          "[unit][view]") {
  const VariantSpec v = test::loadAny("torus8");
  const ViewConfig cfg = ViewConfig::forBoard(v.dims);
  const auto central = layout(v.dims, cfg);
  const BoardEdge edge = boardEdge(central);
  REQUIRE(edge.maxX > edge.minX);

  // I(d) = 1 / (1 + (d / 3)^2), sampled at each cell centre. Unlike M26.4's ramp there
  // is no far clamp: every farther cell is dimmer, including cells beyond this ring.
  const auto intensity = [](float d) { return 1.0f / (1.0f + (d / 3.0f) * (d / 3.0f)); };
  CHECK(projectionStrength(0.0f, edge) == Catch::Approx(1.0f));
  CHECK(projectionStrength(-3.0f, edge) == Catch::Approx(1.0f));
  CHECK(projectionStrength(0.5f, edge) == Catch::Approx(intensity(0.5f)));
  CHECK(projectionStrength(7.5f, edge) == Catch::Approx(intensity(7.5f)));
  CHECK(projectionStrength(20.0f, edge) == Catch::Approx(intensity(20.0f)));
  float last = projectionStrength(-1.0f, edge);
  for (int i = 0; i <= 300; ++i) {
    const float d = static_cast<float>(i) * 0.1f;
    const float now = projectionStrength(d, edge);
    CHECK(now == Catch::Approx(intensity(d)));
    CHECK(now <= last);
    CHECK(now > 0.0f);
    last = now;
  }

  float sideNearest = 0.0f;
  float sideFarthest = 1.0f;
  float diagonalFarthest = 1.0f;
  for (const AdjacentCopy& copy : adjacentCopies(v, cfg, kAdjacentRings)) {
    if (copy.order == 0) continue;
    for (const Placement& pl : central) {
      const Placement at = copyPlacement(copy, pl, v, cfg);
      const float d = edgeDistance(edge, at.x, at.y);
      const float s = copyStrength(edge, at.x, at.y);
      CHECK(s == Catch::Approx(intensity(d)));
      if (copy.stepU != 0 && copy.stepV != 0) {
        diagonalFarthest = std::min(diagonalFarthest, s);
      } else {
        sideNearest = std::max(sideNearest, s);
        sideFarthest = std::min(sideFarthest, s);
      }
    }
  }
  CHECK(sideNearest == Catch::Approx(intensity(0.5f)));
  CHECK(sideFarthest == Catch::Approx(intensity(7.5f)));
  CHECK(sideNearest > sideFarthest);
  CHECK(sideFarthest > diagonalFarthest);
  CHECK(sideNearest / diagonalFarthest >= 6.0f);
  CHECK(diagonalFarthest == Catch::Approx(intensity(std::hypot(7.5f, 7.5f))));

  // The edge is half a cell beyond the outermost cell centres, and a cell centre inside
  // the board is at distance zero.
  float minX = central.front().x;
  float maxX = central.front().x;
  float minY = central.front().y;
  float maxY = central.front().y;
  for (const Placement& pl : central) {
    minX = std::min(minX, pl.x);
    maxX = std::max(maxX, pl.x);
    minY = std::min(minY, pl.y);
    maxY = std::max(maxY, pl.y);
  }
  CHECK(edge.minX == minX - 0.5f);
  CHECK(edge.maxX == maxX + 0.5f);
  CHECK(edge.minY == minY - 0.5f);
  CHECK(edge.maxY == maxY + 0.5f);
  CHECK(edgeDistance(edge, minX, minY) == 0.0f);
  CHECK(edgeDistance(edge, maxX, maxY) == 0.0f);
  CHECK(std::abs(edgeDistance(edge, maxX + 3.0f, maxY) - 2.5f) < 1e-6f);
  CHECK(std::abs(edgeDistance(edge, maxX + 3.0f, maxY + 4.0f) -
                 std::hypot(2.5f, 3.5f)) < 1e-5f);
}

TEST_CASE("the projector only throws light past the board's edge", "[unit][view]") {
  const VariantSpec v = test::loadAny("torus8");
  const ViewConfig cfg = ViewConfig::forBoard(v.dims);
  const auto central = layout(v.dims, cfg);
  const BoardEdge edge = boardEdge(central);

  // The aperture: a copy cell (or the piece on it) is completely hidden while it is over
  // the main board, and fully visible once it is half a cell beyond the board's edge. So
  // the arrival grows the copies *out of* the edge instead of painting them over the
  // board the player is looking at (M26.4 round 1).
  CHECK(projectionMask(edge, 0.0f, 0.0f) == 0.0f);
  CHECK(projectionMask(edge, edge.minX + 2.0f, edge.minY + 2.0f) == 0.0f);
  CHECK(projectionMask(edge, edge.maxX, edge.maxY) == 0.0f);
  CHECK(projectionMask(edge, edge.maxX + 0.5f, edge.maxY) == 1.0f);
  CHECK(projectionMask(edge, edge.maxX + 3.0f, edge.maxY - 2.0f) == 1.0f);
  float last = 0.0f;
  for (int i = 0; i <= 100; ++i) {
    const float d = static_cast<float>(i) * 0.01f;
    const float now = projectionMask(edge, edge.maxX + d, edge.maxY);
    CHECK(now >= last);
    CHECK(now >= 0.0f);
    CHECK(now <= 1.0f);
    last = now;
  }

  // Every settled copy cell already sits at least half a cell outside the board, so the
  // aperture never dims the steady picture - it is exactly the arrival that it shapes.
  for (const AdjacentCopy& copy : adjacentCopies(v, cfg, kAdjacentRings)) {
    if (copy.order == 0) continue;
    for (const Placement& pl : central) {
      const Placement at = copyPlacement(copy, pl, v, cfg);
      CHECK(projectionMask(edge, at.x, at.y) == 1.0f);
    }
  }

  // On the way in, no drawn copy cell is ever over the board: the mask is zero exactly
  // where the cell's own centre is still inside the footprint.
  for (int i = 1; i < 100; ++i) {
    const float amount = static_cast<float>(i) / 100.0f;
    CAPTURE(amount);
    for (const AdjacentCopy& copy : adjacentCopies(v, cfg, kAdjacentRings)) {
      if (copy.order == 0) continue;
      for (const Placement& pl : central) {
        const Placement at = copyPlacement(copy, pl, v, cfg, amount);
        const float alpha =
            adjacentReveal(amount, copy.order) * projectionMask(edge, at.x, at.y);
        if (edgeDistance(edge, at.x, at.y) <= 0.0f) CHECK(alpha == 0.0f);
        CHECK(alpha <= 1.0f);
      }
    }
  }
}

TEST_CASE("a copy keeps the exact cue colour before hologram shading (M26.7b)",
          "[unit][view]") {
  // M26.4 lifted and clamped colours, which saturated every cream square and hid the
  // falloff. The copy now carries the main board's colour unchanged; its shader supplies
  // the light, and I(d) is applied only afterwards.
  for (const view::Theme& t : {view::Theme::console(), view::Theme::manifold()}) {
    for (const view::Rgba& c : {t.boardLight, t.boardDark, t.whitePiece, t.blackPiece,
                                t.ember, t.moss, t.blood, t.peek}) {
      const view::Rgba projected = projectedLight(c);
      CHECK(projected.r == c.r);
      CHECK(projected.g == c.g);
      CHECK(projected.b == c.b);
      CHECK(projected.a == c.a);
    }
  }
}

TEST_CASE("the tiled view is drawn off the shape only", "[unit][view]") {
  CHECK(adjacentDrawn(true, false));
  CHECK_FALSE(adjacentDrawn(true, true));
  CHECK_FALSE(adjacentDrawn(false, false));
}

TEST_CASE("the instance budget drops whole outer rings, never a partial one",
          "[unit][view]") {
  const VariantSpec v = test::loadAny("torus8");
  const auto three = copiesOf(v, 3);
  REQUIRE(three.size() == 49);
  // Room for every copy but the centre (48 boards): nothing is dropped.
  CHECK(fitAdjacent(three, 10, 48 * 10).size() == 49);
  // One instance short: the whole third ring goes, leaving 25.
  const auto two = fitAdjacent(three, 10, 48 * 10 - 1);
  CHECK(two.size() == 25);
  for (const AdjacentCopy& c : two) CHECK(c.order <= 2);
  // Too little even for the first ring: the centre alone stays.
  const auto none = fitAdjacent(three, 10, 5);
  REQUIRE(none.size() == 1);
  CHECK(none.front().order == 0);
  // The shipped budget (M26.1) is one ring: an 8x8 torus keeps its eight neighbours and
  // the outer rings go as whole rings, never part of one.
  const auto one = fitAdjacent(three, 2 * 64);
  REQUIRE(one.size() == 9);
  for (const AdjacentCopy& c : one) CHECK(c.order <= 1);
  // Given room, the same list keeps all three rings.
  CHECK(fitAdjacent(three, 2 * 64, 49 * 2 * 64).size() == 49);
}

TEST_CASE("flat tokens show the source cell's piece at the copy's place",
          "[unit][view]") {
  const VariantSpec v = test::loadAny("mobius_files");
  const Position pos = Position::startPosition(v);
  const PositionView snap = PositionView::capture(pos);
  const ViewConfig cfg = ViewConfig::forBoard(v.dims);
  const auto central = layout(v.dims, cfg);
  const auto copies = adjacentCopies(v, cfg, 2);
  const auto tokens = adjacentTokens(snap, copies, central, cfg, 1.0f);

  std::size_t occupied = 0;
  for (const Placement& pl : central)
    if (!snap.at(pl.cell).empty()) ++occupied;
  // Four copies (orders 2,1,1,2), each showing every piece once; never the centre.
  REQUIRE(tokens.size() == 4 * occupied);
  const BoardEdge edge = boardEdge(central);
  for (const AdjacentToken& t : tokens) {
    CHECK(t.order >= 1);
    // Each token carries the projector's strength at its own cell, and its opacity is
    // that strength (M26.4: the ring alpha is gone).
    CHECK(t.strength == copyStrength(edge, t.at.x, t.at.y));
    CHECK(t.alpha == t.strength);
    CHECK(t.piece == snap.at(t.at.cell));
    CHECK_FALSE(t.piece.empty());
  }
  // Farthest first, so translucent tokens layer back to front.
  for (std::size_t i = 1; i < tokens.size(); ++i)
    CHECK(tokens[i - 1].order >= tokens[i].order);
  // Each token stands where copyPlacement puts its copy-local cell.
  const AdjacentCopy* right = find(copies, 1, 0);
  REQUIRE(right != nullptr);
  std::size_t onRight = 0;
  for (const Placement& pl : central) {
    const Placement at = copyPlacement(*right, pl, v, cfg);
    if (snap.at(at.cell).empty()) continue;
    const bool found =
        std::any_of(tokens.begin(), tokens.end(), [&](const AdjacentToken& t) {
          return t.at.x == at.x && t.at.y == at.y && t.at.cell == at.cell;
        });
    CHECK(found);
    ++onRight;
  }
  CHECK(onRight == occupied);

  // The reveal scales every alpha; zero draws nothing; a skipped cell is left out.
  const auto half = adjacentTokens(snap, copies, central, cfg, 0.5f);
  REQUIRE(half.size() == tokens.size());
  for (std::size_t i = 0; i < half.size(); ++i) {
    CHECK(std::abs(half[i].alpha - 0.5f * tokens[i].alpha) < 1e-6f);
    CHECK(half[i].strength == tokens[i].strength);
  }
  CHECK(adjacentTokens(snap, copies, central, cfg, 0.0f).empty());
  const CellId moving = central.front().cell;
  REQUIRE_FALSE(snap.at(moving).empty());
  CHECK(adjacentTokens(snap, copies, central, cfg, 1.0f, moving).size() ==
        4 * (occupied - 1));

  PositionView cued = snap;
  cued.setSelected(moving);
  const auto selected = adjacentTokens(cued, copies, central, cfg, 1.0f);
  int selectedCopies = 0;
  for (const AdjacentToken& token : selected) {
    if (token.at.cell != moving) {
      CHECK(token.alpha == token.strength);
      continue;
    }
    ++selectedCopies;
    CHECK(token.alpha == std::max(token.strength, kProjectionCueFloor));
  }
  CHECK(selectedCopies == 4);
}

TEST_CASE("a tiled route names every step and its board, not only its target (M26.7b)",
          "[unit][view]") {
  const VariantSpec v = test::loadAny("torus8");
  const ViewConfig cfg = ViewConfig::forBoard(v.dims);
  const auto central = layout(v.dims, cfg);
  const auto copies = adjacentCopies(v, cfg, kAdjacentRings);
  auto pos = fromFen(v, "RP5P/P7/8/8/8/8/8/8 w - - 0 1");
  REQUIRE(pos.has_value());
  Move move;
  move.from = v.dims.toCell(Coord::of({0, 7}));
  move.to = v.dims.toCell(Coord::of({0, 2}));
  const MovePath path = tracePath(v, *pos, v.findPiece("rook"), Color::White, move);
  const TiledPath tiled = tiledPath(v, cfg, copies, central, path);
  REQUIRE(tiled.onCopy());
  REQUIRE(tiled.cues.size() == 3);
  CHECK(tiled.cues[0].stepU == 0);
  CHECK(tiled.cues[0].stepV == 1);
  CHECK(tiled.cues[0].source == v.dims.toCell(Coord::of({0, 0})));
  CHECK_FALSE(tiled.cues[0].target);
  CHECK(tiled.cues[1].source == v.dims.toCell(Coord::of({0, 1})));
  CHECK_FALSE(tiled.cues[1].target);
  CHECK(tiled.cues[2].stepU == 0);
  CHECK(tiled.cues[2].stepV == 1);
  CHECK(tiled.cues[2].source == move.to);
  CHECK(tiled.cues[2].target);
}

// M26.4 the arrival: the copies grow out of the main board's edges as the projector
// warms up, and never come from beyond the frame.

TEST_CASE("an arriving copy grows out of the main board and lands exactly home",
          "[unit][view]") {
  const VariantSpec v = test::loadAny("torus8");
  const ViewConfig cfg = ViewConfig::forBoard(v.dims);
  const auto central = layout(v.dims, cfg);
  const auto copies = adjacentCopies(v, cfg, kAdjacentRings);
  for (const AdjacentCopy& c : copies) {
    CAPTURE(c.stepU, c.stepV);
    for (const Placement& pl : central) {
      const Placement home = copyPlacement(c, pl, v, cfg);
      const Placement arrived = copyPlacement(c, pl, v, cfg, 1.0f);
      CHECK(arrived.x == home.x);
      CHECK(arrived.y == home.y);
      CHECK(arrived.cell == home.cell);
      // At the start of the arrival the copy is still on the main board itself: offset
      // zero, not twelve boards out.
      const Placement start = copyPlacement(c, pl, v, cfg, 0.0f);
      CHECK(start.x == pl.x);
      CHECK(start.y == pl.y);
      CHECK(start.z == pl.z);
      CHECK(start.cell == home.cell);
      // It only ever travels outwards from the board, never past its place.
      const float reach = std::hypot(home.x - pl.x, home.y - pl.y);
      float last = 0.0f;
      for (int i = 0; i <= 100; ++i) {
        const float a = static_cast<float>(i) / 100.0f;
        const Placement now = copyPlacement(c, pl, v, cfg, a);
        const float out = std::hypot(now.x - pl.x, now.y - pl.y);
        CHECK(out >= last);
        CHECK(out <= reach + 1e-4f);
        CHECK(now.z == pl.z);
        last = out;
      }
    }
  }
}

TEST_CASE("an arriving copy's strength rises from nothing to its cell's share",
          "[unit][view]") {
  const VariantSpec v = test::loadAny("torus8");
  const ViewConfig cfg = ViewConfig::forBoard(v.dims);
  const auto central = layout(v.dims, cfg);
  const BoardEdge edge = boardEdge(central);
  for (int order = 1; order <= 3; ++order) {
    CAPTURE(order);
    // The projector is cold at zero and exactly on at one.
    CHECK(adjacentReveal(0.0f, order) == 0.0f);
    CHECK(adjacentReveal(1.0f, order) == 1.0f);
    float last = -1.0f;
    for (int i = 0; i <= 100; ++i) {
      const float e = adjacentReveal(static_cast<float>(i) / 100.0f, order);
      CHECK(e >= last);
      CHECK(e <= 1.0f);
      last = e;
    }
  }
  // A cell's opacity on the way in is its reveal times its own strength, so a side copy
  // touching the board is stronger than a diagonal copy's far corner - the projector's
  // falloff, not a ring's.
  const CellId corner = v.dims.toCell(Coord::of({0, 0}));
  const auto ring = adjacentCopies(v, cfg, kAdjacentRings);
  const AdjacentCopy* diag = find(ring, 1, 1);
  const AdjacentCopy* side = find(ring, 1, 0);
  REQUIRE(diag != nullptr);
  REQUIRE(side != nullptr);
  const Placement farHome = copyPlacement(*diag, central[corner], v, cfg);
  const Placement sideHome = copyPlacement(*side, central[corner], v, cfg);
  CHECK(copyStrength(edge, farHome.x, farHome.y) <
        copyStrength(edge, sideHome.x, sideHome.y));
  const float strength = copyStrength(edge, sideHome.x, sideHome.y);
  CHECK(adjacentReveal(0.5f, 1) * strength < strength);
}

TEST_CASE("an outer ring never starts arriving before the ring inside it",
          "[unit][view]") {
  for (int order = 1; order < 3; ++order) {
    CAPTURE(order);
    float startInner = -1.0f;
    float startOuter = -1.0f;
    for (int i = 0; i <= 1000; ++i) {
      const float a = static_cast<float>(i) / 1000.0f;
      const float inner = adjacentReveal(a, order);
      const float outer = adjacentReveal(a, order + 1);
      CHECK(outer <= inner);
      if (startInner < 0.0f && inner > 0.0f) startInner = a;
      if (startOuter < 0.0f && outer > 0.0f) startOuter = a;
    }
    CHECK(startOuter > startInner);
  }
  CHECK(adjacentReveal(0.5f, 0) == 1.0f);
  CHECK(adjacentReveal(1.0f, 3) == 1.0f);
}

TEST_CASE("an arriving copy's cells each ride their own share of the step", "[unit][view]") {
  const VariantSpec v = test::loadAny("torus8");
  const ViewConfig cfg = ViewConfig::forBoard(v.dims);
  const auto central = layout(v.dims, cfg);
  const auto copies = adjacentCopies(v, cfg, kAdjacentRings);
  for (const AdjacentCopy& c : copies) {
    CAPTURE(c.stepU, c.stepV);
    const Placement home = copyPlacement(c, central.front(), v, cfg);
    const Placement arrived = copyPlacement(c, central.front(), v, cfg, 1.0f);
    CHECK(arrived.x == home.x);
    CHECK(arrived.y == home.y);
    CHECK(arrived.cell == home.cell);
    // One number for the copy: at `amount` every cell is `e` of the way out, a corner
    // copy along its own diagonal, and the whole copy grows as one piece.
    const Placement mid = copyPlacement(c, central.front(), v, cfg, 0.5f);
    const float e = adjacentReveal(0.5f, c.order);
    CHECK(std::abs(mid.x - central.front().x -
                   e * (home.x - central.front().x)) < 1e-4f);
    CHECK(std::abs(mid.y - central.front().y -
                   e * (home.y - central.front().y)) < 1e-4f);
    CHECK(mid.z == home.z);
  }
}

TEST_CASE("arriving flat tokens follow their copy in and fade with it", "[unit][view]") {
  const VariantSpec v = test::loadAny("torus8");
  const Position pos = Position::startPosition(v);
  const PositionView snap = PositionView::capture(pos);
  const ViewConfig cfg = ViewConfig::forBoard(v.dims);
  const auto central = layout(v.dims, cfg);
  const auto copies = adjacentCopies(v, cfg, kAdjacentRings);
  const BoardEdge edge = boardEdge(central);
  // Arrived, they are exactly the steady tokens.
  const auto steady = adjacentTokens(snap, copies, central, cfg, 1.0f);
  const auto home = arrivingTokens(snap, copies, central, cfg, 1.0f);
  REQUIRE(home.size() == steady.size());
  for (std::size_t i = 0; i < home.size(); ++i) {
    CHECK(home[i].at.x == steady[i].at.x);
    CHECK(home[i].at.y == steady[i].at.y);
    CHECK(home[i].alpha == steady[i].alpha);
    CHECK(home[i].strength == steady[i].strength);
  }
  CHECK(arrivingTokens(snap, copies, central, cfg, 0.0f).empty());
  // Mid-way the projector is warming up: each token is out on its copy's way in, at its
  // own cell's strength scaled by the reveal - never beyond the settled token - and a
  // token still over the main board is not drawn at all (the same aperture as the
  // renderer's copies).
  const auto mid = arrivingTokens(snap, copies, central, cfg, 0.5f);
  REQUIRE_FALSE(mid.empty());
  CHECK(mid.size() < steady.size());
  const auto placementOf = [&](CellId cell) {
    for (const Placement& pl : central)
      if (pl.cell == cell) return pl;
    FAIL("no such central cell");
    return central.front();
  };
  for (const AdjacentToken& t : mid) {
    CHECK(edgeDistance(edge, t.at.x, t.at.y) > 0.0f);
    CHECK(std::abs(t.alpha - adjacentReveal(0.5f, t.order) * t.strength *
                                 projectionMask(edge, t.at.x, t.at.y)) < 1e-6f);
    CHECK(t.alpha > 0.0f);
    CHECK(t.alpha < t.strength);
    const Placement pl = placementOf(t.at.cell);
    const float e = adjacentReveal(0.5f, t.order);
    const float homeX = pl.x + (t.at.x - pl.x) / e;
    const float homeY = pl.y + (t.at.y - pl.y) / e;
    CHECK(t.strength == copyStrength(edge, homeX, homeY));
  }
  for (std::size_t i = 1; i < mid.size(); ++i) CHECK(mid[i - 1].order >= mid[i].order);
}

TEST_CASE("the reveal eases in on switch-on and out again on switch-off",
          "[unit][view]") {
  constexpr float kDt = 1.0f / 60.0f;
  // Launched with the switch already on: arrived, no replay.
  AdjacentReveal r{1.0f, false, true};
  r = advanceAdjacentReveal(r, true, kDt, 1.0f);
  CHECK(r.formed == 1.0f);
  CHECK_FALSE(r.leaving);

  // Off and settled (the default reveal of 1 is not drawn while off), then on: the
  // copies start on the main board and grow out of it.
  r = AdjacentReveal{1.0f, false, false};
  r = advanceAdjacentReveal(r, false, kDt, 1.0f);
  CHECK_FALSE(r.leaving);
  CHECK(r.formed == 0.0f);
  // A zero step only takes the flip in: on from fully off is on the board, not drawn yet.
  const AdjacentReveal flipped = advanceAdjacentReveal(r, true, 0.0f, 1.0f);
  CHECK(flipped.formed == 0.0f);
  CHECK(flipped.wasOn);
  r = advanceAdjacentReveal(r, true, kDt, 1.0f);
  CHECK(r.formed > 0.0f);
  CHECK(r.formed < 0.1f);
  int frames = 0;
  while (r.formed < 1.0f && frames < 600) {
    r = advanceAdjacentReveal(r, true, kDt, 1.0f);
    ++frames;
  }
  CHECK(r.formed == 1.0f);
  // Half a second at speed 1, as the shape morph.
  CHECK(frames < 40);

  // Off: they leave, still drawn until the reveal reaches zero. A zero step already
  // marks them leaving, so the flip's own frame still draws them.
  CHECK(advanceAdjacentReveal(r, false, 0.0f, 1.0f).leaving);
  CHECK(advanceAdjacentReveal(r, false, 0.0f, 1.0f).formed == 1.0f);
  r = advanceAdjacentReveal(r, false, kDt, 1.0f);
  CHECK(r.leaving);
  CHECK(r.formed < 1.0f);
  const float leavingAt = r.formed;
  // Reversed mid-way: on again continues from where it is, not from infinity.
  r = advanceAdjacentReveal(r, true, kDt, 1.0f);
  CHECK(r.formed > leavingAt);
  CHECK_FALSE(r.leaving);
  r = advanceAdjacentReveal(r, false, kDt, 1.0f);
  frames = 0;
  while (r.leaving && frames < 600) {
    r = advanceAdjacentReveal(r, false, kDt, 1.0f);
    ++frames;
  }
  CHECK(r.formed == 0.0f);
  CHECK_FALSE(r.leaving);
  // Faster with the shared speed setting.
  const AdjacentReveal slow = advanceAdjacentReveal({0.0f, false, true}, true, kDt, 1.0f);
  const AdjacentReveal fast = advanceAdjacentReveal({0.0f, false, true}, true, kDt, 2.0f);
  CHECK(fast.formed > slow.formed);
}

TEST_CASE("leaving copies are still drawn, and never on the shape", "[unit][view]") {
  CHECK(adjacentDrawn(true, false, false));
  CHECK(adjacentDrawn(false, true, false));
  CHECK_FALSE(adjacentDrawn(false, false, false));
  CHECK_FALSE(adjacentDrawn(true, true, true));
}

TEST_CASE("the far plane reaches every copy in its place (M22.6)", "[unit][view]") {
  for (const char* name : {"torus8", "cylinder", "klein8"}) {
    CAPTURE(name);
    const VariantSpec v = test::loadAny(name);
    const ViewConfig cfg = ViewConfig::forBoard(v.dims);
    const auto central = layout(v.dims, cfg);
    OrbitCamera cam;
    cam.target = {3.5f, 3.5f, 0.0f};
    cam.distance = 20.0f;
    cam.pitch = 0.3f;
    cam.farZ = 60.0f;
    for (int rings = 1; rings <= 3; ++rings) {
      CAPTURE(rings);
      const float far = adjacentFarZ(cam, central, v, cfg, rings);
      CHECK(far >= cam.farZ);
      const Vec3 eye = cam.eye();
      for (const AdjacentCopy& c : adjacentCopies(v, cfg, rings)) {
        for (const Placement& pl : central) {
          const Placement at = copyPlacement(c, pl, v, cfg);
          const float d = std::hypot(at.x - eye.x, at.y - eye.y, at.z + 1.0f - eye.z);
          CHECK(d < far);
        }
      }
    }
  }
  // No copies, no change: the plain board keeps its framed far plane.
  const VariantSpec standard = test::loadAny("standard");
  const ViewConfig cfg = ViewConfig::forBoard(standard.dims);
  OrbitCamera cam;
  cam.farZ = 60.0f;
  CHECK(adjacentFarZ(cam, layout(standard.dims, cfg), standard, cfg, 2) == 60.0f);
}

TEST_CASE("the tiled view draws exactly one ring, and all of it or none (M26.1)",
          "[unit][view]") {
  // M26.1: the copies are a projection from the main board, so there is only ever the
  // ring that touches it - eight neighbours on a torus or a Klein bottle, two on a
  // cylinder or a Möbius band. No caller chooses.
  CHECK(kAdjacentRings == 1);
  struct Glued {
    const char* name;
    std::size_t boards;  // the centre plus its ring
  };
  for (const Glued& g : {Glued{"cylinder", 3}, Glued{"mobius_files", 3}, Glued{"torus8", 9},
                         Glued{"klein8", 9}, Glued{"atomic_torus8", 9}}) {
    CAPTURE(g.name);
    const VariantSpec v = test::loadAny(g.name);
    const ViewConfig cfg = ViewConfig::forBoard(v.dims);
    const auto copies = adjacentCopies(v, cfg, kAdjacentRings);
    REQUIRE(copies.size() == g.boards);
    for (const AdjacentCopy& c : copies) CHECK(c.order <= 1);
    CHECK(copies.back().order == 0);
    // One ring at two instances per cell fits the budget whole: nothing is dropped.
    const auto fitted = fitAdjacent(copies, 2 * v.dims.cellCount());
    CHECK(fitted.size() == copies.size());
  }
  // One ring costs at most 16 instances per board cell: eight boards, a cell and a piece
  // each. The budget covers a 128-cell board's ring exactly and drops all of a larger
  // one's - with one ring, "never part of a ring" is all or nothing.
  CHECK(kAdjacentMaxInstances == 16u * 128u);
  const auto ring = copiesOf(test::loadAny("torus8"), 1);
  CHECK(fitAdjacent(ring, 2 * 128).size() == ring.size());
  const auto dropped = fitAdjacent(ring, 2 * 129);
  REQUIRE(dropped.size() == 1);
  CHECK(dropped.front().order == 0);
}

TEST_CASE("the tiled view's leave has a stated length (M26.2)", "[unit][view]") {
  // The copies leave at the pace their reveal eases (`advanceFormMorph`: one unit of
  // reveal per `kFormMorphRate * formSpeed` seconds), so a stow can wait exactly that
  // long before the board goes home. Half a second at the shipped speed.
  CHECK(adjacentLeaveSeconds(1.0f) == Catch::Approx(0.5f));
  CHECK(adjacentLeaveSeconds(2.0f) == Catch::Approx(0.25f));
  CHECK(adjacentLeaveSeconds(0.25f) == Catch::Approx(2.0f));
  CHECK(adjacentLeaveSeconds(4.0f) < adjacentLeaveSeconds(1.0f));
  // A zero or negative speed is the engine's clamp away from a divide by zero, not an
  // infinite wait.
  CHECK(std::isfinite(adjacentLeaveSeconds(0.0f)));
  CHECK(adjacentLeaveSeconds(0.0f) > 0.0f);
}

// M26.3: the legal moves shown through the seams. A move that crosses an edge is drawn
// where it actually goes - on the copy the route travels into - so a queen sent "to the
// back" has her target in front of the player, not only on the central board. The route
// through the tiled plane is a pure function of the path the engine traced, so the
// highlight and the animation cannot disagree with the engine about the gluing.

namespace {

Move moveOf(const VariantSpec& v, std::initializer_list<int> from,
            std::initializer_list<int> to) {
  Move m;
  m.from = v.dims.toCell(Coord::of(from));
  m.to = v.dims.toCell(Coord::of(to));
  return m;
}

Position positionOf(const VariantSpec& v, const char* fen) {
  auto p = fromFen(v, fen);
  REQUIRE(p.has_value());
  return std::move(*p);
}

MovePath traced(const VariantSpec& v, const char* fen, const char* type,
                std::initializer_list<int> from, std::initializer_list<int> to) {
  return tracePath(v, positionOf(v, fen), v.findPiece(type), Color::White,
                   moveOf(v, from, to));
}

const Placement* placedAt(const std::vector<Placement>& ps, CellId cell) {
  for (const Placement& p : ps)
    if (p.cell == cell) return &p;
  return nullptr;
}

}  // namespace

TEST_CASE("a seam crossing route is drawn into the copy it travels into", "[unit][view]") {
  struct Case {
    const char* variant;
    const char* fen;
    const char* piece;
    std::array<int, 2> from;
    std::array<int, 2> to;
    int stepU;
    int stepV;
    std::array<int, 2> local;  ///< the copy-local cell the flight lands on
  };
  // The destination of each move is the engine's own: a Mobius seam mirrors the rank and
  // a Klein seam mirrors the file, so the target of a step out of the edge is not the
  // cell "next to" the mover in board coordinates - which is the whole reason the route
  // is traced rather than guessed.
  const Case cases[] = {
      {"cylinder", "8/8/8/8/8/8/8/7R w - - 0 1", "rook", {7, 0}, {0, 0}, 1, 0, {0, 0}},
      {"torus8", "R7/8/8/8/8/8/8/8 w - - 0 1", "rook", {0, 7}, {0, 0}, 0, 1, {0, 0}},
      {"mobius_files", "8/8/8/8/7R/8/8/8 w - - 0 1", "rook", {7, 3}, {0, 4}, 1, 0, {0, 3}},
      {"klein8", "3R4/8/8/8/8/8/8/8 w - - 0 1", "rook", {3, 7}, {4, 0}, 0, 1, {3, 0}},
      // A leap crosses the edge in one step, off to one side of the cell it started on.
      {"cylinder", "8/8/8/8/8/8/8/6N1 w - - 0 1", "knight", {6, 0}, {0, 1}, 1, 0, {0, 1}},
  };
  for (const Case& c : cases) {
    CAPTURE(c.variant, int(c.from[0]), int(c.from[1]), int(c.to[0]), int(c.to[1]));
    const VariantSpec v = test::loadAny(c.variant);
    const ViewConfig cfg = ViewConfig::forBoard(v.dims);
    const auto central = layout(v.dims, cfg);
    const auto copies = adjacentCopies(v, cfg, kAdjacentRings);
    const MovePath path = traced(v, c.fen, c.piece, {c.from[0], c.from[1]},
                                 {c.to[0], c.to[1]});
    REQUIRE_FALSE(path.unexplained);
    REQUIRE_FALSE(path.steps.empty());
    // The one step really did leave through a seam.
    CHECK(path.steps.back().kind == StepKind::Portal);

    const TiledPath tiled = tiledPath(v, cfg, copies, central, path);
    REQUIRE_FALSE(tiled.route.empty());
    REQUIRE(tiled.route.size() == path.steps.size() + 1);
    CHECK(tiled.stepU == c.stepU);
    CHECK(tiled.stepV == c.stepV);
    CHECK(tiled.onCopy());
    // Nothing in the tiled route opens a portal: on the tiled plane the piece slides
    // across the seam, so the effect has nothing to draw.
    for (const PathStep& s : tiled.path.steps) CHECK(s.kind != StepKind::Portal);

    // It lands on the copy's own cell for the target - the cell that shows what the
    // central board's target cell shows.
    const AdjacentCopy* copy = find(copies, c.stepU, c.stepV);
    REQUIRE(copy != nullptr);
    const CellId localCell = v.dims.toCell(Coord::of({c.local[0], c.local[1]}));
    CHECK(copyLocalCell(*copy, path.to, v) == localCell);
    CHECK(sourceCell(*copy, localCell, v) == path.to);
    // Every drawn point is the board's own placement of its cell, in the copy's frame.
    const Placement& end = tiled.route.back();
    const Placement* home = placedAt(central, localCell);
    REQUIRE(home != nullptr);
    CHECK(end.cell == path.to);
    CHECK(end.x ==
          home->x + static_cast<float>(c.stepU * v.dims.extent(cfg.screenAxes[0])));
    CHECK(end.y ==
          home->y + static_cast<float>(c.stepV * v.dims.extent(cfg.screenAxes[1])));
    CHECK(end.z == home->z);
  }
}

TEST_CASE("a route that stays on the board is the board's own route", "[unit][view]") {
  const VariantSpec v = test::loadAny("torus8");
  const ViewConfig cfg = ViewConfig::forBoard(v.dims);
  const auto central = layout(v.dims, cfg);
  const auto copies = adjacentCopies(v, cfg, kAdjacentRings);
  const MovePath path = traced(v, "8/8/8/8/8/8/8/R7 w - - 0 1", "rook", {0, 0}, {0, 3});
  REQUIRE(path.steps.size() == 3);
  const TiledPath tiled = tiledPath(v, cfg, copies, central, path);
  REQUIRE(tiled.route.size() == path.steps.size() + 1);
  CHECK_FALSE(tiled.onCopy());
  CHECK(tiled.stepU == 0);
  CHECK(tiled.stepV == 0);
  // Nothing moved: the tiled plane's route is the central board's own.
  for (const Placement& pl : tiled.route) {
    const Placement* home = placedAt(central, pl.cell);
    REQUIRE(home != nullptr);
    CHECK(pl.x == home->x);
    CHECK(pl.y == home->y);
    CHECK(pl.z == home->z);
  }
  // An entry the view will not draw (no copies) leaves the ordinary route alone.
  const auto centreOnly = fitAdjacent(copies, 2 * v.dims.cellCount(), 0);
  REQUIRE(centreOnly.size() == 1);
  const MovePath crossing =
      traced(v, "R7/8/8/8/8/8/8/8 w - - 0 1", "rook", {0, 7}, {0, 0});
  CHECK(tiledPath(v, cfg, centreOnly, central, crossing).route.empty());
  CHECK(tiledPath(v, cfg, copies, central, MovePath{}).route.empty());
}

TEST_CASE("an edge step lands on the copy whose edge it left through", "[property][view]") {
  // For every cell of every shipped glued board and every one-cell step that leaves it
  // through a glued face, the tiled route ends on the neighbour the step enters and at
  // the cell whose source the engine says it landed on - the same agreement the M22.1
  // property pins between the picture and `Geometry::step`, now for the route.
  int checked = 0;
  for (const auto& entry :
       std::filesystem::directory_iterator(test::repoRoot() / "variants")) {
    if (entry.path().extension() != ".toml") continue;
    const VariantSpec v = test::loadAny(entry.path().stem().string());
    const ViewConfig cfg = ViewConfig::forBoard(v.dims);
    const auto central = layout(v.dims, cfg);
    const auto copies = adjacentCopies(v, cfg, kAdjacentRings);
    if (copies.empty()) continue;
    const DimSpec& d = v.dims;
    for (CellId cell = 0; cell < d.cellCount(); ++cell) {
      const Coord c = d.toCoord(cell);
      for (int du = -1; du <= 1; ++du) {
        for (int dv = -1; dv <= 1; ++dv) {
          if (du == 0 && dv == 0) continue;
          const int qu = c.c[cfg.screenAxes[0]] + du;
          const int qv = c.c[cfg.screenAxes[1]] + dv;
          const int nu = d.extent(cfg.screenAxes[0]);
          const int nv = d.extent(cfg.screenAxes[1]);
          const int su = qu < 0 ? -1 : (qu >= nu ? 1 : 0);
          const int sv = qv < 0 ? -1 : (qv >= nv ? 1 : 0);
          if (su == 0 && sv == 0) continue;  // an ordinary step, nothing to cross
          std::array<std::int16_t, kMaxDims> vec{};
          vec[cfg.screenAxes[0]] = static_cast<std::int16_t>(du);
          vec[cfg.screenAxes[1]] = static_cast<std::int16_t>(dv);
          const Direction dir = Direction::make(vec, d.dims());
          Walker w = v.geom.start(cell, dir);
          const bool engine = v.geom.step(w);
          const AdjacentCopy* copy = find(copies, su, sv);
          if (copy == nullptr || !engine) continue;
          CAPTURE(entry.path().stem().string(), cell, du, dv, su, sv);
          // The one-step path a sliding piece would trace here.
          MovePath path;
          path.from = cell;
          path.to = w.cell;
          path.startDir = dir;
          path.unexplained = false;
          PathStep s;
          s.from = cell;
          s.to = w.cell;
          s.kind = StepKind::Portal;
          s.dir = w.dir;
          path.steps.push_back(s);
          const TiledPath tiled = tiledPath(v, cfg, copies, central, path);
          REQUIRE_FALSE(tiled.route.empty());
          CHECK(tiled.stepU == su);
          CHECK(tiled.stepV == sv);
          // Its drawn position is the step it took, in the plane: one cell out through
          // the edge it left by, not across the board.
          const Placement* from = placedAt(central, cell);
          REQUIRE(from != nullptr);
          REQUIRE(tiled.route.size() == 2);
          CHECK(tiled.route.back().x == from->x + static_cast<float>(du));
          CHECK(tiled.route.back().y == from->y + static_cast<float>(dv));
          // And it ends at the copy-local cell whose source is where the engine landed.
          const Coord local =
              v.dims.toCoord(copyLocalCell(*copy, w.cell, v));
          CHECK(sourceCell(*copy, v.dims.toCell(local), v) == w.cell);
          CHECK(tiled.route.back().cell == w.cell);
          for (std::uint8_t a = 0; a < d.dims(); ++a) {
            CHECK(local.c[a] >= 0);
            CHECK(local.c[a] < d.extent(a));
          }
          ++checked;
        }
      }
    }
  }
  CHECK(checked > 100);
}

TEST_CASE("a central cell is on exactly one cell of every copy", "[unit][view]") {
  for (const char* name : {"cylinder", "torus8", "mobius_files", "klein8"}) {
    CAPTURE(name);
    const VariantSpec v = test::loadAny(name);
    const ViewConfig cfg = ViewConfig::forBoard(v.dims);
    for (const AdjacentCopy& copy : adjacentCopies(v, cfg, kAdjacentRings)) {
      for (CellId cell = 0; cell < v.dims.cellCount(); ++cell) {
        const CellId local = copyLocalCell(copy, cell, v);
        REQUIRE(local != kInvalidCell);
        CHECK(sourceCell(copy, local, v) == cell);
      }
    }
    // Out of range is nothing, not a wrapped cell.
    CHECK(copyLocalCell(adjacentCopies(v, cfg, kAdjacentRings).back(),
                        v.dims.cellCount(), v) == kInvalidCell);
  }
}

TEST_CASE("a move's target is marked on the copy it reaches and nowhere else (M26.3)",
          "[unit][view]") {
  // A selectable piece's targets on the copies are named by (copy, source cell): the
  // renderer marks the copy's cell that shows that source, exactly as the centre marks
  // the cell itself. A cell of another copy that happens to show the same source is not
  // a target, and `copyHighlighted` never says it is.
  const VariantSpec v = test::loadAny("cylinder");
  const ViewConfig cfg = ViewConfig::forBoard(v.dims);
  const auto copies = adjacentCopies(v, cfg, kAdjacentRings);
  const MovePath path = traced(v, "8/8/8/8/8/8/8/7R w - - 0 1", "rook", {7, 0}, {0, 0});
  const TiledPath tiled = tiledPath(v, cfg, copies, layout(v.dims, cfg), path);
  REQUIRE(tiled.onCopy());
  const CopyHighlight hit{tiled.stepU, tiled.stepV, path.to};
  CHECK(copyHighlighted({hit}, tiled.stepU, tiled.stepV, path.to));
  // The walk reaches the right-hand copy only; the left-hand one shows the same source
  // cell, but the move does not go there.
  const AdjacentCopy* other = find(copies, -1, 0);
  REQUIRE(other != nullptr);
  CHECK(copyHighlighted({hit}, other->stepU, other->stepV, path.to) == false);
  // Nor is another source on the reached copy marked.
  const AdjacentCopy* reached = find(copies, tiled.stepU, tiled.stepV);
  REQUIRE(reached != nullptr);
  const CellId neighbour = v.dims.toCell(Coord::of({1, 0}));
  CHECK_FALSE(copyHighlighted({hit}, tiled.stepU, tiled.stepV, neighbour));
  const CellId local = copyLocalCell(*reached, path.to, v);
  CHECK(copyHighlighted({hit}, tiled.stepU, tiled.stepV,
                        sourceCell(*reached, local, v)));
  CHECK_FALSE(copyHighlighted({}, tiled.stepU, tiled.stepV, path.to));
}


TEST_CASE("the landing on a copy hands over with a cross-fade (M26.3)", "[unit][view]") {
  // The flight ends on the copy's own cell, so the hand-over is a fade between two things
  // in the same place: the copy's piece is fully in by the time the move ends, and not
  // before the last stretch. A move that stays on the board has no hand-over at all.
  CHECK(tiledHandover(0.0f, false) == 0.0f);
  CHECK(tiledHandover(0.9f, false) == 0.0f);
  CHECK(tiledHandover(1.0f, false) == 0.0f);
  CHECK(tiledHandover(0.0f, true) == 0.0f);
  CHECK(tiledHandover(1.0f - kTiledHandover, true) == 0.0f);
  CHECK(tiledHandover(1.0f, true) == 1.0f);
  float last = 0.0f;
  for (int i = 0; i <= 100; ++i) {
    const float p = static_cast<float>(i) / 100.0f;
    const float now = tiledHandover(p, true);
    CHECK(now >= last);
    CHECK(now <= 1.0f);
    last = now;
  }
  CHECK(kTiledHandover > 0.0f);
  CHECK(kTiledHandover < 0.25f);
}

TEST_CASE("the copies of Monteiro's 8x14 boards follow each axis's own extent (M26.7a)",
          "[unit][view]") {
  // One ring around a non-square board: the copy at (u, v) is shifted by u files of 8 and v
  // ranks of 14 - not by a square's side - and shows the cell the seams say.
  {
    const VariantSpec v = test::loadVariant("torus");
    const auto ring = copiesOf(v, 1);
    REQUIRE(ring.size() == 9);
    for (const AdjacentCopy& c : ring) {
      CHECK(c.viaSeams.isIdentity());
      for (CellId cell = 0; cell < v.dims.cellCount(); ++cell) {
        CHECK(sourceCell(c, cell, v) == cell);
      }
    }
    // The copy above (v = +1) is drawn one board of 14 ranks higher, the copy to the right
    // one board of 8 files further along: the offsets follow each axis's own extent.
    const ViewConfig cfg = ViewConfig::forBoard(v.dims);
    const Placement centre = layout(v.dims, cfg).front();
    const AdjacentCopy* up = find(ring, 0, 1);
    REQUIRE(up != nullptr);
    const Placement above = copyPlacement(*up, centre, v, cfg);
    CHECK(above.y - centre.y == 14.0f);
    CHECK(above.x == centre.x);
    const AdjacentCopy* right = find(ring, 1, 0);
    REQUIRE(right != nullptr);
    const Placement beside = copyPlacement(*right, centre, v, cfg);
    CHECK(beside.x - centre.x == 8.0f);
    CHECK(beside.y == centre.y);
  }
  {
    // Möbius: only the rank seam is glued, so only the copies above and below exist, and
    // the copy across it is the board mirrored in the file: a14 meets h1.
    const VariantSpec v = test::loadVariant("mobius");
    const auto ring = copiesOf(v, 1);
    REQUIRE(ring.size() == 3);
    const AdjacentCopy* up = find(ring, 0, 1);
    REQUIRE(up != nullptr);
    CHECK(up->viaSeams.reversesOrientation());
    const Coord shown = Coord::of({0, 14});  // local a1 of the copy above: raw rank 14
    CHECK(v.dims.toCoord(sourceCell(*up, v.dims.toCell(Coord::of({0, 0})), v)) ==
          Coord::of({7, 0}));
    (void)shown;
  }
  {
    // Klein: both seams glued, the rank seam with the file flip: eight copies, every
    // copy's source cell valid and the double step above comes home.
    const VariantSpec v = test::loadVariant("klein");
    const auto ring = copiesOf(v, 1);
    REQUIRE(ring.size() == 9);
    const AdjacentCopy* up = find(ring, 0, 1);
    REQUIRE(up != nullptr);
    CHECK(v.dims.toCoord(sourceCell(*up, v.dims.toCell(Coord::of({2, 3})), v)) ==
          Coord::of({5, 3}));
    for (const AdjacentCopy& c : ring) {
      for (CellId cell = 0; cell < v.dims.cellCount(); ++cell) {
        CHECK(sourceCell(c, cell, v) != kInvalidCell);
      }
    }
  }
}

TEST_CASE("a flat copy token's ink is straight alpha: it dims by I(d), not I(d) squared (M26.7b)",
          "[unit][view]") {
  const Rgba c{0.8f, 0.6f, 0.4f, 1.0f};
  const BoardEdge edge{-4.0f, 4.0f, -4.0f, 4.0f};
  for (const float d : {0.5f, 3.0f, 7.5f, 10.6f}) {
    const float strength = projectionStrength(d, edge);
    const Rgba ink = projectedInk(c, strength);
    // ImGui blends SRC_ALPHA over the background: the light on a black background is
    // colour x alpha, which must be the colour scaled by I(d) once.
    CHECK(ink.a == strength);
    CHECK(ink.r * ink.a == Catch::Approx(c.r * strength));
    CHECK(ink.g * ink.a == Catch::Approx(c.g * strength));
    CHECK(ink.b * ink.a == Catch::Approx(c.b * strength));
    // The far corner is dim (I ~ 0.07) but not the square of it (~0.005).
    if (d > 10.0f) CHECK(ink.r * ink.a > 0.04f);
  }
}
