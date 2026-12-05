// SPDX-License-Identifier: GPL-3.0-or-later
//
// The in-game control icons (M29): the design rules the whole set obeys, checked on the
// flattened geometry and on a software raster of it, so a redesign that breaks the
// family fails here before anyone looks at a capture.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#ifdef CB_HAVE_VULKAN
#include <cmath>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "io/icon_set.hpp"
#include "render/control_icons.hpp"

using namespace cb;
using namespace cb::render;
using Catch::Approx;

namespace {
const ControlIcons& shipped() {
  static const ControlIcons set = [] {
    auto doc = io::loadIconSet(std::filesystem::path(CB_SOURCE_DIR) /
                               "assets/icons/controls.toml");
    REQUIRE(doc.has_value());
    return ControlIcons::fromDoc(*doc);
  }();
  return set;
}
}  // namespace

TEST_CASE("icon paths flatten to polylines with the authored weights",
          "[render][icons]") {
  io::IconSetDoc doc;
  io::IconDoc square;
  square.name = "square";
  io::IconPathDoc p;
  p.commands = {{'M', {4, 4}, 2},
                {'L', {20, 4}, 2},
                {'L', {20, 20}, 2},
                {'L', {4, 20}, 2},
                {'Z', {}, 0}};
  square.paths.push_back(p);
  io::IconPathDoc arc;
  arc.commands = {{'A', {12, 12, 8, 8, 90, 270}, 6}, {'Z', {}, 0}};
  arc.fill = true;
  arc.when = io::IconWhen::Lit;
  square.paths.push_back(arc);
  io::IconPathDoc dotPath;
  dotPath.commands = {{'D', {12, 12, 1.5f}, 3}};
  dotPath.weight = io::IconWeight::Detail;
  square.paths.push_back(dotPath);
  doc.icons.push_back(square);

  const ControlIcon icon = flattenIcon(doc.icons[0], doc);
  REQUIRE(icon.shapes.size() == 3);
  CHECK(icon.shapes[0].closed);
  CHECK_FALSE(icon.shapes[0].fill);
  CHECK(icon.shapes[0].points.size() == 4);
  CHECK(icon.shapes[0].width == Approx(2.0f));
  // The half circle is sampled finely enough to be round, runs from the bottom through
  // the left to the top, and is lit-only.
  CHECK(icon.shapes[1].fill);
  CHECK(icon.shapes[1].when == io::IconWhen::Lit);
  REQUIRE(icon.shapes[1].points.size() >= 10);
  CHECK(icon.shapes[1].points.front().x == Approx(12).margin(1e-4));
  CHECK(icon.shapes[1].points.front().y == Approx(20).margin(1e-4));
  CHECK(icon.shapes[1].points.back().y == Approx(4).margin(1e-4));
  for (const auto& q : icon.shapes[1].points) CHECK(q.x <= 12.0001f);
  // A dot is a filled polygon at its radius, in the detail weight's colour group.
  CHECK(icon.shapes[2].fill);
  CHECK(icon.shapes[2].dot);
  CHECK(icon.shapes[2].width == Approx(1.25f));
  float r = 0;
  for (const auto& q : icon.shapes[2].points)
    r = std::max(r, std::hypot(q.x - 12, q.y - 12));
  CHECK(r == Approx(1.5f).margin(1e-3));
}

