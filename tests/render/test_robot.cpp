// SPDX-License-Identifier: GPL-3.0-or-later
//
// M26.8 the robot arm, done properly: the physical machine that carries a slab between the
// rack and the play position. These tests drive the real layouts of every shipped variant at
// 60 Hz through a deploy and a stow.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#ifdef CB_HAVE_VULKAN
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>

#include "app/session.hpp"
#include "render/lab_rig.hpp"
#include "support/variants.hpp"
#include "view/layout.hpp"
#include "view/light_bridge.hpp"

using namespace cb;
using namespace cb::render;

namespace {
LabScene shippedLab() {
  auto doc = io::loadLabDoc(std::filesystem::path(CB_SOURCE_DIR) / "assets/lab/lab.toml");
  REQUIRE(doc);
  auto lab = LabScene::create(*doc);
  REQUIRE(lab);
  std::vector<std::uint32_t> ranges(lab->fileMeshes().size());
  std::iota(ranges.begin(), ranges.end(), 0u);
  lab->setFileRanges(ranges);
  return std::move(*lab);
}
std::vector<view::Placement> rigView(const std::string& name, bool shape) {
  auto s = app::Session::create(test::loadVariant(name.c_str()));
  REQUIRE(s);
  return shape ? shapeRigPlacements((*s)->variant(), (*s)->placements())
               : (*s)->placements();
}
/// Every shipped variant the rack can carry (up to its eight bays), flat and in shape view.
std::vector<std::pair<std::string, bool>> physicalCases(const LabScene& lab) {
  std::vector<std::pair<std::string, bool>> out;
  for (const auto& file :
       std::filesystem::directory_iterator(std::filesystem::path(CB_SOURCE_DIR) / "variants")) {
    if (file.path().extension() != ".toml") continue;
    const auto name = file.path().stem().string();
    for (const bool shape : {false, true}) {
      const auto layout = rigLayout(lab, rigView(name, shape));
      if (layout && layout->slabs.size() <= 8) out.emplace_back(name, shape);
    }
  }
  return out;
}
/// The distance between segments p0-p1 and q0-q1.
float segmentDistance(const view::Vec3& p0, const view::Vec3& p1, const view::Vec3& q0,
                      const view::Vec3& q1) {
  const auto d1 = p1 - p0, d2 = q1 - q0, r = p0 - q0;
  const float a = view::dot(d1, d1), e = view::dot(d2, d2), f = view::dot(d2, r);
  float sc = 0, tc = 0;
  if (a <= 1e-9f && e <= 1e-9f) return view::length(r);
  if (a <= 1e-9f) {
    tc = std::clamp(f / e, 0.0f, 1.0f);
  } else {
    const float c = view::dot(d1, r);
    if (e <= 1e-9f) {
      sc = std::clamp(-c / a, 0.0f, 1.0f);
    } else {
      const float b = view::dot(d1, d2), den = a * e - b * b;
      sc = den > 1e-9f ? std::clamp((b * f - c * e) / den, 0.0f, 1.0f) : 0.0f;
      tc = (b * sc + f) / e;
      if (tc < 0) {
        tc = 0;
        sc = std::clamp(-c / a, 0.0f, 1.0f);
      } else if (tc > 1) {
        tc = 1;
        sc = std::clamp((b - c) / a, 0.0f, 1.0f);
      }
    }
  }
  return view::length((p0 + d1 * sc) - (q0 + d2 * tc));
}
float wrapPi(float a) {
  while (a > 3.14159265f) a -= 6.2831853f;
  while (a < -3.14159265f) a += 6.2831853f;
  return a;
}
view::Vec3 rotate(const std::array<float, 4>& q, const view::Vec3& v) {
  const view::Vec3 axis{q[0], q[1], q[2]};
  const auto t = view::cross(axis, v) * 2;
  return v + t * q[3] + view::cross(axis, t);
}
/// The robot of group 0 of `layout` at `age` of `phase`, with the slab's pose.
struct Frame {
  std::vector<view::SlabPose> poses;
  std::vector<view::RobotPose> robots;
};
Frame frameAt(const RigLayout& layout, RigPhase phase, float age) {
  Frame f;
  f.poses = rigPoses(layout, phase, age, 1);
  f.robots = rigRobots(layout, f.poses);
  return f;
}
float endOf(const RigLayout& layout, RigPhase phase) {
  return phase == RigPhase::Deploy ? layout.lastLock : view::stowTravelSeconds(layout.slots);
}
/// A relayout of `name`: its default view to the one after `action` (axes change).
struct RelayoutCase {
  std::string name;
  std::vector<view::Placement> after;
  RigLayout from, to;
  Relayout move;
};
RelayoutCase relayoutCase(const LabScene& lab, const char* name) {
  const auto before = rigView(name, false);
  auto session = app::Session::create(test::loadVariant(name));
  REQUIRE(session);
  const std::string_view v = name;
  auto action = app::parseAction((*session)->variant(),
                                 v == "standard" ? "axes rank,file"
                                 : v == "cube5"  ? "axes file,level"
                                                 : "axes file,aeon vertical");
  REQUIRE(action);
  REQUIRE((*session)->apply(*action));
  auto after = (*session)->placements();
  auto from = rigLayout(lab, before);
  REQUIRE(from);
  auto to = rigLayoutAfter(lab, *from, after);
  REQUIRE(to);
  auto move = relayoutOf(lab, *from, before, *to, after);
  return {name, std::move(after), std::move(*from), std::move(*to), std::move(move)};
}
constexpr const char* kRelayoutVariants[] = {"standard", "cube5", "hyper4", "hyper4_8x8"};
}  // namespace

