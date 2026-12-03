// SPDX-License-Identifier: GPL-3.0-or-later
// M22.5: picking and hover on the tiled view's copies. A pixel on a copy resolves to the
// central cell it shows, so the player can reach across a seam; with the switch off, or
// with copies ignored, the same pixel is nothing.
#include <algorithm>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "app/session.hpp"
#include "io/notation.hpp"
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

CellId cell(const Session& s, const char* name) {
  auto c = parseCell(s.variant().dims, name);
  REQUIRE(c.has_value());
  return *c;
}

Session::AdjacentView on() {
  Session::AdjacentView a;
  a.on = true;
  return a;
}

/// The pixel at which the copy at (su, sv) draws its local cell `local`.
std::pair<float, float> pixelOf(const Session& s, int su, int sv, CellId local) {
  // M26.1: the tiled view is one ring, so picking reaches that ring and no further.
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

}  // namespace

TEST_CASE("a pixel on a copy picks the cell it shows", "[unit][app]") {
  auto s = open("cylinder");
  s->setAdjacent(on());
  for (const char* name : {"a1", "d4", "h8"}) {
    const CellId local = cell(*s, name);
    const auto [cx, cy] = pixelOf(*s, 0, 0, local);
    REQUIRE(s->pickPixel(cx, cy, kW, kH) == local);
    for (const int su : {-1, 1}) {
      INFO(name << " at " << su);
      const auto [x, y] = pixelOf(*s, su, 0, local);
      // A cylinder's seam is a translation: the copy shows the same cell.
      CHECK(s->pickPixel(x, y, kW, kH) == local);
    }
  }
}

TEST_CASE("a copy through a twisted seam picks the reflected source", "[unit][app]") {
  auto s = open("mobius_files");
  s->setAdjacent(on());
  const auto copies =
      view::adjacentCopies(s->variant(), s->viewConfig(), view::kAdjacentRings);
  int checked = 0;
  for (const auto& copy : copies) {
    if (copy.order == 0) continue;
    for (const auto& pl : s->placements()) {
      const CellId source = view::sourceCell(copy, pl.cell, s->variant());
      const auto [x, y] = pixelOf(*s, copy.stepU, copy.stepV, pl.cell);
      INFO("copy " << int(copy.stepU) << "," << int(copy.stepV));
      CHECK(s->pickPixel(x, y, kW, kH) == source);
      ++checked;
    }
  }
  CHECK(checked > 0);
}

TEST_CASE("with the switch off, or copies ignored, a copy's pixel is nothing",
          "[unit][app]") {
  auto s = open("cylinder");
  const CellId c = cell(*s, "d4");
  s->setAdjacent(on());
  const auto [x, y] = pixelOf(*s, 1, 0, c);
  CHECK(s->pickPixel(x, y, kW, kH) == c);

  auto off = on();
  off.on = false;
  s->setAdjacent(off);
  CHECK(s->pickPixel(x, y, kW, kH) == kInvalidCell);

  auto ignore = on();
  ignore.pick = false;
  s->setAdjacent(ignore);
  CHECK(s->pickPixel(x, y, kW, kH) == kInvalidCell);
  // The centre is untouched either way.
  const auto [cx, cy] = pixelOf(*s, 0, 0, c);
  CHECK(s->pickPixel(cx, cy, kW, kH) == c);

  // Mid-reveal the copies are moving: they are not pickable until they have arrived.
  auto reveal = on();
  reveal.amount = 0.5f;
  s->setAdjacent(reveal);
  CHECK(s->pickPixel(x, y, kW, kH) == kInvalidCell);
}

TEST_CASE("a variant with no copies picks as ever", "[unit][app]") {
  auto s = open("standard");
  s->setAdjacent(on());
  const CellId e4 = cell(*s, "e4");
  for (const auto& pl : s->placements()) {
    if (pl.cell != e4) continue;
    const auto sp = s->camera().project(view::Vec3{pl.x, pl.y, pl.z}, kW / kH, kW, kH);
    CHECK(s->pickPixel(sp.x, sp.y, kW, kH) == e4);
  }
  CHECK(
      view::adjacentCopies(s->variant(), s->viewConfig(), view::kAdjacentRings).empty());
}

