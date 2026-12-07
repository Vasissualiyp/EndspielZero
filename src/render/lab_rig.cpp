// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/lab_rig.hpp"

#include <algorithm>
#include <functional>
#include <cmath>
#include <map>
#include <numbers>

#include "app/session.hpp"
#include "render/play_surface.hpp"
#include "render/robot_draw.hpp"
#include "render/slab_skin.hpp"
#include "view/board_boot.hpp"
#include "view/rig_move.hpp"

namespace cb::render {
namespace {
constexpr float kBodyBelowFace = 0.13f;  ///< cell centre to the slab body's centre
constexpr float kBodyHalf = 0.185f;      ///< half the slab's thickness, back to cell top
constexpr float kTubeCells = 0.6f * kCellsPerMetre;  ///< one column tube's length
constexpr float kGlowLiftCells = 0.12f * kCellsPerMetre;
constexpr float kGlowRadiusMetres = 2.5f;
constexpr float kTiltDepthMetres =
    0.40f;  ///< the slab depth whose tilt takes the basic window
constexpr std::array<float, 4> kIdentity{0, 0, 0, 1};
constexpr float kTBarSection = 1.3f;  ///< a rack's T-bar, x the yoke's 0.03 m section

float smooth(float x) noexcept {
  x = std::clamp(x, 0.0f, 1.0f);
  return x * x * (3 - 2 * x);
}
view::Vec3 rotate(const std::array<float, 4>& q, const view::Vec3& v) noexcept {
  const view::Vec3 axis{q[0], q[1], q[2]};
  const auto t = view::cross(axis, v) * 2;
  return v + t * q[3] + view::cross(axis, t);
}
float radians(float d) noexcept {
  return d * std::numbers::pi_v<float> / 180;
}
view::Bounds boardBounds(const view::Bounds& lab, const view::RigXform& x) noexcept {
  const auto lo = x.toBoard({lab.minX, lab.minY, lab.minZ});
  const auto hi = x.toBoard({lab.maxX, lab.maxY, lab.maxZ});
  return {lo.x, lo.y, lo.z, hi.x, hi.y, hi.z};
}
/// The world box of a local box (lo..hi) turned by `q` and centred at `c`.
view::Bounds turnedBox(const view::Vec3& c, const view::Vec3& lo, const view::Vec3& hi,
                       const std::array<float, 4>& q) noexcept {
  view::Bounds b{1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f};
  for (int i = 0; i < 8; ++i) {
    const auto w =
        c + rotate(q, {i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z});
    b = {std::min(b.minX, w.x), std::min(b.minY, w.y), std::min(b.minZ, w.z),
         std::max(b.maxX, w.x), std::max(b.maxY, w.y), std::max(b.maxZ, w.z)};
  }
  return b;
}
/// A template's own box relative to its origin (templates are authored unrotated).
std::pair<view::Vec3, view::Vec3> localBox(const LabScene& lab, std::string_view name,
                                           const std::array<float, 3>& mul) {
  const auto* part = lab.part(name);
  const auto b = lab.partBounds(name);
  const auto o = lab.toWorld(part->pos);
  return {{(b.minX - o.x) * mul[0], (b.minY - o.y) * mul[1], (b.minZ - o.z) * mul[2]},
          {(b.maxX - o.x) * mul[0], (b.maxY - o.y) * mul[1], (b.maxZ - o.z) * mul[2]}};
}
std::string bayName(const LabScene& lab, int slot) {
  return lab.doc().deploy->slabBay + "." + std::to_string(slot);
}
view::Vec3 partCentre(const LabScene& lab, const view::RigXform& x,
                      std::string_view name) {
  const auto* p = lab.part(name);
  return p ? x.toBoard(lab.toWorld(p->pos)) : view::Vec3{};
}
}  // namespace

int baySlot(std::size_t slab) noexcept {
  // Slab 0 takes the second bay, not the first: the first bay's slab has the rack's side
  // wall four centimetres from its underside, where the robot's gripper has to reach
  // (M26.8).
  return static_cast<int>((slab + 1) % 8);
}

std::size_t primarySlab(const RigLayout& layout, std::size_t group) noexcept {
  return layout.groups[group].slabs.back();
}

std::vector<int> bracketSlots(const RigLayout& layout) {
  std::vector<int> slot(layout.slabs.size(), -1);
  if (layout.groups.empty() || layout.slabs.empty()) return slot;
  // Every slab has its clip, the jaws' too: a relayout hands the jaws from slab to slab
  // and each clip stays where it is.
  // M35: the clips run along the palm in the order of the slabs' places across it (the groups' masts,
  // left to right), so no rod's low run crosses another's; within a mast group, as before, the
  // tallest slab's clip is outermost and the lowest's innermost (the climbs of a stack stand at one
  // place and run side by side).
  std::vector<std::size_t> groups(layout.groups.size());
  for (std::size_t g = 0; g < groups.size(); ++g) groups[g] = g;
  std::stable_sort(groups.begin(), groups.end(), [&](std::size_t a, std::size_t b) {
    return layout.groups[a].mastFoot.x < layout.groups[b].mastFoot.x;
  });
  int base = 0;
  for (const auto g : groups) {
    std::vector<std::size_t> order(layout.groups[g].slabs.begin(), layout.groups[g].slabs.end());
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
      return layout.paths[a].hangCentre.z > layout.paths[b].hangCentre.z;
    });
    const int n = static_cast<int>(order.size());
    for (int r = 0; r < n; ++r)  // tallest outermost, alternating sides, the lowest in the middle
      slot[order[static_cast<std::size_t>(r)]] = base + (r % 2 == 0 ? r / 2 : n - 1 - (r - 1) / 2);
    base += n;
  }
  return slot;
}

RigLayout::Head headOf(const RigLayout& layout,
                       const std::vector<view::SlabPose>& poses) {
  if (layout.head) return *layout.head;
  const auto primary = primarySlab(layout, 0);
  return {static_cast<int>(primary), poses[primary]};
}

view::Bracket slabBracket(const RigLayout& layout, const view::RobotPose& robot,
                          const std::vector<view::SlabPose>& poses, std::size_t s,
                          const std::vector<int>& slots) {
  const float metre = kCellsPerMetre * layout.xform.labScale;
  const auto& slab = layout.slabs[s];
  const float depth = slab.maxY - slab.minY;
  const float bayD = layout.bayDepth > 0 ? layout.bayDepth : depth;
  const auto tab = view::tabBottom(layout.paths[s].bayQuat, bayD, depth, poses[s], metre);
  view::BracketHold hold;
  hold.floorZ = layout.paths[s].floorZ;
  hold.support = s < layout.support.size() ? layout.support[s] : 1.0f;
  hold.stand = s < layout.stand.size() ? layout.stand[s] : -1.0f;
  return view::bracketOf(robot, poses[s], tab, slots[s],
                         static_cast<int>(layout.slabs.size()), metre, hold);
}

namespace {
float dockHeadingOf(const LabScene& lab) noexcept {
  return radians(lab.doc().deploy->robotHeading);
}
}  // namespace

view::Vec3 dockOf(const LabScene& lab, const view::RigXform& x) noexcept {
  const auto& d = *lab.doc().deploy;
  return x.toBoard(lab.toWorld({d.robotDock[0], d.robotDock[1], d.floorZ}));
}

namespace {
/// The rig for `placements` with the lab at `xform` (placed to fit when null) and, when
/// given, these mast groups (a relayout keeps its groups while the lab eases).
std::optional<RigLayout> build(const LabScene& lab,
                               const std::vector<view::Placement>& placements,
                               const view::RigXform* xform,
                               const std::vector<view::MastGroup>* fixedGroups) {
  const auto& doc = lab.doc();
  if (!doc.deploy || placements.empty()) return std::nullopt;
  const auto& d = *doc.deploy;
  RigLayout out;
  out.volume.min = lab.toWorld(d.min);
  out.volume.max = lab.toWorld(d.max);
  out.volume.railZ = lab.toWorld({0, 0, d.railZ}).z;
  out.volume.mastEdgeGap = d.mastEdgeGap * kCellsPerMetre;
  out.volume.yokeDrop = d.yokeDrop * kCellsPerMetre;
  out.volume.floorZ = lab.toWorld({0, 0, d.floorZ}).z;
  out.floorZ = out.volume.floorZ;
  out.layoutBounds = view::boundsOf(placements);
  out.xform = xform ? *xform : view::placeLayout(out.layoutBounds, out.volume);
  out.slabs = view::slabsOf(placements, kBezelMargin);
  // Masts too close for their carriages merge into racks (M24.6); every layout travels.
  if (fixedGroups) {
    out.groups = *fixedGroups;
    for (auto& g : out.groups) g.mastTopZ = out.xform.toBoard({0, 0, out.volume.railZ}).z;
  } else {
    out.groups = view::routeGroups(view::mastGroups(out.slabs, out.xform, out.volume),
                                   out.volume, out.xform.labScale);
  }
  out.room = boardBounds(lab.roomBounds(), out.xform);
  out.bayPrefix = d.slabBay;
  if (const auto* bay = lab.part(bayName(lab, 0))) {
    out.bayWidth = bay->size[0] * kCellsPerMetre * out.xform.labScale;
    out.bayDepth = bay->size[1] * kCellsPerMetre * out.xform.labScale;
  }

  std::map<std::pair<std::uint32_t, long>, std::uint32_t> slabOf;
  for (std::uint32_t i = 0; i < out.slabs.size(); ++i)
    slabOf[{out.slabs[i].slice,
            std::lround(static_cast<double>(out.slabs[i].z) * 1000)}] = i;
  CellId maxCell = 0;
  for (const auto& p : placements) maxCell = std::max(maxCell, p.cell);
  out.cellSlab.assign(static_cast<std::size_t>(maxCell) + 1, 0);
  for (const auto& p : placements) {
    // A level's slab is the one with its face height; cells below it in a column of
    // levels belong to their own level.
    std::uint32_t best = 0;
    float bestDz = 1e30f;
    for (std::uint32_t i = 0; i < out.slabs.size(); ++i)
      if (out.slabs[i].slice == p.slice && std::abs(out.slabs[i].z - p.z) < bestDz) {
        bestDz = std::abs(out.slabs[i].z - p.z);
        best = i;
      }
    out.cellSlab[p.cell] = best;
  }

  out.slabGroup.assign(out.slabs.size(), 0);
  for (std::uint32_t g = 0; g < out.groups.size(); ++g)
    for (const auto s : out.groups[g].slabs) out.slabGroup[s] = g;

  // Rails: the frame's x extent from the Y rails, its y extent from the X rails.
  const auto& x = out.xform;
  float railMinY = x.toBoard(out.volume.min).y, railMaxY = x.toBoard(out.volume.max).y;
  const float pickX = x.toBoard(out.volume.max).x;
  // M26.5: the floor carriage waits at the pick point, clear of the magazine: its clamp
  // arm reaches into the bay and draws the slab out, so the base itself never has to
  // move while the slab is still in the rack. It only rolls once the load is out.
  const float yokeBelow = view::kSlabBelowFace - kBodyBelowFace + out.volume.yokeDrop;

  // A rack's frame runs in the gaps between its slabs: each slab's arm stands beyond its
  // far edge (halfway to the next slab behind it), its T-bar runs along the row of arms
  // to a spine in the column gap nearest the rack's middle, and the mast stands on the
  // spine beyond the farthest row. Every bar stays out from under the slabs.
  out.arm.assign(out.slabs.size(), {});
  for (auto& group : out.groups) {
    for (const auto s : group.slabs) {
      const auto& slab = out.slabs[s];
      float next = 1e30f;
      for (const auto o : group.slabs)
        if (o != s && out.slabs[o].minY > slab.maxY && out.slabs[o].minX < slab.maxX &&
            out.slabs[o].maxX > slab.minX)
          next = std::min(next, out.slabs[o].minY);
      out.arm[s] = {
          (slab.minX + slab.maxX) * .5f,
          std::min(slab.maxY + out.volume.mastEdgeGap, (slab.maxY + next) * .5f), 0};
    }
    if (!group.rack()) {
      for (const auto s : group.slabs)
        out.arm[s] = {group.mastFoot.x, group.mastFoot.y, 0};
      continue;
    }
    if (fixedGroups) continue;
    std::vector<std::pair<float, float>> spans;
    float far = -1e30f, mid = 0;
    for (const auto s : group.slabs) {
      spans.emplace_back(out.slabs[s].minX, out.slabs[s].maxX);
      far = std::max(far, out.arm[s].y);
      mid += out.arm[s].x / static_cast<float>(group.slabs.size());
    }
    std::sort(spans.begin(), spans.end());
    // The free x gaps between the slabs' x spans; beside the rack if there is none.
    float spine = spans.back().second + out.volume.mastEdgeGap, best = 1e30f;
    float reach = spans.front().second;
    for (std::size_t i = 1; i < spans.size(); ++i) {
      if (spans[i].first > reach) {
        const float gap = (reach + spans[i].first) * .5f;
        if (std::abs(gap - mid) < best) {
          best = std::abs(gap - mid);
          spine = gap;
        }
      }
      reach = std::max(reach, spans[i].second);
    }
    group.mastFoot.x = spine;
    group.mastFoot.y = far;
  }

  // Departures: a column of carriages (one bridge) leaves together, nearest the
  // magazine first, the slots spread over at most 0.5 s (M24.6).
  const auto departures =
      view::departureOrder(out.groups, partCentre(lab, x, bayName(lab, 0)));
  out.groupSlot = departures.slot;
  out.slots = std::max(1, departures.count);
  out.lastLock = view::deployLastLock(out.slots);
  const float step = view::departureStep(out.slots);

  out.bay.assign(out.slabs.size(), -1);
  out.paths.resize(out.slabs.size());
  for (std::uint32_t g = 0; g < out.groups.size(); ++g) {
    const auto& group = out.groups[g];
    const auto& top = out.slabs[group.slabs.front()];
    const int topSlot = baySlot(group.slabs.front());
    const auto topBay = partCentre(lab, x, bayName(lab, topSlot));
    // The lowest slab's yoke rides just under the rail; the stack keeps its spacing.
    const float bottomZ = out.slabs[group.slabs.back()].z;
    // M26.5: a floor carriage carries a slab just clear of its mount, not up at the old
    // gantry rail; the column only has to lift it off the mount.
    const float liftBottom =
        bottomZ - kBodyBelowFace + view::kCarriageLiftMetres * kCellsPerMetre;
    // A rack is carried rigidly: each slab keeps its offset from the rack's mast, and the
    // farthest +X slab is picked up where a single slab would be.
    const auto offsetOf = [&](std::uint32_t s) {
      const auto& slab = out.slabs[s];
      return view::Vec3{(slab.minX + slab.maxX) * .5f - group.mastFoot.x,
                        (slab.minY + slab.maxY) * .5f - group.mastFoot.y, 0};
    };
    float shiftX = -1e30f;
    for (const auto s : group.slabs) shiftX = std::max(shiftX, offsetOf(s).x);
    const auto topOffset = offsetOf(group.slabs.front());
    for (const auto s : group.slabs) {
      const auto& slab = out.slabs[s];
      const int slot = baySlot(s);
      out.bay[s] = s < 8 ? slot : -1;
      const auto* bayPart = lab.part(bayName(lab, slot));
      auto& path = out.paths[s];
      path.bayCentre = partCentre(lab, x, bayName(lab, slot));
      path.bayQuat = bayPart ? quatFromYawPitchRoll(radians(bayPart->rot[0]),
                                                    radians(bayPart->rot[1]),
                                                    radians(bayPart->rot[2]))
                             : kIdentity;
      path.hangCentre = {(slab.minX + slab.maxX) * .5f, (slab.minY + slab.maxY) * .5f,
                         slab.z - kBodyBelowFace};
      path.mastOffset = {group.mastFoot.x - path.hangCentre.x,
                         group.mastFoot.y - path.hangCentre.y, 0};
      path.yokeBelow = yokeBelow;
      path.railZ = group.mastTopZ;
      // M26.8: the robot's wheels stand on the lab floor.
      path.floorZ = out.floorZ;
      // A group is carried as a stack: every slab keeps its height below the top one.
      const float below = top.z - slab.z;
      path.liftZ = liftBottom + (slab.z - bottomZ);
      const auto off = offsetOf(s);
      path.pickCentre = {pickX + off.x - shiftX,
                         std::clamp(topBay.y, railMinY - path.mastOffset.y,
                                    railMaxY - path.mastOffset.y) +
                             off.y - topOffset.y,
                         topBay.z - below};
      path.departure =
          view::kDeployFirstDeparture + step * static_cast<float>(out.groupSlot[g]);
      path.parkCarriage = {path.pickCentre.x + path.mastOffset.x,
                           path.pickCentre.y + path.mastOffset.y, path.railZ};
      path.labScale = x.labScale;
      // The grip rides the back edge: a deeper slab tilts for longer (its back edge
      // swings on a longer arm), in proportion to the square root of its depth beyond a
      // standard board's, so the grip's acceleration stays under M25.3b's cap.
      const float depthMetres = (slab.maxY - slab.minY) / (kCellsPerMetre * x.labScale);
      path.tiltEnd =
          std::min(view::kSlabTravelEnd - .3f,
                   view::kSlabTiltStart +
                       (view::kSlabTiltEnd - view::kSlabTiltStart) *
                           std::max(1.0f, std::sqrt(depthMetres / kTiltDepthMetres)));
    }
  }
  // M26.5b: the lab has one robot, on its one dock, and it holds the whole layout: the
  // first group's lowest slab in its jaws, every other slab on a bracket of its head. No
  // layout spawns a robot, a dock or a pad.
  out.robots.clear();
  if (!out.groups.empty()) {
    const float metre = kCellsPerMetre * x.labScale;
    const auto primary = out.groups[0].slabs.back();
    const auto& slab = out.slabs[primary];
    const float depth = slab.maxY - slab.minY;
    out.robots.push_back(
        view::planRobot(out.paths[primary], dockOf(lab, x), dockHeadingOf(lab),
                        out.bayDepth > 0 ? out.bayDepth : depth, depth, metre));
  }
  return out;
}
}  // namespace

