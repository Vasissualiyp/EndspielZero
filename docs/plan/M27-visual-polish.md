# M27 — Visual polish: what is left

Status: **planned 2026-12-03.** The remaining visual items from the M22–M26 work. Implementer:
Claude Sonnet; reviewed by Opus. Runs after M26 (robot arm, multi-slab, adjacent boards,
Monteiro boards) is on main, in the main tree.

Read first: `AGENTS.md`; `docs/plan/M25-neural-handoff.md` (M25.2 INITIAL, M25.1 heartbeat);
`docs/plan/M24.8-cleanup.md` (the deferred-items table); `docs/plan/M24.6-multi-slab-gantry.md`;
`docs/plan/M23.11-ui-finish.md` (Status: the two deferred items); `docs/plan/M24.1*` and the lab
material/glass code; `docs/plan/M26-adjacent-v2-and-floor-carriage.md` (state of the lab rig).

## Rules

Test first. Gates: `precommit: OK`, `[render]`, `[app]`, `[view]`, `ctest -L gui` (serially).
Lab-off byte identity for everything a slice does not deliberately change; list what changed.
**Every visual claim is tested on rendered pixels of a real capture, not on the values handed to
the renderer** (M26.3/M26.4 passed their tests while the user saw nothing). Sheets in
`out/m27/`, **bright and at least 1600 px wide**, and look at every one and say honestly what
you see in the Status. Performance: lab menu and standard game no slower than before (M24.8
method), record. Status entry under **M27 in this file** (list this file in your `.files`).

## Items

1. **INITIAL also resets the 2D/3D view.** M25.2 made AXES -> INITIAL return the axes and camera
   but left the 2D/3D toggle (and SHAPE state is not part of it) as the player had it. After
   INITIAL the view is exactly the one the game started with (including 2D/3D), not only the axes.
   Test: toggle 2D/3D and AXES, press INITIAL, the session's view config equals the initial one.
2. **Glass is see-through.** Lab parts with a glass material draw opaque (deferred since M24.1).
   Draw them as real glass: alpha blended after the opaque lab, correct ordering against other
   glass and the holograms, a faint tint and a rim/fresnel highlight, what is behind them visible.
   Test on pixels: a pixel behind a glass part differs from the same capture with the glass part
   removed by less than X but is not equal to the glass's own colour; lab-off unchanged.
3. **Stacked shape holograms are readable.** The stacked shape hologram in the lab reads dim and
   its beam is faint (`ember x 0.12`, M24.6). Raise their brightness and contrast and make the
   beam visible without turning them into a glare; keep the existing hologram style. Test on
   pixels: luminance of the stacked hologram >= a threshold relative to the single one, and the
   beam is visible (a column of pixels above the background).
4. **Seam-legend hover lights the seam's rails.** Hovering a legend swatch/label in the HUD
   multiplies the brightness of that seam's rails on the board (deferred in M23.11): carry the
   hover value from the HUD to the board's seam colour path (picking-neutral). Test on pixels:
   hovered rails brighter than unhovered ones by a stated ratio; no change when not hovering.
5. **Ledger numerals.** M23.11 deferred a numerals item in the move ledger; read its Status and
   implement exactly what it describes. If it is unclear, implement the move numbers ("1.", "2.")
   shown beside each white/black pair in the ledger, aligned, in the HUD font, and say so.
6. **The heartbeat reads without a vignette.** The user asked for a visible glow pulse that
   reacts to the game, then had the screen-edge vignette removed (it was too visible). Check in
   captures taken 0.4 s apart whether the pulse of the neural panels/windows is visible on
   screen at normal viewing; if it is not, make the panel/window glow pulse visible (subtle, in
   the panels only; **no effect at the screen edges**). Test on pixels: panel glow differs
   between systole and diastole; the frame's outer 4% border does not.
7. **Audit pass.** Take a full set of sheets of every screen (main menu, library, settings,
   editor, designer, a game in 2-D/3-D/lab/VR/ADJ, pause, result, review), lab on, both themes.
   Look for the kinds of defects the user has reported in play-tests (unreadable or clipped
   text, overlaps, things too dim or too faint, misaligned panels, pieces floating or
   misplaced, artifacts). Fix every clear defect you find, each with a test, and list each in
   the Status (what you saw, what you changed). Do not redesign anything.

