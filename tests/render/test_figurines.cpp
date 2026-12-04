// SPDX-License-Identifier: GPL-3.0-or-later
//
// The figurines (M28) as meshes: every shipped piece body, every archetype model and
// every body a shipped variant brings assembles into a closed, consistently wound,
// outward-facing manifold with no zero-area triangle; the shipped figurines keep the foot
// and height contract, sit inside their triangle budgets, fuse their elements to the body
// with no floating part and no coplanar overlap, shade their sweep with no seam, and the
// six orthodox silhouettes read apart from one another.
#include <catch2/catch_test_macros.hpp>
#ifdef CB_HAVE_VULKAN
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <numeric>
#include <string>
#include <unordered_map>
#include <vector>

#include "io/figurines.hpp"
#include "io/variant_toml.hpp"
#include "render/board_renderer.hpp"
#include "render/piece_mesh.hpp"
#include "render/vulkan_context.hpp"

using namespace cb;
using namespace cb::render;

namespace {

using F3 = std::array<float, 3>;
F3 sub(F3 a, F3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
F3 cross(F3 a, F3 b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
float dot(F3 a, F3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float len(F3 a) { return std::sqrt(dot(a, a)); }

/// The mesh with coincident vertices welded, its triangles grouped into connected shells.
struct Welded {
  std::vector<F3> pos;
  std::vector<std::array<std::uint32_t, 3>> tris;
  std::vector<std::uint32_t> triOf;  // original triangle index (for its vertex normals)
  std::vector<int> shellOf;          // per triangle
  int shells{0};
};

Welded weld(const ModelMesh& m) {
  Welded w;
  std::map<std::array<std::int64_t, 3>, std::uint32_t> ids;
  std::vector<std::uint32_t> wid(m.vertices.size());
  for (std::size_t i = 0; i < m.vertices.size(); ++i) {
    const auto& v = m.vertices[i];
    const auto q = [](float x) { return std::llround(static_cast<double>(x) * 1e5); };
    const std::array<std::int64_t, 3> key{q(v.pos[0]), q(v.pos[1]), q(v.pos[2])};
    auto it = ids.find(key);
    if (it == ids.end()) {
      it = ids.emplace(key, static_cast<std::uint32_t>(w.pos.size())).first;
      w.pos.push_back({v.pos[0], v.pos[1], v.pos[2]});
    }
    wid[i] = it->second;
  }
  for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3) {
    w.tris.push_back({wid[m.indices[t]], wid[m.indices[t + 1]], wid[m.indices[t + 2]]});
    w.triOf.push_back(static_cast<std::uint32_t>(t / 3));
  }
  // Shells by union-find over the vertices.
  std::vector<std::uint32_t> parent(w.pos.size());
  std::iota(parent.begin(), parent.end(), 0u);
  const auto find = [&](std::uint32_t a) {
    while (parent[a] != a) a = parent[a] = parent[parent[a]];
    return a;
  };
  for (const auto& t : w.tris) {
    parent[find(t[0])] = find(t[1]);
    parent[find(t[0])] = find(t[2]);
  }
  std::map<std::uint32_t, int> label;
  w.shellOf.resize(w.tris.size());
  for (std::size_t i = 0; i < w.tris.size(); ++i) {
    const std::uint32_t root = find(w.tris[i][0]);
    auto it = label.find(root);
    if (it == label.end()) it = label.emplace(root, w.shells++).first;
    w.shellOf[i] = it->second;
  }
  return w;
}

F3 faceNormal(const Welded& w, std::size_t t) {
  const auto& tr = w.tris[t];
  return cross(sub(w.pos[tr[1]], w.pos[tr[0]]), sub(w.pos[tr[2]], w.pos[tr[0]]));
}

/// Every directed edge appears once and its reverse once: closed, manifold, consistently
/// wound. Returns the first offence or an empty string.
std::string manifoldOffence(const Welded& w) {
  std::map<std::pair<std::uint32_t, std::uint32_t>, int> edges;
  for (const auto& t : w.tris) {
    if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) return "a triangle repeats a vertex";
    for (int k = 0; k < 3; ++k) {
      const auto a = t[static_cast<std::size_t>(k)];
      const auto b = t[static_cast<std::size_t>((k + 1) % 3)];
      if (++edges[{a, b}] > 1) return "an edge is used twice in the same direction";
    }
  }
  for (const auto& [e, n] : edges) {
    if (edges.find({e.second, e.first}) == edges.end()) {
      return "edge " + std::to_string(e.first) + "-" + std::to_string(e.second) +
             " has no partner (an open border)";
    }
  }
  return {};
}

float signedVolume(const Welded& w, int shell) {
  double v = 0.0;
  for (std::size_t t = 0; t < w.tris.size(); ++t) {
    if (w.shellOf[t] != shell) continue;
    const auto& tr = w.tris[t];
    v += static_cast<double>(dot(w.pos[tr[0]], cross(w.pos[tr[1]], w.pos[tr[2]]))) / 6.0;
  }
  return static_cast<float>(v);
}

/// Moeller-Trumbore: the ray parameter where segment/ray `o + d*t` meets triangle `t`.
bool hitTriangle(const Welded& w, std::size_t t, F3 o, F3 d, float& tOut) {
  const auto& tr = w.tris[t];
  const F3 e1 = sub(w.pos[tr[1]], w.pos[tr[0]]);
  const F3 e2 = sub(w.pos[tr[2]], w.pos[tr[0]]);
  const F3 p = cross(d, e2);
  const float det = dot(e1, p);
  if (std::abs(det) < 1e-12f) return false;
  const float inv = 1.0f / det;
  const F3 s = sub(o, w.pos[tr[0]]);
  const float u = dot(s, p) * inv;
  if (u < 0.0f || u > 1.0f) return false;
  const F3 q = cross(s, e1);
  const float v = dot(d, q) * inv;
  if (v < 0.0f || u + v > 1.0f) return false;
  tOut = dot(e2, q) * inv;
  return true;
}

bool insideShell(const Welded& w, int shell, F3 p) {
  const F3 d{0.3714f, 0.5571f, 0.7428f};  // an unremarkable direction, no axis or edge
  int hits = 0;
  for (std::size_t t = 0; t < w.tris.size(); ++t) {
    if (w.shellOf[t] != shell) continue;
    float at = 0.0f;
    if (hitTriangle(w, t, p, d, at) && at > 1e-6f) ++hits;
  }
  return (hits % 2) == 1;
}

/// Does any edge of `shell` pass through a triangle of another shell? That is what it
/// means for an element to be fused with the body: the two surfaces cross.
bool crossesAnother(const Welded& w, int shell) {
  for (std::size_t t = 0; t < w.tris.size(); ++t) {
    if (w.shellOf[t] != shell) continue;
    for (int k = 0; k < 3; ++k) {
      const F3 a = w.pos[w.tris[t][static_cast<std::size_t>(k)]];
      const F3 b = w.pos[w.tris[t][static_cast<std::size_t>((k + 1) % 3)]];
      const F3 d = sub(b, a);
      for (std::size_t u = 0; u < w.tris.size(); ++u) {
        if (w.shellOf[u] == shell) continue;
        float at = 0.0f;
        if (hitTriangle(w, u, a, d, at) && at > 1e-4f && at < 1.0f - 1e-4f) return true;
      }
    }
  }
  return false;
}

bool anyVertexOutsideOthers(const Welded& w, int shell) {
  std::vector<bool> seen(w.pos.size(), false);
  for (std::size_t t = 0; t < w.tris.size(); ++t) {
    if (w.shellOf[t] != shell) continue;
    for (const std::uint32_t v : w.tris[t]) {
      if (seen[v]) continue;
      seen[v] = true;
      bool inside = false;
      for (int s = 0; s < w.shells && !inside; ++s) {
        if (s != shell && insideShell(w, s, w.pos[v])) inside = true;
      }
      if (!inside) return true;
    }
  }
  return false;
}

/// Two triangles of different shells lying in one plane and overlapping in it would
/// z-fight. Triangles are bucketed by plane; overlap is a separating-axis test in 2-D.
bool coplanarOverlap(const Welded& w) {
  struct Entry {
    std::size_t tri;
    int shell;
  };
  std::map<std::array<std::int64_t, 4>, std::vector<Entry>> planes;
  std::vector<F3> normals(w.tris.size());
  for (std::size_t t = 0; t < w.tris.size(); ++t) {
    F3 n = faceNormal(w, t);
    const float l = len(n);
    if (l < 1e-20f) continue;
    n = {n[0] / l, n[1] / l, n[2] / l};
    normals[t] = n;
    const float off = dot(n, w.pos[w.tris[t][0]]);
    // A plane and its reverse are the same plane: orient the key so n points "up".
    const float sign =
        (n[2] > 1e-4f || (std::abs(n[2]) <= 1e-4f &&
                          (n[1] > 1e-4f || (std::abs(n[1]) <= 1e-4f && n[0] > 0))))
            ? 1.0f
            : -1.0f;
    const auto q = [](float x, double k) { return std::llround(static_cast<double>(x) * k); };
    planes[{q(sign * n[0], 1e3), q(sign * n[1], 1e3), q(sign * n[2], 1e3), q(sign * off, 1e4)}]
        .push_back({t, w.shellOf[t]});
  }
  const auto overlap2d = [&](std::size_t a, std::size_t b, F3 n) {
    // Project onto the plane's two tangent directions.
    F3 ax = std::abs(n[0]) < 0.9f ? F3{1, 0, 0} : F3{0, 1, 0};
    F3 ty = cross(n, ax);
    ty = {ty[0] / len(ty), ty[1] / len(ty), ty[2] / len(ty)};
    const F3 tx = cross(ty, n);
    std::array<std::array<float, 2>, 3> pa{}, pb{};
    for (int k = 0; k < 3; ++k) {
      const F3 va = w.pos[w.tris[a][static_cast<std::size_t>(k)]];
      const F3 vb = w.pos[w.tris[b][static_cast<std::size_t>(k)]];
      pa[static_cast<std::size_t>(k)] = {dot(va, tx), dot(va, ty)};
      pb[static_cast<std::size_t>(k)] = {dot(vb, tx), dot(vb, ty)};
    }
    const auto separated = [&](const auto& p, const auto& q) {
      for (int k = 0; k < 3; ++k) {
        const auto& e0 = p[static_cast<std::size_t>(k)];
        const auto& e1 = p[static_cast<std::size_t>((k + 1) % 3)];
        const float nx = -(e1[1] - e0[1]), ny = e1[0] - e0[0];
        float pMin = 1e30f, pMax = -1e30f, qMin = 1e30f, qMax = -1e30f;
        for (int j = 0; j < 3; ++j) {
          const float pp = nx * p[static_cast<std::size_t>(j)][0] + ny * p[static_cast<std::size_t>(j)][1];
          const float qq = nx * q[static_cast<std::size_t>(j)][0] + ny * q[static_cast<std::size_t>(j)][1];
          pMin = std::min(pMin, pp);
          pMax = std::max(pMax, pp);
          qMin = std::min(qMin, qq);
          qMax = std::max(qMax, qq);
        }
        const float eps = 1e-5f * std::max(1.0f, std::abs(pMax - pMin));
        if (pMax <= qMin + eps || qMax <= pMin + eps) return true;
      }
      return false;
    };
    return !separated(pa, pb) && !separated(pb, pa);
  };
  for (const auto& [key, list] : planes) {
    for (std::size_t i = 0; i < list.size(); ++i) {
      for (std::size_t j = i + 1; j < list.size(); ++j) {
        if (list[i].shell == list[j].shell) continue;
        if (overlap2d(list[i].tri, list[j].tri, normals[list[i].tri])) return true;
      }
    }
  }
  return false;
}

/// The front-view silhouette (looking along +y: x across, z up), normalised to height,
/// as a bitmap. 1.2 heights wide so the pawn's foot fits.
constexpr int kRasterDefault = 96;
std::vector<bool> silhouette(const ModelMesh& m, int kRaster = kRasterDefault) {
  std::vector<bool> mask(static_cast<std::size_t>(kRaster * kRaster), false);
  const float h = std::max(1e-3f, m.height);
  const float side = static_cast<float>(kRaster);
  const auto px = [&](float x) { return (x / h + 0.6f) / 1.2f * side; };
  const auto py = [&](float z) { return z / h * side; };
  for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3) {
    std::array<std::array<float, 2>, 3> p{};
    for (int k = 0; k < 3; ++k) {
      const auto& v = m.vertices[m.indices[t + static_cast<std::size_t>(k)]];
      p[static_cast<std::size_t>(k)] = {px(v.pos[0]), py(v.pos[2])};
    }
    const int x0 = std::max(0, static_cast<int>(std::floor(std::min({p[0][0], p[1][0], p[2][0]}))));
    const int x1 = std::min(kRaster - 1, static_cast<int>(std::ceil(std::max({p[0][0], p[1][0], p[2][0]}))));
    const int y0 = std::max(0, static_cast<int>(std::floor(std::min({p[0][1], p[1][1], p[2][1]}))));
    const int y1 = std::min(kRaster - 1, static_cast<int>(std::ceil(std::max({p[0][1], p[1][1], p[2][1]}))));
    const auto edge = [](const std::array<float, 2>& a, const std::array<float, 2>& b, float x, float y) {
      return (b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]);
    };
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        const float cx = static_cast<float>(x) + 0.5f, cy = static_cast<float>(y) + 0.5f;
        const float e0 = edge(p[0], p[1], cx, cy), e1 = edge(p[1], p[2], cx, cy),
                    e2 = edge(p[2], p[0], cx, cy);
        if ((e0 >= 0 && e1 >= 0 && e2 >= 0) || (e0 <= 0 && e1 <= 0 && e2 <= 0))
          mask[static_cast<std::size_t>(y * kRaster + x)] = true;
      }
    }
  }
  return mask;
}