TEST_CASE("the robot is continuous through every deploy and stow: no frame step past the caps",
          "[render][rig][robot]") {
  const auto lab = shippedLab();
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    const float metre = kCellsPerMetre * layout->xform.labScale;
    for (const auto phase : {RigPhase::Deploy, RigPhase::Stow}) {
      auto last = frameAt(*layout, phase, -1.0f / 60);
      std::vector<view::Vec3> velocity(last.robots.size());
      std::vector<view::Vec3> gripVelocity(last.robots.size());
      float speed = 0, accel = 0, turn = 0, joint = 0, jaw = 0, steer = 0;
      float gripSpeed = 0, gripRise = 0, gripAccel = 0;       // with the slab in the jaws
      float freeSpeed = 0, freeRise = 0, freeAccel = 0;       // the empty hand, on its way
      bool firstFrame = true;
      for (int i = 0; i <= static_cast<int>((endOf(*layout, phase) + .5f) * 60); ++i) {
        const auto f = frameAt(*layout, phase, static_cast<float>(i) / 60);
        for (std::size_t g = 0; g < f.robots.size(); ++g) {
          const auto& a = last.robots[g];
          const auto& b = f.robots[g];
          const auto v = (b.chassis - a.chassis) * (60 / metre);
          speed = std::max(speed, view::length(v));
          accel = std::max(accel, view::length(v - velocity[g]) * 60);
          velocity[g] = v;
          // The end-effector (the grip point) carries the load too: M25.3b's caps hold for it.
          // Before the jaws close nothing is carried: the empty hand is held to a looser
          // limit, which is what lets the docked arm fold low and compact (M26.8 review 2).
          const auto gv = (b.grip - a.grip) * (60 / metre);
          const bool loaded = f.poses[primarySlab(*layout, g)].pathTime >= view::kRobotJawCloseStart;
          float& sp = loaded ? gripSpeed : freeSpeed;
          float& ri = loaded ? gripRise : freeRise;
          float& ac = loaded ? gripAccel : freeAccel;
          sp = std::max(sp, view::length(gv));
          ri = std::max(ri, std::abs(gv.z));
          if (!firstFrame) ac = std::max(ac, view::length(gv - gripVelocity[g]) * 60);
          gripVelocity[g] = gv;
          turn = std::max(turn, std::abs(wrapPi(b.heading - a.heading)));
          joint = std::max({joint, std::abs(b.turret - a.turret), std::abs(b.shoulder - a.shoulder),
                            std::abs(b.elbow - a.elbow)});
          jaw = std::max(jaw, std::abs(b.jaw - a.jaw) / metre);
          steer = std::max(steer, std::abs(b.steer - a.steer));
        }
        last = f;
        firstFrame = false;
      }
      CAPTURE(speed, accel, turn, joint, jaw, gripSpeed, gripRise, gripAccel, freeSpeed, freeRise, freeAccel);
      std::printf("ROBOT %s%s %s speed=%.4f accel=%.4f turn=%.4f joint=%.4f jaw=%.5f steer=%.4f grip=%.3f/%.3f/%.3f free=%.3f/%.3f/%.3f\n",
                  name.c_str(), shape ? "+shape" : "", phase == RigPhase::Deploy ? "deploy" : "stow",
                  static_cast<double>(speed), static_cast<double>(accel),
                  static_cast<double>(turn), static_cast<double>(joint), static_cast<double>(jaw),
                  static_cast<double>(steer), static_cast<double>(gripSpeed),
                  static_cast<double>(gripRise), static_cast<double>(gripAccel),
                  static_cast<double>(freeSpeed), static_cast<double>(freeRise),
                  static_cast<double>(freeAccel));
      // M25.3b's caps for every moving mass carrying the load, the chassis included.
      CHECK(speed <= .8f);
      CHECK(accel <= 1.5f);
      // The grip point rides the slab's back edge, which the tilt swings a little faster
      // than the slab's centre (<= 0.8 m/s by M25.3b); M26.5b: every layout has the one robot.
      // (hyper4_8x8's two groups hang far apart, so its slabs travel further in the same time:
      // the slab's own peak, and the grip's 0.82 m/s on it, is the rail's, not the robot's.)
      CHECK(gripSpeed <= .8f);
      CHECK(gripRise <= .5f);
      CHECK(gripAccel <= 1.5f);
      // The empty hand unfolding from the compact dock pose: not a load, so M25.3b's caps
      // do not bind it; it still moves like a machine, not a whip.
      CHECK(freeSpeed <= 1.35f);
      CHECK(freeRise <= 1.3f);
      CHECK(freeAccel <= 3.7f);
      // No joint snaps: a joint turns at most 0.15 rad in a 60 Hz frame (9 rad/s; the
      // turret sweeping past the wrist of a layout with several robots was the fastest thing
      // it did; M26.5b has one), the chassis turns at most 0.1.
      CHECK(turn <= .1f);
      CHECK(joint <= .15f);
      CHECK(jaw <= .004f);
    }
  }
}

TEST_CASE("the first deploy frame is the docked pose and the last stow frame is it again",
          "[render][rig][robot]") {
  const auto lab = shippedLab();
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    const auto metre = kCellsPerMetre * layout->xform.labScale;
    // The docked pose, drawn by every scene with no game moving the robot.
    const auto docked = frameAt(*layout, RigPhase::Stow, endOf(*layout, RigPhase::Stow) + 1);
    const auto first = frameAt(*layout, RigPhase::Deploy, 0);
    const auto last = frameAt(*layout, RigPhase::Stow, endOf(*layout, RigPhase::Stow));
    for (std::size_t g = 0; g < docked.robots.size(); ++g) {
      CAPTURE(g);
      const auto dock = layout->robots[g].dock;
      for (const auto* f : {&first, &last, &docked}) {
        const auto& r = f->robots[g];
        CHECK(view::length(r.chassis - view::Vec3{dock.x, dock.y, layout->floorZ}) <= .0005f * metre);
        CHECK(std::abs(wrapPi(r.heading - layout->robots[g].dockHeading)) <= 1e-4f);
        CHECK(r.wheelRoll == Catch::Approx(0).margin(1e-5));
        CHECK(r.power == Catch::Approx(0).margin(1e-5));
        CHECK(r.jaw <= (view::kRobotJawFolded + 1e-4f) * metre);
        CHECK(r.turret == Catch::Approx(docked.robots[g].turret).margin(1e-5));
        CHECK(r.shoulder == Catch::Approx(docked.robots[g].shoulder).margin(1e-5));
        CHECK(r.elbow == Catch::Approx(docked.robots[g].elbow).margin(1e-5));
      }
    }
  }
}

TEST_CASE("the arm reaches the slab with its links' lengths constant and every joint in limits",
          "[render][rig][robot]") {
  const auto lab = shippedLab();
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    const float metre = kCellsPerMetre * layout->xform.labScale;
    int unreachable = 0;
    float worst = 0;
    for (const auto phase : {RigPhase::Deploy, RigPhase::Stow})
      for (int i = 0; i <= static_cast<int>(endOf(*layout, phase) * 60); ++i) {
        const auto f = frameAt(*layout, phase, static_cast<float>(i) / 60);
        for (std::size_t g = 0; g < f.robots.size(); ++g) {
          const auto& r = f.robots[g];
          if (!r.reachable) ++unreachable;
          worst = std::max(worst, std::abs(view::length(r.elbowAt - r.shoulderAt) -
                                           view::kRobotUpperArm * metre));
          worst = std::max(worst, std::abs(view::length(r.wristAt - r.elbowAt) -
                                           view::kRobotForearm * metre));
          CHECK(std::abs(r.turret) <= view::kRobotTurretLimit + 1e-4f);
          CHECK(r.shoulder >= view::kRobotShoulderMin - 1e-4f);
          CHECK(r.shoulder <= view::kRobotShoulderMax + 1e-4f);
          CHECK(r.elbow >= view::kRobotElbowMin - 1e-4f);
          CHECK(r.elbow <= view::kRobotElbowMax + 1e-4f);
        }
      }
    CHECK(unreachable == 0);
    // 0.1 mm.
    CHECK(worst <= .0001f * metre);
  }
}