namespace {
/// A point (an instance's centre, a surface vertex) belongs to the slab under it: inside
/// its bezel, on the highest face at or below it (a plinth hangs just under its own
/// face). -1 when none.
int slabUnder(const RigLayout& layout, const float* c) {
  int best = -1;
  float bestDz = 1e30f;
  for (std::size_t s = 0; s < layout.slabs.size(); ++s) {
    const auto& slab = layout.slabs[s];
    if (c[0] < slab.minX - .05f || c[0] > slab.maxX + .05f || c[1] < slab.minY - .05f ||
        c[1] > slab.maxY + .05f)
      continue;
    const float dz = c[2] - slab.z;
    const float rank = dz >= -view::kSlabBelowFace - .05f ? dz : 1e6f - dz;
    if (rank < bestDz) {
      bestDz = rank;
      best = static_cast<int>(s);
    }
  }
  if (best >= 0) return best;
  // Outside every bezel (a timeline's rail and arrow): the nearest slab at its height
  // carries it, so nothing the board draws is left hanging (M24.6).
  float bestD = 1e30f;
  for (std::size_t s = 0; s < layout.slabs.size(); ++s) {
    const auto& slab = layout.slabs[s];
    const float dx = std::max({0.0f, slab.minX - c[0], c[0] - slab.maxX});
    const float dy = std::max({0.0f, slab.minY - c[1], c[1] - slab.maxY});
    const float dz = std::abs(c[2] - slab.z);
    const float d = dx * dx + dy * dy + dz * dz;
    if (d < bestD) {
      bestD = d;
      best = static_cast<int>(s);
    }
  }
  return best;
}
int slabUnder(const RigLayout& layout, const Instance& i) {
  return slabUnder(layout, i.center);
}
/// Rotate `i` rigidly about `pivot` by `q`, then move the pivot to `to`.
void turnInstance(Instance& i, const view::Vec3& pivot, const view::Vec3& to,
                  const std::array<float, 4>& a) {
  const view::Vec3 local{i.center[0] - pivot.x, i.center[1] - pivot.y,
                         i.center[2] - pivot.z};
  const auto w = to + rotate(a, local);
  i.center[0] = w.x;
  i.center[1] = w.y;
  i.center[2] = w.z;
  const std::array<float, 4> b{i.quat[0], i.quat[1], i.quat[2], i.quat[3]};
  i.quat[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
  i.quat[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
  i.quat[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
  i.quat[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}
std::array<float, 4> yawQuat(float yaw) noexcept {
  return {0, 0, std::sin(yaw / 2), std::cos(yaw / 2)};
}
view::RigXform easeXform(const view::RigXform& a, const view::RigXform& b,
                         float f) noexcept {
  return {a.labOrigin + (b.labOrigin - a.labOrigin) * f,
          std::lerp(a.labScale, b.labScale, f)};
}
}  // namespace

std::optional<RigLayout> rigLayout(const LabScene& lab,
                                   const std::vector<view::Placement>& placements,
                                   const view::RigXform* xform) {
  return build(lab, placements, xform, nullptr);
}

std::optional<RigLayout> rigLayoutAfter(const LabScene& lab, const RigLayout& previous,
                                        const std::vector<view::Placement>& placements) {
  auto fresh = build(lab, placements, nullptr, nullptr);
  if (!fresh) return fresh;
  // The lab only moves when the layout outgrows the volume where it stands, or when it
  // would scale differently.
  if (std::abs(fresh->xform.labScale - previous.xform.labScale) < 1e-4f &&
      view::layoutFits(fresh->layoutBounds, previous.xform, fresh->volume))
    return build(lab, placements, &previous.xform, nullptr);
  return fresh;
}

std::vector<view::SlabPose> rigPoses(const RigLayout& layout, RigPhase phase, float age,
                                     float intensity) {
  std::vector<view::SlabPose> out;
  out.reserve(layout.paths.size());
  const float step = view::departureStep(layout.slots);
  for (std::size_t i = 0; i < layout.paths.size(); ++i) {
    const auto& path = layout.paths[i];
    if (phase == RigPhase::Rest) {
      out.push_back(view::slabDeploy(path, 0, 0));
      continue;
    }
    if (phase == RigPhase::Deploy) {
      out.push_back(view::slabDeploy(path, age, intensity));
      continue;
    }
    // Stow: the path reversed in time, the last group first.
    auto reversed = path;
    reversed.departure = 0;
    reversed.reversed = true;
    if (intensity < .5f) {
      out.push_back(view::slabDeploy(reversed, -view::kRobotApproachSeconds - 1.0f, 1));
      continue;
    }
    const int slot = layout.groupSlot[layout.slabGroup[i]];
    const float u = age - step * static_cast<float>(layout.slots - 1 - slot);
    if (u <= 0) {
      out.push_back(view::slabDeploy(path, 0, 0));
      out.back().clampPulse = 0;
    } else {
      out.push_back(view::slabDeploy(reversed, view::kSlabLockSeconds - u, 1));
    }
  }
  return out;
}

std::vector<view::RobotPose> rigRobots(const RigLayout& layout,
                                       const std::vector<view::SlabPose>& poses) {
  std::vector<view::RobotPose> out;
  out.reserve(layout.robots.size());
  for (std::size_t g = 0; g < layout.groups.size() && g < layout.robots.size(); ++g)
    out.push_back(view::robotPose(layout.robots[g], g == 0
                                                        ? headOf(layout, poses).pose
                                                        : poses[primarySlab(layout, g)]));
  return out;
}

std::vector<RigPiece> appendRig(InstanceSet& set, const LabScene& lab,
                                const RigLayout& layout,
                                const std::vector<view::SlabPose>& poses,
                                float backFade, float seconds) {
  std::vector<RigPiece> pieces;
  const auto add = [&](RigPiece::Kind kind, int group, int slab, std::string_view name,
                       const view::Vec3& centre, const std::array<float, 4>& q,
                       const std::array<float, 3>& mul, float alpha = 1, float fade = 1) {
    if (!lab.part(name)) return;
    lab.appendCopyAt(set, name, centre, q, mul, alpha, fade);
    const auto [lo, hi] = localBox(lab, name, mul);
    pieces.push_back({kind, group, slab, turnedBox(centre, lo, hi, q)});
  };
  // A round bar (the yoke template, a cylinder along its local z) from `a` to `b`,
  // `section` x its own (M25.4).
  const auto bar3 = [&](RigPiece::Kind kind, int group, int slab, const view::Vec3& a,
                        const view::Vec3& b, float section) {
    const float len = view::length(b - a);
    if (len < 1e-4f) return;
    add(kind, group, slab, "rig.yoke", (a + b) * .5f, quatZTo(b - a),
        {section, section, len / (0.03f * kCellsPerMetre)});
  };
  const auto& x = layout.xform;
  const float metre = kCellsPerMetre * x.labScale;
  // M26.5b: the lab's one robot (group 0's lowest slab in its jaws) carries the whole
  // layout: every other slab hangs on a bracket of its head. Always drawn: docked and
  // powered down when it has no game to carry, moving along the slab's own path otherwise
  // (`rigRobots`).
  const bool hasRobot = !layout.robots.empty() && !layout.groups.empty();
  const auto head = hasRobot ? headOf(layout, poses) : RigLayout::Head{};
  const std::size_t primary = hasRobot && head.held >= 0
                                  ? static_cast<std::size_t>(head.held)
                                  : layout.slabs.size();
  view::RobotPose robot;
  if (hasRobot) {
    robot = view::robotPose(layout.robots[0], head.pose);
    const auto parts = appendRobot(set, lab, robot, x.labScale, 0, seconds);
    pieces.insert(pieces.end(), parts.begin(), parts.end());
    const auto light =
        appendDockLight(set, lab, layout.robots[0].dock, layout.robots[0].dockHeading,
                        x.labScale, robot.power, 0);
    pieces.insert(pieces.end(), light.begin(), light.end());
    float pulse = 0;
    for (const auto& pose : poses) pulse = std::max(pulse, pose.clampPulse);
    if (pulse > 0)
      add(RigPiece::Kind::Led, 0, -1, "rig.clamp.glow",
          robot.grip + view::Vec3{0, 0, -.03f * metre}, kIdentity, {1, 1, 1}, pulse);
  }
  const auto slots = bracketSlots(layout);
  for (std::size_t g = 0; g < layout.groups.size(); ++g) {
    const auto& group = layout.groups[g];
    const int gi = static_cast<int>(g);
    for (const auto s : group.slabs) {
      const auto& pose = poses[s];
      const int si = static_cast<int>(s);
      const auto& slab = layout.slabs[s];
      const auto& path = layout.paths[s];
      const float width = slab.maxX - slab.minX, depth = slab.maxY - slab.minY;
      const float bayW = layout.bayWidth > 0 ? layout.bayWidth : width;
      const float bayD = layout.bayDepth > 0 ? layout.bayDepth : depth;
      // A slab other than the jaws' hangs on its bracket: from its clip on the palm,
      // along a low rod, up behind its back edge, in to the foot of its handle (which it
      // closes on once reached).
      if (hasRobot && s != primary) {
        const auto b = slabBracket(layout, robot, poses, s, slots);
        if (b.reach > 0.002f) {
          bar3(RigPiece::Kind::Bracket, 0, si, b.root, b.out, kBracketSection);
          bar3(RigPiece::Kind::Bracket, 0, si, b.out, b.foot, kBracketSection);
          bar3(RigPiece::Kind::Bracket, 0, si, b.foot, b.head, kBracketSection);
          bar3(RigPiece::Kind::Bracket, 0, si, b.head, b.tip, kBracketSection);
          bar3(RigPiece::Kind::Bracket, 0, si, b.tip,
               b.tip + view::Vec3{0, 0, .02f * metre}, kBracketCollar);
        }
        // A slab set down beyond the rod's range stands on a post from the floor, behind its
        // back edge, and the handle is drawn in to it: the same climb the rod would make.
        if (b.stand > 0.002f) {
          bar3(RigPiece::Kind::Bracket, 0, si, b.post, b.climb, kBracketSection);
          bar3(RigPiece::Kind::Bracket, 0, si, b.climb, b.in, kBracketSection);
          bar3(RigPiece::Kind::Bracket, 0, si, b.in, b.in + view::Vec3{0, 0, .02f * metre},
               kBracketCollar);
        }
      }
      if (pose.inBay) continue;
      // How far from edge-on to face-up: the back grows from the bay's size with it, as
      // the board it carries does (carryBoard).
      const float w0 = std::abs(path.bayQuat[3]);
      const float f =
          w0 >= 1 ? 1.0f : std::clamp((std::abs(pose.quat[3]) - w0) / (1 - w0), 0.f, 1.f);
      const float backSize = 0.44f * kCellsPerMetre;
      if (backFade > 0)
        add(RigPiece::Kind::Back, gi, si, "rig.slab.back",
            pose.centre + rotate(pose.quat, {0, 0, -kBodyHalf}), pose.quat,
            {std::lerp(bayW, width, f) / backSize, std::lerp(bayD, depth, f) / backSize,
             1},
            1, backFade);
      // The slab's handle: a tab under its back edge, which the jaws or its bracket close
      // on.
      if (hasRobot) {
        const view::Vec3 tab =
            pose.centre +
            rotate(pose.quat, view::gripLocal(std::lerp(bayD, depth, f), metre) +
                                  view::Vec3{0, 0, -.5f * view::kRobotTabDrop * metre});
        add(RigPiece::Kind::Tab, gi, si, "rig.robot.tab", tab, pose.quat,
            {view::kRobotTabLength * x.labScale / lab.part("rig.robot.tab")->size[0],
             view::kRobotTabWidth * x.labScale / lab.part("rig.robot.tab")->size[1],
             view::kRobotTabDrop * x.labScale / lab.part("rig.robot.tab")->size[2]});
      }
      // The jaws' slab sits on its mount plates; a yoke runs from its boss under the slab
      // to the plate at its back edge.
      if (s == primary && pose.quat[3] > .999f) {
        const float yokeZ = pose.centre.z - path.yokeBelow;
        const auto inboard =
            pose.centre +
            rotate(pose.quat, view::Vec3{0,
                                         std::lerp(bayD, depth, f) * .5f -
                                             (view::kRobotTabInset + .085f) * metre,
                                         0});
        bar3(RigPiece::Kind::Yoke, gi, si, {pose.centre.x, pose.centre.y, yokeZ},
             {inboard.x, inboard.y, yokeZ}, 1);
      }
    }
  }
  return pieces;
}

std::vector<RigPiece> appendDockedRobot(InstanceSet& set, const LabScene& lab,
                                        const view::RigXform* xform, float seconds) {
  std::vector<RigPiece> pieces;
  if (!lab.doc().deploy) return pieces;
  const view::RigXform identity{};
  const auto& x = xform ? *xform : identity;
  view::RobotPlan plan;
  plan.metre = kCellsPerMetre * x.labScale;
  plan.dock = dockOf(lab, x);
  plan.dockHeading = dockHeadingOf(lab);
  plan.floorZ = plan.dock.z;
  view::SlabPose docked;
  docked.pathTime = -view::kRobotApproachSeconds - 1;
  // The palm is turned by the slab it would hold: the docked game robot holds its slab
  // edge-on in its bay, so the menu's docked robot has the same hand (menu and game agree
  // frame by frame).
  const auto* bayPart = lab.part(bayName(lab, 0));
  docked.quat =
      bayPart ? quatFromYawPitchRoll(radians(bayPart->rot[0]), radians(bayPart->rot[1]),
                                     radians(bayPart->rot[2]))
              : kIdentity;
  const auto robot = view::robotPose(plan, docked);
  pieces = appendRobot(set, lab, robot, x.labScale, 0, seconds);
  const auto light =
      appendDockLight(set, lab, plan.dock, plan.dockHeading, x.labScale, robot.power, 0);
  pieces.insert(pieces.end(), light.begin(), light.end());
  return pieces;
}

namespace {
/// Per slab: its pivot (the deployed centre), its pose and its size from edge-on in the
/// bay (the parked slab's footprint) to its own once face-up.
struct SlabCarry {
  bool moves{false}, hidden{false};
  view::Vec3 pivot, centre, scale{1, 1, 1};
  std::array<float, 4> quat{};
};
std::vector<SlabCarry> carriesOf(const RigLayout& layout,
                                 const std::vector<view::SlabPose>& poses) {
  std::vector<SlabCarry> carry(layout.slabs.size());
  for (std::size_t s = 0; s < carry.size(); ++s) {
    const auto& pose = poses[s];
    auto& c = carry[s];
    if (pose.clamped) continue;
    c.moves = true;
    c.hidden = pose.inBay;
    c.pivot = layout.paths[s].hangCentre;
    c.centre = pose.centre;
    c.quat = pose.quat;
    const auto& slab = layout.slabs[s];
    const auto& path = layout.paths[s];
    const float w0 = std::abs(path.bayQuat[3]);
    const float f =
        w0 >= 1 ? 1.0f : std::clamp((std::abs(pose.quat[3]) - w0) / (1 - w0), 0.f, 1.f);
    if (layout.bayWidth > 0 && layout.bayDepth > 0) {
      c.scale.x = std::lerp(layout.bayWidth / (slab.maxX - slab.minX), 1.0f, f);
      c.scale.y = std::lerp(layout.bayDepth / (slab.maxY - slab.minY), 1.0f, f);
      c.scale.z = std::lerp(std::min(c.scale.x, c.scale.y), 1.0f, f);
    }
  }
  return carry;
}
void carryInstance(Instance& i, const SlabCarry& c) {
  if (!c.moves) return;
  if (c.hidden) {
    i.scale[0] = i.scale[1] = i.scale[2] = 0;
    return;
  }
  const view::Vec3 local{(i.center[0] - c.pivot.x) * c.scale.x,
                         (i.center[1] - c.pivot.y) * c.scale.y,
                         (i.center[2] - c.pivot.z) * c.scale.z};
  const auto w = c.centre + rotate(c.quat, local);
  i.center[0] = w.x;
  i.center[1] = w.y;
  i.center[2] = w.z;
  i.scale[0] *= c.scale.x;
  i.scale[1] *= c.scale.y;
  i.scale[2] *= c.scale.z;
  // q = carry * own (Hamilton product, x y z w).
  const auto& a = c.quat;
  const std::array<float, 4> b{i.quat[0], i.quat[1], i.quat[2], i.quat[3]};
  i.quat[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
  i.quat[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
  i.quat[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
  i.quat[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}
/// A surface-mesh vertex rides its slab like an instance (M25.3): its position through
/// the carry, its normal turned (through the inverse of the edge-on shrink), and every
/// vertex of a slab still in its bay on one point, so its triangles vanish.
void carryVertex(MeshVertex& v, const SlabCarry& c) {
  if (!c.moves) return;
  if (c.hidden) {
    v.pos[0] = c.centre.x;
    v.pos[1] = c.centre.y;
    v.pos[2] = c.centre.z;
    return;
  }
  const view::Vec3 local{(v.pos[0] - c.pivot.x) * c.scale.x,
                         (v.pos[1] - c.pivot.y) * c.scale.y,
                         (v.pos[2] - c.pivot.z) * c.scale.z};
  const auto w = c.centre + rotate(c.quat, local);
  v.pos[0] = w.x;
  v.pos[1] = w.y;
  v.pos[2] = w.z;
  auto n = rotate(c.quat, {v.normal[0] / c.scale.x, v.normal[1] / c.scale.y,
                           v.normal[2] / c.scale.z});
  if (const float l = view::length(n); l > 0) n = n * (1 / l);
  v.normal[0] = n.x;
  v.normal[1] = n.y;
  v.normal[2] = n.z;
}
/// Every board instance list a carry moves. The surface mesh's identity instances are
/// left alone: its vertices are carried themselves (M25.3), so moving those too would
/// carry the sheet twice.
template <typename F>
void eachBoardInstance(InstanceSet& set, F&& f) {
  std::vector<bool> surface;
  if (!set.surfaceVertices.empty()) {
    surface.assign(set.instances.size(), false);
    const auto mark = [&](std::uint32_t i) {
      if (i < surface.size()) surface[i] = true;
    };
    mark(set.surfaceInstance);
    for (const auto& d : set.surfaceDraws) mark(d.instance);
  }
  for (std::size_t k = 0; k < set.instances.size(); ++k)
    if (surface.empty() || !surface[k]) f(set.instances[k]);
  for (auto* list : {&set.shadows, &set.flourish, &set.adjacent})
    for (auto& i : *list) f(i);
  if (set.standbyLed) f(*set.standbyLed);
}
}  // namespace

void carryBoard(InstanceSet& set, const RigLayout& layout,
                const std::vector<view::SlabPose>& poses) {
  if (layout.slabs.empty() || poses.size() != layout.slabs.size()) return;
  if (std::all_of(poses.begin(), poses.end(), [](const auto& p) { return p.clamped; }))
    return;
  const auto carry = carriesOf(layout, poses);
  eachBoardInstance(set, [&](Instance& i) {
    const int s = slabUnder(layout, i);
    if (s >= 0) carryInstance(i, carry[static_cast<std::size_t>(s)]);
  });
  for (auto& v : set.surfaceVertices) {
    const int s = slabUnder(layout, v.pos);
    if (s >= 0) carryVertex(v, carry[static_cast<std::size_t>(s)]);
  }
}

bool hiddenInGame(const io::LabPart& part, const RigLayout& layout,
                  const std::vector<view::SlabPose>& poses) {
  // The parked slab `<prefix>.N` and its handle `<prefix>.N.tab` leave the rack together.
  std::string_view name = part.name;
  if (name.ends_with(".tab")) name.remove_suffix(4);
  const auto dot = name.rfind('.');
  if (dot == std::string_view::npos || dot + 2 != name.size()) return false;
  const char c = name.back();
  if (c < '0' || c > '7') return false;
  if (name.substr(0, dot) != layout.bayPrefix) return false;
  const int slot = c - '0';
  for (std::size_t i = 0; i < layout.bay.size(); ++i)
    if (layout.bay[i] == slot && !poses[i].inBay) return true;
  return false;
}

namespace {
// A changed layout can ask the rack to reach farther than any default game. Calibrate
// once when the move is created, with headroom for 60 Hz sampling and the causal swing.
float rackTimeScale(view::SlabPathSpec path) {
  path.departure = 0;
  double scale = 1;
  const double metre = static_cast<double>(kCellsPerMetre * path.labScale);
  for (bool reverse : {false, true}) {
    path.reversed = reverse;
    auto last = view::slabDeploy(path, -1.f / 240, 1).centre;
    std::array<double, 3> velocity{};
    for (int i = 0; i <= static_cast<int>((view::kSlabLockSeconds + .1f) * 240); ++i) {
      const auto p = view::slabDeploy(path, static_cast<float>(i) / 240, 1).centre;
      const std::array<double, 3> v{
          (static_cast<double>(p.x) - static_cast<double>(last.x)) * 240 / metre,
          (static_cast<double>(p.y) - static_cast<double>(last.y)) * 240 / metre,
          (static_cast<double>(p.z) - static_cast<double>(last.z)) * 240 / metre};
      double speed2 = 0, acceleration2 = 0;
      for (std::size_t k = 0; k < 3; ++k) {
        speed2 += v[k] * v[k];
        const double a = (v[k] - velocity[k]) * 240;
        acceleration2 += a * a;
      }
      scale = std::max({scale, std::sqrt(speed2) / .75, std::abs(v[2]) / .45,
                        std::sqrt(std::sqrt(acceleration2) / 1.3)});
      last = p;
      velocity = v;
    }
  }
  return static_cast<float>(scale);
}
}  // namespace

namespace {
/// Seconds a slab's rod or post takes to come out or go in as the jaws take it or let it
/// go, or as its post comes down or goes up.
constexpr float kHandSeconds = 0.3f;
constexpr float kNever = 1e9f;
/// The longest a relayout may keep the player waiting, with the unform lead of a formed shape (M35).
constexpr float kRelayoutBudgetSeconds = 15.0f;
/// How far behind a slab's handle the chassis is counted to stand where it swings round behind a turning slab
/// (`Relayout::swing`), metres: the turn counts as that much more travel for the chassis' own caps.
constexpr float kChassisTurnMetres = 0.5f;
/// The least a planned arm may be from a slab it does not hold, metres (the tests assert 2.5 cm, a sampling step looser).
constexpr float kArmClearMetres = 0.03f;
/// A rod is fully out this long before the jaws let go of its slab (and a post fully down before the
/// rod gives way): two holders share every handover.
constexpr float kOverlapSeconds = 0.1f;

/// How far `point` is from slab `o` as drawn (its face grows from edge-on in its bay to face-up),
/// board units; 0 inside.
float slabDistance(const RigLayout& layout, const std::vector<view::SlabPose>& poses, std::size_t o,
                   const view::Vec3& point) {
  const auto& other = layout.slabs[o];
  const auto& pose = poses[o];
  const float width = other.maxX - other.minX, depth = other.maxY - other.minY;
  const float bayW = layout.bayWidth > 0 ? layout.bayWidth : width;
  const float bayD = layout.bayDepth > 0 ? layout.bayDepth : depth;
  const float w0 = std::abs(layout.paths[o].bayQuat[3]);
  const float g = w0 >= 1 ? 1.0f : std::clamp((std::abs(pose.quat[3]) - w0) / (1 - w0), 0.f, 1.f);
  const std::array<float, 4> inverse{-pose.quat[0], -pose.quat[1], -pose.quat[2], pose.quat[3]};
  const auto local = rotate(inverse, point - pose.centre);
  const float dx = std::max(0.0f, std::abs(local.x) - std::lerp(bayW, width, g) * .5f);
  const float dy = std::max(0.0f, std::abs(local.y) - std::lerp(bayD, depth, g) * .5f);
  const float dz = std::max(0.0f, std::abs(local.z) - view::kSlabHalfThickness);
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}

/// The robot's arm (shoulder-elbow-wrist, but for the last 0.2 m of the forearm, the hand, which
/// goes to a handle) against every slab the jaws do not hold, metres.
float armClearance(const RigLayout& layout, const std::vector<view::SlabPose>& poses,
                   const view::RobotPose& robot, int held, float metre) {
  float least = 1e9f;
  const std::array<std::pair<view::Vec3, view::Vec3>, 2> links{
      std::pair{robot.shoulderAt, robot.elbowAt}, std::pair{robot.elbowAt, robot.wristAt}};
  for (const auto& [a, b] : links) {
    const int steps = std::max(1, static_cast<int>(view::length(b - a) / (.03f * metre)));
    for (int k = 0; k <= steps; ++k) {
      const auto point = a + (b - a) * (static_cast<float>(k) / static_cast<float>(steps));
      if (view::length(point - robot.wristAt) < .2f * metre) continue;
      for (std::size_t o = 0; o < layout.slabs.size(); ++o) {
        if (static_cast<int>(o) == held || poses[o].inBay) continue;
        least = std::min(least, slabDistance(layout, poses, o, point) / metre);
      }
    }
  }
  return least;
}

/// The windows (age, before `timeScale`) in which the jaws hold each new slab. A staged
/// relayout hands a slab over twice: its rod gives way as the jaws take it and is out again
/// before they let go (`stageHead`), so some holder always has it (M35).
std::vector<std::vector<Relayout::Window>> jawWindows(const Relayout& move) {
  std::vector<std::vector<Relayout::Window>> holds(move.to.slabs.size());
  const auto& steps = move.steps;
  if (steps.empty() || move.headFrom < 0 || move.headTo < 0) return holds;
  const auto hold = [&](int s) -> std::vector<Relayout::Window>& {
    return holds[static_cast<std::size_t>(s)];
  };
  const bool carrying = steps.front().kind == Relayout::Step::Kind::Carry;
  hold(move.headFrom)
      .push_back({-kNever, carrying && steps.front().slab == move.headFrom ? steps.front().end
                                                                           : steps.front().start});
  for (std::size_t i = 0; i < steps.size(); ++i) {
    if (steps[i].kind != Relayout::Step::Kind::Carry) continue;
    if (i == 0 && steps[i].slab == move.headFrom) continue;
    hold(steps[i].slab).push_back({steps[i].start, steps[i].end});
  }
  if (steps.back().kind == Relayout::Step::Kind::Carry && steps.back().slab == move.headTo) {
    hold(move.headTo).back().to = kNever;
  } else {
    hold(move.headTo).push_back({steps.back().end, kNever});
  }
  return holds;
}

/// A staged relayout's candidate plan.
struct StagePlan {
  std::vector<Relayout::Step> steps;
  std::vector<view::RelayoutSpec> specs;  ///< the slabs' moves, each by the route the plan chose
  std::vector<float> startAt;
  float seconds{0};
  float standMetres{0};  ///< the chassis' extra stand-back for the whole relayout (`Relayout::standMetres`)
};

/// M26.5b round 2 and M35: the staged plan of a physical relayout (see `Relayout::Step`). The
/// head holds one slab in its jaws at a time and every other slab hangs on its rod, so a slab
/// the jaws are not on can move too, riding its rod, while the jaws hold theirs: all the slabs
/// of a layout change move at once (each when nothing is in its way) with the jaws on one of
/// them, chosen so every rod stays within the head's range; the hand then goes empty to the new
/// primary slab. Where no one lead reaches them all (an eight-slab rack spread over a wide row)
/// the jaws take the change in rounds: each round the lead that lets the most slabs go at once,
/// the hand going empty to the next lead in between (M35 round 1). A slab set down beyond the
/// rod's range stands on its post (`Relayout::posts`), which comes down while the rod still
/// holds. A plan is kept only when the arm clears every slab it does not hold at every frame.
/// Where no plan holds the hand carries one slab at a time (the M26.5b round 2 plan, nearest
/// first), the same rules otherwise. Not staged when the jaws' old or new slab is not a carried
/// one, when anything arrives or leaves (the front end sends such a game into VR instead), or
/// when the layout is beyond the rack's eight bays.
void stageRelayout(Relayout& r, const LabScene& lab,
                   const std::vector<view::Placement>& toPlacements) {
  if (r.from.slabs.size() > 8 || r.to.slabs.size() > 8 || r.from.groups.empty() ||
      r.to.groups.empty() || r.to.robots.empty() || !r.arrivals.empty() || !r.leaving.empty())
    return;
  const int fp = static_cast<int>(primarySlab(r.from, 0)),
            tp = static_cast<int>(primarySlab(r.to, 0));
  int q = -1;
  bool tpMatched = false;
  for (const auto& m : r.matches) {
    if (m.from == fp) q = m.to;
    if (m.to == tp && m.from >= 0) tpMatched = true;
  }
  if (q < 0 || !tpMatched) return;
  const auto at = [&](int t) -> const view::RelayoutSpec& {
    return r.specs[static_cast<std::size_t>(t)];
  };
  const auto moves = [&](int t) {
    const auto& sp = at(t);
    return view::length(sp.to - sp.from) >= kRelayoutStillCells || std::abs(sp.toYaw - sp.fromYaw) >= 1e-3f;
  };
  std::vector<int> pending;
  for (const auto& m : r.matches)
    if (m.from >= 0 && m.to >= 0 && moves(m.to)) pending.push_back(m.to);
  std::sort(pending.begin(), pending.end());
  // A slab may be taken when nothing that has not moved yet sits where it will be put
  // down (the destination is clear). Under a neighbour it slides out flat instead of
  // lifting (lift 0), and so a stack is cleared from the bottom: each slab sinks toward
  // the plane the one below it left, never into anything. Where no slab has a clear
  // destination the nearest goes anyway.
  const float labScale = r.to.xform.labScale;
  const auto half = [&](int t) {
    const auto& slab = r.to.slabs[static_cast<std::size_t>(t)];
    return std::pair{(slab.maxX - slab.minX) * .5f / labScale,
                     (slab.maxY - slab.minY) * .5f / labScale};
  };
  std::vector<bool> moved(r.to.slabs.size(), false);
  const auto where = [&](int t) {
    return moved[static_cast<std::size_t>(t)] ? at(t).to : at(t).from;
  };
  const auto overlap = [&](int a, const view::Vec3& pa, int b, const view::Vec3& pb) {
    const auto [ax, ay] = half(a);
    const auto [bx, by] = half(b);
    return std::abs(pa.x - pb.x) < ax + bx && std::abs(pa.y - pb.y) < ay + by;
  };
  const float clearance =
      (0.08f + 0.12f) * kCellsPerMetre;  // the lift and a slab's own depth
  const auto above = [&](int k) {        // something hangs just over k
    for (const auto& m : r.matches) {
      const int j = m.to;
      if (j < 0 || m.from < 0 || j == k) continue;
      const auto pj = where(j), pk = where(k);
      if (overlap(k, pk, j, pj) && pj.z > pk.z && pj.z - pk.z < clearance) return true;
    }
    return false;
  };
  const auto underNeighbour = [&](int k) {  // k will settle just under a slab that is already there
    for (const auto& m : r.matches) {
      const int j = m.to;
      if (j < 0 || m.from < 0 || j == k) continue;
      const auto pj = where(j), dest = at(k).to;
      if (overlap(k, dest, j, pj) && pj.z > dest.z && pj.z - dest.z < clearance) return true;
    }
    return false;
  };
  const auto landing = [&](int k) {  // an unmoved slab sits where k is going
    for (const auto& m : r.matches) {
      const int j = m.to;
      if (j < 0 || m.from < 0 || j == k || moved[static_cast<std::size_t>(j)]) continue;
      if (overlap(k, at(k).to, j, at(j).from) &&
          std::abs(at(j).from.z - at(k).to.z) < clearance)
        return true;
    }
    return false;
  };
  // The empty hand goes from the grip of slab `a` (as it stands at its start, or at its end: `aEnd`) to the
  // grip of slab `b`: the grips are on the slabs' back edges, so two slabs that stand turned differently
  // are further apart than their centres (M35 round 2).
  const float labScaleOf = r.to.xform.labScale;
  const auto gripLab = [&](int t, bool end, bool withWrist) {
    const auto ti = static_cast<std::size_t>(t);
    const auto& slab = r.to.slabs[ti];
    const float depth = slab.maxY - slab.minY;
    const float bayD = r.to.bayDepth > 0 ? r.to.bayDepth : depth;
    const float yaw = end ? at(t).toYaw : at(t).fromYaw;
    const auto q4 = yawQuat(yaw);
    const float metreOf = kCellsPerMetre * labScaleOf;
    auto local = view::gripLocal(view::gripDepth(r.to.paths[ti].bayQuat, bayD, depth, q4), metreOf);
    // The chassis stands behind the wrist, a few centimetres off the grip: both are held to the caps (the wrist
    // turns about the handle as the hand turns).
    if (withWrist) local = local + view::Vec3{view::kRobotWristLocal[0] * metreOf, view::kRobotWristLocal[1] * metreOf,
                                              view::kRobotWristLocal[2] * metreOf};
    return (end ? at(t).to : at(t).from) + rotate(q4, local) * (1.0f / labScaleOf);
  };
  const auto travelSeconds = [&](int a, bool aEnd, int b, bool bEnd) {
    const auto ga = gripLab(a, aEnd, false), gb = gripLab(b, bEnd, false);
    const auto wa = gripLab(a, aEnd, true), wb = gripLab(b, bEnd, true);
    // Where the chassis swings round behind the hand, the turn between the two grips is travel for it too.
    const float swung = r.swing ? kChassisTurnMetres * kCellsPerMetre *
                                      std::abs(std::remainder((bEnd ? at(b).toYaw : at(b).fromYaw) -
                                                                  (aEnd ? at(a).toYaw : at(a).fromYaw),
                                                              2 * std::numbers::pi_v<float>))
                                : 0.0f;
    // (and the wrist swings about the handle through the turn between the two: its arc counts as travel)
    const float arc = view::kRobotWristLocal[1] * kCellsPerMetre *
                      std::abs(std::remainder((bEnd ? at(b).toYaw : at(b).fromYaw) - (aEnd ? at(a).toYaw : at(a).fromYaw),
                                              2 * std::numbers::pi_v<float>));
    return view::relayoutHandSeconds(std::max(std::hypot(gb.x - ga.x, gb.y - ga.y), std::hypot(wb.x - wa.x, wb.y - wa.y)) + swung + arc,
                                     gb.z - ga.z);
  };
  // A slab is a box a hair larger than its body (its handle, a tab under the back edge, is
  // not part of it: the staged plan has never tested one against the slab below it).
  using Box = std::array<float, 6>;
  const float halfThick = view::kSlabHalfThickness / labScale;
  // The slab at `c` turned by `yaw`: the box round its turned rectangle.
  // The margin round a slab in plan: 0.1 cell, less where two slabs of one level stand closer than
  // 0.2 cells apart in either layout (the vertical views of the wide racks leave 0.05), so a slab can
  // still be set down beside its neighbour (M35 round 2).
  bool extended = false;  // round 2: routes round a corner, pairs that leave each other's way, tight margins
  float padTight = .1f;  // the margin where two slabs of a level stand closer than 0.2 cells
  float pad = .1f;
  {
    const auto gap = [&](int a, const view::Vec3& pa, int b, const view::Vec3& pb) {
      const auto [ax, ay] = half(a);
      const auto [bx, by] = half(b);
      if (std::abs(pa.z - pb.z) >= 2 * view::kSlabHalfThickness / r.to.xform.labScale) return 1e9f;
      return std::max(std::abs(pa.x - pb.x) - ax - bx, std::abs(pa.y - pb.y) - ay - by);
    };
    for (std::size_t a = 0; a < r.to.slabs.size(); ++a)
      for (std::size_t b = a + 1; b < r.to.slabs.size(); ++b) {
        const float g = std::min(gap(static_cast<int>(a), r.specs[a].from, static_cast<int>(b), r.specs[b].from),
                                 gap(static_cast<int>(a), r.specs[a].to, static_cast<int>(b), r.specs[b].to));
        if (g > 0) padTight = std::min(padTight, std::max(.005f, .4f * g));
      }
  }
  const auto boxOf = [&](int t, const view::Vec3& c, float yaw = 0.0f) {
    const auto [bx, by] = half(t);
    const float cs = std::abs(std::cos(yaw)), sn = std::abs(std::sin(yaw));
    const float hx = bx * cs + by * sn, hy = bx * sn + by * cs;
    return Box{c.x - hx - pad, c.x + hx + pad, c.y - hy - pad, c.y + hy + pad,
               c.z - halfThick - .15f, c.z + halfThick + .1f};
  };
  const auto touch = [](const Box& a, const Box& b) {
    return a[0] < b[1] && b[0] < a[1] && a[2] < b[3] && b[2] < a[3] && a[4] < b[5] && b[4] < a[5];
  };
  // The foot of a slab's handle: the tab under its back edge and the rod's end on it. A slab's body must
  // not take it into a neighbour's body, nor its neighbour's into it.
  const auto tabFoot = [&](int t, const view::Vec3& c) {
    const auto [hx, hy] = half(t);
    (void)hx;
    return view::Vec3{c.x, c.y + hy - view::kRobotTabInset * kCellsPerMetre,
                      c.z - halfThick - view::kRobotTabDrop * kCellsPerMetre};
  };
  const auto inside = [](const Box& b, const view::Vec3& p) {
    return p.x > b[0] && p.x < b[1] && p.y > b[2] && p.y < b[3] && p.z > b[4] && p.z < b[5];
  };
  // Slab `k`'s way: 0 straight, 1 along x then y, 2 along y then x (a corner at rest in between).
  // A slab that shares an x or a y with its destination has only the straight way (routed stays false).
  const auto routeOf = [](view::RelayoutSpec sp, int route) {
    sp.routed = false;
    if (route == 0 || std::abs(sp.to.x - sp.from.x) < 1e-3f || std::abs(sp.to.y - sp.from.y) < 1e-3f) return sp;
    sp.routed = true;
    sp.via = route == 1 ? view::Vec3{sp.to.x, sp.from.y, sp.from.z} : view::Vec3{sp.from.x, sp.to.y, sp.from.z};
    return sp;
  };
  const auto setRoute = [&](int k, int route) {
    auto& sp = r.specs[static_cast<std::size_t>(k)];
    sp = routeOf(sp, route);
  };
  // Slab `k` can be taken now: its whole move (in the lift it would have) meets no slab that
  // is standing still where it is (moved ones at their end, the others at their start).
  const auto pathClear = [&](int k) {
    const auto& sp = at(k);
    const float dur = view::relayoutSeconds(sp);
    for (float u = 0; u <= dur + 1e-4f; u += .05f) {
      const auto pk = view::slabRelayout(sp, u, 1.0f);
      const auto bk = boxOf(k, pk.centre, pk.yaw);
      for (int o = 0; o < static_cast<int>(r.to.slabs.size()); ++o) {
        if (o == k) continue;
        const auto bo = boxOf(o, where(o), moved[static_cast<std::size_t>(o)] ? at(o).toYaw : at(o).fromYaw);
        if (touch(bk, bo) || inside(bo, tabFoot(k, pk.centre)) || inside(bk, tabFoot(o, where(o)))) {
          return false;
        }
      }
    }
    return true;
  };
  // The order the slabs can be taken in: the one in the jaws first, then the nearest, but only
  // when its way is clear of every slab that stands where it is, and so that the slabs after it
  // can still go (a search with back-tracking). A slab with another over it slides out flat
  // instead of lifting.
  const auto specsInitial = r.specs;
  std::vector<int> order;
  // The order for the slabs' straight ways, or (`routes`) with each allowed to go round a corner where its straight
  // way is blocked (M35 round 2); the specs it settles (lifts, routes) are left in `r.specs`.
  const auto computeOrder = [&](bool routes) {
    r.specs = specsInitial;
    std::fill(moved.begin(), moved.end(), false);
    order.clear();
    std::vector<int> picked;
    const std::function<bool(int, std::vector<int>&)> search = [&](int current,
                                                                   std::vector<int>& left) {
      if (left.empty()) return true;
      const view::Vec3 pos = moved[static_cast<std::size_t>(current)] ? at(current).to
                                                                      : at(current).from;
      std::vector<int> byDistance = left;
      std::stable_sort(byDistance.begin(), byDistance.end(), [&](int a, int b) {
        const float da = a == current ? -1.0f : view::length(at(a).from - pos),
                    db = b == current ? -1.0f : view::length(at(b).from - pos);
        return da < db;
      });
      for (const int k : byDistance) {
        const auto ki = static_cast<std::size_t>(k);
        const float lift = r.specs[ki].lift;
        if (above(k) || underNeighbour(k)) r.specs[ki].lift = 0;
        // Its straight way, then round a corner either way (M35 round 2).
        for (int route = 0; route < (routes ? 3 : 1); ++route) {
          setRoute(k, route);
          if (route > 0 && !r.specs[ki].routed) break;
          if (!pathClear(k)) continue;
          moved[ki] = true;
          std::vector<int> rest = left;
          rest.erase(std::find(rest.begin(), rest.end(), k));
          picked.push_back(k);
          if (search(k, rest)) return true;
          picked.pop_back();
          moved[ki] = false;
        }
        setRoute(k, 0);
        r.specs[ki].lift = lift;
      }
      return false;
    };
    auto left = pending;
    if (search(q, left)) order = picked;
    if (order.empty()) {
      // No order is clear all the way: the nearest first, as before (a slab's way may graze one).
      std::fill(moved.begin(), moved.end(), false);
      left = pending;
      int current = q;
      view::Vec3 pos = at(q).from;  // the hand's place, lab cells
      while (!left.empty()) {
        std::size_t best = 0;
        float bestD = 1e30f;
        int bestRank = 3;
        for (std::size_t i = 0; i < left.size(); ++i) {
          // A slab with another over it slides out flat, and sinks (it never rises into it).
          const bool rises = at(left[i]).to.z > at(left[i]).from.z + 1e-4f;
          const int rank = landing(left[i]) ? 2 : above(left[i]) && rises ? 1 : 0;
          const float d = left[i] == current ? -1.0f : view::length(at(left[i]).from - pos);
          if (rank < bestRank || (rank == bestRank && d < bestD - 1e-6f)) {
            bestRank = rank;
            bestD = d;
            best = i;
          }
        }
        const int k = left[best];
        if (above(k)) r.specs[static_cast<std::size_t>(k)].lift = 0;
        left.erase(left.begin() + static_cast<std::ptrdiff_t>(best));
        order.push_back(k);
        current = k;
        pos = at(k).to;
        moved[static_cast<std::size_t>(k)] = true;
      }
    }
  };
  computeOrder(false);
  const auto orderPlain = order;
  const auto specsPlain = r.specs;
  pad = padTight;  // the ways round corners are found with the tight margins
  computeOrder(true);
  pad = .1f;
  const auto orderRouted = order;
  const auto specsRouted = r.specs;

  if (order.empty()) return;
  const std::size_t n = r.to.slabs.size();

  // --- plans -------------------------------------------------------------------------------
  // The hand carries one slab at a time, nearest first.
  const auto sequential = [&]() {
    StagePlan p;
    p.specs = r.specs;
    p.startAt.assign(n, 0.0f);
    float clock = order.front() == q ? 0.0f : kHandSeconds;  // the jaws let go of the first slab
    int current = q;
    bool currentEnd = false;  // the hand is at the slab's start (the first) or its end
    for (const int k : order) {
      if (k != current) {
        const float s = travelSeconds(current, currentEnd, k, false);
        p.steps.push_back({Relayout::Step::Kind::Travel, current, k, clock, clock + s});
        clock += s;
      }
      const float d = view::relayoutSeconds(at(k));
      p.steps.push_back({Relayout::Step::Kind::Carry, -1, k, clock, clock + d});
      p.startAt[static_cast<std::size_t>(k)] = clock;
      clock += d;
      current = k;
      currentEnd = true;
    }
    if (current != tp) {
      const float s = travelSeconds(current, currentEnd, tp, true);
      p.steps.push_back({Relayout::Step::Kind::Travel, current, tp, clock, clock + s});
      clock += s + kHandSeconds;  // ... and the jaws take the slab and its rod lets go
    }
    p.seconds = clock;
    return p;
  };
  // The jaws on slab `lead` the whole time the slabs move; the rest ride their rods, each
  // starting when its way is clear and no earlier than `minStart` allows.
  const float limitMetres = view::kBracketMaxMetres - view::kBracketBandMetres;
  const float boardMetre = kCellsPerMetre * labScale;
  const auto slotOf = bracketSlots(r.to);
  // How long a rod's route would be to slab `k` at lab place `kAt` with the jaws on slab `lead`
  // at lab place `leadAt` (the hand level: the bracket of `view::bracketOf`), metres.
  const auto routeMetres = [&](int k, const view::Vec3& kAt, int lead, const view::Vec3& leadAt) {
    const std::array<float, 4> identity{0, 0, 0, 1};
    const auto gripAt = [&](int t, const view::SlabPose& pose) {
      const auto ti = static_cast<std::size_t>(t);
      const auto& slab = r.to.slabs[ti];
      const float depth = slab.maxY - slab.minY;
      const float bayD = r.to.bayDepth > 0 ? r.to.bayDepth : depth;
      return pose.centre + rotate(pose.quat, view::gripLocal(view::gripDepth(r.to.paths[ti].bayQuat, bayD,
                                                                             depth, pose.quat),
                                                             boardMetre));
    };
    view::SlabPose lp;
    lp.quat = identity;
    lp.centre = r.to.xform.toBoard(leadAt);
    view::RobotPose rp;
    rp.tool = identity;
    rp.grip = gripAt(lead, lp);
    view::SlabPose sp;
    sp.quat = identity;
    sp.centre = r.to.xform.toBoard(kAt);
    sp.tracked = true;
    const auto ki = static_cast<std::size_t>(k);
    const auto& slab = r.to.slabs[ki];
    const float depth = slab.maxY - slab.minY;
    const float bayD = r.to.bayDepth > 0 ? r.to.bayDepth : depth;
    const auto tab = view::tabBottom(r.to.paths[ki].bayQuat, bayD, depth, sp, boardMetre);
    return view::bracketOf(rp, sp, tab, slotOf[ki], static_cast<int>(n), boardMetre).route / boardMetre;
  };
  // Where each slab is in a plan being built: placed at `startAt` (its relayout begins then), or
  // standing at its start.
  struct Sched {
    std::vector<bool> placed;
    std::vector<float> startAt;
    std::vector<view::RelayoutSpec> spec;  ///< each slab's move, by the route it was placed with
  };
  const auto freshSched = [&]() { return Sched{std::vector<bool>(n, false), std::vector<float>(n, 0.0f), r.specs}; };
  // Schedule `members` (in order) for one round, the jaws on slab `lead`, no earlier than `base` and
  // `minStart`, each at the first moment its whole move is clear of every other slab and its rod
  // stays in range of the jaws. Returns when the round's last slab is at rest; a member that
  // cannot be placed within `window` seconds is left out (`strict`: the round fails instead).
  // `rest` is when the last of them has settled; the jaws are free (the return value) as that last
  // one settles, a slab's final settle being held by its rod.
  const auto scheduleRound = [&](Sched& st, int lead, const std::vector<int>& members, float base,
                                 const std::vector<float>& minStart, float leadGuess, float window,
                                 bool strict, float& rest) -> std::optional<float> {
    float end = base;
    rest = base;
    // The first moment slab `k` can run by `sp`: its whole move clear of every other slab and its rod
    // in range of the jaws. `ignore`: slabs not yet placed that are left out (a pair that leaves each
    // other's way at once); `whole`: the slabs placed are met over the whole round, not only while `k`
    // moves (so `k` is no obstacle to a slab that stands where it is until its own start).
    const auto firstStart = [&](const Sched& sc, int k, const view::RelayoutSpec& sp, const std::vector<int>& ignore,
                                bool whole) -> std::optional<float> {
      const auto ki = static_cast<std::size_t>(k);
      const float dur = view::relayoutSeconds(sp);
      for (float s = std::max(base, minStart[ki]); s < base + window; s += .05f) {
        float horizon = s + dur;
        if (whole)
          for (std::size_t o = 0; o < n; ++o)
            if (sc.placed[o]) horizon = std::max(horizon, sc.startAt[o] + view::relayoutSeconds(sc.spec[o]));
        bool ok = true;
        for (float u = whole ? -s : 0; s + u <= horizon + 1e-4f && ok; u += (extended ? .05f : .025f)) {
          const auto pk = view::slabRelayout(sp, u, 1.0f);
          const auto bk = boxOf(k, pk.centre, pk.yaw);
          for (int o = 0; o < static_cast<int>(n) && ok; ++o) {
            if (o == k || std::find(ignore.begin(), ignore.end(), o) != ignore.end()) continue;
            const auto oi = static_cast<std::size_t>(o);
            const auto po = sc.placed[oi] ? view::slabRelayout(sc.spec[oi], s + u - sc.startAt[oi], 1.0f)
                                          : view::RelayoutPose{sc.spec[oi].from, sc.spec[oi].fromYaw, false};
            const auto bo = boxOf(o, po.centre, po.yaw);
            if (touch(bk, bo) || inside(bo, tabFoot(k, pk.centre)) || inside(bk, tabFoot(o, po.centre))) ok = false;
          }
          // A slab on its rod moves only while the rod is in range of the jaws.
          if (ok && k != lead && u >= 0 && u <= dur &&
              routeMetres(k, pk.centre, lead,
                          view::slabRelayout(sc.spec[static_cast<std::size_t>(lead)], s + u - leadGuess, 1.0f).centre) >
                  limitMetres - 0.12f)
            ok = false;
        }
        if (ok) return s;
      }
      return std::nullopt;
    };
    // Slab `k`'s ways in the order they are tried: the one it has, then the others.
    const auto waysOf = [&](const Sched& sc, int k) {
      const auto ki = static_cast<std::size_t>(k);
      std::vector<view::RelayoutSpec> ways{sc.spec[ki]};
      for (int route = 0; route < 3 && extended; ++route) {
        const auto sp = routeOf(r.specs[ki], route);
        if (route > 0 && !sp.routed) break;
        if (sp.routed == ways[0].routed && (!sp.routed || view::length(sp.via - ways[0].via) < 1e-4f)) continue;
        ways.push_back(sp);
      }
      return ways;
    };
    const auto put = [&](Sched& sc, int k, const view::RelayoutSpec& sp, float start) {
      const auto ki = static_cast<std::size_t>(k);
      sc.spec[ki] = sp;
      sc.startAt[ki] = start;
      sc.placed[ki] = true;
      const float dur = view::relayoutSeconds(sp);
      end = std::max(end, start + dur - view::kRelayoutSettleSeconds);
      rest = std::max(rest, start + dur);
    };
    for (const int k : members) {
      const auto ki = static_cast<std::size_t>(k);
      if (st.placed[ki]) continue;
      bool done = false;
      for (const auto& sp : waysOf(st, k)) {
        if (const auto start = firstStart(st, k, sp, {}, false)) {
          put(st, k, sp, *start);
          done = true;
          break;
        }
      }
      // Two slabs that each stand where the other is going (a row turned into a column) leave each
      // other's way at once, each round its own corner: place `k` with the other left out, then the
      // other against `k` over the whole round.
      // (only for a small rack: the search is quadratic in the slabs, and a wide rack leaves room to go round)
      for (const int o : members) {
        if (!extended || members.size() > 5 || done || o == k || st.placed[static_cast<std::size_t>(o)]) continue;
        for (const auto& spk : waysOf(st, k)) {
          const auto sk = firstStart(st, k, spk, {o}, false);
          if (!sk) continue;
          Sched trial = st;
          float keepEnd = end, keepRest = rest;
          put(trial, k, spk, *sk);
          for (const auto& spo : waysOf(trial, o)) {
            if (const auto so = firstStart(trial, o, spo, {}, true)) {
              put(trial, o, spo, *so);
              st = std::move(trial);
              done = true;
              break;
            }
          }
          if (done) break;
          end = keepEnd;
          rest = keepRest;
        }
      }
      if (!done) {
        if (strict) return std::nullopt;
      }
    }
    return end;
  };
  // One lead for the whole change.
  const auto concurrentOnce = [&](int lead, const std::vector<float>& minStart,
                                  float leadGuess) -> std::optional<StagePlan> {
    StagePlan p;
    Sched st = freshSched();
    const float handsOff = lead == q ? 0.0f : kHandSeconds;  // the jaws let go of q first
    const float arrive = lead == q ? 0.0f : handsOff + travelSeconds(q, false, lead, false);
    const float base = arrive;
    float rest = 0.0f;
    const auto all = scheduleRound(st, lead, order, base, minStart, leadGuess, 40.0f, true, rest);
    if (!all) return std::nullopt;
    p.startAt = st.startAt;
    p.specs = st.spec;
    if (lead != q) p.steps.push_back({Relayout::Step::Kind::Travel, q, lead, handsOff, arrive});
    p.steps.push_back({Relayout::Step::Kind::Carry, -1, lead, arrive, *all});
    p.seconds = rest;
    if (lead != tp) {
      const float s = travelSeconds(lead, true, tp, true);
      p.steps.push_back({Relayout::Step::Kind::Travel, lead, tp, *all, *all + s});
      p.seconds = std::max(rest, *all + s + kHandSeconds);
    }
    return p;
  };

  // The lead slab's own start decides where the hand is while the others ride: settle it.
  const auto concurrent = [&](int lead, const std::vector<float>& minStart) -> std::optional<StagePlan> {
    float guess = lead == q ? 0.0f : kHandSeconds + travelSeconds(q, false, lead, false);
    std::optional<StagePlan> plan;
    for (int i = 0; i < 5; ++i) {
      plan = concurrentOnce(lead, minStart, guess);
      if (!plan || std::abs(plan->startAt[static_cast<std::size_t>(lead)] - guess) < 0.04f) break;
      guess = plan->startAt[static_cast<std::size_t>(lead)];
    }
    return plan;
  };
  // M35 round 1: where no one lead carries the whole change, the jaws take it in rounds. Each round
  // picks the lead that lets the most of the slabs still to move go at once (every one of them
  // within its rod's range of the jaws, each when its way is clear); the hand then goes empty to
  // the next round's lead while the slabs already moved stand where they are (on a post, when the
  // route is beyond a rod's range), and so on, then to the new primary slab.
  const auto rounds = [&](const std::vector<float>& minStart, int firstLead) -> std::optional<StagePlan> {
    StagePlan p;
    Sched st = freshSched();
    std::vector<int> left = order;
    int previous = q;
    float free = 0.0f;  // when the jaws are free of the last round's lead
    float rest = 0.0f;  // when every slab moved so far has settled
    bool first = true;
    while (!left.empty()) {
      struct Trial {
        int lead{-1};
        Sched st;
        float arrive{0}, end{0}, rest{0};
        std::size_t count{0};
      };
      std::optional<Trial> best;
      for (const int lead : left) {
        if (first && lead != firstLead) continue;
        const bool atQ = first && lead == q;
        const float handsOff = first ? (atQ ? 0.0f : kHandSeconds) : free;
        const float arrive = atQ ? 0.0f : handsOff + travelSeconds(first ? q : previous, !first, lead, false);
        const float base = arrive;
        float guess = base;
        std::optional<Trial> trial;
        for (int i = 0; i < 5; ++i) {
          Trial t{lead, st, arrive, 0, 0, 0};
          const auto end = scheduleRound(t.st, lead, left, base, minStart, guess, 12.0f, false, t.rest);
          if (!end || !t.st.placed[static_cast<std::size_t>(lead)]) {
            trial.reset();
            break;
          }
          t.end = *end;
          for (const int k : left) t.count += t.st.placed[static_cast<std::size_t>(k)] ? 1u : 0u;
          const float settled = t.st.startAt[static_cast<std::size_t>(lead)];
          const bool done = std::abs(settled - guess) < 0.04f;
          trial = std::move(t);
          if (done) break;
          guess = settled;
        }
        if (!trial) continue;
        // The round that carries the rest ends where the new primary slab is wanted: a lead there
        // saves the hand's last trip.
        if (trial->count == left.size())
          trial->end += lead == tp ? 0.0f : travelSeconds(lead, true, tp, true) + kHandSeconds;
        if (!best || trial->count > best->count ||
            (trial->count == best->count && trial->end < best->end))
          best = std::move(trial);
      }
      if (!best) return std::nullopt;
      if (best->count == left.size() && best->lead != tp)
        best->end -= travelSeconds(best->lead, true, tp, true) + kHandSeconds;
      const bool atQ = first && best->lead == q;
      if (!atQ)
        p.steps.push_back({Relayout::Step::Kind::Travel, previous, best->lead,
                           first ? kHandSeconds : free, best->arrive});
      p.steps.push_back({Relayout::Step::Kind::Carry, -1, best->lead, best->arrive, best->end});
      std::vector<int> remaining;
      for (const int k : left)
        if (!best->st.placed[static_cast<std::size_t>(k)]) remaining.push_back(k);
      st = best->st;
      left = remaining;
      previous = best->lead;
      free = best->end;
      rest = std::max(rest, best->rest);
      first = false;
    }
    p.startAt = st.startAt;
    p.specs = st.spec;
    p.seconds = rest;
    if (previous != tp) {
      const float s = travelSeconds(previous, true, tp, true);
      p.steps.push_back({Relayout::Step::Kind::Travel, previous, tp, free, free + s});
      p.seconds = std::max(rest, free + s + kHandSeconds);
    }
    return p;
  };

  // --- exact check: the posts a plan needs ------------------------------------------------------
  // Play the plan through `relayoutFrame` and find every moment a slab's route is longer than a rod
  // may be: its post must be down for all of it, down before it begins, and up only after, and it
  // may not be moving through any of that (a post does not slide). Returns false when a plan cannot
  // be held that way; `retry` raises the start of a slab that has to wait for its post to go up.
  bool askedStandBack = false;  // some plan needed the chassis to stand back (`standMetres` > 0)
  bool autoStand = false;  // last resort: the chassis stands by the elbow rule at every height (no pre or post)
  const auto finish = [&](StagePlan& p, std::vector<float>& minStart) -> bool {
    Relayout c = r;
    c.staged = true;
    c.steps = p.steps;
    c.specs = p.specs;
    c.startAt = p.startAt;
    c.headFrom = q;
    c.headTo = tp;
    c.seconds = p.seconds;
    c.timeScale = 1;
    c.lead = 0;
    c.posts.assign(n, {});
    constexpr float kDt = 0.05f;
    const int frames = static_cast<int>(p.seconds / kDt) + 1;
    // The chassis' stand-back for the whole relayout: as far back as the elbow rule asks at the highest the
    // hand goes (M35 round 2).
    if (autoStand) {
      c.standMetres = p.standMetres = -1.0f;
    } else {
      c.standMetres = -1.0f;
      float extra = 0.0f;
      for (int i = 0; i <= frames; ++i) {
        const auto frame = relayoutFrame(lab, c, toPlacements, std::min(static_cast<float>(i) * kDt, p.seconds - 1e-3f), 1);
        if (frame.layout.robots.empty() || !frame.layout.head) return false;
        const float metre = kCellsPerMetre * frame.layout.xform.labScale;
        const auto& plan = frame.layout.robots[0];
        extra = std::max(extra, (view::trackedStand(plan, frame.layout.head->pose) - view::kRobotStandoff * metre) / metre);
      }
      p.standMetres = extra < 0.01f ? 0.0f : extra;
      askedStandBack = askedStandBack || p.standMetres > 0;
      c.standMetres = p.standMetres;
    }
    std::vector<std::vector<bool>> need(n, std::vector<bool>(static_cast<std::size_t>(frames) + 1, false));
    for (int i = 0; i <= frames; ++i) {
      const float age = std::min(static_cast<float>(i) * kDt, p.seconds - 1e-3f);
      const auto frame = relayoutFrame(lab, c, toPlacements, age, 1);
      const auto& layout = frame.layout;
      if (layout.robots.empty() || !layout.head) return false;
      const float metre = kCellsPerMetre * layout.xform.labScale;
      const auto robot = view::robotPose(layout.robots[0], layout.head->pose);
      const auto slots = bracketSlots(layout);
      // The arm must not pass through a slab it does not hold (a hand raised over a stack, say).
      if (armClearance(layout, frame.poses, robot, layout.head->held, metre) < kArmClearMetres) return false;
      for (std::size_t s = 0; s < n; ++s) {
        if (static_cast<int>(s) == layout.head->held) continue;
        const auto b = slabBracket(layout, robot, frame.poses, s, slots);
        need[s][static_cast<std::size_t>(i)] = b.route / metre > limitMetres - 0.03f;
      }
    }
    bool retry = false;
    for (std::size_t s = 0; s < n; ++s) {
      // The window of its xy travel: a post may not stand through it.
      const bool slabMoves = moves(static_cast<int>(s));
      const float lift = p.specs[s].lift > 1e-6f ? .5f * view::kRelayoutLiftSeconds : 0.0f;
      const float m0 = p.startAt[s] + lift, m1 = m0 + view::relayoutTravelSeconds(p.specs[s]);
      int i = 0;
      while (i <= frames) {
        if (!need[s][static_cast<std::size_t>(i)]) {
          ++i;
          continue;
        }
        int j = i;
        while (j + 1 <= frames && need[s][static_cast<std::size_t>(j) + 1]) ++j;
        const float a = i == 0 ? -kNever : static_cast<float>(i) * kDt - 0.15f;
        const float b = j >= frames - 1 ? kNever : static_cast<float>(j) * kDt + 0.15f;
        c.posts[s].push_back({a, b});
        if (slabMoves) {
          const float lo = a <= -kNever ? -kNever : a - kHandSeconds,
                      hi = b >= kNever ? kNever : b + kHandSeconds;
          if (lo < m1 - 0.02f && hi > m0 + 0.02f) {
            // Its post is down while it should be moving: it waits for the post to go up again
            // (the route is short once the hand has come round), or the plan fails.
            if (b < kNever && lo < m1) {
              minStart[s] = std::max(minStart[s], b + kHandSeconds + 0.05f - lift);
              retry = true;
            } else {
              return false;
            }
          }
        }
        i = j + 1;
      }
    }
    if (retry) return false;
    r.posts = std::move(c.posts);
    return true;
  };

  // A plan the rack can play: with the stand-back's own time before and after it, and the unform lead of a
  // formed shape, inside the 15 seconds the player may be kept waiting (M35).
  const auto transition = [](float metres) {
    return metres > 0 ? std::max(1.875f * metres / 0.7f, std::sqrt(5.774f * metres / 1.3f)) : 0.0f;
  };
  const auto fits = [&](const StagePlan& p) {
    return p.seconds + 2 * transition(p.standMetres) + view::kRigUnformSeconds <= kRelayoutBudgetSeconds;
  };
  const auto accept = [&](const StagePlan& p) {
    r.staged = true;
    r.steps = p.steps;
    r.specs = p.specs;
    r.startAt = p.startAt;
    r.headFrom = q;
    r.headTo = tp;
    r.planSeconds = p.seconds;
    // The chassis stands back before the plan and returns after it, at a pace of its own with the hand at rest.
    r.standMetres = p.standMetres;
    r.pre = r.post = transition(p.standMetres);
    r.seconds = r.pre + p.seconds + r.post;
  };
  // The jaws on each slab in turn; the quickest plan whose posts and rods all hold wins. The chassis keeps to
  // its side of a turned slab (within its caps) where the arm clears the stack that way, else it swings round
  // behind the slab as before (M35 round 2).
  const auto searchPlans = [&]() -> bool {
    // The jaws on each slab in turn; the quickest plan whose posts and rods all hold wins.
    std::vector<std::pair<float, int>> candidates;
    std::vector<std::vector<float>> mins(n, std::vector<float>(n, 0.0f));
    for (const auto& m : r.matches) {
      if (m.from < 0 || m.to < 0) continue;
      if (const auto p = concurrent(m.to, mins[static_cast<std::size_t>(m.to)]))
        candidates.emplace_back(p->seconds, m.to);
    }
    std::sort(candidates.begin(), candidates.end());
    for (const auto& [seconds, lead] : candidates) {
      // Sorted by time: no later plan fits the budget either (planning must not cost more than a plan is worth).
      if (seconds + view::kRigUnformSeconds > kRelayoutBudgetSeconds) break;
      auto& minStart = mins[static_cast<std::size_t>(lead)];
      for (int attempt = 0; attempt < 10; ++attempt) {
        auto p = concurrent(lead, minStart);
        if (!p) break;
        const auto before = minStart;
        if (finish(*p, minStart) && fits(*p)) {
          accept(*p);
          return true;
        }
        if (minStart == before) break;  // the same plan again
      }
    }
    // No single lead: the jaws take the change in rounds. Every first lead gives a plan; the quickest
    // whose posts, rods and arm all hold wins.
    {
      std::vector<std::pair<float, int>> byTime;
      const std::vector<float> fresh(n, 0.0f);
      for (const int firstLead : order)
        if (const auto p = rounds(fresh, firstLead)) byTime.emplace_back(p->seconds, firstLead);
      std::sort(byTime.begin(), byTime.end());
      for (const auto& [seconds, firstLead] : byTime) {
        if (seconds + view::kRigUnformSeconds > kRelayoutBudgetSeconds) break;
        std::vector<float> minStart(n, 0.0f);
        for (int attempt = 0; attempt < 10; ++attempt) {
          auto p = rounds(minStart, firstLead);
          if (!p) break;
          const auto before = minStart;
          if (finish(*p, minStart) && fits(*p)) {
            accept(*p);
            return true;
          }
          if (minStart == before) break;  // the same plan again
        }
      }
    }
    return false;
  };
  const auto handleRadius = [&] {
    std::vector<float> v;
    for (const auto& sp : r.specs) v.push_back(sp.turnRadius);
    return v;
  }();
  // The chassis keeps to its side where the arm clears the stack that way; else it swings round behind a turned
  // slab, which costs the turn more time.
  const auto setSwing = [&](bool swing) {
    r.swing = swing;
    for (std::size_t k = 0; k < r.specs.size(); ++k)
      r.specs[k].turnRadius = handleRadius[k] + (swing ? kChassisTurnMetres * kCellsPerMetre : 0.0f);
  };
  // Passes: the straight ways first, then the ways round corners, pairs placed together and tighter margins; the
  // chassis keeping to its side, then swinging, only where a slab turns; the stand-back for the whole relayout, then
  // (last resort) the plan of round 1, the chassis standing by the elbow rule at every height, only where a stand-back
  // was asked at all. Planning must stay cheap where nothing holds: each pass is a full search.
  const bool anyTurn = std::any_of(specsInitial.begin(), specsInitial.end(), [](const view::RelayoutSpec& sp) {
    return std::abs(sp.toYaw - sp.fromYaw) >= 1e-3f;
  });
  for (const bool byHeight : {false, true}) {
    if (byHeight && !askedStandBack) break;
    autoStand = byHeight;
    for (const bool wider : {false, true}) {
      extended = wider;
      pad = wider ? padTight : .1f;
      order = wider ? orderRouted : orderPlain;
      r.specs = wider ? specsRouted : specsPlain;
      for (const bool swing : {false, true}) {
        if (swing && !anyTurn) continue;
        if (byHeight && !swing && anyTurn) continue;
        setSwing(swing);
        if (searchPlans()) return;
      }
    }
  }
  autoStand = false;
  order = orderPlain;
  r.specs = specsPlain;
  std::vector<float> none(n, 0.0f);
  for (const bool swing : {false, true}) {
    if (swing && !anyTurn) continue;
    setSwing(swing);
    auto p = sequential();
    if (fits(p) && finish(p, none) && fits(p)) {
      accept(p);
      return;
    }
  }
  setSwing(false);
}
}  // namespace

Relayout relayoutOf(const LabScene& lab, const RigLayout& from,
                    const std::vector<view::Placement>& fromPlacements,
                    const RigLayout& to,
                    const std::vector<view::Placement>& toPlacements) {
  Relayout out;
  out.from = from;
  out.to = to;
  out.matches = view::matchSlabs(fromPlacements, from.slabs, toPlacements, to.slabs);
  out.specs.resize(to.slabs.size());
  out.seconds = kLabScaleEaseSeconds;
  float together = 0;  // the matched slabs' longest move, were they all to move at once
  for (const auto& m : out.matches) {
    if (m.to < 0) {
      out.leaving.push_back(m.from);
      out.seconds = std::max(out.seconds, view::kSlabLockSeconds);
      continue;
    }
    const auto t = static_cast<std::size_t>(m.to);
    if (m.from < 0) {
      out.arrivals.push_back(m.to);
      out.seconds = std::max(out.seconds, to.paths[t].departure + view::kSlabLockSeconds);
      continue;
    }
    auto& spec = out.specs[t];
    spec.from = from.xform.toLab(from.paths[static_cast<std::size_t>(m.from)].hangCentre);
    spec.to = to.xform.toLab(to.paths[t].hangCentre);
    // A fit that is a hair off zero is no turn: a slab that stays where it is is not carried
    // (round 2: two views that hang a slab alike must not cost the hand a trip to it).
    spec.fromYaw = std::abs(m.yaw) < 1e-3f ? 0.0f : -m.yaw;
    spec.toYaw = 0;
    {
      const auto& slab = to.slabs[t];
      const float depth = slab.maxY - slab.minY;
      // The handle swings round the slab's centre as it turns: its place on the back edge, in lab cells.
      // (the chassis stands behind the wrist, `kRobotWristLocal[1]` further along the back edge)
      spec.turnRadius = std::max(0.0f, depth * .5f - view::kRobotTabInset * kCellsPerMetre * to.xform.labScale) /
                            to.xform.labScale +
                        view::kRobotWristLocal[1] * kCellsPerMetre;
    }
    spec.lift = 0.08f * kCellsPerMetre;
    {
      // The arm reaches its slab's grip to a height (the shoulder, and 0.985 of its two
      // links less the way they lean out to the chassis' standoff, the grip a wrist's
      // offset above): a slab hung higher than it lifts less, or not at all.
      const auto& f = from.paths[static_cast<std::size_t>(m.from)];
      const float metreFrom = kCellsPerMetre * from.xform.labScale;
      const float grip =
          (f.hangCentre.z - from.floorZ - view::kSlabHalfThickness) / metreFrom;
      const float links = .985f * (view::kRobotUpperArm + view::kRobotForearm);
      const float lean = view::kRobotStandoff - view::kRobotTurretX;
      const float top = view::kRobotShoulderZ + std::sqrt(links * links - lean * lean) -
                        view::kRobotWristLocal[2];
      spec.lift = std::clamp(top - grip, 0.0f, 0.08f) * kCellsPerMetre;
    }
    together = std::max(together, view::relayoutSeconds(spec));
  }
  const float rest = out.seconds;  // the lab's ease, the arrivals and the leaving slabs
  stageRelayout(out, lab, toPlacements);
  out.seconds = std::max(rest, out.staged ? out.seconds : together);
  // M35 round 2: a rack of several slabs whose machine has no plan inside 15 seconds (two slabs that swap
  // places with no free place to set one down, a quarter turn whose arm cannot clear a stack) is not carried
  // out by it at all: the game goes to the implant's space, as it does for a view that adds or removes slabs.
  {
    bool anyMoves = false;
    for (const auto& m : out.matches)
      if (m.from >= 0 && m.to >= 0) {
        const auto& sp = out.specs[static_cast<std::size_t>(m.to)];
        anyMoves = anyMoves || view::length(sp.to - sp.from) >= kRelayoutStillCells || std::abs(sp.toYaw - sp.fromYaw) >= 1e-3f;
      }
    // (a layout beyond the rack's eight bays is in the implant's space already, and so is one that adds or removes slabs)
    out.needsVr = to.slabs.size() > 1 && to.slabs.size() <= 8 && from.slabs.size() <= 8 && anyMoves &&
                  out.arrivals.empty() && out.leaving.empty() && !out.staged;
  }
  for (int i : out.arrivals)
    out.timeScale =
        std::max(out.timeScale, rackTimeScale(to.paths[static_cast<std::size_t>(i)]));
  for (int i : out.leaving)
    out.timeScale =
        std::max(out.timeScale, rackTimeScale(from.paths[static_cast<std::size_t>(i)]));
  out.seconds *= out.timeScale;
  return out;
}

namespace {
/// What the staged relayout's hand holds at `age`, and where its grip point is and how it is turned.
struct HeadState {
  int held{-1};
  view::Vec3 grip{};
  std::array<float, 4> quat{0, 0, 0, 1};
};
/// The hand at `age`: `poseOf(s)` is slab `s`'s pose then.
template <class PoseOf>
HeadState headState(const RigLayout& layout, const Relayout& move, float age, float metre, PoseOf&& poseOf) {
  const auto gripOf = [&](int s, const view::SlabPose& pose) {
    const auto i = static_cast<std::size_t>(s);
    const auto& slab = layout.slabs[i];
    const float depth = slab.maxY - slab.minY;
    const float bayD = layout.bayDepth > 0 ? layout.bayDepth : depth;
    return pose.centre +
           rotate(pose.quat, view::gripLocal(view::gripDepth(layout.paths[i].bayQuat,
                                                             bayD, depth, pose.quat),
                                             metre));
  };
  const auto yawOf = [](const std::array<float, 4>& q) {
    return 2 * std::atan2(q[2], q[3]);
  };
  HeadState h;
  h.held = move.headFrom;
  {
    const auto pose = poseOf(h.held);
    h.quat = pose.quat;
    h.grip = gripOf(h.held, pose);
  }
  for (const auto& step : move.steps) {
    if (age < step.start) break;
    if (step.kind == Relayout::Step::Kind::Carry) {
      h.held = step.slab;
      const auto pose = poseOf(step.slab);
      h.grip = gripOf(step.slab, pose);
      h.quat = pose.quat;
      if (age < step.end) break;
      continue;
    }
    // Empty-handed: from where the last slab was set down to the next one's start.
    h.held = -1;
    const auto a = poseOf(step.origin);
    const auto b = poseOf(step.slab);
    const float u = view::relayoutEase((age - step.start) / (step.end - step.start));
    const auto ga = gripOf(step.origin, a), gb = gripOf(step.slab, b);
    h.grip = ga + (gb - ga) * u;
    const float ya = yawOf(a.quat);
    h.quat = yawQuat(ya + std::remainder(yawOf(b.quat) - ya, 2 * std::numbers::pi_v<float>) * u);
    if (age < step.end) break;
    h.held = step.slab == move.headTo ? step.slab : -1;
    h.grip = gb;
    h.quat = b.quat;
  }
  return h;
}

/// The staged relayout's hand at `age`: what the jaws hold and the virtual slab pose
/// their grip point belongs to, and how much of each slab's rod and stand is out around
/// it.
void stageHead(RelayoutFrame& f, const Relayout& move, float age) {
  auto& layout = f.layout;
  const float metre = kCellsPerMetre * layout.xform.labScale;
  const auto& plan = layout.robots[0];
  const auto poseNow = [&](int s) { return f.poses[static_cast<std::size_t>(s)]; };
  const auto hand = headState(layout, move, age, metre, poseNow);
  const auto headPose = [&](const HeadState& state) {
    view::SlabPose pose;
    pose.quat = state.quat;
    pose.centre = state.grip - rotate(state.quat, view::gripLocal(view::gripDepth(plan, state.quat), metre));
    pose.clamped = false;
    pose.inBay = false;
    pose.tracked = true;
    pose.fixedSide = !move.swing;
    return pose;
  };
  auto pose = headPose(hand);
  if (move.standMetres >= 0) {
    // The chassis eases out before the plan starts and back after it ends, with the hand at rest.
    const auto ease = [](float x) {
      x = std::clamp(x, 0.0f, 1.0f);
      return x * x * x * (x * (6 * x - 15) + 10);
    };
    const float in = move.pre > 0 ? ease((age + move.pre) / move.pre) : 1.0f;
    const float out = move.post > 0 ? 1.0f - ease((age - move.planSeconds) / move.post) : 1.0f;
    pose.standBack = move.standMetres * metre * in * out;
  }
  layout.head = RigLayout::Head{hand.held, pose};
  // Rods and posts (M35). A rod is out except around the jaws: it draws in over `kHandSeconds`
  // after the jaws have the slab, and is out again by the moment they let go, so the slab always
  // has a holder. A post is down over the windows `Relayout::posts` planned: it comes down over
  // `kHandSeconds` before one, while the rod holds, and goes up over `kHandSeconds` after it.
  const auto smooth = [](float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3 - 2 * x);
  };
  const auto holds = jawWindows(move);
  layout.support.assign(layout.slabs.size(), 1.0f);
  layout.stand.assign(layout.slabs.size(), 0.0f);
  for (std::size_t s = 0; s < holds.size(); ++s) {
    for (const auto& h : holds[s]) {
      const float taken = smooth((age - h.from - kOverlapSeconds) / kHandSeconds);
      const float given = smooth((age - (h.to - kHandSeconds - kOverlapSeconds)) / kHandSeconds);
      layout.support[s] = std::min(layout.support[s], 1.0f - taken * (1.0f - given));
    }
  }
  for (std::size_t s = 0; s < move.posts.size() && s < layout.stand.size(); ++s)
    for (const auto& w : move.posts[s]) {
      const float down = smooth((age - (w.from - kHandSeconds)) / kHandSeconds);
      const float up = 1.0f - smooth((age - w.to) / kHandSeconds);
      layout.stand[s] = std::max(layout.stand[s], std::min(down, up));
    }
}
}  // namespace

RelayoutFrame relayoutFrame(const LabScene& lab, const Relayout& move,
                            const std::vector<view::Placement>& toPlacements,
                            float sinceStart, float intensity) {
  RelayoutFrame f;
  const bool calm = intensity < .5f;
  // M25.3: nothing moves while the shape unforms; the slabs then move from age 0.
  const float elapsed = std::max(0.0f, sinceStart - move.lead);
  // The plan's own age: negative while the chassis eases out before it (M35 round 2).
  const float age = (elapsed - move.pre * move.timeScale) / move.timeScale;
  const bool holding = !calm && sinceStart < move.lead;
  f.done = calm || elapsed >= move.seconds;
  const float ease = calm ? 1.0f : view::rigEase(age / kLabScaleEaseSeconds);
  const auto xform = easeXform(move.from.xform, move.to.xform, ease);
  auto live = build(lab, toPlacements, &xform, &move.to.groups);
  f.layout = live ? std::move(*live) : move.to;
  const std::size_t n = f.layout.slabs.size();
  f.carry.resize(n);
  f.poses.reserve(n + move.leaving.size());
  std::vector<bool> arriving(n, false);
  for (const int a : move.arrivals) arriving[static_cast<std::size_t>(a)] = true;
  for (std::size_t i = 0; i < n; ++i) {
    const auto& path = f.layout.paths[i];
    if (arriving[i]) {
      // From the rack, on its own path in the (eased) lab.
      f.carry[i].arriving = true;
      f.poses.push_back(view::slabDeploy(path, f.done ? 1e3f : age, intensity));
      continue;
    }
    const auto& spec = move.specs[i];
    // A staged relayout gives each slab its own window (several may run at once, each on its rod).
    const float own = move.staged ? age - move.startAt[i] : age;
    const auto p = view::slabRelayout(spec, f.done ? 1e3f : own, intensity);
    view::SlabPose pose;
    pose.centre = f.done ? path.hangCentre : xform.toBoard(p.centre);
    pose.quat = yawQuat(f.done ? 0.0f : p.yaw);
    const auto arm = rotate(pose.quat, path.mastOffset);
    pose.carriage = {pose.centre.x + arm.x, pose.centre.y + arm.y, path.railZ};
    pose.mastLength = std::max(0.0f, path.railZ - (pose.centre.z - path.yokeBelow));
    pose.clamped = f.done || p.settled;
    pose.inBay = false;
    pose.tracked = !pose.clamped;
    f.poses.push_back(pose);
    auto& c = f.carry[i];
    c.moves = !f.done && (view::length(pose.centre - path.hangCentre) > 1e-6f ||
                          std::abs(p.yaw) > 1e-6f);
    c.from = path.hangCentre;
    c.to = pose.centre;
    c.yaw = p.yaw;
  }
  // The leaving slabs, back to the rack along their old path in the old lab, as extra
  // groups of their own.
  for (const int j : move.leaving) {
    const auto o = static_cast<std::size_t>(j);
    auto path = move.from.paths[o];
    path.departure = 0;
    path.reversed = true;
    auto pose = view::slabDeploy(path, f.done ? -1.0f : view::kSlabLockSeconds - age, 1);
    const auto toHere = [&](const view::Vec3& b) {
      return xform.toBoard(move.from.xform.toLab(b));
    };
    pose.centre = toHere(pose.centre);
    pose.carriage = toHere(pose.carriage);
    const float railZ = xform.toBoard({0, 0, f.layout.volume.railZ}).z;
    pose.carriage.z = railZ;
    pose.mastLength = std::max(0.0f, railZ - (pose.centre.z - path.yokeBelow));
    pose.clamped = age <= 0.0f;  // through the lead it still hangs, clamped
    path.hangCentre = toHere(path.hangCentre);
    path.railZ = railZ;
    view::MastGroup g;
    g.mastFoot = path.hangCentre + path.mastOffset;
    g.mastTopZ = railZ;
    g.slabs = {static_cast<std::uint32_t>(f.layout.slabs.size())};
    f.layout.groups.push_back(g);
    f.layout.slabs.push_back(move.from.slabs[o]);
    f.layout.paths.push_back(path);
    f.layout.arm.push_back({g.mastFoot.x, g.mastFoot.y, 0});
    f.layout.bay.push_back(move.from.bay[o]);
    f.layout.slabGroup.push_back(static_cast<std::uint32_t>(f.layout.groups.size() - 1));
    f.layout.groupSlot.push_back(0);
    pose.tracked = true;
    f.poses.push_back(pose);
  }
  if (holding)
    for (auto& p : f.poses)
      if (!p.inBay) p.clamped = true;
  if (move.staged && !f.done && !f.layout.robots.empty()) stageHead(f, move, age);
  return f;
}

void carryRelayout(InstanceSet& set, const RelayoutFrame& frame) {
  const std::size_t n = frame.carry.size();
  if (n == 0 || frame.done) return;
  // Arrivals ride their deploy path like a deploy's slabs; a matched slab moves rigidly
  // with its relayout. Each instance's slab is found before anything moves.
  RigLayout own = frame.layout;
  own.slabs.resize(n);
  own.paths.resize(n);
  std::vector<view::SlabPose> poses(frame.poses.begin(),
                                    frame.poses.begin() + static_cast<std::ptrdiff_t>(n));
  for (std::size_t i = 0; i < n; ++i)
    if (!frame.carry[i].arriving) poses[i].clamped = true;
  const auto deploy = carriesOf(own, poses);
  eachBoardInstance(set, [&](Instance& i) {
    const int s = slabUnder(own, i);
    if (s < 0) return;
    const auto& c = frame.carry[static_cast<std::size_t>(s)];
    if (c.moves)
      turnInstance(i, c.from, c.to, yawQuat(c.yaw));
    else
      carryInstance(i, deploy[static_cast<std::size_t>(s)]);
  });
  for (auto& v : set.surfaceVertices) {
    const int s = slabUnder(own, v.pos);
    if (s < 0) continue;
    const auto& c = frame.carry[static_cast<std::size_t>(s)];
    if (!c.moves) {
      carryVertex(v, deploy[static_cast<std::size_t>(s)]);
      continue;
    }
    const auto q = yawQuat(c.yaw);
    const auto w =
        c.to + rotate(q, {v.pos[0] - c.from.x, v.pos[1] - c.from.y, v.pos[2] - c.from.z});
    const auto normal = rotate(q, {v.normal[0], v.normal[1], v.normal[2]});
    v.pos[0] = w.x;
    v.pos[1] = w.y;
    v.pos[2] = w.z;
    v.normal[0] = normal.x;
    v.normal[1] = normal.y;
    v.normal[2] = normal.z;
  }
}

std::optional<float> relayoutBootAge(const Relayout& move, float age,
                                     float intensity) noexcept {
  if (move.arrivals.empty()) return std::nullopt;
  age -= intensity >= .5f ? move.lead : 0.0f;
  float lock = 0;
  if (intensity >= .5f)
    for (const int a : move.arrivals)
      lock = std::max(lock, move.to.paths[static_cast<std::size_t>(a)].departure +
                                view::kSlabLockSeconds);
  lock *= move.timeScale;
  if (age < lock) return 0.0f;
  if (age - lock >= view::kBootSeconds) return std::nullopt;
  return age - lock;
}

bool samePlacements(const std::vector<view::Placement>& a,
                    const std::vector<view::Placement>& b) noexcept {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (a[i].cell != b[i].cell || a[i].x != b[i].x || a[i].y != b[i].y ||
        a[i].z != b[i].z || a[i].slice != b[i].slice)
      return false;
  return true;
}

bool shiftedPlacements(const std::vector<view::Placement>& a,
                       const std::vector<view::Placement>& b) noexcept {
  if (a.size() != b.size() || a.empty()) return false;
  const float dx = b[0].x - a[0].x, dy = b[0].y - a[0].y;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (a[i].cell != b[i].cell || a[i].slice != b[i].slice || a[i].z != b[i].z ||
        std::abs(b[i].x - a[i].x - dx) > 1e-4f || std::abs(b[i].y - a[i].y - dy) > 1e-4f)
      return false;
  return true;
}

const RigLayout* RigFollow::layoutFor(const LabScene& lab) {
  if (!layout && !placements.empty()) layout = rigLayout(lab, placements);
  return layout ? &*layout : nullptr;
}

bool RigFollow::follow(const LabScene& lab, const std::vector<view::Placement>& next,
                       bool animate, bool formed, double now) {
  const auto* current = layoutFor(lab);
  if (samePlacements(placements, next)) return false;
  if (shiftedPlacements(placements, next)) {
    move.reset();
    placements = next;
    layout = rigLayout(lab, next);
    return false;
  }
  auto after = current ? rigLayoutAfter(lab, *current, next) : rigLayout(lab, next);
  bool began = false;
  if (animate && current && after) {
    move = relayoutOf(lab, *current, placements, *after, next);
    // M25.3: a formed shape unforms to flat before any slab moves.
    if (formed) move->lead = view::kRigUnformSeconds;
    moveTo = next;
    start = now;
    began = true;
  } else {
    move.reset();
  }
  placements = next;
  layout = std::move(after);
  return began;
}

std::optional<RelayoutFrame> RigFollow::frame(const LabScene& lab, float age,
                                              float intensity) const {
  if (!move || age >= move->lead + move->seconds) return std::nullopt;
  auto f = relayoutFrame(lab, *move, moveTo, age, intensity);
  if (f.done) return std::nullopt;
  return f;
}

std::size_t appendBridges(InstanceSet& set, const std::vector<view::LightBridge>& bridges,
                          float power) {
  std::vector<Instance> bars;
  const float alpha = kBridgeAlpha * std::clamp(power, 0.0f, 1.0f);
  if (alpha <= 0.0f) return 0;
  for (const auto& b : bridges) {
    for (int i = 0; i < kBridgeSegments; ++i) {
      const auto p = view::bridgePoint(b, static_cast<float>(i) / kBridgeSegments);
      const auto q = view::bridgePoint(b, static_cast<float>(i + 1) / kBridgeSegments);
      Instance beam = cylinderBetween(p, q, kBridgeBeamMetres * kCellsPerMetre);
      beam.color[0] = b.color.r;
      beam.color[1] = b.color.g;
      beam.color[2] = b.color.b;
      beam.color[3] = alpha;
      beam.material = shaderMaterial(view::Material::Hologram, Cut::Plank, 0.0f);
      beam.panelSignal[2] = -1.0f;  // the projector's opacity path: alpha is opacity
      bars.push_back(beam);
      Instance core = cylinderBetween(p, q, kBridgeCoreMetres * kCellsPerMetre);
      for (int c = 0; c < 3; ++c)
        core.color[c] = std::min(1.0f, beam.color[c] * 1.4f) * power;
      core.color[3] = 1.0f;
      core.material = shaderMaterial(view::Material::Glow, Cut::Plank, 0.0f);
      bars.push_back(core);
    }
  }
  return insertLabCylinders(set, bars);
}

std::vector<BridgeFeed> bridgeFeeds(const RigLayout& layout,
                                    const std::vector<view::SlabPose>& poses,
                                    const std::vector<view::LightBridge>& bridges) {
  std::vector<BridgeFeed> out;
  if (layout.robots.empty() || layout.groups.empty() ||
      poses.size() < layout.slabs.size())
    return out;
  const float metre = kCellsPerMetre * layout.xform.labScale;
  const auto head = headOf(layout, poses);
  const auto robot = view::robotPose(layout.robots[0], head.pose);
  // The tip of each slab's bracket (the foot of its handle for the jaws' slab, and for a
  // slab on a stand), in the order `appendRig` hangs them.
  std::vector<view::Vec3> tip(layout.slabs.size());
  const auto slots = bracketSlots(layout);
  for (const auto& group : layout.groups) {
    for (const auto s : group.slabs) {
      const auto& slab = layout.slabs[s];
      const auto& path = layout.paths[s];
      const float depth = slab.maxY - slab.minY;
      const float bayD = layout.bayDepth > 0 ? layout.bayDepth : depth;
      const auto tab = view::tabBottom(path.bayQuat, bayD, depth, poses[s], metre);
      if (static_cast<int>(s) == head.held) {
        tip[s] = tab;
        continue;
      }
      const auto b = slabBracket(layout, robot, poses, s, slots);
      tip[s] = b.stand >= 1.0f ? tab : b.tip;
    }
  }
  for (const auto& b : bridges) {
    for (int end = 0; end < 2; ++end) {
      const auto slab = end == 0 ? b.slabA : b.slabB;
      if (slab >= tip.size()) continue;
      const auto edge = end == 0 ? b.a : b.b;
      BridgeFeed f;
      f.slab = slab;
      f.color = b.color;
      f.edge = edge;
      f.drop = {edge.x, edge.y, tip[slab].z};
      f.tip = tip[slab];
      out.push_back(f);
    }
  }
  return out;
}

std::size_t appendBridgeFeeds(InstanceSet& set, const std::vector<BridgeFeed>& feeds,
                              float power) {
  std::vector<Instance> bars;
  const float alpha = kBridgeAlpha * std::clamp(power, 0.0f, 1.0f);
  if (alpha <= 0.0f) return 0;
  for (const auto& f : feeds) {
    const view::Vec3 pts[3] = {f.edge, f.drop, f.tip};
    for (int i = 0; i < 2; ++i) {
      if (view::length(pts[i + 1] - pts[i]) < 1e-4f) continue;
      Instance beam =
          cylinderBetween(pts[i], pts[i + 1], kBridgeBeamMetres * kCellsPerMetre);
      beam.color[0] = f.color.r;
      beam.color[1] = f.color.g;
      beam.color[2] = f.color.b;
      beam.color[3] = alpha;
      beam.material = shaderMaterial(view::Material::Hologram, Cut::Plank, 0.0f);
      beam.panelSignal[2] = -1.0f;
      bars.push_back(beam);
    }
  }
  return insertLabCylinders(set, bars);
}

std::vector<RigCable> rigCables(const RigLayout& layout,
                                const std::vector<view::SlabPose>& poses,
                                const VariantSpec& v, const view::ViewConfig& cfg,
                                const std::vector<view::TimelineLink>& links) {
  std::vector<RigCable> out;
  if (links.empty() || poses.size() < layout.slabs.size()) return out;
  int turnGrid = -1, lineGrid = -1;
  for (std::size_t i = 0; i < cfg.gridAxes.size(); ++i) {
    if (v.dims.kind(cfg.gridAxes[i]) == AxisKind::Temporal)
      turnGrid = static_cast<int>(i);
    if (v.dims.kind(cfg.gridAxes[i]) == AxisKind::Multiverse)
      lineGrid = static_cast<int>(i);
  }
  if (turnGrid < 0 || lineGrid < 0) return out;
  const auto slices = view::enumerateSlices(v.dims, cfg);
  // The slab of (line, turn), and each line's earliest board.
  std::map<std::pair<int, int>, int> slabAt;
  std::map<int, std::pair<int, int>> first;  // line -> (turn, slab)
  for (std::size_t s = 0; s < layout.slabs.size(); ++s) {
    const auto slice = layout.slabs[s].slice;
    if (slice >= slices.size()) continue;
    const int turn = slices[slice].at[static_cast<std::size_t>(turnGrid)];
    const int line = slices[slice].at[static_cast<std::size_t>(lineGrid)];
    slabAt[{line, turn}] = static_cast<int>(s);
    const auto it = first.find(line);
    if (it == first.end() || turn < it->second.first)
      first[line] = {turn, static_cast<int>(s)};
  }
  const float above = kCableAboveMetres * kCellsPerMetre;
  for (const auto& link : links) {
    const auto a = slabAt.find({link.fromLine, link.atTurn});
    const auto b = first.find(link.toLine);
    if (a == slabAt.end() || b == first.end()) continue;
    const auto sa = static_cast<std::size_t>(a->second);
    const auto sb = static_cast<std::size_t>(b->second.second);
    const auto& pa = poses[sa];
    const auto& pb = poses[sb];
    if (pa.inBay || pb.inBay) continue;
    // The slab's face: its body centre plus the body-below-face offset.
    const float face = std::max(pa.centre.z, pb.centre.z) + kBodyBelowFace;
    const view::Vec3 from{pa.carriage.x, pa.carriage.y, face + above};
    const view::Vec3 to{pb.carriage.x, pb.carriage.y, face + above};
    if (view::length(to - from) < 1.0f) continue;
    out.push_back({a->second, b->second.second, view::cablePoints(from, to)});
  }
  return out;
}

std::size_t appendCables(InstanceSet& set, const std::vector<RigCable>& cables,
                         float seconds, float power) {
  std::vector<Instance> bars;
  const view::Rgba glass = view::Rgba::hex(0x9FE8FF);
  const float d = kCableMetres * kCellsPerMetre;
  for (const auto& cable : cables) {
    float length = 0;
    std::vector<float> at{0};
    for (std::size_t i = 1; i < cable.points.size(); ++i) {
      Instance bar = cylinderBetween(cable.points[i - 1], cable.points[i], d);
      bar.color[0] = glass.r;
      bar.color[1] = glass.g;
      bar.color[2] = glass.b;
      bar.color[3] = 1.0f;
      bar.material = kLabGlassMaterial;
      bars.push_back(bar);
      length += view::length(cable.points[i] - cable.points[i - 1]);
      at.push_back(length);
    }
    if (power <= 0.0f || length <= 0.0f) continue;
    // Light pulses running from the parent to the child.
    for (int k = 0; k < kCablePulses; ++k) {
      const float s = std::fmod(seconds * kCablePulseSpeed * kCellsPerMetre +
                                    length * static_cast<float>(k) / kCablePulses,
                                length);
      std::size_t i = 1;
      while (i + 1 < at.size() && at[i] < s) ++i;
      const float f = (s - at[i - 1]) / std::max(1e-5f, at[i] - at[i - 1]);
      const auto p = cable.points[i - 1] + (cable.points[i] - cable.points[i - 1]) * f;
      const auto dir = view::normalize(cable.points[i] - cable.points[i - 1]);
      Instance dot =
          cylinderBetween(p - dir * (d * 1.5f), p + dir * (d * 1.5f), d * 1.6f);
      const auto g = glass.array();
      for (std::size_t c = 0; c < 3; ++c)
        dot.color[c] = std::min(1.0f, g[c] * 1.2f) * power;
      dot.color[3] = 1.0f;
      dot.material = shaderMaterial(view::Material::Glow, Cut::Plank, 0.0f);
      bars.push_back(dot);
    }
  }
  return insertLabCylinders(set, bars);
}

float parkFraction(float formed) noexcept {
  return smooth(formed / 0.3f);
}

void parkClear(const RigLayout& layout, std::vector<view::SlabPose>& poses, float f) {
  if (f <= 0.0f) return;
  const float parkUnder = layout.floorZ + kParkUnderMetres * kCellsPerMetre;
  for (const auto& group : layout.groups) {
    if (group.slabs.empty()) continue;
    // A group is carried as a stack: lower it rigidly until its *lowest* slab's
    // underside is just above the floor, so no level goes through it.
    const auto bottom = group.slabs.back();
    if (bottom >= poses.size()) continue;
    const float underside = poses[bottom].centre.z - view::kSlabHalfThickness;
    const float drop = std::max(0.0f, underside - parkUnder) * std::clamp(f, 0.0f, 1.0f);
    for (const auto s : group.slabs) {
      if (s >= poses.size()) continue;
      poses[s].centre.z -= drop;
      poses[s].mastLength = std::max(0.0f, poses[s].mastLength + drop);
    }
  }
}

std::size_t appendStandby(InstanceSet& set, const RigLayout& layout,
                          const std::vector<view::SlabPose>& poses) {
  std::vector<Instance> leds;
  const view::Rgba amber = view::Rgba::hex(0xFF9F43);
  for (std::size_t s = 0; s < layout.slabs.size() && s < poses.size(); ++s) {
    const auto& slab = layout.slabs[s];
    const auto& p = poses[s];
    if (p.inBay) continue;
    const float hw = (slab.maxX - slab.minX) * .5f - .25f;
    const float hd = (slab.maxY - slab.minY) * .5f - .25f;
    const auto at = p.centre + rotate(p.quat, {-hw, -hd, kBodyHalf});
    Instance led = cylinderBetween(at, at + view::Vec3{0, 0, .08f}, .22f);
    const auto a = amber.array();
    for (std::size_t c = 0; c < 3; ++c) led.color[c] = a[c];
    led.color[3] = 1.0f;
    led.material = shaderMaterial(view::Material::Glow, Cut::Plank, 0.0f);
    leds.push_back(led);
  }
  return insertLabCylinders(set, leds);
}

std::vector<bool> slabsShown(const RigLayout& layout,
                             const std::vector<view::SlabPose>& poses) {
  std::vector<bool> out(layout.slabs.size(), true);
  for (std::size_t i = 0; i < out.size() && i < poses.size(); ++i)
    out[i] = poses[i].clamped;
  return out;
}

std::vector<view::Placement> shapeRigPlacements(const VariantSpec& v,
                                                const std::vector<view::Placement>& p) {
  if (p.empty() || v.dims.dims() != 2 || !hasPlaySurface(v)) return p;
  SurfacePose pose;
  pose.formed = 0.0f;
  const PlaySurface flat = PlaySurface::build(v, pose);
  if (flat.empty() || flat.stacked()) return p;
  const auto shape = flat.bounds();
  const auto board = view::boundsOf(p);
  const float dx = shape.centerX() - board.centerX(),
              dy = shape.centerY() - board.centerY();
  auto out = p;
  for (auto& c : out) {
    c.x += dx;
    c.y += dy;
  }
  return out;
}

std::vector<view::Placement> rigPlacementsFor(const VariantSpec& v,
                                              const std::vector<view::Placement>& p,
                                              bool surface) {
  return surface ? shapeRigPlacements(v, p) : p;
}

view::Vec3 yokeBoss(const RigLayout& layout, const std::vector<view::SlabPose>& poses,
                    std::size_t slab) noexcept {
  const auto& c = poses[slab].centre;
  return {c.x, c.y, c.z - layout.paths[slab].yokeBelow};
}

std::array<float, 2> labStageArea(float width, float height) noexcept {
  return {std::min(1.0f, width * kLabStageGrow), std::min(1.0f, height * kLabStageGrow)};
}

namespace {
/// The distance from `eye` to slab `s`'s keep-out at `pose` - its body and board swept
/// `sweep` straight up - and the keep-out's nearest point. The distance to a box along a
/// vertical line is convex, so the sweep's nearest point is found by a ternary search
/// over the lift.
float keepOutDistance(const RigLayout& layout, std::size_t s, const view::SlabPose& pose,
                      float sweep, const view::Vec3& eye, view::Vec3& nearest) {
  const auto& slab = layout.slabs[s];
  const float hw = (slab.maxX - slab.minX) * .5f, hd = (slab.maxY - slab.minY) * .5f;
  const std::array<float, 4> inv{-pose.quat[0], -pose.quat[1], -pose.quat[2],
                                 pose.quat[3]};
  const auto at = [&](float lift, view::Vec3& onBox) {
    const auto local = rotate(inv, eye - view::Vec3{0, 0, lift} - pose.centre);
    const view::Vec3 n{std::clamp(local.x, -hw, hw), std::clamp(local.y, -hd, hd),
                       std::clamp(local.z, -kCarriedBelowCells, kCarriedAboveCells)};
    onBox = pose.centre + rotate(pose.quat, n) + view::Vec3{0, 0, lift};
    return view::length(local - n);
  };
  float lo = 0, hi = std::max(0.0f, sweep);
  for (int i = 0; i < 40 && hi - lo > 1e-4f; ++i) {
    view::Vec3 unused{};
    const float a = lo + (hi - lo) / 3, b = hi - (hi - lo) / 3;
    if (at(a, unused) <= at(b, unused))
      hi = b;
    else
      lo = a;
  }
  return at((lo + hi) * .5f, nearest);
}
}  // namespace

namespace {
/// The camera at `eye` aimed at `aim`.
view::OrbitCamera lookFrom(view::OrbitCamera c, const view::Vec3& eye,
                           const view::Vec3& aim) {
  const auto back = eye - aim;
  c.target = aim;
  c.distance = std::max(1e-3f, view::length(back));
  c.pitch = std::asin(std::clamp(back.z / c.distance, -1.f, 1.f));
  c.yaw = std::atan2(back.x, -back.y);
  return c;
}
/// The camera re-aimed at `aim` from where it stands.
view::OrbitCamera lookAt(const view::OrbitCamera& c, const view::Vec3& aim) {
  return lookFrom(c, c.eye(), aim);
}
/// The flight before it keeps clear of the carried slabs (M24.5).
view::OrbitCamera flightOf(const RigLayout& layout,
                           const std::vector<view::SlabPose>& poses, const RigFlight& m,
                           const view::OrbitCamera& game, const view::OrbitCamera& lab) {
  if (m.deploy) {
    constexpr float kFlyStart = 0.4f;  // the menu has dissolved; the slab is out
    // The flight lands clear of the slabs' lift columns, then settles onto the game
    // camera once every slab is clamped (M24.9).
    const auto clearGame = clearOfLifts(layout, game);
    if (m.age >= m.lock)
      return view::blendCamera(clearGame, game,
                               view::rigEase((m.age - m.lock) / kFlightSettleSeconds));
    if (m.age <= kFlyStart) return lab;
    const auto slab = layout.groups.front().slabs.front();
    // On the slab until it has run along the rail, then onto the game's target.
    const float overhead = layout.paths[slab].departure + view::kSlabTravelEnd;
    const auto follow =
        poses[slab].centre +
        (game.target - poses[slab].centre) *
            smooth((m.age - overhead) / std::max(.01f, m.lock - overhead));
    const auto aim =
        lab.target + (follow - lab.target) * smooth((m.age - kFlyStart) / 0.3f);
    return lookAt(
        view::blendCamera(lab, clearGame,
                          view::rigEase((m.age - kFlyStart) / (m.lock - kFlyStart))),
        aim);
  }
  if (m.age >= m.lock) return lab;
  // M26.2: hold the game camera while the views fold, then back off the game camera,
  // clear of the slabs' lift columns, over the shutdown and the slabs' unclamp (M24.9).
  const float t = std::max(0.0f, m.age - m.fold);
  const float back = std::max(0.0f, m.shutdown - m.fold);
  const auto start =
      view::blendCamera(game, clearOfLifts(layout, game),
                        view::rigEase(t / (back + kFlightSettleSeconds * .5f)));
  if (t <= back) return start;
  const float u = t - back, span = m.lock - m.shutdown;
  const auto slab = layout.groups.back().slabs.front();
  // Onto the slab as it leaves its mast, off it once it is tilting into its bay.
  const float inBay = view::stowTravelSeconds(layout.slots) -
                      view::kDeployFirstDeparture -
                      (view::kSlabLockSeconds - view::kSlabTiltEnd);
  const float off = smooth((u - inBay) / std::max(.01f, span - inBay));
  const auto follow = poses[slab].centre + (lab.target - poses[slab].centre) * off;
  const auto aim = game.target + (follow - game.target) * smooth(u / 0.3f);
  return lookAt(view::blendCamera(start, lab, view::rigEase(u / span)), aim);
}
}  // namespace

view::OrbitCamera rigFlightCamera(const RigLayout& layout,
                                  const std::vector<view::SlabPose>& poses,
                                  const RigFlight& flight, const view::OrbitCamera& game,
                                  const view::OrbitCamera& lab) {
  const auto c = flightOf(layout, poses, flight, game, lab);
  const auto eye = c.eye();
  const auto clear = clearOfSlabs(layout, poses, eye);
  // Untouched unless a carried slab is near: every endpoint is still held exactly.
  if (view::length(clear - eye) <= 0.0f) return c;
  return lookFrom(c, clear, c.target);
}

view::Vec3 clearOfSlabs(const RigLayout& layout, const std::vector<view::SlabPose>& poses,
                        view::Vec3 eye) noexcept {
  const float metre = kCellsPerMetre * layout.xform.labScale;
  const float clear = kFlightClearMetres * metre;
  // A few rounds, so a push out of one slab's keep-out cannot leave the eye in another's.
  for (int round = 0; round < 4; ++round) {
    bool moved = false;
    for (std::size_t s = 0; s < poses.size() && s < layout.slabs.size(); ++s) {
      const auto& pose = poses[s];
      if (pose.clamped || pose.inBay) continue;
      // The keep-out is the slab swept straight up to its rail: the eye leaves it
      // sideways or underneath, never up between the slab and the rail. The sweep grows
      // over the slab's first 0.3 m off its hang (and shrinks over its last), so clamping
      // or releasing a slab moves nothing.
      const float off =
          view::length(pose.centre - layout.paths[s].hangCentre) / (0.3f * metre);
      const float sweep = (layout.paths[s].railZ - pose.centre.z) * smooth(off);
      view::Vec3 onBox{};
      const float d = keepOutDistance(layout, s, pose, sweep, eye, onBox);
      if (d >= clear) continue;
      if (d > 1e-4f) {
        eye = onBox + (eye - onBox) * (clear / d);
      } else {
        // Inside it: straight down, under the slab's lowest corner.
        const auto& slab = layout.slabs[s];
        const float hw = (slab.maxX - slab.minX) * .5f,
                    hd = (slab.maxY - slab.minY) * .5f;
        float bottom = 1e30f;
        for (int k = 0; k < 8; ++k)
          bottom = std::min(
              bottom,
              (pose.centre +
               rotate(pose.quat, {k & 1 ? hw : -hw, k & 2 ? hd : -hd,
                                  k & 4 ? kCarriedAboveCells : -kCarriedBelowCells}))
                  .z);
        eye.z = bottom - clear;
      }
      moved = true;
    }
    if (!moved) break;
  }
  return eye;
}

view::OrbitCamera clearOfLifts(const RigLayout& layout, const view::OrbitCamera& game) {
  // A little wider than the flight's own margin, so a slab running off along its rail
  // past the backed-off eye barely has to push it.
  const float clear =
      (kFlightClearMetres + kLiftMarginMetres) * kCellsPerMetre * layout.xform.labScale;
  // Every slab at its hang, swept up to its rail: the column it is lifted through.
  const auto rest = rigPoses(layout, RigPhase::Rest, 0, 1);
  const auto clearAt = [&](float distance) {
    auto c = game;
    c.distance = distance;
    const auto eye = c.eye();
    for (std::size_t s = 0; s < rest.size() && s < layout.slabs.size(); ++s) {
      view::Vec3 unused{};
      if (keepOutDistance(layout, s, rest[s], layout.paths[s].railZ - rest[s].centre.z,
                          eye, unused) < clear)
        return false;
    }
    return true;
  };
  if (clearAt(game.distance)) return game;
  // Back along the view ray, at most to the room's wall (constrainGameCamera's limit).
  const float inset = kRoomInsetMetres * kCellsPerMetre * layout.xform.labScale;
  const float far =
      std::max(game.distance,
               view::clampOrbitDistance(game, game.distance * 3, layout.room, inset));
  if (!clearAt(far)) return game;
  float lo = game.distance, hi = far;
  for (int i = 0; i < 30; ++i) {
    const float mid = (lo + hi) * .5f;
    (clearAt(mid) ? hi : lo) = mid;
  }
  auto c = game;
  c.distance = hi;
  return c;
}

float deployFocus(float age, float lock, float total, float intensity) noexcept {
  if (intensity < .5f) return age < total ? 1.0f : kFocusLevel;
  if (age < lock) return 1;
  return 1 + (kFocusLevel - 1) * smooth((age - lock) / kFocusEaseSeconds);
}

float stowFocus(float age, float shutdown, float arrive, float total,
                float intensity) noexcept {
  if (intensity < .5f) return age < total ? kFocusLevel : 1.0f;
  if (age < shutdown) return kFocusLevel;
  return kFocusLevel +
         (1 - kFocusLevel) * smooth((age - shutdown) / std::max(.01f, arrive - shutdown));
}

std::vector<GpuLight> slabGlowLights(const RigLayout& layout, const InstanceSet& board) {
  const auto n = layout.groups.size();
  std::vector<std::array<float, 4>> sum(n, {0, 0, 0, 0});
  std::vector<float> cells(n, 0);
  for (const auto& i : board.instances) {
    const auto rec = static_cast<std::uint32_t>(i.fxCell);
    if (rec < 2 || rec % 2 != 0 || i.fxCell != static_cast<float>(rec)) continue;
    const std::uint32_t cell = rec / 2 - 1;
    if (cell >= layout.cellSlab.size()) continue;
    const auto g = layout.slabGroup[layout.cellSlab[cell]];
    float power = 1;
    if (cell + 1 < board.cellFx.size())
      power = board.cellFx[cell + 1].power * board.cellFx[cell + 1].flicker;
    cells[g] += 1;
    if (power <= 0) continue;
    for (int c = 0; c < 3; ++c) sum[g][static_cast<std::size_t>(c)] += i.color[c];
    sum[g][3] += power;
  }
  std::vector<GpuLight> out;
  for (std::size_t g = 0; g < n; ++g) {
    GpuLight l{};
    const auto& top = layout.slabs[layout.groups[g].slabs.front()];
    l.posRadius[0] = (top.minX + top.maxX) * .5f;
    l.posRadius[1] = (top.minY + top.maxY) * .5f;
    l.posRadius[2] = top.z + kGlowLiftCells;
    l.posRadius[3] = kGlowRadiusMetres;
    const float lit = std::max(1.0f, cells[g]);
    const float powered = sum[g][3];
    for (int c = 0; c < 3; ++c)
      l.colorIntensity[c] =
          powered > 0 ? sum[g][static_cast<std::size_t>(c)] / std::max(1.0f, powered) : 0;
    l.colorIntensity[3] = 0.6f * powered / lit;
    l.dirCone[3] = -2;
    out.push_back(l);
  }
  // At most two: the rest merge into the nearest kept light by summing intensity.
  while (out.size() > static_cast<std::size_t>(kMaxSlabGlowLights)) {
    const auto last = out.back();
    out.pop_back();
    std::size_t best = 0;
    float bestD = 1e30f;
    for (std::size_t k = 0; k < static_cast<std::size_t>(kMaxSlabGlowLights); ++k) {
      const float d = std::hypot(out[k].posRadius[0] - last.posRadius[0],
                                 out[k].posRadius[1] - last.posRadius[1],
                                 out[k].posRadius[2] - last.posRadius[2]);
      if (d < bestD) {
        bestD = d;
        best = k;
      }
    }
    out[best].colorIntensity[3] += last.colorIntensity[3];
  }
  return out;
}

void constrainGameCamera(app::Session& session, const RigLayout& layout) {
  const auto c = session.playerCamera();
  const float inset = kRoomInsetMetres * kCellsPerMetre * layout.xform.labScale;
  const float limit = view::clampOrbitDistance(c, c.distance, layout.room, inset);
  if (limit < c.distance) session.limitOrbitDistance(limit);
}

float labPartFade(const io::LabPart& part, const view::Bounds& bounds,
                  const view::Vec3& eye, const view::Vec3& target,
                  const RigLayout& layout) noexcept {
  if (part.group != "room" && part.group != "clutter" && part.group != "bench") return 1;
  return view::wallFade(bounds, eye, target,
                        kWallFadePadMetres * kCellsPerMetre * layout.xform.labScale);
}

view::OrbitCamera toBoardCamera(const view::OrbitCamera& station,
                                const view::RigXform& x) noexcept {
  auto c = station;
  c.target = x.toBoard(station.target);
  c.distance *= x.labScale;
  c.nearZ *= x.labScale;
  c.farZ *= x.labScale;
  return c;
}

void placeInstances(std::vector<Instance>& list, const view::RigXform& x) noexcept {
  for (auto& i : list) {
    const auto c = x.toBoard({i.center[0], i.center[1], i.center[2]});
    i.center[0] = c.x;
    i.center[1] = c.y;
    i.center[2] = c.z;
    for (float& s : i.scale) s *= x.labScale;
  }
}

}  // namespace cb::render
