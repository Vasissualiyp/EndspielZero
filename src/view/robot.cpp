// SPDX-License-Identifier: GPL-3.0-or-later
#include "view/robot.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace cb::view {
namespace {
using Q = std::array<float, 4>;
constexpr double kPi = std::numbers::pi;
constexpr double D(float v) noexcept { return static_cast<double>(v); }
constexpr float F(double v) noexcept { return static_cast<float>(v); }
/// How far the chassis stands off to one side of the line from the arm to the grip.
constexpr double kLateralMax = 0.28;

/// The docked pose of the wrist, metres in the chassis' frame (forward, left, above the
/// floor): the arm folded in a Z over the chassis - the upper arm forward and a little down,
/// the forearm back up to a hand held just above the shoulder - so the whole machine stands
/// under 0.7 m. The wrist moves from here to the slab's grip along a straight line in the
/// unfold's second; the empty hand is not a load, so M25.3b's caps bind it only once the
/// jaws have closed (the tests hold it to 1.35 m/s before that).
constexpr double kDockWristFwd = 0.27, kDockWristLeft = 0.08, kDockWristUp = 0.60;

double sm(double x) noexcept {
  x = std::clamp(x, 0.0, 1.0);
  return x * x * x * (x * (x * 6 - 15) + 10);
}
double wrapTo(double a, double lo) noexcept {
  while (a < lo) a += 2 * kPi;
  while (a >= lo + 2 * kPi) a -= 2 * kPi;
  return a;
}
double wrapPi(double a) noexcept {
  return wrapTo(a, -kPi);
}
Vec3 qrot(const Q& q, const Vec3& v) noexcept {
  const Vec3 axis{q[0], q[1], q[2]};
  const auto t = cross(axis, v) * 2;
  return v + t * q[3] + cross(axis, t);
}
struct P2 {
  double x{0}, y{0};
};
P2 operator+(P2 a, P2 b) noexcept { return {a.x + b.x, a.y + b.y}; }
P2 operator-(P2 a, P2 b) noexcept { return {a.x - b.x, a.y - b.y}; }
P2 operator*(P2 a, double s) noexcept { return {a.x * s, a.y * s}; }
double len(P2 a) noexcept { return std::hypot(a.x, a.y); }
P2 unit(P2 a) noexcept {
  const double l = len(a);
  return l > 1e-12 ? P2{a.x / l, a.y / l} : P2{1, 0};
}
P2 hermite(P2 p0, P2 m0, P2 p1, P2 m1, double s) noexcept {
  const double s2 = s * s, s3 = s2 * s;
  return p0 * (2 * s3 - 3 * s2 + 1) + m0 * (s3 - 2 * s2 + s) + p1 * (-2 * s3 + 3 * s2) +
         m1 * (s3 - s2);
}
P2 xy(const Vec3& v) noexcept { return {D(v.x), D(v.y)}; }
P2 dirOf(double heading) noexcept { return {std::cos(heading), std::sin(heading)}; }

/// The slab body's growth from edge-on to face-up (the fraction `carryBoard` uses).
float faceFraction(const std::array<float, 4>& bay, const std::array<float, 4>& q) noexcept {
  const float w0 = std::abs(bay[3]);
  return w0 >= 1 ? 1.0f : std::clamp((std::abs(q[3]) - w0) / (1 - w0), 0.f, 1.f);
}
Vec3 wristLocal(float metre) noexcept {
  return {kRobotWristLocal[0] * metre, kRobotWristLocal[1] * metre, kRobotWristLocal[2] * metre};
}

/// The chassis' ground track at path time `p`: the leg from the dock to the rack front, the
/// slab's own slide (towed backwards), then the curve to the play position. A pure function
/// of `p`, in double so its derivatives are clean.
struct Track {
  const RobotPlan& plan;
  P2 dock, front, slideEnd, play;
  P2 slideDir, playDir;
  explicit Track(const RobotPlan& pl)
      : plan(pl), dock(xy(pl.dock)), front(xy(pl.front)), slideEnd(xy(pl.slideEnd)),
        play(xy(pl.play)) {
    slideDir = len(slideEnd - front) > 1e-9 ? unit(slideEnd - front) : dirOf(D(pl.dockHeading));
    playDir = dirOf(D(pl.playHeading));
  }
  [[nodiscard]] P2 at(double p) const noexcept {
    const double start = D(kRobotRollStart), end = D(kRobotRollEnd);
    if (p <= start) return dock;
    if (p < end) {
      const double chord = len(front - dock);
      const double k = std::max(chord * 1.1, 1e-3);
      // The robot drives in reverse: its tail leads, so it moves away from where it faces.
      return hermite(dock, dirOf(D(plan.dockHeading)) * (-k), front, slideDir * k,
                     sm((p - start) / (end - start)));
    }
    const double slide = D(slideProgress(F(p)));
    const double rail = D(railProgress(F(p)));
    const P2 chord = play - slideEnd;
    const double k = len(chord) * 0.8;
    const P2 q = hermite({0, 0}, slideDir * k, chord, playDir * (-k), rail);
    return front + (slideEnd - front) * slide + q;
  }
  [[nodiscard]] double heading(double p) const noexcept {
    constexpr double d = 2e-3;
    const P2 v = at(p + d) - at(p - d);
    // Facing the rack and then the board while it backs away from them. On the first leg
    // the track is a clean double polynomial, so its direction is exact however slowly it
    // starts; later it is made of float progress curves, which are noise below a
    // thousandth of a millimetre.
    const bool first = p > D(kRobotRollStart) && p < D(kRobotRollEnd);
    if (len(v) > (first ? 1e-12 : 2e-4)) return std::atan2(-v.y, -v.x);
    if (p <= D(kRobotRollStart)) return D(plan.dockHeading);
    if (p < D(kSlabTravelStart)) return std::atan2(-slideDir.y, -slideDir.x);
    return D(plan.playHeading);
  }
  /// What one pass along the track from the dock to `p` gives: the distance rolled (the
  /// wheels' roll), the ground acceleration now, and the body's lean (M32) - a damped spring
  /// driven by that acceleration in the body's frame, integrated at a fixed 60 Hz step from
  /// the roll's start (the last step partial, so the result is continuous in `p`). The
  /// grid is fixed, not fitted to `p`, so two neighbouring frames share every step but the last.
  struct Ride {
    double distance{0};
    P2 accel{};
    double pitch{0}, roll{0};
  };
  [[nodiscard]] Ride ride(double p) const noexcept {
    Ride r;
    const double start = D(kRobotRollStart);
    if (p <= start) return r;
    // Nothing moves after the lock; the spring is still within three seconds of it.
    const double hi = std::min(p, D(kSlabLockSeconds) + 3.0);
    constexpr double h = 1.0 / 60;
    const double k = D(kRobotLeanPerAccel) * kPi / 180 / D(plan.metre);  // rad per board unit/s^2
    const double w = D(kRobotLeanOmega), z = D(kRobotLeanDamping);
    const double cap = D(kRobotLeanMaxDegrees) * kPi / 180;
    P2 prev = at(start), vel{}, acc{};
    double pitchV = 0, rollV = 0;
    for (double t = start; t < hi;) {
      const double dt = std::min(h, hi - t);
      t += dt;
      const P2 cur = at(t);
      r.distance += len(cur - prev);
      const P2 v = (cur - prev) * (1 / dt);
      acc = (v - vel) * (1 / dt);
      vel = v;
      prev = cur;
      // Inertia: the body tilts against the acceleration - forward acceleration lifts the
      // nose (pitch < 0), acceleration to the left drops the right side (roll < 0).
      const P2 f = dirOf(heading(t)), l{-f.y, f.x};
      const double pitchIn = -k * (acc.x * f.x + acc.y * f.y);
      const double rollIn = -k * (acc.x * l.x + acc.y * l.y);
      pitchV += (w * w * (pitchIn - r.pitch) - 2 * z * w * pitchV) * dt;
      r.pitch += pitchV * dt;
      rollV += (w * w * (rollIn - r.roll) - 2 * z * w * rollV) * dt;
      r.roll += rollV * dt;
    }
    r.accel = acc;
    // A calm pose is pinned at the lock, so the spring's last swing must be over by then:
    // the lean fades out over the lock's last 0.3 s (the chassis stopped 0.3 s before it)
    // and a stow, which plays the path backwards, fades it in from level.
    const double settle = 1 - sm((p - (D(kSlabLockSeconds) - 0.3)) / 0.3);
    r.pitch = std::clamp(r.pitch * settle, -cap, cap);
    r.roll = std::clamp(r.roll * settle, -cap, cap);
    return r;
  }
};
}  // namespace

