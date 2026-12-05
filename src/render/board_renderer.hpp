// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "io/obj_mesh.hpp"
#include "render/image_io.hpp"
#include "render/implant_layer.hpp"
#include "render/lab_light.hpp"
#include "render/offscreen_target.hpp"
#include "render/piece_mesh.hpp"
#include "render/post_process.hpp"
#include "space/coord.hpp"
#include "view/adjacent.hpp"
#include "view/camera.hpp"
#include "view/cell_fx.hpp"
#include "view/layout.hpp"
#include "view/move_anim.hpp"
#include "view/seams.hpp"
#include "view/snapshot.hpp"
#include "view/theme.hpp"

namespace cb::render {

/// M28b: the piece level-of-detail profile a device gets. A discrete, integrated or
/// virtual GPU draws the full model down to a small piece (`LodProfile::Gpu`); a CPU
/// implementation such as lavapipe, or a type the driver does not name, keeps M28's
/// software thresholds, the choice that cannot cost a frame.
[[nodiscard]] LodProfile lodProfileFor(VkPhysicalDeviceType type) noexcept;

/// The colour parity of a square: the sum of its coordinates on `drawnAxes` (even =
/// dark). With `swapLayers`, every axis beyond the first two that is not already one of
/// the drawn axes also counts, so the second, fourth ... layer of a 3-D board is the
/// colour opposite to the layer below it instead of a copy of it.
[[nodiscard]] inline int squareParity(const Coord& c, const std::uint8_t* drawnAxes,
                                      std::size_t drawnCount, bool swapLayers) noexcept {
  int parity = 0;
  for (std::size_t i = 0; i < drawnCount; ++i) parity += c.c[drawnAxes[i]];
  if (swapLayers) {
    for (std::uint8_t a = 2; a < c.n; ++a) {
      bool drawn = false;
      for (std::size_t i = 0; i < drawnCount; ++i) drawn = drawn || drawnAxes[i] == a;
      if (!drawn) parity += c.c[a];
    }
  }
  return parity;
}

/// One instanced box or piece.
/// The `Instance::material` of a lab part of glass (M27 item 2): glass (3) with the 0.5
/// sub-flag, which `board.frag` turns into alpha and `BoardRenderer::draw` into the
/// blended glass pass. Plain 3 is the board's own opaque glass, which is untouched.
inline constexpr float kLabGlassMaterial = 3.5f;

/// Where the panes drawn before a blended layer end (M27 review fix 4). `farToNear` holds
/// the panes' squared eye distances, farthest first, and `first` is the next pane not yet
/// drawn; a layer whose nearest instance is `limitSquared` away is drawn over every pane
/// farther than that, so those panes (one past the last) go first, and a nearer pane
/// waits for the layer.
[[nodiscard]] inline std::size_t glassRunEnd(std::span<const float> farToNear,
                                             std::size_t first,
                                             float limitSquared) noexcept {
  while (first < farToNear.size() && farToNear[first] > limitSquared) ++first;
  return first;
}

struct Instance {
  float center[3]{};
  float scale[3]{};
  float color[4]{};
  /// Seam colour, alpha 0 when this cell is not on a glued face.
  float edge[4]{};
  /// Which sides are glued: bit 0 = -x, 1 = +x, 2 = -y, 3 = +y.
  float edgeMask{0};
  /// Rotation about the mesh's own Z, in radians. Lets one mesh - the rounded corner
  /// of a timeline connector - be placed in any of the four quadrants without four
  /// copies of the geometry.
  float roll{0};
  /// Which `InstanceSet::cellFx` record the shader reads for this instance (M23.10): 0 is
  /// "none"; a cell is `2 * (cell + 1)` and the piece standing on it `2 * (cell + 1) +
  /// 1`. Shares the edge-mask attribute, so the pipeline stays at sixteen vertex inputs.
  float fxCell{0};
  /// Full orientation as a quaternion (x,y,z,w), applied after `roll`. Identity on the
  /// flat board; on the geometry view it turns a cell's local +Z onto the surface normal,
  /// so a tile or a piece stands on the warped board with the ordinary camera and depth
  /// buffer (M17).
  float quat[4]{0.0f, 0.0f, 0.0f, 1.0f};
  /// Shader material: integer part selects matte (0), metal (1), plank wood (2),
  /// glass (3), hologram (4), glow (5), turned wood (6), LED panel (7) or the tiled
  /// view's projected light (9). Fractional part varies wood grain.
  float material{0};
  /// Cell display signal: stable seed, explicit response gain, effect weight (negative
  /// when the cell carries a gameplay cue: ambient glitches are suppressed there), and
  /// heat - the projector base's warm light, 0..1, its own channel so it is never clamped
  /// by the colour response (M23.9 D). On a hologram piece, `[3]` is instead its scan
  /// dominance (0 solid .. 1 scan-only). Projector material-4 instances instead set
  /// [2] = -1 to use color alpha as opacity. Zero on other non-panels and the sampled
  /// surface's identity instance.
  float panelSignal[4]{};
  /// Living colour change: previous colour (rgb) and seconds since the change, negative
  /// when settled (see `MeshVertex::panelPrev`).
  float panelPrev[4]{0.0f, 0.0f, 0.0f, -1.0f};
};
static_assert(sizeof(Instance) == 120);

/// The sub-rectangle of the target the board is drawn into, in pixels. Zero width means
/// the whole target. At namespace scope because a nested class's default member
/// initializers cannot be used in a default argument inside the enclosing class.
struct BoardRect {
  float x{0}, y{0}, width{0}, height{0};
  [[nodiscard]] bool valid() const noexcept { return width > 0 && height > 0; }
};

/// A slice's slab (its plinth) reaches this far beyond its outermost cell centres, and
/// is this deep under the cells (its half height; the box is twice that). The bezel
/// margin beyond the cell's own half width is what the rig measures slabs with (M24.5).
inline constexpr float kPlinthOutset = 0.78f;
inline constexpr float kPlinthDepth = 0.13f;
inline constexpr float kBezelMargin = 0.28f;  ///< kPlinthOutset - the cell's half pitch
/// M25.5: the boards in the implant's space are light (`BoardOptions::vrLight`): each
/// cell a hologram tile at this opacity, through the projector opacity path.
inline constexpr float kVrLightOpacity = 0.85f;

inline constexpr float kSeamHoverGain = 1.8f;  ///< hovered axis: colour multiplier
/// The hovered axis's flat rails are this many times wider (M27 item 4).
inline constexpr float kSeamHoverWidth = 2.2f;
inline constexpr float kSeamHoverDim = 0.55f;  ///< other glued axes

/// What the board shows. Driven by the player's settings; the renderer holds no
/// opinions of its own about what is worth marking.
enum class Cut : std::uint8_t { Plank, Turned };
float shaderMaterial(view::Material material, Cut cut, float variation);
/// M25.5/M25.6: a board colour as the implant's light. The LED fills are dark until they
/// emit, and a hologram tile shows only its own colour, so the checker (and every cue
/// mixed into it) is lifted, at `kVrLightOpacity`. Lattice tiles and shape patches alike.
[[nodiscard]] view::Rgba vrLightColor(const view::Rgba& fill, const view::Theme& theme);

struct BoardOptions {
  bool labMode{false};
  bool showLegalMoves{true};
  bool showLastMove{true};
  /// Flip square colours on every second layer of a board with 3+ axes
  /// (`Settings::swapLayerColors`).
  bool swapLayerColors{false};
  bool showCheck{true};
  bool showSeams{true};
  /// The seam-legend hover (M23.12 section 1): the drawn axis (an index into
  /// ViewConfig::screenAxes) whose seams are brightened while the others dim; -1 for
  /// none. Colour only: no instance is added, removed or moved.
  int seamHighlightAxis{-1};
  /// How a lab part of glass material is drawn (M27 item 2): 1 see-through (alpha blended
  /// after the opaque lab, sorted back to front, tinted, with a fresnel rim), 0 opaque as
  /// before M27, 2 not drawn (a debug state for A/B captures). The board never reads it.
  int labGlass{1};
  /// Nothing closer to the camera than this many cells is drawn (`Settings::nearClip`).
  float nearClip{0.1f};
  /// 1 keeps the height a piece's value implies; 0 makes every piece the same height.
  float pieceHeightScale{1.0f};
  /// Draw the board flat, looking straight down, with pieces as tokens rather than as
  /// models. Fewer triangles, no orbiting, and - the point of it - readable on a
  /// machine that cannot comfortably draw the three-dimensional scene.
  bool flat{false};
  /// Draw the board as the surface its geometry describes: cells become tiles on the
  /// warped surface and pieces ride its normals, all through the ordinary camera (M17).
  /// Only meaningful for a glued 2-D variant; `buildInstances` ignores it otherwise.
  bool surface{false};
  /// Where the board sits on that surface, in cells: slide it one along the files and a1
  /// is where b1 was. A pose, not a shape - the cells, the moves and the position are
  /// untouched at any value (M17).
  float surfaceSlideU{0.0f};
  float surfaceSlideV{0.0f};
  /// The `hyper4` tesseract's own two live fourth-dimension rotation angles, in radians
  /// (M17.12 part B): the middle-drag's 4D turn, where a glued board has a slide. U is
  /// the file/aeon plane the library's spin used, so 0.9 is the pre-change picture; V is
  /// a second rank/aeon plane, 0 at rest. Ignored by every other shape.
  float surfaceHyperSpinU{0.9f};
  float surfaceHyperSpinV{0.0f};
  /// How far the surface has been turned through itself, 0 to 1 - a torus pulled inside
  /// out through its own hole, a cylinder rolled back over itself.
  float surfaceEvert{0.0f};
  /// How many half-turns the Klein bottle's ring twists over one lap. A diagnostic knob;
  /// 1 is the shipped surface.
  float surfaceTwist{1.0f};
  /// The ring or loop radius as a multiple of the shipped one, the cross-section
  /// unchanged: opens a tight torus/Klein bottle, or lengthens the Moebius loop.
  float surfaceOpenness{1.0f};
  /// The cross-section size as a multiple of the shipped one - the tube's thickness -
  /// leaving the ring radius alone.
  float surfaceThickness{1.0f};
  /// For the Klein bottle: how many board squares one rank end is rotated relative to the
  /// other before the collapse into the figure-eight (one square = 360/nx degrees),
  /// ramped along the rank so the square lines spiral.
  float surfaceCollapseSquares{0.0f};
  /// How far the surface has formed, 0 to 1 (M18.6): 0 is the flat board the SHAPE
  /// toggle starts from, 1 is the shipped shape. Default 1 so the flag is a no-op unless
  /// the front end is mid-morph.
  float surfaceFormed{1.0f};
  /// For a D >= 3 nested-shell shape: how far the levels have spread into their own
  /// radii, 0 to 1 - 0 is every level on one ring (the shape a 2-D torus already draws),
  /// 1 is the shipped nested shells (M13.9). Default 1, a no-op unless the front end is
  /// mid-morph, the same convention `surfaceFormed` uses.
  float surfaceShellSpread{1.0f};
  /// The board rests on a lab slab (M25.7b, `SurfacePose::onSlab`): the slide comes in
  /// with the bend, so the flat sheet stays on its slab. Off by default (lab off).
  bool surfaceOnSlab{false};
  /// The board mesh's alpha, 1 opaque down to a translucent ghost so the far side of the
  /// shape and the pieces on it show through (M17.10). The pieces stay opaque.
  float surfaceGhost{1.0f};
  /// Draw the shape view's pieces as icon-faced pucks rather than the sculptural meshes
  /// (M17.25), so a seat the tangent-field walk has turned about-face still reads as the
  /// piece it is. Only meaningful for the surface path; `buildInstances` ignores it for
  /// the flat board and the ordinary solid board.
  bool shapePieceCylinders{false};
  /// The one shared presentation intensity (M23.9 F), 0 to 1. Every new animated effect -
  /// LED breathing/sweep/flicker/glitches, the handoff trail, the far stars' twinkle -
  /// reads this; 0 is the calm presentation (static emitters and footprints stay, no
  /// glitches, no trail). A later calm setting is just this scalar.
  float presentationIntensity{1.0f};
  /// The lab's slab skin (M24.5b): on a lab game's parametrised 2-D shape the tiles keep
  /// their flat size, the membrane shows behind them and a Klein bottle's pass-through
  /// band is drawn as light. Set by the front end only on the lab game path.
  bool slabSkin{false};
  /// A seam latch flash (M24.5b): the wrap axis whose rail is boosted (-1 none) and the
  /// boost (`latchBoost`). Only read with `slabSkin`.
  int latchAxis{-1};
  float latchBoost{1.0f};
  /// A stacked D >= 3 shape view in the lab (M24.6): no slab can hold it, so every tile
  /// is drawn as projected light (hologram material, the projector opacity path) at this
  /// opacity. 0 = off, the LED tiles as before. Set by the front end only in a lab game.
  float stackedLight{0.0f};
  /// M25.5 the neural VR: the implant draws the boards as light - every lattice cell a
  /// hologram tile at `kVrLightOpacity` (projector opacity path), no plinth or bezel
  /// under it. Also the 2-D implant picture of a lab game. Set by the front end only.
  bool vrLight{false};
  /// M25.5 the lucid horizon behind the boards: how far it has opened, 0..1 (0 = off, the
  /// ordinary backdrop). An endless soft-lit floor at `lucidFloorZ` (board space) fading
  /// to a horizon, with a faint grid, a calm sky and the implant's synaptic hue as the
  /// light.
  float lucidHorizon{0.0f};
  float lucidFloorZ{0.0f};
  /// M22.2 the tiled view: the board's neighbours through its glued edges, drawn
  /// translucent around it on the ordinary (lattice) path, flat or solid. The front end
  /// sets it through `view::adjacentDrawn`, so it is never on with the shape.
  bool showAdjacent{false};
  /// 0..1, the live reveal (M22.4); a pure number, eased by `shapeEase`. 0 draws no copy.
  float adjacentAmount{1.0f};
  /// M26.3 the selected piece's legal targets that a route reaches on a copy, as
  /// (copy step, source cell). The copy's cell shows the same cue the centre's target
  /// gets, at the copy's own strength; empty with `showLegalMoves` off or the switch off.
  std::vector<view::CopyHighlight> adjacentHighlights;
};

/// Instances grouped by the shape that draws them - one draw call per shape.
struct InstanceSet {
  std::vector<Instance> instances;
  struct Batch {
    std::uint32_t first{0};
    std::uint32_t count{0};
  };
  std::array<Batch, kShapeSlots> batches{};
  /// Projector geometry uses material 4 and panelSignal[2] = -1 for instance alpha.
  std::vector<Instance> holo;
  std::vector<Instance> holoTokens;
  std::array<Batch, kShapeSlots> holoTokenBatches{};
  std::vector<Instance> holoBeam;  ///< Cylinder, blended after opaque passes.
  std::vector<Instance> lab;
  std::array<Batch, static_cast<std::size_t>(LabShape::Count) + 1> labBatches{};
  std::vector<Batch> labFileBatches;
  /// M17.26: how many of `batches[s]` are token discs rather than icon decals. The shape
  /// view emits the disc first and the icon second for each piece, both in this one
  /// batch; the first `discCounts[s]` draw from `discRanges[s]` and the rest from
  /// `cylinderRanges[s]`. Zero on every board that is not the shape view's puck board, so
  /// the ordinary per-shape draw is unchanged.
  std::array<std::uint32_t, kShapeSlots> discCounts{};
  /// How many LED panels the board has: scales the sparse glitch schedule so the rate is
  /// a few per ten seconds on any board size (M23.9 C).
  std::uint32_t panelCells{0};

