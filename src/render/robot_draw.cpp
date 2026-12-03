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
  /// A round tube (the cylinder template, its axis local z) from `a` to `b`, `dia` metres across.
  void tube(RigPiece::Kind kind, std::string_view name, const V& a, const V& b, float dia) const {
    const V d = b - a;
    const float l = view::length(d) / m;
    if (l < 1e-5f) return;
    (*this)(kind, name, (a + b) * .5f, quatZTo(d), {dia, dia, l});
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
                                  const view::RobotPose& pose, float labScale, int group) {
  std::vector<RigPiece> out;
  const float m = kCellsPerMetre * labScale;
  const Put put{set, lab, m, group, out};
  using K = RigPiece::Kind;
  const V c = pose.chassis;
  const Q body = yaw(pose.heading);
  const V f = rot(body, {1, 0, 0}), l = rot(body, {0, 1, 0}), up{0, 0, 1};
  const auto at = [&](float fx, float ly, float z) { return c + f * (fx * m) + l * (ly * m) + up * (z * m); };

  // The chassis: a low rounded body between the wheels, with a status strip on its front
  // and sides (the LED answers the dock's).
  const float cz = (view::kRobotChassisBottom + view::kRobotChassisTop) * .5f;
  put(K::Chassis, "rig.robot.chassis", at(0, 0, cz), body,
      {2 * view::kRobotChassisHalfX, 2 * view::kRobotChassisHalfY,
       view::kRobotChassisTop - view::kRobotChassisBottom});
  // A contact shadow on the floor: the robot is grounded wherever it rolls.
  put(K::Chassis, "rig.robot.shadow", at(0, 0, .002f), body, {.76f, .52f, .004f});
  const float standby = 1 - pose.power;
  const auto led = [&](const V& centre, const V& dims) {
    if (pose.power > 0.001f) put(K::Led, "rig.robot.led", centre, body, dims, pose.power);
    if (standby > 0.001f) put(K::Led, "rig.robot.led.standby", centre, body, dims, standby * .6f);
  };
  const float ledZ = view::kRobotChassisBottom + .095f;
  led(at(view::kRobotChassisHalfX + .002f, 0, ledZ), {.008f, .22f, .014f});
  for (const float s : {-1.0f, 1.0f})
    led(at(.0f, s * (view::kRobotChassisHalfY + .002f), ledZ), {.30f, .008f, .014f});

  // Four wheels: a tyre, a hub and a marker bar that shows the roll; the front pair steers.
  const float r = view::kRobotWheelRadius, wide = view::kRobotWheelWidth;
  for (const float sx : {-1.0f, 1.0f})
    for (const float sy : {-1.0f, 1.0f}) {
      const float steer = sx > 0 ? pose.steer : 0;
      const V centre = at(sx * view::kRobotWheelAxleX, sy * view::kRobotWheelTrack, r);
      // Local z is the cylinder's axle: lay it along the chassis' sideways axis, then spin it.
      const Q lay = qmul(qmul(body, yaw(steer)), axisAngle({1, 0, 0}, std::numbers::pi_v<float> / 2));
      const Q spun = qmul(lay, axisAngle({0, 0, 1}, -pose.wheelRoll));
      put(K::Wheel, "rig.robot.tyre", centre, spun, {2 * r, 2 * r, wide});
      const V side = rot(qmul(body, yaw(steer)), {0, sy, 0});
      put(K::Wheel, "rig.robot.hub", centre + side * (.001f * m), spun,
          {1.3f * r, 1.3f * r, wide + .004f});
      put(K::Wheel, "rig.robot.mark", centre + side * ((wide * .5f + .0015f) * m), spun,
          {1.5f * r, .016f, .004f});
      // The fork that holds the axle: a plate between the wheel and the chassis side.
      put(K::Wheel, "rig.robot.fork", at(sx * view::kRobotWheelAxleX, sy * (view::kRobotWheelTrack - wide * .5f - .008f), r + .02f),
          body, {.05f, .012f, .11f});
    }

  // The turntable and its pedestal; the shoulder block turns with the arm.
  const float top = view::kRobotChassisTop;
  put(K::Turret, "rig.robot.turret", at(view::kRobotTurretX, 0, top + .02f), body, {.26f, .26f, .04f});
  const float pedBottom = top + .04f, pedTop = view::kRobotShoulderZ - .07f;
  put(K::Turret, "rig.robot.pedestal", at(view::kRobotTurretX, 0, (pedBottom + pedTop) * .5f), kId,
      {.11f, .11f, pedTop - pedBottom});
  const V hinge = pose.hinge;
  // The hinge is the arm's plan direction turned a quarter-turn left, so the block's x
  // (along the arm) is the hinge turned a quarter-turn back.
  const Q armYaw = yaw(std::atan2(-hinge.x, hinge.y));
  put(K::Turret, "rig.robot.block", pose.shoulderAt - up * (.045f * m), armYaw, {.10f, .13f, .10f});

  // Shoulder, upper arm, elbow, forearm, wrist.
  const Q across = quatZTo(hinge);
  put(K::Joint, "rig.robot.joint", pose.shoulderAt, across, {.095f, .095f, .12f});
  put(K::Joint, "rig.robot.joint", pose.elbowAt, across, {.08f, .08f, .10f});
  put(K::Link, "rig.robot.link", (pose.shoulderAt + pose.elbowAt) * .5f,
      quatZTo(pose.elbowAt - pose.shoulderAt),
      {.06f, .06f, view::length(pose.elbowAt - pose.shoulderAt) / m});
  const V upper = view::normalize(pose.elbowAt - pose.shoulderAt);
  put(K::Link, "rig.robot.sleeve", pose.shoulderAt + upper * (.20f * m),
      quatZTo(upper), {.085f, .085f, .14f});
  put(K::Link, "rig.robot.link", (pose.elbowAt + pose.wristAt) * .5f,
      quatZTo(pose.wristAt - pose.elbowAt),
      {.05f, .05f, view::length(pose.wristAt - pose.elbowAt) / m});
  const V fore = view::normalize(pose.wristAt - pose.elbowAt);
  put(K::Link, "rig.robot.sleeve", pose.elbowAt + fore * (.18f * m), quatZTo(fore),
      {.07f, .07f, .12f});
  put(K::Joint, "rig.robot.joint", pose.wristAt, across, {.05f, .05f, .06f});

  // The gripper is rigid in the tool's frame: a post up from the wrist to a palm bar, two
  // pillars to the mount plates that touch the slab's underside, and two jaws on the bar
  // that pinch the slab's tab (`pose.jaw` apart).
  const Q t = pose.tool;
  const V g = pose.grip;
  const auto tl = [&](float x, float y, float z) { return g + rot(t, {x * m, y * m, z * m}); };
  const V w = pose.wristAt;
  const float wy = view::kRobotWristLocal[1];
  put.tube(K::Gripper, "rig.robot.post", w, tl(0, wy, -.069f), .032f);
  put(K::Gripper, "rig.robot.palm", tl(0, -.04f, -.062f), t, {.12f, .18f, .014f});
  // Two mount plates under the slab's rim, inboard of the tab: the slab sits on them.
  for (const float s : {-1.0f, 1.0f}) {
    put(K::Gripper, "rig.robot.plate", tl(s * .04f, -.085f, -.006f), t, {.05f, .08f, .012f});
    put.tube(K::Gripper, "rig.robot.post", tl(s * .04f, -.085f, -.055f),
             tl(s * .04f, -.085f, -.012f), .016f);
  }
  const float half = pose.jaw * .5f / m;
  for (const float s : {-1.0f, 1.0f})
    put(K::Gripper, "rig.robot.jaw", tl(0, s * (half + .007f), -.03f), t, {.075f, .014f, .06f});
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
