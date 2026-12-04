// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/control_icons.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace cb::render {

namespace {

constexpr float kPi = std::numbers::pi_v<float>;

void appendArc(std::vector<ControlIconPoint>& out, float cx, float cy, float rx, float ry,
               float a0, float a1) {
  const float sweep = std::abs(a1 - a0);
  const int n = std::max(4, static_cast<int>(std::ceil(sweep / 10.0f)));
  for (int k = 0; k <= n; ++k) {
    const float a =
        (a0 + (a1 - a0) * static_cast<float>(k) / static_cast<float>(n)) * kPi / 180.0f;
    out.push_back({cx + rx * std::cos(a), cy + ry * std::sin(a)});
  }
}

}  // namespace

ControlIcon flattenIcon(const io::IconDoc& icon, const io::IconSetDoc& set) {
  ControlIcon out;
  out.name = icon.name;
  out.title = icon.title;
  out.nudge = icon.nudge;
  for (const io::IconPathDoc& path : icon.paths) {
    const float width = path.weight == io::IconWeight::Detail ? set.detail : set.stroke;
    IconShape* cur = nullptr;
    const auto begin = [&] {
      out.shapes.push_back({});
      cur = &out.shapes.back();
      cur->fill = path.fill;
      cur->width = width;
      cur->when = path.when;
      cur->alpha = path.alpha;
    };
    const auto last = [&] { return cur->points.back(); };
    for (const io::IconCommand& c : path.commands) {
      const auto& v = c.v;
      switch (c.op) {
        case 'M':
          begin();
          cur->points.push_back({v[0], v[1]});
          break;
        case 'L':
          if (cur == nullptr) begin();
          cur->points.push_back({v[0], v[1]});
          break;
        case 'Q': {
          if (cur == nullptr || cur->points.empty()) break;
          const ControlIconPoint p0 = last();
          constexpr int n = 12;
          for (int k = 1; k <= n; ++k) {
            const float t = static_cast<float>(k) / n, u = 1 - t;
            cur->points.push_back({u * u * p0.x + 2 * u * t * v[0] + t * t * v[2],
                                   u * u * p0.y + 2 * u * t * v[1] + t * t * v[3]});
          }
          break;
        }
        case 'C': {
          if (cur == nullptr || cur->points.empty()) break;
          const ControlIconPoint p0 = last();
          constexpr int n = 16;
          for (int k = 1; k <= n; ++k) {
            const float t = static_cast<float>(k) / n, u = 1 - t;
            cur->points.push_back({u * u * u * p0.x + 3 * u * u * t * v[0] +
                                       3 * u * t * t * v[2] + t * t * t * v[4],
                                   u * u * u * p0.y + 3 * u * u * t * v[1] +
                                       3 * u * t * t * v[3] + t * t * t * v[5]});
          }
          break;
        }
        case 'A':
          if (cur == nullptr) begin();
          appendArc(cur->points, v[0], v[1], v[2], v[3], v[4], v[5]);
          break;
        case 'D': {
          begin();
          cur->fill = true;
          cur->dot = true;
          cur->closed = true;
          constexpr int n = 24;
          for (int k = 0; k < n; ++k) {
            const float a = 2 * kPi * static_cast<float>(k) / n;
            cur->points.push_back({v[0] + v[2] * std::cos(a), v[1] + v[2] * std::sin(a)});
          }
          cur = nullptr;
          break;
        }
        case 'Z':
          if (cur != nullptr) cur->closed = true;
          cur = nullptr;
          break;
        default:
          break;
      }
    }
  }
  // A fill is always a closed shape, and a shape with fewer than two points draws
  // nothing, so it is dropped rather than left for the renderer to trip on.
  std::erase_if(out.shapes, [](const IconShape& s) { return s.points.size() < 2; });
  for (IconShape& s : out.shapes)
    if (s.fill) s.closed = true;
  return out;
}

ControlIcons ControlIcons::fromDoc(const io::IconSetDoc& doc) {
  ControlIcons set;
  set.grid_ = doc.grid;
  set.safe_ = doc.safe;
  set.stroke_ = doc.stroke;
  set.detail_ = doc.detail;
  set.icons_.reserve(doc.icons.size());
  for (const io::IconDoc& icon : doc.icons) set.icons_.push_back(flattenIcon(icon, doc));
  return set;
}

const ControlIcon* ControlIcons::find(std::string_view name) const noexcept {
  for (const ControlIcon& icon : icons_)
    if (icon.name == name) return &icon;
  return nullptr;
}