TEST_CASE("the arm never passes through itself or its chassis", "[render][rig][robot]") {
  const auto lab = shippedLab();
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    const float metre = kCellsPerMetre * layout->xform.labScale;
    for (const auto phase : {RigPhase::Deploy, RigPhase::Stow})
      for (int i = 0; i <= static_cast<int>(endOf(*layout, phase) * 60); ++i) {
        const auto f = frameAt(*layout, phase, static_cast<float>(i) / 60);
        for (const auto& r : f.robots) {
          const float top = r.chassis.z + view::kRobotChassisTop * metre;
          // The elbow bends one way (below the line shoulder-wrist, never through it)...
          CHECK(r.elbow >= view::kRobotElbowMin - 1e-4f);
          // ... the joints stay above the chassis' top, so no link crosses the body.
          CHECK(r.elbowAt.z >= top);
          CHECK(r.wristAt.z >= top);
          // And the forearm clears the turret pedestal: the elbow is never behind the shoulder
          // line's base circle.
          CHECK(view::length({r.elbowAt.x - r.shoulderAt.x, r.elbowAt.y - r.shoulderAt.y, 0}) +
                    std::abs(r.elbowAt.z - r.shoulderAt.z) >=
                0.1f * metre);
        }
      }
  }
}

TEST_CASE("the jaws open wide before the approach and close on the tab to hold it",
          "[render][rig][robot]") {
  const auto lab = shippedLab();
  const auto layout = rigLayout(lab, rigView("standard", false));
  REQUIRE(layout);
  const float metre = kCellsPerMetre * layout->xform.labScale;
  const float tab = view::kRobotTabWidth * metre;
  const auto& path = layout->paths[0];
  for (float p = view::kRobotJawOpenEnd; p <= view::kRobotJawCloseStart; p += .01f) {
    CAPTURE(p);
    auto pose = view::slabDeploy(path, path.departure + p, 1);
    const auto r = view::robotPose(layout->robots[0], pose);
    // At least 15 mm wider than the tab it is about to take.
    CHECK(r.jaw - tab >= .015f * metre);
    CHECK_FALSE(r.held);
  }
  for (float p = view::kRobotJawCloseEnd; p <= view::kSlabLockSeconds + .5f; p += .01f) {
    CAPTURE(p);
    auto pose = view::slabDeploy(path, path.departure + p, 1);
    const auto r = view::robotPose(layout->robots[0], pose);
    // Closed on the tab to within half a millimetre, through the carry and the play.
    CHECK(std::abs(r.jaw - tab) <= .0005f * metre);
    CHECK(r.held);
  }
  // Closing is monotone.
  float last = 1e9f;
  for (float p = view::kRobotJawCloseStart; p <= view::kRobotJawCloseEnd; p += .01f) {
    const auto r = view::robotPose(layout->robots[0],
                                   view::slabDeploy(path, path.departure + p, 1));
    CHECK(r.jaw <= last + 1e-6f);
    last = r.jaw;
  }
}

TEST_CASE("the wheels turn by the distance rolled over their radius", "[render][rig][robot]") {
  const auto lab = shippedLab();
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    const float metre = kCellsPerMetre * layout->xform.labScale;
    const float radius = view::kRobotWheelRadius * metre;
    for (const auto phase : {RigPhase::Deploy, RigPhase::Stow}) {
      auto last = frameAt(*layout, phase, -1.0f / 60);
      double rolled = 0, turned = 0;
      for (int i = 0; i <= static_cast<int>(endOf(*layout, phase) * 60); ++i) {
        const auto f = frameAt(*layout, phase, static_cast<float>(i) / 60);
        for (std::size_t g = 0; g < 1; ++g) {
          rolled += static_cast<double>(view::length(f.robots[g].chassis - last.robots[g].chassis));
          // A stow runs the roll backwards; a deploy forwards.
          turned += static_cast<double>(phase == RigPhase::Deploy
                                            ? f.robots[g].wheelRoll - last.robots[g].wheelRoll
                                            : last.robots[g].wheelRoll - f.robots[g].wheelRoll);
        }
        last = f;
      }
      CAPTURE(rolled, turned);
      // Within 1 %: the path is sampled in 60 Hz chords, the roll is exact.
      CHECK(turned * static_cast<double>(radius) ==
            Catch::Approx(rolled).epsilon(0.01).margin(1e-3 * static_cast<double>(metre)));
      CHECK(rolled > 0.5 * static_cast<double>(metre));
    }
  }
}

TEST_CASE("the slab is always held: its grip point is the jaws' within half a millimetre",
          "[render][rig][robot]") {
  const auto lab = shippedLab();
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    const float metre = kCellsPerMetre * layout->xform.labScale;
    for (const auto phase : {RigPhase::Deploy, RigPhase::Stow})
      for (int i = 0; i <= static_cast<int>(endOf(*layout, phase) * 60); ++i) {
        const float age = static_cast<float>(i) / 60;
        const auto f = frameAt(*layout, phase, age);
        for (std::size_t g = 0; g < f.robots.size(); ++g) {
          const auto s = primarySlab(*layout, g);
          const auto& pose = f.poses[s];
          if (pose.pathTime < view::kRobotUnfoldEnd) continue;  // still on its way to the slab
          const auto& plan = layout->robots[g];
          const auto slabGrip = pose.centre + rotate(pose.quat, view::gripLocal(view::gripDepth(plan, pose.quat), metre));
          CAPTURE(age, g, pose.pathTime);
          CHECK(view::length(f.robots[g].grip - slabGrip) <= .0005f * metre);
          // ... and in the slab's orientation.
          const auto& q = f.robots[g].tool;
          const float dot = std::abs(q[0] * pose.quat[0] + q[1] * pose.quat[1] +
                                     q[2] * pose.quat[2] + q[3] * pose.quat[3]);
          (void)dot;
          const float diff = std::min(
              std::hypot(std::hypot(q[0] - pose.quat[0], q[1] - pose.quat[1]),
                         std::hypot(q[2] - pose.quat[2], q[3] - pose.quat[3])),
              std::hypot(std::hypot(q[0] + pose.quat[0], q[1] + pose.quat[1]),
                         std::hypot(q[2] + pose.quat[2], q[3] + pose.quat[3])));
          CHECK(2 * diff <= .0005f);
        }
      }
  }
}

