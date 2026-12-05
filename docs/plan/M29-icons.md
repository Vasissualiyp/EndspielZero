# M29 — Icons for the in-game controls

Status: **planned 2026-12-03.** The user: "Ask Fable to design icons for the menu items for during
the game. i.e. back, ADJ, etc. Should be icons instead of words, to make the design language more
polished." Implementer: Claude Fable (designs and builds them); reviewed by Opus. Runs after M28.

Read first: `AGENTS.md`; `src/render/ui.cpp` (`dockButton`, the dock around the "UNDO",
"RESET", "AXES", "INITIAL", "2D/3D", "SHAPE", "CAMERA", "INVERT", "GHOST", "ADJ", "MENU" buttons;
the trailer's "STOP TRAILER" / "RESTART"; the result panel's "REMATCH", "REVIEW", "MENU"; the
pause menu; the review dock), `src/render/ui_widgets.*` (`button`, the frameless widget styling),
`src/view/theme*` (colours, the neural/implant and the console themes), `src/render/implant_layer.*`
and `docs/plan/M24.4b-implant-layer.md` (every neural UI element is composited through the
implant), `src/render/piece_icon.*` (the flat piece icons: a vector icon format already exists for
pieces - read it before inventing another), `docs/plan/M25-neural-handoff.md` section M25.1
(one neural interface), and the M23.11 UI-finish spec (dock, states, scale rules).

## What to build

Every control the player sees **during a game** shows an **icon, not a word**: the dock
(UNDO, RESET, AXES, INITIAL, 2D/3D, SHAPE, CAMERA, INVERT, GHOST, ADJ, MENU/back, and any other
dock button you find, including the review dock), the trailer's STOP/RESTART, the result
panel's REMATCH / REVIEW / MENU, the pause menu's in-game commands. (Main-menu rows, settings
and editor labels stay as words: they are menus, not controls.) Choose each icon's meaning so a
stranger can guess it, and so the set reads as **one family**:

- **A real design language**, written down in the Status: a 24-unit design grid with a safe area,
  one stroke weight (and a thinner detail weight), round caps/joins, one corner radius, optional
  accent dot; a consistent visual size and optical centre. Fits the neural/implant look
  (thin glowing line, a restrained accent), and has a console-theme rendering too.
- **Every state the buttons have**: idle, hover, pressed, lit/on (SHAPE on, ADJ on, 3D, GHOST...),
  cold, disabled (ADJ on a board with no neighbours, SHAPE on a flat board). The toggles with two
  states show the state they are in (2D/3D shows which one is current).
- **Meaningful, distinct, guessable**: undo (a curved arrow back), reset, axes (three axes), "back
  to the initial view" (the axes plus a home/target mark), shape (a flat sheet curling into a
  torus), camera (a camera/eye that follows), invert (inside-out arrows), ghost, ADJ (a 3x3 tiling
  with the centre cell lit), menu/back, etc. You decide the final list after reading the code.
- **A name on hover**: a tooltip with the control's name (and its shortcut if it has one), in the
  game's tooltip style, so removing the words loses nothing. The accessible/automation names of
  the controls (what tests and the console click by) do not change.

## How it is made (programmatic, in the engine)

Icons are **data**, generated programmatically and drawn by the engine, not bitmaps:
a small generator under `tools/` (committed, deterministic) writes an icon set file the game
loads (strokes, arcs, curves, fills in the 24-grid, in the same spirit as the piece icon
outlines; curves are flattened at load). The renderer draws them with ImGui's draw lists (crisp
anti-aliased lines at every UI scale 1x-3x and `guiScale` multipliers), through the implant layer
like the rest of the neural UI. Adding an icon later is adding data. A missing icon falls back to
the word (never an empty button).

## How to work (look at it)

Render the dock with the game's capture tool at 1x, 2x and 3x, both themes, lab on and off, every
state, and **look at the sheets** (bright, >= 1600 px wide, crops at 4x for the detail). Judge
honestly: are they legible at 1x, evenly weighted, centred, distinct from each other, do the lit
states read, does the set look like one hand? Iterate (record at least three iterations in the
Status: "v1 showed X, changed Y") until you would put the dock on the Steam page.

## Tests and rules

