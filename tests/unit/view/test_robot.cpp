// SPDX-License-Identifier: GPL-3.0-or-later
// M26.8: the robot arm's pure maths - inverse kinematics with joint limits, and the
// robot's timeline as a function of the slab's path time.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include "view/robot.hpp"

using namespace cb::view;
using Catch::Approx;

TEST_CASE("the arm's inverse kinematics puts the wrist where it was asked and keeps its links",
          "[unit][view][robot]") {
  const float m = 20;
  const Vec3 chassis{3, -2, 0};
  for (const float heading : {0.0f, 1.2f, -2.5f, 3.0f}) {
    const Vec3 shoulder = shoulderPoint(chassis, heading, m);
    for (const Vec3 d : {Vec3{.5f, .2f, .2f}, Vec3{-.4f, .3f, .5f}, Vec3{.1f, -.6f, .3f},
                         Vec3{.6f, .3f, .1f}, Vec3{-.2f, -.2f, .6f}}) {
      const Vec3 want = shoulder + d * m;
      CAPTURE(heading, d.x, d.y, d.z);
      const auto s = solveArm(chassis, heading, want, m);
      REQUIRE(s.ok);
      const auto a = armPoints(chassis, heading, s.turret, s.shoulder, s.elbow, m);
      CHECK(length(a.wrist - want) < 1e-3f * m);
      // A bone does not stretch.
      CHECK(length(a.elbow - a.shoulder) == Approx(kRobotUpperArm * m).margin(static_cast<double>(m) * 1e-3));
      CHECK(length(a.wrist - a.elbow) == Approx(kRobotForearm * m).margin(static_cast<double>(m) * 1e-3));
      // Joint limits.
      CHECK(std::abs(s.turret) <= kRobotTurretLimit);
      CHECK(s.shoulder >= kRobotShoulderMin);
      CHECK(s.shoulder <= kRobotShoulderMax);
      CHECK(s.elbow >= kRobotElbowMin);
      CHECK(s.elbow <= kRobotElbowMax);
      // The elbow is below the line from the shoulder to the wrist (it bends up to the
      // slab, never over the top of it).
      const Vec3 chord = a.wrist - a.shoulder;
      const Vec3 e = a.elbow - a.shoulder;
      const float side = (e.z * std::hypot(chord.x, chord.y) -
                          std::hypot(e.x, e.y) * chord.z);
      CHECK(side <= 1e-3f * m * m);
    }
  }
}

TEST_CASE("a wrist out of reach is flagged and clamped, never stretched",
          "[unit][view][robot]") {
  const float m = 20;
  const Vec3 chassis{0, 0, 0};
  const Vec3 shoulder = shoulderPoint(chassis, 0, m);
  const auto far = solveArm(chassis, 0, shoulder + Vec3{3.0f * m, 0, 0}, m);
  CHECK_FALSE(far.ok);
  const auto a = armPoints(chassis, 0, far.turret, far.shoulder, far.elbow, m);
  CHECK(length(a.elbow - a.shoulder) == Approx(kRobotUpperArm * m).margin(static_cast<double>(m) * 1e-3));
  CHECK(length(a.wrist - a.elbow) == Approx(kRobotForearm * m).margin(static_cast<double>(m) * 1e-3));
  CHECK(length(a.wrist - a.shoulder) <= (kRobotUpperArm + kRobotForearm) * m);
  const auto near = solveArm(chassis, 0, shoulder + Vec3{0.01f, 0, 0}, m);
  CHECK_FALSE(near.ok);
}

namespace {
SlabPathSpec path() {
  SlabPathSpec s;
  s.bayCentre = {47.4f, 20.3f, 5.f};
  s.bayQuat = {-.5f, .5f, .5f, .5f};
  s.pickCentre = {29.f, 20.3f, 5.f};
  s.hangCentre = {0, 0, 0};
  s.departure = 0;
  s.yokeBelow = kSlabBelowFace + .7f;
  s.railZ = 28.2f;
  s.liftZ = 3.f;
  s.floorZ = -21.f;
  return s;
}
}  // namespace

