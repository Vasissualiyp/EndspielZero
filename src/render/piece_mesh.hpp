// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "assets/piece_model.hpp"
#include "variant/variant.hpp"

namespace cb::render {

struct MeshVertex {
  float pos[3];
  float normal[3];
  /// Position within the piece's own bounding box, 0 at the base and 1 at the top.
  /// The shader uses it to shade a piece from its foot upward, which is what stops a
  /// tall piece reading as a flat slab.
  float height;
  /// Multiplied into the instance's colour. White for every authored shape, where the
  /// instance is what carries the colour and one mesh is one thing. The geometry view's
  /// board is the exception it exists for: there the whole board is a single mesh with
  /// sixty-four colours in it, because the squares are patches of one surface rather
  /// than sixty-four copies of a slab.
  float color[4]{1.0f, 1.0f, 1.0f, 1.0f};
  /// Cell-local panel UV; tag 0 uses the ordinary slab's coordinates, +1 is a
  /// sampled surface face, -1 is a sidewall. Independent of slide/world position.
  float panelCoord[3]{};
  /// Cell display signal: stable seed, explicit response gain, effect weight (negative
  /// when the cell carries a gameplay cue), heat (own channel, M23.9 D). Sampled LED
  /// faces supply this here; ordinary slabs use their instance instead.
  float panelSignal[4]{};
  /// Living colour change: the colour this cell is leaving (rgb) and seconds since it
  /// changed (negative = settled, no transition). Written by `PanelResponse`.
  float panelPrev[4]{0.0f, 0.0f, 0.0f, -1.0f};
};

static_assert(sizeof(MeshVertex) == 88);

/// A range inside the shared vertex and index buffers.
struct MeshRange {
  std::uint32_t firstIndex{0};
  std::uint32_t indexCount{0};
  std::int32_t vertexOffset{0};
};

/// How the shape view's icon-faced cylinder pieces are built (M17.25).
///
/// A `PieceIcon`'s outlines are in a 100x100, y-down box; the puck recentres them on the
/// icon's own centroid and scales by this much into the mesh's local units. The icon's
/// widest base (about 50 units) then lands near a sculptural piece's foot (about 0.34),
/// so the same `fit` scale sizes the two the same way. The extruded half-thickness is in
/// the same local units. Public so the property test can state the exact map rather than
/// a loose "up to scale".
inline constexpr float kCylinderIconScale = 0.0135f;
inline constexpr float kCylinderHalfThick = 0.11f;

/// The token disc the icon decal sits on (M17.26). A true circular puck - round caps and
/// a round wall - sized so its radius is the old icon puck's own footprint, so the icon
/// shrinks into it rather than the token growing around it. Its half-thickness is a hair
/// less than the icon's so the decal's caps sit just proud of the disc instead of
/// z-fighting it at the same plane.
inline constexpr float kCylinderDiscHalfThick = 0.10f;

/// The flat view draws its glyph at 0.82 of the token circle's radius; the icon decal is
/// `kCylinderIconScale` shrunk by exactly that, so the shape view's disc-plus-figure is
/// the flat view's circle-plus-figure carried into a solid.
inline constexpr float kCylinderDecalRatio = 0.82f;
inline constexpr float kCylinderDecalScale = kCylinderIconScale * kCylinderDecalRatio;

/// The radius of the shared foot every sculptural piece stands on, in the mesh's own
/// local units - the widest part of the piece, and so the radius that bounds its
/// silhouette. `addFoot` builds to it, and the shape view's pick uses it to size the
/// volume a click may land on (M17.27). One number read in both places, so retuning the
/// pieces cannot leave the picker behind.
inline constexpr float kPieceFootRadius = 0.34f;

/// The shapes a piece can be given.
///
/// Pieces cannot ship as model files: a variant may declare a piece nobody anticipated,
/// and a Workshop author certainly will. So each piece is assembled at load from
/// primitives - a base, a shaft, a crown - against an archetype the variant names. A
/// user-defined piece gets a body without anyone authoring a mesh.
enum class Archetype : std::uint8_t {
  Cell,      ///< the board cell itself, a flat slab
  Dome,      ///< pawn
  Tower,     ///< rook
  Wedge,     ///< knight
  Spire,     ///< bishop
  Crown,     ///< queen
  Monolith,  ///< king, or anything royal
  Horn,      ///< unicorn and other pieces that only exist above two dimensions
  Portal,    ///< the opening a wrapped move passes through: a cube, so it can stand
             ///< on whichever axis the seam it belongs to actually faces
  Arrow,     ///< the flat triangular head on a timeline's rail: a direction, in the board
  Fillet,    ///< a quarter disc: the rounded corner where a connector bends into a rail
  Disc,      ///< a soft radial decal: the contact shadow under a piece (M18.2). Its
             ///< falloff is baked into its vertices, so no other shape is one
  Chevron,   ///< backward pawn (M26.7a): an inverted pawn - a slim stem flaring
             ///< into a wide flat cup - so it reads apart from a pawn
  Count
};

/// A variant's own pieces can bring bodies of their own, and each takes one of these
/// extra shape slots after the archetypes. A shape index at or above `Archetype::Count`
/// is therefore a custom body; a variant with more custom pieces than slots draws the
/// rest from their archetype, which is the fallback that keeps a variant playable.
inline constexpr std::size_t kCustomShapes = 12;
inline constexpr std::size_t kShapeSlots =
    static_cast<std::size_t>(Archetype::Count) + kCustomShapes;
[[nodiscard]] constexpr Archetype customShape(std::size_t slot) noexcept {
  return static_cast<Archetype>(static_cast<std::size_t>(Archetype::Count) + slot);
}

/// Resolve a name from a variant file. An unknown name is not an error - it falls back
/// to Tower, because a variant must never be unplayable for want of a model.
Archetype archetypeFromName(std::string_view name);
std::string_view archetypeName(Archetype a);

/// Pick a shape for a piece that did not declare one.
///
/// Royal pieces get the monolith. Otherwise the choice follows the piece's *movement*:
/// how many axes its atoms need and how far they reach. That is already the engine's
/// best evidence about what a piece is, so a variant that says nothing still gets an
/// army that reads at a glance rather than seven identical blocks.
Archetype archetypeFor(const PieceTypeDef& piece);

/// A piece body built from an authored model: the profile swept about the axis, plus the
/// elements the symmetry places. Local units as the archetypes use them - the foot's
/// radius a third of a cell, z up, the model's permille divided by a thousand and then
/// by `PieceModel::scale` (M28) - and the same `MeshVertex` the shared buffers take, with
/// indices relative to the first vertex. Deterministic: one model, one mesh.
///
/// M28: a `smooth` model is shaded with one normal per vertex wherever its faces meet at
/// less than `kFigurineCreaseDegrees`, and with a hard edge where they meet at more; the
/// sweep's vertices are shared round the axis, so its 0/360 seam has no shading step. The
/// sweep is smooth *round the axis* at any segment count - its facets approximate a
/// circle, so two faces of one profile segment never crease, and the crease test for two
/// lathe faces compares their normals in the profile plane (radius, height) only. Without
/// that, the 12- and 8-segment levels of detail creased on one side of a vertex and not
/// the other and the pawn stems showed vertical streaks (review round 1). An element with
/// `round` is lofted through `2 * kRoundSlices` cross-sections toward its faces instead
/// of extruded flat.
struct ModelMesh {
  std::vector<MeshVertex> vertices;
  std::vector<std::uint16_t> indices;
  /// The highest point of the body, in local units.
  float height{0.0f};
};
/// `lod` 0 is the model as authored; 1..`kPieceLods - 1` are `lodModel` reductions of it.
ModelMesh assembleModel(const assets::PieceModel& model, int lod = 0);

/// Faces meeting at less than this share a normal (a turned bead), at more they keep a
/// crease (a collar's step). 45 degrees: the generator samples no profile curve coarser
/// than 25 degrees, while a step is 90. The sweep's own facet angle (360 / segments) is
/// not part of the test - see `assembleModel`.
inline constexpr float kFigurineCreaseDegrees = 45.0f;
/// Cross-sections per side of a rounded element, spaced as a quarter circle's latitudes.
inline constexpr int kRoundSlices = 6;

/// Levels of detail (M28). A figurine is a few thousand triangles, and on a software
/// rasteriser thirty-two of them cost six times the old primitives, so a piece is drawn
/// at a detail its size on screen can use: level 0 as authored (a close-up), then the
/// sweep halved to 24, 12 and 8 segments (never raised: a body authored square or
/// hexagonal is faceted on purpose and stays so), the rounded elements' slices halved,
/// and the profile and outlines thinned by dropping any point within
/// `kLodChordTolerance` permille of the chord between its neighbours - never the foot,
/// the top or an axis point, so the footprint and the height stay the contract they are.
/// The level is chosen per instance from its projected height in pixels: `lodFor`.
inline constexpr int kPieceLods = 4;
/// M28b: the thresholds depend on what draws the frame. A software rasteriser (lavapipe,
/// where M28 measured) pays close to linearly per triangle, so it keeps M28's thresholds
/// (`Software`): level 0 from 150 px, 1 from 60, 2 from 28, else 3. On a GPU the whole
/// army at level 0 is within the frame's noise (measured on an RTX 3090, see the M28b
/// Status), so `Gpu` draws the full model down to a piece a few dozen pixels tall and
/// reduces only what is too small to show the difference. `Full` is every piece as
/// authored, the A/B for a measurement. `lodProfileFor` picks by device type.
enum class LodProfile : std::uint8_t { Software, Gpu, Full };
inline constexpr float kLodPixels[kPieceLods - 1] = {150.0f, 60.0f, 28.0f};
inline constexpr float kLodPixelsGpu[kPieceLods - 1] = {24.0f, 12.0f, 6.0f};
inline constexpr float kLodChordTolerance[kPieceLods] = {0.0f, 4.0f, 12.0f, 24.0f};
/// The sweep count the levels reduce toward, and the authored count from which reducing
/// is worth a mesh (`lodsPayFor`).
inline constexpr int kLodMinSegments = 8;
inline constexpr int kLodWorthSegments = 24;
[[nodiscard]] int lodFor(float pixelHeight,
                         LodProfile profile = LodProfile::Software) noexcept;
/// The profile's name as the console and `--lod` spell it (`software`, `gpu`, `full`),
/// and back; `auto` and anything else is no profile (the device decides).
[[nodiscard]] std::string_view lodProfileName(LodProfile profile) noexcept;
[[nodiscard]] std::optional<LodProfile> lodProfileFromName(
    std::string_view name) noexcept;
/// The model reduced for `lod` (0 is a copy). Pure; the generator's data stays what it
/// is.
[[nodiscard]] assets::PieceModel lodModel(const assets::PieceModel& model, int lod);
/// Does a body get reduced levels at all? A smooth (M28-format) body, or one swept at
/// `kLodWorthSegments` or more, is thousands of triangles and pays for them. An
/// unsmoothed body authored below that - every pre-M28 designer or variant body, 16 or 20
/// segments - is a few hundred triangles already and is drawn as authored at every
/// distance, exactly as before M28, whether or not the figurines are on.
[[nodiscard]] bool lodsPayFor(const assets::PieceModel& model) noexcept;

/// The shipped figurines (M28): an authored body per sculptural archetype, loaded from
/// `assets/pieces` by the front end. `MeshLibrary::build` draws an archetype from its
/// figurine when one is set and from the primitive body otherwise, so a missing file is
/// the old look rather than a hole.
struct Figurines {
  std::optional<assets::PieceModel> body[static_cast<std::size_t>(Archetype::Count)];
  /// Dress the archetype of that name. False for a name that is not a sculptural
  /// archetype (the cell, the portal and the other accessories keep their meshes).
  bool set(std::string_view archetype, assets::PieceModel model);
  [[nodiscard]] const assets::PieceModel* at(Archetype a) const noexcept;
  [[nodiscard]] bool any() const noexcept;
};

/// Relative height, with a pawn at 1.0. Encodes value, so the tallest piece on the
/// board is the one that matters most even in an army you have never seen.
float heightFor(const PieceTypeDef& piece);

/// Build every archetype into one vertex and index buffer, with a range per shape.
/// A piece body to build into the library at a custom slot, with the icon its puck and
/// token take - the authored one, or the shipped one for its archetype.
struct CustomBody {
  std::size_t slot{0};
  /// The shipped shape the piece would otherwise be, whose icon a body with none of its
  /// own keeps.
  Archetype fallback{Archetype::Tower};
  assets::PieceModel body;
  std::optional<assets::IconModel> icon;
};

/// Unit lab meshes: centred boxes span +/-0.5; the Z-up cylinder has radius 0.5,
/// height 1. M32 adds the round shapes a finer machine wants: a sphere of radius 0.5, a
/// Z-up taper (a frustum: radius 0.5 at z = -0.5, `kLabTaperTop` at z = +0.5) and a torus in
/// the XY plane (outer radius 0.5, tube radius `kLabTorusTube`). All are closed solids.
/// The order is `io::LabMesh`'s: the slab batch follows `Count`.
enum class LabShape : std::uint8_t { Box, Bevel, Cylinder, Sphere, Taper, Torus, Count };
inline constexpr float kLabTaperTop = 0.36f;
inline constexpr float kLabTorusTube = 0.2f;

struct MeshLibrary {
  std::vector<MeshVertex> vertices;
  std::vector<std::uint16_t> indices;
  MeshRange ranges[kShapeSlots];
  /// VR light tiles share the Cell's original +Z face, without solid sidewalls.
  MeshRange lightCellRange;
  MeshRange labRanges[static_cast<std::size_t>(LabShape::Count)];
  std::vector<MeshRange> fileRanges;
  /// The shape view's alternate piece mesh (M17.25): each archetype's **Primitive** icon
  /// extruded into a two-sided puck, the same outline on both faces. Empty for the
  /// archetypes that are not pieces - Cell, Portal, Arrow, Fillet and Disc. Lives in the
  /// same vertex and index buffers as `ranges`, so the draw loop binds one buffer either
  /// way and only the range changes.
  MeshRange cylinderRanges[kShapeSlots];
  /// The shape view's token discs (M17.26): a plain white circular puck under each icon
  /// decal, one per archetype, in the same buffers. The disc's colour is the *instance's*
  /// - read live off `theme_.pieceToken` every build - never baked here, exactly like the
  /// icon mesh. Empty for the archetypes that are not pieces.
  MeshRange discRanges[kShapeSlots];
  /// M28: the reduced bodies, `lodRanges[lod - 1][shape]`, for every shape drawn from a
  /// `PieceModel` (a figurine or a variant's own body); a primitive archetype has
  /// `hasLods` false and `lodRange` answers its one mesh. `heights` is each shape's mesh
  /// height in local units (1 where unknown), for the projected-size estimate.
  MeshRange lodRanges[kPieceLods - 1][kShapeSlots];
  bool hasLods[kShapeSlots]{};
  float heights[kShapeSlots]{};
  [[nodiscard]] const MeshRange& lodRange(std::size_t shape, int lod) const noexcept {
    if (lod <= 0 || lod >= kPieceLods || !hasLods[shape]) return ranges[shape];
    return lodRanges[lod - 1][shape];
  }

  static MeshLibrary build(const std::vector<CustomBody>& custom = {},
                           const Figurines* figurines = nullptr);
};

}  // namespace cb::render
