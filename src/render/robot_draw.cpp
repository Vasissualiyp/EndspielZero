// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/robot_draw.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace cb::render {
namespace {
using Q = std::array<float, 4>;
using V = view::Vec3;
constexpr Q kId{0, 0, 0, 1};
constexpr float kPi = std::numbers::pi_v<float>;

Q qmul(const Q& a, const Q& b) noexcept {
  return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
          a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
          a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
          a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}
V rot(const Q& q, const V& v) noexcept {
  const V axis{q[0], q[1], q[2]};
  const auto t = view::cross(axis, v) * 2;
  return v + t * q[3] + view::cross(axis, t);
}
Q axisAngle(const V& axis, float angle) noexcept {
  const V a = view::normalize(axis);
  const float h = angle * .5f, s = std::sin(h);
  return {a.x * s, a.y * s, a.z * s, std::cos(h)};
}
Q yaw(float a) noexcept { return axisAngle({0, 0, 1}, a); }
/// The rotation whose local +x is `forward` (unit, any direction) with local +y level.
Q facing(const V& forward) noexcept {
  const float psi = std::atan2(forward.y, forward.x);
  const float pitch = -std::asin(std::clamp(forward.z, -1.0f, 1.0f));
  return qmul(yaw(psi), axisAngle({0, 1, 0}, pitch));
}
/// The world box of a local box (lo..hi) turned by `q` and centred at `c`.
view::Bounds turnedBox(const V& c, const V& lo, const V& hi, const Q& q) noexcept {
  view::Bounds b{1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f};
  for (int i = 0; i < 8; ++i) {
    const auto w = c + rot(q, {i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z});
    b = {std::min(b.minX, w.x), std::min(b.minY, w.y), std::min(b.minZ, w.z),
         std::max(b.maxX, w.x), std::max(b.maxY, w.y), std::max(b.maxZ, w.z)};
  }
  return b;
}

/// Puts templates into the lab batches at metre sizes. `m` is board units per metre.
struct Put {
  InstanceSet& set;
  const LabScene& lab;
  float m;
  int group;
  std::vector<RigPiece>& out;
  /// A part of `dims` metres (its own x, y, z), centred at `c`, turned by `q`.
  void operator()(RigPiece::Kind kind, std::string_view name, const V& c, const Q& q,
                  const V& dims, float alpha = 1) const {
    const auto* part = lab.part(name);
    if (!part) return;
    const float k = m / kCellsPerMetre;
    const std::array<float, 3> mul{dims.x * k / part->size[0], dims.y * k / part->size[1],
                                   dims.z * k / part->size[2]};
    lab.appendCopyAt(set, name, c, q, mul, alpha);
    const auto b = lab.partBounds(name);
    const auto o = lab.toWorld(part->pos);
    const V lo{(b.minX - o.x) * mul[0], (b.minY - o.y) * mul[1], (b.minZ - o.z) * mul[2]};
    const V hi{(b.maxX - o.x) * mul[0], (b.maxY - o.y) * mul[1], (b.maxZ - o.z) * mul[2]};
    out.push_back({kind, group, -1, turnedBox(c, lo, hi, q)});
  }
  /// A round tube (a cylinder or taper template, its axis local z) from `a` to `b`, `dia`
  /// metres across (a taper is `dia` at `a` and narrower at `b`).
  void tube(RigPiece::Kind kind, std::string_view name, const V& a, const V& b, float dia) const {
    const V d = b - a;
    const float l = view::length(d) / m;
    if (l < 1e-5f) return;
    (*this)(kind, name, (a + b) * .5f, quatZTo(d), {dia, dia, l});
  }
  /// A ball of `dia` metres (a sphere template).
  void ball(RigPiece::Kind kind, std::string_view name, const V& c, float dia) const {
    (*this)(kind, name, c, kId, {dia, dia, dia});
  }
  /// A hose from `a` to `b` bowing out through the control point `via`: a quadratic curve
  /// drawn as `n` round segments, each run on past its joints by half a diameter so the
  /// bends close without a knot at every one, and a knot (a ferrule) at either end.
  void hose(RigPiece::Kind kind, const V& a, const V& via, const V& b, int n, float dia) const {
    V prev = a;
    const auto ferrule = [&](const V& at_, const V& along) {
      const V d = view::normalize(along) * (dia * .6f * m);
      tube(kind, "rig.robot.knot", at_ - d, at_ + d, dia * 1.35f);
    };
    ferrule(a, via - a);
    for (int i = 1; i <= n; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(n), u = 1 - t;
      const V p = a * (u * u) + via * (2 * u * t) + b * (t * t);
      const V d = view::normalize(p - prev) * (dia * .5f * m);
      tube(kind, "rig.robot.cable", i == 1 ? prev : prev - d, i == n ? p : p + d, dia);
      prev = p;
    }
    ferrule(b, b - via);
  }
};
}  // namespace