Test first. Gates `precommit: OK`, `[render]`, `[app]`, `[view]`, `ctest -L gui` (serially).
On rendered pixels: each icon is inside its safe area, centred within a pixel at 2x, no two icons
within a similarity threshold of each other, lit and idle differ, disabled is dimmer, the dock draws
**no text label** (while the tooltip does appear on hover), the layout holds at every UI scale
(buttons are uniform squares or a documented width; the dock stays centred and clear of the HUD).
The existing dock/layout/GUI tests are updated for the new widths. Lab-off byte identity for
screens with no controls. Sheets in `out/m29/`. Status entry under **M29 in this file**; list this
file, the generator and the icon set in `.files`.

Commit: `render: icons for the in-game controls - one design language (M29)`.

## Status

Planned 2026-12-03; nothing built.

### M29 — built 2026-12-04 (Claude Fable)

**What was built.** Every control the player sees during a game is an icon with the
control's name (and shortcut) on hover; the automation names (`UNDO`, `ADJ`, `REMATCH`,
`Continue`, ...) are unchanged, so every existing test and `--ui-click` still clicks the same
ids. Icons are data: `tools/gen_icons.py` (deterministic; `--check` verifies the file is
current, `--preview` draws a Pillow contact sheet) writes `assets/icons/controls.toml`, 29
icons on a 24-unit grid in a tiny path language (`M L Q C A D Z`); `io::loadIconSet`
(`src/io/icon_set.*`) parses it with per-icon diagnostics; `render::ControlIcons`
(`src/render/control_icons.*`) flattens arcs and curves once at load and offers a software
raster, bounds and an overlap measure so the design rules are tests; `widgets::iconButton`
(`src/render/ui_widgets.*`) draws an icon over the ordinary button plate through
`rowControl` - same input target, same id, same hover/held/focus plate, same glitch - with
ImGui polylines (round caps and joins added as discs), convex fills anti-aliased, the
word as the fallback and `widgets::controlTooltip` for the name. `Ui::controlButton`
is every dock, review, trailer, watch, result-panel and pause control; `Ui::controlRect`
reports where one was drawn by its name. `Settings::controlIcons` (`control_icons`, default
on) brings the words back; `--ui-click hover:x,y` and `hold:x,y` capture the hover and
pressed states headlessly. The icon set is installed with the lab assets.