  /// Board presentation effects (M23.10): boot, check ripple, game-end power-down.
  /// Indexed by `cell + 1`; record 0 is the neutral "no effect" one. Empty when nothing
  /// is running, which costs nothing - the renderer then binds a one-record neutral
  /// buffer.
  std::vector<view::CellFx> cellFx;
  view::FxGlobals fxGlobals;
  /// One neutral Cell-mesh draw after board FX composition, separate from shape batches
  /// so reapplying FX cannot leave an old standby light behind.
  std::optional<Instance> standbyLed;

  /// The geometry view's board, as one mesh (M17). A square on a curved surface is a
  /// patch of that surface, not a slab turned to face it, so it cannot be an instance of
  /// anything: it is built fresh each frame with its colour in its vertices. Empty
  /// everywhere else, which is every screen but one.
  std::vector<MeshVertex> surfaceVertices;
  std::vector<std::uint32_t> surfaceIndices;
  /// Which instance carries the transform for that mesh - an identity one, because the
  /// vertices are already in world space. The pipeline needs *an* instance bound.
  std::uint32_t surfaceInstance{0};
  /// The slab skin splits the surface mesh by material (M24.5b): the LED tiles, the light
  /// band (hologram), the membrane (matte with a sub-flag) and, during a seam latch, a
  /// blended glow strip each draw their own index range with their own identity instance.
  /// Empty everywhere else, where the whole mesh is one draw with `surfaceInstance`.
  struct SurfaceDraw {
    std::uint32_t firstIndex{0};
    std::uint32_t indexCount{0};
    std::uint32_t instance{0};
    bool blend{false};  ///< the latch strip: blended, drawn last
  };
  std::vector<SurfaceDraw> surfaceDraws;