TEST_CASE("the robot starts docked and folded, and ends seated on its play position",
          "[unit][view][robot]") {
  const auto p = path();
  const auto plan = planRobot(p, {38.f, 22.f, p.floorZ}, std::numbers::pi_v<float>, 4.4f, 9.f, 20);
  SlabPose pose = slabDeploy(p, -kRobotApproachSeconds - 1, 1);
  const auto docked = robotPose(plan, pose);
  CHECK(docked.chassis.x == Approx(plan.dock.x));
  CHECK(docked.chassis.y == Approx(plan.dock.y));
  CHECK(docked.heading == Approx(plan.dockHeading));
  CHECK(docked.wheelRoll == Approx(0).margin(1e-6));
  CHECK(docked.power == Approx(0).margin(1e-6));
  CHECK(docked.jaw <= kRobotJawFolded * 20 + 1e-4f);
  const auto done = robotPose(plan, slabDeploy(p, 100, 1));
  CHECK(done.chassis.x == Approx(plan.play.x).margin(1e-3));
  CHECK(done.chassis.y == Approx(plan.play.y).margin(1e-3));
  CHECK(done.power == Approx(1));
  CHECK(done.held);
}

TEST_CASE("the wheels turn by the distance rolled over their radius", "[unit][view][robot]") {
  const auto p = path();
  const float m = 20;
  const auto plan = planRobot(p, {38.f, 22.f, p.floorZ}, std::numbers::pi_v<float>, 4.4f, 9.f, m);
  Vec3 last = plan.dock;
  double rolled = 0;
  for (int i = 0; i <= static_cast<int>((kSlabLockSeconds + kRobotApproachSeconds) * 240); ++i) {
    const float t = -kRobotApproachSeconds + static_cast<float>(i) / 240;
    const auto r = robotPose(plan, slabDeploy(p, t, 1));
    rolled += static_cast<double>(std::hypot(r.chassis.x - last.x, r.chassis.y - last.y));
    last = r.chassis;
    CAPTURE(t);
    CHECK(static_cast<double>(r.wheelRoll) * static_cast<double>(kRobotWheelRadius * m) ==
          Approx(rolled).epsilon(0.01).margin(0.01));
  }
  CHECK(rolled > 10);  // it really went from the dock to the play position
}

TEST_CASE("M35: a carried slab held high never has the arm's elbow ahead of the wrist, under the stack",
          "[unit][view][robot]") {
  // The relayout's hand stands behind the grip, facing it. For a grip high above the shoulder the
  // elbow, which bends below the line to the wrist, would swing forward under the slabs; the
  // chassis stands farther back so the elbow stays behind the grip.
  const float m = 20;
  const auto p = path();
  const auto plan = planRobot(p, {38.f, 22.f, p.floorZ}, std::numbers::pi_v<float>, 4.4f, 9.f, m);
  const std::array<float, 4> upright{0, 0, 0, 1};
  const Vec3 playWrist = p.hangCentre + gripLocal(plan.depth, m) + Vec3{0, kRobotWristLocal[1] * m, kRobotWristLocal[2] * m};
  // A slab whose wrist is `rise` metres above the play wrist.
  const auto slabFor = [&](float rise) {
    SlabPose slab;
    slab.quat = upright;
    slab.centre = p.hangCentre + Vec3{0, 0, rise * m};
    slab.tracked = true;
    return slab;
  };
  for (const float rise : {0.15f, 0.2f, 0.3f, 0.4f, 0.5f}) {
    const auto r = robotPose(plan, slabFor(rise));
    CAPTURE(rise, r.chassis.y, r.shoulderAt.y, r.elbowAt.y, r.wristAt.y);
    CHECK(r.reachable);
    // The slab's back edge is +y: the chassis stands there, so the elbow is at least as far back
    // (+y) as the wrist.
    CHECK(r.elbowAt.y >= r.wristAt.y + (rise >= 0.2f ? 0.05f : 0.0f) * m);
    CHECK(length(r.wristAt - r.elbowAt) == Approx(kRobotForearm * m).margin(static_cast<double>(m) * 1e-3));
  }
  // At the play height the standoff is the working one (the pose a relayout ends on), and the
  // blend between is smooth: no step in the chassis for a small rise.
  const auto at = robotPose(plan, slabFor(0.0f));
  CHECK(at.chassis.y - at.wristAt.y == Approx(kRobotStandoff * m).margin(0.02 * static_cast<double>(m)));
  CHECK(at.wristAt.z == Approx(playWrist.z).margin(0.05 * static_cast<double>(m)));
  float last = at.chassis.y;
  for (float rise = 0.01f; rise <= 0.5f; rise += 0.01f) {
    const auto r = robotPose(plan, slabFor(rise));
    CAPTURE(rise);
    CHECK(std::abs(r.chassis.y - last) <= 0.12f * m);
    last = r.chassis.y;
  }
}