**The design language** (also the generator's docstring): a 24 x 24 grid with a 2-unit
safe area (nothing outside 2..22, so every 2-unit centreline keeps inside 3..21); one stroke
weight of 2 units and a detail weight of 1.25 for inner lines; round caps and joins; one
corner radius of 2 wherever a corner is rounded; a square body spans 14-16 units, a round one
up to 17; the geometric centre of every icon (strokes included) sits on (12, 12) within half
a unit except for a declared optical `nudge` (the play triangle sits 1.25 right); the lit
state is the control's ink in the accent plus a 1.5 px dot under the icon, and a path with
`when = "lit"`/`"idle"` lets a toggle change its picture (the tiled view's centre cell fills
in). The icon box is 24 px of the 42 px square at 1x (`widgets::iconBox`), so the stroke is
2 px at 1x, 4 px at 2x, 6 px at 3x; a held control draws its icon at 0.88. Ink follows the
word's rules: `bone`/`implant` for a game action, `rift` for a cold geometry control, the
accent for lit or primary, `boneFaint`/`implantFaint` disabled. The neural look is the same
icons in the implant palette through the implant composite (the dock window is already
recorded; the tooltip is its own recorded window).

**The set** (icon: control, name on hover, shortcut): undo: UNDO "Undo" U · reset: RESET
"Reset the game" R, also REMATCH "Rematch" · axes: AXES "Cycle the screen axes" · initial:
INITIAL "Back to the initial view" (corner brackets round the axes) · view-flat / view-solid:
the 2D/3D toggle shows the state it is in (a sheet, a cube) "2D / 3D view" F · pieces-flat /
pieces-solid: the same button on the shape (a puck, a pawn) "Flat or sculpted pieces" ·
adjacent: ADJ "Tiled view: the neighbours through the seams" (3x3; a dot in the middle, the
middle cell filled when lit) · shape: SHAPE "Play on the shape" G (a wireframe globe) ·
camera: CAMERA "Move camera: follow the piece" · invert: INVERT "Turn the shape inside out"
`] [` · ghost: GHOST "Ghost: see through the shape" · noclip: NOCLIP "Keep the piece in view"
(an eye) · upright / tilt: the follow-camera toggle shows its state · menu: MENU "Menu" Esc,
also the result panel's "Main menu" · step-back / step-forward / exit-review: the review dock
"Previous move" Left, "Next move" Right, "Leave review" Esc · stop: STOP TRAILER "Stop the
trailer" Esc, STOP WATCHING "Stop watching" Esc · restart: RESTART · render: RENDER · play /
pause: the trailer's PLAY/PAUSE (the action, as the word was; accent while paused) and the
pause menu's "Continue" Esc · review: REVIEW "Review the game" · close: the result panel's X
· resign: "Resign" · draw: "Offer a draw" (a half-filled circle). The pause menu's three
in-game commands are one row of icon squares above its menu rows, which stay words and are
numbered from 1; the result panel's REMATCH / REVIEW / MENU are one centred row of squares
(the stacked word rows return when the set is missing).

**Decisions.** (1) The trailer's `CAM: AUTO|FOLLOW|AUTHORED` cycle and `EDIT CAMERA`/`DONE`
stay words: a three-state cycle names its state better than a picture, and both are
authoring tools; the trailer dock therefore mixes icons with those two words. (2) PLAY/PAUSE
shows the action rather than the state, the transport convention the word already followed.
(3) UPRIGHT/TILT and 2D/3D show their state by picture alone, with no lit dot. (4) Tooltips
appear on hover with no delay and on disabled controls too, so a greyed SHAPE or ADJ says what
it would do. (5) Dock buttons are uniform squares of the row height (42 px at 1x; the compact
wrapped dock keeps them square at its shorter row); a word fallback keeps its old width.

**Iterations (looked at the sheets in `out/m29/`).** v1/v2 (`v1-*`, `v2-*`): the generator's
own preview, the first set; transport glyphs were solid blocks, SHAPE a lemniscate. v3
(`v3/sheet-*`): first in-engine captures. The design tests found `axes` and `tilt` off
centre (0.6 and 2.0 units), the chevrons and pause bars under the 11-unit body width, `play`
vs `stop` at 0.63 overlap and the lit tiled view identical in coverage to the idle one -
fixed: hub moved, rotated figures recentred, chevrons widened, transport glyphs outlined
(the solid blocks were the one place the family broke), idle ADJ a dot. The sheets showed
the set reads as one hand at 1x-3x in both themes and the lab, lit dot and accent read, ADJ
greys on the shape; but the new torus (an ellipse in an ellipse) read as an eye beside
NOCLIP's eye. v4 (`v4/sheet-*`): hover + tooltip, held and disabled states captured with
the new `hover:`/`hold:` forms, all three looks; the torus redrawn with a two-arc hole read
as a mouth and overlapped the flat puck at 0.62. v5 (`v5-shape-candidates.png`,
`v5/sheet-*`): a wide-hole ring, a wireframe globe and the lemniscate rendered beside the
eye and the puck at 1x and 2x; the globe is the one that reads unambiguously at 1x and
makes sheet / cube / globe a trio for flat / solid / curved - shipped.

**Tests.** `tests/unit/io/test_icon_set.cpp` (fields, defaults, every path command, eight
authoring errors diagnosed by icon, the shipped set names every control, a missing file is
a message) · `tests/render/test_control_icons.cpp` (flattening; every shipped icon inside
the safe area, centred within half a unit, at least 11 x 8 units, no two within 0.6
intersection-over-union on a 48 x 48 raster, lit differs where the data says so and nowhere
else; the raster itself) · `tests/render/test_ui_widgets.cpp` (an icon button is a square of
the control height that keeps its id and draws no glyph; lit and idle and cold differ,
disabled is dimmer in luminance, hover changes the drawing and raises a tooltip with text,
held differs and the release presses, a disabled control still names itself and never
presses; a missing icon draws the word) · `tests/render/test_offscreen_render.cpp` (the dock
on the real interface: no glyph in `##controls` at 1x, 2x, 3x in both themes, four uniform
squares in the word order, centred at the bottom and clear of the ledger, the tooltip window
carries text while the dock stays wordless, `control_icons = false` brings the words and
their widths back; the result panel is clicked by `controlRect`; the dock fixtures follow the
squares) · `tests/unit/app/test_shell.cpp` (the setting round-trips and an old file keeps the
icons) · `tests/check_control_icons.cmake` / `gui-control-icons` (themes, lab, 1x/2x/3x,
reproducible, hover and hold change the frame and differ, shape vs flat dock).

**Lab-off byte identity.** Screens with no controls are byte-identical to the captures taken
before this change (`out/m29/baseline/sha256.txt` vs `out/m29/identity/`): menu console
`15f25a9b…`, menu manifold `c0ed4be9…`, menu lab `d5475ddd…`, settings console `da28777a…`,
settings lab `fea895fa…`, all equal.

**Gates (2026-12-04, lavapipe through the gfx shell).** `tools/precommit.sh`: `precommit:
OK` (format, dev build, arch, unit, property). `[render]~[slow]`: 432 test cases, 20,582,316
assertions, all passed. `[app]`: 237 cases, 4,751 assertions. `[view]`: 229 cases, 619,777
assertions. `ctest -L gui` (serial): 65 of 65 passed, including the new `gui-control-icons`.
`tools/gen_icons.py --check`: the shipped file is current. Sheets: `out/m29/v3/`, `v4/`,
`v5/` (`sheet-dock-1x*.png`, `sheet-dock-scales.png`, `sheet-states.png`,
`sheet-panels.png`), `out/m29/v5-shape-candidates.png`, the generator previews
`v1-`..`v5-preview-*.png`, the pre-change `baseline/` and the post-change `identity/`.

**Deviations and notes.** The spec's "a flat sheet curling into a torus" for SHAPE is a
wireframe globe (see iterations): the torus could not be told from an eye or a mouth at
24 px. The trailer's camera cycle and edit toggle stay words (decision 1). The pause menu's
navigation rows are renumbered from 1 once the three commands moved into the icon row.
`--ui-click` gained `hover:` and `hold:` (documented in `docs/debug-console.md`); there is
no `--icons` flag - `set control_icons false` is the way to the words, and captures default
to icons. One run of the render suite was cut off from outside the session (no summary,
exit 0) and was simply rerun. The earlier interrupted attempt's loader and flattening code
was kept with two sign-conversion fixes and the name-first parser diagnostic.

**Review fixes, round 1 (2026-12-04, Claude Fable; review in `m29.r1.review.md`).**

1. *SHAPE and the brief's "flat sheet curling into a torus" - tried, in the engine, and
   the globe kept, with the evidence the review asked for.* **v6**
   (`out/m29/v6-shape-candidates-a.png`, the generator's preview at 1x/2x/4x of seven
   sheet-curl drawings beside the globe, the eye and the puck: a scroll with grid lines
   (c1), the same plain (c1b), a sheet in perspective with its far edge rolled into a tube
   (c2), a page curl (c3), a bent ribbon (c4), a larger roll with and without an axis dot
   (c5, c5b); `out/m29/v6/sheet-shape-candidates.png` and
   `sheet-shape-candidates-zoom.png`, the two best - c1b and c5 - swapped into the icon
   file and captured on the real torus dock in both themes at 1x and 2x, beside the
   shipped globe). What the sheets show: at 2x the rolled sheet (c1b) reads as a sheet
   rolling up; at 1x, in the engine's anti-aliased stroke, the roll's inner turn collapses
   and c1b reads as a tag or a label and c5 as an ID badge or a cassette - a stranger would
   not guess "the shape" from either, and the perspective, page-curl and ribbon drawings
   were worse (a boot, a note, a speaker). The globe stays: it is the one of the three view
   pictures (sheet, cube, globe) that says "curved surface" at 24 px, and the user's own
   rule in this spec - "choose each icon's meaning so a stranger can guess it" - is the
   test the sheet-curl fails at 1x. The generator's comment on `shape` records the v6
   attempts; the icon file is unchanged by this round (`gen_icons.py --check` is clean).
2. *The trailer's SHAPE / INVERT / GHOST / PIECES are the dock's icons* - the same
   pictures (`shape`, `invert`, `ghost`, `pieces-flat`/`pieces-solid` showing the state),
   the same names on hover, squares of the row height, through `controlButton` in
   `Ui::buildTrailerEditRows`, so `controlRect` finds them and the word fallback keeps the
   old widths. Decision 1 extended, explicitly: `CAM: AUTO|FOLLOW|AUTHORED` and
   `EDIT CAMERA`/`DONE` stay words (a three-state cycle names its state; both are authoring
   tools), and so do `< STEP`/`STEP >`, `GRID`, `< BEAT`/`BEAT >`, `REC KEY`/`DEL KEY` and
   `SPREAD` - authoring tools with no game-dock twin, in the editing rows only.
3. *The missing sheets*, all in `out/m29/v6/`: `sheet-disabled.png` (ADJ greyed on the
   shape and SHAPE greyed on the flat board, console / manifold / lab, 4x crops of the dock
   on its own plate), `sheet-trailer.png` (the lab-implant trailer dock playing and in edit
   mode, and the manifold and console edit rows with the four icons), `sheet-pause.png`
   (the pause menu's command row at 4x in the three looks), `sheet-review.png` (the review
   dock at 4x, console / manifold / lab), `sheet-follow.png` (the follow camera on the
   torus: CAMERA lit, NOCLIP lit and idle, UPRIGHT and TILT, console and manifold at 4x;
   a capture's `--follow` is the move camera, not the setting, so CAMERA is switched on
   by `--ui-click` on the control itself, and the idle NOCLIP and the TILT by a second
   click), `sheet-lab-adjacent.png` (point 4). RENDER is on every trailer dock capture.
4. *The lab dock over the tiled view* - the review is right, it was not acceptable: the
   implant draws no panel and the icons sat on the lit copies. `widgets::implantScrim`
   (M29) is a soft dim in the implant's own `soot` behind the dock only - eight nested
   rounded rects feathered inward from the dock's edge, so there is no outline and nothing
   spills past the dock; the hover wash of `drawLiveControl` is built the same way, so it
   is the implant's language, not a hardware plate (M24.4c's attentional veil is the same
   idea, "room dimming, never painted", but it exists only with living vision on and tops
   out at 0.38, which the tiled view's lit copies shine through). The coats compound, so
   the per-coat alpha is derived from the 0.78 the centre should reach (a first cut summed
   them and landed at 0.54). `endFramed(level, dim)` draws it for `##controls` alone (game,
   review, trailer and watch docks); the status, variant and ledger panels are unchanged;
   it follows `hudContent_` and `hudLevel_`, so it boots and powers down with the dock. The
   plate looks draw nothing new. `sheet-lab-adjacent.png` shows the v5 lab tiled dock
   beside the backed one (flat and 3D tiled views), with console and manifold for
   comparison; the icons and the hint now read (measured pixel for pixel against the v5
   capture, the copies under the dock keep 0.37 of their brightness through the implant
   composite, the feather 0.8 at the edge, and nothing outside the dock changes).
5. *Found while making the follow sheet: clicking CAMERA on the shape dock aborted a
   capture* (`std::out_of_range`, slot 9 of 9). The dock is measured before its buttons
   are drawn (the AXES and ADJ states were already sampled with the layout for this
   reason), but NOCLIP and UPRIGHT/TILT read `cameraMode` live, so the CAMERA click that
   switches it on mid-frame drew two controls into a layout with no slot for them. The
   code predates M29 (`dock.buttons.at` is older), and it is the same frame-count rule, so
   it is fixed here: `following` is sampled once with the layout and the two controls join
   on the next frame. Tested in "a click that adds controls".

Tests added: `tests/render/test_ui_widgets.cpp` ("the neural dock dims the vision behind
it": covers the centre and the edge, nothing outside, every vertex soot and translucent,
nothing at level 0 or in the plate themes) · `tests/render/test_offscreen_render.cpp`
("the trailer's shape controls are the dock's icons; the neural dock is backed": a torus
trailer beat in edit mode has SHAPE, INVERT, GHOST and PIECES as squares found by name,
CAM: and DONE wider words, the four take their word widths back with the icons off; the
tiled torus dock in the implant theme carries soot vertices and ADJ stays a square, the
manifold dock carries none).

Gates (2026-12-04, lavapipe through the gfx shell): `tools/precommit.sh`: `precommit: OK`
(format, dev build, arch, unit, property; the changed files clang-formatted first).
`[render]~[slow]`: 434 test cases, 20,583,096 assertions, all passed. `[app],[view]`: 466
cases, 624,528 assertions, all passed. `ctest -L gui` (serial): 65 of 65 passed.
`tools/gen_icons.py --check`: the shipped icon file is current (unchanged this round).
Sheets looked at: `out/m29/v6-shape-candidates-a.png` and every `out/m29/v6/sheet-*.png`;
measured against the v5 capture, the v6 lab tiled view differs only inside the dock's
rectangle (x 482-797, y 626-699 at 1280 x 720), nothing outside it.

### 2026-12-04 - merge of main into m29-icons

Main (M26-M28b, M33, M31 sections 1-2) merged in; five single-hunk conflicts, every one
resolved by keeping both sides: `CMakeLists.txt` (installs `assets/icons` and
`assets/pieces`), `src/io/CMakeLists.txt` (`tutorial_doc.cpp`, `figurines.cpp` and
`icon_set.cpp`), `tests/CMakeLists.txt` (`gui-control-icons` beside main's `gui-m27-*` and
`gui-figurines`), `src/gui/main.cpp` (main's `--board-eye/--board-aim/--figurines/--lod`
parsing) and `src/render/ui.cpp` (the INITIAL button now sits outside the 3-D+ block as on
main (M27 item 1), drawn with the icon `dockButton` signature, and it still writes
`flatView` back to the settings). One test follows main's moved torus start:
"neural dock backing" plays `e5e7`, not `e2e4`. Main's files that were not clang-formatted
were formatted so `tools/precommit.sh` (which checks every staged file) passes.

Gates: `precommit: OK`; `[render]` 458 cases, `[app]` 264, `[view]` 231, `[figurines]` 31,
`[icons]` 12, all passed; `ctest -L gui` serial 75 of 75. Sheets looked at:
`out/m29merge/{dock,hover,dock-manifold,pause,pause-manifold,torus}.png`.

**Review fixes, merge round 1 (2026-12-04; review in `m29merge.r1.review.md`).**

1. *`gui-m27-dock` passed vacuously - fixed.* The review was right: the word-dock's box
   (x 775..825) now holds the 2D/3D icon's edge whether or not INITIAL exists (peak 217 in
   both). The INITIAL guard moved to a test with no pixel coordinates -
   `tests/render/test_offscreen_render.cpp`, "INITIAL is an icon square on a 2-D board off
   its initial view; the hint is one line": standard at its start has no INITIAL
   (`controlRect("INITIAL", "##controls")` absent); after `SetScreenAxes rank,file` it is a
   square of the row height inside the dock, right of RESET and left of 2D/3D; it is absent
   again after the axes return, and present after a 2D/3D flip (M27 item 1); with
   `controlIcons = false` it is wider than a square. Both themes. `tests/check_m27_dock.cmake`
   is re-derived for the icon dock (panel x 688..910 at 1600 x 900): the halves diff frames
   UNDO/RESET (x 694..796) and MENU (x 853..906), and the INITIAL pixel check is the panel's
   left edge, which moves from x 688 to x 666 when the slot appears - a box at x 662..674 that
   is dark at the initial view (peak 9, the negative control, asserted <= 30) and holds the
   border after `axes rank,file` (peak 55, asserted >= 40). Stale comments fixed.
