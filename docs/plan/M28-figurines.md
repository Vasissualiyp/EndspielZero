# M28 — Figurines worth looking at

Status: **planned 2026-12-03.** The user (2026-12-02/03): "I then want Fable to generate better
figurines using built-in in-game tools (I mean it should programmatically create the 3D models
that can be readable via the game engine, and then it should check how those look like and make
sure that they look pretty enough, not too few polygons, and none of the missing stripes of no
mesh like we have in the current iteration)". Implementer: Claude Fable; reviewed by Opus. Runs
after M27, in the main tree.

Read first: `AGENTS.md`; `src/render/piece_mesh.{hpp,cpp}` (archetypes, `revolve`, `prism`,
`ModelBuilder`, the foot, `kFootRadius`); `src/assets/piece_model.{hpp,cpp}` (`PieceModel`: a
swept `profile`, `segments`, `symmetry`, placed `elements`; `validate`); `src/io/model_toml.*`
(the TOML form); `src/render/ui_designer.cpp` (the designer's BODY tab, which edits exactly
this); `src/render/piece_icon.cpp` (the flat icons - not in scope); the piece/variant code that
chooses a body for a piece (`shapeFor`, archetype names, custom bodies); `docs/plan/M17*` (shape
view pieces) and the M24 wood material notes (pieces are drawn with the wood/varnish materials).

## What is wrong today (look at it first)

Capture the standard game in 3-D (`endspielzero_gui standard --lab 0 --width 1600 --height 900
--shot o.ppm`, both themes, and the lab) and crop the pieces at 4x:
- **Too few polygons.** The pieces are coarse, faceted blobs (a sweep of about 12-16 segments over
  a handful of profile points); pawns are egg domes, bishops are cones, rooks and kings are
  blocky crowns, the knight is an unrecognisable block.
- **Missing stripes of mesh.** Dark vertical streaks and slits run through the pawn domes, the
  bishop cones and the crowns: faces that are not there (or have the wrong winding and are
  culled), seams where the sweep does not close, elements that do not meet the body.
- Silhouettes do not read as pawn/knight/bishop/rook/queen/king at game distance.

## What to build

**Programmatically generated models, in the engine's own format, that the game loads.** Write a
generator (a script or small tool under `tools/`, committed, deterministic - the same input gives
byte-identical output) that emits **`PieceModel` data in the TOML form `model_toml` reads** for
the six orthodox pieces (pawn, knight, bishop, rook, queen, king) and for the other archetypes
the engine falls back on (the monolith/Tower and the rest of the `Archetype` set, and the
"backward pawn" of M26.7a, which reads as a pawn that turns the other way - record the
mark you give it). The files must load through the existing loader and open, edit and save in
the piece designer's BODY tab without change (round-trip test). Variants that bring their own
body keep working; an unknown piece still falls back to an archetype (a variant must never be
unplayable for want of a model). If the format cannot express a good piece (the knight's head is
the usual problem: an `Element` is an outline extruded at constant thickness), **extend it** in
a backward-compatible way (for example tapered/lofted elements - a stack of cross-sections
blended along a path, per-element scale along the extrusion, an optional smoothing flag) with a
loader that still reads every existing file; record the extension and why. Pieces stay
procedural data: no imported meshes, no external assets.

**How they must look:**
- **Enough polygons, smooth.** Lathed bodies sampled finely along curves (a profile made of
  beads, fillets, collars, a flared base, as a turned chess piece really is), **at least 48
  angular segments** (record your choice), smooth normals on curved surfaces with crisp edges
  only where the form has one (the lathe's 0°/360° seam must not show: no shading seam, no
  gap). Triangle budget per piece recorded: pawn >= 800 and <= 4,000; knight, bishop, rook >= 1,500
  and <= 8,000; queen and king >= 2,000 and <= 10,000 triangles (and say how you measured them).