std::array<float, 4> quatZTo(const view::Vec3& dir) noexcept {
  const V d = view::normalize(dir);
  const float c = d.z;
  if (c > .99999f) return kId;
  if (c < -.99999f) return {1, 0, 0, 0};
  const V axis = view::cross({0, 0, 1}, d);
  const float s = std::sqrt((1 + c) * 2), inv = 1 / s;
  return view::length(axis) > 0 ? Q{axis.x * inv, axis.y * inv, axis.z * inv, s * .5f} : kId;
}

std::vector<RigPiece> appendRobot(InstanceSet& set, const LabScene& lab,
                                  const view::RobotPose& pose, float labScale, int group,
                                  float seconds) {
  std::vector<RigPiece> out;
  const float m = kCellsPerMetre * labScale;
  const Put put{set, lab, m, group, out};
  using K = RigPiece::Kind;
  const V c = pose.chassis;
  const Q body = yaw(pose.heading);
  const V f = rot(body, {1, 0, 0}), l = rot(body, {0, 1, 0}), up{0, 0, 1};
  // Chassis-local metres (forward, left, above the floor), unleaned: the wheels' frame.
  const auto at = [&](float fx, float ly, float z) { return c + f * (fx * m) + l * (ly * m) + up * (z * m); };
  // M32: the body rides its suspension. It pitches and rolls about the axle height by the
  // pose's lean; the wheels, their forks and the shoulder (the arm's kinematics) do not.
  const float r = view::kRobotWheelRadius, wide = view::kRobotWheelWidth;
  const Q leaned = qmul(body, qmul(axisAngle({0, 1, 0}, pose.leanPitch), axisAngle({1, 0, 0}, -pose.leanRoll)));
  const V pivot = at(0, 0, r);
  const auto bl = [&](float fx, float ly, float z) { return pivot + rot(leaned, {fx * m, ly * m, (z - r) * m}); };
  const auto idle = view::robotIdle(seconds);

  // The chassis: a low rounded body between the wheels with a rubber bumper skirt round
  // its foot, end bumpers, panel seams on its deck, a fender over each wheel, and a status
  // strip on its front and sides (the LED answers the dock's).
  const float cz = (view::kRobotChassisBottom + view::kRobotChassisTop) * .5f;
  const float halfX = view::kRobotChassisHalfX, halfY = view::kRobotChassisHalfY;
  put(K::Chassis, "rig.robot.chassis", bl(0, 0, cz), leaned,
      {2 * halfX, 2 * halfY, view::kRobotChassisTop - view::kRobotChassisBottom});
  put(K::Chassis, "rig.robot.skirt", bl(0, 0, view::kRobotChassisBottom + .022f), leaned,
      {2 * halfX + .04f, 2 * halfY + .04f, .044f});
  for (const float s : {-1.0f, 1.0f})
    put(K::Chassis, "rig.robot.bumper", bl(s * (halfX + .012f), 0, .10f), leaned, {.03f, .26f, .05f});
  const float deck = view::kRobotChassisTop + .0015f;
  for (const float s : {-1.0f, 1.0f})
    put(K::Chassis, "rig.robot.seam", bl(-.03f, s * .09f, deck), leaned, {.44f, .004f, .003f});
  put(K::Chassis, "rig.robot.seam", bl(-.12f, 0, deck), leaned, {.004f, .26f, .003f});
  for (const float sx : {-1.0f, 1.0f})
    for (const float sy : {-1.0f, 1.0f})
      put(K::Chassis, "rig.robot.fender", bl(sx * view::kRobotWheelAxleX, sy * .205f, 2 * r + .012f), leaned,
          {.16f, .09f, .012f});
  // A contact shadow on the floor: the robot is grounded wherever it rolls.
  put(K::Chassis, "rig.robot.shadow", at(0, 0, .002f), body, {.76f, .52f, .004f});
  const float standby = 1 - pose.power;
  const auto led = [&](const V& centre, const V& dims) {
    if (pose.power > 0.001f) put(K::Led, "rig.robot.led", centre, leaned, dims, pose.power);
    if (standby > 0.001f) put(K::Led, "rig.robot.led.standby", centre, leaned, dims, standby * .6f);
  };
  const float ledZ = view::kRobotChassisBottom + .095f;
  led(bl(halfX + .002f, 0, ledZ), {.008f, .22f, .014f});
  for (const float s : {-1.0f, 1.0f}) led(bl(.0f, s * (halfY + .002f), ledZ), {.30f, .008f, .014f});

  // Four wheels: a round-shouldered tyre (a torus), a hub with a domed cap, bolt heads and
  // a sidewall marker that turn with the roll, and an axle fork; the front pair steers.
  for (const float sx : {-1.0f, 1.0f})
    for (const float sy : {-1.0f, 1.0f}) {
      const float steer = sx > 0 ? pose.steer : 0;
      const V centre = at(sx * view::kRobotWheelAxleX, sy * view::kRobotWheelTrack, r);
      // Local z is the cylinder's axle: lay it along the chassis' sideways axis (a quarter
      // turn about x puts local +z on the body's -y), then spin it.
      const Q lay = qmul(qmul(body, yaw(steer)), axisAngle({1, 0, 0}, kPi / 2));
      const Q spun = qmul(lay, axisAngle({0, 0, 1}, -pose.wheelRoll));
      // The tyre is the torus ring alone: its hole is under the hub (the old tread disc is
      // not drawn - nothing of it could show).
      put(K::Wheel, "rig.robot.tyre.ring", centre, spun, {2 * r, 2 * r, wide / (2 * kLabTorusTube)});
      put(K::Wheel, "rig.robot.hub", centre, spun, {1.15f * r, 1.15f * r, wide + .004f});
      const V side = rot(qmul(body, yaw(steer)), {0, sy, 0});
      put(K::Wheel, "rig.robot.cap", centre + side * ((wide * .5f + .002f) * m), spun, {.8f * r, .8f * r, .024f});
      // Four hex heads on the hub (bevelled blocks: a nut's silhouette at a fraction of a
      // round head's triangles - lavapipe pays per triangle, M32 perf).
      for (int k = 0; k < 4; ++k) {
        const float a = 2 * kPi * static_cast<float>(k) / 4 + kPi / 4;
        put(K::Wheel, "rig.robot.bolt",
            centre + rot(spun, {.5f * r * std::cos(a) * m, .5f * r * std::sin(a) * m, -sy * (wide * .5f + .004f) * m}),
            qmul(spun, axisAngle({0, 0, 1}, a)), {.012f, .012f, .008f});
      }
      // The sidewall marker lies on the tyre ring's shoulder (the torus face at 0.8 of the
      // radius is 0.87 of the half width out).
      put(K::Wheel, "rig.robot.mark", centre + rot(spun, {.8f * r * m, 0, -sy * (wide * .5f * .87f + .002f) * m}), spun,
          {.36f * r, .018f, .005f});
      // The fork that holds the axle: a plate between the wheel and the chassis side (the
      // suspension it hangs on is the body's lean, not a drawn strut: M32 perf).
      put(K::Wheel, "rig.robot.fork",
          at(sx * view::kRobotWheelAxleX, sy * (view::kRobotWheelTrack - wide * .5f - .008f), r + .02f), body,
          {.05f, .012f, .11f});
    }

  // The turntable on the leaning body, its bearing ring and bolts, and the pedestal up to
  // the shoulder block, which does not lean: the pedestal is a telescoping column between
  // the two, and the block turns with the arm.
  const float top = view::kRobotChassisTop;
  const float tx = view::kRobotTurretX;
  put(K::Turret, "rig.robot.turret", bl(tx, 0, top + .02f), leaned, {.26f, .26f, .04f});
  put(K::Turret, "rig.robot.ring", bl(tx, 0, top + .046f), leaned, {.27f, .27f, .014f / (2 * kLabTorusTube)});
  for (int k = 0; k < 4; ++k) {
    const float a = 2 * kPi * static_cast<float>(k) / 4 + kPi / 4;
    put(K::Turret, "rig.robot.bolt", bl(tx + .105f * std::cos(a), .105f * std::sin(a), top + .043f),
        qmul(leaned, axisAngle({0, 0, 1}, a)), {.012f, .012f, .006f});
  }
  put.tube(K::Turret, "rig.robot.pedestal", bl(tx, 0, top + .04f), pose.shoulderAt - up * (.09f * m), .12f);
  const V hinge = pose.hinge;
  // The hinge is the arm's plan direction turned a quarter-turn left, so the block's x
  // (along the arm) is the hinge turned a quarter-turn back.
  const Q armYaw = yaw(std::atan2(-hinge.x, hinge.y));
  put(K::Turret, "rig.robot.block", pose.shoulderAt - up * (.045f * m), armYaw, {.10f, .13f, .10f});
  // The sensor head on the block looks where the hand is going (`pose.look`); asleep it
  // also makes a slow scan (the servo twitch of an idling machine) and its eye breathes.
  {
    V look = pose.look;
    if (standby > .001f) {
      const Q scan = qmul(yaw(idle.scanYaw * standby), axisAngle(rot(facing(look), {0, 1, 0}), idle.scanPitch * standby));
      look = view::normalize(rot(scan, look));
    }
    const Q headQ = facing(look);
    // A neck from inside the block's back up to the head.
    const V armOut{hinge.y, -hinge.x, 0};
    put.tube(K::Turret, "rig.robot.post", pose.shoulderAt - armOut * (.04f * m) - up * (.01f * m),
             pose.headAt - up * (.018f * m), .026f);
    put(K::Turret, "rig.robot.head", pose.headAt, headQ, {.07f, .06f, .05f});
    put(K::Turret, "rig.robot.lens", pose.headAt + look * (.036f * m), quatZTo(look), {.03f, .03f, .012f});
    const float eye = pose.power > .001f ? .6f + .4f * pose.power : .25f + .5f * idle.pulse;
    put(K::Led, "rig.robot.eye", pose.headAt + look * (.0425f * m), quatZTo(look), {.014f, .014f, .004f}, eye);
  }

  // Shoulder, upper arm, elbow, forearm, wrist: each joint a housing across the hinge with
  // an actuator can and a cap on its ends, the upper arm a tapered link with its drive
  // sleeve, the forearm a round link with its own, and the wrist a ball on trunnions.
  const Q across = quatZTo(hinge);
  const auto joint = [&](const V& at_, float dia, float len, float motor) {
    put(K::Joint, "rig.robot.joint", at_, across, {dia, dia, len});
    put(K::Joint, "rig.robot.joint.cap", at_ - hinge * ((len * .5f + .004f) * m), across, {dia * .8f, dia * .8f, .01f});
    put(K::Joint, "rig.robot.motor", at_ + hinge * ((len * .5f + motor * .5f) * m), across, {dia * .9f, dia * .9f, motor});
  };
  joint(pose.shoulderAt, .095f, .12f, .05f);
  joint(pose.elbowAt, .08f, .10f, .045f);
  const V upper = view::normalize(pose.elbowAt - pose.shoulderAt);
  put.tube(K::Link, "rig.robot.arm", pose.shoulderAt, pose.elbowAt, .075f);
  put(K::Link, "rig.robot.sleeve", pose.shoulderAt + upper * (.19f * m), quatZTo(upper), {.088f, .088f, .14f});
  const V fore = view::normalize(pose.wristAt - pose.elbowAt);
  put(K::Link, "rig.robot.link", (pose.elbowAt + pose.wristAt) * .5f, quatZTo(fore),
      {.052f, .052f, view::length(pose.wristAt - pose.elbowAt) / m});
  put(K::Link, "rig.robot.sleeve", pose.elbowAt + fore * (.17f * m), quatZTo(fore), {.07f, .07f, .12f});
  put.ball(K::Joint, "rig.robot.ball", pose.wristAt, .07f);
  put(K::Joint, "rig.robot.joint", pose.wristAt, across, {.046f, .046f, .085f});
  // Two hose runs on the hinge side of the arm, bowing out and sagging, and lagging the
  // chassis' acceleration a little (the gentle sway of a carried load's cables).
  {
    const float g = 1 / m;
    V lag = pose.accel * (-.012f * g);  // metres per m/s^2, against the acceleration
    const float lagLen = view::length(lag);
    if (lagLen > .03f) lag = lag * (.03f / lagLen);
    lag = lag * m;
    const V a0 = pose.shoulderAt + hinge * (.10f * m) + up * (.03f * m);
    const V a1 = pose.elbowAt + hinge * (.085f * m) + up * (.02f * m);
    const V aVia = (a0 + a1) * .5f + hinge * (.05f * m) - up * (.06f * m) + lag;
    put.hose(K::Link, a0, aVia, a1, 5, .022f);
    const V b0 = pose.elbowAt + hinge * (.085f * m) - up * (.02f * m);
    const V b1 = pose.wristAt + hinge * (.05f * m);
    const V bVia = (b0 + b1) * .5f + hinge * (.04f * m) - up * (.045f * m) + lag * .6f;
    put.hose(K::Link, b0, bVia, b1, 4, .019f);
  }

  // The gripper is rigid in the tool's frame: a flange and post down from the wrist to a
  // palm bar, two pillars to the mount plates that touch the slab's underside, and two
  // fingers on the bar - a metal finger, an orange jaw block and a rubber pad - that pinch
  // the slab's tab (`pose.jaw` apart at the pads). Once closed, the pads press home
  // (`pose.squeeze`) and the palm's lamp turns from open to held.
  const Q t = pose.tool;
  const V g = pose.grip;
  const auto tl = [&](float x, float y, float z) { return g + rot(t, {x * m, y * m, z * m}); };
  const V w = pose.wristAt;
  const float wy = view::kRobotWristLocal[1];
  const V palmTop = tl(0, wy, -.069f);
  put(K::Gripper, "rig.robot.flange", w + view::normalize(palmTop - w) * (.03f * m), quatZTo(palmTop - w), {.07f, .07f, .012f});
  put.tube(K::Gripper, "rig.robot.post", w, palmTop, .032f);
  put(K::Gripper, "rig.robot.palm", tl(0, -.04f, -.062f), t, {.12f, .18f, .014f});
  // Two mount plates under the slab's rim, inboard of the tab: the slab sits on them.
  for (const float s : {-1.0f, 1.0f}) {
    put(K::Gripper, "rig.robot.plate", tl(s * .04f, -.085f, -.006f), t, {.05f, .08f, .012f});
    put.tube(K::Gripper, "rig.robot.post", tl(s * .04f, -.085f, -.055f), tl(s * .04f, -.085f, -.012f), .016f);
  }
  const float half = pose.jaw * .5f / m;
  const float padThick = .005f - .0015f * pose.squeeze;
  for (const float s : {-1.0f, 1.0f}) {
    put(K::Gripper, "rig.robot.pad", tl(0, s * (half + padThick * .5f), -.03f), t, {.07f, padThick, .045f});
    put(K::Gripper, "rig.robot.jaw", tl(0, s * (half + padThick + .006f), -.03f), t, {.075f, .012f, .06f});
    put(K::Gripper, "rig.robot.finger", tl(0, s * (half + padThick + .012f + .0055f), -.042f), t, {.03f, .011f, .056f});
  }
  const V lampAt = tl(0, -.105f, -.052f);
  if (pose.power > .001f && pose.squeeze < .999f)
    put(K::Led, "rig.robot.lamp", lampAt, t, {.02f, .02f, .004f}, pose.power * (1 - pose.squeeze));
  if (pose.squeeze > .001f) put(K::Led, "rig.robot.lamp.held", lampAt, t, {.02f, .02f, .004f}, pose.squeeze);
  return out;
}