2. *Evidence of the merged behaviour* - `out/m29merge/r1/`: `sheet-initial-1x-2x.png`
   (INITIAL on a 2-D board after `axes rank,file`, and after `--flat` then the 2D/3D click;
   console, manifold and lab, at 1x and 2x, dock crops enlarged), `sheet-hover-review-torus.png`
   (the INITIAL hover tooltip "Back to the initial view" in the three looks, the review dock,
   the lab/console/manifold torus dock) and `sheet-result.png` (the result panel after
   checkmate, three looks). Looked at all: INITIAL reads as the axes with a target in every
   look, sits between RESET and 2D/3D, the tooltip names it, the review and torus docks
   keep their icons, and the opening hint is on one line everywhere (point 3).
3. *The first-ply hint wrapped to an orphan word - fixed.* `Ui::build` (`src/render/ui.cpp`,
   the dock block) now sizes the panel `max(dock.width, the hint's one-line width)`
   (capped to the screen, +2 px so a wrap at exactly the text width does not break it);
   the button row, its rules and a one-line hint are centred in it. The dock keeps its
   width when there is no hint (every ply after the first), so only the first frame of a
   new game is wider (223 px against 196 px at 1x). Test: the same new test case, "the
   opening hint is one line at 1x and 2x", both themes - the glyph rows in the dock draw
   list span less than 1.3 glyph heights (the old layout measured 25 px against 12) and
   the UNDO..MENU row is centred in the panel within 1.5 px.