float silhouetteDifference(const std::vector<bool>& a, const std::vector<bool>& b) {
  int xorCount = 0, unionCount = 0;
  for (std::size_t i = 0; i < a.size(); ++i) {
    xorCount += a[i] != b[i];
    unionCount += a[i] || b[i];
  }
  return unionCount == 0 ? 0.0f : static_cast<float>(xorCount) / static_cast<float>(unionCount);
}

const std::filesystem::path kSource = CB_SOURCE_DIR;

std::vector<io::Figurine> shipped() {
  auto loaded = io::loadFigurines(kSource / "assets/pieces");
  REQUIRE(loaded.has_value());
  REQUIRE(loaded->size() == 8);
  return *loaded;
}

const io::Figurine& named(const std::vector<io::Figurine>& all, std::string_view name) {
  for (const auto& f : all)
    if (f.name == name) return f;
  FAIL("no figurine " << name);
  return all.front();
}

struct Contract {
  float height;
  std::size_t minTris, maxTris;
};
const std::map<std::string, Contract> kContract = {
    {"dome", {0.62f, 800, 4000}},     {"wedge", {0.88f, 1500, 8000}},
    {"spire", {0.96f, 1500, 8000}},   {"tower", {0.86f, 1500, 8000}},
    {"crown", {1.05f, 2000, 10000}},  {"monolith", {1.18f, 2000, 10000}},
    {"horn", {1.00f, 800, 8000}},     {"chevron", {0.62f, 800, 4000}},
};