std::vector<RigPiece> appendDockLight(InstanceSet& set, const LabScene& lab, const view::Vec3& dock,
                                      float heading, float labScale, float power, int group) {
  std::vector<RigPiece> out;
  const float m = kCellsPerMetre * labScale;
  const Put put{set, lab, m, group, out};
  const V f{std::cos(heading), std::sin(heading), 0};
  // The charger post's lamp, at the robot's tail: the colour the robot's strip answers with.
  const V at = dock - f * (.395f * m) + V{0, 0, .215f * m};
  if (power > 0.001f) put(RigPiece::Kind::Led, "rig.dock.led", at, kId, {.05f, .05f, .012f}, power);
  if (power < .999f)
    put(RigPiece::Kind::Led, "rig.dock.led.standby", at, kId, {.05f, .05f, .012f}, (1 - power) * .6f);
  return out;
}

std::vector<RigPiece> appendDockPad(InstanceSet& set, const LabScene& lab, const view::Vec3& dock,
                                    float heading, float labScale, int group) {
  std::vector<RigPiece> out;
  const float m = kCellsPerMetre * labScale;
  const Put put{set, lab, m, group, out};
  const V f{std::cos(heading), std::sin(heading), 0};
  const Q q = yaw(heading);
  put(RigPiece::Kind::Led, "dock.pad", dock + V{0, 0, .006f * m}, q, {.80f, .60f, .012f});
  put(RigPiece::Kind::Led, "dock.charger", dock - f * (.395f * m) + V{0, 0, .1f * m}, q,
      {.08f, .16f, .20f});
  return out;
}

}  // namespace cb::render