4. *Lab-off identity for the merged tree - recorded.* Main d7c5424 was built in a separate
   worktree and its menu and settings screens (console, manifold, lab: `--screen menu|settings`,
   `--theme manifold`, `--lab 1 --station menu|settings`, 1280-default captures) compared by
   sha256 with ee64d88 plus this round: all six equal (`out/m29merge/main.sha` ==
   `merged.sha`): menu console `3dce03e6...`, menu lab `f410b6e0...`, menu manifold
   `e008622d...`, settings console `dbbb8d12...`, settings lab `f7b5b916...`, settings
   manifold `3e40462f...`.
   Notes not acted on, as the review said: the formatting churn against main is known, and M30
   should use `Ui::controlRect` rather than add a second registry.

Gates (2026-12-04, lavapipe through the gfx shell): `tools/precommit.sh`: `precommit: OK`.
`[render]`: 459 test cases, 21,087,028 assertions, all passed. `[app],[view]`: 495 cases,
636,221 assertions, all passed.
`ctest -L gui` (serial): 75 of 75 passed (1205 s).

### 2026-12-05 - merge of main (M31 sections 1-3, the tutorial coach) into m29-icons

Five textual conflicts, each keeping both sides:

- `src/render/ui.cpp`, dock: every dock control stays `Ui::controlButton`. Main's second
  registry for the tutor's ring (`dockRects_`) is dropped: `Ui::dockRect(name)` now reads
  `controlRects_` (the `##controls` window), the single registry this note asked for.
  RESET calls `Shell::restartLevel()` during a lesson, `ActionKind::Reset` otherwise, behind
  the `reset` icon.