/// The checks every assembled body must pass, figurine or not.
void checkManifold(const ModelMesh& mesh, const std::string& what, bool smooth) {
  INFO(what);
  REQUIRE(mesh.indices.size() % 3 == 0);
  REQUIRE(!mesh.indices.empty());
  const Welded w = weld(mesh);
  CHECK(manifoldOffence(w).empty());
  for (std::size_t t = 0; t < w.tris.size(); ++t) {
    const F3 n = faceNormal(w, t);
    const float area = 0.5f * len(n);
    CHECK(area > 1e-9f);
    // Each corner's shading normal agrees with the face it is on: outward, and within
    // the crease angle when smoothed.
    for (int k = 0; k < 3; ++k) {
      const auto& v = mesh.vertices[mesh.indices[3 * t + static_cast<std::size_t>(k)]];
      const F3 vn{v.normal[0], v.normal[1], v.normal[2]};
      CHECK(std::abs(len(vn) - 1.0f) < 1e-3f);
      CHECK(dot(vn, n) / std::max(1e-20f, len(n)) > (smooth ? 0.7f : 0.5f));
    }
  }
  for (int s = 0; s < w.shells; ++s) CHECK(signedVolume(w, s) > 0.0f);
}

}  // namespace

TEST_CASE("every shipped figurine is a closed, outward, consistently wound manifold",
          "[render][figurines]") {
  for (const auto& f : shipped()) checkManifold(assembleModel(f.body), f.name, f.body.smooth);
}