- **Watertight, no stripes.** Every piece mesh is a **closed, manifold, consistently wound**
  surface: after welding coincident vertices, every edge is shared by exactly two triangles, no
  zero-area triangle, normals point outward, element meshes are closed and **fused with the body
  (no gap, no floating part, no coplanar z-fighting)**. This is a test over every orthodox
  piece, every archetype, every shipped variant's pieces (`tests/render/`), at every level of
  detail the renderer uses.
- **Readable.** Each of the six reads at game distance and in the 64 px tray/graveyard sizes: a
  real pawn (ball head, collar, stem, base), a **horse-head knight in profile** (muzzle, ears,
  mane, neck), a bishop with a mitre and its slit, a rook with a battlemented crown, a queen with
  a coronet (points and balls), a king with a cross. A test on rendered silhouettes: the six
  silhouettes differ pairwise by more than a threshold in a normalised top-lit render.
- **Same footprint.** The foot radius, height range and anchor stay what the picker, the move
  animations, the shape view, hover cues and the adjacent copies expect (`kFootRadius` is the
  contract), unless you change it everywhere it is read and say so. Colour, wood and varnish
  materials, highlights, ghost/hologram rendering and the manifold theme all still apply; ADJ
  copies, VR and the rack stand-ins draw the same meshes.
- **Performance.** A full standard game, hyper4, T6 and the lab (M24.8 method; ADJ on with 8
  copies; Möbius/Klein 8x14 boards with 32 pieces per side) stay within 5% of the old frame
  time (lavapipe, dev build), or less polygons for far/small pieces by an LOD you add and test.
  Record the numbers.

## How to work (the point of this slice is that you LOOK)

1. Build the generator and the test harness, **render the pieces with the game's own capture
   tool**, and look at the contact sheets: each piece in front, side, back, top and oblique
   views at 4x, then the full board in the console (wood) and manifold themes, lab on and off,
   white and black, and a hovered/selected piece.
