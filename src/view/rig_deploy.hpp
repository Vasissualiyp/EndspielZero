// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "view/camera.hpp"

namespace cb::view {

/// Board cell centre to the underside of its slab: the cell's half height plus the
/// plinth's full depth (`BoardRenderer::cellHalfExtent().z` + 2 x 0.13; a render test
/// pins the two together).
inline constexpr float kSlabBelowFace = 0.315f;
/// The slab's centre (which `slabDeploy` poses) to its underside (M26.5: the mount head's
/// contact point). The slab body's half thickness; `render::kBodyHalf` pins it.
inline constexpr float kSlabHalfThickness = 0.185f;

/// The `[deploy]` table of lab.toml (M24.5), in lab-world cells (`LabScene::toWorld`
/// for points; metres x 20 for the gap and drop).
struct DeployVolume {
  Vec3 min{}, max{};
  /// The top of the carrying envelope (M24.5's `rail_z`; M26.5 removed the ceiling rail,
  /// so this is where the carriage lifts a slab to before lowering it onto its mount).
  float railZ{0};
  float mastEdgeGap{0};  ///< slab's far bezel edge to the carriage's column axis
  float yokeDrop{0};     ///< the yoke's centre below the slab's back face
  /// M26.5: the lab floor (board space, `LabScene::toWorld` z): the floor carriage's
  /// wheels stand on it.
  float floorZ{0};
};
using DeployInfo = DeployVolume;

/// Lab world (cells, LabScene::toWorld) -> board space, during a game (M24.5).
struct RigXform {
  Vec3 labOrigin{};   ///< board-space position of the lab-world origin (gantry.centre)
  float labScale{1};  ///< board units per lab unit; >= 1
  [[nodiscard]] Vec3 toBoard(const Vec3& labWorld) const noexcept;
  [[nodiscard]] Vec3 toLab(const Vec3& board) const noexcept;
};

/// Place a layout: its bounds' centre (x, y) and its bounds' **bottom** z sit at the
/// deploy anchor; the lab scales up only if the bounds (plus a 0.08 m margin per side,
/// in cells) exceed the deployment volume.
[[nodiscard]] RigXform placeLayout(const Bounds& layout,
                                   const DeployVolume& volume) noexcept;

/// Whether `layout` (board space), with the 0.08 m margin per side, lies inside the
/// deployment volume when the lab stands at `x` (M24.6: a layout change keeps the lab
/// where it is while this holds).
[[nodiscard]] bool layoutFits(const Bounds& layout, const RigXform& x,
                              const DeployVolume& volume) noexcept;

struct SlabSpec {  ///< one flat level of a slice: a physical slab, in board space
  std::uint32_t slice{0};
  float minX{0}, maxX{0}, minY{0}, maxY{0};  ///< bezel extents (cells + bezel margin)
  float z{0};                                ///< the slice's face height
};
struct MastGroup {
  Vec3 mastFoot{};    ///< board space: lowest yoke attachment on the mast axis
  float mastTopZ{0};  ///< board space: the carriage underside (rail_z mapped)
  std::vector<std::uint32_t> slabs;  ///< indices into the SlabSpec list, top to bottom
  /// M24.6: a rack mast. The feet of the masts merged into it (board space); empty for a
  /// plain mast. Horizontal T-bars join them at every yoke height, and each slab's yoke
  /// hangs from its own arm rather than from the mast.
  std::vector<Vec3> arms;
  [[nodiscard]] bool rack() const noexcept { return !arms.empty(); }
};
/// One slab per (slice, face height), ordered by slice then height: a 3-D board's
/// levels are one layout slice but separate slabs.
[[nodiscard]] std::vector<SlabSpec> slabsOf(const std::vector<Placement>& placements,
                                            float bezelMargin);
/// The mast stands `mastEdgeGap` beyond each slab's far (+Y) bezel edge; slabs whose
/// axes lie within half a cell share one mast, in order of their first slice.
[[nodiscard]] std::vector<MastGroup> mastGroups(const std::vector<SlabSpec>& slabs,
                                                const RigXform& x, const DeployInfo& d);

/// Phase ends of the slab path, in seconds after the slab's departure (M25.3: a heavy
/// slab). The carriage arrives over the pick-up and takes up the load; the slab hesitates
/// while it breaks free of the bay, dropping kSlabDrop as the latch lets go; it slides
/// out, tilts face-up as it rises under the rail, travels, lowers and settles. Every
/// displacement is C2, with overlapping lift, travel and lowering (M25.3b).
inline constexpr float kSlabTakeUpEnd = 0.40f;
inline constexpr float kSlabBreakFreeEnd = 0.60f;
inline constexpr float kSlabLiftStart = 0.70f;
inline constexpr float kSlabLiftEnd = 5.00f;
inline constexpr float kSlabTravelStart = 2.90f;
inline constexpr float kSlabLowerStart = 3.10f;
inline constexpr float kSlabSlideEnd = 3.90f;
inline constexpr float kSlabTiltStart = 3.45f;  ///< the face-up tilt: begins as the slide ends
inline constexpr float kSlabTiltEnd = 5.00f;
inline constexpr float kSlabTravelEnd = 6.45f;
inline constexpr float kSlabLowerEnd = 6.50f;
inline constexpr float kSlabLockSeconds = 6.75f;  ///< the lock: the path's full length
/// The settle: one dip below the hang and back, from 0.1 s before the lowering ends to
/// the lock. 2 mm, in cells.
inline constexpr float kSlabOvershoot = 0.04f;
inline constexpr float kSlabDrop = 0.14f;  ///< 7 mm as the bay's latch lets go, in cells
/// Inertia: the slab rocks on its yoke against the carriage's acceleration, at most this
/// many degrees (a 1 m travel's peak braking, before the damping), critically damped.
inline constexpr float kSlabSwingDegrees = 2.5f;
inline constexpr float kSlabSwingOmega = 20.0f;  ///< rad/s: a stiff hanger
inline constexpr float kClampPulseRise = 0.03f;
inline constexpr float kClampPulseEnd = 0.25f;
/// Departures: slot i leaves at kDeployFirstDeparture + departureStep(n) * i. M26.8: the
/// first departure is the robot's approach (it leaves the dock, rolls to the rack front,
/// unfolds and opens its jaws: `kRobotApproachSeconds`); every group has its own robot, so
/// the slots no longer have to be staggered and the span is 0.
inline constexpr float kDeployFirstDeparture = 1.2f;
inline constexpr float kDeployStagger = 0.12f;
/// The last departure is at most this long after the first (M24.6).
inline constexpr float kDeployDepartureSpan = 0.0f;

/// M24.6 routing, in metres of the lab (board distances divide by 20 x labScale).
/// Carriages on different bridges stand this far apart in x; ...
inline constexpr float kColumnSpacingMetres = 0.34f;
/// ... carriages sharing one bridge (one x) this far apart in y.
inline constexpr float kBridgeSpacingMetres = 0.32f;
/// True when every pair of masts is either on one bridge (the same x) at least
/// kBridgeSpacingMetres apart in y, or on two bridges at least kColumnSpacingMetres
/// apart in x, and no two racks' arm spans overlap.
[[nodiscard]] bool spacingHolds(const std::vector<MastGroup>& groups,
                                float labScale) noexcept;
/// Merge the closest offending pair of masts into one rack mast, again and again, until
/// `spacingHolds`. A rack's mast stands at the middle of its arms' x span, on the
/// farthest (+Y) arm line; its foot is the lowest arm. Groups come back ordered by
/// their first slab. `labScale` converts the metre rules to board units (an added
/// parameter: the volume alone does not know it).
[[nodiscard]] std::vector<MastGroup> routeGroups(std::vector<MastGroup> groups,
                                                 const DeployInfo& d, float labScale = 1);

/// Which departure slot each group takes: columns (masts on one bridge, the same x)
/// leave together, nearest the magazine first.
struct Departures {
  std::vector<int> slot;  ///< per group
  int count{0};           ///< number of slots
};
[[nodiscard]] Departures departureOrder(const std::vector<MastGroup>& groups,
                                        const Vec3& magazine);
/// The stagger between departure slots: min(0.12, 0.5 / max(1, n - 1)).
[[nodiscard]] float departureStep(int slots) noexcept;

struct SlabPathSpec {
  Vec3 bayCentre{};                ///< board space: the parked stand-in's centre
  std::array<float, 4> bayQuat{};  ///< its orientation (edge-on, rot [90,90,0])
  Vec3 pickCentre{};    ///< where the carriage takes it: bay slid out to x = rail limit
  Vec3 hangCentre{};    ///< the deployed slab centre at its face height
  float departure{0};   ///< seconds after the move starts that this slab leaves
  Vec3 mastOffset{};    ///< column axis minus slab centre (x, y), board units
  float yokeBelow{0};   ///< slab centre z minus its yoke z
  float railZ{0};       ///< board space: the top of the carrying envelope (M25.3b)
  float liftZ{0};       ///< slab centre z while it is carried up under that envelope
  Vec3 parkCarriage{};  ///< the parked carriage (x, y) the move starts from
  float floorZ{0};  ///< board space: the lab floor the robot's wheels stand on
  /// M25.3: the path is played backwards in time (a stow), so the slab's inertia answers
  /// the reversed motion: its swing is causal in the stow's own time.
  bool reversed{false};
  float labScale{1};  ///< board units per lab unit, for physical acceleration/swing
  /// When the face-up tilt ends, seconds after departure. A deeper slab's back edge (the
  /// robot's grip) swings on a longer arm, so its tilt takes longer to hold M25.3b's caps.
  float tiltEnd{kSlabTiltEnd};
};
/// How high above its settled height a carried slab rides: a low lift, not the old ceiling
/// gantry's rail height (M26.5).
inline constexpr float kCarriageLiftMetres = 0.15f;
struct SlabPose {
  Vec3 centre{};
  std::array<float, 4> quat{};  ///< slab orientation
  Vec3 carriage{};              ///< the yoke axis at the top of the carrying envelope
  float mastLength{0};          ///< from the envelope top to the yoke
  float clampPulse{0};          ///< 0..1, the short glow when it locks
  bool clamped{false};          ///< true from the lock on (deploy)
  bool inBay{true};
  /// M26.8: seconds on the slab's own path (`t - departure`; a stow plays it backwards).
  /// Negative before the slab leaves its bay and while the robot goes home: the robot's
  /// whole timeline is a function of it (`robotPose`). Calm poses are at the lock.
  float pathTime{kSlabLockSeconds};
  /// Moved by a relayout rather than by the path: the robot follows the slab (`robotPose`).
  bool tracked{false};
  /// A tracked slab's chassis stands this much farther back than the working standoff (board units), as
  /// the front end sets it for a whole relayout (M35 round 2: the chassis moves out and back at its own
  /// pace, with the hand at rest, and follows the grip in between). Negative: by the grip's height, the
  /// elbow rule of `robotPose`.
  float standBack{-1.0f};
  /// The chassis keeps to the side of the slab at rest (`true`), the arm reaching under a turned slab to
  /// its handle, instead of swinging round behind it as it turns (M35 round 2).
  bool fixedSide{false};
};
/// How far the slab has slid out of its bay (0..1) and how far along its rail (0..1) at
/// `u` seconds after it leaves: the ground track of whatever tows it.
[[nodiscard]] float slideProgress(float u) noexcept;
[[nodiscard]] float railProgress(float u) noexcept;
/// Deploy pose at `t` seconds after the move start. Stow is the same path reversed
/// in time with its own departure order.
[[nodiscard]] SlabPose slabDeploy(const SlabPathSpec& s, float t,
                                  float intensity) noexcept;

/// The lock time of the last of `slots` departure slots (deploy). Every layout travels
/// (M24.6 removed M24.5's static fallback).
[[nodiscard]] float deployLastLock(int slots) noexcept;
/// Total seconds of the stow's slab travel for `slots` departure slots, plus the robot's
/// way home (no shutdown).
[[nodiscard]] float stowTravelSeconds(int slots) noexcept;

/// M25.3: a slab leaves and enters the rack only as a flat screen. These gates are the
/// share of the shape's morph (`geometryFormed`) a rig move lets show: 0 whenever any
/// slab is neither clamped at its hang nor latched in its bay. The shape forms over
/// kRigFormSeconds once the last slab has locked, and unforms over kRigUnformSeconds
/// before the first one leaves.
inline constexpr float kRigFormSeconds = 0.8f;
inline constexpr float kRigUnformSeconds = 0.8f;
/// Deploy, `age` seconds from the move start; `lastLock` is the last slab's lock. Calm
/// hangs the slabs at once: 1.
[[nodiscard]] float deployFormGate(float age, float lastLock, float intensity) noexcept;
/// Stow, `age` seconds from the move start: unformed by kRigUnformSeconds. Calm puts the
/// slabs straight back in their bays: 0.
[[nodiscard]] float stowFormGate(float age, float intensity) noexcept;
/// How long a stow waits before its shutdown and its slabs leave: the views' fold
/// (M26.2), then the shutdown. A formed shape gives `kRigUnformSeconds`; drawn copies
/// give `adjacentLeaveSeconds`; the longer of the two wins; neither gives 0, so a leave
/// with nothing to fold keeps exactly the timing it had.
[[nodiscard]] float stowLead(float shutdown, bool formed, bool adjacent = false,
                             float formSpeed = 1.0f) noexcept;
/// M26.2: the fold itself, in seconds - how long the tiled view and the shape view take
/// to leave before the board goes home. 0 when both are already off.
[[nodiscard]] float stowFoldSeconds(bool formed, bool adjacent, float formSpeed) noexcept;
/// The stow's compressed board shutdown at `age` seconds, 0..1, or nullopt before it
/// starts. It begins once the views have folded (`age` reaches `fold`) and runs over the
/// board's own shutdown `seconds`, not the whole lead.
[[nodiscard]] std::optional<float> stowShutdownProgress(float age, float fold, float lead,
                                                        float seconds) noexcept;
/// A relayout, `age` seconds from its start: unform over `lead` (0 when the shape was
/// flat), flat while the slabs move for `seconds`, then form again. Calm: 1.
[[nodiscard]] float relayoutFormGate(float age, float lead, float seconds,
                                     float intensity) noexcept;

/// M24.6: a layout change moves the hardware. One slab from its old pose to its new one,
/// in lab-world cells: lift, travel along the rails (turning to the new yaw on the way),
/// lower and settle with the deploy's overshoot.
inline constexpr float kRelayoutLiftSeconds = 0.8f;
inline constexpr float kRelayoutLowerSeconds = 0.8f;
inline constexpr float kRelayoutSettleSeconds = 0.3f;
struct RelayoutSpec {
  Vec3 from{}, to{};           ///< slab centre
  float fromYaw{0}, toYaw{0};  ///< radians about +Z
  float lift{0.08f * 20};      ///< 0.08 m
  /// M35 round 2: a slab whose straight way meets a neighbour goes round the corner: it slides to
  /// `via` (x and y; z is `from.z` to `to.z` as ever), comes to rest there and slides on to `to`.
  bool routed{false};
  Vec3 via{};
  /// The distance of the slab's grip (its handle, on the back edge) from its centre, lab cells: a slab
  /// that turns swings its handle round it, so the turn counts as that much travel for the handle's
  /// speed and acceleration caps (M35 round 2). 0 where nothing is held by it.
  float turnRadius{0};
};
struct RelayoutPose {
  Vec3 centre{};
  float yaw{0};
  bool settled{false};  ///< the move is over (or never moves it): clamped at `to`
};
/// The velocity profile of a relayout's travel (0 .. 1): a staged relayout's empty hand moves
/// with the same profile as a carried slab (M35: smootherstep, peak speed 1.875 x the mean).
[[nodiscard]] float relayoutEase(float x) noexcept;
/// What a relayout's travel may ask of a slab and of the hand carrying it (M35, within the M25.3b
/// caps of 0.8 m/s, 0.5 m/s vertical and 1.5 m/s^2, which the tests hold the whole machine to):
/// peak speed, peak vertical speed (the lift's own rise rides on top) and peak acceleration.
inline constexpr float kRelayoutPeakSpeed = 0.79f;
inline constexpr float kRelayoutPeakRise = 0.48f;
inline constexpr float kRelayoutPeakAccel = 1.0f;
inline constexpr float kRelayoutCornerOverlap = 0.3f;
/// The vertical leg's own peak acceleration: the lift and lower ride on top of it (0.72 m/s^2 at their
/// peak), so the two together stay inside the 1.5 m/s^2 cap (M35 round 2; they were 1.0 + 0.72).
inline constexpr float kRelayoutRiseAccel = 0.75f;
/// The empty hand between two grips (M35 round 1): it carries nothing, so it goes in a straight line
/// (not the slab's rounded corner) at its own peaks, still inside the caps above.
inline constexpr float kRelayoutHandSpeed = 0.79f;
inline constexpr float kRelayoutHandRise = 0.48f;
inline constexpr float kRelayoutHandAccel = 1.4f;
/// Seconds for the empty hand to go `horizontalCells` across and `riseCells` up or down.
[[nodiscard]] float relayoutHandSeconds(float horizontalCells, float riseCells = 0) noexcept;
/// How long a relayout's travel takes, lab cells: the horizontal distance and the rise (vertical
/// distance). A slab that rises and travels rises first and then slides in over the others, one that
/// sinks slides out first and then sinks (a rounded corner, `kRelayoutCornerOverlap` of the shorter
/// part shared); longer paths take longer, without a cap.
[[nodiscard]] float relayoutTravelSeconds(float horizontalCells, float riseCells = 0) noexcept;
/// The same for a spec's own route (its two legs when it goes by way of `via`, each from rest to rest).
[[nodiscard]] float relayoutTravelSeconds(const RelayoutSpec& s) noexcept;
[[nodiscard]] float relayoutSeconds(const RelayoutSpec& s) noexcept;
/// The pose `t` seconds into the move; calm (intensity < 0.5) is the final pose. A slab
/// whose pose does not change does not move at all.
[[nodiscard]] RelayoutPose slabRelayout(const RelayoutSpec& s, float t,
                                        float intensity) noexcept;
/// Which old slab each new slab was: the one sharing the most cells (each old slab used
/// once), with the quarter-turn-or-any yaw that best maps its cells' offsets onto the
/// new ones. New slabs with no old one have `from = -1`; old slabs with no new one come
/// last with `to = -1`.
struct SlabMatch {
  int from{-1};
  int to{-1};
  float yaw{0};  ///< radians: new offsets = R(yaw) old offsets
};
[[nodiscard]] std::vector<SlabMatch> matchSlabs(
    const std::vector<Placement>& oldPlacements, const std::vector<SlabSpec>& oldSlabs,
    const std::vector<Placement>& newPlacements, const std::vector<SlabSpec>& newSlabs);
/// The slab (index into `slabs`) of every placement, by slice and face height.
[[nodiscard]] std::vector<std::uint32_t> slabOfPlacements(
    const std::vector<Placement>& placements, const std::vector<SlabSpec>& slabs);

/// M24.6: a light-guide cable between two masts, a catenary of `segments` straight
/// pieces whose middle hangs `sag` x the span below the chord.
[[nodiscard]] std::vector<Vec3> cablePoints(const Vec3& a, const Vec3& b,
                                            int segments = 12, float sag = 0.08f);

/// Largest orbit distance that keeps the eye inside the room box shrunk by `inset`
/// (all in board space). Returns `wanted` when it already fits.
[[nodiscard]] float clampOrbitDistance(const OrbitCamera& c, float wanted,
                                       const Bounds& roomInBoard, float inset) noexcept;
/// Screen-door fade for a room part whose bounds intersect the segment eye -> target
/// (both board space), grown by `pad`: 1 = fully drawn, down to 0.15 when blocking.
inline constexpr float kWallFadeFloor = 0.15f;
[[nodiscard]] float wallFade(const Bounds& part, const Vec3& eye, const Vec3& target,
                             float pad) noexcept;

}  // namespace cb::view