  /// The capture flourish (M18.1): the captured piece shrinking out and the blood flash
  /// at the square it stood on. Kept apart from `instances` because these must be drawn
  /// with alpha blending - their alpha *is* the fade - in one pass after the opaque board
  /// rather than in the per-shape batches, which write depth and do not blend.
  std::vector<Instance> flourish;
  std::array<Batch, kShapeSlots> flourishBatches{};
  /// M17.26: the flourish's token discs, ahead of its icon decals in the same batch -
  /// `flourishBatches[s]`'s first `flourishDiscCounts[s]` draw from `discRanges[s]`.
  std::array<std::uint32_t, kShapeSlots> flourishDiscCounts{};

  /// The contact shadows (M18.2): one soft, dark decal under each occupied cell, flat or
  /// on a shape. Kept apart from `instances` for the same reason as the flourish - their
  /// softness *is* their alpha, so they cannot ride the opaque per-shape batches. Drawn
  /// in the same blended pass, before the flourish.
  std::vector<Instance> shadows;
  std::array<Batch, kShapeSlots> shadowBatches{};

  /// The `hyper4` wireframe scaffold (M17.12 part D): the tesseract's own 16-corner,
  /// 32-edge skeleton, drawn as thin bars so the eye has a small, stable frame to read
  /// the fourth-dimension rotation against instead of 256 independently moving tiles.
  /// Blended like the shadows, and for the same reason - a modest alpha is what keeps it
  /// a wire rather than a strut - so it cannot ride the opaque per-shape batches. Always
  /// fully drawn (depth-tested against the real board geometry); whether its far-side
  /// edges should dim is a separate judgement call. It never enters picking.
  std::vector<Instance> scaffold;
  std::array<Batch, kShapeSlots> scaffoldBatches{};

