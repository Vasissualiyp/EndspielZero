// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <optional>
#include <vector>

#include "render/lab_light.hpp"
#include "render/lab_scene.hpp"
#include "variant/variant.hpp"
#include "view/light_bridge.hpp"
#include "view/rig_deploy.hpp"
#include "view/robot.hpp"

namespace cb::app {
class Session;
}

namespace cb::render {

/// The rig around a deployed game (M24.5): where the lab sits, the slabs, their masts
/// and their paths out of the magazine. Everything in board space.
inline constexpr float kRoomInsetMetres = 0.15f;
inline constexpr float kWallFadePadMetres = 0.4f;
inline constexpr float kFocusLevel = 0.15f;  ///< room lights while a game runs
inline constexpr float kFocusEaseSeconds = 1.0f;
inline constexpr int kMaxSlabGlowLights = 2;
/// A bracket's rod and its collar on a handle, as multiples of the yoke template's section.
inline constexpr float kBracketSection = 0.5f;
inline constexpr float kBracketCollar = 1.4f;

struct RigLayout {
  view::RigXform xform;
  view::DeployVolume volume;
  std::vector<view::SlabSpec> slabs;
  std::vector<view::MastGroup> groups;
  std::vector<view::SlabPathSpec> paths;  ///< per slab, with the deploy departures
  std::vector<std::uint32_t> slabGroup;   ///< group of each slab
  std::vector<int> bay;                   ///< parked bay slot of each slab, or -1
  std::vector<std::uint32_t> cellSlab;    ///< slab of each cell (by CellId)
  bool travels{true};  ///< every layout travels (M24.6 removed M24.5's static fallback)
  std::vector<int> groupSlot;   ///< departure slot of each group (view::departureOrder)
  int slots{1};                 ///< number of departure slots
  std::vector<view::Vec3> arm;  ///< each slab's own mast axis (x, y): a rack's arm
  float lastLock{0};
  view::Bounds room;  ///< the room's inner box
  view::Bounds layoutBounds;
  float floorZ{0};  ///< board space: the lab floor the robots roll on
  /// M26.8: one robot per mast group (its plan: dock, rack front, play position), and
  /// whether a relayout is moving the slabs, so the robots follow them (`robotPose` track).
  std::vector<view::RobotPlan> robots;
  bool trackRobots{false};
  /// M26.5b round 2: what the jaws hold. A staged relayout (`Relayout::staged`) carries one slab
  /// at a time, so the jaws hold `held` (-1: nothing, the hand is travelling empty) at `pose`
  /// (the virtual slab the grip point belongs to). Absent: the primary slab, in its own pose.
  struct Head {
    int held{-1};
    view::SlabPose pose;
  };
  std::optional<Head> head;
  /// Per slab, how much of its rod and stand is out (the head hands a slab over to and from
  /// its jaws). Empty: all out.
  std::vector<float> support;
  /// Per slab, how far its post is down (a staged relayout plans every post; M35). Empty: by
  /// the slab's own state (`view::BracketHold::stand`).
  std::vector<float> stand;
  std::string bayPrefix;
  float bayWidth{0},
      bayDepth{0};  ///< a parked slab's face, board units (edge-on in its bay)
};
/// Null when the lab has no `[deploy]` table or the layout is empty. `xform` places the
/// lab explicitly (M24.6); null fits it to the layout (`view::placeLayout`).
[[nodiscard]] std::optional<RigLayout> rigLayout(const LabScene& lab,
                                                 const std::vector<view::Placement>& p,
                                                 const view::RigXform* xform = nullptr);
/// The rig after a layout change (M24.6): the lab stays where `previous` stood while the
/// new layout still fits there at the same scale, so only slabs that change move.
[[nodiscard]] std::optional<RigLayout> rigLayoutAfter(
    const LabScene& lab, const RigLayout& previous,
    const std::vector<view::Placement>& p);

/// Rest is the deployed game; a deploy at `age` seconds from the move start; a stow at
/// `age` seconds after its shutdown (departure slots leave last first).
enum class RigPhase : std::uint8_t { Rest, Deploy, Stow };
[[nodiscard]] std::vector<view::SlabPose> rigPoses(const RigLayout& layout,
                                                   RigPhase phase, float age,
                                                   float intensity);

/// One piece of rig hardware drawn, for tests and the `rig` console dump.
struct RigPiece {
  enum class Kind : std::uint8_t {
    Chassis,  ///< M26.8: the robot's low body on its wheels
    Wheel,    ///< a tyre, its hub or the marker that shows the roll
    Turret,   ///< the turntable, its pedestal and the shoulder block
    Link,     ///< the upper arm or the forearm (and its sleeve)
    Joint,    ///< a joint housing: shoulder, elbow, wrist
    Gripper,  ///< the end effector: palm bar, jaws, mount plates
    Tab,      ///< the slab's handle the jaws close on
    Led,      ///< the status strip, and the dock's light
    Bracket,  ///< M26.5b: a rod of the head that holds a slab other than the jaws'
    Yoke,
    Back,
    TBar,   ///< a rack's horizontal bar from the column to a slab's arm (M24.6)
    Cable,  ///< a 5D light-guide cable segment (M24.6)
  } kind;
  int group{-1};
  int slab{-1};
  view::Bounds bounds;
};
/// The robot of every mast group for these slab poses (`view::robotPose` on the group's
/// primary slab, the lowest of its stack).
[[nodiscard]] std::vector<view::RobotPose> rigRobots(const RigLayout& layout,
                                                     const std::vector<view::SlabPose>& poses);
/// The parked bay (0..7) slab `slab` leaves from and returns to (`RigLayout::bay` for the
/// first eight).
[[nodiscard]] int baySlot(std::size_t slab) noexcept;
/// The slab a group's robot holds: the lowest of its stack.
[[nodiscard]] std::size_t primarySlab(const RigLayout& layout, std::size_t group) noexcept;
/// What the jaws hold and where: `layout.head`, else the primary slab in its own pose.
[[nodiscard]] RigLayout::Head headOf(const RigLayout& layout,
                                     const std::vector<view::SlabPose>& poses);
/// The bracket of slab `s` for these poses (`view::bracketOf` with the layout's floor and the
/// slab's support); `robot` is the head's. Meaningless for the held slab.
[[nodiscard]] view::Bracket slabBracket(const RigLayout& layout, const view::RobotPose& robot,
                                        const std::vector<view::SlabPose>& poses, std::size_t s,
                                        const std::vector<int>& slots);
/// The clip of the palm each slab's bracket hangs from, by hang height:
/// the tallest slab's clip is outermost and the lowest's innermost, so a rod's inward run to
/// its handle never crosses the climb of a slab lower than itself (a stack's climbs stand at
/// one place; they run side by side, not through each other). Every slab of a further mast
/// group is ranked with the rest: there is one palm, so one set of clips.
[[nodiscard]] std::vector<int> bracketSlots(const RigLayout& layout);
/// Where the lab's dock is, board space: the floor point under the docked robot's chassis.
[[nodiscard]] view::Vec3 dockOf(const LabScene& lab, const view::RigXform& x) noexcept;
/// The robot's parts, its status LED and (for a group beyond the lab's own dock) its dock
/// pad, appended to the lab batches as copies of their templates (`rig.robot.*`), with the
/// yokes, T-bars and slab backs and each slab's handle. `backFade` dims the slab backs through
/// the screen door as a shape's skin lifts off them (`slabBackFade`, M25.4); at 0 they are
/// not drawn.
/// M32: `seconds` is the presentation clock for the robot's idle micro-motion.
std::vector<RigPiece> appendRig(InstanceSet& set, const LabScene& lab,
                                const RigLayout& layout,
                                const std::vector<view::SlabPose>& poses,
                                float backFade = 1.0f, float seconds = 0);
/// The robot docked and powered down where the lab keeps it, drawn in the lab's own space
/// (or board space through `xform`): the picture of every scene that has no game rig.
/// M32: `seconds` is the presentation clock for its idle micro-motion.
std::vector<RigPiece> appendDockedRobot(InstanceSet& set, const LabScene& lab,
                                        const view::RigXform* xform = nullptr,
                                        float seconds = 0);
/// The board rides its travelling slabs (M24.5): each board instance (cells, pieces,
/// shadows, flourishes, the standby LED) of a slab that is not clamped moves rigidly with
/// the slab's pose, shrunk to the bay's size while it is edge-on; parked in the bay it is
/// not drawn. Clamped slabs are untouched, so the lock swaps nothing. Render-only:
/// picking and every board-space system stay where they are. M25.3: so does the shape
/// view's surface mesh (flat while it travels), vertex by vertex, its normals turned.
void carryBoard(InstanceSet& set, const RigLayout& layout,
                const std::vector<view::SlabPose>& poses);
/// The parked carriage and bridges are replaced by the per-group copies; a parked
/// slab is not in its bay while it is out.
[[nodiscard]] bool hiddenInGame(const io::LabPart& part, const RigLayout& layout,
                                const std::vector<view::SlabPose>& poses);
/// Which slabs draw the real board (clamped), by slab index.
[[nodiscard]] std::vector<bool> slabsShown(const RigLayout& layout,
                                           const std::vector<view::SlabPose>& poses);
/// M24.6: a layout change in flight. Every slab of the new layout either moves from the
/// old slab it was (`view::slabRelayout`, lifted, carried along the rails and turned, in
/// lab world while the lab eases from the old placement to the new over 1 s) or arrives
/// from the rack (`view::slabDeploy`); old slabs with no new one go back to the rack.
inline constexpr float kLabScaleEaseSeconds = 1.0f;
/// M35 round 2: a slab whose two layouts hang it within this (lab cells, 5 mm) and the same way up
/// stays where it is: the hand does not make a trip to it (two views that hang a slab alike differ
/// by a millimetre or two in the tilt's rounding).
inline constexpr float kRelayoutStillCells = 0.1f;
struct Relayout {
  RigLayout from, to;
  std::vector<view::SlabMatch> matches;   ///< `view::matchSlabs`: new slabs, then leaving
  std::vector<view::RelayoutSpec> specs;  ///< per new slab, lab world (matched ones)
  std::vector<int> arrivals;              ///< new slabs from the rack
  std::vector<int> leaving;               ///< old slabs back into it
  float seconds{0};    ///< until every slab is clamped and the lab placed
  float timeScale{1};  ///< cached dilation for unusually long rack arrival/return paths
  /// M25.3: seconds before anything moves, while a formed shape unforms to flat
  /// (`view::kRigUnformSeconds`; 0 when the shape was flat). Set by the front end.
  float lead{0};
  /// M26.5b round 2 and M35: a relayout of a physical rig (up to the rack's eight slabs, none arriving
  /// or leaving: a view that changes the slab count takes the game into VR) is staged: the robot rolls
  /// and its head holds one slab (the *lead*) in its jaws while the others ride their rods and move at
  /// once, each when its way is clear and its rod in range; where no one lead reaches them all the jaws
  /// take the change in rounds. A slab set down beyond a rod's range stands on a post. Each step is the
  /// head travelling empty to a slab's starting pose (`Travel`: from the slab it last held to `slab`)
  /// or holding `slab` while the slabs move (`Carry`); `startAt` is the age (before `timeScale`) each
  /// moved slab's own move begins. Not staged: a layout of one slab (the jaws stay on it) or beyond the
  /// rack.
  struct Step {
    enum class Kind : std::uint8_t { Travel, Carry } kind{Kind::Carry};
    int origin{-1};  ///< Travel: the slab whose pose the hand starts from
    int slab{-1};    ///< Travel: the slab it goes to; Carry: the slab carried
    float start{0}, end{0};
  };
  /// A window of age, before `timeScale`; `+-1e9` is open.
  struct Window {
    float from{0}, to{0};
  };
  bool staged{false};
  /// M35: the jaws are on `slab` from `start` to `end` for a Carry (the slab itself moves in its
  /// own window `startAt`, and several may move at once, each on its rod); a Travel is the empty
  /// hand going from `origin` to `slab`.
  std::vector<Step> steps;
  /// Per new slab (staged): when its post stands fully down. It comes down over `kHandSeconds`
  /// before the window, while the rod holds, and goes up over `kHandSeconds` after it, once
  /// the rod is back.
  std::vector<std::vector<Window>> posts;
  std::vector<float> startAt;  ///< per new slab (staged): when its carry begins
  int headFrom{-1}, headTo{-1};  ///< the new slab the jaws hold at the start and at the end
  /// M35 round 2: a hand raised over a stack needs the chassis standing farther back for the whole
  /// relayout (the elbow stays behind the grip). The chassis eases out over `pre` seconds with the hand
  /// at rest, follows the grip, and eases back over `post` seconds once the plan has ended: `seconds`
  /// is `pre + planSeconds + post` (times `timeScale`). `standMetres` is the extra stand-back in
  /// robot metres, negative where the elbow rule of `view::robotPose` alone decides (unstaged).
  float standMetres{-1.0f};
  float pre{0}, post{0}, planSeconds{0};
  /// The chassis swings round behind a turned slab (`false`: it keeps to its side at rest, within the
  /// chassis' speed and acceleration caps; a relayout whose arm cannot clear the stack that way swings).
  bool swing{false};
  /// No plan of the rack's one robot carries this change out within 15 seconds without a slab passing
  /// through another or the arm through a stack (slabs that swap places, a quarter turn of a tall stack):
  /// the front end takes the game into the implant's space for it, as for a view that adds or removes slabs.
  bool needsVr{false};
};
[[nodiscard]] Relayout relayoutOf(const LabScene& lab, const RigLayout& from,
                                  const std::vector<view::Placement>& fromPlacements,
                                  const RigLayout& to,
                                  const std::vector<view::Placement>& toPlacements);
/// One frame of a relayout `age` seconds in (calm: the end at once). Through the move's
/// `lead` every slab holds its starting pose, clamped (M25.3).
struct RelayoutFrame {
  /// The new rig in the eased lab, plus one extra single-slab group per leaving slab
  /// (indices from `to.slabs.size()` on), so `appendRig` draws them all.
  RigLayout layout;
  std::vector<view::SlabPose> poses;  ///< per `layout` slab
  /// Per new slab: the rigid carry of its board (translation + yaw about its new centre).
  struct Carry {
    bool moves{false};
    bool arriving{false};     ///< from the rack: rides its deploy path instead
    view::Vec3 from{}, to{};  ///< pivot (the new hang centre) and where it is now
    float yaw{0};             ///< radians, relative to the new pose
  };
  std::vector<Carry> carry;
  bool done{false};
};
[[nodiscard]] RelayoutFrame relayoutFrame(
    const LabScene& lab, const Relayout& move,
    const std::vector<view::Placement>& toPlacements, float age, float intensity);
/// The board rides its slabs through a relayout: a moving slab's instances follow its
/// translation and yaw; an arriving slab's ride its deploy path (`carryBoard`). Render
/// only, like `carryBoard`.
void carryRelayout(InstanceSet& set, const RelayoutFrame& frame);
/// The arriving slabs' boot age: 0 (dark) until the last of them locks, then the age of
/// their boot; empty once it is over or when nothing arrives.
[[nodiscard]] std::optional<float> relayoutBootAge(const Relayout& move, float age,
                                                   float intensity) noexcept;

/// The same cells at the same places, by slice.
[[nodiscard]] bool samePlacements(const std::vector<view::Placement>& a,
                                  const std::vector<view::Placement>& b) noexcept;
/// `b` is `a` moved as a whole in x and y: the shape view switching on or off (M24.9).
[[nodiscard]] bool shiftedPlacements(const std::vector<view::Placement>& a,
                                     const std::vector<view::Placement>& b) noexcept;
/// The lab game's layout, followed from frame to frame (M24.6): a change of view moves
/// the hardware rather than snapping. Moved down from the front end (M25.7b) so a test
/// drives the very decisions the game makes. Pure in explicit time: `now` is the frame's
/// presentation seconds.
struct RigFollow {
  std::vector<view::Placement> placements;  ///< the layout the rig stands in
  std::optional<RigLayout> layout;
  std::optional<Relayout> move;         ///< the last layout change
  std::vector<view::Placement> moveTo;  ///< the placements it lands in
  double start{-1e9};
  /// The rig around `placements`, built on first use.
  const RigLayout* layoutFor(const LabScene& lab);
  /// Follow `next`: a change becomes a relayout move when `animate` (no deploy or stow is
  /// running), else the rig snaps to it. The shape view switching on or off moves the
  /// whole lab with the board, so nothing on screen jumps (M24.9). `formed`: the shape
  /// is formed, so the move first unforms it (M25.3). Returns true when a move began.
  bool follow(const LabScene& lab, const std::vector<view::Placement>& next, bool animate,
              bool formed, double now);
  /// This frame's relayout, `age` seconds after its start (`RigFrame` in the front end):
  /// empty once it is over, or when there is none.
  [[nodiscard]] std::optional<RelayoutFrame> frame(const LabScene& lab, float age,
                                                   float intensity) const;
};

/// M24.6 light bridges as beams of light: each bridge's curve as `kBridgeSegments`
/// hologram `cylinder` segments, 0.01 m across, its seam colour at alpha 0.55 x `power`
/// (the slab edges emit it, so it fades with the board), around a glow core 0.004 m
/// across. Board space. Returns the instances added.
inline constexpr int kBridgeSegments = 16;
inline constexpr float kBridgeBeamMetres = 0.01f;
inline constexpr float kBridgeCoreMetres = 0.004f;
inline constexpr float kBridgeAlpha = 0.55f;
std::size_t appendBridges(InstanceSet& set, const std::vector<view::LightBridge>& bridges,
                          float power);

/// M26.5b: a bridge's two ends are fed from the bracket head: each end's edge midpoint drops
/// to the height of its slab's handle foot (`drop`) and runs in to that foot (`tip`, where
/// the slab's bracket ends, or the jaws' handle for the primary slab) as the same hologram beam.
struct BridgeFeed {
  std::uint32_t slab{0};
  view::Rgba color{};
  view::Vec3 edge{}, drop{}, tip{};
};
[[nodiscard]] std::vector<BridgeFeed> bridgeFeeds(const RigLayout& layout,
                                                  const std::vector<view::SlabPose>& poses,
                                                  const std::vector<view::LightBridge>& bridges);
std::size_t appendBridgeFeeds(InstanceSet& set, const std::vector<BridgeFeed>& feeds,
                              float power);

/// M24.6: a 5D light-guide cable, from the mast of the board a timeline branched from to
/// the mast of the new timeline's first board, 0.15 m above the higher of the two slab
/// faces, a 12-piece catenary sagging 8 % of its span.
inline constexpr float kCableAboveMetres = 0.15f;
inline constexpr float kCableMetres = 0.012f;
inline constexpr float kCablePulseSpeed = 0.6f;  ///< m/s
inline constexpr int kCablePulses = 3;
struct RigCable {
  int slabA{-1}, slabB{-1};  ///< parent's and child's slab
  std::vector<view::Vec3> points;
};
[[nodiscard]] std::vector<RigCable> rigCables(
    const RigLayout& layout, const std::vector<view::SlabPose>& poses,
    const VariantSpec& v, const view::ViewConfig& cfg,
    const std::vector<view::TimelineLink>& links);
/// Glass `#9FE8FF`, with `kCablePulses` glow dots per cable running along it at 0.6 m/s
/// while `power` > 0. `seconds` is explicit presentation time.
std::size_t appendCables(InstanceSet& set, const std::vector<RigCable>& cables,
                         float seconds, float power);

/// M24.6: a stacked shape view cannot hang on slabs, so the physical slabs stand by out
/// of its way. M26.5 re-expresses this for the floor carriage: with no ceiling to lift
/// to, a parked group *lowers* until its lowest slab's underside is `kParkUnderMetres`
/// above the floor, its column retracts to a short pedestal, and the projected shape
/// above is clear. `f` is 0 at the hang and 1 parked.
inline constexpr float kParkUnderMetres = 0.25f;
/// The stacked shape's tiles as light (`BoardOptions::stackedLight`).
inline constexpr float kStackedLightOpacity = 0.8f;
/// How far the slabs have risen for a stacked shape view at morph point `formed`: they
/// leave as the shape starts to form and are parked by a third of the way.
[[nodiscard]] float parkFraction(float formed) noexcept;
void parkClear(const RigLayout& layout, std::vector<view::SlabPose>& poses, float f);
/// The standby light of each parked slab (amber, at its near-left corner).
std::size_t appendStandby(InstanceSet& set, const RigLayout& layout,
                          const std::vector<view::SlabPose>& poses);

/// M24.9: a glued 2-D board shown as its shape (`render::PlaySurface`) is drawn round the
/// surface's own centre, not the flat layout's, so the rig is built from the placements
/// moved in x and y onto the shape's centre (at `formed` 0; the shapes keep it as they
/// form). Anything else - a flat-only board, a stacked D >= 3 shape - is returned as is.
[[nodiscard]] std::vector<view::Placement> shapeRigPlacements(
    const VariantSpec& v, const std::vector<view::Placement>& p);
/// The placements the rig stands in: `p` itself, or `shapeRigPlacements` while the
/// geometry view draws the board as its surface (`surface`).
[[nodiscard]] std::vector<view::Placement> rigPlacementsFor(
    const VariantSpec& v, const std::vector<view::Placement>& p, bool surface);
/// Where slab `slab`'s yoke meets its back: the carrier's centre at the yoke's height.
/// The skin's spokes start here (M24.9).
[[nodiscard]] view::Vec3 yokeBoss(const RigLayout& layout,
                                  const std::vector<view::SlabPose>& poses,
                                  std::size_t slab) noexcept;

/// M24.9: the lab game frames its board on more of the screen than the HUD's safe stage.
/// The lab's HUD is a few small panels at the edges, so the board may run behind their
/// corners; `width`/`height` are the safe stage's fractions (`applyStage`), and the
/// result is what the session frames on.
inline constexpr float kLabStageGrow = 1.35f;
[[nodiscard]] std::array<float, 2> labStageArea(float width, float height) noexcept;

/// A deploy's or stow's camera flight (M24.5), at `age` seconds into the move. `lock` is
/// the last slab's lock (deploy) or the stow's arrival; `shutdown` the stow's shutdown.
struct RigFlight {
  bool deploy{true};
  float age{0}, lock{0}, shutdown{0};
  /// M26.2: the stow's views-fold before the shutdown; the camera holds the game camera
  /// through it, watching the shape flatten and the copies leave, before it backs off.
  float fold{0};
};
/// The flight from the lab's station camera `lab` to `game` (deploy) or back (stow), in
/// board space. The eye rides `view::blendCamera` with `rigEase`; the aim watches the
/// travelling slab - the first group's out of the rack, the last group's back in -
/// turning onto it and off it smoothly, so every endpoint is held exactly.
[[nodiscard]] view::OrbitCamera rigFlightCamera(const RigLayout& layout,
                                                const std::vector<view::SlabPose>& poses,
                                                const RigFlight& flight,
                                                const view::OrbitCamera& game,
                                                const view::OrbitCamera& lab);

/// M24.9: a flight keeps the eye at least `kFlightClearMetres` from every carried slab -
/// its body and the board riding it (`kCarriedBelowCells` under the hang centre to
/// `kCarriedAboveCells` over it, a piece's crown) - pushing it straight out of that
/// margin, and out underneath when it is over the slab, never up between the slab and
/// its rail. Clamped and parked slabs are not carried.
inline constexpr float kFlightClearMetres = 0.32f;
inline constexpr float kCarriedBelowCells = 0.4f;
inline constexpr float kCarriedAboveCells = 1.5f;
[[nodiscard]] view::Vec3 clearOfSlabs(const RigLayout& layout,
                                      const std::vector<view::SlabPose>& poses,
                                      view::Vec3 eye) noexcept;

/// The game camera backed off along its view ray until its eye is `kFlightClearMetres`
/// clear of every slab's lift column (each slab at its hang, swept up to its rail), no
/// further than the room allows. A deploy's flight lands there and settles onto `game`
/// over `kFlightSettleSeconds` once every slab is clamped; a stow backs off to it over
/// the shutdown first (M24.9).
inline constexpr float kFlightSettleSeconds = 0.6f;
inline constexpr float kLiftMarginMetres = 0.08f;
[[nodiscard]] view::OrbitCamera clearOfLifts(const RigLayout& layout,
                                             const view::OrbitCamera& game);

/// Room-light focus: 1 in the menus, kFocusLevel while a game runs.
[[nodiscard]] float deployFocus(float age, float lock, float total,
                                float intensity) noexcept;
[[nodiscard]] float stowFocus(float age, float shutdown, float arrive, float total,
                              float intensity) noexcept;
/// One point light per mast group (at most two; the rest merge into the nearest), 0.12 m
/// above the group's top slab, coloured by its cells' mean emission and scaled by power.
[[nodiscard]] std::vector<GpuLight> slabGlowLights(const RigLayout& layout,
                                                   const InstanceSet& board);
/// Clamp the session's stored orbit so the eye stays inside the room.
void constrainGameCamera(app::Session& session, const RigLayout& layout);
/// Walls, shelves, boxes and the bench fade when they stand between eye and target.
[[nodiscard]] float labPartFade(const io::LabPart& part, const view::Bounds& bounds,
                                const view::Vec3& eye, const view::Vec3& target,
                                const RigLayout& layout) noexcept;
/// The lab's station camera seen from board space.
[[nodiscard]] view::OrbitCamera toBoardCamera(const view::OrbitCamera& station,
                                              const view::RigXform& x) noexcept;
/// Move lab-world instances (projector geometry) into board space.
void placeInstances(std::vector<Instance>& list, const view::RigXform& x) noexcept;

}  // namespace cb::render
