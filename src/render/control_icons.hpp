// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "io/icon_set.hpp"

namespace cb::render {

/// The in-game control icons (M29), flattened and ready to draw.
///
/// `io::IconSetDoc` is the file; this is what the interface reads: every curve and arc
/// turned into a polyline on the design grid once, at load, so drawing is a handful of
/// `AddPolyline` and fill calls per button at any interface scale. The drawing itself is
/// `widgets::drawControlIcon` (it needs ImGui); the geometry here is pure, which is what
/// lets the design rules - the safe area, the centring, the distinctness of the set - be
/// tests rather than opinions.

struct ControlIconPoint {
  float x{0}, y{0};
};

/// One flattened sub-path.
struct IconShape {
  std::vector<ControlIconPoint> points;
  bool closed{false};
  /// Filled rather than stroked. A dot is a filled circle polygon.
  bool fill{false};
  bool dot{false};
  /// Stroke width in grid units (the set's stroke or detail weight).
  float width{2.0f};
  io::IconWhen when{io::IconWhen::Always};
  float alpha{1.0f};
};

struct ControlIcon {
  std::string name;
  std::string title;
  std::array<float, 2> nudge{0, 0};
  std::vector<IconShape> shapes;
};

/// Whether a shape is part of the picture in this state.
[[nodiscard]] inline bool iconDrawn(const IconShape& s, bool lit) noexcept {
  return s.when == io::IconWhen::Always || (s.when == io::IconWhen::Lit) == lit;
}

/// Flatten one authored icon. Arcs are sampled every ~10 degrees (at least four
/// segments), curves in a fixed number of steps; a dot becomes a 24-gon.
[[nodiscard]] ControlIcon flattenIcon(const io::IconDoc& icon, const io::IconSetDoc& set);

class ControlIcons {
 public:
  ControlIcons() = default;
  [[nodiscard]] static ControlIcons fromDoc(const io::IconSetDoc& doc);

  [[nodiscard]] const ControlIcon* find(std::string_view name) const noexcept;
  [[nodiscard]] std::span<const ControlIcon> icons() const noexcept { return icons_; }
  [[nodiscard]] std::size_t size() const noexcept { return icons_.size(); }
  [[nodiscard]] bool empty() const noexcept { return icons_.empty(); }
  [[nodiscard]] int grid() const noexcept { return grid_; }
  [[nodiscard]] float safe() const noexcept { return safe_; }
  [[nodiscard]] float stroke() const noexcept { return stroke_; }
  [[nodiscard]] float detail() const noexcept { return detail_; }

 private:
  std::vector<ControlIcon> icons_;
  int grid_{24};
  float safe_{2.0f}, stroke_{2.0f}, detail_{1.25f};
};

/// The drawn extent in grid units, strokes included (half a width beyond the
/// centreline, which is also what round caps reach).
struct IconBounds {
  float minX{0}, minY{0}, maxX{0}, maxY{0};
};
[[nodiscard]] IconBounds iconBounds(const ControlIcon& icon, bool lit) noexcept;

/// A `size` x `size` coverage mask of the icon's grid box (1 where ink lands), from the
/// same geometry the renderer draws: strokes as distance to the polyline, fills by the
/// even-odd rule. For the tests' similarity measure and for anyone checking a design.
[[nodiscard]] std::vector<std::uint8_t> rasterIcon(const ControlIcon& icon, int size,
                                                   bool lit);
/// Intersection over union of two masks of the same size; 1 when both are empty.
[[nodiscard]] float iconOverlap(std::span<const std::uint8_t> a,
                                std::span<const std::uint8_t> b) noexcept;

}  // namespace cb::render