  /// The tiled view's copies (M22.2): every copy's cells and pieces, farthest ring first
  /// within each shape's batch, then the centre's glued rails fading under them. All
  /// translucent, so blended after the opaque board like the shadows. Empty with the
  /// switch off, which leaves every other list exactly as it was.
  std::vector<Instance> adjacent;
  std::array<Batch, kShapeSlots> adjacentBatches{};
  /// Per `adjacent` instance (CPU side only): the central cell it shows and its copy's
  /// ring; order 0 is a faded rail of the centre.
  struct AdjacentMeta {
    CellId source{kInvalidCell};
    std::uint8_t order{0};
  };
  std::vector<AdjacentMeta> adjacentCells;
  /// M27 item 8: every drawn copy cell owns an effect record of its own, after the
  /// board's (record `cellCount + 1 + slot * cellCount + source`, the copy's `slot` being
  /// its index among the non-centre copies), so the check wave can reach it later than
  /// the board's own cell. `applyBoardFx` fills each from its source cell and then
  /// rewrites the ripple from the tiled-plane distance. `x`/`y` are the cell's settled
  /// place in the tiled plane.
  struct AdjacentFx {
    std::uint32_t record{0};
    CellId source{kInvalidCell};
    float x{0};
    float y{0};
  };
  std::vector<AdjacentFx> adjacentFx;