Vec3 gripLocal(float depth, float metre) noexcept {
  return {0, depth * .5f - kRobotTabInset * metre, -kSlabHalfThickness};
}
float gripDepth(const std::array<float, 4>& bayQuat, float bayDepth, float depth,
                const std::array<float, 4>& q) noexcept {
  const float f = faceFraction(bayQuat, q);
  const float d = bayDepth > 0 ? bayDepth : depth;
  return d + (depth - d) * f;
}
float gripDepth(const RobotPlan& plan, const std::array<float, 4>& q) noexcept {
  return gripDepth(plan.bayQuat, plan.bayDepth, plan.depth, q);
}

Vec3 tabBottom(const std::array<float, 4>& bayQuat, float bayDepth, float depth,
               const SlabPose& slab, float metre) noexcept {
  const Vec3 local = gripLocal(gripDepth(bayQuat, bayDepth, depth, slab.quat), metre) +
                     Vec3{0, 0, -kRobotTabDrop * metre};
  return slab.centre + qrot(slab.quat, local);
}

Vec3 bracketRoot(const RobotPose& robot, int index, int count, float metre) noexcept {
  // The palm bar is 0.12 m wide: the clips share the central 0.10 m.
  const float pitch = count > 1 ? std::min(kBracketPitch, kBracketSpanMetres / static_cast<float>(count - 1)) : 0.0f;
  const float x = (static_cast<float>(index) - static_cast<float>(count - 1) * .5f) * pitch;
  const Vec3 local{x * metre, 0.04f * metre,
                   (-0.069f - kBracketRootDrop) * metre};
  return robot.grip + qrot(robot.tool, local);
}