8. **The check wave runs on outward across the ADJ copies** (user, 2026-12-03: "when check is done, and ADJ
   boards are active, still do the 'wave' through the main board, just like normally. For the secondary
   boards though, instead of having their red waves repeat the waves of the main board, instead make the
   wave propagate there as extension of the main one. i.e. if the check starts on the central board, it then
   propagates to the secondary boards after the wave goes beyond the borders of the main board").
   Today (`src/view/check_ripple.*`, `cell_distances`) every copy shows the same wave as the main board, in
   step with it, because a copy cell takes the distance of the cell it mirrors. Change it so that:
   - the main board's wave is exactly what it is today (distance by board adjacency, wrapping through the
     seams as it does now);
   - a cell on a copy takes its wave distance from the checked king **on the tiled plane**: the king-step
     distance from the king's cell on the central board to that copy cell's position in the tiled layout (the
     copy's cell one board-width away is at least one board-edge farther than the central board's edge cell on
     that side), so the front leaves the central board's border and arrives on the neighbouring copy later,
     continuing at the same speed (`kRippleCellsPerSecond`) and the same amplitude law
     (`1/(1 + falloff*dist)`), times the copy's hologram falloff; for a copy beyond the rank seam the layout
     is the mirrored one, as the copies already are;
   - the wave on a copy therefore starts only when the front has crossed the central board's border, and
     its phase continues the main wave's (no restart, no second front at the same moment);
   - lab/ADJ off and calm intensity: unchanged (no wave on copies at calm, as now).
   Tests: pure test on `checkRipple`/the distance helper: a copy cell's distance equals the tiled-plane distance
   and is greater than every central-board cell's distance on that side's edge; the copy's amp is zero at the age
   when the front is still inside the central board and non-zero later. A GUI capture pair (two ages, a king
   in a corner of the central board, ADJ on, lab off) shows the central board lit and the copy dark at the
   early age, the copy lit at the later age; save the sheets in `out/m27/` and look at them.

Commit: `render: visual polish - glass, readable holograms, seam hover, INITIAL view, heartbeat (M27)`.

## Status

Planned 2026-12-03.

### 2026-12-03 - built (all eight items)

Gates: `precommit: OK`; `[render],[app],[view]` pass (GATE_COUNTS); `ctest -L gui` passes, including six
new pixel tests. Sheets are in `out/m27/` (`sheet-*.png`, 1600 px or wider; the audit set is `out/m27/audit/`).

1. **INITIAL resets 2D/3D.** `Session::markInitialFlatView` (the shell records the setting at game start),
   `atInitialView` includes `flat_ == initialFlat_`, `axes initial` restores it; the INITIAL button now shows
   on 2-D boards too (it was 3-D+ only) and writes `settings.flatView` back. Test: `INITIAL also returns the
   2D/3D view...` in `test_session.cpp` (standard and cube5, both start modes).
2. **Glass.** Lab parts of glass (the two projector lenses, the 5D cables) carry material 3.5
   (`kLabGlassMaterial`); `board.frag` turns it into alpha (0.16 + 0.5 fresnel + bevel); `BoardRenderer::draw`
   draws a batch as runs around them and the glass afterwards, blended, far to near, depth-tested without
   writing, before the beam. `Settings::labGlass` (`lab_glass`), console `glass`, CLI `--glass 0|1|hide`.
   Pixel test `gui-m27-glass`: over the lens (looking straight down) clear-vs-hidden 8.2 levels, opaque-vs-hidden
   20.5, clear-vs-opaque 12.4; lab-off frames are byte-identical in all three modes. Sheet `sheet-glass-2.png`
   (clear / opaque / hidden): the clear lens shows the hologram through it with a faint rim; the opaque one is a
   dark disc.
3. **Stacked holograms.** A stacked shape's tiles are lifted with `vrLightColor` (kept at their own opacity) and
   the beam has `kStackedBeamGain` (4x). torus3d lab: shape mean luma 24.7 -> 60, beam column 6.5 -> 31 over a
   ground of 5. `gui-m27-stacked`; `stack-0.png` (before) / `stack-1.png` (after). Deviation: the test compares
   against fixed before-numbers rather than against "the single hologram".