  [[nodiscard]] std::size_t size() const noexcept {
    return instances.size() + (standbyLed ? 1 : 0);
  }
};

/// Mesh for the opaque sculptural batch. Only VR lattice Cells use the light sheet;
/// sampled surfaces, pieces, and the separately drawn flourish retain their meshes.
[[nodiscard]] const MeshRange& opaqueBoardRange(const MeshLibrary& meshes,
                                                std::size_t shape,
                                                const BoardOptions& options,
                                                const InstanceSet& set) noexcept;

enum class PanelDestination : std::uint8_t { Instance, Surface };

/// Optional, frame-local destinations for one logical panel's resolved colour.
/// Flat indices are final batched indices; surface ranges include a whole patch.
/// Repeated patches for one cell share the same pre-material, pre-rail target.
struct PanelTarget {
  CellId cell{kInvalidCell};
  view::Rgba color;
  PanelDestination destination{PanelDestination::Instance};
  std::uint32_t first{0};
  std::uint32_t count{1};
};

/// Draws a position. Consumes an immutable PositionView, never a live Position, and
/// never generates a move of its own - a highlight it draws came from the engine.
class BoardRenderer {
 public:
  static Result<BoardRenderer> create(
      const VulkanContext& ctx, VkFormat colorFormat = OffscreenTarget::kColorFormat);

  /// How many frames may be in flight at once. Two: the interactive path renders into a
  /// freshly acquired swapchain image while the previous frame is still being presented,
  /// which is the whole of M4.8's pipelining (ADR-0018).
  static constexpr std::uint32_t kFramesInFlight = 2;

  BoardRenderer() = default;
  ~BoardRenderer();
  BoardRenderer(const BoardRenderer&) = delete;
  BoardRenderer& operator=(const BoardRenderer&) = delete;
  BoardRenderer(BoardRenderer&& o) noexcept { *this = std::move(o); }
  BoardRenderer& operator=(BoardRenderer&& o) noexcept;

  [[nodiscard]] const view::Theme& theme() const noexcept { return theme_; }
  void setTheme(const view::Theme& t) noexcept { theme_ = t; }
  /// Explicit presentation seconds; invalid or negative input resets to zero.
  void setVisualTime(double seconds) noexcept;
  void setImplant(std::optional<ImplantParams> params) {
    implantParams_ = std::move(params);
  }
  /// The eyelids and defocus of waking up (M24.7), drawn in the post composite before the
  /// implant layer. Absent (the default) leaves the composite exactly as it was.
  void setWake(std::optional<PostWake> wake) noexcept { wake_ = wake; }
  /// How far out of focus the board is, 0 to 1.
  ///
  /// Pause steps the camera back and throws the board out of focus so the menu in front
  /// of it is what the eye lands on. Zero costs nothing at all - the passes are skipped,
  /// not run with a zero radius - so a game in play pays for none of it.
  void setBlur(float strength) noexcept { blur_ = strength; }
  [[nodiscard]] float blur() const noexcept { return blur_; }

  /// Depth of field for the lab room (M24.4c 4.4): the eye is focused at `focus` world
  /// units and everything at another depth blurs by up to `maxPx`. On a device that
  /// cannot read the depth buffer, `fallback` (0..1) drives the uniform defocus instead.
  /// The pause defocus, when running, wins.
  struct DepthOfField {
    float focus{1};
    float cocScale{0};
    float maxPx{0};
    float fallback{0};
    /// Daydream (M24.4d): a uniform floor on the circle of confusion, in pixels, and the
    /// soft-edged focus spot (centre in target pixels, radius and feather in pixels)
    /// inside which that floor falls to `spotFraction` of itself.
    float floorPx{0};
    float spot[2]{0, 0};
    float spotRadius{0}, spotFeather{1}, spotFraction{1};
  };
  void setDepthOfField(std::optional<DepthOfField> dof) noexcept { dof_ = dof; }
  /// True when depth of field would run the depth-aware pass on this device.
  [[nodiscard]] bool depthOfFieldAvailable() const noexcept {
    return ctx_->depthSampleable();
  }