TEST_CASE("every archetype model and every shipped variant body assembles closed",
          "[render][figurines]") {
  for (const char* name : {"dome", "tower", "wedge", "spire", "crown", "monolith", "horn",
                           "chevron", "anything-else"}) {
    const assets::PieceModel m = assets::archetypeModel(name);
    checkManifold(assembleModel(m), std::string("archetype ") + name, m.smooth);
    assets::PieceModel smooth = m;
    smooth.smooth = true;
    checkManifold(assembleModel(smooth), std::string("smoothed archetype ") + name, true);
  }
  for (const auto& entry : std::filesystem::directory_iterator(kSource / "variants")) {
    if (entry.path().extension() != ".toml") continue;
    const auto v = loadVariantFile(entry.path());
    REQUIRE(v.has_value());
    for (const auto& piece : v->pieces) {
      if (!piece.body.has_value()) continue;
      checkManifold(assembleModel(*piece.body),
                    entry.path().stem().string() + " " + piece.name, piece.body->smooth);
    }
  }
}

TEST_CASE("the figurines keep the foot, the height and the triangle budget",
          "[render][figurines]") {
  for (const auto& f : shipped()) {
    INFO(f.name);
    const ModelMesh mesh = assembleModel(f.body);
    const Contract c = kContract.at(f.name);
    CHECK(std::abs(mesh.height - c.height) < 2e-3f);
    float maxR = 0.0f, minZ = 1e9f, maxZ = -1e9f;
    for (const auto& v : mesh.vertices) {
      maxR = std::max(maxR, std::hypot(v.pos[0], v.pos[1]));
      minZ = std::min(minZ, v.pos[2]);
      maxZ = std::max(maxZ, v.pos[2]);
      CHECK(v.height >= 0.0f);
      CHECK(v.height <= 1.0f + 1e-5f);
    }
    CHECK(maxR <= kPieceFootRadius + 1e-3f);
    CHECK(maxR >= kPieceFootRadius - 1e-3f);  // and it does stand on the shared foot
    CHECK(std::abs(minZ) < 1e-5f);
    CHECK(std::abs(maxZ - c.height) < 2e-3f);
    const std::size_t tris = mesh.indices.size() / 3;
    CHECK(tris >= c.minTris);
    CHECK(tris <= c.maxTris);
  }
}

TEST_CASE("a figurine's elements are fused with its body, visible, and never coplanar",
          "[render][figurines]") {
  for (const auto& f : shipped()) {
    INFO(f.name);
    const Welded w = weld(assembleModel(f.body));
    const int expectedShells = 1 + [&] {
      int n = 0;
      for (const auto& e : f.body.elements) {
        (void)e;
        n += assets::copiesOf(f.body.symmetry) == 2 && f.body.symmetry.kind == assets::SymmetryKind::Mirror
                 ? (e.lateral != 0 ? 2 : 1)
                 : assets::copiesOf(f.body.symmetry);
      }
      return n;
    }();
    CHECK(w.shells == expectedShells);
    // The body is the shell with the most triangles; every other shell crosses something.
    std::vector<int> count(static_cast<std::size_t>(w.shells), 0);
    for (const int s : w.shellOf) ++count[static_cast<std::size_t>(s)];
    const int body = static_cast<int>(std::max_element(count.begin(), count.end()) - count.begin());
    for (int s = 0; s < w.shells; ++s) {
      if (s == body) continue;
      INFO("shell " << s);
      CHECK(crossesAnother(w, s));
      CHECK(anyVertexOutsideOthers(w, s));
    }
    CHECK_FALSE(coplanarOverlap(w));
  }
}

TEST_CASE("a lathed figurine shades with no seam round the axis", "[render][figurines]") {
  const auto all = shipped();
  for (const char* name : {"dome", "chevron"}) {
    // At every level the game draws (review round 1: the 12- and 8-segment levels, which
    // a whole army is drawn at, had facet streaks because the fixed crease angle decided
    // the sweep's neighbours one way on one side and the other way on the other).
    for (int lod = 0; lod < kPieceLods; ++lod) {
      const ModelMesh mesh = assembleModel(named(all, name).body, lod);
      for (const auto& v : mesh.vertices) {
        // A surface of revolution's normal lies in the plane through the axis: no part
        // along the tangent. A one-sided average at the 0/360 seam would break this.
        const float r = std::hypot(v.pos[0], v.pos[1]);
        if (r < 1e-4f) continue;
        const float tangential = (-v.pos[1] * v.normal[0] + v.pos[0] * v.normal[1]) / r;
        INFO(name << " lod " << lod << " at z=" << v.pos[2]);
        CHECK(std::abs(tangential) < 1e-3f);
      }
    }
  }
}

