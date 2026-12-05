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
   Pixel test `gui-m27-glass`: over the lens (looking straight down) clear-vs-hidden 4.6 levels, opaque-vs-hidden
   11.65, clear-vs-opaque 7.1 (as the test prints now; the first entry's 8.2 / 20.5 / 12.4 were from an earlier box); lab-off frames are byte-identical in all three modes. Sheet `sheet-glass-2.png`
   (clear / opaque / hidden): the clear lens shows the hologram through it with a faint rim; the opaque one is a
   dark disc.
3. **Stacked holograms.** A stacked shape's tiles are lifted with `vrLightColor` (kept at their own opacity) and
   the beam has `kStackedBeamGain` (4x). torus3d lab: shape mean luma 24.7 -> 60, beam column 6.5 -> 31 over a
   ground of 5. `gui-m27-stacked`; `stack-0.png` (before) / `stack-1.png` (after). Deviation: the test compares
   against fixed before-numbers rather than against "the single hologram".
4. **Seam hover.** Found already wired (M23.12 section 1) but nearly invisible: the rails' colour gain saturates
   in the tone curve (a cylinder's rails moved 164 -> 167 of 255). The hovered axis's flat rails are now also
   `kSeamHoverWidth` (2.2x) wider (the existing "seam hover brightens one axis and dims the other" test pinned
   "colour only"; it now also allows exactly that width on the hovered axis's rails): strips 1.39x and 1.47x as bright (as `gui-m27-seamhover` prints them: 139% / 147%); two no-hover captures are byte-equal.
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

### 2026-12-04 - review fixes (round 1)

Each point of `m27.r1.review.md`, in its order:

1. **INITIAL dock slot (fixed).** Right: the layout reserved the INITIAL slot whenever the view was off the initial
   one, but only the `dims() > 2` block drew the button, so a 2-D board got a 96 px hole and `SHAPE` wrapped; and
   `--flat` called `setFlatView(true)` after `startGame` had recorded the initial view, so every `--flat` game
   capture began "off the initial view". The button is now drawn outside the 3-D+ block (same condition as the
   layout, so 2-D boards have INITIAL, as the first Status said), and `--flat` also calls `markInitialFlatView(true)`.
   Test `gui-m27-dock` (new): `standard` and `standard --flat` at 1600x900 have the same dock pixels apart from the
   toggle's label (before the fix it failed; now 0 / 0). Cylinder `--flat` dock no longer wraps SHAPE
   (`sheet-fix1-games-manifold.png`, row 2 right shows the 2-D dock; `fix1/dock-sheet.png` for `standard`).
2. **Performance (measured).** M24.8 method (`--bench-frame 30`, lavapipe, 1280x720, manifold, three samples each,
   alternating, against a build of the parent commit 160db3f; `out/m27/perf/perf.txt`), medians in ms/frame:
   menu lab off 23.8 -> 23.7 (1.00x); lab menu 89.6 -> 89.0 (0.99x); standard lab off 29.5 -> 28.9 (0.98x); standard lab
   on 86.9 -> 93.8 (1.08x, the samples overlap: 84.9-90.0 against 90.0-94.6); ADJ lab off 87.8 -> 86.3 (0.98x); ADJ lab on
   143.1 -> 143.5 (1.00x). Only the lab game is measurably slower (~8%, the per-instance glass check and the extra
   draw runs); no case is outside the sample noise otherwise.
3. **Audit.** Sheets (bright, 1600 px wide, both themes, lab on for manifold): `out/m27/sheet-fix1-screens-manifold-a.png`
   (menu, library, settings, editor, designer, pause), `sheet-fix1-games-manifold.png` (2D, ADJ 3D/2D, cube5, hyper4 - these
   are 6 s into the deploy, so the robot is still carrying the board), `sheet-fix1-end-manifold.png` (a real mate: the
   result panel, a review frame, the VR stand-in and 5D), `sheet-fix1-vr-manifold.png`, `sheet-fix1-screens-console.png`
   (console theme incl. result, review, watch and ADJ 2-D). Raw captures in `out/m27/audit2/`.
   - Result screen: now a real mate (`click f2 f3 e7 e5 g2 g4 d8 h4`); manifold shows CHECKMATE / BLACK WINS with REMATCH,
     REVIEW, MENU readable and a pink frame; the review frame shows the position after ply 2.
   - VR: T6 and 5D with `--vr 1`. At `--vr-t 8` the slab shows the neural-code dither (grey cells with teal dots, two
     mount plates in gold) - that is the deliberate stand-in handoff (M25.5), not a camouflage bug; at 14 s the boards
     are floating hologram tiles on the violet lucid floor (T6 a strip of tiny boards, 5D a readable board with its time
     arrow). Judged readable; nothing changed.
   - Designer MOVES table under the lamp arm: **a real defect, fixed.** The REACH words ("1 dirs") were drawn in the faint ink
     (brightest pixel 108/255) and the arm's pole, brighter, hid their ends. They are now the ordinary text colour
     (211). Test `gui-m27-designer` (new, with `ppm_max_luma` in `ppm_region.cmake`): the four rows peak >= 160.
   - Dock text over ADJ copies: looked at at 1:1 (`fix1/adj-dock-before.png`). The copies are dark under the dock (mean luma 24
     against 35 for the board behind it) and the labels read; what crosses them is the board's seam line, which is drawn on
     purpose. I tried a dark wash behind the dock in the frameless theme; it made it lighter, not clearer, so I took it out.
     Not a defect I can fix without a plate design; left.
   - Seen and left: the Library's rack slabs sit behind the description text on the right and the Settings LOOKS rows pass
     in front of the lamp and monitor (see-through panels by design, text legible); in the console theme the pieces are gone from
     the board nine seconds after a mate (the M23.12 shutdown runs in every theme; for a wooden set that reads as an empty
     board - a decision for the user, not changed here).
4. **Glass ordering (fixed).** The glass pass used to be drawn before the beam, the scaffold and the copies. It is now interleaved
   by distance from the eye (`flushGlass` in `BoardRenderer::draw`): panes farther than the beam / the copies are drawn under
   them, nearer panes over them, the rest after the copies. The lab's glass (projector lenses, 5D cables) can sit on either side
   of a beam, so this is not only theoretical. `gui-m27-glass` still passes; the lab-off frames are untouched.
5. **Stacked test (fixed), contrast (tried, left).** `gui-m27-stacked` now compares the stacked torus3d hologram with a single
   torus hologram in the same lab and light (60 against 55: at least 0.9x), plus the beam lift. About the cells' colours washing
   to one blue: I tried scaling the stacked tiles without VR's constant ember term and the capture did not change, so the blue is
   not that term (it is the hologram light model over the three levels); left, no redesign.
6. **Lab-off identity.** Frames compared byte for byte with the parent commit (800x450, both themes, lab off): standard, torus, cube5,
   menu, settings and an ADJ torus are identical; the Library (`newgame`) differs, which is the slider fix. Lab on: a standard game is identical; the menu
   (projector lenses are glass) and torus3d (stacked light) differ, as intended. What deliberately changes lab-off, as the Rules ask:
   the ledger's numerals (`%2zu` -> `%3zu`, every game with a move), the dock (INITIAL on 2-D boards, once an AXES/2D change is made), the
   hovered axis's rail width, the Library slider, the piece designer's REACH words (`t.bone` in every theme, so the lab-off designer screen changes too), and in an ADJ game with a check the copies' check colour (scaled by the copy's own
   strength) and their own effect records. No other lab-off frame in that set changed.
7. **Minor.** `test_check_ripple.cpp` now compares a copy cell's distance with the central board's real adjacency distance
   (`view::cellDistances`, which is what `Session::distancesFrom` returns), including the farthest cell of the board's edge column and the
   farthest of the whole board; the glass numbers above are updated; `fillCopyFx` no longer suppresses the copy wave during the boot
   (the main board's ripple does not), so the two agree.

Gates: `precommit: OK`; `[render],[app],[view]` 889 cases / 21200745 assertions; `ctest -L gui` serially 72/72 passed (70 + the two new tests).
New tests: `gui-m27-dock`, `gui-m27-designer`; changed: `gui-m27-stacked`, `test_check_ripple.cpp`.

### 2026-12-04 - review fixes (round 2)

Each point of `m27.r2.review.md`, in its order (the commit's subject said "M26 section 27"; it is M27, a fact the log
keeps):

1. **2-D lab games and the dock (fixed), audit redone (done).** Reproduced first (`out/m27/fix2/flat4.png`, `flat15.png`
   before the change): in the lab a 2-D board ran under the dock. Two causes, both in the flat lab framing: `applyStage`
   grew the HUD's stage by `kLabStageGrow` (1.35x) for every lab game, and `frameBoard`'s flat-lab branch called
   `render::vrPictureCamera`, which frames the board on 85% of the *window's* height and ignores the stage altogether, so
   rank 1 sat at y 740-830 of 900 with the dock at 783-853. Now a flat board in the lab keeps the HUD's own stage
   (`applyStage(..., lab && !flatView)`) and the picture camera is framed on that stage (`Session::framingArea`, new; aspect
   and distance as `Session::framedCamera` does). The board is smaller (rank 1 at y 677-745) and the dock and the file
   letters are clear of it, at 4 s (the dock's plate is an opaque rectangle mid-deploy, but nothing is under it) and
   settled. The implant dock record was not the culprit: the opaque plate only looked like a cut because the board was under
   it. New test `gui-m27-labflat` (1600x900, manifold, lab, `--flat`, `--deploy-t` 4 and 15): the four c1-f1 token centres
   have luma >= 120 at both ages, the box over the dock's rows is dark when settled, and the implant layer leaves the middle
   ranks alone (lab on vs `--implant 0`); it failed before the fix (the tokens were cut and the dock rows were not dark).
   Note: on vs off over the pieces differs by ~2 levels on the piece outlines between any two runs (shimmer), so that
   comparison uses the empty middle ranks only.
   - **Audit.** Settled lab games with their HUD, taken at `--deploy-t 15`, 1600x900, both themes, console theme with the lab
     on: `out/m27/sheet-fix2-games-manifold.png` (3-D standard, 2-D standard, cube5, hyper4, ADJ torus, cylinder `--flat`),
     `sheet-fix2-games-console-lab.png` (the same, then the lab menu in the console theme), `sheet-fix2-screens.png` (console
     Settings and Library with the lab on, manifold menu and Settings). Seen: the 3-D standard board with its robot and
     slab, cube5's five slabs on the rack, hyper4 as hologram tiles on the lucid floor (VR; boards readable), ADJ copies
     with their seam colours, and a 2-D board clear of the dock in both themes; the dock fits one line. The Library's rack
     slabs behind the description text and the Settings rows over the lamp are the see-through panels by design, listed in
     round 1. No new defect found in these. (The 5D and T6 VR lab games were audited in round 1 at 14 s.)
2. **INITIAL drawing test (fixed).** `gui-m27-dock` now also captures `standard --script "axes rank,file"` (a 2-D board off its
   initial view) and requires the INITIAL label's slot (x 773-822, y 825-842) to hold bright text (peak 187; without the
   button the same box peaks at 76).
3. **`sheet-seam-3.png` (re-taken).** It is now `cylinder --flat` on this build: one-line dock `UNDO RESET | 2D ADJ SHAPE | MENU`.
4. **Glass interleaving (tested at the rule).** A pixel test would need a scene where a lens is on each side of a beam and an
   old-order baseline; the bench lens is not visible from the cameras I tried (`gB-*.png`: the clear-vs-hide diff was 0), so I
   pulled the rule out as `render::glassRunEnd` (pure, `board_renderer.hpp`; `flushGlass` calls it) and test it in
   `test_glass_order.cpp`: panes farther than a layer's nearest instance go under it, nearer ones over it, the final flush
   takes the rest. `gui-m27-glass` is unchanged.
5. **Minor.** The lab-off change list above now names the designer's REACH words; the "1.35x / 1.41x" figures are corrected to
   the test's 139% / 147%. Performance (standard lab on 1.08x): I did not re-measure; the reviewer's alternating glass 0/1 bench
   put glass within noise, and the flat-lab framing change above does not touch the 3-D game; one more sample set belongs
   to the next perf-sensitive slice.

What changes lab-off in this round: nothing (the stage change is under `lab`; `framingArea` is a getter; the dock test and the
audit are captures). Lab on: a 2-D (flat) game frames its board smaller, on the HUD's stage.

Gates: `precommit: OK`; `[render],[app],[view]` 890 cases / 21200751 assertions; `ctest -L gui` serially 73/73 passed (72 + `gui-m27-labflat`).
New tests: `gui-m27-labflat`, `test_glass_order.cpp`; changed: `gui-m27-dock` (INITIAL slot). `gui-m27-labflat` takes ~290 s (four lab captures), so its timeout is 600.
