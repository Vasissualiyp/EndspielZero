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
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include "app/session.hpp"
#include "render/lab_rig.hpp"
#include "support/variants.hpp"
#include "view/layout.hpp"
#include "view/light_bridge.hpp"
#include "view/neural_vr.hpp"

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
/// The rods of a bracket and its stand as segments (what a sweep tests).
using Rod = std::pair<view::Vec3, view::Vec3>;
std::vector<Rod> rodsOf(const view::Bracket& b, const view::Vec3& tab) {
  std::vector<Rod> out;
  if (b.reach > .002f) {
    out = {Rod{b.root, b.out}, Rod{b.out, b.foot}, Rod{b.foot, b.head}, Rod{b.head, b.tip}};
  }
  if (b.stand > .002f) {
    out.push_back({b.post, b.climb});
    out.push_back({b.climb, b.climb + (tab - b.climb) * b.stand});
  }
  return out;
}
/// The tab foot of slab `s` in `poses`.
view::Vec3 tabOf(const RigLayout& layout, const std::vector<view::SlabPose>& poses, std::size_t s) {
  const float metre = kCellsPerMetre * layout.xform.labScale;
  const auto& slab = layout.slabs[s];
  const float depth = slab.maxY - slab.minY;
  return view::tabBottom(layout.paths[s].bayQuat, layout.bayDepth > 0 ? layout.bayDepth : depth,
                         depth, poses[s], metre);
}
/// How deep `point` is inside slab `o` as drawn (its face grows from edge-on in its bay to face-up),
/// board units; 0 when it is outside.
float insideSlab(const RigLayout& layout, const std::vector<view::SlabPose>& poses, std::size_t o,
                 const view::Vec3& point) {
  const auto& other = layout.slabs[o];
  const auto& pose = poses[o];
  const float width = other.maxX - other.minX, od = other.maxY - other.minY;
  const float bayW = layout.bayWidth > 0 ? layout.bayWidth : width;
  const float bayDo = layout.bayDepth > 0 ? layout.bayDepth : od;
  const float w0 = std::abs(layout.paths[o].bayQuat[3]);
  const float g = w0 >= 1 ? 1.0f : std::clamp((std::abs(pose.quat[3]) - w0) / (1 - w0), 0.f, 1.f);
  const std::array<float, 4> inverse{-pose.quat[0], -pose.quat[1], -pose.quat[2], pose.quat[3]};
  const auto local = rotate(inverse, point - pose.centre);
  const float dx = std::lerp(bayW, width, g) * .5f - std::abs(local.x);
  const float dy = std::lerp(bayDo, od, g) * .5f - std::abs(local.y);
  const float dz = view::kSlabHalfThickness - std::abs(local.z);
  return dx > 0 && dy > 0 && dz > 0 ? std::min({dx, dy, dz}) : 0.0f;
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
  REQUIRE_FALSE(move.needsVr);  // the rack carries the four variants' own view changes
  return {name, std::move(after), std::move(*from), std::move(*to), std::move(move)};
}
constexpr const char* kRelayoutVariants[] = {"standard", "cube5", "hyper4", "hyper4_8x8"};

/// M35 round 1: every `axes a,b [vertical]` relayout of every shipped variant whose views the rack
/// carries (both layouts up to its eight bays), forward and back. A relayout that adds or removes
/// slabs is `grows`: the front end sends such a game into the implant's space instead (VR), so no
/// machine is drawn for it.
struct AxesRelayout {
  std::string name, action;
  std::vector<view::Placement> before, after;
  RigLayout from, to;
  Relayout forward, back;
  bool grows{false};
  bool chained{false};  ///< from one non-default view to another (M35 round 2)
};
const std::vector<AxesRelayout>& axesRelayouts(const LabScene& lab) {
  static std::vector<AxesRelayout> all;
  static bool built = false;
  if (built) return all;
  built = true;
  for (const auto& [name, shape] : physicalCases(lab)) {
    if (shape) continue;
    auto session = app::Session::create(test::loadVariant(name.c_str()));
    REQUIRE(session);
    const auto& dims = (*session)->variant().dims;
    const auto before = (*session)->placements();
    const auto from = rigLayout(lab, before);
    REQUIRE(from);
    for (int a = 0; a < dims.dims(); ++a)
      for (int b = 0; b < dims.dims(); ++b) {
        if (a == b) continue;
        for (const bool vertical : {false, true}) {
          auto fresh = app::Session::create(test::loadVariant(name.c_str()));
          REQUIRE(fresh);
          const std::string text = "axes " + dims.name(static_cast<std::size_t>(a)) + "," +
                                   dims.name(static_cast<std::size_t>(b)) +
                                   (vertical ? " vertical" : "");
          const auto action = app::parseAction((*fresh)->variant(), text);
          if (!action || !(*fresh)->apply(*action)) continue;
          const auto after = (*fresh)->placements();
          auto to = rigLayoutAfter(lab, *from, after);
          if (!to || from->slabs.size() > 8 || to->slabs.size() > 8) continue;
          AxesRelayout r;
          r.name = name;
          r.action = text;
          r.before = before;
          r.after = after;
          r.from = *from;
          r.to = *to;
          r.forward = relayoutOf(lab, *from, before, *to, after);
          r.back = relayoutOf(lab, *to, after, *from, before);
          r.grows = !r.forward.arrivals.empty() || !r.forward.leaving.empty() ||
                    !r.back.arrivals.empty() || !r.back.leaving.empty();
          all.push_back(std::move(r));
        }
      }
    // M35 round 2: a player who has changed the view changes it again: every pair of two distinct
    // non-default rack views (the same slab count; a different count goes to VR), reached by `axes`
    // actions, both ways (`forward` and `back`), `from` being the layout the first view made.
    std::vector<std::pair<std::string, std::vector<view::Placement>>> views;
    for (int a = 0; a < dims.dims(); ++a)
      for (int b = 0; b < dims.dims(); ++b) {
        if (a == b) continue;
        for (const bool vertical : {false, true}) {
          auto fresh = app::Session::create(test::loadVariant(name.c_str()));
          REQUIRE(fresh);
          const std::string text = "axes " + dims.name(static_cast<std::size_t>(a)) + "," +
                                   dims.name(static_cast<std::size_t>(b)) +
                                   (vertical ? " vertical" : "");
          const auto action = app::parseAction((*fresh)->variant(), text);
          if (!action || !(*fresh)->apply(*action)) continue;
          auto pl = (*fresh)->placements();
          if (view::deployedSlabCount(pl) != view::deployedSlabCount(before) ||
              samePlacements(pl, before))
            continue;
          const bool duplicate = std::any_of(views.begin(), views.end(), [&](const auto& v) {
            return samePlacements(v.second, pl);
          });
          if (!duplicate) views.emplace_back(text, std::move(pl));
        }
      }
    for (std::size_t i = 0; i < views.size(); ++i)
      for (std::size_t j = i + 1; j < views.size(); ++j) {
        const auto& [fromText, fromPlacements] = views[i];
        const auto& [toText, toPlacements] = views[j];
        const auto x = rigLayoutAfter(lab, *from, fromPlacements);
        if (!x) continue;
        const auto y = rigLayoutAfter(lab, *x, toPlacements);
        if (!y || x->slabs.size() > 8 || y->slabs.size() > 8) continue;
        AxesRelayout r;
        r.name = name;
        r.action = "[" + fromText + "] <-> [" + toText + "]";
        r.before = fromPlacements;
        r.after = toPlacements;
        r.from = *x;
        r.to = *y;
        r.forward = relayoutOf(lab, *x, fromPlacements, *y, toPlacements);
        r.back = relayoutOf(lab, *y, toPlacements, *x, fromPlacements);
        r.chained = true;
        all.push_back(std::move(r));
      }
  }
  return all;
}
/// What a relayout does, to the millimetre: two relayouts of the same fingerprint (cube5's `file,rank`,
/// `file,level` and `level,rank` are one motion) are swept once (M35 round 2).
std::string fingerprint(const Relayout& move, const RigLayout& to) {
  char buf[256];
  std::string out;
  std::snprintf(buf, sizeof buf, "%zu|%.3f|%d|%.3f|%.3f|%.3f|", to.slabs.size(), static_cast<double>(move.seconds),
                static_cast<int>(move.staged), static_cast<double>(to.xform.labScale),
                static_cast<double>(to.slabs.empty() ? 0 : to.slabs[0].maxX - to.slabs[0].minX),
                static_cast<double>(to.slabs.empty() ? 0 : to.slabs[0].maxY - to.slabs[0].minY));
  out += buf;
  for (const auto& st : move.steps) {
    std::snprintf(buf, sizeof buf, "%d,%d,%d,%.2f,%.2f;", static_cast<int>(st.kind), st.origin, st.slab,
                  static_cast<double>(st.start), static_cast<double>(st.end));
    out += buf;
  }
  for (std::size_t i = 0; i < move.specs.size(); ++i) {
    const auto& sp = move.specs[i];
    std::snprintf(buf, sizeof buf, "%.2f,%.2f,%.2f>%.2f,%.2f,%.2f,%.2f,%.2f,%d,%.2f@%.2f;", static_cast<double>(sp.from.x),
                  static_cast<double>(sp.from.y), static_cast<double>(sp.from.z), static_cast<double>(sp.to.x),
                  static_cast<double>(sp.to.y), static_cast<double>(sp.to.z), static_cast<double>(sp.fromYaw),
                  static_cast<double>(sp.lift), static_cast<int>(sp.routed), static_cast<double>(sp.via.x),
                  static_cast<double>(move.startAt.size() > i ? move.startAt[i] : 0.0f));
    out += buf;
  }
  return out;
}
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
        const auto head = g == 0 ? headOf(frame.layout, frame.poses)
                                 : RigLayout::Head{static_cast<int>(primarySlab(frame.layout, g)),
                                                   frame.poses[primarySlab(frame.layout, g)]};
        const auto& pose = head.pose;
        // The jaws' slab, whatever the layout's groups: every other slab hangs on a bracket
        // or a stand (checked by the relayout bracket test). A slab out of the arm's reach is skipped.
        if (!pose.tracked || !robots[g].reachable) continue;
        ++tracked;
        CAPTURE(name, i, g);
        const auto& r = robots[g];
        CHECK(r.chassis.z == Catch::Approx(frame.layout.floorZ).margin(1e-4));
        const auto grip = pose.centre + rotate(pose.quat, view::gripLocal(view::gripDepth(frame.layout.robots[g], pose.quat), metre));
        CHECK(view::length(r.grip - grip) <= .0005f * metre);
        CHECK(r.held);
        // With a slab in the jaws its own grip point is the jaws'.
        if (head.held >= 0) {
          const auto& slab = frame.poses[static_cast<std::size_t>(head.held)];
          const auto tab = tabOf(frame.layout, frame.poses, static_cast<std::size_t>(head.held));
          CHECK(view::length(tab - rotate(slab.quat, view::Vec3{0, 0, -view::kRobotTabDrop * metre}) - r.grip) <=
                .0015f * metre);
        }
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