TEST_CASE("M35 round 2: a tracked chassis can keep to its side of a turned slab and stand back as the relayout asks",
          "[unit][view][robot]") {
  const float m = 20;
  const auto p = path();
  const auto plan = planRobot(p, {38.f, 22.f, p.floorZ}, std::numbers::pi_v<float>, 4.4f, 9.f, m);
  const float half = std::numbers::pi_v<float> / 4;  // a quarter turn about +z
  SlabPose slab;
  slab.quat = {0, 0, std::sin(half), std::cos(half)};
  slab.centre = p.hangCentre;
  slab.tracked = true;
  // Following the slab: the chassis stands behind its turned back edge, that is along the x axis.
  const auto follows = robotPose(plan, slab);
  CHECK(std::abs(follows.chassis.x - follows.wristAt.x) > 0.3f * m);
  // Keeping to its side: it stays behind the slab's place at rest, along +y, whatever the turn.
  slab.fixedSide = true;
  const auto keeps = robotPose(plan, slab);
  CHECK(std::abs(keeps.chassis.x - keeps.wristAt.x) < 0.1f * m);
  CHECK(keeps.chassis.y - keeps.wristAt.y == Approx(kRobotStandoff * m).margin(0.05 * static_cast<double>(m)));
  CHECK(keeps.reachable);
  // The stand-back a relayout sets is added to the working standoff, and held back by the reach where the arm
  // cannot go so far (the grip high over the shoulder): never an unreachable pose.
  slab.standBack = 0.2f * m;
  const auto back = robotPose(plan, slab);
  CHECK(back.chassis.y - back.wristAt.y == Approx((kRobotStandoff + 0.2f) * m).margin(0.05 * static_cast<double>(m)));
  CHECK(back.reachable);
  slab.centre.z += 0.5f * m;
  slab.standBack = 0.6f * m;
  const auto high = robotPose(plan, slab);
  CHECK(high.reachable);
  CHECK(high.chassis.y - high.wristAt.y < (kRobotStandoff + 0.6f) * m);
}

// M32: natural motion. The pose keeps its old fields; these are the new ones - the body's lean,
// the sensor head's look, the grip's squeeze and the idle motion - and the easing of the old.
namespace {
constexpr float kFrame = 1.0f / 60;
RobotPose poseAt(const RobotPlan& plan, const SlabPathSpec& p, float t) {
  return robotPose(plan, slabDeploy(p, t, 1));
}
float degrees(float r) { return r * 180 / std::numbers::pi_v<float>; }
}  // namespace

TEST_CASE("M32: every joint and the chassis ease in and out: nothing starts or stops with a step",
          "[unit][view][robot][m32]") {
  const auto p = path();
  const float m = 20;
  const auto plan = planRobot(p, {38.f, 22.f, p.floorZ}, std::numbers::pi_v<float>, 4.4f, 9.f, m);
  const auto speeds = [&](float t) {
    const auto a = poseAt(plan, p, t), b = poseAt(plan, p, t + kFrame);
    return std::array<float, 5>{std::abs(b.turret - a.turret) / kFrame, std::abs(b.shoulder - a.shoulder) / kFrame,
                                std::abs(b.elbow - a.elbow) / kFrame,
                                std::hypot(b.chassis.x - a.chassis.x, b.chassis.y - a.chassis.y) / m / kFrame,
                                std::abs(b.jaw - a.jaw) / m / kFrame};
  };
  // The first frame of the unfold and the roll: joints under 0.01 rad/s, the chassis under 2 mm/s.
  for (const float t : {kRobotUnfoldStart, kRobotRollStart}) {
    const auto s = speeds(t);
    CAPTURE(t, s[0], s[1], s[2], s[3]);
    CHECK(s[0] <= .01f);
    CHECK(s[1] <= .01f);
    CHECK(s[2] <= .01f);
    CHECK(s[3] <= .002f);
  }
  // The last frame of the unfold and of the roll likewise: the arrival is an ease, not a stop.
  {
    const auto s = speeds(kRobotUnfoldEnd - kFrame);
    CAPTURE(s[0], s[1], s[2]);
    CHECK(s[0] <= .01f);
    CHECK(s[1] <= .01f);
    CHECK(s[2] <= .01f);
    const auto r = speeds(kRobotRollEnd - kFrame);
    CHECK(r[3] <= .002f);
  }
  // The jaws: closing starts and ends gently (under 3 mm/s in the first and last frame, a
  // thirtieth of the mean closing speed).
  CHECK(speeds(kRobotJawCloseStart)[4] <= .003f);
  CHECK(speeds(kRobotJawCloseEnd - kFrame)[4] <= .003f);
  // And the three joints finish together: all three are at their final angle at the unfold's end.
  const auto end = poseAt(plan, p, kRobotUnfoldEnd), later = poseAt(plan, p, kRobotUnfoldEnd + .02f);
  CHECK(std::abs(end.turret - later.turret) <= 2e-3f);
  CHECK(std::abs(end.shoulder - later.shoulder) <= 2e-3f);
  CHECK(std::abs(end.elbow - later.elbow) <= 2e-3f);
}

