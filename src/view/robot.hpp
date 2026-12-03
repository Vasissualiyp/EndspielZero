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
inline constexpr float kBracketRootDrop = 0.008f;   ///< the clip hangs this far under the palm bar
inline constexpr float kBracketReachStart = -0.90f;  ///< path time the rod starts out
inline constexpr float kBracketReachEnd = -0.10f;    ///< ... and has closed on the handle
/// The climb stands this far behind the handle, along the slab's own back direction, so it
/// is outside every slab's back edge (a stack's lower slabs included).
inline constexpr float kBracketBehindMetres = 0.05f;
/// The head's telescope range: the longest a bracket's run along its route may be, metres. The
/// rod stows along the robot's two-link arm (0.50 m + 0.48 m = 0.98 m) less the palm's 0.12 m,
/// so it may stand out 0.86 m (taken as 0.85); a rod beyond this would be a wire, not a bracket.
/// A slab whose route is longer is on a floor stand instead (M26.5b round 2): the rod retracts as
/// the route grows through `kBracketTaperMetres` .. `kBracketMaxMetres` while the stand rises.
inline constexpr float kBracketMaxMetres = 0.85f;
inline constexpr float kBracketTaperMetres = 0.70f;
/// What the head can lend a bracket: the floor under it (a stand is possible only with one)
/// and how much of its support is out (a relayout hands a slab over to and from the jaws).
struct BracketHold {
  float floorZ{-1e9f};
  float support{1};
};
struct Bracket {
  Vec3 root{};  ///< the clip on the palm
  Vec3 out{};   ///< straight out from the clip, clear of the primary slab's back edge
  Vec3 foot{};  ///< the low run ends here, behind the handle
  Vec3 head{};  ///< ... the climb ends here, at the handle's height
  Vec3 tip{};   ///< the foot of the slab's handle once reached (the rod's end before)
  float reach{0};  ///< 0 retracted into the clip .. 1 closed on the handle
  float length{0};  ///< the rod's run along its route so far: root, foot, head, tip (board units)
  /// 0 .. 1: how far the floor stand under the handle has risen (a slab beyond the rod's
  /// range stands on it: a post from the floor to the handle's height, then in to the handle).
  float stand{0};
  Vec3 climb{};  ///< the top of the stand's post, at the handle's height (the rod's `head` once reached)
  Vec3 post{};   ///< the stand's lowest point so far: the post telescopes down from `climb` to the floor
  /// Whether the bracket and the stand together hold the handle in full (the rod gives way to
  /// the stand as the route grows through the taper: they always sum to one).
  [[nodiscard]] bool attached() const noexcept { return reach >= 1.0f; }
  [[nodiscard]] bool held() const noexcept { return reach + stand >= 1.0f - 1e-4f; }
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