  /// Post-processing (ADR-0025): render the scene into float colour, bloom its emitters,
  /// tone-map and grain it into the target. Off by default at this level so a bare
  /// renderer is the legacy reference; the application passes `Settings`. `bloomScale`
  /// multiplies the theme's `bloomStrength`.
  void setPost(bool enabled, float bloomScale) noexcept {
    postEnabled_ = enabled;
    bloomScale_ = std::isfinite(bloomScale) ? std::clamp(bloomScale, 0.0f, 4.0f) : 1.0f;
  }
  /// Whether the next `record` draws through the HDR path: requested and supported. The
  /// background callback reads this to pick the matching pipeline; it cannot change
  /// between the start of `record` and the callback, which runs inside it.
  [[nodiscard]] bool hdrScene() const noexcept { return postEnabled_ && post_.valid(); }
  /// Whether the device can run post at all (float attachment, filter, blend, MSAA).
  [[nodiscard]] bool postAvailable() const noexcept { return post_.valid(); }
  /// Counters of the frame slot's last post pass, for tests.
  [[nodiscard]] PostStats postStats(std::uint32_t frame) const {
    return post_.valid() ? post_.stats(frame) : PostStats{};
  }
  /// Why post is unavailable, empty when it is available. Reported once by the caller.
  [[nodiscard]] const std::string& postUnavailable() const noexcept {
    return postUnavailable_;
  }

  [[nodiscard]] const BoardOptions& options() const noexcept { return options_; }
  void setLights(const GpuLightBlock& b) noexcept { lights_ = b; }
  void setOptions(const BoardOptions& o) noexcept { options_ = o; }

  /// Cells the engine says were part of the last move, drawn with a lingering mark so a
  /// player can see what just happened without reading the ledger.
  void setLastMove(CellId from, CellId to) noexcept {
    lastFrom_ = from;
    lastTo_ = to;
  }
  /// Give the variant's authored piece bodies and icons slots in the mesh library and
  /// upload them. Cheap when nothing changed (a signature compare), and a rebuild only
  /// when a body was edited or another variant's pieces arrived. Call it before
  /// `buildInstances`; pieces whose bodies are not synced are drawn from their
  /// archetype, so skipping it is safe, just plain.
  Result<void> syncBodies(const VariantSpec& v);
  /// The shipped figurines (M28): the archetypes are rebuilt from them at once, and every
  /// later `syncBodies` keeps them. `setFigurinesEnabled(false)` returns to the primitive
  /// bodies (the A/B); both are cheap no-ops when nothing changes.
  Result<void> setFigurines(Figurines figurines);
  Result<void> setFigurinesEnabled(bool enabled);
  [[nodiscard]] bool figurinesEnabled() const noexcept { return useFigurines_; }
  /// M28b: the level-of-detail thresholds in force. By default the device's
  /// (`lodProfileFor(ctx.deviceType())`: lavapipe keeps M28's, a GPU draws the full model
  /// down to a far smaller piece); a pin (console `lod`, CLI `--lod`) overrides it for
  /// the run and `nullopt` releases it. Takes effect at the next `record`.
  void setLodProfile(std::optional<LodProfile> pin) noexcept { lodPin_ = pin; }
  [[nodiscard]] std::optional<LodProfile> lodPin() const noexcept { return lodPin_; }
  [[nodiscard]] LodProfile lodProfile() const noexcept {
    return lodPin_.value_or(deviceLod_);
  }
  std::vector<std::uint32_t> addLabMeshes(const std::vector<io::ObjMesh>& meshes);
  /// Royal cell to mark as under attack, or kInvalidCell.
  void setCheckCell(CellId c) noexcept { checkCell_ = c; }

  /// Turn a snapshot into instances. Pure and side-effect free, so it is unit-testable
  /// with no Vulkan at all - which is where most rendering bugs are actually found.
  /// `seams` colours the edges that are not really edges, and `anim` moves one piece
  /// off its cell while it is travelling. Both are optional: a still frame of a plain
  /// box needs neither, and the tests that cover instance building pass nullptr.
  [[nodiscard]] InstanceSet buildInstances(
      const view::PositionView& p, const view::ViewConfig& cfg,
      const view::SeamMap* seams = nullptr, const view::MoveAnimation* anim = nullptr,
      const std::function<bool(CellId)>& visible = {},
      const std::function<bool(CellId)>& present = {},
      const std::vector<view::TimelineLink>& links = {},
      std::vector<PanelTarget>* panelTargets = nullptr) const;
  /// Consume the CPU standby output after applyBoardFx, on flat slabs only.
  [[nodiscard]] static std::optional<Instance> buildStandbyLed(
      const InstanceSet& set, std::span<const view::Placement> placements);
  /// Render one frame into `target`, leaving the colour image in TRANSFER_SRC_OPTIMAL.
  /// `overlay` records extra commands inside the same render pass, which is how the UI
  /// is drawn over the board without a second path. `background` records commands at the
  /// very start of that pass, before the board's own viewport and draws, so an ambient
  /// field can be painted behind the board rather than over it; an empty one changes
  /// nothing.
  Result<void> render(const OffscreenTarget& target, const InstanceSet& instances,
                      const view::OrbitCamera& camera,
                      const std::function<void(VkCommandBuffer)>& overlay = {},
                      const std::function<void(VkCommandBuffer)>& background = {},
                      BoardRect boardRect = {});