TEST_CASE("M32: the body leans with its acceleration, within 2.5 degrees, continuous, and settles",
          "[unit][view][robot][m32]") {
  const auto p = path();
  const float m = 20;
  const auto plan = planRobot(p, {38.f, 22.f, p.floorZ}, std::numbers::pi_v<float>, 4.4f, 9.f, m);
  // Docked: level.
  const auto docked = poseAt(plan, p, -kRobotApproachSeconds - 1);
  CHECK(docked.leanPitch == Approx(0).margin(1e-6));
  CHECK(docked.leanRoll == Approx(0).margin(1e-6));
  float peak = 0, step = 0, moved = 0;
  double agree = 0;
  auto last = poseAt(plan, p, -kRobotApproachSeconds);
  Vec3 lastV{};
  for (float t = -kRobotApproachSeconds + kFrame; t <= kSlabLockSeconds + 2; t += kFrame) {
    const auto r = poseAt(plan, p, t);
    peak = std::max({peak, std::abs(r.leanPitch), std::abs(r.leanRoll)});
    step = std::max({step, std::abs(r.leanPitch - last.leanPitch), std::abs(r.leanRoll - last.leanRoll)});
    // Inertia: the body tilts against the acceleration - the nose dips (pitch > 0) when the chassis
    // accelerates backwards along its heading. Measured as a correlation over the whole move,
    // because a sprung body lags and overshoots its input.
    const Vec3 v = (r.chassis - last.chassis) * (1 / kFrame / m);
    const Vec3 a = (v - lastV) * (1 / kFrame);
    const float forward = a.x * std::cos(r.heading) + a.y * std::sin(r.heading);
    agree += static_cast<double>(-forward * r.leanPitch);
    moved = std::max(moved, std::abs(r.leanPitch));
    lastV = v;
    last = r;
  }
  CAPTURE(degrees(peak), degrees(step), agree);
  CHECK(degrees(peak) <= kRobotLeanMaxDegrees);
  CHECK(degrees(peak) >= 0.4f);  // it is visible, not a rounding error
  CHECK(degrees(step) <= 0.25f);  // no snap between frames
  CHECK(agree > 0);
  // Settling: by the time the jaws start to close (0.15 s after the roll off the dock has
  // ended, before the tow starts) the swing has decayed below half the roll's peak, and once
  // seated the body is level again.
  float rollPeak = 0;
  for (float t = kRobotRollStart; t <= kRobotRollEnd; t += kFrame)
    rollPeak = std::max(rollPeak, std::abs(poseAt(plan, p, t).leanPitch));
  CHECK(rollPeak > 0);
  CHECK(std::abs(poseAt(plan, p, kRobotJawCloseStart).leanPitch) <= 0.5f * rollPeak);
  CHECK(degrees(std::abs(poseAt(plan, p, kSlabLockSeconds + 1.5f).leanPitch)) <= 0.2f);
  CHECK(degrees(std::abs(poseAt(plan, p, kSlabLockSeconds + 1.5f).leanRoll)) <= 0.2f);
  // A relayout's tracked robot has no ground track to lean on: level.
  SlabPose tracked;
  tracked.quat = {0, 0, 0, 1};
  tracked.centre = p.hangCentre;
  tracked.tracked = true;
  CHECK(robotPose(plan, tracked).leanPitch == 0);
}