TEST_CASE("a smooth lathe is smooth round the axis at any segment count",
          "[render][figurines]") {
  // The sweep's facets approximate a circle, so two facets of one profile segment never
  // crease however coarse the sweep; the crease applies along the profile only. A square
  // step in the profile (the archetype dome's foot to its first rise is a 90-degree turn
  // nowhere; use a model with one) keeps its edge.
  assets::PieceModel m;
  m.smooth = true;
  m.profile.points = {{0, 0}, {300, 0}, {300, 200}, {150, 200}, {150, 500}, {0, 500}};
  for (const int segs : {6, 8, 12, 48}) {
    m.segments = static_cast<std::uint8_t>(segs);
    REQUIRE(assets::validate(m).has_value());
    const ModelMesh mesh = assembleModel(m);
    int creased = 0;
    for (const auto& v : mesh.vertices) {
      const float r = std::hypot(v.pos[0], v.pos[1]);
      if (r < 1e-4f) continue;
      const float tangential = (-v.pos[1] * v.normal[0] + v.pos[0] * v.normal[1]) / r;
      INFO(segs << " segments at z=" << v.pos[2]);
      CHECK(std::abs(tangential) < 1e-3f);
      // The cylinder wall between z 0 and 0.2 has a purely radial normal at its vertices
      // (smooth round the axis); the step at z = 0.2 keeps a crease, so vertices there
      // carry either the wall's radial normal or the ledge's vertical one, never a blend.
      if (std::abs(v.pos[2] - 0.2f) < 1e-5f && std::abs(r - 0.3f) < 1e-4f) {
        const bool radial = std::abs(v.normal[2]) < 1e-3f;
        const bool vertical = std::abs(v.normal[2] - 1.0f) < 1e-3f;
        CHECK((radial || vertical));
        creased += vertical;
      }
    }
    CHECK(creased > 0);
  }
}

TEST_CASE("the six orthodox silhouettes read apart", "[render][figurines]") {
  const auto all = shipped();
  const char* six[] = {"dome", "wedge", "spire", "tower", "crown", "monolith"};
  std::map<std::string, std::vector<bool>> masks;
  for (const char* n : six) masks[n] = silhouette(assembleModel(named(all, n).body));
  for (std::size_t i = 0; i < 6; ++i) {
    for (std::size_t j = i + 1; j < 6; ++j) {
      INFO(six[i] << " vs " << six[j]);
      CHECK(silhouetteDifference(masks[six[i]], masks[six[j]]) > 0.15f);
    }
  }
  // The backward pawn is a pawn turned the other way: the same base and stem, a bowl
  // for a head - alike, but told apart.
  const auto chevron = silhouette(assembleModel(named(all, "chevron").body));
  const float d = silhouetteDifference(masks["dome"], chevron);
  CHECK(d > 0.06f);
  CHECK(d < 0.5f);
}

TEST_CASE("the six read apart at 64 pixels, at the level a 64-pixel piece is drawn",
          "[render][figurines]") {
  // The spec's small size. A piece 64 px tall is drawn at `lodFor(64)`; rasterised at 64
  // px it must still tell its neighbours apart as clearly as the full model does at 96.
  const auto all = shipped();
  const int lod = lodFor(64.0f);
  CHECK(lod == 1);
  const char* six[] = {"dome", "wedge", "spire", "tower", "crown", "monolith"};
  std::map<std::string, std::vector<bool>> masks;
  for (const char* n : six) masks[n] = silhouette(assembleModel(named(all, n).body, lod), 64);
  for (std::size_t i = 0; i < 6; ++i) {
    for (std::size_t j = i + 1; j < 6; ++j) {
      INFO(six[i] << " vs " << six[j]);
      CHECK(silhouetteDifference(masks[six[i]], masks[six[j]]) > 0.15f);
    }
  }
}