float bracketReach(float pathTime, bool tracked) noexcept {
  if (tracked) return 1.0f;
  return F(sm((D(pathTime) - D(kBracketReachStart)) / D(kBracketReachEnd - kBracketReachStart)));
}

Bracket bracketOf(const RobotPose& robot, const SlabPose& slab, const Vec3& tab, int index,
                  int count, float metre, const BracketHold& hold) noexcept {
  Bracket b;
  b.root = bracketRoot(robot, index, count, metre);
  const float support = std::clamp(hold.support, 0.0f, 1.0f);
  b.reach = bracketReach(slab.pathTime, slab.tracked) * support;
  // Low under the gripper to a point behind the handle (along the slab's own +y), up there to
  // the handle's height, then in to the handle: it never climbs through a slab. The rod runs
  // along this route as it reaches (its tip is the point `reach` of the way along it), so a
  // half-reached rod is still on the route, never cutting across the slabs between.
  // Each rod keeps to its own lane (the clip's offset across the palm), so the climbs of a
  // stack, which stand at one place, run side by side instead of through each other.
  const float pitch = count > 1 ? std::min(kBracketPitch, kBracketSpanMetres / static_cast<float>(count - 1)) : 0.0f;
  const float lane = (static_cast<float>(index) - static_cast<float>(count - 1) * .5f) * pitch;
  // Each rod runs along a lane of its own behind the slabs, a rod's width farther in than the
  // clip to its right (the clips run along the palm in the order of the slabs across it), so
  // the low runs of a rack's rods, which all head the same way, never meet or cross (M35).
  const float back = kBracketBehindMetres + static_cast<float>(count - 1 - index) * kBracketLaneMetres;
  const Vec3 behind = qrot(slab.quat, {lane * metre, back * metre, 0});
  const Vec3 f{tab.x + behind.x, tab.y + behind.y, b.root.z};
  const Vec3 h{f.x, f.y, tab.z};
  // First straight out from the clip, away from the primary slab's back edge that the palm
  // holds, so the low run never grazes it.
  const Vec3 o = b.root + qrot(slab.quat, {0, back * metre, 0});
  const std::array<Vec3, 5> route{b.root, o, f, h, tab};
  float run[4];
  float total = 0;
  for (int i = 0; i < 4; ++i) total += run[i] = view::length(route[static_cast<std::size_t>(i) + 1] - route[static_cast<std::size_t>(i)]);
  // A post: only a slab that is out of the rack has one (a slab in its bay is reached into,
  // never stood). Left to itself a settled slab stands on its post exactly when its route is
  // beyond the head's range; a relayout says how far down each post is (`hold.stand`).
  const bool standable = hold.floorZ > -1e8f && (slab.tracked || slab.pathTime >= kBracketReachEnd);
  const float rangeLimit = (kBracketMaxMetres - kBracketBandMetres) * metre;
  b.route = total;
  float down = 0;
  if (standable) {
    if (hold.stand >= 0.0f)
      down = std::clamp(hold.stand, 0.0f, 1.0f);
    else
      down = slab.clamped && !slab.tracked && total > rangeLimit ? 1.0f : 0.0f;
  }
  b.stand = down;
  // With the post fully down the rod may let go as the route nears its range: it draws in along
  // the route (the post holds the handle meanwhile). Before that the rod holds, whatever.
  if (down >= 1.0f)
    b.reach *= 1.0f - F(sm((D(total) - D(rangeLimit)) / D(kBracketBandMetres * metre)));
  b.climb = h;
  b.post = h + (Vec3{h.x, h.y, hold.floorZ} - h) * b.stand;
  b.in = h + (tab - h) * b.stand;
  float at = std::min(b.reach, 1.0f) * total;
  b.length = at;
  std::array<Vec3, 4> point{b.root, b.root, b.root, b.root};  // out, foot, head, tip
  Vec3 tip = b.root;
  for (int i = 0; i < 4; ++i) {
    const auto& from = route[static_cast<std::size_t>(i)];
    const auto& to = route[static_cast<std::size_t>(i) + 1];
    const float take = run[i] > 1e-6f ? std::clamp(at / run[i], 0.0f, 1.0f) : 1.0f;
    tip = from + (to - from) * take;
    point[static_cast<std::size_t>(i)] = tip;
    at = std::max(0.0f, at - run[i]);
    if (take < 1.0f) {
      for (int k = i + 1; k < 4; ++k) point[static_cast<std::size_t>(k)] = tip;
      break;
    }
  }
  if (b.reach >= 1.0f) tip = tab;
  b.out = point[0];
  b.foot = point[1];
  b.head = point[2];
  b.tip = tip;
  return b;
}