- `src/render/ui_menus.cpp`, pause menu: the last row is `Lessons` (`leaveTutorial`) in a
  lesson, `Main menu` otherwise, numbered with `row++` (not main's fixed 7) so it follows the
  icon commands above it.
- `src/app/shell.cpp`, `shell.hpp`, `debug_console.cpp`: main's side (the snapshot reset when
  the lesson's variant fails to load, `showCard`, `continueLevel`, the `card` and `press`
  console words).

The coach's own buttons (HINT, SKIP, NEXT, REPLAY, LIBRARY, LESSONS) and the card's buttons
have no picture in `assets/icons/controls.toml`, so they stay words; their automation names are
unchanged. The tutor ring surrounds the icon button's rectangle for UNDO and for a press step's
control. Gates are listed below the entry once run.

Gates (2026-12-05, lavapipe through the gfx shell): `tools/precommit.sh`: `precommit: OK`
(after `clang-format` of the files the merge left unformatted). `[render],[app],[view],[figurines],[io]`:
1026 test cases, 21,725,374 assertions, all passed. `ctest --preset dev -L gui` (serial): 78 of
78 passed, including `gui-m27-dock` (unchanged: the INITIAL-on-2-D guard) and `gui-tutorial*`.
Sheets in `out/m29merge2/` (`sheet-a/b/c.png`): pause menu with and without a lesson (icon
commands, `LESSONS` row), the dock (plain and in a lesson with the coach and its HINT / SKIP),
the Welcome hub with the lesson rows, a game screen lab off and lab on (settled), a lesson in the lab.