TEST_CASE("M32: the head looks at its hand asleep, leads the hand to the slab, and watches the grip",
          "[unit][view][robot][m32]") {
  const auto p = path();
  const float m = 20;
  // Docked facing the rack, as the lab's robot is (the bay is at +x of this dock): the
  // shipped layouts' turn rate is held by the render test over every variant.
  const auto plan = planRobot(p, {38.f, 22.f, p.floorZ}, 0.0f, 4.4f, 9.f, m);
  const auto angleTo = [](const RobotPose& r, const Vec3& at) {
    const Vec3 d = normalize(at - r.headAt);
    return std::acos(std::clamp(dot(d, r.look), -1.0f, 1.0f));
  };
  // The head sits on the shoulder block, above the shoulder, and its look is a unit vector.
  const auto docked = poseAt(plan, p, -kRobotApproachSeconds - 1);
  CHECK(docked.headAt.z > docked.shoulderAt.z);
  CHECK(length(docked.headAt - docked.shoulderAt) <= .15f * m);
  CHECK(length(docked.look) == Approx(1).margin(1e-4));
  // Asleep it looks at its own folded hand.
  CHECK(angleTo(docked, docked.grip) <= .02f);
  // Anticipation: before the approach is out the head is already on the slab's handle,
  // ahead of the hand, which is still unfolding (a hand's breadth or more away).
  const auto early = poseAt(plan, p, kRobotUnfoldStart + kRobotLookLead);
  const auto seated = poseAt(plan, p, 0);
  CHECK(angleTo(early, seated.grip) <= .02f);
  CHECK(length(early.grip - seated.grip) > .08f * m);
  // Reaching and holding: the head is on the grip point.
  for (const float t : {kRobotUnfoldEnd, 0.2f, 1.0f, 3.0f, 5.0f, kSlabLockSeconds + 1}) {
    const auto r = poseAt(plan, p, t);
    CAPTURE(t);
    CHECK(angleTo(r, r.grip) <= .02f);
  }
  // Continuous: no frame turns the head more than 6 degrees.
  auto last = docked;
  float turn = 0, turnAt = 0;
  for (float t = -kRobotApproachSeconds; t <= kSlabLockSeconds; t += kFrame) {
    const auto r = poseAt(plan, p, t);
    const float step = std::acos(std::clamp(dot(r.look, last.look), -1.0f, 1.0f));
    if (step > turn) {
      turn = step;
      turnAt = t;
    }
    last = r;
  }
  CAPTURE(turnAt);
  CHECK(degrees(turn) <= 6.0f);
  // A tracked slab: the head watches the grip too.
  SlabPose tracked;
  tracked.quat = {0, 0, 0, 1};
  tracked.centre = p.hangCentre;
  tracked.tracked = true;
  const auto tr = robotPose(plan, tracked);
  CHECK(angleTo(tr, tr.grip) <= .02f);
}

TEST_CASE("M32: the grip seats the slab - the pads squeeze once the jaws have closed - and the idle motion is small and periodic",
          "[unit][view][robot][m32]") {
  const auto p = path();
  const float m = 20;
  const auto plan = planRobot(p, {38.f, 22.f, p.floorZ}, std::numbers::pi_v<float>, 4.4f, 9.f, m);
  CHECK(poseAt(plan, p, kRobotJawCloseStart).squeeze == 0);
  CHECK(poseAt(plan, p, kRobotJawCloseEnd).squeeze == Approx(0).margin(1e-6));
  CHECK(poseAt(plan, p, kRobotJawCloseEnd + kRobotSqueezeSeconds).squeeze == Approx(1));
  CHECK(poseAt(plan, p, kSlabLockSeconds).squeeze == 1);
  float last = -1;
  for (float t = kRobotJawCloseEnd; t <= kRobotJawCloseEnd + kRobotSqueezeSeconds; t += .01f) {
    const float s = poseAt(plan, p, t).squeeze;
    CHECK(s >= last - 1e-6f);
    CHECK(s >= 0);
    CHECK(s <= 1);
    last = s;
  }
  // The jaws themselves do not move while the pads press: the gap is the tab's throughout.
  CHECK(poseAt(plan, p, kRobotJawCloseEnd + .1f).jaw == Approx(kRobotTabWidth * m).margin(1e-4));
  // Idle: a slow breath on the lamp (0..1) and a servo scan of a few degrees, one period.
  float pulseLo = 1, pulseHi = 0, yaw = 0, pitch = 0;
  for (float t = 0; t <= kRobotIdlePeriod; t += .05f) {
    const auto i = robotIdle(t);
    pulseLo = std::min(pulseLo, i.pulse);
    pulseHi = std::max(pulseHi, i.pulse);
    yaw = std::max(yaw, std::abs(i.scanYaw));
    pitch = std::max(pitch, std::abs(i.scanPitch));
    const auto j = robotIdle(t + kRobotIdlePeriod);
    CHECK(j.pulse == Approx(i.pulse).margin(1e-4));
    CHECK(j.scanYaw == Approx(i.scanYaw).margin(1e-4));
    CHECK(j.scanPitch == Approx(i.scanPitch).margin(1e-4));
  }
  CHECK(pulseLo >= 0);
  CHECK(pulseLo <= .1f);
  CHECK(pulseHi >= .9f);
  CHECK(pulseHi <= 1);
  CHECK(degrees(yaw) <= 4.0f);
  CHECK(degrees(yaw) >= 1.0f);
  CHECK(degrees(pitch) <= 3.0f);
  CHECK(degrees(pitch) >= 0.5f);
}