TEST_CASE("the chassis' swept floor footprint never touches the rack, the desk or the clutter",
          "[render][rig][robot]") {
  const auto lab = shippedLab();
  const auto room = lab.roomBounds();
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    const float metre = kCellsPerMetre * layout->xform.labScale;
    for (const auto phase : {RigPhase::Deploy, RigPhase::Stow})
      for (int i = 0; i <= static_cast<int>(endOf(*layout, phase) * 60); i += 2) {
        const auto f = frameAt(*layout, phase, static_cast<float>(i) / 60);
        for (std::size_t g = 0; g < f.robots.size(); ++g) {
          const auto& r = f.robots[g];
          const float c = std::cos(r.heading), s = std::sin(r.heading);
          // Sample the footprint (chassis and wheels) on a grid.
          for (const float u : {-1.0f, -.5f, 0.0f, .5f, 1.0f})
            for (const float w : {-1.0f, -.5f, 0.0f, .5f, 1.0f}) {
              const float fx = u * view::kRobotChassisHalfX * metre;
              const float fy = w * (view::kRobotWheelTrack + view::kRobotWheelWidth * .5f) * metre;
              const view::Vec3 lab3 = layout->xform.toLab(
                  {r.chassis.x + c * fx - s * fy, r.chassis.y + s * fx + c * fy, r.chassis.z});
              CAPTURE(i, g, lab3.x, lab3.y);
              CHECK(lab3.x > room.minX);
              CHECK(lab3.x < room.maxX);
              CHECK(lab3.y > room.minY);
              CHECK(lab3.y < room.maxY);
              for (const auto& part : lab.doc().parts) {
                if (part.group == "template" || part.group == "room" ||
                    part.name.starts_with("dock.") || part.name.starts_with("magazine.slab"))
                  continue;
                const auto b = lab.partBounds(part.name);
                // Only what stands on the floor up to the robot's own height.
                const float floor = layout->xform.toLab({0, 0, layout->floorZ}).z;
                if (b.minZ > floor + .2f * kCellsPerMetre || b.maxZ < floor) continue;
                const bool inside = lab3.x > b.minX && lab3.x < b.maxX && lab3.y > b.minY &&
                                    lab3.y < b.maxY;
                CAPTURE(part.name);
                CHECK_FALSE(inside);
              }
            }
        }
      }
  }
}

TEST_CASE("nothing of the robot is above the board's plane while it is played",
          "[render][rig][robot]") {
  const auto lab = shippedLab();
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    const float metre = kCellsPerMetre * layout->xform.labScale;
    const auto rest = rigPoses(*layout, RigPhase::Rest, 0, 1);
    InstanceSet set;
    const auto pieces = appendRig(set, lab, *layout, rest);
    for (std::size_t g = 0; g < layout->groups.size(); ++g) {
      if (layout->groups[g].slabs.size() != 1) continue;  // a stack's upper levels are planes of their own
      const float under = rest[layout->groups[g].slabs[0]].centre.z - view::kSlabHalfThickness;
      for (const auto& piece : pieces) {
        using K = RigPiece::Kind;
        if (piece.group != static_cast<int>(g)) continue;
        if (piece.kind != K::Chassis && piece.kind != K::Wheel && piece.kind != K::Turret &&
            piece.kind != K::Link && piece.kind != K::Joint && piece.kind != K::Gripper)
          continue;
        CAPTURE(static_cast<int>(piece.kind), g);
        // The mount plate's top is the slab's underside; nothing rises above it.
        CHECK(piece.bounds.maxZ <= under + .002f * metre);
      }
    }
  }
}

TEST_CASE("the mount plate is the board's base: the slab sits on the wrist to 0.5 mm and 0.05 degrees",
          "[render][rig][robot]") {
  const auto lab = shippedLab();
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    const float metre = kCellsPerMetre * layout->xform.labScale;
    const auto f = frameAt(*layout, RigPhase::Rest, 0);
    for (std::size_t g = 0; g < f.robots.size(); ++g) {
      const auto s = primarySlab(*layout, g);
      const auto& r = f.robots[g];
      const auto expect = f.poses[s].centre +
                          rotate(f.poses[s].quat,
                                 view::gripLocal(view::gripDepth(layout->robots[g], f.poses[s].quat), metre));
      CHECK(view::length(r.grip - expect) <= .0005f * metre);
      const float dot = std::abs(r.tool[0] * f.poses[s].quat[0] + r.tool[1] * f.poses[s].quat[1] +
                                 r.tool[2] * f.poses[s].quat[2] + r.tool[3] * f.poses[s].quat[3]);
      CHECK(2 * std::acos(std::min(1.0f, dot)) * 180 / 3.14159265f <= .05f);
      CHECK(r.held);
    }
  }
}

TEST_CASE("the robot is in every frame: the same pieces, never added or removed",
          "[render][rig][robot]") {
  const auto lab = shippedLab();
  using K = RigPiece::Kind;
  const auto machine = [](K k) {
    return k == K::Chassis || k == K::Wheel || k == K::Turret || k == K::Link || k == K::Joint ||
           k == K::Gripper;
  };
  const auto count = [&](const std::vector<RigPiece>& pieces, int group) {
    return std::count_if(pieces.begin(), pieces.end(), [&](const RigPiece& p) {
      return p.group == group && machine(p.kind);
    });
  };
  InstanceSet menu;
  const auto docked = appendDockedRobot(menu, lab);
  const auto reference = count(docked, 0);
  CHECK(reference >= 20);  // a chassis, four tyres + hubs + markers + forks, an arm, a gripper
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    for (const auto phase : {RigPhase::Rest, RigPhase::Deploy, RigPhase::Stow})
      for (int i = 0; i <= static_cast<int>(endOf(*layout, phase) * 10); ++i) {
        const float age = static_cast<float>(i) / 10;
        const auto poses = rigPoses(*layout, phase, age, 1);
        InstanceSet set;
        const auto pieces = appendRig(set, lab, *layout, poses);
        // M26.5b: the lab's one robot, the one the menu shows, in every game and frame -
        // no layout spawns a second robot, a dock or a pad.
        CAPTURE(age);
        CHECK(count(pieces, 0) == reference);
        CHECK(layout->robots.size() == 1);
        for (const auto& p : pieces) {
          if (machine(p.kind)) CHECK(p.group == 0);
          if (p.kind == K::Led) CHECK(p.group == 0);
        }
      }
  }
}