TEST_CASE("hovering a copy marks the source and names the copy", "[unit][app]") {
  auto s = open("torus8");
  s->setAdjacent(on());
  const CellId c = cell(*s, "b2");
  const auto [x, y] = pixelOf(*s, 1, -1, c);
  const Session::Pick hit = s->pick(x, y, kW, kH);
  REQUIRE(hit.cell == c);
  CHECK(hit.stepU == 1);
  CHECK(hit.stepV == -1);
  s->setHover(hit.cell, false, hit.stepU, hit.stepV);
  CHECK(s->snapshot().hover() == c);
  CHECK(s->hoverCopyU() == 1);
  CHECK(s->hoverCopyV() == -1);
  // Back on the centre: no copy is named.
  const auto [cx, cy] = pixelOf(*s, 0, 0, c);
  const Session::Pick centre = s->pick(cx, cy, kW, kH);
  CHECK(centre.cell == c);
  CHECK(centre.stepU == 0);
  CHECK(centre.stepV == 0);
}

TEST_CASE("a click on a copy selects and moves the source piece", "[unit][app]") {
  auto s = open("torus8");
  s->setAdjacent(on());
  const CellId b2 = cell(*s, "b2");
  CHECK(s->selected() == kInvalidCell);
  // The b2 pawn (a2's neighbour: a3 is a knight in the published array), through the
  // copy one board to the right.
  const auto [x, y] = pixelOf(*s, 1, 0, b2);
  CHECK(s->clickPixel(x, y, kW, kH) == b2);
  CHECK(s->selected() == b2);
  // And its destination through another copy.
  const CellId b3 = cell(*s, "b3");
  const auto [dx, dy] = pixelOf(*s, -1, 0, b3);
  CHECK(s->clickPixel(dx, dy, kW, kH) == b3);
  CHECK(s->selected() == kInvalidCell);  // the move was played
  CHECK_FALSE(s->game().position().at(b3).empty());
}

TEST_CASE("the hover script verb names a copy", "[unit][app]") {
  auto s = open("torus8");
  REQUIRE(s->applyScript("hover b2 copy 1 -1").has_value());
  CHECK(s->snapshot().hover() == cell(*s, "b2"));
  CHECK(s->hoverCopyU() == 1);
  CHECK(s->hoverCopyV() == -1);
  REQUIRE(s->applyScript("hover b2 ctrl").has_value());
  CHECK(s->hoverCopyU() == 0);
  REQUIRE(s->applyScript("hover b2 copy 2 0\nhover off").has_value());
  CHECK(s->hoverCopyU() == 0);
  CHECK_FALSE(s->applyScript("hover b2 copy 9 0").has_value());
  CHECK_FALSE(s->applyScript("hover b2 sideways").has_value());
}

TEST_CASE("a pixel on a copy of a shipped 8x14 board picks the cell it shows",
          "[unit][app]") {
  // M26.7a review: every pick test above ran on 8x8 fixtures, where a square-board
  // assumption (the copy offset is the same along both axes) would hide. Here the offsets
  // are 8 one way and 14 the other.
  for (const char* name : {"torus", "mobius", "klein"}) {
    auto s = open(name);
    REQUIRE(s->variant().dims.extent(0) == 8);
    REQUIRE(s->variant().dims.extent(1) == 14);
    s->setAdjacent(on());
    const auto copies =
        view::adjacentCopies(s->variant(), s->viewConfig(), view::kAdjacentRings);
    REQUIRE_FALSE(copies.empty());
    int above = 0, beside = 0, checked = 0;
    for (const auto& copy : copies) {
      if (copy.order == 0) continue;
      if (copy.stepV != 0) ++above;
      if (copy.stepU != 0) ++beside;
      for (const char* cellName : {"a1", "d7", "h14", "c10"}) {
        const CellId local = cell(*s, cellName);
        const CellId source = view::sourceCell(copy, local, s->variant());
        const auto [x, y] = pixelOf(*s, copy.stepU, copy.stepV, local);
        INFO(name << " copy " << int(copy.stepU) << "," << int(copy.stepV) << " " << cellName);
        CHECK(s->pickPixel(x, y, kW, kH) == source);
        ++checked;
      }
    }
    // The centre board, and at least one copy past each axis.
    const CellId d7 = cell(*s, "d7");
    const auto [cx, cy] = pixelOf(*s, 0, 0, d7);
    CHECK(s->pickPixel(cx, cy, kW, kH) == d7);
    CHECK(above > 0);
    // The Moebius board's files are walls, so it has copies above and below only.
    CHECK((beside > 0) == (std::string_view(name) != "mobius"));
    CHECK(checked > 0);
  }
}