TEST_CASE("a bracket telescopes out before the grip, ends on its slab's handle and stays there",
          "[unit][view][robot][bracket]") {
  const float m = 20;
  RobotPose robot;
  robot.grip = {1, 2, 3};
  robot.tool = {0, 0, 0, 1};
  SlabPose slab;
  slab.centre = {5, 2, 3};
  slab.quat = {0, 0, 0, 1};
  const std::array<float, 4> bay{0, 0, 0, 1};
  const Vec3 tab = tabBottom(bay, 8, 8, slab, m);
  // The handle's foot: the grip point (underside, inset from the back edge) and the drop.
  CHECK(tab.z == Approx(slab.centre.z - kSlabHalfThickness - kRobotTabDrop * m));
  CHECK(tab.y == Approx(slab.centre.y + 4 - kRobotTabInset * m));
  // Retracted before the reach starts, closed from its end, monotone between.
  CHECK(bracketReach(kBracketReachStart - 0.3f, false) == 0.0f);
  CHECK(bracketReach(kBracketReachEnd, false) == Approx(1.0f));
  CHECK(bracketReach(kRobotJawCloseEnd, false) == Approx(1.0f));
  float last = 0;
  for (float p = kBracketReachStart; p <= kBracketReachEnd; p += 0.01f) {
    CHECK(bracketReach(p, false) >= last);
    last = bracketReach(p, false);
  }
  CHECK(bracketReach(-5, true) == 1.0f);  // a relayout never retracts it
  for (const float p : {-1.2f, -0.5f, 0.0f, 3.0f, 6.75f}) {
    slab.pathTime = p;
    for (int i = 0; i < 3; ++i) {
      const auto b = bracketOf(robot, slab, tab, i, 3, m);
      CHECK(b.root.z < robot.grip.z);  // the clip hangs under the palm, past the slab's back edge
      if (p >= kBracketReachEnd) {
        CHECK(b.attached());
        CHECK(length(b.tip - tab) < 1e-4f);  // exactly on the handle
      } else {
        // On the way: the tip is on the route, `reach` of the way along it.
        CHECK(b.length <= length(b.out - b.root) + length(b.foot - b.out) + length(b.head - b.foot) + length(b.tip - b.head) + 1e-3f);
      }
      if (p <= kBracketReachStart) CHECK(length(b.tip - b.root) < 1e-4f);
    }
  }
  // The clips sit side by side on the palm, a pitch apart, none past its ends.
  const auto r0 = bracketRoot(robot, 0, 3, m), r1 = bracketRoot(robot, 1, 3, m),
             r2 = bracketRoot(robot, 2, 3, m);
  CHECK(r1.x - r0.x == Approx(kBracketPitch * m));
  CHECK(r2.x - r1.x == Approx(kBracketPitch * m));
  CHECK(std::abs(bracketRoot(robot, 0, 9, m).x - robot.grip.x) <= 0.05f * m + 1e-4f);
  CHECK(std::abs(bracketRoot(robot, 8, 9, m).x - robot.grip.x) <= 0.05f * m + 1e-4f);
  // The rod runs low from the clip, climbs behind the handle (outside the slab's back edge)
  // and comes in at the handle's height; the climb is never over the slab.
  slab.pathTime = 3;
  const auto b = bracketOf(robot, slab, tab, 0, 1, m);
  CHECK(b.foot.z == Approx(b.root.z));
  CHECK(b.head.z == Approx(tab.z));
  CHECK(b.foot.x == Approx(tab.x));
  CHECK(b.foot.y == Approx(tab.y + kBracketBehindMetres * m));
  CHECK(b.head.y > slab.centre.y + 4);  // behind the slab's back edge (depth 8)
}

