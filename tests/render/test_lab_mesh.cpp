// SPDX-License-Identifier: GPL-3.0-or-later
//
// M32: the lab kit's unit meshes are closed solids. The robot's finer model (fillet spheres,
// tapered links, round tyres) added three shapes to the kit; every one, old and new, is
// watertight: each geometric edge is shared by exactly two triangles, matched by position
// (a hard edge duplicates vertices for its own normal, so indices are not the test).
#include <catch2/catch_test_macros.hpp>
#ifdef CB_HAVE_VULKAN
#include <array>
#include <cmath>
#include <map>

#include "render/piece_mesh.hpp"

using namespace cb::render;

namespace {
using Key = std::array<int, 3>;
using Edge = std::pair<Key, Key>;
Key keyOf(const MeshVertex& v) {
  return {static_cast<int>(std::lround(v.pos[0] * 10000.0f)),
          static_cast<int>(std::lround(v.pos[1] * 10000.0f)),
          static_cast<int>(std::lround(v.pos[2] * 10000.0f))};
}
const char* nameOf(LabShape s) {
  switch (s) {
    case LabShape::Box: return "box";
    case LabShape::Bevel: return "bevel";
    case LabShape::Cylinder: return "cylinder";
    case LabShape::Sphere: return "sphere";
    case LabShape::Taper: return "taper";
    case LabShape::Torus: return "torus";
    case LabShape::Count: break;
  }
  return "?";
}
}  // namespace

TEST_CASE("M32: every lab shape is a closed mesh: each edge is shared by exactly two triangles",
          "[render][lab][robot][m32]") {
  const MeshLibrary lib = MeshLibrary::build();
  for (std::size_t s = 0; s < static_cast<std::size_t>(LabShape::Count); ++s) {
    const auto shape = static_cast<LabShape>(s);
    CAPTURE(nameOf(shape));
    const MeshRange& r = lib.labRanges[s];
    REQUIRE(r.indexCount >= 36);
    std::map<Edge, int> edges;
    int degenerate = 0;
    for (std::uint32_t k = 0; k + 2 < r.indexCount; k += 3) {
      Key tri[3];
      for (int c = 0; c < 3; ++c) {
        const std::uint16_t local = lib.indices[r.firstIndex + k + static_cast<std::uint32_t>(c)];
        tri[c] = keyOf(lib.vertices[static_cast<std::size_t>(r.vertexOffset) + local]);
      }
      // No zero-area triangle (a pole fan built from a collapsed ring would make them).
      if (tri[0] == tri[1] || tri[1] == tri[2] || tri[0] == tri[2]) ++degenerate;
      for (int c = 0; c < 3; ++c) {
        Edge e{tri[c], tri[(c + 1) % 3]};
        if (e.second < e.first) std::swap(e.first, e.second);
        edges[e] += 1;
      }
    }
    CHECK(degenerate == 0);
    int open = 0;
    for (const auto& [edge, uses] : edges)
      if (uses != 2) ++open;
    CHECK(open == 0);
  }
}

TEST_CASE("M32: the sphere, taper and torus are the unit shapes the robot's drawing assumes",
          "[render][lab][robot][m32]") {
  const MeshLibrary lib = MeshLibrary::build();
  const auto each = [&](LabShape s, auto&& f) {
    const MeshRange& r = lib.labRanges[static_cast<std::size_t>(s)];
    for (std::uint32_t k = 0; k < r.indexCount; ++k) {
      const auto& v = lib.vertices[static_cast<std::size_t>(r.vertexOffset) + lib.indices[r.firstIndex + k]];
      f(v);
    }
  };
  // The sphere: radius 0.5, the normal is the position's direction.
  each(LabShape::Sphere, [](const MeshVertex& v) {
    const float rad = std::hypot(v.pos[0], v.pos[1], v.pos[2]);
    CHECK(std::abs(rad - .5f) < 1e-4f);
    CHECK(std::abs(v.normal[0] * v.pos[0] + v.normal[1] * v.pos[1] + v.normal[2] * v.pos[2] - rad) < 1e-4f);
  });
  // The taper: radius 0.5 at its foot (z = -0.5) and kLabTaperTop at its top (z = +0.5).
  each(LabShape::Taper, [](const MeshVertex& v) {
    const float rad = std::hypot(v.pos[0], v.pos[1]);
    const float want = .5f + (kLabTaperTop - .5f) * (v.pos[2] + .5f);
    CHECK(rad <= want + 1e-4f);
    if (std::abs(v.normal[2]) < .9f) CHECK(std::abs(rad - want) < 1e-4f);
  });
  // The torus: outer radius 0.5, tube radius kLabTorusTube, so its height is twice that.
  float top = -1, outer = 0;
  each(LabShape::Torus, [&](const MeshVertex& v) {
    const float ring = std::hypot(v.pos[0], v.pos[1]);
    outer = std::max(outer, ring);
    top = std::max(top, v.pos[2]);
    const float major = .5f - kLabTorusTube;
    CHECK(std::abs(std::hypot(ring - major, v.pos[2]) - kLabTorusTube) < 1e-4f);
  });
  CHECK(std::abs(outer - .5f) < 1e-4f);
  CHECK(std::abs(top - kLabTorusTube) < 1e-4f);
}
#endif
