// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

#include "geometry/transform.hpp"
#include "variant/variant.hpp"
#include "view/camera.hpp"
#include "view/layout.hpp"
#include "view/move_anim.hpp"
#include "view/snapshot.hpp"
#include "view/theme.hpp"

namespace cb::view {

/// M22.1 the tiled view. A glued board's neighbours, seen through its edges, as a pure
/// function of the variant: no clock, no renderer, nothing that enters a game file. A
/// copy is a *view* of the same position, never a second game.

/// One board in the tiling.
struct AdjacentCopy {
  std::int8_t stepU{0};   ///< which neighbour: -R..+R along the first drawn axis
  std::int8_t stepV{0};   ///< ... and along the second
  std::uint8_t order{0};  ///< ring distance max(|stepU|, |stepV|); 0 is the centre
  /// Maps a copy-local coordinate (the cell's index within the copy as drawn) to the
  /// coordinate of the central-board cell it shows. Identity for the centre. It is the
  /// face transforms of the seams crossed, composed in the order crossed (file, then
  /// rank).
  Transform viaSeams;
};

/// The copies to draw for a 2-D glued variant: the central board plus every board within
/// `rings` steps through periodic faces, farthest ring first (so translucent boards blend
/// correctly), then by (stepU, stepV); the centre is last. Empty for a variant with no
/// periodic drawn face, and for any variant with other than two drawn axes. The count is
/// (2R+1)^2 on a torus and 2R+1 on a cylinder.
[[nodiscard]] std::vector<AdjacentCopy> adjacentCopies(const VariantSpec& v,
                                                       const ViewConfig& cfg, int rings);

/// M26.1 the tiled view draws exactly one ring: the eight neighbours on a torus or a
/// Klein bottle, the two on a cylinder or a Möbius band. There is no ring count to
/// choose; the copies are a projection thrown by the main board (M26.4), so more than one
/// ring is more projector than the board has. Every caller passes this.
inline constexpr int kAdjacentRings = 1;

/// Where a copy's cell is drawn: `central`'s placement (the copy-local cell) shifted by
/// the board's own extent along each stepped axis, naming the central-board cell it
/// shows.
[[nodiscard]] Placement copyPlacement(const AdjacentCopy& copy, const Placement& central,
                                      const VariantSpec& v, const ViewConfig& cfg);

/// The same, `amount` (0..1, the raw arrival number) of the way in (M26.4): every cell is
/// `adjacentReveal(amount)` of its home offset out from the main board, so the copies grow
/// out of its edges (offset 0 at the start) and never come from beyond the frame. At 1 it
/// is exactly the placement above.
[[nodiscard]] Placement copyPlacement(const AdjacentCopy& copy, const Placement& central,
                                      const VariantSpec& v, const ViewConfig& cfg,
                                      float amount);

/// The central-board cell that copy-local cell `c` shows.
[[nodiscard]] CellId sourceCell(const AdjacentCopy& copy, CellId copyLocalCell,
                                const VariantSpec& v);

// M22.2 drawing the copies. The rules both views share - the 3-D board's instances and
// the flat board's tokens - so the two cannot disagree.

/// The most copy instances one frame may draw. One ring is at most eight boards (the
/// torus and the Klein bottle) at two instances per cell, so the ring costs 16 instances
/// per board cell; the budget covers a ring of any 2-D board up to 128 cells (2048).
/// Every shipped glued board is 8x8 (1024), so none loses its ring; a larger board drops
/// the whole ring at once - with one ring, "drop whole rings, never part of one" is all
/// or nothing (M26.1).
inline constexpr std::size_t kAdjacentMaxInstances = 16 * 128;

// M26.4 the copies are a projection thrown by the main board, not more hardware. Their
// strength falls off with distance from its edge - strongest where a copy touches the
// board, weakest at the far corner of a diagonal copy - and they arrive by growing out of
// the board's edges, never in from beyond the frame.

/// M26.7b: the projector's distance scale, in cells. Every copy cell, piece and cue has
/// intensity I(d) = 1 / (1 + (d / kProjectionDistance)^2), with no far clamp.
inline constexpr float kProjectionDistance = 3.0f;
/// A gameplay cue stays findable on the far copies; its colour and precedence are still
/// exactly the main board's, only its light is floored before the reveal/aperture.
inline constexpr float kProjectionCueFloor = 0.25f;

/// The central board's outer edge in the drawn plane, in board units (one unit is one
/// cell): half a cell beyond the outermost cell centres.
struct BoardEdge {
  float minX{0.0f};
  float maxX{0.0f};
  float minY{0.0f};
  float maxY{0.0f};
};

/// The edge rectangle of a drawn board. An empty list gives a zero rectangle.
[[nodiscard]] BoardEdge boardEdge(const std::vector<Placement>& central) noexcept;

/// The distance from (x, y) to the nearest point of `edge`, in board units; 0 inside the
/// board's footprint and the perpendicular distance beyond it.
[[nodiscard]] float edgeDistance(const BoardEdge& edge, float x, float y) noexcept;

/// The projector's strength at distance `d`: 1 / (1 + (d / 3)^2), strictly decreasing
/// with Euclidean distance from the main board. `edge` remains in the signature because
/// callers measure d against it; the formula itself needs only d.
[[nodiscard]] float projectionStrength(float d, const BoardEdge& edge) noexcept;

/// The strength of a copy cell drawn at (x, y): its settled position's strength. The
/// arrival does not move the strength with the cell; the reveal scales it (a projector
/// warming up).
[[nodiscard]] float copyStrength(const BoardEdge& edge, float x, float y) noexcept;

/// How far past the board's edge the projector's light has to land before it is drawn: a
/// copy cell (or its piece, or its flat token) whose centre is still over the main board is
/// not visible at all, and it fades in over the first half cell beyond the edge. At the
/// start of the arrival every copy is exactly on the board, so this is what makes the
/// copies grow out of the board's edge instead of painting over the board itself.
inline constexpr float kProjectionEdgeFade = 0.5f;

/// The projector's aperture at a drawn position: 0 for a point inside the board's
/// footprint, rising smoothly to exactly 1 at `kProjectionEdgeFade` beyond its edge and
/// staying there. Multiplied into a copy cell's, piece's or token's alpha at the place it
/// is *drawn*, so a copy still over the board contributes nothing.
[[nodiscard]] float projectionMask(const BoardEdge& edge, float x, float y) noexcept;

/// A colour carried into the projector, unchanged (M26.7b). M26.4 lifted and clamped it,
/// saturating cream squares to the same white and hiding the falloff; the hologram shader
/// now supplies the light after the main board's exact cue colour has been resolved.
[[nodiscard]] Rgba projectedLight(const Rgba& c) noexcept;

/// A flat copy token's ink at strength `alpha`: the colour *straight* (not premultiplied),
/// with `alpha` as its only opacity. ImGui blends SRC_ALPHA, so what lands on the screen is
/// `c * alpha` - exactly I(d) once, never I(d)^2 (M26.7b review, round 1).
[[nodiscard]] Rgba projectedInk(const Rgba& c, float alpha) noexcept;

/// The one rule for where the tiled view is drawn: switched on, and not on the shape (a
/// shape is already cyclic). The front end and the interface read the same predicate.
[[nodiscard]] constexpr bool adjacentDrawn(bool showAdjacent, bool surface) noexcept {
  return showAdjacent && !surface;
}

/// The same rule once the arrival animates (M22.4): copies still leaving after the switch
/// went off are drawn too, until their reveal reaches zero.
[[nodiscard]] constexpr bool adjacentDrawn(bool showAdjacent, bool leaving,
                                           bool surface) noexcept {
  return (showAdjacent || leaving) && !surface;
}

// M22.4 the arrival. Every pose is a pure function of one number, the raw reveal
// `amount` (0..1) the front end eases toward the switch, so a capture at a fixed amount
// reproduces.

/// How much later each further ring starts, in `amount`: ring r waits 0.15 * (r - 1).
/// One ring makes it moot (M26.1), but the pure mechanism keeps it.
inline constexpr float kAdjacentStagger = 0.15f;

/// A copy's own eased reveal at `amount`: smoothstep of (amount - delay) / (1 - delay),
/// delay `kAdjacentStagger * (order - 1)`. 1 for the centre. An outer ring is never ahead
/// of the ring inside it.
[[nodiscard]] float adjacentReveal(float amount, int order) noexcept;

/// The front end's arrival state: the live reveal, whether the copies are on their way
/// out after the switch went off, and the switch as last seen.
struct AdjacentReveal {
  float formed{1.0f};
  bool leaving{false};
  bool wasOn{false};
};
/// One frame of the arrival, as the shape morph eases `geometryFormed`
/// (`advanceFormMorph`, the same `formSpeed`). Switching on from fully off starts the
/// copies at infinity (0); switching off sets `leaving` until the reveal reaches 0; a
/// reversal mid-way continues from where the reveal is; fully off holds the reveal at 0.
/// A `dt` of 0 only takes in a switch flipped since the last call.
[[nodiscard]] AdjacentReveal advanceAdjacentReveal(AdjacentReveal r, bool on, float dt,
                                                   float formSpeed) noexcept;

/// M26.2: how long the copies take to leave once the switch goes off, at the pace their
/// reveal eases (`advanceFormMorph`: one unit of reveal per `kFormMorphRate * formSpeed`
/// seconds). Half a second at the shipped speed. A stow waits this long (when the copies
/// are drawn) before the board shuts down.
[[nodiscard]] float adjacentLeaveSeconds(float formSpeed) noexcept;

/// The far plane `cam` needs so that every copy within `rings` stays inside it while the
/// tiled view is drawn: the camera's own `farZ`, or more - the farthest copy cell from the
/// eye, with room for a piece standing on it. Unchanged where the variant has no copies.
[[nodiscard]] float adjacentFarZ(const OrbitCamera& cam,
                                 const std::vector<Placement>& central,
                                 const VariantSpec& v, const ViewConfig& cfg, int rings);

/// `copies` with whole outer rings dropped until every copy but the centre fits
/// `perBoard` instances each within `maxInstances`. Order is kept.
[[nodiscard]] std::vector<AdjacentCopy> fitAdjacent(
    std::vector<AdjacentCopy> copies, std::size_t perBoard,
    std::size_t maxInstances = kAdjacentMaxInstances);

// M26.3 legal moves through the seams. A target is marked on the copy the move's route
// actually travels into, and the move is drawn as one slide across the tiled plane.

/// One highlighted cell on a copy: a target of the selected piece whose route ends there.
/// `source` is the central-board cell the copy's cell shows; the copy is named by its
/// step, so the same source on another copy is not marked.
struct CopyHighlight {
  std::int8_t stepU{0};
  std::int8_t stepV{0};
  CellId source{kInvalidCell};
  /// True for the move's target; false for an intermediate path cell (M26.7b).
  bool target{true};
};

/// Is `source` marked on the copy at (stepU, stepV)?
[[nodiscard]] bool copyHighlighted(const std::vector<CopyHighlight>& highlights,
                                   int stepU, int stepV, CellId source) noexcept;

/// The copy-local cell of `copy` that shows central-board cell `central`, or
/// kInvalidCell when that central cell is not to be found on this copy. The inverse of
/// `sourceCell`: a copy shows every cell exactly once, in its own (possibly reflected)
/// frame.
[[nodiscard]] CellId copyLocalCell(const AdjacentCopy& copy, CellId central,
                                   const VariantSpec& v);

/// Where a move's route is drawn when the tiled view is on (M26.3). A seam is not a cut
/// on the tiled plane: the route continues into the copy the move travels into, and the
/// piece is drawn there. Pure - it walks the path the engine traced (`tracePath`) and
/// never re-derives a gluing.
struct TiledPath {
  /// The route with its portal steps folded to interior ones: on the tiled plane nothing
  /// is crossed, so there is no portal to open and no run to break.
  MovePath path;
  /// The cells the route touches (`path.from` first, then one per step), each drawn where
  /// it is in the tiled plane - the central cell's own placement, in its copy's frame.
  std::vector<Placement> route;
  /// The copy the route ends in (0, 0: it stays on the central board).
  std::int8_t stepU{0};
  std::int8_t stepV{0};
  /// Every route step, including central-board ones, with its role (M26.7b). If the
  /// route leaves the one ring, `route` is empty as before but the cues reached before
  /// that point remain: the ray does not lose the cells it already crossed.
  std::vector<CopyHighlight> cues;
  [[nodiscard]] bool onCopy() const noexcept { return stepU != 0 || stepV != 0; }
};

/// The tiled route for `path`. `route` is empty - and `path` the ordinary route - when
/// there is nothing to walk in the plane: no copies are drawn, a step leaves the drawn
/// plane, or the route leaves the one ring (then it is shown on the central board's cell
/// only, as before).
[[nodiscard]] TiledPath tiledPath(const VariantSpec& v, const ViewConfig& cfg,
                                  const std::vector<AdjacentCopy>& copies,
                                  const std::vector<Placement>& central,
                                  const MovePath& path);

/// M26.3 the last stretch of a move that lands on a copy: over this share of the move the
/// flight fades out as the copy's own piece fades in. The two are at the same place (the
/// flight ends on the copy's cell), so the hand-over is a cross-fade, never a jump.
inline constexpr float kTiledHandover = 0.12f;
/// The share of the copy's piece that is drawn at `progress` (0..1) for a move that lands
/// on a copy: 0 before the last `kTiledHandover`, rising smoothly to 1 at the end. Always
/// 0 for a move that stays on the board.
[[nodiscard]] float tiledHandover(float progress, bool landsOnCopy) noexcept;

/// One flat token on a copy: the source cell's piece, drawn at the copy's place.
struct AdjacentToken {
  Piece piece;
  Placement at;             ///< where it is drawn; `at.cell` is the source cell
  std::uint8_t order{0};    ///< the copy's ring
  float strength{0};        ///< the projector's strength at its cell (M26.4)
  float alpha{0};           ///< `reveal * strength`
};

/// The flat view's tokens on every copy but the centre, farthest ring first. `central`
/// is the central board's placements; `reveal` (0..1, already eased) scales every alpha
/// and 0 returns nothing; a piece on `skip` (the one in flight) is left out.
[[nodiscard]] std::vector<AdjacentToken> adjacentTokens(
    const PositionView& snapshot, const std::vector<AdjacentCopy>& copies,
    const std::vector<Placement>& central, const ViewConfig& cfg, float reveal,
    CellId skip = kInvalidCell);

/// The flat tokens on the way in (M26.4): as `adjacentTokens`, but at the raw arrival
/// `amount`, each copy's tokens where `copyPlacement(..., amount)` puts them, at their
/// cell's settled strength scaled by the copy's own reveal. At 1 these are the steady
/// tokens.
[[nodiscard]] std::vector<AdjacentToken> arrivingTokens(
    const PositionView& snapshot, const std::vector<AdjacentCopy>& copies,
    const std::vector<Placement>& central, const ViewConfig& cfg, float amount,
    CellId skip = kInvalidCell);

}  // namespace cb::view