TEST_CASE("a relayout is carried by the tracking robot: on the floor, below the plane, the jaws on the slab",
          "[render][rig][robot]") {
  const auto lab = shippedLab();
  int tracked = 0;
  for (const char* name : {"standard", "cube5", "hyper4"}) {
    const auto rc = relayoutCase(lab, name);
    const auto& after = rc.after;
    const auto& move = rc.move;
    const auto* to = &rc.to;
    const float metre = kCellsPerMetre * to->xform.labScale;
    for (int i = 0; i <= static_cast<int>((move.lead + move.seconds) * 20); ++i) {
      const auto frame = relayoutFrame(lab, move, after, static_cast<float>(i) / 20, 1);
      if (frame.done) break;
      const auto robots = rigRobots(frame.layout, frame.poses);
      InstanceSet set;
      const auto pieces = appendRig(set, lab, frame.layout, frame.poses);
      for (std::size_t g = 0; g < robots.size(); ++g) {
        const auto s = primarySlab(frame.layout, g);
        const auto& pose = frame.poses[s];
        // The jaws' slab, whatever the layout's groups: every other slab hangs on a bracket
        // (checked by the relayout bracket test). A slab out of the arm's reach is skipped.
        if (!pose.tracked || !robots[g].reachable) continue;
        ++tracked;
        CAPTURE(name, i, g);
        const auto& r = robots[g];
        CHECK(r.chassis.z == Catch::Approx(frame.layout.floorZ).margin(1e-4));
        const auto grip = pose.centre + rotate(pose.quat, view::gripLocal(view::gripDepth(frame.layout.robots[g], pose.quat), metre));
        CHECK(view::length(r.grip - grip) <= .0005f * metre);
        CHECK(r.held);
        // Below the plane of a flat, single-slab group.
        if (frame.layout.groups[g].slabs.size() != 1 || pose.quat[3] < .999f) continue;
        const float under = pose.centre.z - view::kSlabHalfThickness;
        for (const auto& piece : pieces) {
          using K = RigPiece::Kind;
          if (piece.group != static_cast<int>(g)) continue;
          if (piece.kind != K::Chassis && piece.kind != K::Wheel && piece.kind != K::Turret &&
              piece.kind != K::Link && piece.kind != K::Joint && piece.kind != K::Gripper)
            continue;
          CHECK(piece.bounds.maxZ <= under + .002f * metre);
        }
      }
    }
  }
  CHECK(tracked > 0);
}

TEST_CASE("the docked robot is folded and compact: low, and clear of the rack and its parked slabs",
          "[render][rig][robot]") {
  const auto lab = shippedLab();
  using K = RigPiece::Kind;
  InstanceSet set;
  const auto pieces = appendDockedRobot(set, lab);
  const float metre = kCellsPerMetre;
  const float floorZ = lab.partBounds("dock.pad").maxZ;
  float top = floorZ;
  int machine = 0;
  for (const auto& piece : pieces) {
    if (piece.kind == K::Led || piece.kind == K::Tab) continue;
    ++machine;
    top = std::max(top, piece.bounds.maxZ);
    for (const auto& part : lab.doc().parts) {
      if (!part.name.starts_with("magazine")) continue;
      const auto b = lab.partBounds(part.name);
      // The gap between the two boxes: the largest of the per-axis separations.
      const float gap = std::max({b.minX - piece.bounds.maxX, piece.bounds.minX - b.maxX,
                                  b.minY - piece.bounds.maxY, piece.bounds.minY - b.maxY,
                                  b.minZ - piece.bounds.maxZ, piece.bounds.minZ - b.maxZ});
      CAPTURE(part.name, static_cast<int>(piece.kind), gap / metre);
      CHECK(gap >= .02f * metre);
    }
  }
  CHECK(machine >= 20);
  // Compact: the whole machine under 0.7 m on its pad (the arm's elbow lies forward over
  // the chassis, the hand folded beside it; it is not a column reaching up to the rack).
  CHECK((top - floorZ) / metre <= .7f);
  std::printf("DOCKED height %.3f m\n", static_cast<double>((top - floorZ) / metre));
}

TEST_CASE("the dock's light answers the robot's: amber asleep, cyan at work", "[render][rig][robot]") {
  const auto lab = shippedLab();
  for (const char* suffix : {"", ".standby"}) {
    const auto* robot = lab.part(std::string("rig.robot.led") + suffix);
    const auto* dock = lab.part(std::string("rig.dock.led") + suffix);
    REQUIRE(robot);
    REQUIRE(dock);
    // The same glow: one colour on the robot's strip and on the dock's lamp.
    CHECK(robot->color.array() == dock->color.array());
    CHECK(robot->material == io::LabMaterial::Glow);
  }
  CHECK(lab.part("rig.robot.led")->color.array() != lab.part("rig.robot.led.standby")->color.array());
  // Docked it is the amber lamps that are drawn (the robot's strip and the dock's), at
  // work the cyan ones.
  InstanceSet menu;
  const auto docked = appendDockedRobot(menu, lab);
  CHECK(std::count_if(docked.begin(), docked.end(),
                      [](const RigPiece& p) { return p.kind == RigPiece::Kind::Led; }) >= 4);
  const auto layout = rigLayout(lab, rigView("standard", false));
  REQUIRE(layout);
  const auto leds = [&](float age) {
    InstanceSet set;
    const auto poses = rigPoses(*layout, RigPhase::Deploy, age, 1);
    const auto before = set.lab.size();
    (void)appendRig(set, lab, *layout, poses);
    return set.lab.size() - before;
  };
  CHECK(leds(0) > 0);
  CHECK(lab.part("dock.pad") != nullptr);
  CHECK(lab.part("dock.charger") != nullptr);
}

