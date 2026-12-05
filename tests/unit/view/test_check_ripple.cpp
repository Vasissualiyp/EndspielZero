// SPDX-License-Identifier: GPL-3.0-or-later
//
// Check ripple (M23.10 section 4): the pure wavefront model.
#include <algorithm>
#include <cmath>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "support/variants.hpp"
#include "view/adjacent.hpp"
#include "view/cell_distances.hpp"
#include "view/check_ripple.hpp"
#include "view/layout.hpp"

using namespace cb::view;
using Catch::Approx;

TEST_CASE("checkRipple: quiet before the front arrives and after the ripple has died",
          "[unit][view][ripple]") {
  for (int dist : {0, 2, 6, 11}) {
    const float arrival = static_cast<float>(dist) / kRippleCellsPerSecond;
    CHECK(checkRipple(dist, arrival - 0.3f, 1.0f).amp == 0.0f);
    CHECK(checkRipple(dist, -1.0f, 1.0f).amp == 0.0f);
    CHECK(checkRipple(dist, kRippleSeconds, 1.0f).amp == 0.0f);
    CHECK(checkRipple(dist, kRippleSeconds + 3.0f, 1.0f).tint == 0.0f);
  }
  CHECK(checkRipple(-1, 0.1f, 1.0f).amp == 0.0f);  // unreachable
}

TEST_CASE("checkRipple: peaks at the arrival time and falls with distance",
          "[unit][view][ripple]") {
  for (int dist : {0, 2, 6}) {
    const float arrival = static_cast<float>(dist) / kRippleCellsPerSecond;
    const RippleCell peak = checkRipple(dist, arrival, 1.0f);
    CHECK(peak.amp > 0.1f);
    CHECK(peak.phase == Approx(0.0f).margin(1e-5f));
    CHECK(peak.amp >= checkRipple(dist, arrival + 0.05f, 1.0f).amp);
    if (dist > 0) CHECK(peak.amp >= checkRipple(dist, arrival - 0.05f, 1.0f).amp);
    if (dist > 0) CHECK(checkRipple(dist, arrival - 0.04f, 1.0f).phase < 0.0f);
    CHECK(checkRipple(dist, arrival + 0.04f, 1.0f).phase > 0.0f);
  }
  CHECK(checkRipple(0, 0.0f, 1.0f).amp == Approx(1.0f));
  CHECK(checkRipple(0, 0.0f, 1.0f).tint == Approx(kRippleTintMax));
  CHECK(checkRipple(6, 6.0f / kRippleCellsPerSecond, 1.0f).amp ==
        Approx(1.0f / (1.0f + kRippleFalloff * 6.0f)));
  CHECK(checkRipple(1, 1.0f / kRippleCellsPerSecond, 1.0f).amp >
        checkRipple(6, 6.0f / kRippleCellsPerSecond, 1.0f).amp);
}

TEST_CASE("checkRipple: calm has none, and the same inputs give the same answer",
          "[unit][view][ripple]") {
  for (float age : {0.0f, 0.1f, 0.3f}) {
    const RippleCell c = checkRipple(0, age, 0.0f);
    CHECK(c.amp == 0.0f);
    CHECK(c.tint == 0.0f);
    CHECK(c.phase == 0.0f);
  }
  const RippleCell a = checkRipple(3, 0.2f, 1.0f);
  const RippleCell b = checkRipple(3, 0.2f, 1.0f);
  CHECK(a.amp == b.amp);
  CHECK(a.phase == b.phase);
}

// M27 item 8: the wave runs on outward across the tiled copies.
namespace {

cb::view::Placement placementOf(const std::vector<cb::view::Placement>& all,
                                cb::CellId c) {
  for (const auto& p : all)
    if (p.cell == c) return p;
  return {};
}

}  // namespace

TEST_CASE("planeSteps: king steps on the tiled plane", "[unit][view]") {
  CHECK(planeSteps(0.0f, 0.0f, 0.0f, 0.0f) == 0);
  CHECK(planeSteps(0.0f, 0.0f, 3.0f, 1.0f) == 3);
  CHECK(planeSteps(2.0f, 2.0f, -1.0f, 4.0f) == 3);
  CHECK(planeSteps(0.0f, 0.0f, 7.9999f, 0.0f) == 8);  // placements carry float noise
}

TEST_CASE(
    "a copy cell's wave distance is its tiled-plane distance and starts after the "
    "front has left the central board",
    "[unit][view]") {
  const cb::VariantSpec v = cb::test::loadAny("torus");
  const ViewConfig cfg = ViewConfig::forBoard(v.dims);
  const auto central = layout(v.dims, cfg);
  const cb::CellId king = 0;  // a1: a corner of the central board
  const Placement k = placementOf(central, king);
  const auto copies = adjacentCopies(v, cfg, kAdjacentRings);
  const cb::CellId source[] = {king};
  const std::vector<int> boardDist = cellDistances(v, source);
  const int n = v.dims.extent(0);
  REQUIRE(n == 8);

  for (const AdjacentCopy& copy : copies) {
    if (copy.order == 0) continue;
    for (const Placement& c : central) {
      const Placement home = copyPlacement(copy, c, v, cfg);
      const int d = planeSteps(k.x, k.y, home.x, home.y);
      CHECK(d == std::max(static_cast<int>(std::lround(std::abs(home.x - k.x))),
                          static_cast<int>(std::lround(std::abs(home.y - k.y)))));
      // The copy cell abutting the central board's edge on the side it is on is farther
      // from the king than the central cell it abuts.
      // (Rows farther from the king than the board is wide are ruled by the rank
      // distance, which the copy shares with the cell it abuts.)
      if (copy.stepU == 1 && copy.stepV == 0 &&
          home.x - k.x > static_cast<float>(n) - 0.5f &&
          std::abs(home.y - k.y) < static_cast<float>(n) - 0.5f) {
        // The central board's own adjacency distance (what `Session::distancesFrom` hands
        // the main board's wave, wrapping through the seams): the farthest cell of the
        // board's right edge column is nearer than this copy cell, so the front reaches
        // it only after it has crossed the border.
        int edgeFarthest = 0;
        for (const Placement& e : central)
          if (e.x > static_cast<float>(n) - 1.5f)
            edgeFarthest = std::max(edgeFarthest, boardDist[e.cell]);
        CHECK(d > edgeFarthest);
        CHECK(d > *std::max_element(boardDist.begin(), boardDist.end()));
      }
    }
  }

  // The cell one board-width to the right of a1's row: distance n, so the front has not
  // reached it while it is still inside the central board (0.3 s = 4.2 cells), and it
  // does arrive later with the same speed and amplitude law.
  const AdjacentCopy* right = nullptr;
  for (const AdjacentCopy& c : copies)
    if (c.stepU == 1 && c.stepV == 0) right = &c;
  REQUIRE(right != nullptr);
  const Placement home = copyPlacement(*right, placementOf(central, king), v, cfg);
  const int d = planeSteps(k.x, k.y, home.x, home.y);
  CHECK(d == n);
  CHECK(checkRipple(d, 0.3f, 1.0f).amp == 0.0f);
  CHECK(checkRipple(d, static_cast<float>(d) / kRippleCellsPerSecond, 1.0f).amp ==
        Approx(1.0f / (1.0f + kRippleFalloff * static_cast<float>(d))));
  // A central cell at the far edge peaks earlier than that copy cell does.
  CHECK(static_cast<float>(n - 1) / kRippleCellsPerSecond <
        static_cast<float>(d) / kRippleCellsPerSecond);
}