TEST_CASE("a slab set down beyond the head's telescope stands on a post, which is fully down before the rod lets go",
          "[view][robot][bracket]") {
  const float m = 20;
  const float limit = (kBracketMaxMetres - kBracketBandMetres) * m;
  RobotPose robot;
  robot.grip = {0, 0, 40};
  robot.tool = {0, 0, 0, 1};
  SlabPose slab;
  slab.quat = {0, 0, 0, 1};
  slab.clamped = true;  // set down
  BracketHold hold;
  hold.floorZ = 0;
  float lastReach = 2;
  for (float away = 0.05f; away <= 2.4f; away += 0.01f) {
    const Vec3 tab{away * m, 0, 38};
    const auto rod = bracketOf(robot, slab, tab, 0, 1, m, hold);  // by the slab's own state
    CAPTURE(away);
    // Whatever the distance, a set-down slab is held: by its rod, or by its post standing in full.
    CHECK(rod.held());
    if (rod.route > limit) {
      CHECK(rod.stand == 1.0f);
      CHECK(rod.length <= kBracketMaxMetres * m + 1e-3f);
      // The rod only ever gives way as the route grows, and is gone at the end of the band.
      CHECK(rod.reach <= lastReach + 1e-5f);
      if (rod.route > kBracketMaxMetres * m) CHECK(rod.reach == 0.0f);
      // The post stands on the floor in line with the handle's climb; its arm holds the handle.
      CHECK(rod.post.z == Approx(hold.floorZ));
      CHECK(rod.climb.z == Approx(tab.z));
      CHECK(rod.post.x == Approx(rod.climb.x));
      CHECK(rod.post.y == Approx(rod.climb.y));
      CHECK(length(rod.in - tab) < 1e-4f);
    } else {
      CHECK(rod.stand == 0.0f);
      CHECK(rod.attached());
      CHECK(length(rod.tip - tab) < 1e-4f);
    }
    lastReach = rod.reach;
  }
  // A post coming down (a relayout plans it) is not yet a holder: the rod holds meanwhile, and
  // the post telescopes down from the handle's height.
  const Vec3 tab{0.5f * m, 0, 38};
  hold.stand = 0.5f;
  const auto coming = bracketOf(robot, slab, tab, 0, 1, m, hold);
  CHECK(coming.stand == 0.5f);
  CHECK(coming.attached());
  CHECK(coming.post.z == Approx((tab.z + hold.floorZ) * .5f));
  hold.stand = 0.0f;
  CHECK(bracketOf(robot, slab, {2.0f * m, 0, 38}, 0, 1, m, hold).stand == 0.0f);
  // A slab that is moving is never on a post (it would drag it across the floor): by itself it
  // has none, and a rod is as long as its route.
  slab.clamped = false;
  slab.tracked = true;
  hold.stand = -1;
  const auto flying = bracketOf(robot, slab, {1.0f * m, 0, 38}, 0, 1, m, hold);
  CHECK(flying.stand == 0.0f);
  CHECK(flying.attached());
  // Without a floor there is no post.
  slab.clamped = true;
  slab.tracked = false;
  CHECK(bracketOf(robot, slab, {2.0f * m, 0, 38}, 0, 1, m).stand == 0.0f);
  // A slab still in its bay is reached into, never stood.
  slab.clamped = false;
  slab.pathTime = kBracketReachStart;
  hold.stand = -1;
  CHECK(bracketOf(robot, slab, {2.0f * m, 0, 38}, 0, 1, m, hold).stand == 0.0f);
  // The jaws taking a slab draw its rod in.
  slab.tracked = true;
  hold.support = 0.0f;
  const auto held = bracketOf(robot, slab, {0.4f * m, 0, 38}, 0, 1, m, hold);
  CHECK(held.reach == 0.0f);
  CHECK(held.stand == 0.0f);
}
