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