TEST_CASE("the mesh library draws an archetype from its figurine and keeps the rest",
          "[render][figurines]") {
  Figurines fig;
  for (const auto& f : shipped()) CHECK(fig.set(f.name, f.body));
  CHECK_FALSE(fig.set("cell", assets::archetypeModel("dome")));
  CHECK_FALSE(fig.set("nonsense", assets::archetypeModel("dome")));
  CHECK(fig.any());
  const MeshLibrary plain = MeshLibrary::build();
  const MeshLibrary dressed = MeshLibrary::build({}, &fig);
  const auto dome = static_cast<std::size_t>(Archetype::Dome);
  CHECK(dressed.ranges[dome].indexCount == assembleModel(*fig.at(Archetype::Dome)).indices.size());
  CHECK(dressed.ranges[dome].indexCount != plain.ranges[dome].indexCount);
  // The accessories are untouched, vertex for vertex.
  for (const Archetype a : {Archetype::Cell, Archetype::Portal, Archetype::Arrow,
                            Archetype::Fillet, Archetype::Disc}) {
    const auto i = static_cast<std::size_t>(a);
    REQUIRE(dressed.ranges[i].indexCount == plain.ranges[i].indexCount);
    for (std::uint32_t k = 0; k < plain.ranges[i].indexCount; ++k) {
      const auto& pv = plain.vertices[static_cast<std::size_t>(plain.ranges[i].vertexOffset) +
                                      plain.indices[plain.ranges[i].firstIndex + k]];
      const auto& dv = dressed.vertices[static_cast<std::size_t>(dressed.ranges[i].vertexOffset) +
                                        dressed.indices[dressed.ranges[i].firstIndex + k]];
      REQUIRE(pv.pos[0] == dv.pos[0]);
      REQUIRE(pv.pos[2] == dv.pos[2]);
      REQUIRE(pv.normal[1] == dv.normal[1]);
    }
  }
  // And a variant's own body still takes its custom slot beside them.
  CustomBody custom;
  custom.slot = 0;
  custom.body = assets::archetypeModel("wedge");
  const MeshLibrary both = MeshLibrary::build({custom}, &fig);
  CHECK(both.ranges[static_cast<std::size_t>(customShape(0))].indexCount == assembleModel(custom.body).indices.size());
  CHECK(both.ranges[dome].indexCount == dressed.ranges[dome].indexCount);
}

TEST_CASE("a rounded element is a ball when its outline is a circle", "[render][figurines]") {
  assets::PieceModel m = assets::archetypeModel("wedge");
  m.elements.clear();
  m.smooth = true;
  assets::Element ball;
  for (int i = 0; i < 24; ++i) {
    const double a = 2.0 * std::numbers::pi * i / 24.0;
    ball.outline.points.push_back({static_cast<std::int16_t>(std::lround(100.0 * std::cos(a))),
                                   static_cast<std::int16_t>(std::lround(100.0 + 100.0 * std::sin(a)))});
  }
  ball.radius = 0;
  ball.height = 400;
  ball.thickness = 200;
  ball.round = 1000;
  m.elements.push_back(ball);
  REQUIRE(assets::validate(m).has_value());
  const ModelMesh mesh = assembleModel(m);
  checkManifold(mesh, "ball", true);
  // Every vertex above the body's top lies on the sphere of radius 0.1 about (0, 0, 0.5).
  for (const auto& v : mesh.vertices) {
    if (v.pos[2] < 0.53f) continue;
    const float r = std::sqrt(v.pos[0] * v.pos[0] + v.pos[1] * v.pos[1] +
                              (v.pos[2] - 0.5f) * (v.pos[2] - 0.5f));
    CHECK(std::abs(r - 0.1f) < 0.004f);
  }
}
#endif

TEST_CASE("every level of detail of every figurine is closed and keeps the contract",
          "[render][figurines]") {
  for (const auto& f : shipped()) {
    const Contract c = kContract.at(f.name);
    std::size_t previous = assembleModel(f.body, 0).indices.size();
    for (int lod = 1; lod < kPieceLods; ++lod) {
      INFO(f.name << " lod " << lod);
      const ModelMesh mesh = assembleModel(f.body, lod);
      checkManifold(mesh, f.name + " lod " + std::to_string(lod), f.body.smooth);
      CHECK(std::abs(mesh.height - c.height) < 2e-3f);
      float maxR = 0.0f, minZ = 1e9f;
      for (const auto& v : mesh.vertices) {
        maxR = std::max(maxR, std::hypot(v.pos[0], v.pos[1]));
        minZ = std::min(minZ, v.pos[2]);
      }
      CHECK(std::abs(maxR - kPieceFootRadius) < 1e-3f);
      CHECK(std::abs(minZ) < 1e-5f);
      CHECK(mesh.indices.size() < previous);
      previous = mesh.indices.size();
    }
    // The coarsest level is what a whole army is drawn at from the game camera.
    CHECK(assembleModel(f.body, kPieceLods - 1).indices.size() / 3 <= 700);
  }
}

TEST_CASE("the level of detail follows the projected height", "[render][figurines]") {
  CHECK(lodFor(400.0f) == 0);
  CHECK(lodFor(kLodPixels[0]) == 0);
  CHECK(lodFor(100.0f) == 1);
  CHECK(lodFor(40.0f) == 2);
  CHECK(lodFor(10.0f) == 3);
  CHECK(lodFor(0.0f) == kPieceLods - 1);
  int last = 0;
  for (float px = 1000.0f; px >= 0.0f; px -= 1.0f) {
    const int lod = lodFor(px);
    CHECK(lod >= last);
    last = lod;
  }
  // A reduced model keeps its foot, top and axis points and thins the rest.
  const auto all = shipped();
  const assets::PieceModel dome = named(all, "dome").body;
  const assets::PieceModel coarse = lodModel(dome, kPieceLods - 1);
  CHECK(coarse.segments == 8);
  CHECK(coarse.profile.points.size() < dome.profile.points.size());
  CHECK(coarse.profile.points.front() == dome.profile.points.front());
  CHECK(coarse.profile.points.back() == dome.profile.points.back());
  CHECK(lodModel(dome, 0) == dome);
  // And the six still read apart at the coarsest level.
  const char* six[] = {"dome", "wedge", "spire", "tower", "crown", "monolith"};
  std::map<std::string, std::vector<bool>> masks;
  for (const char* n : six)
    masks[n] = silhouette(assembleModel(named(all, n).body, kPieceLods - 1));
  for (std::size_t i = 0; i < 6; ++i)
    for (std::size_t j = i + 1; j < 6; ++j) {
      INFO(six[i] << " vs " << six[j]);
      CHECK(silhouetteDifference(masks[six[i]], masks[six[j]]) > 0.12f);
    }
}