  /// Record one frame into a command buffer the caller owns and submits. Nothing is
  /// waited on, so the caller can keep `kFramesInFlight` frames overlapping; `frame`
  /// selects the per-frame instance buffer and blur descriptors, and must be
  /// `0 .. kFramesInFlight-1`. The colour image is left in COLOR_ATTACHMENT_OPTIMAL for
  /// the caller's own final transition. `render` above is the synchronous wrapper used by
  /// captures and tests, which leaves the image in TRANSFER_SRC_OPTIMAL.
  Result<void> record(VkCommandBuffer cmd, const OffscreenTarget& target,
                      const InstanceSet& instances, const view::OrbitCamera& camera,
                      const std::function<void(VkCommandBuffer)>& overlay,
                      const std::function<void(VkCommandBuffer)>& background,
                      BoardRect boardRect, std::uint32_t frame);

  Result<Image> renderToImage(const OffscreenTarget& target, const view::PositionView& p,
                              const view::ViewConfig& cfg,
                              const view::OrbitCamera& camera);

  [[nodiscard]] static view::Vec3 cellHalfExtent();

 private:
  Result<void> buildPipeline();
  Result<void> buildBackdropPipeline();
  Result<void> buildBlurPipeline();
  Result<void> buildDofPipeline();
  Result<void> bindDofTarget(const OffscreenTarget& target, std::uint32_t frame);
  /// Point the frame's two descriptor sets at this target's images. Rewritten only when
  /// the target's colour view changes; the frame slot's fence is what makes that safe
  /// while the previous frame of the same slot may still have been reading them.
  Result<void> bindBlurTarget(const OffscreenTarget& target, std::uint32_t frame);
  Result<void> uploadGeometry();
  Result<void> ensureInstanceCapacity(std::uint32_t frame, std::size_t count);
  /// Create the effect buffer's descriptor layout and pool; the sets are written when a
  /// frame's buffer is first made or grown.
  Result<void> buildFxDescriptors();
  /// Upload the frame's local lights; its slot fence protects host writes.
  Result<void> uploadLights(std::uint32_t frame);
  /// Make the frame's effect buffer hold `set`'s records (or the one neutral record) and
  /// its globals.
  Result<void> uploadFx(std::uint32_t frame, const InstanceSet& set);
  Result<void> ensureSurfaceCapacity(std::uint32_t frame, std::size_t vertices,
                                     std::size_t indices);

  const VulkanContext* ctx_{nullptr};
  VkFormat colorFormat_{OffscreenTarget::kColorFormat};
  view::Theme theme_{view::Theme::manifold()};
  BoardOptions options_{};
  double visualTime_{0};
  bool postEnabled_{false};
  float bloomScale_{1.0f};
  PostProcess post_;
  std::optional<ImplantLayer> implant_;
  std::optional<ImplantParams> implantParams_;
  std::string postUnavailable_;
  MeshLibrary meshes_;
  std::vector<io::ObjMesh> labMeshes_;
  /// Which custom slot each piece type of the synced variant draws from (-1 for none),
  /// and the signature of the bodies that built them.
  std::vector<int> customSlot_;
  std::uint64_t bodiesSig_{0};
  /// The loaded figurines and whether the archetypes are drawn from them (M28).
  Figurines figurines_;
  bool useFigurines_{true};
  /// Rebuild the mesh library from the archetypes (figurines or primitives), the given
  /// custom bodies and the lab meshes, and upload it.
  Result<void> rebuildMeshes(const std::vector<CustomBody>& custom);
  CellId lastFrom_{kInvalidCell};
  CellId lastTo_{kInvalidCell};
  CellId checkCell_{kInvalidCell};

  VkShaderModule vert_{VK_NULL_HANDLE};
  VkShaderModule frag_{VK_NULL_HANDLE};
  VkPipelineLayout layout_{VK_NULL_HANDLE};
  VkPipeline pipeline_{VK_NULL_HANDLE};
  /// The same shaders and vertex input as `pipeline_`, with alpha blending and no depth
  /// writes - the geometry view's ghost board (M17.10). The opaque path is unchanged.
  VkPipeline surfaceBlendPipeline_{VK_NULL_HANDLE};
  /// Adjacent projections carry emission premultiplied by I(d): source ONE keeps that
  /// light exact while alpha still lets the room through (M26.7b).
  VkPipeline adjacentPipeline_{VK_NULL_HANDLE};
  /// The same two pipelines, built for the float scene attachment (ADR-0025). Null when
  /// the device cannot run post.
  VkPipeline hdrPipeline_{VK_NULL_HANDLE};
  VkPipeline hdrBlendPipeline_{VK_NULL_HANDLE};
  VkPipeline hdrAdjacentPipeline_{VK_NULL_HANDLE};