### 2026-12-05 - review fixes for M26 section 29m2 (round 1)

The reviewer's six points, each answered (none was wrong):

1. **The coach's HINT / SKIP and the success card's NEXT / REPLAY are icons.** The generator
   gained `hint` (a bulb: round glass, collar, one cap bar), `skip` (two open chevrons, so it
   cannot be read as the filled triangle of `play` / `restart`) and `next` (a plain arrow);
   REPLAY wears `reset` (it restarts the lesson, as RESET does). All four go through
   `Ui::controlButton` (the `coachControl` lambda in `Ui::buildGameHud`): squares of the control
   height inside `##tutor`, names "Hint" (H), "Skip the lesson", "Next lesson" (N), "Replay the
   lesson" on hover, automation ids `HINT` / `SKIP` / `NEXT` / `REPLAY` unchanged, HINT disabled
   at rung 3 (drawn dim), words back at their old widths with `control_icons false`. Colours as
   before: HINT / SKIP cold, NEXT the accent, REPLAY plain. **LIBRARY / LESSONS stay words**
   (decision, as for CAM: / EDIT CAMERA): they are destinations rather than actions and no
   picture says "library" or "lessons" at a glance. No shipped lesson ends the course (the
   Complete card needs a `play` goal step), so that card has no capture. The set is 32 icons;
   the design tests (safe area, centring, IoU < 0.6 against every other icon) cover the three
   new ones, and a named test pins `skip` against `play`, `step-forward`, `step-back`,
   `restart` and `next` at IoU < 0.5. A render test (the coach test, 1x and 3x, both themes)
   checks HINT / SKIP are squares in `##tutor`, that turning icons off adds exactly the eight
   letters' glyph vertices and widens the buttons, and that a mouse press on HINT climbs the
   ladder. `tests/check_tutorial.cmake` measures regions, not word pixels: unchanged and green.
