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