IconBounds iconBounds(const ControlIcon& icon, bool lit) noexcept {
  IconBounds b{1e30f, 1e30f, -1e30f, -1e30f};
  for (const IconShape& s : icon.shapes) {
    if (!iconDrawn(s, lit)) continue;
    const float pad = s.fill ? 0.0f : s.width * 0.5f;
    for (const ControlIconPoint& p : s.points) {
      b.minX = std::min(b.minX, p.x - pad);
      b.minY = std::min(b.minY, p.y - pad);
      b.maxX = std::max(b.maxX, p.x + pad);
      b.maxY = std::max(b.maxY, p.y + pad);
    }
  }
  if (b.minX > b.maxX) b = {};
  return b;
}

namespace {

float segmentDistance(ControlIconPoint p, ControlIconPoint a,
                      ControlIconPoint b) noexcept {
  const float dx = b.x - a.x, dy = b.y - a.y;
  const float len2 = dx * dx + dy * dy;
  float t = len2 > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2 : 0.0f;
  t = std::clamp(t, 0.0f, 1.0f);
  return std::hypot(p.x - (a.x + dx * t), p.y - (a.y + dy * t));
}

bool insidePolygon(ControlIconPoint p,
                   const std::vector<ControlIconPoint>& poly) noexcept {
  bool inside = false;
  const std::size_t n = poly.size();
  for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
    const ControlIconPoint& a = poly[i];
    const ControlIconPoint& b = poly[j];
    if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x)
      inside = !inside;
  }
  return inside;
}

}  // namespace

std::vector<std::uint8_t> rasterIcon(const ControlIcon& icon, int size, bool lit) {
  const int n = std::max(1, size);
  std::vector<std::uint8_t> mask(
      static_cast<std::size_t>(n) * static_cast<std::size_t>(n), 0);
  constexpr float grid = 24.0f;
  const float unit = grid / static_cast<float>(n);
  for (const IconShape& s : icon.shapes) {
    if (!iconDrawn(s, lit) || s.points.size() < 2) continue;
    // Only the pixels the shape can reach are tested.
    const IconBounds b = [&] {
      IconBounds r{1e30f, 1e30f, -1e30f, -1e30f};
      const float pad = s.fill ? 0.0f : s.width * 0.5f;
      for (const ControlIconPoint& p : s.points) {
        r.minX = std::min(r.minX, p.x - pad);
        r.minY = std::min(r.minY, p.y - pad);
        r.maxX = std::max(r.maxX, p.x + pad);
        r.maxY = std::max(r.maxY, p.y + pad);
      }
      return r;
    }();
    const int x0 = std::clamp(static_cast<int>(std::floor(b.minX / unit)), 0, n - 1);
    const int x1 = std::clamp(static_cast<int>(std::ceil(b.maxX / unit)), 0, n - 1);
    const int y0 = std::clamp(static_cast<int>(std::floor(b.minY / unit)), 0, n - 1);
    const int y1 = std::clamp(static_cast<int>(std::ceil(b.maxY / unit)), 0, n - 1);
    const float half = s.width * 0.5f;
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        const ControlIconPoint p{(static_cast<float>(x) + 0.5f) * unit,
                                 (static_cast<float>(y) + 0.5f) * unit};
        bool hit = false;
        if (s.fill) {
          hit = insidePolygon(p, s.points);
        } else {
          const std::size_t count = s.points.size();
          const std::size_t edges = s.closed ? count : count - 1;
          for (std::size_t i = 0; i < edges && !hit; ++i)
            hit = segmentDistance(p, s.points[i], s.points[(i + 1) % count]) <= half;
        }
        if (hit) mask[static_cast<std::size_t>(y * n + x)] = 1;
      }
    }
  }
  return mask;
}

float iconOverlap(std::span<const std::uint8_t> a,
                  std::span<const std::uint8_t> b) noexcept {
  const std::size_t n = std::min(a.size(), b.size());
  std::size_t both = 0, either = 0;
  for (std::size_t i = 0; i < n; ++i) {
    const bool x = a[i] != 0, y = b[i] != 0;
    both += (x && y) ? 1 : 0;
    either += (x || y) ? 1 : 0;
  }
  for (std::size_t i = n; i < a.size(); ++i) either += a[i] != 0 ? 1u : 0u;
  for (std::size_t i = n; i < b.size(); ++i) either += b[i] != 0 ? 1u : 0u;
  if (either == 0) return 1.0f;
  return static_cast<float>(both) / static_cast<float>(either);
}

}  // namespace cb::render