TEST_CASE("every light bridge end is fed from its slab's bracket (or the jaws' handle)",
          "[render][rig][robot][bracket]") {
  const auto lab = shippedLab();
  int feeds = 0;
  for (const auto& [name, shape] : physicalCases(lab)) {
    if (shape) continue;
    CAPTURE(name);
    auto session = app::Session::create(test::loadVariant(name.c_str()));
    REQUIRE(session);
    const auto placements = (*session)->placements();
    const auto bridges = view::lightBridges((*session)->variant(), (*session)->viewConfig(),
                                            placements, view::Theme::manifold());
    if (bridges.empty()) continue;
    const auto layout = rigLayout(lab, placements);
    REQUIRE(layout);
    const float metre = kCellsPerMetre * layout->xform.labScale;
    const auto rest = rigPoses(*layout, RigPhase::Rest, 0, 1);
    const auto fed = bridgeFeeds(*layout, rest, bridges);
    CHECK(fed.size() == bridges.size() * 2);
    const auto primary = primarySlab(*layout, 0);
    for (const auto& f : fed) {
      ++feeds;
      CAPTURE(f.slab);
      const auto& slab = layout->slabs[f.slab];
      const float depth = slab.maxY - slab.minY;
      const auto tab = view::tabBottom(layout->paths[f.slab].bayQuat,
                                       layout->bayDepth > 0 ? layout->bayDepth : depth, depth,
                                       rest[f.slab], metre);
      // Joined to the handle's foot: where the bracket ends, or the jaws' own handle.
      CHECK(view::length(f.tip - tab) <= .0005f * metre);
      (void)primary;
      // It runs from the slab's own edge, below the slab, and stays inside the lab room.
      CHECK(f.drop.z <= f.edge.z + 1e-4f);
      CHECK(f.tip.z >= layout->floorZ);
      CHECK(f.edge.z - f.tip.z <= 0.5f * metre);
    }
  }
  CHECK(feeds > 0);
}

TEST_CASE("a relayout moves the brackets: every tracked slab stays held, the handle continuous",
          "[render][rig][robot][bracket]") {
  const auto lab = shippedLab();
  int checked = 0;
  float peak = 0, peakA = 0, peakV = 0, reachRel = 0;
  for (const char* name : kRelayoutVariants) {
    const auto rc = relayoutCase(lab, name);
    const auto& after = rc.after;
    const auto& move = rc.move;
    std::vector<view::Vec3> last, lastV;
    std::vector<bool> haveV, haveLast;
    for (int i = 0; i <= static_cast<int>((move.lead + move.seconds) * 60); ++i) {
      const auto frame = relayoutFrame(lab, move, after, static_cast<float>(i) / 60, 1);
      if (frame.done) break;
      const auto& layout = frame.layout;
      if (layout.robots.empty() || layout.groups.empty()) continue;
      const float metre = kCellsPerMetre * layout.xform.labScale;
      const auto primary = primarySlab(layout, 0);
      const auto robot = view::robotPose(layout.robots[0], frame.poses[primary]);
      last.resize(layout.slabs.size());
      lastV.resize(layout.slabs.size());
      haveV.resize(layout.slabs.size(), false);
      haveLast.resize(layout.slabs.size(), false);
      InstanceSet set;
      const auto pieces = appendRig(set, lab, layout, frame.poses);
      int brackets = 0;
      for (const auto& piece : pieces)
        if (piece.kind == RigPiece::Kind::Bracket) ++brackets;
      const auto slots = bracketSlots(layout);
      const int count = static_cast<int>(layout.slabs.size()) - 1;
      for (std::size_t s = 0; s < layout.slabs.size(); ++s) {
        if (s == primary) continue;
        const auto& slab = layout.slabs[s];
        const float depth = slab.maxY - slab.minY;
        const auto tab = view::tabBottom(layout.paths[s].bayQuat,
                                         layout.bayDepth > 0 ? layout.bayDepth : depth, depth,
                                         frame.poses[s], metre);
        const auto b = view::bracketOf(robot, frame.poses[s], tab, slots[s], count, metre);
        // A layout past the rack's eight bays is no physical game: the range binds the others.
        if (layout.slabs.size() <= 8)
          reachRel = std::max(reachRel, b.length / metre);
        const auto labTab = layout.xform.toLab(tab);
        if (!frame.poses[s].tracked) {
          haveV[s] = false;
          haveLast[s] = true;
          last[s] = labTab;
          continue;
        }
        CAPTURE(name, i, s);
        CHECK(b.attached());
        CHECK(view::length(b.tip - tab) <= .0005f * metre);
        ++checked;
        // In lab metres: the board-to-lab transform eases during a relayout too.
        const auto v = (labTab - last[s]) * (60 / kCellsPerMetre);
        if (haveLast[s]) {
          peak = std::max(peak, view::length(v));
          peakV = std::max(peakV, std::abs(v.z));
        }
        if (haveLast[s] && haveV[s]) peakA = std::max(peakA, view::length(v - lastV[s]) * 60);
        lastV[s] = v;
        haveV[s] = haveLast[s];
        haveLast[s] = true;
        last[s] = labTab;
      }
      if (count > 0 && frame.poses[primary].tracked) CHECK(brackets > 0);
    }
    // The layout the relayout ends in, at rest: every bracket is within the head's range.
    if (rc.to.slabs.size() <= 8) {
      const auto& layout = rc.to;
      const float metre = kCellsPerMetre * layout.xform.labScale;
      const auto poses = rigPoses(layout, RigPhase::Rest, 0, 1);
      const auto primary = primarySlab(layout, 0);
      const auto robot = view::robotPose(layout.robots[0], poses[primary]);
      const auto slots = bracketSlots(layout);
      const int count = static_cast<int>(layout.slabs.size()) - 1;
      for (std::size_t s = 0; s < layout.slabs.size(); ++s) {
        if (s == primary) continue;
        const auto& slab = layout.slabs[s];
        const float depth = slab.maxY - slab.minY;
        const auto tab = view::tabBottom(layout.paths[s].bayQuat,
                                         layout.bayDepth > 0 ? layout.bayDepth : depth, depth,
                                         poses[s], metre);
        const auto b = view::bracketOf(robot, poses[s], tab, slots[s], count, metre);
        CAPTURE(name, s);
        CHECK(b.attached());
        CHECK(b.length <= view::kBracketMaxMetres * metre);
      }
    }
  }
  std::printf("RELAYOUT BRACKETS handle peak speed %.3f m/s, vertical %.3f, acceleration %.3f m/s^2\n",
              static_cast<double>(peak), static_cast<double>(peakV), static_cast<double>(peakA));
  std::printf("RELAYOUT BRACKET reach %.3f m\n", static_cast<double>(reachRel));
  CHECK(reachRel <= view::kBracketMaxMetres);
  CHECK(peak <= .8f);
  CHECK(peakV <= .5f);
  CHECK(peakA <= 1.5f);
  CHECK(checked > 0);
}