  // The lit ground the board stands on, drawn first across the whole frame.
  VkShaderModule backdropVert_{VK_NULL_HANDLE};
  VkShaderModule backdropFrag_{VK_NULL_HANDLE};
  VkPipelineLayout backdropLayout_{VK_NULL_HANDLE};
  VkPipeline backdropPipeline_{VK_NULL_HANDLE};
  VkPipeline hdrBackdropPipeline_{VK_NULL_HANDLE};

  // The defocus pass. One pipeline, one sampler, and two descriptor sets that ping-pong
  // between the target's two colour images.
  VkShaderModule blurVert_{VK_NULL_HANDLE};
  VkShaderModule blurFrag_{VK_NULL_HANDLE};
  VkPipelineLayout blurLayout_{VK_NULL_HANDLE};
  VkPipeline blurPipeline_{VK_NULL_HANDLE};
  VkDescriptorSetLayout blurSetLayout_{VK_NULL_HANDLE};
  VkDescriptorPool blurPool_{VK_NULL_HANDLE};
  VkSampler blurSampler_{VK_NULL_HANDLE};
  /// Two sets per frame in flight - one sampling the colour image, one the scratch -
  /// because a frame in flight must not have its descriptors rewritten underneath it.
  std::array<VkDescriptorSet, kFramesInFlight> blurFromColor_{};
  std::array<VkDescriptorSet, kFramesInFlight> blurFromScratch_{};
  std::array<VkImageView, kFramesInFlight> blurBoundColor_{};
  float blur_{0.0f};
  // Depth of field (M24.4c): the same ping-pong as the defocus, but reading depth too.
  VkShaderModule dofFrag_{VK_NULL_HANDLE};
  VkPipelineLayout dofLayout_{VK_NULL_HANDLE};
  VkPipeline dofPipeline_{VK_NULL_HANDLE};
  VkDescriptorSetLayout dofSetLayout_{VK_NULL_HANDLE};
  VkDescriptorPool dofPool_{VK_NULL_HANDLE};
  std::array<VkDescriptorSet, kFramesInFlight> dofFromColor_{};
  std::array<VkDescriptorSet, kFramesInFlight> dofFromScratch_{};
  std::array<VkImageView, kFramesInFlight> dofBoundColor_{};
  std::array<VkImageView, kFramesInFlight> dofBoundDepth_{};
  std::optional<DepthOfField> dof_;
  std::optional<PostWake> wake_;

  // Local lighting (M24.2), one uniform buffer per frame in flight.
  GpuLightBlock lights_{neutralLightBlock()};
  std::array<VkBuffer, kFramesInFlight> lightBuffer_{};
  std::array<VkDeviceMemory, kFramesInFlight> lightMem_{};
  // Per-cell effects share the descriptor set with local lighting.
  VkDescriptorSetLayout fxSetLayout_{VK_NULL_HANDLE};
  VkDescriptorPool fxPool_{VK_NULL_HANDLE};
  std::array<VkDescriptorSet, kFramesInFlight> fxSets_{};
  std::array<VkBuffer, kFramesInFlight> fxBuffer_{};
  std::array<VkDeviceMemory, kFramesInFlight> fxMem_{};
  std::array<std::size_t, kFramesInFlight> fxCapacity_{};  ///< in records

  VkBuffer vertexBuffer_{VK_NULL_HANDLE};
  VkDeviceMemory vertexMem_{VK_NULL_HANDLE};
  VkBuffer indexBuffer_{VK_NULL_HANDLE};
  VkDeviceMemory indexMem_{VK_NULL_HANDLE};

  /// The instance buffer is per frame in flight: frame N+1 is uploaded while frame N's
  /// draws may still be reading it.
  std::array<VkBuffer, kFramesInFlight> instanceBuffer_{};
  std::array<VkDeviceMemory, kFramesInFlight> instanceMem_{};
  std::array<std::size_t, kFramesInFlight> instanceCapacity_{};
  /// M28: each opaque and tiled-copy instance's level of detail for the frame being
  /// recorded, one byte each, kept between frames for its capacity.
  std::vector<std::uint8_t> lodKeys_;
  /// M28b: the device's level-of-detail profile, decided at `create`, and the run's pin.
  /// The default is a value `lodProfileFor` never returns, so a renderer that lost its
  /// device's answer (review round 1: the move operator dropped it) is caught by the
  /// device test on lavapipe too, where the right answer happens to be `Software`.
  LodProfile deviceLod_{LodProfile::Full};
  std::optional<LodProfile> lodPin_;

  /// And so is the geometry view's board mesh, for the same reason: it is rebuilt every
  /// frame, because the shape can be slid or turned every frame.
  std::array<VkBuffer, kFramesInFlight> surfaceVertexBuffer_{};
  std::array<VkDeviceMemory, kFramesInFlight> surfaceVertexMem_{};
  std::array<std::size_t, kFramesInFlight> surfaceVertexCapacity_{};
  std::array<VkBuffer, kFramesInFlight> surfaceIndexBuffer_{};
  std::array<VkDeviceMemory, kFramesInFlight> surfaceIndexMem_{};
  std::array<std::size_t, kFramesInFlight> surfaceIndexCapacity_{};
};

}  // namespace cb::render