2. **Sheets** in `out/m29merge2r1/`: `sheet-a` (coach 1x console and manifold, rung 3 with HINT
   dim, hover tooltips on HINT, SKIP and a dock icon in a lesson, the success card in both
   themes), `sheet-b` (the settled lab lesson at rung 3 and its success card at 2x, 2x and 3x
   console, 2x manifold, the wrong-move ring at 2x with the new wording), `sheet-c` (4x crops of
   the coach buttons, NEXT / REPLAY, the lesson dock in both themes, the ring on UNDO, dim HINT).
   `set.png` is the generator's own preview. The earlier sheet-b's lab panels were unsettled
   deploy frames; these use `--deploy-t 30 --focus 1`, with the HUD, dock and coach on screen.
3. **Lab-off byte identity.** main 83c4535 built in a separate worktree, then the six screens
   captured with it and with this tree, `out/m29merge2r1/id/{main,new}.sha` (identical, and equal
   to the first merge's hashes):
   in full:
   ```
   3dce03e6c3b9bf341f3a99d99825ba23a16480d8393a4796f44a7a6ee64435a7  menu-console
   e008622d1147c45ccfc880884bfac09a639614edb5605ba050c59f13be1be9bb  menu-manifold
   f410b6e04228b7c392ac791c6b44d7871b7caf4a42b7c8712a717b613808eb78  menu-lab (--lab 1 --station menu)
   dbbb8d128c6a46f564a80df3e12eaaf03d75437013f5f815c57e24647ebb5642  settings-console
   3e40462fcb4149fe455e40fcc8c1ded5a8582f1fd58caddab57a7d286bf4e99d  settings-manifold
   f7b5b916da643dbf8ea8821199f0c06a879766e10b04db0a136ef2299dec367f  settings-lab (--lab 1 --station settings)
   ```
4. **The coach no longer names a control the dock does not label.** `render::coachWrongText`
   (`hud_layout.*`): with icons on, "Not that one. Press undo (the ringed button, or U) to try
   again."; with the words back, the old "Press UNDO". A unit test pins both, and that the icon
   wording never contains `UNDO`.
5. **RESET in a lesson.** Its tooltip reads "Restart the lesson", and the R key calls
   `Shell::restartLevel()` when a lesson is active (`src/gui/main.cpp`), so key and button agree.
6. **A test for the RESET branch**, by a real mouse press on `controlRect("RESET", "##controls")`
   after a wrong move: the tutor is back at `Playing`, step 0, lesson 0, with ply 0.
   **Writing it found a crash the reviewer had not seen:** `restartLevel`, `skipLevel`,
   `nextLevel` and `leaveTutorial` swapped or reset the session in the middle of
   `Ui::buildGameHud`, which still held `v`, `game` and the ledger rows from the old one
   (`moveText` indexed past the piece table). They now run in an `afterBuild` closure after the
   frame is built.

Gates (lavapipe through the gfx shell): `tools/precommit.sh`: `precommit: OK`.
`[render],[app],[view],[figurines],[io]`: 1028 test cases, 21,725,613 assertions, all passed.
`ctest -L gui` (serial): 78 of 78 passed (1330 s), including `gui-tutorial*`, `gui-m27-dock`.