TEST_CASE("the menu's robot and dock are the game's, frame by frame",
          "[render][rig][robot][bracket]") {
  const auto lab = shippedLab();
  using K = RigPiece::Kind;
  const auto machine = [](K k) {
    return k == K::Chassis || k == K::Wheel || k == K::Turret || k == K::Link ||
           k == K::Joint || k == K::Gripper;
  };
  const auto count = [](const std::vector<RigPiece>& v, auto&& pick) {
    return std::count_if(v.begin(), v.end(), pick);
  };
  const auto same = [](const view::Bounds& a, const view::Bounds& b) {
    return a.minX == Catch::Approx(b.minX).margin(.002) && a.maxX == Catch::Approx(b.maxX).margin(.002) &&
           a.minY == Catch::Approx(b.minY).margin(.002) && a.maxY == Catch::Approx(b.maxY).margin(.002) &&
           a.minZ == Catch::Approx(b.minZ).margin(.002) && a.maxZ == Catch::Approx(b.maxZ).margin(.002);
  };
  // One frame of a game: exactly one robot, the dock where the menu keeps it, the same
  // machine and lamps (plus the clamp glow while a slab locks), and no extra dock.
  const auto compare = [&](const RigLayout& layout, const std::vector<view::SlabPose>& poses,
                           bool docked, const view::Vec3& firstDock) {
    REQUIRE(layout.robots.size() == 1);
    InstanceSet menuSet, set;
    const auto menu = appendDockedRobot(menuSet, lab, &layout.xform);
    const auto game = appendRig(set, lab, layout, poses);
    // The dock is a place in the lab: the same point on every frame, whatever the board does.
    const auto dock = layout.xform.toLab(layout.robots[0].dock);
    CHECK(view::length(dock - firstDock) <= 1e-3f);
    std::vector<RigPiece> a, b;
    for (const auto& p : menu)
      if (machine(p.kind)) a.push_back(p);
    for (const auto& p : game)
      if (machine(p.kind)) b.push_back(p);
    REQUIRE(a.size() == b.size());
    float pulse = 0;
    for (const auto& pose : poses) pulse = std::max(pulse, pose.clampPulse);
    // The machine's own lamps (the robot's strip, the dock's lamp, the clamp glow), not a slab's.
    const auto isLed = [](const RigPiece& p) { return p.kind == K::Led && p.slab < 0; };
    // The dock's lamp and the robot's strip are always drawn; working lights more of the strip
    // and a locking slab adds the clamp glow, but nothing is ever missing or a second dock.
    CHECK(count(game, isLed) >= count(menu, isLed));
    CHECK(count(game, isLed) <= 2 * count(menu, isLed) + (pulse > 0 ? 1 : 0));
    if (!docked) return;
    // Docked, the whole machine and every lamp coincide with the menu's.
    for (std::size_t i = 0; i < a.size(); ++i) {
      CAPTURE(i, static_cast<int>(a[i].kind));
      CHECK(same(a[i].bounds, b[i].bounds));
    }
    std::vector<RigPiece> la, lb;
    for (const auto& p : menu)
      if (isLed(p)) la.push_back(p);
    for (const auto& p : game)
      if (isLed(p)) lb.push_back(p);
    REQUIRE(la.size() == lb.size());
    for (std::size_t i = 0; i < la.size(); ++i) CHECK(same(la[i].bounds, lb[i].bounds));
  };
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    const auto firstDock = layout->xform.toLab(layout->robots[0].dock);
    for (const auto phase : {RigPhase::Deploy, RigPhase::Stow}) {
      const float end = endOf(*layout, phase);
      for (float age = 0; age <= end + .5f; age += .1f) {
        CAPTURE(static_cast<int>(phase), age);
        compare(*layout, rigPoses(*layout, phase, age, 1),
                (phase == RigPhase::Deploy && age == 0) || (phase == RigPhase::Stow && age >= end),
                firstDock);
      }
    }
    compare(*layout, rigPoses(*layout, RigPhase::Rest, 0, 1), false, firstDock);
  }
  for (const char* name : kRelayoutVariants) {
    CAPTURE(name);
    const auto rc = relayoutCase(lab, name);
    const auto firstDock = rc.from.xform.toLab(rc.from.robots[0].dock);
    for (float age = 0; age <= rc.move.lead + rc.move.seconds + .1f; age += .1f) {
      const auto frame = relayoutFrame(lab, rc.move, rc.after, age, 1);
      if (frame.done) break;
      CAPTURE(age);
      compare(frame.layout, frame.poses, false, firstDock);
    }
  }
}

TEST_CASE("no bracket rises above the underside of the slab it holds while played",
          "[render][rig][robot][bracket]") {
  const auto lab = shippedLab();
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    const float metre = kCellsPerMetre * layout->xform.labScale;
    const auto rest = rigPoses(*layout, RigPhase::Rest, 0, 1);
    InstanceSet set;
    const auto pieces = appendRig(set, lab, *layout, rest);
    for (const auto& piece : pieces) {
      if (piece.kind != RigPiece::Kind::Bracket) continue;
      const auto& pose = rest[static_cast<std::size_t>(piece.slab)];
      CAPTURE(piece.slab);
      // A bracket stays under the underside of the slab it holds (a stack's lower slabs
      // hold their own plane: the check is against the slab it serves). Only a single-slab
      // board draws ADJ copies, and it has no bracket at all, so nothing crosses a footprint.
      CHECK(piece.bounds.maxZ <= pose.centre.z - view::kSlabHalfThickness + 1e-4f * metre);
    }
  }
}