Vec3 shoulderPoint(const Vec3& c, float heading, float metre) noexcept {
  const float o = kRobotTurretX * metre;
  return {c.x + std::cos(heading) * o, c.y + std::sin(heading) * o,
          c.z + kRobotShoulderZ * metre};
}

ArmPoints armPoints(const Vec3& chassis, float heading, float turret, float shoulder,
                    float elbow, float metre) noexcept {
  ArmPoints a;
  a.shoulder = shoulderPoint(chassis, heading, metre);
  const float az = heading + turret;
  const Vec3 out{std::cos(az), std::sin(az), 0};
  a.hinge = {-out.y, out.x, 0};
  const float l1 = kRobotUpperArm * metre, l2 = kRobotForearm * metre;
  a.elbow = a.shoulder + out * (l1 * std::cos(shoulder)) + Vec3{0, 0, l1 * std::sin(shoulder)};
  const float a2 = shoulder + elbow;
  a.wrist = a.elbow + out * (l2 * std::cos(a2)) + Vec3{0, 0, l2 * std::sin(a2)};
  return a;
}

ArmSolution solveArm(const Vec3& chassis, float heading, const Vec3& wrist,
                     float metre) noexcept {
  ArmSolution s;
  const Vec3 sh = shoulderPoint(chassis, heading, metre);
  const double l1 = D(kRobotUpperArm * metre), l2 = D(kRobotForearm * metre);
  const double dx = D(wrist.x - sh.x), dy = D(wrist.y - sh.y), h = D(wrist.z - sh.z);
  const double rho = std::hypot(dx, dy);
  double dist = std::hypot(rho, h);
  const double reachMax = (l1 + l2) * 0.999, reachMin = std::abs(l1 - l2) + 0.02 * l1;
  if (dist > reachMax || dist < reachMin) {
    s.ok = false;
    dist = std::clamp(dist, reachMin, reachMax);
  }
  const double lim = D(kRobotTurretLimit);
  double rel = wrapTo(std::atan2(dy, dx) - D(heading), -lim);
  const double cq2 = std::clamp((dist * dist - l1 * l1 - l2 * l2) / (2 * l1 * l2), -1.0, 1.0);
  const double q2 = std::acos(cq2);
  const double c1 = std::clamp((dist * dist + l1 * l1 - l2 * l2) / (2 * dist * l1), -1.0, 1.0);
  const double a1 = std::atan2(h, rho) - std::acos(c1);
  if (std::abs(rel) > lim || a1 < D(kRobotShoulderMin) || a1 > D(kRobotShoulderMax) ||
      q2 < D(kRobotElbowMin) || q2 > D(kRobotElbowMax))
    s.ok = false;
  s.turret = F(std::clamp(rel, -lim, lim));
  s.shoulder = F(std::clamp(a1, D(kRobotShoulderMin), D(kRobotShoulderMax)));
  s.elbow = F(std::clamp(q2, D(kRobotElbowMin), D(kRobotElbowMax)));
  return s;
}