TEST_CASE("a reduced model never gains segments and keeps an authored facet count",
          "[render][figurines]") {
  // Review round 1: `max(8, segments >> lod)` raised a square or hexagonal body to an
  // octagon at game distance. "Low values are faceted on purpose" (piece_model.hpp).
  assets::PieceModel m = assets::archetypeModel("dome");
  for (const int segs : {3, 4, 6, 8}) {
    m.segments = static_cast<std::uint8_t>(segs);
    for (int lod = 0; lod < kPieceLods; ++lod) {
      INFO(segs << " segments, lod " << lod);
      CHECK(lodModel(m, lod).segments == segs);
    }
  }
  m.segments = 16;
  CHECK(lodModel(m, 1).segments == 8);
  CHECK(lodModel(m, 3).segments == 8);
  m.segments = 48;
  CHECK(lodModel(m, 1).segments == 24);
  CHECK(lodModel(m, 2).segments == 12);
  CHECK(lodModel(m, 3).segments == 8);
}

TEST_CASE("only a body a level of detail pays for is reduced", "[render][figurines]") {
  // A smooth (M28-format) body or one swept at 24 segments or more is a few thousand
  // triangles and gets the levels; an unsmoothed body authored below that - every
  // pre-M28 designer or variant body, 16 or 20 segments - is drawn as authored at every
  // distance, exactly as it was before this slice, whether or not figurines are on.
  CHECK(lodsPayFor(assets::archetypeModel("crown")) == false);  // 20 segments, flat
  for (const auto& f : shipped()) CHECK(lodsPayFor(f.body));     // smooth, 48 segments
  assets::PieceModel wide = assets::archetypeModel("crown");
  wide.segments = 24;
  CHECK(lodsPayFor(wide));
  assets::PieceModel smooth = assets::archetypeModel("crown");
  smooth.smooth = true;
  CHECK(lodsPayFor(smooth));

  CustomBody square;
  square.slot = 0;
  square.body = assets::archetypeModel("tower");
  square.body.segments = 4;
  CustomBody legacy;
  legacy.slot = 1;
  legacy.body = assets::archetypeModel("crown");  // the default designer body: 20, flat
  CustomBody rich;
  rich.slot = 2;
  rich.body = wide;
  const MeshLibrary lib = MeshLibrary::build({square, legacy, rich});
  for (const CustomBody* c : {&square, &legacy}) {
    const auto s = static_cast<std::size_t>(customShape(c->slot));
    INFO("slot " << c->slot);
    CHECK_FALSE(lib.hasLods[s]);
    CHECK(lib.ranges[s].indexCount == assembleModel(c->body).indices.size());
    // Every level the library hands out is the one authored mesh.
    for (int lod = 0; lod < kPieceLods; ++lod) CHECK(&lib.lodRange(s, lod) == &lib.ranges[s]);
  }
  const auto r = static_cast<std::size_t>(customShape(rich.slot));
  CHECK(lib.hasLods[r]);
  CHECK(lib.lodRange(r, kPieceLods - 1).indexCount < lib.ranges[r].indexCount);
}

TEST_CASE("the mesh library holds the reduced bodies beside the full ones",
          "[render][figurines]") {
  Figurines fig;
  for (const auto& f : shipped()) fig.set(f.name, f.body);
  CustomBody custom;
  custom.slot = 1;
  custom.body = named(shipped(), "crown").body;  // a variant bringing a smooth body
  const MeshLibrary lib = MeshLibrary::build({custom}, &fig);
  for (const Archetype a : {Archetype::Dome, Archetype::Wedge, Archetype::Spire,
                            Archetype::Tower, Archetype::Crown, Archetype::Monolith,
                            Archetype::Horn, Archetype::Chevron, customShape(1)}) {
    const auto s = static_cast<std::size_t>(a);
    INFO(s);
    CHECK(lib.hasLods[s]);
    CHECK(lib.heights[s] > 0.3f);
    std::uint32_t previous = lib.ranges[s].indexCount;
    for (int lod = 1; lod < kPieceLods; ++lod) {
      const MeshRange& r = lib.lodRange(s, lod);
      CHECK(r.indexCount > 0);
      CHECK(r.indexCount < previous);
      CHECK(r.firstIndex + r.indexCount <= lib.indices.size());
      previous = r.indexCount;
    }
  }
  // The accessories and the primitive bodies have one level only.
  for (const Archetype a : {Archetype::Cell, Archetype::Portal, Archetype::Disc}) {
    const auto s = static_cast<std::size_t>(a);
    CHECK_FALSE(lib.hasLods[s]);
    CHECK(&lib.lodRange(s, 2) == &lib.ranges[s]);
  }
  const MeshLibrary plain = MeshLibrary::build();
  CHECK_FALSE(plain.hasLods[static_cast<std::size_t>(Archetype::Dome)]);
}