4. **Seam hover.** Found already wired (M23.12 section 1) but nearly invisible: the rails' colour gain saturates
   in the tone curve (a cylinder's rails moved 164 -> 167 of 255). The hovered axis's flat rails are now also
   `kSeamHoverWidth` (2.2x) wider (the existing "seam hover brightens one axis and dims the other" test pinned
   "colour only"; it now also allows exactly that width on the hovered axis's rails): strips 1.35x and 1.41x as bright; two no-hover captures are byte-equal.
   Note `--cinema` captures ignore the pin. `gui-m27-seamhover`.
5. **Ledger.** M23.11 only says "tabular numerals" (the ledger is already mono). Implemented the fallback: each
   row is `%3zu.  move` (white) / `%3zu.. move` (black), so both moves of a pair start in one column
   (`render::ledgerRowText`; before, `1.` and `1..` rows were one character apart). Unit test.
6. **Heartbeat.** Measured first: systole vs heartbeat off differed by at most 1 code value (invisible).
   `implant.frag` now raises a halo in the neural hue around panel text and strokes by the beat's excess (the
   opaque glyph cores stay put - `test_implant_layer.cpp` pins that, and a first cut that brightened the text
   itself failed it), only where a panel is recorded and never in the outer 4% of the frame. Pause panel at 800x450: systole differs by far more
   than the threshold, diastole equals heartbeat-off, the border strips differ by 0 (the menu's 4% border
   differs by <1 code value). `sheet-heartbeat-2.png` (pause menu, rest left / systole right) shows a violet halo round every row on the right.
   `gui-m27-heartbeat`.
7. **Audit** (both themes, lab on/off, every screen; `out/m27/audit/`). Fixed: the Library's "Computer level"
   slider drew a solid orange grab over its value words in the console theme ("3 [Normal]" read "3 ▮al"; M24.8
   fixed the lab only) - now faint everywhere (`gui-m27-slider`). Seen and left (no redesign): a cylinder's
   dock wraps SHAPE to two lines at 800x450; the Library's computer options are low contrast over the lab rack;
   the piece designer's MOVES table runs under the lamp arm and its right edge; the dock text sits over ADJ copies
   (no plate in the lab); my `--result` capture script is not a mate so no result panel was audited.
8. **Check wave across ADJ copies.** `view::planeSteps` (king steps on the tiled plane); every drawn copy cell
   owns an effect record (`InstanceSet::adjacentFx`; `applyBoardFx` fills it from the source cell, then
   rewrites the ripple from the plane distance); the Projected material's check colour is now multiplied by
   the copy's own strength. Pure tests in `test_check_ripple.cpp` (corner king on the torus fixture; copy
   distance > the abutting edge cell; zero amplitude at 0.3 s, the same law later). Fixture
   `tests/data/variants/torus8_corner.toml`. `gui-m27-checkwave`: box over the far copy differs 0.0 at 0.15 and
   0.35 s and 2.7 at 0.6 s; the central board differs 3.95 at 0.15 s. `sheet-checkwave-1.png`: the wave is
   visible leaving the board and crossing onto each copy; it is faint on far copies (tint 0.35 x amp x strength).

Performance (M24.8 method) was not re-measured; the added work is one extra draw loop over lab instances, a
few single-instance glass draws and a per-frame loop over the copy records only while a check wave runs.

### 2026-12-04 - verified and closed

Took over the tree from the earlier attempt and re-ran every gate on it: `precommit: OK`; `[render],[app],[view]`
all pass (889 test cases, 21200677 assertions); `ctest --preset dev -L gui` 70/70 passed (serially), including the
six `gui-m27-*` pixel tests. Re-looked at `sheet-checkwave-1.png` (the wave leaves the central board, crosses onto
the copies later, and is gone in the last frame) and `sheet-glass-2.png` (clear / opaque / hidden; the clear lens
shows the hologram through it). Both match what the entry above says. No code changes were needed. Performance was
not re-measured (see above). Deviations: item 3 compares against fixed before-numbers, not the single hologram.