RobotPlan planRobot(const SlabPathSpec& path, const Vec3& dock, float dockHeading,
                    float bayDepth, float depth, float metre) {
  RobotPlan plan;
  plan.metre = metre;
  plan.dock = {dock.x, dock.y, path.floorZ};
  plan.dockHeading = dockHeading;
  plan.bayDepth = bayDepth;
  plan.depth = depth;
  plan.bayQuat = path.bayQuat;
  plan.floorZ = path.floorZ;
  plan.path = path;
  const double stand = D(kRobotStandoff * metre);
  // The grip and wrist with the slab in its bay.
  const Vec3 gb =
      path.bayCentre + qrot(path.bayQuat, gripLocal(bayDepth > 0 ? bayDepth : depth, metre));
  const Vec3 wb = gb + qrot(path.bayQuat, wristLocal(metre));
  const P2 slide = xy(path.pickCentre - path.bayCentre);
  const P2 s = len(slide) > 1e-4 ? unit(slide) : P2{-1, 0};
  const P2 perp{-s.y, s.x};
  // The chassis stands ahead of the grip along the slide, facing it: it reverses away from
  // the rack with its arm reaching forward to the slab's handle and tows it out.
  const P2 ahead = xy(wb) + s * stand;
  const P2 toDock = xy(plan.dock) - ahead;
  const double lat = std::clamp(toDock.x * perp.x + toDock.y * perp.y, -kLateralMax * D(metre),
                                kLateralMax * D(metre));
  const P2 f = ahead + perp * lat;
  plan.front = {F(f.x), F(f.y), path.floorZ};
  plan.slideEnd = {F(f.x + slide.x), F(f.y + slide.y), path.floorZ};
  // The play position: behind the back edge, facing the board.
  const Vec3 gp = path.hangCentre + gripLocal(depth, metre);
  const Vec3 wp = gp + wristLocal(metre);
  plan.play = {wp.x, F(D(wp.y) + stand), path.floorZ};
  plan.playHeading = -std::numbers::pi_v<float> / 2;
  return plan;
}