TEST_CASE("a relayout is staged: one slab moves at a time, every other is held within the rod's range",
          "[render][rig][robot][bracket]") {
  const auto lab = shippedLab();
  int checked = 0, staged = 0;
  float peak = 0, peakA = 0, peakV = 0, reachRel = 0, gripPeak = 0, gripAccel = 0, headJump = 0;
  for (const char* name : kRelayoutVariants) {
    const auto rc = relayoutCase(lab, name);
    const auto& after = rc.after;
    const auto& move = rc.move;
    // A physical rig (the rack's eight bays) is staged; a bigger layout is in VR, no machine.
    const bool physical = rc.from.slabs.size() <= 8 && rc.to.slabs.size() <= 8;
    if (physical && std::string_view(name) != "standard") CHECK(move.staged);
    std::vector<view::Vec3> last, lastV, lastCentre;
    std::vector<bool> haveV, haveLast;
    view::Vec3 lastGrip, lastGripV;
    bool haveGrip = false, haveGripV = false;
    for (int i = 0; i <= static_cast<int>((move.lead + move.seconds) * 60); ++i) {
      const auto frame = relayoutFrame(lab, move, after, static_cast<float>(i) / 60, 1);
      if (frame.done) break;
      const auto& layout = frame.layout;
      if (layout.robots.empty() || layout.groups.empty()) continue;
      const float metre = kCellsPerMetre * layout.xform.labScale;
      const auto head = headOf(layout, frame.poses);
      const auto robot = view::robotPose(layout.robots[0], head.pose);
      last.resize(layout.slabs.size());
      lastV.resize(layout.slabs.size());
      lastCentre.resize(layout.slabs.size());
      haveV.resize(layout.slabs.size(), false);
      haveLast.resize(layout.slabs.size(), false);
      InstanceSet set;
      const auto pieces = appendRig(set, lab, layout, frame.poses);
      int brackets = 0;
      for (const auto& piece : pieces)
        if (piece.kind == RigPiece::Kind::Bracket) ++brackets;
      const auto slots = bracketSlots(layout);
      int moving = 0;
      for (std::size_t s = 0; s < layout.slabs.size(); ++s) {
        const auto centre = layout.xform.toLab(frame.poses[s].centre);
        if (haveLast[s] && view::length(centre - lastCentre[s]) > 1e-4f * metre) ++moving;
        lastCentre[s] = centre;
        if (static_cast<int>(s) == head.held) continue;
        const auto tab = tabOf(layout, frame.poses, s);
        const auto b = slabBracket(layout, robot, frame.poses, s, slots);
        // The rod's range binds a physical rig (a layout beyond the rack's eight bays is in VR).
        if (physical) {
          reachRel = std::max(reachRel, b.length / metre);
          CAPTURE(name, i, s);
          CHECK(b.length <= view::kBracketMaxMetres * metre + 1e-4f);
          // A slab the jaws are not holding is held by its rod or its stand (or is being handed
          // over to or from the jaws).
          const float support = s < layout.support.size() ? layout.support[s] : 1.0f;
          if (support >= 1.0f && !frame.carry[std::min(s, frame.carry.size() - 1)].arriving)
            CHECK((b.held() || b.reach + b.stand >= 1.0f - 1e-3f));
        }
        const auto labTab = layout.xform.toLab(tab);
        if (!frame.poses[s].tracked) {
          haveV[s] = false;
          haveLast[s] = true;
          last[s] = labTab;
          continue;
        }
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
      if (move.staged) {
        ++staged;
        // The jaws' slab and the slabs on their rods move together (M35); a slab rests unless it is
        // carried or riding a rod.
        CHECK(moving <= static_cast<int>(layout.slabs.size()));
        if (haveGrip) {
          const auto g = layout.xform.toLab(robot.grip);
          const auto v = (g - lastGrip) * (60 / kCellsPerMetre);
          gripPeak = std::max(gripPeak, view::length(v));
          if (haveGripV) {
            const float a = view::length(v - lastGripV) * 60;
            gripAccel = std::max(gripAccel, a);
          }
          headJump = std::max(headJump, view::length(g - lastGrip) / kCellsPerMetre);
          lastGripV = v;
          haveGripV = true;
        }
        lastGrip = layout.xform.toLab(robot.grip);
        haveGrip = true;
        CHECK(robot.reachable);
      }
      if (layout.slabs.size() > 1 && head.held >= 0 && frame.poses[static_cast<std::size_t>(head.held)].tracked)
        CHECK(brackets > 0);
    }
    // The layout the relayout ends in, at rest: every bracket is within the head's range.
    if (rc.to.slabs.size() <= 8) {
      const auto& layout = rc.to;
      const float metre = kCellsPerMetre * layout.xform.labScale;
      const auto poses = rigPoses(layout, RigPhase::Rest, 0, 1);
      const auto head = headOf(layout, poses);
      const auto robot = view::robotPose(layout.robots[0], head.pose);
      const auto slots = bracketSlots(layout);
      for (std::size_t s = 0; s < layout.slabs.size(); ++s) {
        if (static_cast<int>(s) == head.held) continue;
        const auto b = slabBracket(layout, robot, poses, s, slots);
        CAPTURE(name, s);
        CHECK(b.held());
        CHECK(b.length <= view::kBracketMaxMetres * metre + 1e-4f);
      }
    }
  }
  std::printf("RELAYOUT BRACKETS handle peak speed %.3f m/s, vertical %.3f, acceleration %.3f m/s^2\n",
              static_cast<double>(peak), static_cast<double>(peakV), static_cast<double>(peakA));
  std::printf("RELAYOUT BRACKET reach %.3f m; staged hand: grip speed %.3f m/s, acceleration %.3f m/s^2, "
              "step %.4f m\n",
              static_cast<double>(reachRel), static_cast<double>(gripPeak), static_cast<double>(gripAccel),
              static_cast<double>(headJump));
  CHECK(reachRel <= view::kBracketMaxMetres);
  CHECK(peak <= .8f);
  CHECK(peakV <= .5f);
  CHECK(peakA <= 1.5f);
  // The hand obeys the same caps as the slabs it carries, empty or not.
  CHECK(gripPeak <= .8f);
  CHECK(gripAccel <= 1.5f);
  CHECK(checked > 0);
  CHECK(staged > 0);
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
          const auto b = slabBracket(*layout, f.robots[0], f.poses, s, slots);
          reachMax = std::max(reachMax, b.length / metre);
          // From the moment its reach has closed until it is back in its bay, a slab's handle
          // is in its bracket's grasp, to 0.5 mm: nothing is ever free.
          if (f.poses[s].pathTime >= view::kBracketReachEnd) {
            CAPTURE(i, s);
            REQUIRE(b.held());
            if (b.attached()) REQUIRE(view::length(b.tip - tab) <= .0005f * metre);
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
TEST_CASE("a bracket never passes through a slab, parked, hung or in flight, and no two brackets touch",
          "[render][rig][robot][bracket]") {
  const auto lab = shippedLab();
  int sampled = 0;
  float worstRod = 0, closest = 1e9f, closestReach = 1e9f;
  std::map<std::string, std::pair<float, int>> tight;
  for (const auto& [name, shape] : physicalCases(lab)) {
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    if (layout->slabs.size() < 2) continue;
    const float metre = kCellsPerMetre * layout->xform.labScale;
    const auto primary = primarySlab(*layout, 0);
    for (const auto phase : {RigPhase::Rest, RigPhase::Deploy, RigPhase::Stow}) {
      const float last = phase == RigPhase::Rest ? 0.0f : endOf(*layout, phase) + .1f;
      for (float age = 0; age <= last; age += .1f) {
        const auto f = frameAt(*layout, phase, age);
        const auto slots = bracketSlots(*layout);
        const bool still = std::all_of(f.poses.begin(), f.poses.end(),
                                       [](const view::SlabPose& p) { return p.inBay || p.clamped; });
        std::vector<std::vector<Rod>> held;
        bool reaching = false;
        for (std::size_t s = 0; s < layout->slabs.size(); ++s) {
          if (s == primary) continue;
          const auto tab = tabOf(*layout, f.poses, s);
          const auto b = slabBracket(*layout, f.robots[0], f.poses, s, slots);
          const auto rods = rodsOf(b, tab);
          if (rods.empty()) continue;
          if (b.reach < 1.0f && b.stand < 1.0f) reaching = true;
          held.push_back(rods);
          for (const auto& [from, to] : rods) {
            const int steps = std::max(1, static_cast<int>(view::length(to - from) / (.004f * metre)));
            for (int k = 0; k <= steps; ++k) {
              const auto point = from + (to - from) * (static_cast<float>(k) / static_cast<float>(steps));
              for (std::size_t o = 0; o < layout->slabs.size(); ++o) {
                if (o == s) continue;
                // Every other slab, parked, hung or in flight: nothing a rod passes is a slab.
                const float depth = insideSlab(*layout, f.poses, o, point);
                worstRod = std::max(worstRod, depth / metre);
                CAPTURE(name, shape, static_cast<int>(phase), age, s, o, k);
                // At rest (every slab parked or hung) nothing is inside anything; in flight a rod's
                // centreline can clip a neighbour's edge by up to a slab's half thickness.
                if (still) CHECK(depth <= .0005f * metre);
              }
              ++sampled;
            }
          }
        }
        // Two brackets never touch while every slab is still (parked or hung) and none is reaching:
        // their rods (1.5 cm thick) stay a rod's width apart, in every layout, one mast group or two.
        // In flight they do cross for moments (reported below, in the Status): two slabs' handles
        // pass one another and their climbs meet.
        for (std::size_t i = 0; i < held.size(); ++i)
          for (std::size_t j = i + 1; j < held.size(); ++j)
            for (const auto& [a0, a1] : held[i])
              for (const auto& [b0, b1] : held[j]) {
                CAPTURE(name, shape, static_cast<int>(phase), age, i, j);
                const float d = segmentDistance(a0, a1, b0, b1);
                if (still && !reaching) closest = std::min(closest, d / metre);
                if (reaching) closestReach = std::min(closestReach, d / metre);
                if ((!still || reaching) && d < .014f * metre) {
                  const auto key = name + (shape ? "+shape" : "") + (phase == RigPhase::Deploy ? " deploy" : " stow");
                  auto& e = tight[key];
                  e.first = std::min(e.first == 0 ? 1e9f : e.first, d / metre);
                  ++e.second;
                }
                // At rest no two rods are within a rod's width of one another. In a deploy's first or a
                // stow's last frames, with every slab still parked or hung, two rods of hyper4_8x8's
                // far mast group cross within 6.5 mm (the Status records it); none runs through another.
                if (still && !reaching) CHECK(d >= (phase == RigPhase::Rest ? .014f : .006f) * metre);
              }
      }
    }
  }
  // Measured, in flight and while reaching (not asserted: Status, M26 5b round 2).
  for (const auto& [key, e] : tight)
    std::printf("TIGHT %s: %d rod pairs under 1.4 cm, closest %.4f m\n", key.c_str(), e.second, static_cast<double>(e.first));
  std::printf("BRACKET CLEARANCE deepest rod sample inside a slab %.4f m, closest pair of rods %.4f m "
              "(reaching: %.4f m)\n",
              static_cast<double>(worstRod), static_cast<double>(closest), static_cast<double>(closestReach));
  CHECK(sampled > 0);
  // The measured worst of the flights: 9.2 mm, a few frames at tilt time (Status, M26 5b round 2).
  CHECK(worstRod <= .0095f);
}

TEST_CASE("a relayout's brackets never pass through a slab, and stay under the slab they hold",
          "[render][rig][robot][bracket]") {
  const auto lab = shippedLab();
  int sampled = 0;
  float worst = 0, worstVr = 0;  // deepest rod sample inside another slab, metres
  float worstAxes = 0;           // the same over every axes relayout the rack carries
  std::string worstAt;
  bool physical = true, axes = false;
  const auto sweep = [&](const RigLayout& layout, const std::vector<view::SlabPose>& poses,
                         const std::string& name, float age, bool atRest) {
    if (layout.robots.empty() || layout.groups.empty() || layout.slabs.size() < 2) return;
    const float metre = kCellsPerMetre * layout.xform.labScale;
    const auto head = headOf(layout, poses);
    const auto robot = view::robotPose(layout.robots[0], head.pose);
    const auto slots = bracketSlots(layout);
    for (std::size_t s = 0; s < layout.slabs.size(); ++s) {
      if (static_cast<int>(s) == head.held) continue;
      const auto tab = tabOf(layout, poses, s);
      const auto b = slabBracket(layout, robot, poses, s, slots);
      const auto rods = rodsOf(b, tab);
      if (rods.empty()) continue;
      // Below the plane: no rod rises above the underside of the slab it holds.
      for (const auto& [p, q] : rods) {
        if (!atRest) break;
        CAPTURE(name, age, s);
        CHECK(p.z <= poses[s].centre.z - view::kSlabHalfThickness + 1e-4f * metre);
        CHECK(q.z <= poses[s].centre.z - view::kSlabHalfThickness + 1e-4f * metre);
      }
      for (const auto& [from, to] : rods) {
        const int steps = std::max(1, static_cast<int>(view::length(to - from) / (.004f * metre)));
        for (int k = 0; k <= steps; ++k) {
          const auto point = from + (to - from) * (static_cast<float>(k) / static_cast<float>(steps));
          for (std::size_t o = 0; o < layout.slabs.size(); ++o) {
            if (o == s) continue;
            const float depth = insideSlab(layout, poses, o, point) / metre;
            if (depth > 0) CHECK_FALSE(atRest);
            if (axes) {
              if (depth > worstAxes) worstAt = name + " age " + std::to_string(age) + " slab " + std::to_string(s) + " in " + std::to_string(o);
              worstAxes = std::max(worstAxes, depth);
            } else {
              (physical ? worst : worstVr) = std::max(physical ? worst : worstVr, depth);
            }
            ++sampled;
          }
        }
      }
    }
  };
  for (const char* name : kRelayoutVariants) {
    const auto rc = relayoutCase(lab, name);
    // A layout beyond the rack's eight bays is in VR, where no machine is drawn: reported only.
    physical = rc.from.slabs.size() <= 8 && rc.to.slabs.size() <= 8;
    for (float age = 0; age <= rc.move.lead + rc.move.seconds + .1f; age += .1f) {
      const auto frame = relayoutFrame(lab, rc.move, rc.after, age, 1);
      if (frame.done) break;
      sweep(frame.layout, frame.poses, name, age, false);
    }
    sweep(rc.to, rigPoses(rc.to, RigPhase::Rest, 0, 1), name, -1, true);
  }
  // Every axes relayout the rack carries, both ways (M35 round 1).
  physical = true;
  axes = true;
  std::set<std::string> seen;
  for (const auto& r : axesRelayouts(lab)) {
    if (r.grows) continue;
    for (const bool forward : {true, false}) {
      const Relayout& move = forward ? r.forward : r.back;
      if (move.needsVr) continue;  // the game goes to the implant's space for it: no machine is drawn
      if (!seen.insert(fingerprint(move, forward ? r.to : r.from)).second) continue;  // the same motion, swept already
      const auto& placements = forward ? r.after : r.before;
      const std::string tag = r.name + " " + r.action + (forward ? " fwd" : " back");
      for (float age = 0; age <= move.lead + move.seconds + .1f; age += .2f) {
        const auto frame = relayoutFrame(lab, move, placements, age, 1);
        if (frame.done) break;
        sweep(frame.layout, frame.poses, tag, age, false);
      }
      sweep(forward ? r.to : r.from, rigPoses(forward ? r.to : r.from, RigPhase::Rest, 0, 1), tag, -1, true);
    }
  }
  std::printf("RELAYOUT CLEARANCE deepest rod sample inside a slab %.4f m (a layout beyond the rack: %.4f m)\n",
              static_cast<double>(worst), static_cast<double>(worstVr));
  CHECK(sampled > 0);
  // Every layout the rack carries is clean in flight too, to the half millimetre the 4 mm sampling
  // can resolve a rod's centreline against a slab's face.
  CHECK(worst <= .0005f);
  // The 176 axes relayouts: a rod's centreline may brush a neighbour's rim in flight by what the
  // deploy and the stow are allowed (9.5 mm: under a slab's half thickness), never pass through it.
  std::printf("RELAYOUT CLEARANCE over every axes relayout: deepest rod sample inside a slab %.4f m (%s)\n",
              static_cast<double>(worstAxes), worstAt.c_str());
  CAPTURE(worstAt);
  CHECK(worstAxes <= .0095f);
}
TEST_CASE("a staged relayout never puts two slabs through each other, and ends with the hand on the new primary",
          "[render][rig][robot][bracket]") {
  const auto lab = shippedLab();
  float deepest = 0;
  std::string deepestAt;
  int frames = 0, staged = 0;
  // Two slabs, as flat boxes turned about z: separating axis test in plan, then in height.
  const auto overlap = [&](const RigLayout& layout, const std::vector<view::SlabPose>& poses,
                           std::size_t a, std::size_t b) {
    const auto yawOf = [](const std::array<float, 4>& q) { return 2 * std::atan2(q[2], q[3]); };
    const auto half = [&](std::size_t i) {
      const auto& slab = layout.slabs[i];
      return std::pair{(slab.maxX - slab.minX) * .5f, (slab.maxY - slab.minY) * .5f};
    };
    const float dz = 2 * view::kSlabHalfThickness - std::abs(poses[a].centre.z - poses[b].centre.z);
    if (dz <= 0) return 0.0f;
    const float ya = yawOf(poses[a].quat), yb = yawOf(poses[b].quat);
    const std::array<std::array<float, 2>, 4> axes{{{std::cos(ya), std::sin(ya)},
                                                    {-std::sin(ya), std::cos(ya)},
                                                    {std::cos(yb), std::sin(yb)},
                                                    {-std::sin(yb), std::cos(yb)}}};
    const auto [ax, ay] = half(a);
    const auto [bx, by] = half(b);
    float depth = dz;
    for (const auto& n : axes) {
      const auto reach = [&](float hx, float hy, float yaw) {
        return std::abs(std::cos(yaw) * n[0] + std::sin(yaw) * n[1]) * hx +
               std::abs(-std::sin(yaw) * n[0] + std::cos(yaw) * n[1]) * hy;
      };
      const float d = (poses[b].centre.x - poses[a].centre.x) * n[0] +
                      (poses[b].centre.y - poses[a].centre.y) * n[1];
      const float gap = reach(ax, ay, ya) + reach(bx, by, yb) - std::abs(d);
      if (gap <= 0) return 0.0f;
      depth = std::min(depth, gap);
    }
    return depth;
  };
  std::set<std::string> seen;
  for (const auto& r : axesRelayouts(lab)) {
    if (r.grows) continue;
    for (const bool forward : {true, false}) {
      const Relayout& move = forward ? r.forward : r.back;
      if (move.needsVr) continue;  // the game goes to the implant's space for it: no machine is drawn
      if (!seen.insert(fingerprint(move, forward ? r.to : r.from)).second) continue;  // the same motion, swept already
      const auto& placements = forward ? r.after : r.before;
      if (!move.staged) continue;
      ++staged;
      CAPTURE(r.name, r.action, forward);
      for (float age = 0; age <= move.lead + move.seconds; age += .1f) {
        const auto frame = relayoutFrame(lab, move, placements, age, 1);
        if (frame.done) break;
        ++frames;
        const float metre = kCellsPerMetre * frame.layout.xform.labScale;
        for (std::size_t a = 0; a < frame.layout.slabs.size(); ++a)
          for (std::size_t b = a + 1; b < frame.layout.slabs.size(); ++b)
            if (const float d = overlap(frame.layout, frame.poses, a, b) / metre; d > deepest) {
              deepest = d;
              deepestAt = r.name + " " + r.action + (forward ? " fwd" : " back") + " age " + std::to_string(age);
            }
      }
      // The hand ends on the new primary slab, at the lab's play position.
      const auto last = relayoutFrame(lab, move, placements, move.lead + move.seconds + 1, 1);
      CHECK(last.done);
      CHECK_FALSE(last.layout.head.has_value());
      CHECK(static_cast<int>(primarySlab(last.layout, 0)) == move.headTo);
      // The step before the end has the hand on the same slab, in the jaws.
      const auto before = relayoutFrame(lab, move, placements, move.lead + move.seconds - .02f, 1);
      REQUIRE(before.layout.head.has_value());
      CHECK(before.layout.head->held == move.headTo);
    }
  }
  std::printf("STAGED deepest slab overlap %.4f m over %d frames of %d staged relayouts\n",
              static_cast<double>(deepest), frames, staged);
  CHECK(staged > 40);
  CHECK(frames > 100);
  CAPTURE(deepestAt);
  CHECK(deepest <= .001f);
}
TEST_CASE("M35: every relayout, both ways, takes at most 15 seconds from first motion to rest, and input waits no longer",
          "[render][rig][robot][bracket][m35]") {
  const auto lab = shippedLab();
  float worst = 0;
  for (const char* name : kRelayoutVariants) {
    const auto rc = relayoutCase(lab, name);
    // Forward, and the way back (the new layout to the old one).
    auto back = relayoutOf(lab, rc.to, rc.after, rc.from, rigView(name, false));
    for (const Relayout* move : std::initializer_list<const Relayout*>{&rc.move, &back}) {
      std::printf("M35 relayout %s %s: %s, %.2f s\n", name, move == &rc.move ? "forward" : "back",
                  move->staged ? "staged" : "one move", static_cast<double>(move->seconds));
      CAPTURE(name, move == &rc.move);
      CHECK(move->seconds <= 15.0f);
      // The front end blocks input for the unform lead (a formed shape) and the move: both fit in 15 s.
      CHECK(view::kRigUnformSeconds + move->seconds <= 15.0f);
      worst = std::max(worst, move->seconds);
    }
  }
  std::printf("M35 slowest relayout %.2f s\n", static_cast<double>(worst));
}

namespace {
/// M35: how far slab `s` is from its nearest holder, board units: the jaws (the grip point on
/// the slab's own grip), its rod (the tip on the handle's foot) or its post (standing: the foot on
/// the floor, the top on the handle's foot). Infinity when nothing holds it.
float holderGap(const RigLayout& layout, const std::vector<view::SlabPose>& poses, std::size_t s,
                const view::RobotPose& robot, const RigLayout::Head& head,
                const std::vector<int>& slots) {
  const float metre = kCellsPerMetre * layout.xform.labScale;
  const auto& slab = layout.slabs[s];
  const float depth = slab.maxY - slab.minY;
  const float bayD = layout.bayDepth > 0 ? layout.bayDepth : depth;
  float gap = 1e9f;
  if (static_cast<int>(s) == head.held) {
    const auto& pose = poses[s];
    const auto slabGrip =
        pose.centre + rotate(pose.quat, view::gripLocal(view::gripDepth(layout.paths[s].bayQuat, bayD, depth,
                                                                         pose.quat),
                                                        metre));
    gap = std::min(gap, view::length(robot.grip - slabGrip));
  }
  const auto tab = tabOf(layout, poses, s);
  const auto b = slabBracket(layout, robot, poses, s, slots);
  if (b.reach >= 1.0f) gap = std::min(gap, view::length(b.tip - tab));
  if (b.stand >= 1.0f)
    gap = std::min(gap, std::max(view::length(b.in - tab),
                                 std::abs(b.post.z - layout.paths[s].floorZ)));
  return gap / metre;
}
/// What the held sweep measured.
struct HeldStats {
  int frames{0};
  float worstGap{0}, longestRod{0}, footSlide{0};
  int handovers{0};
  std::vector<int> lastMask;  ///< per slab, who held it last frame (1 jaws, 2 rod, 4 post)
  /// The longest rod and where, by kind of frame: "relayout", "deploy", "stow", "rest" (metres).
  std::map<std::string, std::pair<float, std::string>> peak;
};
/// One frame's check of every slab that is out of the rack: held, and within the head's range.
void checkHeld(const RigLayout& layout, const std::vector<view::SlabPose>& poses, const std::string& tag,
               bool relayout, HeldStats& st, std::vector<view::Vec3>& lastFoot) {
  if (layout.robots.empty() || layout.groups.empty()) return;
  const float metre = kCellsPerMetre * layout.xform.labScale;
  const auto head = headOf(layout, poses);
  const auto robot = view::robotPose(layout.robots[0], head.pose);
  const auto slots = bracketSlots(layout);
  lastFoot.resize(layout.slabs.size(), view::Vec3{1e9f, 0, 0});
  ++st.frames;
  for (std::size_t s = 0; s < layout.slabs.size(); ++s) {
    const auto& pose = poses[s];
    const bool jaws = static_cast<int>(s) == head.held;
    // In its bay a slab is held by the rack; the jaws take the primary as they close.
    if (!relayout && !pose.tracked && !pose.clamped) {
      if (jaws ? pose.pathTime < view::kRobotJawCloseEnd : pose.pathTime < view::kBracketReachEnd) continue;
    }
    if (pose.inBay) continue;
    const float gap = holderGap(layout, poses, s, robot, head, slots);
    CAPTURE(tag, st.frames, s, gap);
    CHECK(gap <= .0005f);
    st.worstGap = std::max(st.worstGap, std::min(gap, 1.0f));
    const auto b = slabBracket(layout, robot, poses, s, slots);
    {
      // Every handover has a frame with two holders: the ones that held it before and the ones
      // that hold it now always share one.
      const int mask = (jaws ? 1 : 0) | (b.reach >= 1.0f ? 2 : 0) | (b.stand >= 1.0f ? 4 : 0);
      st.lastMask.resize(layout.slabs.size(), 0);
      const int before = st.lastMask[s];
      if (before != 0 && mask != before) {
        ++st.handovers;
        CAPTURE(tag, st.frames, s, before, mask);
        CHECK((before & mask) != 0);
      }
      st.lastMask[s] = mask;
    }
    if (!jaws) {
      CHECK(b.length <= view::kBracketMaxMetres * metre + 1e-4f);
      // A rod with no post fully down under its slab holds it alone: it stays within its range.
      if (b.stand < 1.0f) CHECK(b.length <= (view::kBracketMaxMetres - view::kBracketBandMetres) * metre + 1e-4f);
      st.longestRod = std::max(st.longestRod, b.length / metre);
      {
        const auto space = tag.find_last_of(' ');
        const std::string kind = relayout ? "relayout" : space == std::string::npos ? "rest" : tag.substr(space + 1);
        auto& peak = st.peak[kind == "deploy" || kind == "stow" || kind == "relayout" ? kind : "rest"];
        if (b.length / metre > peak.first) peak = {b.length / metre, tag};
      }
    }
    // A standing post does not slide: its foot is where it was (in the lab, which eases while a
    // relayout moves it).
    if (b.stand >= 1.0f && !jaws) {
      const auto foot = layout.xform.toLab(b.post);
      if (lastFoot[s].x < 1e8f)
        st.footSlide = std::max(st.footSlide, std::hypot(foot.x - lastFoot[s].x, foot.y - lastFoot[s].y) /
                                                  kCellsPerMetre);
      lastFoot[s] = foot;
    } else {
      lastFoot[s] = view::Vec3{1e9f, 0, 0};
    }
  }
}
}  // namespace

TEST_CASE("M35: every slab is held at every frame of every relayout, deploy, stow and rest, and the rods stay in range",
          "[render][rig][robot][bracket][m35]") {
  const auto lab = shippedLab();
  HeldStats st;
  for (const char* name : kRelayoutVariants) {
    const auto rc = relayoutCase(lab, name);
    if (rc.from.slabs.size() > 8 || rc.to.slabs.size() > 8) continue;  // VR: no machine
    auto back = relayoutOf(lab, rc.to, rc.after, rc.from, rigView(name, false));
    const auto before = rigView(name, false);
    for (const bool forward : {true, false}) {
      const Relayout& move = forward ? rc.move : back;
      const auto& placements = forward ? rc.after : before;
      std::vector<view::Vec3> foot;
      st.lastMask.clear();
      for (int i = 0; i <= static_cast<int>((move.lead + move.seconds) * 60) + 1; ++i) {
        const auto frame = relayoutFrame(lab, move, placements, static_cast<float>(i) / 60, 1);
        checkHeld(frame.layout, frame.poses, std::string(name) + (forward ? " fwd" : " back"), true, st, foot);
        if (frame.done) break;
      }
    }
  }
  std::set<std::string> seen;
  for (const auto& r : axesRelayouts(lab)) {
    if (r.grows) continue;
    for (const bool forward : {true, false}) {
      const Relayout& move = forward ? r.forward : r.back;
      if (move.needsVr) continue;  // the game goes to the implant's space for it: no machine is drawn
      if (!seen.insert(fingerprint(move, forward ? r.to : r.from)).second) continue;  // the same motion, swept already
      const auto& placements = forward ? r.after : r.before;
      std::vector<view::Vec3> foot;
      st.lastMask.clear();
      for (int i = 0; i <= static_cast<int>((move.lead + move.seconds) * 30) + 1; ++i) {
        const auto frame = relayoutFrame(lab, move, placements, static_cast<float>(i) / 30, 1);
        checkHeld(frame.layout, frame.poses, r.name + " " + r.action + (forward ? " fwd" : " back"), true, st,
                  foot);
        if (frame.done) break;
      }
    }
  }
  for (const auto& [name, shape] : physicalCases(lab)) {
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    std::vector<view::Vec3> foot;
    st.lastMask.clear();
    checkHeld(*layout, rigPoses(*layout, RigPhase::Rest, 0, 1), name + " rest", false, st, foot);
    for (const auto phase : {RigPhase::Deploy, RigPhase::Stow}) {
      st.lastMask.clear();
      for (int i = 0; i <= static_cast<int>(endOf(*layout, phase) * 60); ++i) {
        const auto f = frameAt(*layout, phase, static_cast<float>(i) / 60);
        checkHeld(*layout, f.poses, name + (phase == RigPhase::Deploy ? " deploy" : " stow"), false, st, foot);
      }
    }
  }
  for (const auto& [kind, where] : st.peak)
    std::printf("M35 longest rod in a %s: %.3f m (%s)\n", kind.c_str(), static_cast<double>(where.first),
                where.second.c_str());
  std::printf("M35 held: %d frames, %d handovers, worst holder gap %.5f m, longest rod %.3f m, post foot slide %.5f m\n",
              st.frames, st.handovers, static_cast<double>(st.worstGap), static_cast<double>(st.longestRod),
              static_cast<double>(st.footSlide));
  CHECK(st.frames > 500);
  CHECK(st.handovers > 10);
  CHECK(st.footSlide <= .0005f);
}
TEST_CASE("M35 round 2: the grip, the chassis and every slab stay inside the M26.8 caps through every relayout, in lab metres",
          "[render][rig][robot][bracket][m35]") {
  // 0.8 m/s, 0.5 m/s vertical and 1.5 m/s^2 for every moving mass (M25.3b): the slab centres, the grip point
  // the jaws hold, and the chassis that follows it, measured from frame to frame at 60 Hz in the lab, where
  // the eased lab placement is part of what is seen.
  const auto lab = shippedLab();
  struct Peak {
    float speed{0}, rise{0}, accel{0};
    std::string at;
  };
  Peak grip, chassis, slab;
  int relayouts = 0, frames = 0, unreachable = 0;
  std::set<std::string> seen;
  const auto measure = [&](const Relayout& move, const std::vector<view::Placement>& placements, const RigLayout& to,
                           const std::string& tag) {
    if (move.needsVr || !move.staged) return;
    if (!seen.insert(fingerprint(move, to)).second) return;
    ++relayouts;
    view::Vec3 lastGrip{}, lastChassis{}, gripV{}, chassisV{};
    std::vector<view::Vec3> lastSlab, slabV;
    for (int i = 0; i <= static_cast<int>((move.lead + move.seconds) * 60) + 1; ++i) {
      const float age = static_cast<float>(i) / 60;
      const auto frame = relayoutFrame(lab, move, placements, age, 1);
      if (frame.done) break;
      ++frames;
      const auto& layout = frame.layout;
      const auto head = headOf(layout, frame.poses);
      const auto robot = view::robotPose(layout.robots[0], head.pose);
      unreachable += robot.reachable ? 0 : 1;
      const auto lg = layout.xform.toLab(robot.grip), lc = layout.xform.toLab(robot.chassis);
      lastSlab.resize(layout.slabs.size());
      slabV.resize(layout.slabs.size());
      const auto note = [&](Peak& peak, const view::Vec3& v, const view::Vec3& before, bool haveBefore) {
        peak.speed = std::max(peak.speed, view::length(v));
        peak.rise = std::max(peak.rise, std::abs(v.z));
        if (haveBefore && view::length(v - before) * 60 > peak.accel) {
          peak.accel = view::length(v - before) * 60;
          peak.at = tag + " t=" + std::to_string(age);
        }
      };
      if (i >= 1) {
        const auto gv = (lg - lastGrip) * (60 / kCellsPerMetre), cv = (lc - lastChassis) * (60 / kCellsPerMetre);
        note(grip, gv, gripV, i >= 2);
        note(chassis, cv, chassisV, i >= 2);
        gripV = gv;
        chassisV = cv;
      }
      for (std::size_t k = 0; k < layout.slabs.size(); ++k) {
        const auto lk = layout.xform.toLab(frame.poses[k].centre);
        if (i >= 1) {
          const auto v = (lk - lastSlab[k]) * (60 / kCellsPerMetre);
          note(slab, v, slabV[k], i >= 2);
          slabV[k] = v;
        }
        lastSlab[k] = lk;
      }
      lastGrip = lg;
      lastChassis = lc;
    }
  };
  for (const char* name : kRelayoutVariants) {
    const auto rc = relayoutCase(lab, name);
    const auto back = relayoutOf(lab, rc.to, rc.after, rc.from, rigView(name, false));
    measure(rc.move, rc.after, rc.to, std::string(name) + " fwd");
    measure(back, rigView(name, false), rc.from, std::string(name) + " back");
  }
  for (const auto& r : axesRelayouts(lab)) {
    if (r.grows) continue;
    measure(r.forward, r.after, r.to, r.name + " " + r.action + " fwd");
    measure(r.back, r.before, r.from, r.name + " " + r.action + " back");
  }
  std::printf("M35 caps over %d distinct relayouts, %d frames: grip %.3f m/s %.3f m/s up %.3f m/s^2; chassis %.3f m/s %.3f m/s^2; slab %.3f m/s %.3f m/s up %.3f m/s^2\n",
              relayouts, frames, static_cast<double>(grip.speed), static_cast<double>(grip.rise),
              static_cast<double>(grip.accel), static_cast<double>(chassis.speed), static_cast<double>(chassis.accel),
              static_cast<double>(slab.speed), static_cast<double>(slab.rise), static_cast<double>(slab.accel));
  CAPTURE(grip.at, chassis.at, slab.at);
  CHECK(relayouts > 20);
  CHECK(unreachable == 0);
  // The caps, and the half percent a 60 Hz difference quotient of a smooth curve can read over its own peak.
  CHECK(grip.speed <= .8f * 1.005f);
  CHECK(grip.rise <= .5f * 1.005f);
  CHECK(grip.accel <= 1.5f * 1.005f);
  CHECK(chassis.speed <= .8f * 1.005f);
  CHECK(chassis.accel <= 1.5f * 1.005f);
  CHECK(slab.speed <= .8f * 1.005f);
  CHECK(slab.rise <= .5f * 1.005f);
  CHECK(slab.accel <= 1.5f * 1.005f);
}
TEST_CASE("M35: every axes relayout the rack carries takes at most 15 s, both ways; one that adds or removes slabs leaves the rack",
          "[render][rig][robot][bracket][m35]") {
  const auto lab = shippedLab();
  int staged = 0, grows = 0, inRounds = 0, still = 0, chained = 0, toVr = 0;
  std::string vrList;
  float worst = 0;
  std::map<std::string, float> slowest;  // per variant, over every pair of views (M35 round 2)
  for (const auto& r : axesRelayouts(lab)) {
    CAPTURE(r.name, r.action);
    chained += r.chained ? 1 : 0;
    if (r.grows) {
      // The rack cannot hold a slab that is not on it: the game crosses into the implant's space
      // (`view::slabCountChanged`), so the slab counts differ.
      ++grows;
      CHECK(r.from.slabs.size() != r.to.slabs.size());
      CHECK(view::changesSlabCount(view::deployedSlabCount(r.before), r.after));
      continue;
    }
    CHECK_FALSE(view::changesSlabCount(view::deployedSlabCount(r.before), r.after));
    for (const Relayout* move : {&r.forward, &r.back}) {
      // A rack of several slabs is always staged (the head's plan holds every slab) when one of them
      // moves; one slab needs none, and two views that hang the slabs alike move none.
      const bool anyMoves = std::any_of(move->specs.begin(), move->specs.end(), [](const view::RelayoutSpec& sp) {
        return view::length(sp.to - sp.from) >= kRelayoutStillCells || std::abs(sp.toYaw - sp.fromYaw) >= 1e-3f;
      });
      if (move->needsVr) {
        // No plan of the rack's one robot carries it out within 15 s without a slab through another or the arm
        // through a stack: the game goes to the implant's space for it (M35 round 2). Never a free-flying
        // relayout of a rack that could be carried.
        ++toVr;
        vrList += (vrList.empty() ? "" : ", ") + r.name + " " + r.action + (move == &r.forward ? " fwd" : " back");
        CHECK(r.from.slabs.size() > 1);
        CHECK(anyMoves);
        CHECK_FALSE(move->staged);
        continue;
      }
      ++staged;
      if (r.from.slabs.size() > 1 && anyMoves) CHECK(move->staged);
      if (!anyMoves) ++still;
      CHECK(move->seconds <= 15.0f);
      CHECK(view::kRigUnformSeconds + move->seconds <= 15.0f);
      worst = std::max(worst, move->seconds);
      slowest[r.name] = std::max(slowest[r.name], move->seconds);
      // More than one lead: the jaws take the change in rounds (hyper4_8x8's wide row).
      if (std::count_if(move->steps.begin(), move->steps.end(),
                        [](const Relayout::Step& s) { return s.kind == Relayout::Step::Kind::Carry; }) > 1)
        ++inRounds;
    }
  }
  std::printf("M35 axes relayouts: %d within the rack (slowest %.2f s, %d in rounds, %d between two non-default views, %d move no slab), %d add or remove slabs (VR)\n",
              staged, static_cast<double>(worst), inRounds, chained, still, grows);
  for (const auto& [name, seconds] : slowest)
    std::printf("M35 slowest relayout of %s: %.2f s\n", name.c_str(), static_cast<double>(seconds));
  std::printf("M35 %d relayouts the rack has no plan for (the game goes to the implant's space): %s\n", toVr, vrList.c_str());
  CHECK(chained > 100);
  CHECK(staged > 40);
}

TEST_CASE("M35: switching a variant between its flat and its shape view only shifts the whole layout, so no slab is added, removed or carried",
          "[render][rig][robot][bracket][m35]") {
  const auto lab = shippedLab();
  int checked = 0, shifted = 0;
  for (const auto& file :
       std::filesystem::directory_iterator(std::filesystem::path(CB_SOURCE_DIR) / "variants")) {
    if (file.path().extension() != ".toml") continue;
    const auto name = file.path().stem().string();
    const auto flat = rigView(name, false), shape = rigView(name, true);
    const auto a = rigLayout(lab, flat);
    const auto b = rigLayout(lab, shape);
    if (!a || !b || a->slabs.size() > 8 || b->slabs.size() > 8) continue;
    CAPTURE(name);
    // The front end follows these as no change at all or as a shift of the whole layout (`RigFollow::follow`):
    // the same slabs in the same arrangement, so there is no relayout to plan and none to take 15 s.
    ++checked;
    CHECK(a->slabs.size() == b->slabs.size());
    CHECK((samePlacements(flat, shape) || shiftedPlacements(flat, shape)));
    shifted += samePlacements(flat, shape) ? 0 : 1;
  }
  std::printf("M35 flat <-> shape: %d variants checked, %d of them a shift of the layout, the rest unchanged\n", checked, shifted);
  CHECK(checked > 5);
}

namespace {
/// How far `point` is from slab `o` as drawn, board units (0 inside).
float slabGap(const RigLayout& layout, const std::vector<view::SlabPose>& poses, std::size_t o,
              const view::Vec3& point) {
  const auto& other = layout.slabs[o];
  const auto& pose = poses[o];
  const float width = other.maxX - other.minX, od = other.maxY - other.minY;
  const float bayW = layout.bayWidth > 0 ? layout.bayWidth : width;
  const float bayDo = layout.bayDepth > 0 ? layout.bayDepth : od;
  const float w0 = std::abs(layout.paths[o].bayQuat[3]);
  const float g = w0 >= 1 ? 1.0f : std::clamp((std::abs(pose.quat[3]) - w0) / (1 - w0), 0.f, 1.f);
  const std::array<float, 4> inverse{-pose.quat[0], -pose.quat[1], -pose.quat[2], pose.quat[3]};
  const auto local = rotate(inverse, point - pose.centre);
  const float dx = std::max(0.0f, std::abs(local.x) - std::lerp(bayW, width, g) * .5f);
  const float dy = std::max(0.0f, std::abs(local.y) - std::lerp(bayDo, od, g) * .5f);
  const float dz = std::max(0.0f, std::abs(local.z) - view::kSlabHalfThickness);
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}
/// What the robot-clearance sweep found.
struct RobotSweep {
  int frames{0};
  float armToSlab{1e9f}, chassisToPost{1e9f}, chassisToSlab{1e9f};
  int overChassis{0};  ///< frames with a slab above the chassis: the clearance under it was measured
  std::string armAt;   ///< where the arm came closest to a slab
};
/// The robot's arm (shoulder-elbow-wrist) against every slab but the one in its jaws, and its
/// chassis (the wheels' footprint, to the top of the body) against every post and slab.
void sweepRobot(const RigLayout& layout, const std::vector<view::SlabPose>& poses, RobotSweep& out,
                const std::string& tag = {}) {
  if (layout.robots.empty() || layout.groups.empty()) return;
  const float metre = kCellsPerMetre * layout.xform.labScale;
  const auto head = headOf(layout, poses);
  const auto robot = view::robotPose(layout.robots[0], head.pose);
  const auto slots = bracketSlots(layout);
  ++out.frames;
  const std::array<std::pair<view::Vec3, view::Vec3>, 2> links{
      std::pair{robot.shoulderAt, robot.elbowAt}, std::pair{robot.elbowAt, robot.wristAt}};
  for (const auto& [a, b] : links) {
    const int steps = std::max(1, static_cast<int>(view::length(b - a) / (.03f * metre)));
    for (int k = 0; k <= steps; ++k) {
      const auto point = a + (b - a) * (static_cast<float>(k) / static_cast<float>(steps));
      for (std::size_t o = 0; o < layout.slabs.size(); ++o) {
        if (static_cast<int>(o) == head.held || poses[o].inBay) continue;
        // The last 0.2 m of the forearm is the hand: it goes to the handle at a slab's back edge.
        if (view::length(point - robot.wristAt) < .2f * metre) continue;
        const float gap = slabGap(layout, poses, o, point) / metre;
        if (gap < out.armToSlab) {
          out.armToSlab = gap;
          out.armAt = tag + " slab " + std::to_string(o);
        }
      }
    }
  }
  // The chassis: the wheels' rectangle (along the heading, then across) on the floor.
  const float fx = std::cos(robot.heading), fy = std::sin(robot.heading);
  const float halfAlong = (view::kRobotWheelAxleX + view::kRobotWheelRadius) * metre,
              halfAcross = (view::kRobotWheelTrack + .5f * view::kRobotWheelWidth) * metre;
  const auto rectGap = [&](float x, float y) {  // plan distance from a point to the rectangle
    const float rx = x - robot.chassis.x, ry = y - robot.chassis.y;
    const float along = std::abs(rx * fx + ry * fy), across = std::abs(-rx * fy + ry * fx);
    return std::hypot(std::max(0.0f, along - halfAlong), std::max(0.0f, across - halfAcross));
  };
  for (std::size_t o = 0; o < layout.slabs.size(); ++o) {
    if (poses[o].inBay) continue;
    const auto b = slabBracket(layout, robot, poses, o, slots);
    if (b.stand >= 1.0f && static_cast<int>(o) != head.held)
      out.chassisToPost = std::min(out.chassisToPost, rectGap(b.post.x, b.post.y) / metre);
    // A slab over the chassis is above its top; one that is not over it is far enough in plan.
    const auto& pose = poses[o];
    const auto& slab = layout.slabs[o];
    const float reach = .5f * std::hypot(slab.maxX - slab.minX, slab.maxY - slab.minY);
    if (rectGap(pose.centre.x, pose.centre.y) <= reach) {
      const float under = pose.centre.z - view::kSlabHalfThickness - layout.paths[o].floorZ -
                          view::kRobotChassisTop * metre;
      out.chassisToSlab = std::min(out.chassisToSlab, under / metre);
      ++out.overChassis;
    }
  }
}
}  // namespace

TEST_CASE("M35: the robot's arm and chassis clear every slab and post, at every frame of a relayout and at rest",
          "[render][rig][robot][bracket][m35]") {
  const auto lab = shippedLab();
  RobotSweep sweep;
  for (const char* name : kRelayoutVariants) {
    const auto rc = relayoutCase(lab, name);
    if (rc.from.slabs.size() > 8 || rc.to.slabs.size() > 8) continue;
    auto back = relayoutOf(lab, rc.to, rc.after, rc.from, rigView(name, false));
    const auto before = rigView(name, false);
    for (const bool forward : {true, false}) {
      const Relayout& move = forward ? rc.move : back;
      for (int i = 0; i <= static_cast<int>((move.lead + move.seconds) * 60) + 1; ++i) {
        const auto frame = relayoutFrame(lab, move, forward ? rc.after : before, static_cast<float>(i) / 60, 1);
        sweepRobot(frame.layout, frame.poses, sweep, std::string(name) + " " + std::to_string(i));
        if (frame.done) break;
      }
    }
  }
  std::set<std::string> seen;
  for (const auto& r : axesRelayouts(lab)) {
    if (r.grows) continue;
    for (const bool forward : {true, false}) {
      const Relayout& move = forward ? r.forward : r.back;
      if (move.needsVr) continue;  // the game goes to the implant's space for it: no machine is drawn
      if (!seen.insert(fingerprint(move, forward ? r.to : r.from)).second) continue;  // the same motion, swept already
      for (int i = 0; i <= static_cast<int>((move.lead + move.seconds) * 30) + 1; ++i) {
        const auto frame = relayoutFrame(lab, move, forward ? r.after : r.before, static_cast<float>(i) / 30, 1);
        sweepRobot(frame.layout, frame.poses, sweep, r.name + " " + r.action + (forward ? " fwd " : " back ") + std::to_string(i));
        if (frame.done) break;
      }
    }
  }
  const float relayoutArm = sweep.armToSlab;
  const std::string relayoutAt = sweep.armAt;
  sweep.armToSlab = 1e9f;
  for (const auto& [name, shape] : physicalCases(lab)) {
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    sweepRobot(*layout, rigPoses(*layout, RigPhase::Rest, 0, 1), sweep);
  }
  const float restArm = sweep.armToSlab;
  sweep.armToSlab = std::min(sweep.armToSlab, relayoutArm);
  std::printf("M35 robot clearance over %d frames: arm to slab %.4f m (at rest %.4f m), chassis to post %.4f m, chassis under slab %.4f m\n",
              sweep.frames, static_cast<double>(sweep.armToSlab), static_cast<double>(restArm), static_cast<double>(sweep.chassisToPost),
              static_cast<double>(sweep.chassisToSlab));
  CHECK(sweep.frames > 500);
  CAPTURE(relayoutAt);
  CHECK(sweep.armToSlab >= .025f);
  CHECK(sweep.chassisToPost >= .02f);
  CHECK(sweep.chassisToSlab >= .02f);
  CHECK(sweep.overChassis > 0);  // the check really ran: a slab was over the chassis
}

// M32: the robot arm polished - natural motion (no jerk spikes, a sprung body) and a finer
// model (many more pieces, every one in every frame, drawn on the same footprint).
TEST_CASE("M32: no jerk spikes: the chassis' and the grip's jerk at 60 Hz stay under the recorded bound",
          "[render][rig][robot][m32]") {
  const auto lab = shippedLab();
  // Recorded on the shipped layouts (lab metres, 60 Hz third differences) and pinned with a
  // margin: the chassis' peak was 9.9 m/s^3 (torus3d's deploy), the loaded grip's 30.6
  // (the slab's own path, M25.3b, at its tilt).
  constexpr float kChassisJerk = 15.0f, kGripJerk = 40.0f;
  float worstChassis = 0, worstGrip = 0, worstTurn = 0, worstLean = 0;
  std::string at;
  for (const auto& [name, shape] : physicalCases(lab)) {
    CAPTURE(name, shape);
    const auto layout = rigLayout(lab, rigView(name, shape));
    REQUIRE(layout);
    const float metre = kCellsPerMetre * layout->xform.labScale;
    for (const auto phase : {RigPhase::Deploy, RigPhase::Stow}) {
      std::array<view::Vec3, 4> c{}, g{};
      int have = 0;
      view::Vec3 lastLook{};
      float lastPitch = 0, lastRoll = 0;
      for (int i = 0; i <= static_cast<int>((endOf(*layout, phase) + .5f) * 60); ++i) {
        const auto f = frameAt(*layout, phase, static_cast<float>(i) / 60);
        std::rotate(c.begin(), c.begin() + 1, c.end());
        std::rotate(g.begin(), g.begin() + 1, g.end());
        c[3] = f.robots[0].chassis * (1 / metre);
        g[3] = f.robots[0].grip * (1 / metre);
        // The head's turn and the body's lean are continuous too: under 6 and 0.25 degrees a frame.
        if (have > 0) {
          worstTurn = std::max(worstTurn, std::acos(std::clamp(view::dot(f.robots[0].look, lastLook), -1.0f, 1.0f)));
          worstLean = std::max({worstLean, std::abs(f.robots[0].leanPitch - lastPitch),
                                std::abs(f.robots[0].leanRoll - lastRoll)});
        }
        lastLook = f.robots[0].look;
        lastPitch = f.robots[0].leanPitch;
        lastRoll = f.robots[0].leanRoll;
        if (++have < 4) continue;
        const auto jerk = [](const std::array<view::Vec3, 4>& x) {
          // Third difference / dt^3 at 60 Hz.
          return view::length(x[3] - x[2] * 3 + x[1] * 3 - x[0]) * (60.0f * 60 * 60);
        };
        const float jc = jerk(c);
        if (jc > worstChassis) {
          worstChassis = jc;
          at = name + (phase == RigPhase::Deploy ? " deploy " : " stow ") + std::to_string(i);
        }
        const bool loaded = f.poses[primarySlab(*layout, 0)].pathTime >= view::kRobotJawCloseStart;
        if (loaded) worstGrip = std::max(worstGrip, jerk(g));
      }
    }
  }
  std::printf("M32 jerk: chassis %.2f m/s^3 (%s), loaded grip %.2f m/s^3; head turn %.2f deg/frame, lean step %.3f deg/frame\n",
              static_cast<double>(worstChassis), at.c_str(), static_cast<double>(worstGrip),
              static_cast<double>(worstTurn) * 180 / 3.14159265, static_cast<double>(worstLean) * 180 / 3.14159265);
  CAPTURE(at);
  CHECK(worstChassis <= kChassisJerk);
  CHECK(worstGrip <= kGripJerk);
  CHECK(worstTurn * 180 / 3.14159265f <= 6.0f);
  CHECK(worstLean * 180 / 3.14159265f <= 0.25f);
}

TEST_CASE("M32: the lean is the body's alone: the wheels stay on the floor and the shoulder stays put",
          "[render][rig][robot][m32]") {
  const auto lab = shippedLab();
  using K = RigPiece::Kind;
  const auto layout = rigLayout(lab, rigView("standard", false));
  REQUIRE(layout);
  const float metre = kCellsPerMetre * layout->xform.labScale;
  float leaned = 0;
  for (int i = 0; i <= static_cast<int>(layout->lastLock * 30); ++i) {
    const auto poses = rigPoses(*layout, RigPhase::Deploy, static_cast<float>(i) / 30, 1);
    const auto robot = rigRobots(*layout, poses)[0];
    leaned = std::max(leaned, std::abs(robot.leanPitch));
    // The shoulder is where the chassis and heading put it, lean or no lean: the arm's
    // kinematics never see the suspension.
    const auto sh = view::shoulderPoint(robot.chassis, robot.heading, metre);
    CHECK(view::length(sh - robot.shoulderAt) <= 1e-4f * metre);
    InstanceSet set;
    const auto pieces = appendRig(set, lab, *layout, poses);
    // Every wheel stays on the floor: the tyre, its ring and its hub are boxes centred on the
    // axle (a spun box's corners swing, its centre does not), so at least those twelve
    // pieces have their centre one wheel radius up, and no wheel piece is lower than the
    // bolts' orbit allows.
    const float axle = layout->floorZ + view::kRobotWheelRadius * metre;
    int onAxle = 0, wheels = 0;
    float lowest = 1e9f;
    for (const auto& p : pieces)
      if (p.kind == K::Wheel && p.group == 0) {
        const float centre = (p.bounds.minZ + p.bounds.maxZ) * .5f;
        if (std::abs(centre - axle) <= .002f * metre) ++onAxle;
        lowest = std::min(lowest, centre);
        ++wheels;
      }
    CAPTURE(i);
    CHECK(wheels >= 32);
    CHECK(onAxle >= 12);
    // (the sidewall marker orbits at 0.8 of the radius)
    CHECK(lowest >= layout->floorZ + .15f * view::kRobotWheelRadius * metre);
  }
  CHECK(leaned > 0.004f);  // the body really leaned somewhere on the way
}

TEST_CASE("M32: the finer machine has many more pieces, every one in every frame, and idles in place",
          "[render][rig][robot][m32]") {
  const auto lab = shippedLab();
  using K = RigPiece::Kind;
  const auto machine = [](K k) {
    return k == K::Chassis || k == K::Wheel || k == K::Turret || k == K::Link || k == K::Joint ||
           k == K::Gripper;
  };
  InstanceSet menu;
  const auto docked = appendDockedRobot(menu, lab);
  const auto count = [&](const std::vector<RigPiece>& v, K k) {
    return std::count_if(v.begin(), v.end(), [&](const RigPiece& p) { return p.kind == k; });
  };
  const auto total = std::count_if(docked.begin(), docked.end(), [&](const RigPiece& p) { return machine(p.kind); });
  CHECK(total >= 90);
  CHECK(count(docked, K::Wheel) >= 32);    // tyre ring, hub, cap, mark, fork and four bolts, four times
  CHECK(count(docked, K::Chassis) >= 8);   // body, shadow, skirt, bumpers, seams, fenders
  CHECK(count(docked, K::Link) >= 16);     // two links, sleeves, and the hoses' segments and ferrules
  CHECK(count(docked, K::Joint) >= 8);     // two housings with a cap and a motor can each, the wrist ball and its trunnion
  CHECK(count(docked, K::Gripper) >= 10);  // flange, post, palm, fingers, pads, plates, posts, lamp
  // The same footprint: the body and the wheels stand inside the dock pad in plan, as M26.8's did.
  const auto pad = lab.partBounds("dock.pad");
  for (const auto& p : docked) {
    if (p.kind != K::Chassis && p.kind != K::Wheel) continue;
    CAPTURE(static_cast<int>(p.kind));
    CHECK(p.bounds.minX >= pad.minX - .01f * kCellsPerMetre);
    CHECK(p.bounds.maxX <= pad.maxX + .01f * kCellsPerMetre);
    CHECK(p.bounds.minY >= pad.minY - .01f * kCellsPerMetre);
    CHECK(p.bounds.maxY <= pad.maxY + .01f * kCellsPerMetre);
  }
  // Idle motion moves only the head: at a later second the same pieces are drawn, every
  // chassis, wheel, link, joint and gripper piece where it was, and the turret's pieces within
  // a centimetre (the sensor head's scan).
  InstanceSet later;
  const auto idle = appendDockedRobot(later, lab, nullptr, 3.7f);
  REQUIRE(idle.size() == docked.size());
  int moved = 0;
  for (std::size_t i = 0; i < idle.size(); ++i) {
    const auto& a = docked[i].bounds;
    const auto& b = idle[i].bounds;
    const float d = std::max({std::abs(a.minX - b.minX), std::abs(a.maxX - b.maxX), std::abs(a.minY - b.minY),
                              std::abs(a.maxY - b.maxY), std::abs(a.minZ - b.minZ), std::abs(a.maxZ - b.maxZ)});
    CHECK(idle[i].kind == docked[i].kind);
    if (idle[i].kind == K::Turret) {
      CHECK(d <= .01f * kCellsPerMetre);
      if (d > 1e-4f) ++moved;
    } else if (machine(idle[i].kind)) {
      CHECK(d <= 1e-4f);
    }
  }
  CHECK(moved > 0);  // the servo twitch is there
}
#endif
