// SPDX-License-Identifier: GPL-3.0-or-later
// M26.8: the robot arm's pure maths - inverse kinematics with joint limits, and the
// robot's timeline as a function of the slab's path time.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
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

TEST_CASE("a route beyond the head's telescope is carried by a floor stand, the rod giving way smoothly",
          "[view][robot][bracket]") {
  const float m = 20;
  RobotPose robot;
  robot.grip = {0, 0, 40};
  robot.tool = {0, 0, 0, 1};
  SlabPose slab;
  slab.quat = {0, 0, 0, 1};
  slab.tracked = true;
  BracketHold hold;
  hold.floorZ = 0;
  float lastRod = -1, lastStand = -1;
  for (float away = 0.05f; away <= 2.0f; away += 0.01f) {
    const Vec3 tab{away * m, 0, 38};
    const auto b = bracketOf(robot, slab, tab, 0, 1, m, hold);
    // Whatever the distance, the rod never runs past the telescope and the handle is held in full.
    CHECK(b.length <= kBracketMaxMetres * m + 1e-3f);
    CHECK(b.held());
    CHECK(b.reach + b.stand == Approx(1.0f).margin(1e-4));
    // The rod only ever gives way as the route grows and the stand only ever rises.
    if (lastStand >= 0) CHECK(b.stand >= lastStand - 1e-5f);
    lastStand = b.stand;
    if (away > 1.2f) {
      CHECK(b.stand == Approx(1.0f));
      CHECK(b.length < 1e-3f * m);
      // The post stands on the floor, in line with the handle's climb, and rises to its height.
      CHECK(b.post.z == Approx(hold.floorZ));
      CHECK(b.climb.z == Approx(tab.z));
      CHECK(b.post.x == Approx(b.climb.x));
      CHECK(b.post.y == Approx(b.climb.y));
    }
    if (away < 0.4f) CHECK(b.stand == 0.0f);
    lastRod = b.length;
  }
  CHECK(lastRod >= 0);
  // Without a floor there is no stand: a rod is as long as its route (a unit test's bracket).
  const auto far = bracketOf(robot, slab, {2.0f * m, 0, 38}, 0, 1, m);
  CHECK(far.stand == 0.0f);
  CHECK(far.attached());
  // A slab still in its bay is reached into, never stood.
  slab.tracked = false;
  slab.pathTime = kBracketReachStart;
  CHECK(bracketOf(robot, slab, {2.0f * m, 0, 38}, 0, 1, m, hold).stand == 0.0f);
  // The jaws taking a slab draw its rod and stand in, and the stand and the rod give it back.
  slab.tracked = true;
  hold.support = 0.0f;
  const auto held = bracketOf(robot, slab, {0.4f * m, 0, 38}, 0, 1, m, hold);
  CHECK(held.reach == 0.0f);
  CHECK(held.stand == 0.0f);
}