namespace {
/// How far behind a grip `height` metres above the shoulder the chassis stands (M35 round 1). The elbow
/// bends below the line to the wrist, so a steep line, a grip high over a near shoulder, swings
/// it forward under the slabs: the chassis stands back until the elbow is behind the wrist, as far
/// as the arm reaches. Never nearer than the working standoff.
double trackedStandoff(double height, double metre) noexcept {
  const double l1 = D(kRobotUpperArm) * metre, l2 = D(kRobotForearm) * metre;
  const double turret = D(kRobotTurretX) * metre;
  const double base = D(kRobotStandoff) * metre;
  for (double s = base; s < base + 1.5 * metre; s += 0.01 * metre) {
    const double rho = s - turret;
    const double dist = std::hypot(rho, height);
    if (dist > 0.97 * (l1 + l2)) return std::max(base, s - 0.01 * metre);
    const double c1 = std::clamp((dist * dist + l1 * l1 - l2 * l2) / (2 * dist * l1), -1.0, 1.0);
    const double a1 = std::atan2(height, rho) - std::acos(c1);
    if (l1 * std::cos(a1) <= rho - 0.12 * metre) return s;
  }
  return base;
}
}  // namespace

float trackedStand(const RobotPlan& plan, const SlabPose& slab) noexcept {
  const float m = plan.metre;
  const Vec3 gripSlab = slab.centre + qrot(slab.quat, gripLocal(gripDepth(plan, slab.quat), m));
  const Vec3 wristHold = gripSlab + qrot(slab.quat, wristLocal(m));
  const Vec3 playWrist = plan.path.hangCentre + gripLocal(plan.depth, m) + wristLocal(m);
  const double rise = D(wristHold.z) - D(playWrist.z);
  const double need = trackedStandoff(D(wristHold.z) - D(plan.floorZ) - D(kRobotShoulderZ) * D(m), D(m));
  const double base = D(kRobotStandoff) * D(m);
  return F(base + (need - base) * sm(rise / (0.12 * D(m))));
}

float trackedReach(const RobotPlan& plan, const SlabPose& slab) noexcept {
  const float m = plan.metre;
  const Vec3 gripSlab = slab.centre + qrot(slab.quat, gripLocal(gripDepth(plan, slab.quat), m));
  const Vec3 wristHold = gripSlab + qrot(slab.quat, wristLocal(m));
  const double h = D(wristHold.z) - D(plan.floorZ) - D(kRobotShoulderZ) * D(m);
  const double reach = 0.97 * (D(kRobotUpperArm) + D(kRobotForearm)) * D(m);
  const double rho = reach > std::abs(h) ? std::sqrt(reach * reach - h * h) : 0.0;
  return F(std::max(D(kRobotTurretX) * D(m) + rho, 0.0));
}