#ifdef CB_HAVE_VULKAN
TEST_CASE("the level-of-detail thresholds are chosen by the device (M28b)",
          "[render][figurines]") {
  // A software rasteriser (lavapipe) pays per triangle and keeps M28's thresholds; a GPU
  // draws the full model down to a far smaller piece; `Full` is every piece as authored,
  // the A/B for a frame-time measurement.
  for (int i = 0; i < kPieceLods - 1; ++i) {
    const auto k = static_cast<std::size_t>(i);
    CHECK(kLodPixelsGpu[k] < kLodPixels[k]);
    CHECK(kLodPixelsGpu[k] > 0.0f);
    if (i > 0) CHECK(kLodPixelsGpu[k] < kLodPixelsGpu[k - 1]);
  }
  CHECK(lodFor(100.0f, LodProfile::Software) == 1);
  CHECK(lodFor(100.0f, LodProfile::Gpu) == 0);
  CHECK(lodFor(40.0f, LodProfile::Software) == 2);
  CHECK(lodFor(kLodPixelsGpu[0], LodProfile::Gpu) == 0);
  CHECK(lodFor(kLodPixelsGpu[0] - 0.5f, LodProfile::Gpu) == 1);
  CHECK(lodFor(kLodPixelsGpu[2] - 0.5f, LodProfile::Gpu) == kPieceLods - 1);
  CHECK(lodFor(0.0f, LodProfile::Gpu) == kPieceLods - 1);
  for (const float px : {0.0f, 3.0f, 40.0f, 400.0f}) CHECK(lodFor(px, LodProfile::Full) == 0);
  // The default argument is the software profile, which every M28 test above assumes.
  for (const float px : {0.0f, 20.0f, 64.0f, 100.0f, 300.0f})
    CHECK(lodFor(px) == lodFor(px, LodProfile::Software));
  for (const LodProfile p : {LodProfile::Software, LodProfile::Gpu}) {
    int last = 0;
    for (float px = 1000.0f; px >= 0.0f; px -= 0.5f) {
      const int lod = lodFor(px, p);
      CHECK(lod >= last);
      last = lod;
    }
    // A GPU never draws a piece coarser than the software profile does.
    for (float px = 0.0f; px <= 400.0f; px += 0.5f)
      CHECK(lodFor(px, LodProfile::Gpu) <= lodFor(px, LodProfile::Software));
    CHECK(lodProfileFromName(lodProfileName(p)) == p);
  }
  CHECK(lodProfileFromName("full") == LodProfile::Full);
  CHECK_FALSE(lodProfileFromName("auto").has_value());
  CHECK_FALSE(lodProfileFromName("").has_value());
  // The device type decides: a CPU device (lavapipe, llvmpipe) is the software profile,
  // any kind of GPU the GPU one, and a type the driver does not name stays conservative.
  CHECK(lodProfileFor(VK_PHYSICAL_DEVICE_TYPE_CPU) == LodProfile::Software);
  CHECK(lodProfileFor(VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) == LodProfile::Gpu);
  CHECK(lodProfileFor(VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) == LodProfile::Gpu);
  CHECK(lodProfileFor(VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU) == LodProfile::Gpu);
  CHECK(lodProfileFor(VK_PHYSICAL_DEVICE_TYPE_OTHER) == LodProfile::Software);
}

TEST_CASE("the renderer takes its level-of-detail profile from its device; a pin overrides",
          "[render][figurines]") {
  auto ctx = VulkanContext::create();
  REQUIRE(ctx.has_value());
  auto renderer = BoardRenderer::create(*ctx);
  REQUIRE(renderer.has_value());
  CHECK(renderer->lodProfile() == lodProfileFor(ctx->deviceType()));
  CHECK_FALSE(renderer->lodPin().has_value());
  renderer->setLodProfile(LodProfile::Full);
  CHECK(renderer->lodProfile() == LodProfile::Full);
  CHECK(renderer->lodPin() == LodProfile::Full);
  renderer->setLodProfile(LodProfile::Gpu);
  CHECK(renderer->lodProfile() == LodProfile::Gpu);
  renderer->setLodProfile(std::nullopt);
  CHECK(renderer->lodProfile() == lodProfileFor(ctx->deviceType()));
  // The context names what it runs on, so a bench can say which device it measured.
  CHECK_FALSE(ctx->deviceName().empty());
}

// Hidden: prints each figurine's triangle and vertex count, for the record in the plan.
//   build/dev/tests/endspielzero_tests "[figcount]"
TEST_CASE("figurine triangle counts", "[.][figcount]") {
  for (const auto& f : shipped()) {
    for (int lod = 0; lod < kPieceLods; ++lod) {
      const ModelMesh mesh = assembleModel(f.body, lod);
      std::printf("%-9s lod %d %6zu triangles %6zu vertices\n", f.name.c_str(), lod,
                  mesh.indices.size() / 3, mesh.vertices.size());
    }
  }
  const MeshLibrary plain = MeshLibrary::build();
  for (const char* name : {"dome", "wedge", "spire", "tower", "crown", "monolith", "horn",
                           "chevron"}) {
    const auto i = static_cast<std::size_t>(archetypeFromName(name));
    std::printf("primitive %-9s %6u triangles\n", name, plain.ranges[i].indexCount / 3);
  }
}
#endif