TEST_CASE("every shipped icon sits in its safe area, centred and distinct",
          "[render][icons]") {
  const ControlIcons& set = shipped();
  REQUIRE(set.size() >= 32);
  const float grid = static_cast<float>(set.grid());
  const float safe = set.safe();
  std::map<std::string, std::vector<std::uint8_t>> masks;
  for (const ControlIcon& icon : set.icons()) {
    CAPTURE(icon.name);
    for (const bool lit : {false, true}) {
      // Strokes included: nothing is drawn outside the safe area.
      const IconBounds b = iconBounds(icon, lit);
      CHECK(b.minX >= safe - 1e-3f);
      CHECK(b.minY >= safe - 1e-3f);
      CHECK(b.maxX <= grid - safe + 1e-3f);
      CHECK(b.maxY <= grid - safe + 1e-3f);
      // Centred within a pixel at 2x: the 24-grid box is 48 px there, so half a unit.
      CHECK(std::abs((b.minX + b.maxX) * .5f - (grid * .5f + icon.nudge[0])) <= .5f);
      CHECK(std::abs((b.minY + b.maxY) * .5f - (grid * .5f + icon.nudge[1])) <= .5f);
      // One visual size: the body spans at least 12 of the 20 safe units each way.
      CHECK(b.maxX - b.minX >= 11.0f);
      CHECK(b.maxY - b.minY >= 8.0f);
    }
    masks[icon.name] = rasterIcon(icon, 48, false);
  }
  // No two icons within a similarity threshold of each other (a 48x48 coverage raster,
  // intersection over union). The two states of a toggle are two icons here too.
  for (auto a = masks.begin(); a != masks.end(); ++a)
    for (auto b = std::next(a); b != masks.end(); ++b) {
      CAPTURE(a->first, b->first);
      CHECK(iconOverlap(a->second, b->second) < 0.6f);
    }
  // A toggle's lit picture differs where the data says so, and is identical elsewhere.
  const ControlIcon* adjacent = set.find("adjacent");
  REQUIRE(adjacent != nullptr);
  CHECK(iconOverlap(rasterIcon(*adjacent, 48, false), rasterIcon(*adjacent, 48, true)) <
        1.0f);
  const ControlIcon* menu = set.find("menu");
  REQUIRE(menu != nullptr);
  CHECK(iconOverlap(rasterIcon(*menu, 48, false), rasterIcon(*menu, 48, true)) == 1.0f);
  CHECK(set.find("absent") == nullptr);
}

TEST_CASE("the tutor coach's controls have pictures (M29 picks up M30's HINT / SKIP)",
          "[render][icons]") {
  const ControlIcons& set = shipped();
  for (const char* name : {"hint", "skip", "next"}) {
    CAPTURE(name);
    REQUIRE(set.find(name) != nullptr);
  }
  // SKIP is a double chevron: distinct from the single triangles of play, the review
  // steps and restart, which it sits beside in the family.
  const auto skip = rasterIcon(*set.find("skip"), 48, false);
  for (const char* other : {"play", "step-forward", "step-back", "restart", "next"}) {
    CAPTURE(other);
    CHECK(iconOverlap(skip, rasterIcon(*set.find(other), 48, false)) < 0.5f);
  }
}

TEST_CASE("a raster covers the strokes it should and nothing else", "[render][icons]") {
  io::IconSetDoc doc;
  io::IconDoc bar;
  bar.name = "bar";
  io::IconPathDoc p;
  p.commands = {{'M', {4, 12}, 2}, {'L', {20, 12}, 2}};
  bar.paths.push_back(p);
  doc.icons.push_back(bar);
  const ControlIcon icon = flattenIcon(doc.icons[0], doc);
  const auto mask = rasterIcon(icon, 24, false);
  REQUIRE(mask.size() == 24 * 24);
  const auto at = [&](int x, int y) {
    return mask[static_cast<std::size_t>(y * 24 + x)];
  };
  CHECK(at(12, 11));
  CHECK(at(12, 12));
  CHECK(at(4, 11));
  CHECK(at(19, 12));
  CHECK_FALSE(at(12, 6));
  CHECK_FALSE(at(12, 17));
  CHECK_FALSE(at(1, 12));
  CHECK_FALSE(at(22, 12));
  CHECK(iconOverlap(mask, mask) == 1.0f);
  CHECK(iconOverlap(mask, std::vector<std::uint8_t>(24 * 24, 0)) == 0.0f);
}
#endif  // CB_HAVE_VULKAN