RobotPose robotPose(const RobotPlan& plan, const SlabPose& slab) noexcept {
  RobotPose r;
  const bool track = slab.tracked;
  const float m = plan.metre;
  const double p = D(slab.pathTime);
  const Vec3 gripSlab = slab.centre + qrot(slab.quat, gripLocal(gripDepth(plan, slab.quat), m));
  const Vec3 wristHold = gripSlab + qrot(slab.quat, wristLocal(m));
  const double tabW = D(kRobotTabWidth) * D(m);
  const double wheel = D(kRobotWheelRadius) * D(m);
  if (track) {
    // A relayout moves the slab; the robot stands behind the slab's place at rest, facing the board.
    // M35 round 2: a relayout may keep it to the side of the slab at rest (`SlabPose::fixedSide`; the arm reaches
    // under a turned slab to its handle), so a hand that turns does not whip the chassis round it.
    Vec3 e = qrot(slab.quat, {0, 1, 0});
    e.z = 0;
    const P2 dir = !slab.fixedSide && len({D(e.x), D(e.y)}) > .2 ? unit({D(e.x), D(e.y)}) : P2{0, 1};
    // At the play height (a single slab, or the lowest of a stack) the working standoff, with the
    // elbow reaching under the slab; a hand raised over the stack's lower slabs stands back until the
    // elbow is behind its grip, blending in over the first 0.12 m of the rise.
    const Vec3 playWrist = plan.path.hangCentre + gripLocal(plan.depth, m) + wristLocal(m);
    const double rise = D(wristHold.z) - D(playWrist.z);
    const double need =
        trackedStandoff(D(wristHold.z) - D(plan.floorZ) - D(kRobotShoulderZ) * D(m), D(m));
    const double base = D(kRobotStandoff) * D(m);
    // M35 round 2: a relayout sets the stand-back for its whole length (`SlabPose::standBack`), the chassis
    // moving out and back at its own pace with the hand at rest, so it never has to whip back as the grip rises.
    double stand = base + (need - base) * sm(rise / (0.12 * D(m)));
    if (slab.standBack >= 0) {
      // Held back as far as the relayout asks (`SlabPose::standBack`), but the arm cannot reach farther than
      // its links allow at the grip's height: the stand gives way to the reach, softly (no kink in the
      // chassis' speed where the two meet).
      const double h = D(wristHold.z) - D(plan.floorZ) - D(kRobotShoulderZ) * D(m);
      const double limit = 0.97 * (D(kRobotUpperArm) + D(kRobotForearm)) * D(m);
      const double far = D(kRobotTurretX) * D(m) + (limit > std::abs(h) ? std::sqrt(limit * limit - h * h) : 0.0);
      // A wish that would pass `far` less `eps` is bent down to it over the last `eps`: identity below, then a
      // parabola into a straight run (C1, so no step in the chassis' speed).
      const double wish = base + D(slab.standBack), eps = 0.15 * D(m);
      const double x = wish - far + eps;
      const double bend = x <= 0 ? 0.0 : (x < eps ? x * x / (2 * eps) : x - 0.5 * eps);
      stand = std::max(base, wish - bend);
    }
    r.chassis = {F(D(wristHold.x) + dir.x * stand), F(D(wristHold.y) + dir.y * stand), plan.floorZ};
    r.heading = F(std::atan2(-dir.y, -dir.x));
    r.wheelRoll = F(len(xy(r.chassis) - xy(plan.play)) / wheel);
    r.power = 1;
    r.jaw = F(tabW);
    r.held = true;
  } else {
    const Track tr(plan);
    const P2 c = tr.at(p);
    r.chassis = {F(c.x), F(c.y), plan.floorZ};
    r.heading = F(tr.heading(p));
    const auto ride = tr.ride(p);
    r.wheelRoll = F(ride.distance / wheel);
    r.leanPitch = F(ride.pitch);
    r.leanRoll = F(ride.roll);
    r.accel = {F(ride.accel.x), F(ride.accel.y), 0};
    constexpr double d = 0.02;
    const double ds = len(tr.at(p + d) - tr.at(p - d));
    if (ds > 1e-7) {
      // The front wheels steer by the path's curvature, and straighten as the robot slows
      // to a stop (the heading of a robot that has all but stopped is not a curvature).
      const double dpsi = wrapPi(tr.heading(p + d) - tr.heading(p - d));
      const double wheelbase = 2.0 * D(kRobotWheelAxleX) * D(m);
      const double speed = ds / (2 * d) / (20.0 * D(m) / 20.0);  // board units per second
      const double moving = sm(speed / (0.10 * D(m)));
      r.steer = F(std::clamp(std::atan(wheelbase * dpsi / ds) * moving, -0.6, 0.6));
    }
    r.power = p >= 0 ? 1.0f : F(sm((p - D(kRobotRollStart) + 0.05) / 0.45));
    const double j0 = sm((p - D(kRobotJawOpenStart)) / D(kRobotJawOpenEnd - kRobotJawOpenStart));
    const double j1 = sm((p - D(kRobotJawCloseStart)) / D(kRobotJawCloseEnd - kRobotJawCloseStart));
    const double open = tabW + D(kRobotJawOpenExtra) * D(m);
    const double folded = D(kRobotJawFolded) * D(m);
    r.jaw = F(folded + (open - folded) * j0 + (tabW - open) * j1);
    r.held = p >= D(kRobotJawCloseEnd);
  }

  // The arm: raised at the dock, its wrist drawn in a straight line to the slab's wrist
  // (one quintic, so the end-effector's speed and acceleration stay within the caps), the
  // joints solved for every frame.
  const double w =
      track ? 1.0 : sm((p - D(kRobotUnfoldStart)) / D(kRobotUnfoldEnd - kRobotUnfoldStart));
  // Fixed in the dock's frame, not carried by the rolling, turning chassis: the arm
  // compensates for the base, so the hand's own motion is the one quintic.
  const double ch = std::cos(D(plan.dockHeading)), sh = std::sin(D(plan.dockHeading));
  const double fx = kDockWristFwd * D(m), fy = kDockWristLeft * D(m);
  const Vec3 dockWrist{F(D(plan.dock.x) + ch * fx - sh * fy), F(D(plan.dock.y) + sh * fx + ch * fy),
                       F(D(plan.dock.z) + kDockWristUp * D(m))};
  const Vec3 target = dockWrist + (wristHold - dockWrist) * F(w);
  const ArmSolution sol = solveArm(r.chassis, r.heading, target, m);
  r.reachable = sol.ok;
  r.turret = sol.turret;
  r.shoulder = sol.shoulder;
  r.elbow = sol.elbow;
  const ArmPoints a = armPoints(r.chassis, r.heading, r.turret, r.shoulder, r.elbow, m);
  r.shoulderAt = a.shoulder;
  r.elbowAt = a.elbow;
  r.wristAt = a.wrist;
  r.hinge = a.hinge;
  r.tool = slab.quat;
  // The grip point sits above the wrist, in the tool's own frame; once the arm has the slab
  // it *is* the slab's grip point.
  r.grip = r.wristAt - qrot(r.tool, wristLocal(m));
  // M32: the sensor head on the shoulder block looks where the hand is going. Asleep, at its
  // own folded hand; in the approach it is on the slab's handle within `kRobotLookLead`
  // seconds, ahead of the hand (anticipation); from then on it watches the grip.
  const Vec3 armOut{r.hinge.y, -r.hinge.x, 0};
  r.headAt = r.shoulderAt - armOut * (kRobotHeadBack * m) + Vec3{0, 0, kRobotHeadUp * m};
  const double lead =
      track ? 1.0 : sm((p - D(kRobotUnfoldStart)) / D(kRobotLookLead));
  const Vec3 toolOffset = qrot(r.tool, wristLocal(m));
  // Once the hand has arrived (`w` 1) the head is on the hand itself, so the two agree exactly.
  const Vec3 watched = (w >= 1.0 ? r.wristAt : wristHold) - toolOffset;
  const auto gazeTo = [&](const Vec3& at) {
    const Vec3 d = at - r.headAt;
    return length(d) > 1e-6f ? normalize(d) : Vec3{std::cos(r.heading), std::sin(r.heading), 0};
  };
  // The turn is eased in angle, not in the point looked at: the folded hand is a hand's
  // breadth from the head, where a point moving off would swing the gaze in a snap.
  const Vec3 asleep = gazeTo(dockWrist - toolOffset), awake = gazeTo(watched);
  // A normalised blend of the two gazes, lifted a little through the middle so that two
  // opposite gazes turn through up instead of through a zero (continuous in everything).
  const float s = F(lead);
  const Vec3 blend = asleep * (1 - s) + awake * s + Vec3{0, 0, .15f * 4 * s * (1 - s)};
  r.look = length(blend) > 1e-5f ? normalize(blend) : awake;
  // The pads press the handle home once the jaws have closed on it.
  r.squeeze = track ? 1.0f : F(sm((p - D(kRobotJawCloseEnd)) / D(kRobotSqueezeSeconds)));
  return r;
}

RobotIdle robotIdle(float seconds) noexcept {
  RobotIdle i;
  const double t = D(seconds), tau = 2 * kPi;
  i.pulse = F(0.5 + 0.5 * std::sin(tau * t / (D(kRobotIdlePeriod) / 3)));
  i.scanYaw = F(0.05 * std::sin(tau * t / D(kRobotIdlePeriod)));
  i.scanPitch = F(0.03 * std::sin(tau * t / (D(kRobotIdlePeriod) / 2) + 0.7));
  return i;
}

}  // namespace cb::view