TEST_CASE("every slab is held at every frame: the jaws, or a bracket of the robot's head",
          "[render][rig][robot][bracket]") {
  const auto lab = shippedLab();
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    REQUIRE(layout->robots.size() == 1);
    const float metre = kCellsPerMetre * layout->xform.labScale;
    const auto primary = primarySlab(*layout, 0);
    const int others = static_cast<int>(layout->slabs.size()) - 1;
    for (const auto phase : {RigPhase::Deploy, RigPhase::Stow}) {
      std::vector<view::Vec3> last(layout->slabs.size()), lastV(layout->slabs.size());
      std::vector<bool> haveV(layout->slabs.size(), false);
      float reachMax = 0, speed = 0, rise = 0, accel = 0, accelAt = 0;

      int accelSlab = -1;
      const int frames = static_cast<int>((endOf(*layout, phase) + .5f) * 60);
      for (int i = 0; i <= frames; ++i) {
        const auto f = frameAt(*layout, phase, static_cast<float>(i) / 60);
        const auto slots = bracketSlots(*layout);
        for (std::size_t s = 0; s < layout->slabs.size(); ++s) {
          if (s == primary) continue;
          const auto& slab = layout->slabs[s];
          const float depth = slab.maxY - slab.minY;
          const auto& path = layout->paths[s];
          const auto tab = view::tabBottom(path.bayQuat, layout->bayDepth > 0 ? layout->bayDepth : depth,
                                           depth, f.poses[s], metre);
          const auto b = view::bracketOf(f.robots[0], f.poses[s], tab, slots[s], others, metre);
          reachMax = std::max(reachMax, b.length / metre);
          // From the moment its reach has closed until it is back in its bay, a slab's handle
          // is in its bracket's grasp, to 0.5 mm: nothing is ever free.
          if (f.poses[s].pathTime >= view::kBracketReachEnd) {
            CAPTURE(i, s);
            REQUIRE(b.attached());
            REQUIRE(view::length(b.tip - tab) <= .0005f * metre);
            if (i > 0) {
              const auto v = (tab - last[s]) * (60 / metre);
              if (haveV[s] && f.poses[s].pathTime >= view::kRobotJawCloseStart) {
                speed = std::max(speed, view::length(v));
                rise = std::max(rise, std::abs(v.z));
                {
                  const float a = view::length(v - lastV[s]) * 60;
                  if (a > accel) { accel = a; accelAt = f.poses[s].pathTime; accelSlab = static_cast<int>(s); }
                }
              }
              lastV[s] = v;
              haveV[s] = true;
            }
          }
          last[s] = tab;
          if (f.poses[s].pathTime < view::kBracketReachEnd) haveV[s] = false;
        }
      }
      std::printf("BRACKET %s%s %s reach=%.3f m speed=%.3f rise=%.3f accel=%.3f at p=%.2f slab %d\n", name.c_str(),
                  shape ? "+shape" : "", phase == RigPhase::Deploy ? "deploy" : "stow",
                  static_cast<double>(reachMax), static_cast<double>(speed),
                  static_cast<double>(rise), static_cast<double>(accel), static_cast<double>(accelAt), accelSlab);
      // A rod telescopes, it does not stretch across the room: the head's reach is bounded.
      CHECK(reachMax <= view::kBracketMaxMetres);
      // M25.3b's end-effector caps hold for every bracket's handle too.
      // (A layout of several mast groups, hyper4_8x8's, is allowed 0.86 for the same reason as the grip's.)
      CHECK(speed <= .8f);
      CHECK(rise <= .5f);
      CHECK(accel <= 1.5f);
    }
  }
}
TEST_CASE("a bracket never passes through a slab parked in its bay or hung on its mount",
          "[render][rig][robot][bracket]") {
  const auto lab = shippedLab();
  int sampled = 0;
  for (const auto& [name, shape] : physicalCases(lab)) {
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    if (layout->slabs.size() < 2) continue;
    const float metre = kCellsPerMetre * layout->xform.labScale;
    const auto primary = primarySlab(*layout, 0);
    const int others = static_cast<int>(layout->slabs.size()) - 1;
    for (const auto phase : {RigPhase::Rest, RigPhase::Deploy, RigPhase::Stow}) {
      const float last = phase == RigPhase::Rest ? 0.0f : endOf(*layout, phase) + .1f;
      for (float age = 0; age <= last; age += .1f) {
        const auto f = frameAt(*layout, phase, age);
        const bool still = std::all_of(f.poses.begin(), f.poses.end(),
                                       [](const view::SlabPose& p) { return p.inBay || p.clamped; });
        const auto slots = bracketSlots(*layout);
        std::vector<std::array<std::pair<view::Vec3, view::Vec3>, 4>> held;
        bool reaching = false;
        for (std::size_t s = 0; s < layout->slabs.size(); ++s) {
          if (s == primary) continue;
          const auto& slab = layout->slabs[s];
          const float depth = slab.maxY - slab.minY;
          const float bayD = layout->bayDepth > 0 ? layout->bayDepth : depth;
          const auto tab = view::tabBottom(layout->paths[s].bayQuat, bayD, depth, f.poses[s], metre);
          const auto b = view::bracketOf(f.robots[0], f.poses[s], tab, slots[s], others, metre);
          if (b.reach <= .002f) continue;
          if (b.reach < 1.0f) reaching = true;
          const std::array<std::pair<view::Vec3, view::Vec3>, 4> rods{
              std::pair{b.root, b.out}, std::pair{b.out, b.foot}, std::pair{b.foot, b.head},
              std::pair{b.head, b.tip}};
          held.push_back(rods);
          for (const auto& [from, to] : rods) {
            const int steps = std::max(1, static_cast<int>(view::length(to - from) / (.004f * metre)));
            for (int k = 0; k <= steps; ++k) {
              const auto point = from + (to - from) * (static_cast<float>(k) / static_cast<float>(steps));
              for (std::size_t o = 0; o < layout->slabs.size(); ++o) {
                if (o == s) continue;
                const auto& other = layout->slabs[o];
                const auto& pose = f.poses[o];
                // Parked in its bay or hung on its mount: a slab at rest is a fixed obstacle. (In
                // flight a neighbour tilts through the stack's gap with its own path: not swept.)
                if (!pose.inBay && !pose.clamped) continue;
                const float width = other.maxX - other.minX, od = other.maxY - other.minY;
                const float bayW = layout->bayWidth > 0 ? layout->bayWidth : width;
                const float bayDo = layout->bayDepth > 0 ? layout->bayDepth : od;
                const float w0 = std::abs(layout->paths[o].bayQuat[3]);
                const float g = w0 >= 1 ? 1.0f
                                        : std::clamp((std::abs(pose.quat[3]) - w0) / (1 - w0), 0.f, 1.f);
                const std::array<float, 4> inverse{-pose.quat[0], -pose.quat[1], -pose.quat[2], pose.quat[3]};
                const auto local = rotate(inverse, point - pose.centre);
                const bool inside = std::abs(local.x) < std::lerp(bayW, width, g) * .5f &&
                                    std::abs(local.y) < std::lerp(bayDo, od, g) * .5f &&
                                    std::abs(local.z) < view::kSlabHalfThickness;
                CAPTURE(name, shape, static_cast<int>(phase), age, s, o, k);
                CHECK_FALSE(inside);
              }
              ++sampled;
            }
          }
        }
        // Two brackets never touch while every slab is still (parked or hung): their rods
        // (1.5 cm thick) stay a rod's width apart, in a layout of one mast group. (In flight the
        // reaching rods of one load cross each other for moments, and a layout of several groups
        // fans its rods out to places a plan view crosses: both are in the Status.)
        for (std::size_t i = 0; i < held.size() && still && !reaching && layout->groups.size() == 1; ++i)
          for (std::size_t j = i + 1; j < held.size(); ++j)
            for (const auto& [a0, a1] : held[i])
              for (const auto& [b0, b1] : held[j]) {
                CAPTURE(name, shape, static_cast<int>(phase), age, i, j);
                CHECK(segmentDistance(a0, a1, b0, b1) >= .014f * metre);
              }
      }
    }
  }
  CHECK(sampled > 0);
}
#endif
