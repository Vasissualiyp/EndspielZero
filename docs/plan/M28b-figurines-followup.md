# M28b - Figurines: the points Fable left open

Status: **planned 2026-12-04.** The user: "The things that Fable has suggested to change - register them and
run them tonight ... You're free to use the GPU until 10am." These are the points Fable's own M28 Status
records as unfinished, deviating or only measured on a software rasteriser. Implementer: Claude Fable (the one
Fable agent at a time), continuing branch `m28-figurines` in the worktree `EndspielZero-var` after M28 is
committed and reviewed; reviewed by Opus. Read first: the M28 Status in `docs/plan/M28-figurines.md`
(iterations, LOD, performance table, deviations) and `AGENTS.md`. Do not read `../ChessBox_Steam/`.

## Work
1. **Real GPU numbers.** The M28 frame-time table was taken on lavapipe, where cost is linear in triangles, and
   the flat 2-D games came out 16-24 % slower (spec asked for 5 %). The desktop has an RTX 3090 (about 4 GB of
   its 24 GB free: another job uses the rest; keep the game's memory small and never evict it) and you may use
   it until 10:00 (2026-12-04). Run the same benchmark (`--bench-frame 30`, `--figurines 0|1`, the cases of the
   table, lab on and off, ADJ on) on the NVIDIA Vulkan device (the g.sh wrappers force the lavapipe ICD; run
   outside them with the NVIDIA ICD, or add a wrapper `g-gpu.sh`, and say how), record old vs figurines, and
   judge honestly. If on a GPU the full model at every distance is free, raise the LOD thresholds for GPU
   devices (keep lavapipe's), selected by the device type, with a test; record both tables in the Status.
2. **The deviations, fixed where the format allows.**
   - **Knight:** two ears in the silhouette (a second element, mirrored), a mane of 5-7 small tapering
     strands/teeth along the neck's back edge, nostril and mouth-line detail, so it reads as a horse at 4x in
     all six views; keep the budget.
   - **Bishop:** a turned (revolved) mitre with the slit if it can be expressed (for example a lathe plus a
     thin cutting element lofted as a groove, or two mirrored half-lenses with a gap); keep it closed and
     watertight; otherwise keep the lens and say why.
   - **Rook and queen/king:** a second look at every piece at 4x on the real-GPU captures (sharper than
     lavapipe's): fix anything the better rasteriser reveals (facet bands, shading creases, z-fighting).
3. **The hologram banding.** Fable noted the manifold theme shows horizontal banding "identical on the old
   primitives". Check on the GPU whether it is the hologram raster by design or an artefact; fix an artefact,
   keep a design.
4. **The designer.** Confirm a figurine opens, edits and saves in the designer's BODY tab without losing a field
   (the round-trip test exists; add a GUI capture of the designer with a figurine open and look at it).

Iterate at least twice: look at sheets (bright, at least 1600 px wide, in `out/m28b/`, before and after), fix,
re-render; record each iteration in the Status. Tests first for every behaviour; gates `precommit: OK`, `[figurines]`,
`[render]`, `[app]`, `[view]`, `ctest -L gui` serially; lab-off captures that draw no pieces byte-identical.
Commit: `render: figurines on a real GPU - ears, mane, mitre, LOD by device (M28b)`.

## Status
Planned 2026-12-04; nothing built.

### 2026-12-04 — built (Claude Fable, branch `m28-figurines`, worktree `EndspielZero-var`)

Two Fable runs: the first (02:50–03:07) wrote the level-of-detail profile, its console and
CLI access, its tests and the first GPU numbers, began the knight in the generator and was
cut off by a session limit before regenerating it; this run reviewed that tree, kept all of
it, regenerated and iterated the knight, decided the bishop, checked the banding, added the
designer capture and fixture, re-measured on the GPU with a release build, and ran the
gates. Every build, test and lavapipe capture went through `g-var.sh`; every GPU capture and
measurement through `g-gpu.sh` (the same wrapper with
`VK_ICD_FILENAMES=/run/opengl-driver/share/vulkan/icd.d/nvidia_icd.json`, so the loader sees
only the RTX 3090; `--bench-frame` now prints the device it measured, which is how a number
is known to be the GPU's and not lavapipe's).

**1. Real GPU numbers, and the level of detail by device.**
- `render::LodProfile {Software, Gpu, Full}` (`piece_mesh.hpp`): `Software` is M28's
  `kLodPixels` (150 / 60 / 28 px), `Gpu` is `kLodPixelsGpu` (24 / 12 / 6 px: the full model
  down to a piece two dozen pixels tall, reduced only where the difference cannot show),
  `Full` every piece as authored (the A/B of a measurement). `lodFor(px, profile)`;
  `lodProfileName` / `lodProfileFromName` spell them. `render::lodProfileFor(VkPhysicalDeviceType)`
  chooses: a discrete, integrated or virtual GPU gets `Gpu`; a CPU device (lavapipe) and a
  type the driver does not name keep `Software`, the choice that cannot cost a frame.
  `VulkanContext::deviceType()` keeps the chosen device's type beside its name;
  `BoardRenderer::create` reads it once (`deviceLod_`), `setLodProfile(pin)` overrides it for
  the run, `lodProfile()` is what `record` uses. Debug access (rule 9, run-only like `vr`):
  console `lod [auto|software|gpu|full|status]` (`DebugConsole::lodPin`, the front end's
  `lodReport` names the device, the profile, whether it is pinned and its thresholds), CLI
  `--lod`; `docs/debug-console.md` and `AGENTS.md` updated.
- Tests (first): `test_figurines.cpp` "the level-of-detail thresholds are chosen by the
  device" (the GPU thresholds are lower and monotone, a GPU never draws a piece coarser than
  the software profile, `Full` is level 0 everywhere, the default argument is the software
  profile every M28 test assumes, names round-trip, each `VkPhysicalDeviceType` maps as
  stated) and "the renderer takes its level-of-detail profile from its device; a pin
  overrides"; `test_debug_console.cpp` "the lod command pins the level-of-detail profile";
  `check_figurines.cmake` step 3 renders `--lod software|full|gpu` under the validation
  layers and requires software and full to differ at 640×360.
- Measurements: `out/m28b/perf.sh` (the M28 table's seven cases, `--figurines 0|1`, three
  runs each; `BENCH_FRAMES` and `GUI` from the environment) driven by `out/m28b/bench.sh`
  for each profile; results in `out/m28b/perf-{dev,release}-{auto,software,gpu,full}.txt`
  (the first run's 30-frame files are `perf-gpu-*.txt`). The dev build is `-O0` and
  CPU-bound at about 20 ms a frame on the GPU, which says nothing about triangles, so a
  release build of the GUI (`cmake --preset release`, GUI target only; it needs
  `-Wno-error=null-dereference` for a pre-existing `lab_rig.cpp:235` diagnostic under
  `-O3`, which is not this slice's and is left alone) was measured too:

  *Release build, RTX 3090, 1280×720, 60 frames, median of three runs, ms/frame, "old
  primitives / figurines"; `auto` is what the device chose (= `gpu` on this card):*

  | Case | auto | software | gpu | full |
  |---|---|---|---|---|
  | standard, lab off | 14.4 / 14.7 | 17.4 / 17.6 | 13.9 / 15.0 | 14.0 / 14.9 |
  | hyper4, lab off | 14.4 / 14.3 | 19.1 / 16.1 | 13.7 / 13.9 | 15.4 / 13.9 |
  | t6, lab off | 15.1 / 19.4 | 16.3 / 19.7 | 14.6 / 19.4 | 14.9 / 19.0 |
  | klein 8×14, lab off | 14.6 / 18.7 | 14.9 / 23.6 | 14.2 / 17.8 | 14.7 / 18.6 |
  | torus, ADJ on | 18.7 / 17.7 | 18.2 / 14.1 | 18.4 / 20.9 | 18.6 / 15.5 |
  | lab game, standard | 18.0 / 21.4 | 15.6 / 18.8 | 16.7 / 18.7 | 15.6 / 18.7 |
  | lab game, hyper4 | 17.9 / 18.2 | 14.4 / 14.3 | 13.7 / 14.1 | 14.0 / 14.4 |

  *Dev build (`-O0`), the same, `auto`:* standard 19.8 / 25.4, hyper4 19.2 / 19.7, t6
  31.4 / 31.7, klein 20.0 / 15.4, torus ADJ 17.2 / 21.2, lab standard 22.5 / 26.9, lab
  hyper4 18.9 / 19.3 (the other three profiles are within ±3 ms of these in every cell;
  `out/m28b/perf-dev-*.txt`). For the record, M28's lavapipe table had the figurines with
  LOD at 1.16–1.24 of the old frame on the flat games and 6–18 times without LOD.

  *What the number is.* Reading the three profiles across a row says it at once: `full`
  (every piece at 48 segments, 130 000 triangles a board) costs the same as `software`
  (the army at levels 2–3, a tenth of that) in every case, release or dev, so triangles
  are not what the GPU frame is made of. A second experiment pinned it
  (`build/release`, klein, 300 frames, `--lod full`): 4.1 / 4.6 ms at 320×180, 21.1 /
  25.7 at 1280×720, 90.7 / 91.2 at 2560×1440 - the frame is linear in *pixels*, with the
  GPU at 6–10 % utilisation at P0 clocks (1 755 MHz, `nvidia-smi` sampled during the run).
  `--bench-frame` repeats `--shot`'s frame, and that frame ends in `OffscreenTarget::
  readPixels`: a staging buffer, a `submitAndWait` copy, a map and a 3.7 MB host copy, per
  frame - the readback is the floor, 14 ms in release at 720p, and it is the same for both
  piece sets. Against it, the figurines' whole cost at the smallest readback is **0.5 ms
  for 64 full-detail pieces** (klein at 320×180, +12 %, and the GPU idle), and at 720p the
  difference between the sets is inside the run-to-run noise of ±3 ms in five of seven
  cases; the two that stay apart (t6 and klein, +4 ms at *every* profile, `full` and
  `software` alike) are therefore not a triangle cost either but something per piece on the
  CPU side of a glued board's frame that the figurines reach (both are glued; standard and
  hyper4 are not) - noted, not chased here: it is the same at level 3 as at level 0, so no
  threshold would change it. (The first run, `perf-gpu-*.txt`, 30 frames with another job
  holding 20 GB of the card, said the same less clearly.)
  **Judgement:** on a GPU the full model at every distance is free to the frame; the
  LOD exists for the software rasteriser. Hence the device-chosen profile: lavapipe keeps
  M28's thresholds exactly (`lodFor`'s default argument is the software profile and a CPU
  device maps to it, so no lavapipe frame of M28's changes; `ctest gui-figurines` keeps
  requiring the lab-off menu byte-identical with the figurines on and off), a GPU gets `kLodPixelsGpu` = 24 / 12 / 6 px
  - the authored model down to a piece two dozen pixels tall, with the three reduced levels
  kept for the specks of a 4K window's far rank and for an integrated GPU, which the same
  branch of `lodProfileFor` serves and which was not measured. `Full` stays available as
  the A/B and the pin.

**2. The deviations.**
- **Knight** (`tools/figurines.py: knight()`, `assets/pieces/wedge.toml` regenerated; the
  head is 4 706 triangles / 3 231 vertices at level 0, 1 912 / 632 / 398 at the reduced
  levels, inside the 1 500–8 000 budget): the profile outline now carries the mouth (a notch
  cut into the muzzle under the upper lip) and a rounded poll; **two ears** are one leaf
  element at `lateral` 0.06, mirrored by the body's mirror symmetry (so there are two, one
  each side, and the silhouette from the front and the side shows both); a **mane of six
  tapering strands**, one element per crest edge, each rooted 0.03 into the neck and 0.10
  thick (narrower than the 0.26 head, so they stand as a ridge along the mid-plane); the
  **eyes and nostrils** are small balls set *in* the lofted cheek: `on_side()` evaluates
  where `render::prism`'s rounded wall passes at the element's depth (the outline scaled
  about its centroid by `1 − round·(1 − √(1 − t²))`), so each sits half in and half out
  and the fused/visible/no-coplanar test holds for every one of the 1 + 1 + 2 + 6 + 2 + 2
  = 14 shells. Iterations: *v1* (`out/m28b/v1/`, all four sheets, 2 220 px, GPU) read as a
  horse in all five views — ears, eye, nostril and mouth line from the side, the ridge from
  the back — but the strands stood straight out of the crest and read as a dragon's
  spines; *v2* (`out/m28b/v2/`, knight in three sheets; `v2/knight-back-v1-v2.png` is the
  2x comparison) rakes each strand back along the neck (tip 0.6 of its length along the
  crest for 0.8 out) so it overlaps the root of the next, which is hair rather than teeth;
  at game distance (`out/m28b/v2-small/`, `--distance 6.25 --zoom 4`, the pieces about 64 px
  tall at level 1) the knight keeps the ears and the mane and reads as a knight in all five
  views, which is the review's "confirm it at game distance" for M28 round 1 point 3.
- **Bishop — kept the lens, and why.** The format is additive: a body is a lathe plus
  extruded (optionally lofted) elements, placed by a symmetry; there is no subtractive
  element and `round` scales a cross-section symmetrically about the element's mid-plane.
  A *turned* mitre with the Staunton slit is a solid of revolution minus a planar slot that
  enters from the front and stops past the axis (the slot's plane contains the view
  direction, which is why it reads as a diagonal line from the player's side). Neither
  piece of that difference is a lathe (both are bounded by the inclined cut) nor a
  rounded extrusion (a half of a solid of revolution is not symmetric about any extrusion
  mid-plane), so it cannot be a union of the format's shapes. The spec's two alternatives
  fail the same way: "two mirrored half-lenses with a gap" puts the gap in the lateral
  plane, a vertical through-cut splitting the hat front to back, not a diagonal notch;
  "a thin cutting element lofted as a groove" cannot cut. The lens already *is* the slit
  geometry — the notch is in the radial outline and goes through the thickness, as the
  saw cut does — and at `round` 1000 its plan at the centroid height is 0.145 × 0.13, round
  to the eye; what differs from a turned hat is only that the lens's sides draw in toward
  the top, which is the mitre's own two peaks. At 4x on the GPU (`out/m28b/v1/look-4.png`)
  it is clean and reads as the bishop from every view; the slit from the player's side is
  a thin line at the sheet's distance and plain from the oblique and back views.
- **Rook, queen, king at 4x on the GPU** (`out/m28b/v1/look-4.png`: full-resolution tiles
  of the rook side, queen front, king side and bishop front, and the four v1 sheets): no
  facet band, no shading crease at a bead or collar, no z-fighting at the merlons, the
  coronet's points or the cross; the GPU's sharper edges show nothing lavapipe hid. Nothing
  changed on these three.

**3. The hologram banding — a design, kept.** `out/m28b/v1/look-manifold.png` puts the GPU
king (third tile) beside lavapipe's M28 king (fourth): the same regular horizontal lines,
28 to the piece's height. They are `hologramLight` in `board.frag` (`lineCoord = height *
28.0`, an 8 % cosine raster faded out where its footprint exceeds a pixel), the manifold
theme's `Material::Hologram` (id 4) for every piece — the lab figures, the handoff ghost
and the adjacent copies share it (M26.7b). It is the same on the old primitives and on
both rasterisers, so it is not an artefact of the figurines or of lavapipe; nothing changed.

**4. The designer.** `tests/data/variants/figurine_body.toml` (new fixture): a 4×4 variant
whose knight carries the shipped wedge body as its own `[piece.body]` — the designer opens
a piece on its authored body and falls back to an archetype only when it has none, so this
is how a figurine gets into the BODY tab. Test (first): `test_figurines.cpp` (io) "the
designer fixture carries the shipped knight body, field for field" — the loaded variant's
knight body `==` the loaded `wedge` figurine, `smooth`, `scale` 880, every element — so a
regenerated knight fails until the fixture is refreshed. `check_figurines.cmake` step 4
captures `--screen body --piece knight` on it under the validation layers;
`out/m28b/designer-body.png` is that capture on the GPU at 1280×720, looked at: the BODY
tab opens on the knight - step 1's profile canvas shows the lathe outline (foot, bead,
collar) and the element anchors as diamonds at their radius and height (the head and the
mane at the axis, the ear, the eye and the nostril up the right), and the preview beside it
draws the figurine itself, mane and ears included, the same mesh the game draws; the
element step with its `rounded` slider, `smooth shading` and `box height` 880 is below the
fold of the scrolled pane. Round trip through `bodyToToml`/`bodyFromToml` is the existing
M28 test, and the io test above holds the fixture to the figurine field for field.

**Sheets looked at** (all GPU, 2 220 px wide): `out/m28b/v1/sheet-{white,black}-{console,
manifold}.png`, `v1/look-4.png`, `v1/look-manifold.png`, `v2/sheet-{white-console,
black-console,white-manifold}.png`, `v2/knight-back-v1-v2.png`, `v2-small/sheet-{white,
black}-console.png`, `designer-body.png`.

**Deviations.** `render::piece_mesh` is not header-only; nothing was inlined. The release
build is a measurement aid only and is not part of the gates (its pre-existing `-O3`
diagnostic in `lab_rig.cpp` is reported, not fixed here). The fixture duplicates the
knight's data by design (the designer reads a variant's body, not `assets/pieces`); the io
test keeps it honest.

**Gates (this run, all through `g-var.sh`, serially):** `tools/precommit.sh` → `precommit:
OK`; `[render],[app],[view]` → 904 cases, 21 694 390 assertions, all passed; `[figurines]`
→ 30 cases, 495 197 assertions, all passed; `ctest -L gui` → 65/65 passed (855 s;
`gui-figurines` includes the three `--lod` frames and the designer capture).
`tools/figurines.py --check` reports the eight files current.
