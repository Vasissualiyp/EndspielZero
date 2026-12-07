// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>

#include "view/rig_deploy.hpp"

namespace cb::view {

/// M26.8 - the robot. One wheeled robot per mast group docks at the foot of the rack, rolls
/// to its front, reaches in with an articulated arm, closes a pair of jaws on the slab's
/// handle, tows the slab out, rolls it to the play position and seats it on the wrist's
/// mount plate. Everything here is a pure function of the slab's own pose (which carries
/// its path time), so a stow is the same machine played backwards and a capture at any
/// age needs no history.
///
/// Dimensions are metres; a layout converts them with its `metre` (board units per metre).
inline constexpr float kRobotWheelRadius = 0.065f;
inline constexpr float kRobotWheelWidth = 0.045f;
inline constexpr float kRobotChassisHalfX = 0.30f;  ///< along the heading
inline constexpr float kRobotChassisHalfY = 0.17f;
inline constexpr float kRobotChassisBottom = 0.05f;
inline constexpr float kRobotChassisTop = 0.17f;
inline constexpr float kRobotWheelAxleX = 0.21f;  ///< wheel axles at +-this along the heading
inline constexpr float kRobotWheelTrack = 0.215f;   ///< wheel centre planes at +-this sideways
inline constexpr float kRobotTurretX = 0.17f;       ///< the turret axis, along the heading (forward)
inline constexpr float kRobotShoulderZ = 0.48f;     ///< the shoulder axis above the floor (M26.5b round 2: 0.45 -> 0.48, so the head reaches a stack's top slab)
inline constexpr float kRobotUpperArm = 0.50f;
inline constexpr float kRobotForearm = 0.48f;
/// The wrist ball is this far from the grip point along the slab's own axes: just behind
/// the tab (+y, still within a thumb of the slab's back edge) and below the underside (-z). Rigid with the slab while it is held.
inline constexpr std::array<float, 3> kRobotWristLocal{0.0f, 0.035f, -0.12f};
/// The slab's handle: a tab on the underside at the back edge, `kRobotTabWidth` thick
/// along the slab's y, which the jaws pinch.
inline constexpr float kRobotTabWidth = 0.022f;
inline constexpr float kRobotTabLength = 0.08f;  ///< along the slab's x
inline constexpr float kRobotTabDrop = 0.050f;   ///< below the underside
inline constexpr float kRobotTabInset = 0.025f;  ///< from the slab's back edge
inline constexpr float kRobotJawOpenExtra = 0.030f;  ///< open this much wider than the tab
inline constexpr float kRobotJawFolded = 0.006f;     ///< closed on nothing, folded away

/// Joint limits, radians.
inline constexpr float kRobotTurretLimit = 3.5f;  ///< +- (a slip-ring turret turns past a half-turn)
inline constexpr float kRobotShoulderMin = -0.70f;
inline constexpr float kRobotShoulderMax = 2.60f;
inline constexpr float kRobotElbowMin = 0.09f;
inline constexpr float kRobotElbowMax = 3.05f;

/// Seconds of approach before the slab's first motion: the robot leaves the dock, rolls
/// to the rack front, unfolds and opens its jaws. Path time `p` runs from -this (docked)
/// through 0 (the slab's departure) to `kSlabLockSeconds` (seated).
inline constexpr float kRobotApproachSeconds = kDeployFirstDeparture;
/// Seconds into the approach at which the wheels start and stop turning, the arm unfolds
/// and the jaws open.
inline constexpr float kRobotRollStart = -kRobotApproachSeconds + 0.05f;
inline constexpr float kRobotRollEnd = -0.10f;
inline constexpr float kRobotUnfoldStart = -kRobotApproachSeconds + 0.05f;
inline constexpr float kRobotUnfoldEnd = -0.05f;
inline constexpr float kRobotJawOpenStart = -0.80f;
inline constexpr float kRobotJawOpenEnd = -0.35f;
inline constexpr float kRobotJawCloseStart = 0.05f;
inline constexpr float kRobotJawCloseEnd = 0.38f;
/// How far the chassis stands from the grip, along the ground, when it is working.
inline constexpr float kRobotStandoff = 0.42f;

/// M32 - natural motion. The body rides a suspension: a damped spring driven by the chassis'
/// own ground acceleration tilts it against the motion (nose down when it brakes going
/// forward), overshoots a little and settles. Degrees per m/s^2, the spring's natural
/// frequency and damping ratio, and the most it may ever tilt.
inline constexpr float kRobotLeanPerAccel = 1.0f;
inline constexpr float kRobotLeanOmega = 10.0f;
inline constexpr float kRobotLeanDamping = 0.28f;
inline constexpr float kRobotLeanMaxDegrees = 2.5f;
/// The sensor head on the shoulder block looks where the hand is going: it is on the slab's
/// handle this many seconds into the approach, ahead of the hand (anticipation), and sits
/// this far above the shoulder axis.
inline constexpr float kRobotLookLead = 0.8f;
inline constexpr float kRobotHeadUp = 0.075f;
/// ... and this far behind the shoulder axis, against the arm's own direction, on a neck
/// from the block's back (clear of the upper arm wherever it swings).
inline constexpr float kRobotHeadBack = 0.07f;
/// Once the jaws have closed the pads press the handle home over this long (the slab is
/// visibly seated; the gripper's lamp turns from open to held).
inline constexpr float kRobotSqueezeSeconds = 0.25f;
/// Idle micro-motion at the dock: the lamp breathes and the head makes a small scan, all
/// periodic in this many seconds (the breath is a third of it, the pitch scan a half).
inline constexpr float kRobotIdlePeriod = 9.6f;
struct RobotIdle {
  float pulse{1};      ///< 0..1: the standby lamp's breath
  float scanYaw{0};    ///< radians: the head's slow look from side to side
  float scanPitch{0};  ///< radians: ... and its nod
};
[[nodiscard]] RobotIdle robotIdle(float seconds) noexcept;

/// Where one robot lives and works, board space (cells). The lab has one.
struct RobotPlan {
  float metre{20};  ///< board units per metre
  Vec3 dock{};      ///< the floor point under the chassis centre, docked
  float dockHeading{0};
  Vec3 front{};         ///< the floor point when the jaws close on the slab in its bay
  Vec3 slideEnd{};      ///< ... and when the slab has been towed out to the pick point
  Vec3 play{};          ///< ... and when the slab sits on the mount
  float playHeading{0};  ///< facing the board
  float bayDepth{0};    ///< the parked slab's depth (its local y extent), board units
  float depth{0};       ///< the slab's own depth, board units
  std::array<float, 4> bayQuat{0, 0, 0, 1};
  float floorZ{0};
  SlabPathSpec path;    ///< the primary slab's path (the one the jaws hold)
};

struct RobotPose {
  Vec3 chassis{};       ///< the floor point under the chassis centre
  float heading{0};     ///< yaw of the chassis' forward axis, radians
  float steer{0};       ///< the front wheels' steering angle
  float wheelRoll{0};   ///< radians: distance rolled / wheel radius
  float turret{0}, shoulder{0}, elbow{0};  ///< joint angles relative to the chassis, the
                                           ///< arm's upper link and the forearm's bend
  Vec3 shoulderAt{}, elbowAt{}, wristAt{};
  Vec3 hinge{1, 0, 0};  ///< the unit axis the shoulder and elbow turn about
  std::array<float, 4> tool{0, 0, 0, 1};  ///< the gripper's orientation (the slab's, when held)
  Vec3 grip{};          ///< the grip point (the tab's underside centre)
  float jaw{0};         ///< the gap between the jaw pads, board units
  float power{0};       ///< 0 docked and powered down .. 1 working: the LED's state
  bool reachable{true};
  bool held{false};     ///< the jaws are closed on the slab's tab (or the mount holds it)
  /// M32: the body's lean on its suspension, radians (drawn on the body alone: the wheels
  /// stay on the floor and the shoulder where the kinematics put it). Pitch > 0 is nose
  /// down, roll > 0 the left side down. A relayout's tracked robot has no track: level.
  float leanPitch{0}, leanRoll{0};
  Vec3 accel{};         ///< the chassis' ground acceleration, board units per s^2 (world)
  Vec3 headAt{};        ///< the sensor head on the shoulder block
  Vec3 look{1, 0, 0};   ///< unit: where the head looks (its hand asleep, the grip at work)
  float squeeze{0};     ///< 0..1: the pads pressing the handle once the jaws have closed
};

/// The gripper's local frame offsets, board units. `slabGrip` is the tab's top centre on
/// the slab's own frame at back-edge depth `depth`.
[[nodiscard]] Vec3 gripLocal(float depth, float metre) noexcept;
/// The slab's grip depth as the slab grows from edge-on in its bay to face-up: its back
/// edge moves with the body's own scale (the same fraction `carryBoard` uses).
[[nodiscard]] float gripDepth(const RobotPlan& plan, const std::array<float, 4>& slabQuat) noexcept;
/// The same for any slab: `bayDepth` is the parked slab's depth (0 = its own `depth`).
[[nodiscard]] float gripDepth(const std::array<float, 4>& bayQuat, float bayDepth, float depth,
                              const std::array<float, 4>& slabQuat) noexcept;

/// The plan for the primary slab of a group: where the chassis stands, docked and working.
/// `dock` is the floor point and `dockHeading` the way the robot docks (board space).
[[nodiscard]] RobotPlan planRobot(const SlabPathSpec& path, const Vec3& dock,
                                  float dockHeading, float bayDepth, float depth,
                                  float metre);

/// The robot with the slab in pose `slab`, whose `pathTime` places it on the timeline.
/// A `tracked` slab is being moved by a relayout rather than by its path: the chassis
/// stands behind the grip, facing it.
[[nodiscard]] RobotPose robotPose(const RobotPlan& plan, const SlabPose& slab) noexcept;
/// How far behind the grip of a tracked slab the chassis stands by the elbow rule alone (`standBack` < 0),
/// board units: the working standoff, farther as the grip rises over the play height.
[[nodiscard]] float trackedStand(const RobotPlan& plan, const SlabPose& slab) noexcept;
/// The farthest the chassis can stand behind that grip with the arm still within the reach `trackedStand`
/// allows itself (97 % of the two links), board units: it shrinks as the grip rises over the shoulder.
[[nodiscard]] float trackedReach(const RobotPlan& plan, const SlabPose& slab) noexcept;

/// The two-link arm: where the shoulder is for a chassis pose, and the joint angles that
/// put the wrist at `wrist` (elbow below the line shoulder-wrist). `ok` is false when the
/// point is out of reach or a joint limit would be passed; the angles are then clamped.
struct ArmSolution {
  float turret{0}, shoulder{0}, elbow{0};
  bool ok{true};
};
[[nodiscard]] Vec3 shoulderPoint(const Vec3& chassis, float heading, float metre) noexcept;
[[nodiscard]] ArmSolution solveArm(const Vec3& chassis, float heading, const Vec3& wrist,
                                   float metre) noexcept;
/// The joint points for angles (forward kinematics), the inverse of `solveArm`.
struct ArmPoints {
  Vec3 shoulder, elbow, wrist, hinge;
};
[[nodiscard]] ArmPoints armPoints(const Vec3& chassis, float heading, float turret,
                                  float shoulder, float elbow, float metre) noexcept;

/// M26.5b - the bracket head. The robot's palm bar is the head: every other slab of the game
/// hangs from it on a bracket, a telescoping L-shaped arm of round rod from a clip under the
/// palm's outer end to the foot of that slab's handle. The brackets are part of the robot's one machine
/// (the lab's only robot carries the whole layout): they extend while the jaws open, hold
/// their slab's handle for the rest of the move and in play, and retract only in a stow.
/// A bracket's length is the one thing that is allowed to change (a rod telescopes).
inline constexpr float kBracketPitch = 0.03f;       ///< metres between neighbouring clips on the palm
/// The clips share this much of the palm bar and its end brackets (unchanged).
inline constexpr float kBracketSpanMetres = 0.10f;
inline constexpr float kBracketRootDrop = 0.008f;   ///< the clip hangs this far under the palm bar
inline constexpr float kBracketReachStart = -0.90f;  ///< path time the rod starts out
inline constexpr float kBracketReachEnd = -0.10f;    ///< ... and has closed on the handle
/// The climb stands this far behind the handle, along the slab's own back direction, so it
/// is outside every slab's back edge (a stack's lower slabs included).
inline constexpr float kBracketBehindMetres = 0.05f;
/// Each rod's lane behind the slabs is this much farther back than the next clip's (M35).
inline constexpr float kBracketLaneMetres = 0.018f;
/// The head's telescope range (M35): the longest a rod's run along its route may be, metres.
/// A rod is three nested sections of 0.53 m: it stows folded along the robot's two-link arm
/// (0.50 m + 0.48 m) and stands out to 1.60 m. A *moving* slab is held by a rod alone, so no
/// route it needs may exceed `kBracketMaxMetres - kBracketBandMetres` (1.55 m). Measured need (tests,
/// `[m35]`): a deploy, a stow and a layout at rest at most 1.11 m (hyper4_8x8's second mast group);
/// a relayout's rods reach the planner's own bound, 1.55 m (it chooses the lead and the rounds so
/// none goes beyond). 1.2 m was tried: the planner then falls back to unstaged relayouts with rods
/// of 2 m. A slab *set down* whose route is longer stands on a floor post instead, and is not moved
/// from there until its route is short again. This range, not the spec's 0.8 m, wants the user's yes.
inline constexpr float kBracketMaxMetres = 1.60f;
/// The last band of the range: a rod this close to its limit gives way to the post under its
/// slab (which is fully down before the rod starts to draw in), and is back out before the post
/// retracts.
inline constexpr float kBracketBandMetres = 0.05f;
/// What the head can lend a bracket: the floor under it (a post is possible only with one), how
/// much of its support is out (a relayout hands a slab over to and from the jaws) and how far its
/// post is down (`< 0`: by itself, the slab's state - a settled slab whose route is beyond the
/// range stands on its post, any other has none).
struct BracketHold {
  float floorZ{-1e9f};
  float support{1};
  float stand{-1};
};
struct Bracket {
  Vec3 root{};  ///< the clip on the palm
  Vec3 out{};   ///< out and down from the clip to the rod's own level, clear of the primary slab's back edge
  Vec3 foot{};  ///< the low run ends here, behind the handle
  Vec3 head{};  ///< ... the climb ends here, at the handle's height
  Vec3 tip{};   ///< the foot of the slab's handle once reached (the rod's end before)
  float reach{0};  ///< 0 retracted into the clip .. 1 closed on the handle
  float length{0};  ///< the rod's run along its route so far: root, foot, head, tip (board units)
  float route{0};   ///< the whole route's length, root to handle: what the rod would need (board units)
  /// 0 .. 1: how far the post under the handle is down. At 1 it stands on the floor
  /// (`post.z == floorZ`), its top holds the handle (`in == tip's tab`) and nothing of it moves
  /// while it stands; before that it telescopes down from the handle's height and the rod holds.
  float stand{0};
  Vec3 climb{};  ///< the top of the post's upright, at the handle's height (the rod's `head` once reached)
  Vec3 post{};   ///< the post's lowest point so far: the upright telescopes down from `climb` to the floor
  Vec3 in{};     ///< the post's arm in to the handle: `climb` to the handle's foot as the post comes down
  /// The rod's tip is on the handle's foot (to a hair).
  [[nodiscard]] bool attached() const noexcept { return reach >= 1.0f; }
  /// The slab is held by this bracket: its rod is on the handle, or its post stands. A rod gives
  /// way to a post only once the post is fully down (`stand` 1), never before.
  [[nodiscard]] bool held() const noexcept { return reach >= 1.0f || stand >= 1.0f; }
};
/// The foot of a slab's handle (the tab's underside): where its bracket ends.
[[nodiscard]] Vec3 tabBottom(const std::array<float, 4>& bayQuat, float bayDepth, float depth,
                             const SlabPose& slab, float metre) noexcept;
/// The clip number `index` of `count` on the palm, for a robot pose.
[[nodiscard]] Vec3 bracketRoot(const RobotPose& robot, int index, int count, float metre) noexcept;
/// How far the bracket has reached at path time `p` (0 before `kBracketReachStart`, 1 from
/// `kBracketReachEnd`; a slab moved by a relayout is always 1).
[[nodiscard]] float bracketReach(float pathTime, bool tracked) noexcept;
/// The bracket of one slab: `tab` is `tabBottom` for its pose now.
[[nodiscard]] Bracket bracketOf(const RobotPose& robot, const SlabPose& slab, const Vec3& tab,
                                int index, int count, float metre,
                                const BracketHold& hold = {}) noexcept;

}  // namespace cb::view
