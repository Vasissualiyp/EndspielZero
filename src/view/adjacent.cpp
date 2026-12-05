// SPDX-License-Identifier: GPL-3.0-or-later
#include "view/adjacent.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "view/morph.hpp"

namespace cb::view {

namespace {

bool tokenCue(const PositionView& snapshot, CellId cell) {
  const auto in = [&](std::span<const CellId> cells) {
    return std::find(cells.begin(), cells.end(), cell) != cells.end();
  };
  return cell == snapshot.selected() || cell == snapshot.hover() ||
         in(snapshot.highlighted()) || in(snapshot.pathCells()) ||
         in(snapshot.peekMoves()) || in(snapshot.hintAttackers()) ||
         in(snapshot.hintPath()) || in(snapshot.hintDefenders()) ||
         in(snapshot.hintDefendPath());
}

/// Fold the covering-space coordinate `q` back onto the board through the glued faces,
/// composing the face transforms in the order the engine crosses them (Geometry::
/// stepBoundary: lowest axis first). Returns false when a face on the way is not glued.
bool fold(const Geometry& g, const DimSpec& d, Coord q, Transform& acc) {
  const int guard = 2 * kMaxDims;
  for (int k = 0; k < guard; ++k) {
    int axis = -1;
    Side side = Side::Max;
    for (std::uint8_t a = 0; a < d.dims(); ++a) {
      if (q.c[a] >= d.extent(a)) {
        axis = a;
        side = Side::Max;
        break;
      }
      if (q.c[a] < 0) {
        axis = a;
        side = Side::Min;
        break;
      }
    }
    if (axis < 0) return true;
    const auto a = static_cast<std::uint8_t>(axis);
    if (g.boundaryKind(a, side) != BoundaryKind::Periodic) return false;
    const Transform* xf = g.faceTransform(a, side);
    if (xf == nullptr) return false;
    q = xf->applyToCoord(q);
    acc = xf->compose(acc);
  }
  return false;
}

}  // namespace

std::vector<AdjacentCopy> adjacentCopies(const VariantSpec& v, const ViewConfig& cfg,
                                         int rings) {
  std::vector<AdjacentCopy> out;
  if (rings < 1 || cfg.screenAxes.size() != 2) return out;
  rings = std::min(rings, 3);
  const DimSpec& d = v.dims;
  const std::uint8_t au = cfg.screenAxes[0];
  const std::uint8_t av = cfg.screenAxes[1];

  bool any = false;
  for (int su = -rings; su <= rings; ++su) {
    for (int sv = -rings; sv <= rings; ++sv) {
      AdjacentCopy c;
      c.stepU = static_cast<std::int8_t>(su);
      c.stepV = static_cast<std::int8_t>(sv);
      c.order = static_cast<std::uint8_t>(std::max(std::abs(su), std::abs(sv)));
      // The copy-local frame is the central one, shifted out by whole boards.
      c.viaSeams = Transform::identity(d.dims());
      c.viaSeams.off[au] = static_cast<std::int16_t>(su * d.extent(au));
      c.viaSeams.off[av] = static_cast<std::int16_t>(sv * d.extent(av));
      if (su != 0 || sv != 0) {
        // A representative cell in the middle of the copy; which faces it crosses, and in
        // what order, is the same for every cell of it.
        Coord q(d.dims());
        for (std::uint8_t a = 0; a < d.dims(); ++a) {
          q.c[a] = static_cast<std::int16_t>(d.extent(a) / 2);
        }
        q.c[au] = static_cast<std::int16_t>(q.c[au] + su * d.extent(au));
        q.c[av] = static_cast<std::int16_t>(q.c[av] + sv * d.extent(av));
        Transform acc = Transform::identity(d.dims());
        if (!fold(v.geom, d, q, acc)) continue;
        c.viaSeams = acc.compose(c.viaSeams);
        any = true;
      }
      out.push_back(c);
    }
  }
  if (!any) return {};

  std::sort(out.begin(), out.end(), [](const AdjacentCopy& a, const AdjacentCopy& b) {
    if (a.order != b.order) return a.order > b.order;
    if (a.stepU != b.stepU) return a.stepU < b.stepU;
    return a.stepV < b.stepV;
  });
  return out;
}

Placement copyPlacement(const AdjacentCopy& copy, const Placement& central,
                        const VariantSpec& v, const ViewConfig& cfg) {
  Placement p = central;
  p.x += static_cast<float>(copy.stepU * v.dims.extent(cfg.screenAxes[0]));
  p.y += static_cast<float>(copy.stepV * v.dims.extent(cfg.screenAxes[1]));
  p.cell = sourceCell(copy, central.cell, v);
  return p;
}

Placement copyPlacement(const AdjacentCopy& copy, const Placement& central,
                        const VariantSpec& v, const ViewConfig& cfg, float amount) {
  Placement p = copyPlacement(copy, central, v, cfg);
  if (copy.order == 0) return p;
  // M26.4 the projector throws a copy out of the main board's edge: at the start of the
  // arrival it is still on the board (offset 0), and it travels to its home along its own
  // step - a corner copy along its diagonal, the whole ring as one square.
  const float e = adjacentReveal(amount, copy.order);
  p.x = central.x + e * (p.x - central.x);
  p.y = central.y + e * (p.y - central.y);
  p.z = central.z;
  return p;
}

CellId sourceCell(const AdjacentCopy& copy, CellId copyLocalCell, const VariantSpec& v) {
  return v.dims.toCell(copy.viaSeams.applyToCoord(v.dims.toCoord(copyLocalCell)));
}

BoardEdge boardEdge(const std::vector<Placement>& central) noexcept {
  BoardEdge e;
  if (central.empty()) return e;
  e.minX = e.maxX = central.front().x;
  e.minY = e.maxY = central.front().y;
  for (const Placement& pl : central) {
    e.minX = std::min(e.minX, pl.x);
    e.maxX = std::max(e.maxX, pl.x);
    e.minY = std::min(e.minY, pl.y);
    e.maxY = std::max(e.maxY, pl.y);
  }
  // The board's edge is half a cell beyond its outermost cell centres: a square's extent,
  // not its centre.
  e.minX -= 0.5f;
  e.maxX += 0.5f;
  e.minY -= 0.5f;
  e.maxY += 0.5f;
  return e;
}

float edgeDistance(const BoardEdge& edge, float x, float y) noexcept {
  const float dx = std::max({edge.minX - x, 0.0f, x - edge.maxX});
  const float dy = std::max({edge.minY - y, 0.0f, y - edge.maxY});
  return std::hypot(dx, dy);
}

float projectionStrength(float d, const BoardEdge& edge) noexcept {
  (void)edge;
  const float x = std::max(d, 0.0f) / kProjectionDistance;
  return 1.0f / (1.0f + x * x);
}

float copyStrength(const BoardEdge& edge, float x, float y) noexcept {
  return projectionStrength(edgeDistance(edge, x, y), edge);
}

float projectionMask(const BoardEdge& edge, float x, float y) noexcept {
  const float d = edgeDistance(edge, x, y);
  if (d <= 0.0f) return 0.0f;
  if (d >= kProjectionEdgeFade) return 1.0f;
  const float t = d / kProjectionEdgeFade;
  return t * t * (3.0f - 2.0f * t);
}

Rgba projectedLight(const Rgba& c) noexcept {
  return c;
}

Rgba projectedInk(const Rgba& c, float alpha) noexcept {
  const Rgba lit = projectedLight(c);
  return {lit.r, lit.g, lit.b, alpha};
}

float adjacentReveal(float amount, int order) noexcept {
  if (order <= 0) return 1.0f;
  const float delay = kAdjacentStagger * static_cast<float>(order - 1);
  const float t = std::clamp((amount - delay) / (1.0f - delay), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

AdjacentReveal advanceAdjacentReveal(AdjacentReveal r, bool on, float dt,
                                     float formSpeed) noexcept {
  // From fully off (nothing drawn, whatever the stale reveal says) the copies start at
  // infinity; a switch turned back on while they leave turns them round where they are.
  if (on && !r.wasOn && !r.leaving) r.formed = 0.0f;
  if (on)
    r.leaving = false;
  else if (r.wasOn && r.formed > 0.0f)
    r.leaving = true;
  // Fully off is settled at infinity, so the next switch-on starts there.
  if (!on && !r.leaving)
    r.formed = 0.0f;
  else
    r.formed = advanceFormMorph(r.formed, on ? 1.0f : 0.0f, dt, formSpeed);
  if (r.leaving && r.formed <= 0.0f) r.leaving = false;
  r.wasOn = on;
  return r;
}

float adjacentLeaveSeconds(float formSpeed) noexcept {
  // The reveal travels one unit in 1 / (kFormMorphRate * formSpeed) seconds
  // (`advanceFormMorph`), so that is exactly how long 1 -> 0 takes.
  return 1.0f / (kFormMorphRate * std::max(formSpeed, 0.01f));
}

float adjacentFarZ(const OrbitCamera& cam, const std::vector<Placement>& central,
                   const VariantSpec& v, const ViewConfig& cfg, int rings) {
  // A cell is a unit apart from its neighbour and a piece stands about two tall, so two
  // units of slack cover the cell's own extent and its piece.
  constexpr float kSlack = 2.0f;
  const Vec3 eye = cam.eye();
  float reach = 0.0f;
  for (const AdjacentCopy& copy : adjacentCopies(v, cfg, rings)) {
    if (copy.order == 0) continue;
    for (const Placement& pl : central) {
      const Placement at = copyPlacement(copy, pl, v, cfg);
      reach = std::max(reach, std::hypot(at.x - eye.x, at.y - eye.y, at.z - eye.z));
    }
  }
  return reach > 0.0f ? std::max(cam.farZ, reach + kSlack) : cam.farZ;
}

std::vector<AdjacentCopy> fitAdjacent(std::vector<AdjacentCopy> copies,
                                      std::size_t perBoard, std::size_t maxInstances) {
  int keep = 0;
  for (const AdjacentCopy& c : copies) keep = std::max(keep, static_cast<int>(c.order));
  const auto boards = [&](int rings) {
    return static_cast<std::size_t>(std::count_if(
        copies.begin(), copies.end(),
        [&](const AdjacentCopy& c) { return c.order >= 1 && c.order <= rings; }));
  };
  while (keep > 0 && boards(keep) * perBoard > maxInstances) --keep;
  std::erase_if(copies, [&](const AdjacentCopy& c) { return c.order > keep; });
  return copies;
}

bool copyHighlighted(const std::vector<CopyHighlight>& highlights, int stepU, int stepV,
                     CellId source) noexcept {
  for (const CopyHighlight& h : highlights) {
    if (h.stepU == stepU && h.stepV == stepV && h.source == source) return true;
  }
  return false;
}

CellId copyLocalCell(const AdjacentCopy& copy, CellId central, const VariantSpec& v) {
  if (central == kInvalidCell || central >= v.dims.cellCount()) return kInvalidCell;
  const Coord local = copy.viaSeams.inverse().applyToCoord(v.dims.toCoord(central));
  for (std::uint8_t a = 0; a < v.dims.dims(); ++a) {
    if (local.c[a] < 0 || local.c[a] >= v.dims.extent(a)) return kInvalidCell;
  }
  return v.dims.toCell(local);
}

namespace {

const AdjacentCopy* copyAt(const std::vector<AdjacentCopy>& copies, int u, int v) {
  for (const AdjacentCopy& c : copies) {
    if (c.stepU == u && c.stepV == v) return &c;
  }
  return nullptr;
}

const Placement* placementAt(const std::vector<Placement>& placements, CellId cell) {
  for (const Placement& p : placements) {
    if (p.cell == cell) return &p;
  }
  return nullptr;
}

}  // namespace

float tiledHandover(float progress, bool landsOnCopy) noexcept {
  if (!landsOnCopy) return 0.0f;
  const float begin = 1.0f - kTiledHandover;
  const float t = std::clamp((progress - begin) / kTiledHandover, 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

namespace {

TiledPath tiledRoute(const VariantSpec& v, const ViewConfig& cfg,
                     const std::vector<AdjacentCopy>& copies,
                     const std::vector<Placement>& central, const MovePath& path) {
  TiledPath out;
  out.path = path;
  if (copies.empty() || cfg.screenAxes.size() != 2 || central.empty()) return out;
  if (path.from == kInvalidCell || path.to == kInvalidCell) return out;
  const Placement* first = placementAt(central, path.from);
  const AdjacentCopy* centre = copyAt(copies, 0, 0);
  if (first == nullptr || centre == nullptr) return out;
  const std::uint8_t au = cfg.screenAxes[0];
  const std::uint8_t av = cfg.screenAxes[1];
  const int eu = v.dims.extent(au);
  const int ev = v.dims.extent(av);
  int minU = 0;
  int maxU = 0;
  int minV = 0;
  int maxV = 0;
  for (std::size_t i = 0; i < central.size(); ++i) {
    const int x = static_cast<int>(std::lround(central[i].x));
    const int y = static_cast<int>(std::lround(central[i].y));
    if (i == 0 || x < minU) minU = x;
    if (i == 0 || x > maxU) maxU = x;
    if (i == 0 || y < minV) minV = y;
    if (i == 0 || y > maxV) maxV = y;
  }

  const auto ordinary = [&] {
    TiledPath result;
    result.path = path;
    result.cues = out.cues;
    return result;
  };
  std::vector<Placement> route;
  route.push_back(*first);
  const AdjacentCopy* cur = centre;
  int su = 0;
  int sv = 0;
  int px = static_cast<int>(std::lround(first->x));
  int py = static_cast<int>(std::lround(first->y));
  // The copy-local cell of the current copy that shows `cell`, drawn in the plane: the
  // one place a route cell can be while the piece is in that copy.
  const auto drawn = [&](CellId cell, int u, int w, int& x, int& y) {
    const CellId local = copyLocalCell(*cur, cell, v);
    const Placement* home = local == kInvalidCell ? nullptr : placementAt(central, local);
    if (home == nullptr) return false;
    x = static_cast<int>(std::lround(home->x)) + u * eu;
    y = static_cast<int>(std::lround(home->y)) + w * ev;
    return true;
  };

  for (std::size_t i = 0; i < path.steps.size(); ++i) {
    const PathStep& step = path.steps[i];
    const Placement* dst = placementAt(central, step.to);
    if (dst == nullptr) return ordinary();
    if (step.kind == StepKind::Portal) {
      // The direction the piece left in; its image in the copy's own frame is the
      // displacement the plane sees. Off the drawn plane there is nothing to walk.
      const Direction pre = i == 0 ? path.startDir : path.steps[i - 1].dir;
      const Direction local = cur->viaSeams.inverse().applyToDir(pre);
      for (std::uint8_t a = 0; a < v.dims.dims(); ++a) {
        if (a != au && a != av && local.v[a] != 0) return ordinary();
      }
      px += local.v[au];
      py += local.v[av];
      while (px < minU + su * eu) --su;
      while (px > maxU + su * eu) ++su;
      while (py < minV + sv * ev) --sv;
      while (py > maxV + sv * ev) ++sv;
      const AdjacentCopy* next = copyAt(copies, su, sv);
      if (next == nullptr) return ordinary();  // off the one ring
      cur = next;
      out.path.steps[i].kind = StepKind::Interior;  // on the plane there is no portal
    }
    // Interior, bounce or the far side of a crossing: the piece is in `cur`'s copy, on
    // the cell that shows the board's own destination. (A bounce leads nowhere, so the
    // copies never contain one.)
    if (!drawn(step.to, su, sv, px, py)) return ordinary();
    out.cues.push_back({static_cast<std::int8_t>(su), static_cast<std::int8_t>(sv),
                        step.to, i + 1 == path.steps.size()});
    Placement at = *dst;
    at.x = static_cast<float>(px);
    at.y = static_cast<float>(py);
    route.push_back(at);
  }
  out.route = std::move(route);
  out.stepU = static_cast<std::int8_t>(su);
  out.stepV = static_cast<std::int8_t>(sv);
  return out;
}

}  // namespace

TiledPath tiledPath(const VariantSpec& v, const ViewConfig& cfg,
                    const std::vector<AdjacentCopy>& copies,
                    const std::vector<Placement>& central, const MovePath& path) {
  TiledPath first = tiledRoute(v, cfg, copies, central, path);
  if (!first.route.empty() || path.ties.empty()) return first;
  // M33: two routes of equal length (a queen's two diagonals round a glued board) can end
  // one inside the ring of copies and one outside. The shown route is the first that
  // stays.
  MovePath twin = path;
  twin.ties.clear();
  for (const TiedRoute& tie : path.ties) {
    twin.startDir = tie.startDir;
    twin.steps = tie.steps;
    TiledPath alt = tiledRoute(v, cfg, copies, central, twin);
    if (!alt.route.empty()) return alt;
  }
  return first;
}

std::vector<AdjacentToken> adjacentTokens(const PositionView& snapshot,
                                          const std::vector<AdjacentCopy>& copies,
                                          const std::vector<Placement>& central,
                                          const ViewConfig& cfg, float reveal,
                                          CellId skip) {
  std::vector<AdjacentToken> out;
  if (reveal <= 0.0f) return out;
  const VariantSpec& v = snapshot.variant();
  const BoardEdge edge = boardEdge(central);
  for (const AdjacentCopy& copy : copies) {
    if (copy.order == 0) continue;
    for (const Placement& pl : central) {
      const Placement at = copyPlacement(copy, pl, v, cfg);
      if (at.cell == skip) continue;
      const Piece piece = snapshot.at(at.cell);
      if (piece.empty()) continue;
      const float strength = copyStrength(edge, at.x, at.y);
      // M26.4 round 1 the aperture: nothing is drawn over the board itself.
      const float mask = projectionMask(edge, at.x, at.y);
      if (mask <= 0.0f) continue;
      const float visible = tokenCue(snapshot, at.cell)
                                ? std::max(strength, kProjectionCueFloor)
                                : strength;
      out.push_back({piece, at, copy.order, strength, reveal * visible * mask});
    }
  }
  return out;
}

std::vector<AdjacentToken> arrivingTokens(const PositionView& snapshot,
                                          const std::vector<AdjacentCopy>& copies,
                                          const std::vector<Placement>& central,
                                          const ViewConfig& cfg, float amount,
                                          CellId skip) {
  std::vector<AdjacentToken> out;
  if (adjacentReveal(amount, 1) <= 0.0f) return out;
  const VariantSpec& v = snapshot.variant();
  const BoardEdge edge = boardEdge(central);
  for (const AdjacentCopy& copy : copies) {
    if (copy.order == 0) continue;
    const float reveal = adjacentReveal(amount, copy.order);
    if (reveal <= 0.0f) continue;
    for (const Placement& pl : central) {
      const Placement at = copyPlacement(copy, pl, v, cfg, amount);
      if (at.cell == skip) continue;
      const Piece piece = snapshot.at(at.cell);
      if (piece.empty()) continue;
      // The strength is the settled cell's; the reveal is what is warming up, and the
      // aperture hides a token that is still over the main board (M26.4 round 1).
      const Placement home = copyPlacement(copy, pl, v, cfg);
      const float strength = copyStrength(edge, home.x, home.y);
      const float mask = projectionMask(edge, at.x, at.y);
      if (mask <= 0.0f) continue;
      const float visible = tokenCue(snapshot, at.cell)
                                ? std::max(strength, kProjectionCueFloor)
                                : strength;
      out.push_back({piece, at, copy.order, strength, reveal * visible * mask});
    }
  }
  return out;
}

}  // namespace cb::view