2. **Judge honestly whether they are pretty enough and complete.** Hunt for stripes, gaps,
   seams, facets, flat-shaded patches, parts that do not touch the body, proportions that look
   wrong. Fix the generator (or the format) and re-render. **Iterate until you would be
   proud to put the sheet on the Steam page**; record each iteration in the Status ("v1 sheet showed
   X, changed Y"), at least three, and keep the final before/after sheets.
3. Sheets in `out/m28/`, **bright, at least 1600 px wide per sheet, crops at 4x**: before
   (the current pieces) and after for every piece, plus in-game views.

## Rules

Test first (the watertight, silhouette, round-trip, budget and footprint tests); gates
`precommit: OK`, `[render]`, `[app]`, `[view]`, `ctest -L gui` serially; lab-off captures of
everything that does not draw pieces byte-identical, and the others listed. Status entry under
**M28 in this file**; list this file and every generated model file and the generator in `.files`.

Commit: `render: figurines worth looking at - generated piece models, smooth and watertight (M28)`.

## Status

Planned 2026-12-03; nothing built.

### 2026-12-03 — built (Claude Fable, branch `m28-figurines`)

**What was built.**
- **The generator** `tools/figurines.py` (standard library, deterministic, `--check` reports
  stale files) writes `assets/pieces/{dome,wedge,spire,tower,crown,monolith,horn,chevron}.toml`:
  one `PieceModel` per sculptural archetype in exactly the `[piece.body]` form
  `io::bodyFromToml` reads, plus a `name`. Pieces are authored in local units (cell = 1,
  foot 0.34, the archetype heights 0.62 pawn … 1.18 king) and written as integer permille of
  a box whose height is the piece's height (`scale`). Profiles are walked anticlockwise from
  the foot's centre; beads, coves, fillets and balls are sampled as short runs.
- **Format extension (backward compatible, every old file reads unchanged):**
  `PieceModel::scale` (the box in thousandths of a cell, 250..4000, default 1000 = the old
  meaning), `PieceModel::smooth` (crease-aware smooth shading, default off = the old flat
  look) and `Element::round` (0..1000: the extrusion is lofted through cross-sections scaled
  about the outline's centroid by `1 − round/1000·(1 − √(1 − t²))`, so 0 is the old prism and
  1000 turns a circle into a ball). Written only when they differ from the defaults, so a
  pre-M28 body serialises byte for byte as before. Why: a knight's head needs a carved,
  rounded slab, a bishop's slit needs a lens with a notch, a coronet needs balls - none of
  which a constant-thickness prism can state.
- **Assembly** (`render::assembleModel`): `prism` lofts rounded elements through
  `2·kRoundSlices` (= 12) cross-sections placed at the latitudes of a quarter circle, each wall
  quad with its geometric normal; `smoothShade` welds coincident vertices (which closes the
  lathe's 0/360 seam and every ring), computes per-face normals from the winding the builder
  decided, and gives every corner the angle-weighted mean of the incident faces within
  `kFigurineCreaseDegrees` = 45°, re-indexing to one vertex per (position, normal). Beads
  shade as curves; collars keep their steps; no seam.
- **Loading and drawing:** `io::loadFigurines(dir)` / `parseFigurine` (new module
  `src/io/figurines.*`); `render::Figurines` and `MeshLibrary::build(custom, figurines)` draw
  an archetype from its figurine when one is set and from the primitive body otherwise;
  `BoardRenderer::setFigurines` / `setFigurinesEnabled`; `main.cpp` loads
  `assets/pieces` beside the lab at start-up (a missing directory is the old look, a broken
  file is reported and skipped - a capture never fails for a cosmetic asset). Installed to
  `share/endspielzero/assets/pieces`. Variants with their own `[piece.body]` keep their
  custom slots; an unknown shape name still falls back to Tower.
- **Debug access (rule 9):** setting `figurines` (saved as `figurines`, default on),
  console `figurines [on|off]`, CLI `--figurines 0|1`; and `--board-eye x,y,z`
  `--board-aim x,y,z`, a capture camera in board cells (a1 at the origin, one cell per unit -
  `view::layout` does not centre the board, which the first probe sheet found the hard way),
  applied after the board is framed. The designer's BODY tab gained a `rounded` slider per
  element and a `smooth shading` checkbox plus `box height` slider in step 2, so a figurine
  opens, edits and saves without losing a field.
- **Sheets:** `tools/figurine_sheet.py` shoots the `figurines` fixture
  (`tests/data/variants/figurines.toml`, the eight archetypes two cells apart on two
  diagonals of a 16×16 board) from the player's side, the side the knight faces, the back,
  above and an oblique angle, 800×800 shots cropped to 440×540 with the distance scaled to
  the piece's height (about six times a piece's size in a 1600×900 game frame), tiled per
  colour and theme (2220 px wide).

**Segments and budgets.** 48 angular segments on every lathe (7.5° per facet; the
generator samples no curve coarser than 25°, the crease is 45°). Triangles are
`ModelMesh::indices.size() / 3` of the assembled mesh (`tests/render/test_figurines.cpp`
pins the ranges; the hidden `[figcount]` test prints them): pawn 3 360 (budget 800–4 000),
knight 3 294, bishop 3 622, rook 3 504 (1 500–8 000 each), queen 8 288, king 4 712
(2 000–10 000), unicorn 4 296, backward pawn 3 840; 1 970–5 474 vertices each after the
smooth pass's weld. The old primitives were 120–212 triangles at 14 segments.

**The backward pawn's mark.** The chevron keeps the pawn's base, bead, stem and collar and
hollows the head into an upturned bowl where the pawn has a ball: a pawn turned the other
way. The silhouette test pins it between 6 % and 50 % different from the pawn.

**Tests** (all test-first; `[figurines]` tag): `tests/unit/io/test_figurines.cpp` (the eight
files load, are smooth, 48-segment, validated, fill their box, and round-trip through
`bodyToToml`/`bodyFromToml` unchanged; a missing directory is empty, a broken or
non-validating file an error); `tests/unit/io/test_model_toml.cpp` (the figurine keys read
with the old meaning when absent and are not written by default); `tests/unit/assets/
test_piece_model.cpp` (bounds of `scale` and `round`); `tests/unit/app/test_debug_console.cpp`
(the `figurines` toggle); `tests/render/test_figurines.cpp`: every shipped figurine, every
archetype model (plain and smoothed) and every body a shipped variant brings is a closed,
consistently wound, outward-facing manifold with no zero-area triangle after welding
(each directed edge has exactly one partner; each shell's signed volume is positive; every
corner normal agrees with its face); the figurines keep the foot radius (0.34, the picker's
contract), the archetype height and the triangle budget; every element shell crosses the
body or another element (fused), has a vertex outside everything else (visible) and shares
no coplanar overlapping triangle with another shell (no z-fighting); a lathe-only
figurine's normals have no tangential component (no seam); the six orthodox front
silhouettes differ pairwise by more than 15 % (XOR over union on a 96² normalised raster);
the mesh library draws an archetype from its figurine and keeps the accessories vertex for
vertex; a circle outline at `round = 1000` is a sphere to 4 ‰. `ctest gui-figurines`
(`tests/check_figurines.cmake`) renders the fixture in both themes with and without the
figurines under the validation layers, requires the two to differ, and requires the lab-off
main menu to be byte-identical with `--figurines 0` and `1`.

**Iterations (sheets in `out/m28/`).**
- *v1* (`out/m28/v1/sheet-white-console.png`, after the first probe): the pieces were
  already smooth, closed and seam-free, but the sheet tool's fixed 440² crop cut the king's
  cross and the queen's crown off, the knight's head was a thin slab face-on and its eyes
  bulged like knobs. Changed: the crop is 440×540 and the camera distance scales with the
  piece's height; the head went from 0.20 to 0.24 thick and the eyes from r 0.020 to 0.014,
  set on the cheek instead of proud of it. (The very first probe, with the previous run's
  `orbit/pan/zoom` script approach, framed nothing: `frameBoard` re-frames after the script,
  which is why `--board-eye/--board-aim` exist and apply after framing.)
- *v2* (`out/m28/after/sheet-*` before v3): every piece whole; the bishop's slit read as a
  hairline crack (0.02 wide) and the knight face-on was still a lozenge. Changed: slit 0.03
  wide with a longer diagonal; head 0.26 thick at `round` 500.
- *v3* (`out/m28/v3check/`, then the final `out/m28/after/sheet-*`): the slit is a slit, the
  head rounder; nothing left that I would hide on the Steam page. A hairline I looked for
  and did not find: no dark streak, no open seam, no facet band, no floating part, in either
  theme or colour. The manifold pieces show horizontal banding - that is the hologram
  material's own raster, identical on the old primitives.
- *v4 (LOD)*: the first frame-time run (the table above) forced the level-of-detail
  work; the in-game captures (`out/m28/after/game-*.png`, 4x crops `game-console-*-4x.png`)
  were re-shot with it and compared against the full-detail crops: at game distance the
  levels 2 and 3 are indistinguishable from level 0 at 1600×900.
- *Horn fin fix* found by the fused test, not by eye: a fin's root vertex coincided exactly
  with a body vertex at (0.10, 0, 0.56), welding the fins into the body as one shell;
  the fin now roots at radius 0.09.

**Level of detail** (`kPieceLods` = 4, `render::lodModel` / `lodFor`, `MeshLibrary::lodRanges`,
the partition in `BoardRenderer::record`). Without one, thirty-two full figurines cost six
times the old frame on lavapipe (standard 25 → 155 ms) and the tiled torus eighteen times
(88 → 1 550 ms): a software rasteriser pays per triangle, and 48-segment sweeps of
37-point profiles are 130 000 triangles a board. So every shape drawn from a `PieceModel`
(a figurine or a variant's own body) is built at four levels - the sweep at 48, 24, 12 and 8
segments, the rounded elements' slices 6, 3, 1, 1 per side, and the profile and outlines
thinned by dropping any point within 0, 4, 12 or 24 permille of the chord between its
neighbours (never the lowest, the highest or an axis point, so the foot radius, the height
and the closure are untouched) - and each instance picks its level from its projected
height: level 0 at 150 px and above, 1 from 60, 2 from 28, else 3. The partition happens
in `record`, per batch, coarsest first (which keeps the blended copies' far-first order), so
a batch is at most four draws; the icon pucks of the shape view keep their single level.
Triangles per level (`[figcount]`): pawn 3 360 / 1 248 / 432 / 208; knight 3 294 / 1 348 /
450 / 246; bishop 3 622 / 1 342 / 408 / 212; rook 3 504 / 1 584 / 456 / 264; queen 8 288 /
2 912 / 784 / 416; king 4 712 / 1 592 / 448 / 248; unicorn 4 296 / 1 776 / 462 / 206;
backward pawn 3 840 / 1 584 / 552 / 256 - the coarsest level is within a factor of two of
the old primitives (120–212). In a 1280×720 game a piece stands 30–65 px tall, so the army
is drawn at levels 2 and 3 and the full model appears when the camera comes in close
(the close-up flags, the shape view's chase camera, a 4K window). Every level passes the
watertight, foot, height and silhouette tests.

**Performance** (lavapipe, dev build, 1280×720, `--bench-frame 30`, three warmed runs,
ms/frame; `--figurines 0` is the old primitives, `1` the figurines with the LOD;
`out/m28/perf.txt` holds the pre-LOD numbers, `out/m28/perf-lod.txt` these).

| Case | old primitives | figurines, no LOD | figurines with LOD | ratio with LOD |
|---|---|---|---|---|
| standard, lab off | 24.6 / 27.3 / 25.4 | 164 / 154 / 152 | 31.4 / 33.3 / 30.5 | 1.24 |
| hyper4, lab off | 24.2 / 27.5 / 25.4 | 152 / 145 / 147 | 28.7 / 31.6 / 28.9 | 1.16 |
| t6, lab off | 186 / 183 / 175 | 250 / 248 / 255 | 175 / 173 / 170 | 0.95 |
| klein 8×14 (32 a side), lab off | 26.8 / 27.4 / 27.2 | 288 / 289 / 283 | 32.6 / 32.4 / 31.6 | 1.19 |
| torus, ADJ on (8 copies) | 72.7 / 75.5 / 78.9 | 1 533 / 1 551 / 1 600 | 88.8 / 92.0 / 86.9 | 1.18 |
| lab game, standard (M24.8 method) | 80.7 / 85.0 / 80.1 | 269 / 259 / 263 | 82.6 / 81.1 / 80.3 | 0.99 |
| lab game, hyper4 | 76.5 / 70.1 / 75.9 | 81.0 / 77.1 / 75.8 | 71.2 / 80.7 / 73.3 | 1.01 |

The lab games and t6 are within noise of the old frame; the flat 2-D games are 16–24 %
slower, **not within the 5 % the spec asked for**. The reason is structural: the old
primitives were 120–212 triangles and lavapipe's cost here is close to linear in
triangles (measured at 48/24/12/8 segments of the full profiles: 155 / 95–125 / 74 / 66 ms),
so any body visibly richer than the primitives costs more than 5 % of a 25 ms frame on
this rasteriser; a coarser level 3 (the primitives' own count) would make the game-distance
pieces no better than the ones this slice replaces. The choice made is the cheapest level
that still shows a bead and a collar at 40 px; on a GPU the whole army at level 0 is a
rounding error. Recorded, not hidden.

**Deviations.**
- The bishop's mitre is lens-shaped (pointed front and back, round in plan, `round` 1000)
  rather than turned: a turned mitre cannot carry a slit without a boolean cut the format
  does not have, and the lens is what the hat is anyway. From the player's side it is the
  classic pointed bishop with its diagonal slit.
- The knight's head is one profile outline (so one ear in silhouette) with two small eye
  balls; no mane strands beyond the zigzag of the profile.
- `tools/figurine_sheet.py` labels tiles with DejaVu Sans via ImageMagick; the sheets are
  not part of any test.
- `assets::archetypeModel` (the designer's START FROM bodies) is unchanged: the assets layer
  has no file access, and the shipped figurines are loaded by the front end instead.
- The `src/render/piece_mesh` module is not header-only; no header-inlining deviation arose.

### 2026-12-04 — finished (Claude Fable, branch `m28-figurines`)

The 2026-12-03 run was stopped twice by a usage limit after its gates had passed but
before the commit message was written. This run resumed from the uncommitted tree:
reviewed the diff, re-read every sheet in `out/m28/` (the four `after` sheets, the two
before/after 4x crops, the in-game console, manifold, lab, selected and close-up views, and
the v1 and v3 iteration sheets) and found nothing to change - no seam, no stripe, no facet
band, no floating part; the knight, bishop, rook, queen and king read in all five views and
at game distance. `tools/figurines.py --check` reports the eight files current. The gates
were re-run on the final tree (see the run's final message for the counts). Nothing in the
code, the generator or the models changed on 2026-12-04; this entry and the commit message
are the only additions.

### 2026-12-04 — review fixes (round 1; Claude Fable, branch `m28-figurines`)

The reviewer's six points (`m28.r1.review.md`), in their order. The generator and the
eight model files are untouched; the level-0 meshes are the same triangles and vertices
as before (pawn 3 360 / 1 970, queen 8 288 / 5 474, every count in the table above holds).

1. **Facet streaks at the game's levels of detail - fixed.** Right: `smoothShade` decided
   every crease with the fixed 45° in 3-D, which at 12 and 8 segments let a facet plus a
   profile bend cross the threshold on one side of a vertex and not the other, so the
   averaged normals leaned (tangential part up to 0.38 at level 3 - flat facets). The fix
   is the reviewer's second alternative: a lathe is smooth *round its axis* at any segment
   count. `assembleModel` tells `smoothShade` how many of the first faces came from the
   sweep; two of those meeting at a ring vertex are compared in the profile plane
   (signed radial, height), so the sweep's own turn never counts as a crease and the
   faces averaged round a vertex are the same set on both sides of it. The 45° crease
   still applies along the profile (a collar keeps its step), in 3-D to every element and
   to any lathe/element pair, and at a vertex *on* the axis (a cone's apex, a cap's
   centre: no azimuth to be one-sided about; the archetype horn's spike needs this, or
   its apex normal goes axial and 66° off every face). Tests: the no-seam test now runs
   at every level 0..3 for `dome` and `chevron` (it failed at 2 and 3 before: 728
   assertions), and a new case sweeps a stepped profile at 6, 8, 12 and 48 segments and
   requires no tangential part anywhere and a kept crease at the step. Re-shot: see
   "Captures" below.
2. **`lodModel` raised low segment counts; every custom body got levels - fixed.** Right
   on both. `out.segments` is now `min(segments, max(8, segments >> lod))`, so a square or
   hexagonal body stays what it was authored (new test over 3, 4, 6, 8, 16 and 48). And
   `render::lodsPayFor(model)` (smooth, or 24 segments and more; `kLodWorthSegments`)
   gates `appendLods`: an unsmoothed body under that - every pre-M28 designer or variant
   body, the archetype models' 20 segments included - keeps its one authored mesh and
   `hasLods` false, so it is drawn exactly as before this slice at every distance, with
   `--figurines 0` or 1 (new test: a 4-segment and a 20-segment unsmoothed custom body
   give the one mesh at every level the library hands out, a 24-segment one gets levels;
   the library test's custom body is now a smooth one, since the archetype crown no
   longer qualifies).
3. **The knight - not changed here.** The review itself places it in M28b §2 ("the
   place to fix it"), and the two ears, mane strands and nostril are a redesign of the
   generator's head, not a fix of this slice; it stays a recorded deviation above and is
   M28b's first item. The review's request that M28b confirm it at game distance, not
   only at 4x, is noted for that slice.
4. **Lab-off identity evidence - recorded.** See "Captures" below for the files
   compared and the result; the gui test is unchanged (a baseline from an older binary
   cannot live in a test, and the settings screen draws pieces, so its only in-test
   contract would be "differs with figurines on", which says nothing about identity).
5. **Sheet gaps.** The `v3check` sheet was 1 332 px (three views); re-rendered with all
   five views at 2 220 px. A 64 px sheet did not exist: the trays and graveyard draw the
   *flat icons* (`drawIconTable` in `ui.cpp`), not the figurines, so the spec's "64 px
   tray/graveyard sizes" reaches the figurines only as a piece 64 px tall on the board;
   `tools/figurine_sheet.py --distance 6.25 --zoom 4` now shoots that (the pieces at the
   level `lodFor(64)` = 1 picks, crops blown up 4x), sheets in `out/m28/small/`, and a
   new test rasterises the six at that level on a 64² grid and requires the pairwise
   silhouettes to differ by more than 15 % still. The v2 sheet was overwritten and cannot
   be restored (its state - the 0.02 slit, the 0.24 head - is not in any commit); the
   written record above is what remains. The `.files` list is a handoff artefact outside
   the repo by design.
6. **Performance housekeeping - done.** `BoardRenderer::record` no longer copies
   `set.instances`/`set.adjacent` or sorts with a projecting comparator: each instance's
   level is computed once into a byte (`lodKeys_`, kept for its capacity) and each batch
   is laid out coarsest-first by a counting sort straight into the mapped instance
   buffer, in the set's own order within a level - the same layout the stable sort gave,
   so no capture changes. The 5 % target stays missed and recorded; M28b §1 measures it on
   a GPU.

**Captures (this run, lavapipe).**
- *Lab-off identity.* The 2026-12-03 16:44 captures in `out/m28/before/noPieces/`
  (made by the pre-M28 binary at 1920×1080, `standard --lab 0`) against the fixed binary:
  `--screen menu`, `--screen welcome`, `--screen quit`, `--flat` and `--theme manifold
  --screen menu` are **byte-identical**; `--screen settings` and `--screen info` draw the
  3-D board behind the panel and differ by 2 019 px with the figurines on, and are
  byte-identical with `--figurines 0`. The `--figurines 0` game captures
  (`out/m28/before/game-*.png`, nine files) re-shot by the fixed binary are byte-identical
  to the ones the M28 commit's binary made, so the `record` rewrite changes no layout;
  `ctest gui-figurines`' two `--figurines 0` fixture frames and both menu frames are
  byte-identical too, and only its two figurines-on frames changed (the far pieces at
  levels 1–3).
- *The streaks.* `out/m28/after/game-console.png` and the 4x crops re-shot; the change is
  on every pawn and back-rank piece and nowhere else (`magick compare`). At 10x
  (`out/m28/after/fix1-pawn-10x-old-new.png`, `fix1-king-10x-old-new.png`, old left, new
  right) the old king's shaft carries two dark vertical bands and the old pawn's stem a
  dark notch; the new ones shade as one smooth gradient. The level-0 close-ups
  (`out/m28/after/sheet-*`, re-rendered, 2 220 px) are unchanged to the eye - smooth,
  seam-free, nothing floating; the manifold banding is the hologram raster as before.
- *64 px.* `out/m28/small/sheet-{white,black}-console.png` (2 220 px, 4x crops of the
  pieces at about 64 px): pawn (ball, collar), knight (bent head), bishop (pointed
  mitre), rook (battlements), queen (coronet), king (cross), unicorn (spike) and the
  backward pawn's bowl tell apart in all five views; no streak at that size either.
- *v3check* re-rendered with all five views (`out/m28/v3check/sheet-white-console.png`,
  2 220 px); the pieces are the final ones, which is what v3 was.

**Gates (this run):** `precommit: OK`; `[figurines]` 26 cases; `tools/test.sh --build
render app view` 901 cases, all passed; `ctest -L gui` 65/65 serially (833 s).
