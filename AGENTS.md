# AGENTS.md — EndspielZero

Read this first. It is the map. Design rationale is in
[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md); the plan is in
[`docs/plan/00-roadmap.md`](docs/plan/00-roadmap.md); decisions are in
[`docs/adr/`](docs/adr/README.md).

## Do not read the plot **[INVARIANT]**

The game's story is a **paid asset** and is kept out of this repository entirely: it lives in
the private sibling repo `ChessBox_Steam/` (`../ChessBox_Steam/narrative.md`). Do not open,
read, quote or reason from it — or from any other story, cutscene or campaign-narrative
material — unless the user explicitly asks you to work on the narrative. No code, spec, test
or ADR may depend on it, and it must never be cited to justify a technical decision. **Never
commit it to this repo**, and never add a tracked file that links to it. Engineering work is
driven by the specs and the engine, never by the fiction.

## Who does what — read this before writing any code

This repository is worked by more than one assistant, and they have different jobs. These
are defaults; **the user can always override them**, and an explicit instruction in the
current conversation beats everything here.

- **If you are Claude:** do **not** write implementations. Your job is to produce
  *detailed specifications* that a less capable model can reproduce exactly: the files and
  functions to touch, the data structures and their invariants, the algorithms, the edge
  cases, the tests to add, and the acceptance criteria. Commit specs, plans and design
  notes; leave the code to opencode. Where you can, leave the failing test or the exact
  expected behaviour rather than the implementation.
- **If you are opencode:** you are the implementer. Your job is to turn Claude's
  specifications (the milestone plans in [`docs/plan/`](docs/plan/), the ADRs, and any
  spec written for you) into working, tested code, and to keep the suite green. Read the
  spec, implement it, test it, and update the status sections the spec names. **If no spec
  exists for what you've been asked to do, see "When there is no spec yet" below before
  writing any production code.**

If neither role matches what you are being asked to do right now, follow the user.

For Codex, the requested workflow is: have GPT-6 Astra at medium effort think through
design decisions and write the spec for each new part; implement it, test extensively
and review the real artifact; commit that slice before proceeding to the next feature.

## When there is no spec yet **[opencode, read this before a bare "fix X" / "add Y"]**

Everything above assumes a spec already exists. Claude's `docs/plan/` entries are written
the way they are *because* the investigation happened before a line of implementation was
written — the root cause found by reading the real code and reproducing the real failure,
the fix stated precisely enough that writing it is close to mechanical. A bare request
aimed straight at opencode, with nothing in `docs/plan/` naming it, has not had that
investigation. Asked to diagnose and implement in the same pass, under the pull to just
produce a diff, a model reliably treats the symptom rather than the cause — this has
happened here, repeatedly, which is why this section exists.

**First, check whether a spec already covers the task** — a `docs/plan/` entry naming it,
or one pasted into the prompt. If one does, implement from it directly; the rest of this
section is already done and repeating it is wasted motion, not rigor.

**If none exists, do the investigation as its own pass, written down before touching
production code:**

- **Reproduce the problem first.** A screenshot, a failing assertion, a measured number -
  something that shows the broken behaviour exists, not a description of it. Do not
  propose a fix before this exists.
- **Read the actual code the bug or feature touches**, not just the surrounding area,
  until the root cause (a bug) or the right integration point (a feature) is found in the
  real implementation - not inferred from its name, its tests, or what it's plausibly
  supposed to do.
- **For a bug: say why the existing tests missed it.** This is the single most reliable
  way to land on the real cause instead of the symptom, and it is usually one sentence once
  the cause is actually found - a test built on a degenerate case, a property nothing
  checked, an assumption nobody stated.
- **For a feature: name the existing pattern to extend**, by file and function, rather than
  inventing a parallel mechanism. Grep for the nearest already-solved version of the same
  problem before writing a new one.
- **Write the above down** - a short spec in the relevant `docs/plan/` file (continuing its
  numbering if one is already open for the area, a new file if none fits), in the same
  voice and the same level of detail the Claude-written specs in this directory already
  use: what was found, the fix or feature stated precisely, the tests that will prove it,
  and - for anything genuinely uncertain - an explicit, honest fallback. ("If X proves too
  deep, ship Y and record why" is permission to have, not a failure to avoid; M17.22's
  twisted-shape work used exactly this and shipped clean.)
- **Only then implement**, test-first as every other rule here already requires.
- **Verify against the real artifact, not the test run.** "Tests pass" is necessary and not
  sufficient - take the screenshot, read the capture, check the number a human would check,
  before calling it done.

This is slower than answering in one pass. It is the actual, measured difference between a
clean fix and a bug-infested one-shot on this codebase - not a style preference.

**Status: M0-M6 complete.** A playable, perft-exact engine with N-dimensional boards,
non-trivial boundary topology, a Vulkan interface, a rule VM, and 5D-chess-style time
travel. Next, in **release order** (visuals and clippable things first — see the roadmap's
release sequence): Wave 1 M11 (move camera), M12 (clip export/cinema), M13 (generic
overtures), M17 (play on the shape) and the piece editor of M7 (re-author the shipped piece
models - only the piece editor, not the board or gamemode editors), then M16.1 (Coming Soon
page); Wave 2 M14 (onboarding), M10.2-3 (the baseline opponent the demo needs), M16.2-3
(build pipeline + demo) and the board and gamemode editors of M7;
Wave 3 M10.4-5 (learned AI), M15 (campaign) and M8 (multiplayer); Wave 4 M9 (Workshop);
Wave 5 M16.4-5 (release). The fixed schedule anchor is **Steam Next Fest,
February 2027**. Milestone numbers are stable IDs, not a schedule; M11 only needs M4/M6 and
M13 lets data-only variants animate.
See [`docs/plan/00-roadmap.md`](docs/plan/00-roadmap.md); each milestone plan ends with a
status section recording what was built, what was deferred, and why.

## What this project is

A FOSS sandbox for finite-board game variants of arbitrary shape: any number of
dimensions, arbitrary boundary topology (torus, Klein bottle, …), piece movement
expressed in one vector-move algebra, custom data fields, and 5D-chess-style time
travel. Engine core is dependency-free C++23 driven by declarative variant data.
Performance and extensibility are the two hard constraints.

## Commands

```bash
nix develop                      # core dev shell (no graphics deps)
nix develop .#gfx                # adds SDL3 + Vulkan (M4+)
cmake --preset dev && cmake --build build/dev
ctest --preset dev               # fast suite; the slow label is excluded by the preset
ctest --preset dev -L unit       # the tightest loop; labels: unit property golden perft arch render
ctest --preset release-slow      # deep perft + wide property sweep - RELEASE, it is ~10 min
                                 # (the same in Debug is over an hour: depth-5 perft at -O0)
tools/test.sh --build view app   # ONLY the tests a change can touch; runs the tags directly
                                 # (see "Testing what you touched" below) — prefer this while iterating
tools/precommit.sh               # format + tidy + fast tests — run before every commit
nix flake check                  # THE gate: both compilers, sanitizers, coverage, goldens, bench
tools/package.sh                 # a self-contained release prefix + a headless smoke test (M16.2)
tools/steam_upload.sh            # SteamPipe upload of that prefix (needs AppID + credentials)

./build/dev/src/cli/endspielzero                          # interactive
./build/dev/src/cli/endspielzero "load torus" board moves  # batch; nonzero exit on error
./build/release/bench/endspielzero_bench                   # release only

# The game. Needs the gfx shell; run from the repo root so variants/ resolves.
./build/dev/src/gui/endspielzero_gui                       # standard chess
./build/dev/src/gui/endspielzero_gui klein                 # any variant in variants/
./build/dev/src/gui/endspielzero_gui cube5 --shot out.ppm --script "click c1"
./build/dev/src/gui/endspielzero_gui --shot out.ppm --screen settings   # any screen
./build/dev/src/gui/endspielzero_gui --shot o.ppm --screen menu --t 3.0   # the main-menu attract
                                 # sequence (M13.9), 3s into its loop
./build/dev/src/gui/endspielzero_gui --trailer-clip out/ --user-settings   # the whole trailer to
                                 # out/trailer.mp4, one lap, fixed step, no interface; add
                                 # --trailer-frames for PPMs (diff them to find discontinuities)
./build/dev/src/gui/endspielzero_gui --shot o.ppm --screen menu --t 14 --trailer-edit
                                 # the trailer in its camera-edit mode (PLY/BEAT, REC KEY, shape buttons)
./build/dev/src/gui/endspielzero_gui torus --shot o.ppm --screen newgame --t 0.6  # an overture
./build/dev/src/gui/endspielzero_gui torus --clip frames/ --screen newgame       # a frame sequence
                                 # (--frames N --t0 a --t1 b; mux with ffmpeg externally)
./build/dev/src/gui/endspielzero_gui standard --script $'click e2\nclick e4' \
                                 --follow route --move-t 0.5 --cinema --shot m.ppm
                                 # a gameplay shot: the move camera, no interface
./build/dev/src/gui/endspielzero_gui torus --geometry --cinema --follow route \
                                 --shape-follow chase --script $'click a1\nclick a5' \
                                 --clip frames/            # shape follow: chase or turntable
./build/dev/src/gui/endspielzero_gui --play game.cbgame --geometry --cinema --follow route \
                                 --shape-follow chase --clip frames/   # M12.6: play a saved game
                                 # --dwell S, --fps N, --play-at S, --width W --height H
./build/dev/src/gui/endspielzero_gui standard --shot o.ppm --screen body   # the designer tabs
./build/dev/src/gui/endspielzero_gui standard --shot o.ppm --theme manifold # dark glass alternative
./build/dev/src/gui/endspielzero_gui --theme manifold --lab 1 --screen menu --station menu --shot lab.ppm
                                 # M24.1 the lab; on by default interactively (M24.8), captures default off, console lab [on|off]
./build/dev/src/gui/endspielzero_gui torus --theme manifold --lab 1 --screen newgame --overture-t 0.5 --projector 1 --shot holo.ppm
                                 # M24.3 bench hologram; console projector [on|off], left-drag yaw
./build/dev/src/gui/endspielzero_gui standard --theme manifold --lab 1 --screen newgame --from menu --transition-t 0.3 --shot flight.ppm
                                 # M24.4a menu station flight; console station <name>|off / salience <focus>|off
./build/dev/src/gui/endspielzero_gui standard --theme manifold --lab 1 --screen newgame --from menu --transition-t 0.7 --panel-t 0.1 --shot implant.ppm
                                 # M24.4b organic menu form; --implant 0|1, --heartbeat 0|1 (captures default off)
                                 # M24.4c living vision: --living 0|1, --gaze-ui 0|1, --gaze-target lamp, --warp K, --gaze-wander 1 --clip
./build/dev/src/gui/endspielzero_gui standard --theme manifold --lab 1 --deploy-t 1.0 --shot deploy.ppm
                                 # M24.5 a lab game's slab deploy 1.0 s in; --stow-t for the stow,
                                 # --focus 0..1; console deploy / stow / focus / rig / wallfade
./build/dev/src/gui/endspielzero_gui torus --theme manifold --lab 1 --geometry --formed 1 --latch-t 0.03 --shot skin.ppm
                                 # M24.5b the slab skin on a shape, a ring latch 0.03 s in;
                                 # --skin 0|1, --latch-axis 0|1; console skin / stretch / latch
./build/dev/src/gui/endspielzero_gui hyper4 --theme manifold --lab 1 --script 'axes file,aeon vertical' --relayout-t 0.5 --shot relayout.ppm
                                 # M24.6 the carriages carrying slabs through a layout change;
                                 # console relayout / bridges on|off / rig
./build/dev/src/gui/endspielzero_gui --theme manifold --lab 1 --station sky --room-light 1 --shot sky.ppm
                                 # M24.2 practical lights + night sky; console lights / set roomLight 0..2
./build/dev/src/gui/endspielzero_gui standard --dev --shot dev.ppm # fps + unfinished menu rows
                                 # run-only; console `dev [on|off]` changes the saved preference
./build/dev/src/gui/endspielzero_gui standard --theme manifold --post 0 --shot a.ppm  # post-processing A/B
./build/dev/src/gui/endspielzero_gui standard --theme manifold --post 1 --bloom 2 --shot b.ppm
                                 # run-only; console `post [on|off]` and `set bloomScale 0..4` persist
./build/dev/src/gui/endspielzero_gui torus --geometry --theme manifold --post 0 \
                                 --script 'orbit 1.2 -0.35' --shot floor.ppm
                                 # floor-glow A/B: repeat with --post 1; both paths dither the glow
                                 # console `script orbit 1.2 -0.35` reaches the same camera
./build/dev/src/gui/endspielzero_gui standard --theme manifold --boot-t 0.7 --shot boot.ppm
                                 # the board mid power-on (0..1.8 s); console `boot` replays it live
./build/dev/src/gui/endspielzero_gui standard --theme manifold --script "$MATE" --end-t 0.7 --shot e.ppm
                                 # the game-end power-down 0.7 s in (console `endfx win|draw|off`);
                                 # LEDs hold by ~9 s, pieces shut down one by one, winner king last;
                                 # --end-t 20 shows the standby LED; review keeps the position lit;
                                 # --check-t <s> likewise for the check ripple (console `ripple`)
./build/dev/src/gui/endspielzero_gui standard --screen menu --from pause --transition-t 0.4 --shot move.ppm
                                 # a screen move 0.4 s in (console `transition <from> <to>`; any key skips it)
./build/dev/src/gui/endspielzero_gui standard --script $'click e2\nclick e4' --event-t 0.1 --shot hudfx.ppm
                                 # HUD turn flip + new ledger row 0.1 s in (console `hudfx [turn|move|think]`);
                                 # --think-t <s> shows the engine-thinking dots, --check-t the CHECK spike
./build/dev/src/gui/endspielzero_gui standard --script "$MATE" --result --end-t 9 --shot result.ppm
                                 # the finished result panel; console `result` opens it immediately,
                                 # Esc collapses to RESULT, REMATCH resets/boots, MENU leaves
./build/dev/src/gui/endspielzero_gui standard --script "$MATE" --review 2 --end-t 9 --shot review.ppm
                                 # review frame: the position after ply 2 (console `review [<ply>|off]`;
                                 # REVIEW on the result panel; Left/Right/Home/End, Esc leaves)
./build/dev/src/gui/endspielzero_gui standard --theme manifold --visual-time 0.75 --shot holo.ppm
                                 # explicit presentation seconds for hologram capture
./build/dev/src/gui/endspielzero_gui standard --shot o.ppm --matte          # material-free A/B capture
./build/dev/src/gui/endspielzero_gui standard --screen welcome --ui-scale 3 --shot o.ppm # exact scale
./build/dev/src/gui/endspielzero_gui standard --ui-auto --height 1080 --shot auto.ppm # 1.5x HUD
                                 # captures default to auto off; `set guiScaleAuto false` disables
                                 # interactive auto; `set guiScale 1.25` is its multiplier
                                 # `--hud-framing 0` / `set hudFraming false` restores full framing
./build/dev/src/gui/endspielzero_gui standard --script $'click e2\nclick e4\nclick d7\nclick d5\nclick e4\nclick d5' \
                                 --capture-t 0.175 --shot tray.ppm # newest capture half scanned on
./build/dev/src/gui/endspielzero_gui standard --shot o.ppm --screen designer --dims 4
./build/dev/src/gui/endspielzero_gui torus --shot o.ppm --geometry        # the board as its shape
./build/dev/src/gui/endspielzero_gui klein --seam-hover file --shot seam.ppm # pin a legend hover
                                 # console `seamhover <axis>|off`; mouse over a swatch or label
./build/dev/src/gui/endspielzero_gui torus --shot o.ppm --geometry --evert 1  # ...turned inside out
./build/dev/src/gui/endspielzero_gui torus --shot o.ppm --geometry --slide 2.5  # ...slid round it
./build/dev/src/gui/endspielzero_gui torus --shot o.ppm --geometry --ghost 0.4  # ...translucent, you see through it
./build/dev/src/gui/endspielzero_gui torus --shot o.ppm --geometry --formed 0.5  # ...half-way formed
./build/dev/src/gui/endspielzero_gui klein --shot o.ppm --geometry --piece-cylinders  # icon-faced pucks
./build/dev/src/gui/endspielzero_gui torus --shot o.ppm --flat             # the 2D token view
./build/dev/src/gui/endspielzero_gui torus --shot o.ppm --adjacent  # M22.2 the tiled view, one ring (M26.1)
                                 # (also --flat, --lab 1, --vr 1; --adjacent-amount 0..1; console adjacent)
./build/dev/src/gui/endspielzero_gui standard --theme manifold --lab 1 --room-light 2 --focus 1 --deploy-t 4 \
                                 --cam-eye 1.4,-0.3,1.6 --cam-aim 1.0,1.0,0.7 --cam-fov 70 --shot r.ppm
                                 # M26.8 capture cameras (lab metres): --cam-eye/--cam-aim, or --cam-follow x,y,z /
                                 # --cam-tool x,y,z (an offset from the robot's grip, in the lab or in the gripper's frame)
./build/dev/src/gui/endspielzero_gui standard --lab 0 --board-eye 4,-1.5,1.3 --board-aim 4,0,0.5 --cinema --shot k.ppm
                                 # M28 a piece close-up: the camera in board cells (a1 at the origin, z up);
                                 # --figurines 0|1 the generated bodies (default on) or the old primitives; --pieces-dir DIR
                                 # --lod auto|software|gpu|full the level-of-detail profile (M28b; auto = by
                                 # device type); --bench-frame N prints the device and profile it measured,
                                 # and how the frame divides between the renderer and the capture readback
tools/figurines.py               # M28 regenerate assets/pieces/*.toml (deterministic; --check for staleness)
tools/figurine_sheet.py --gui build/dev/src/gui/endspielzero_gui --out out/m28/after   # the contact sheets
                                 # (--distance 6.25 --zoom 4: the pieces at the game's 64 px, crops blown up 4x)
```

**A build directory remembers which shell configured it.** One configured under
`.#gfx` will not build under the plain shell - the Vulkan and SDL headers are gone.
Use `.#gfx` for anything touching the renderer, the interface or the GUI.

`--shot` renders one frame - board, rails, ledger, everything - to an image with **no
display required**, and exits nonzero if the Vulkan validation layers said anything. It
is how the interface gets reviewed, and `ctest -R gui-frame` runs it.

The CLI is the fastest way to inspect anything: `info` prints a variant's axes,
geometry and canonicalised atoms; `board` renders N-D boards as labelled slices;
`divide <n>` splits perft by first move.

## Testing what you touched

`ctest --preset dev` is the whole fast suite, but it rebuilds and runs the ~4-minute
property sweep and the perft counts. Those are for engine changes; a colour or a camera
should not wait on them. Run only the tags a change can reach:

| Changed | Run |
|---|---|
| `src/view` (camera, layout, seams, move anim/camera) | `tools/test.sh --build view` |
| `src/render` (deco, overtures, UI, board renderer) | `tools/test.sh --build render` |
| `src/app` (shell, session, settings, overture player) | `tools/test.sh --build app` |
| `src/io`, `src/game`, `src/rules`, `src/variant` | `tools/test.sh --build io game rules variant` |
| `src/pieces`, `src/movegen`, `src/geometry`, `src/position` | `ctest --preset dev` (the property/perft sweep lives here) |
| anything in `src/base`, `src/space`, `src/diag` | `ctest --preset dev`, then `nix flake check` |
| a golden change | `ctest --preset dev -L golden` |

`tools/test.sh --build <tag...>` builds first and then runs the Catch2 tags directly, so
the binary tested is the one just compiled - a stale binary is how a wrong change looks
green. `tools/test.sh quick` is every fast label (`unit render golden arch`);
`tools/test.sh all` is exactly `ctest --preset dev`. The tags are `[base]`, `[space]`,
`[geometry]`, `[pieces]`, `[variant]`, `[position]`, `[rules]`, `[movegen]`, `[view]`,
`[temporal]`, `[game]`, `[io]`, `[app]`, `[net]`, `[render]`, plus `[dims]`, `[variants]`
and `[golden]` for the cross-cutting N-D files. Before a commit, the format and arch
checks still run (`tools/precommit.sh`); `nix flake check` is the release gate, never the
inner loop.

## The rules (non-negotiable)

1. **Test first.** No production line before a failing test names the behaviour.
2. **Green before next step.** A red suite blocks all forward motion — not just
   the next milestone, the next step.
3. **Never "update" a golden to make a build pass.** Investigate.
4. **The naive oracle in `tests/oracle/` is sacred.** Every optimisation is proven
   equal to it by differential test. See ADR-0009.
5. **No floats in `endspielzero_base` or `endspielzero_core`.** Determinism. Enforced by a test.
6. **No allocation in movegen.** Enforced by the allocation tripwire.
7. **Architectural decisions get an ADR.** Immutable once merged; supersede, never edit.
8. **Update this file in the same commit** as anything that changes navigation or commands.
9. **Debug access.** Every important feature can be reached from the debug interface:
   a console command, or a `Settings` field (which `get`/`set` already reach). Where a
   feature must be captured or tested headlessly, it also gets a GUI command-line flag.
   Development-only presentation (the fps counter, unbuilt menu entries) is hidden by
   default and switched on from the console. Keep `DebugConsole::help()` and
   [`docs/debug-console.md`](docs/debug-console.md) in step with the code.

## Layer map — dependencies point strictly down (ARCH §1)

Each layer is a CMake target linking only to lower layers, so a violation is a
**link error**, not a review comment.

| Layer | Dir | Holds |
|---|---|---|
| L110 | `src/cli` | the scriptable command-line front end |
| L110 | `src/gui` | the playable window's main loop (exe only) |
| L100 | `src/render` | Vulkan, offscreen target, instanced renderer, piece meshes, ImGui panels, variant overtures |
| L105 | `src/net` | the multiplayer front end: framed protocol, in-process and TCP transports, fault injector, authoritative server, thin client |
| L95 | `src/app` | screens, settings, interaction: actions in, snapshot out |
| L93 | `src/audio` | SDL3 sound: procedurally synthesised SFX and a device stream, silent when no device is present (M18.5) |
| L90 | `src/io` | variant TOML loader, notation, FEN-N, ASCII board, replay |
| L80 | `src/game` | history, undo, adjudication, repetition, clocks |
| L70 | `src/temporal` | turn/timeline axes, present, branching (M6) |
| L60 | `src/view` | N-D projection, camera, picking, snapshots, the theme |
| L50 | `src/movegen` | expansion, ray walk, staged gen, legality, perft |
| L40 | `src/position` | cells, occupancy, field columns, hash, make/unmake |
| L30/35 | `src/pieces`, `src/variant` | vector-move algebra, resolved `VariantSpec` |
| L25 | `src/assets` | authored content: a piece's body and flat icon, as integer vector data |
| L20 | `src/geometry` | identifications, transition group, transport |
| L10 | `src/space` | `DimSpec`, `Coord`, `Direction`, strides, `CellId` |
| L0/5 | `src/base`, `src/diag` | containers, arenas, `Result`, bitsets, RNG, Zobrist, tracing |

Levels must be unique; an arch test enforces it. `src/view` and above may use floating
point, the layers below may not - that boundary is the whole point of where `view` sits.

## Three representations of "a square" — get this right (ARCH §2)

- `Coord` (18 B POD, `(x,y,z,…)`) — **only** L9 IO and L10 UI and tests.
- `CellId` (`uint32`, flat lattice index) — **everything hot**. Movegen never
  decodes a coordinate.
- `DirId` (`uint16`, index into the variant's global direction table).

## Where to add what

| Task | Go to | Skill |
|---|---|---|
| Story, cutscene, campaign scenario, art, voice | the private sibling repo `ChessBox_Steam/` - **never this repo** | |
| New piece | `variants/*.toml` (data only) | `cb-new-piece` |
| New variant | `variants/`, goldens, `docs/variants/` | `cb-new-variant` |
| New topology | `variants/*.toml` geometry block | `cb-new-geometry` |
| New rule mechanic | `src/rules/` opcode + tests + docs table | `cb-new-effect` |
| A piece's look | `variants/*.toml` `shape` / `height` (data only) | `cb-new-piece` |
| UI colours | `src/view/theme.hpp` - two themes, one struct, no renderer changes | |
| UI panel treatment and action labels | `Theme::panelStyle`, `monoLabels` and `interfaceRule`; `widgets::panelCorners` in `src/render/ui_widgets.cpp` and `Ui::actionFont` in `src/render/ui.cpp`. Settings → Looks → Theme selects the whole look, including the backdrop | |
| Ambient background (drifting shapes or a perspective grid floor) | `Theme::backdrop` in `src/view/theme.hpp`, dispatched by `DepthField::draw` in `src/render/deco.cpp`; the same field draws behind menus and behind the board | |
| A surface's material (wood, metal, glass, crystal, glow) | `Theme::materials` + `shaderMaterial` in `src/render/board_renderer.cpp` + the dispatch in `src/render/shaders/board.frag`; see ADR-0021, ADR-0022 and ADR-0023; `--visual-time` samples hologram light | |
| LCD panel interference and colour response | `panelSignal` in `src/render/board_renderer.cpp` / `src/render/shaders/board.frag`; `PanelResponse::prepare`/`apply` in `src/render/panel_response.cpp` owns interactive colour history and explicit time. The GUI checks `Session::presentationEpoch` after UI/request handling; independent CLI captures remain settled. See ADR-0024 and `docs/plan/M23.8-led-ambient-and-response.md`. M23.9 (`docs/plan/M23.9-manifold-emission-and-handoff.md`): emission/aliveness in `board.frag` with the C++ mirror `render/panel_alive.*`; board-centred backdrop and far stars in `backdrop.frag` via `projectBoardGlow` (`render/board_glow.*`); projector handoff and heat via `view::handoffState` (`view/move_anim.*`); one `BoardOptions::presentationIntensity` scalar. Optional user-selectable ideas: [`visual_ideas.md`](visual_ideas.md). | |
| A sound effect | `src/audio/audio.hpp` - add a `Sound` and its synthesis, then one `audio::play` at the event site | |
| A flat piece icon | `src/render/piece_icon.cpp` - polygon tables, two styles | |
| An in-game control's icon (M29: the dock, the review dock, the trailer and watch docks, the result panel, the pause commands, the tutor coach's HINT / SKIP / NEXT / REPLAY) | Data, not code: `tools/gen_icons.py` writes `assets/icons/controls.toml` (24-unit grid, 2-unit safe area, 2-unit stroke and 1.25 detail, round caps and joins, `when = "lit"`/`"idle"` paths for a toggle's two pictures) - edit the script and rerun it. `io::loadIconSet` parses, `render::ControlIcons` flattens (`src/render/control_icons.*`, with the raster and overlap the design tests use), `widgets::iconButton` draws one over the ordinary button plate with the word as its fallback and the control's name as a tooltip, `Ui::controlButton` is every control (the trailer's SHAPE / INVERT / GHOST / PIECES included) and `Ui::controlRect` finds one by its unchanged automation name. The neural look backs the dock alone with `widgets::implantScrim`, a soft dim with no edge. `set control_icons false` brings the words back; `--ui-click hover:x,y` / `hold:x,y` capture the states. See `docs/plan/M29-icons.md` | |
| An authored piece body or icon | `src/assets/piece_model.cpp`; the designers are `src/render/ui_designer.cpp` | |
| The shipped figurines (M28): how a pawn, knight, bishop, rook, queen, king, unicorn or backward pawn looks | `tools/figurines.py` writes `assets/pieces/<archetype>.toml` (a `PieceModel` in the `[piece.body]` form, `scale`/`smooth`/`round` are the M28 fields); `io::loadFigurines`, `render::Figurines`, `MeshLibrary::build(custom, figurines)`, `assembleModel` (`smoothShade`, lofted `prism`); `BoardRenderer::setFigurines`; four levels of detail per `PieceModel` shape (`lodModel`, `lodFor`, `kLodPixels`, `lodsPayFor` - only a smooth or 24+-segment body gets them, a legacy body is drawn as authored - `MeshLibrary::lodRange`, the per-batch counting-sort partition in `BoardRenderer::record`); a smooth lathe is smooth round its axis at any segment count (`smoothShade`'s profile-plane crease test); M28b: the thresholds are a `render::LodProfile` chosen by the device type (`lodProfileFor(VkPhysicalDeviceType)`, `VulkanContext::deviceType`; lavapipe keeps `kLodPixels`, a GPU gets `kLodPixelsGpu`), `BoardRenderer::setLodProfile` pins one, console `lod`, CLI `--lod`; setting/console `figurines`, CLI `--figurines`, `--board-eye`/`--board-aim`; `tests/render/test_figurines.cpp` (watertight, budget, footprint, fused, silhouettes, profiles); `tests/data/variants/figurine_body.toml` carries the knight inline so `ctest gui-figurines` opens it in the designer's BODY tab (refresh it from `wedge.toml` when the knight changes). See `docs/plan/M28-figurines.md` and `docs/plan/M28b-figurines-followup.md` | |
| HUD scaling, panel anchors and camera safe area | `render::autoUiFactor`, `stageRect`, `dockLayout` in `src/render/hud_layout.*`; `Session::setFramingArea` feeds `frameOn` and `easeFrameOn`; the full render/picking viewport stays unchanged. See `docs/plan/M23.11-ui-finish.md` section 1 | |
| Seam-legend hover | `view::SeamLegendEntry::screenAxis` identifies the drawn axis; `Ui::seamHover` feeds `BoardOptions::seamHighlightAxis` for flat and surface rails. `Session::seamHoverPin` is the console/CLI presentation pin. See `docs/plan/M23.12-seam-hover-and-hologram-shutdown.md` section 1 | |
| Game-end projector shutdown and undo restore | `view::shutdownStarts`, `hologramShutdown` and `hologramUnshutdown` in `src/view/game_end_fx.*`; `render::applyBoardFx` composes them and `BoardRenderer::buildStandbyLed` places the flat slab's standby light. `endfx` / `--end-t 20` reaches the shutdown; review masks it. See `docs/plan/M23.12-seam-hover-and-hologram-shutdown.md` section 2 | |
| Game status / recent-move text | `Ui::buildGameHud` and the measured `drawHudText` overlay in `src/render/ui.cpp` (panels via `widgets::hudPanel`, M23.10 section 7; captured trays from `app::capturedBySide`); size current rows before `Begin`, so first replay frames agree with settled frames. See `docs/plan/M23.5-capture-hud-refresh.md` | |
| Keyboard ownership between the game and interface | `Ui::create`, `Ui::processEvent`/`capturesKeyboard` and `updateKeyboardNavigation` in `src/render/ui.cpp`; idle navigation passes shortcuts, active widgets/text/modal choices capture them, and hot-seat/trailer keys disable HUD navigation. See `docs/plan/M23.6-game-keyboard-shortcuts.md` | |
| A menu control's animation | `Theme::liveControls`, `Ui::setVisualTime` and `widgets::rowControl` in `src/render/ui_widgets.cpp`; manifold plates glitch only on hover/focus, using explicit presentation seconds. `menuEntry` bounds rows and `actionPairLayout` measures responsive footers in `ui_menus.cpp`. See `docs/plan/M23.7-manifold-glitch-controls.md` | |
| The static menu lab and its OBJ props | `assets/lab/lab.toml`, `io::parseLabDoc` / `loadLabDoc` in `src/io/lab_doc.*`, `io::parseObj` in `src/io/obj_mesh.*`, `render::LabScene` in `src/render/lab_scene.*` and `BoardRenderer::addLabMeshes`; `labScene`, console `lab [on\|off]`, `--lab 0\|1` and `--station <name>`. See `docs/plan/M24.1-lab-kit-and-room.md` | |
| Menu station flights and object salience | `view::blendCamera`, `rigEase`, `rigMoveSeconds` and `rigAngularSpeed` in `src/view/rig_move.*`; `Ui::labCamera`, `hologramRequest` and `salience` share `enter_` with `ScreenMove::Station`. `stationFor` / `focusFor` in `src/gui/main.cpp` map screens; `LabPart::focus` drives positive `panelSignal[2]` on room materials. Console `station <name>\|off`, `salience <focus>\|off`; `--from` / `--transition-t`, or `--clip --t0/--t1`, preview moves. See `docs/plan/M24.4a-stations-and-camera-moves.md`. Every `[[station]]` is a standing eye (1.45–1.75 m, ≥ 0.25 m clear of furniture footprints); the wall subject hangs at `render::wallHologramCentre` (`kWallHologramDropMetres`, tilt `kWallSubjectTiltDegrees`) so the Library looks down on it. See `docs/plan/M24.4e-standing-stations.md` | |
| The lab neural interface (menus, game HUD, pause and Editor) | `view::implantTheme` in `src/view/theme.hpp`, pure timing in `src/view/implant_fx.*`, `Ui::implantRecords` / `toolRects`, and `render::ImplantLayer` with `implant.frag`. `main.cpp` keeps the renderer's hardware palette and enables the composite for every lab screen. `Ui::recordImplantWindows` covers HUD windows and popups; the debug console keeps its tool bypass. `app::NeuralHeartbeat` tracks game tension; `view::heartbeatRate` / `HeartbeatPhase` integrate a continuous 60–110 BPM rhythm (M25.1). Editor uses the standing `editor` station, and `editorPreviewScene` feeds the bench hologram with projected-quad picking. Console `implant [on\|off]`, `heartbeat [on\|off]`; CLI `--implant 0\|1`, `--panel-t <seconds>`, `--heartbeat 0\|1`; `--from editor` previews the return flight. M24.4c living vision: `view/living_vision.*` (warp, gaze, focus), `[[gaze]]` in `lab.toml`, `dof.frag`, console `living`/`tremor`/`wander`/`gaze`/`warp`, CLI `--living`/`--gaze-*`/`--warp`; see `docs/plan/M24.4c-living-vision.md`. M24.4d calm eyes: the camera never follows the gaze; `GazeState::daydream` after `kIdleBeforeWander` (10 s) defocuses the room (`DepthOfField::floorPx` + spot in `dof.frag`) and softens the panel (`ImplantParams::daydream`); CLI `--daydream-t <s>`/`--daydream-wake <s>`; see `docs/plan/M24.4d-calm-eyes.md`. M25.7: the board is never defocused while a game is played (`boardStaysSharp` in `main.cpp` gates the DoF and the pause blur); only menus blur; `Shell::boardIsReal` / `Ui::setUnrealBoard` make leaving the trailer a cut, not a stow. See `docs/plan/M24.4b-implant-layer.md` | |
| The bench and wall projectors, and the library rack slides | `render::Hologram` and builders in `src/render/projector_hologram.*`; `Ui::hologramRequest` owns the subject and `refreshOvertureCache` serves both flat and lab paths. `InstanceSet::holo` / `holoTokens` draw opaque, `holoBeam` blends. `panelSignal[2] = -1` enables material-4 instance opacity, preserving board flourishes. Console `projector [on\|off]`, CLI `--projector 0\|1` and `--overture-t 0..1`. See `docs/plan/M24.3-projector-holograms.md` and `docs/plan/M24.4c-living-vision.md` steps 0–0b. `HologramRequest::projector` selects the lens; `HologramPlacement::wallSubject` fits the wall preview to visible geometry and tips flat subjects toward the viewer (see `docs/plan/M24.4c-3d-fix.md`); `Ui::rackSlides` feeds `LabScene::appendTo`, with counts from `view::rackSlabCount` and timing from `slabSlide`. | |
| Games in the lab: slab deploy and stow, focus mode, wall fade | `view::placeLayout`, `mastGroups`, `slabDeploy`, `clampOrbitDistance`, `wallFade` in `src/view/rig_deploy.*` (pure); `render::rigLayout`, `rigPoses`, `appendRig`, `carryBoard` (the board rides its travelling slab, render-only) in `src/render/lab_rig.*`; `LabScene::appendTo(..., LabDraw)` / `appendCopy`; `[deploy]` in `lab.toml`. `ScreenMove::Deploy`/`Stow` (`Ui::setRigMoves`, `rigMove`), `FxTimeline::holdBootUntil`; `labGame`, `rigFrame`, `drawLabGame`, `rigFlightCamera` in `src/gui/main.cpp`. The board stays in board space; the lab is placed around it. M24.9 centres 2-D shape carriers with `render::shapeRigPlacements`, grows lab framing with `labStageArea`, and keeps flights clear with `render::rigFlightCamera` / `clearOfSlabs`. M25.3 weight and flat-only rack moves: the heavy slab path (`kSlabTakeUpEnd` … `kSlabLockSeconds`, swing, settle) in `view::slabDeploy`; `deployFormGate` / `stowFormGate` / `relayoutFormGate` / `stowLead` gate `geometryFormed` through `FormGate` in `main.cpp`, `Relayout::lead` delays a relayout while the shape unforms, and `carryBoard` / `carryRelayout` carry the surface mesh. M25.3b overlaps the motion phases, caps physical speed/acceleration and caches long relayout rack-path timing in `Relayout::timeScale`; `tests/rig_timing.cmake` derives GUI capture ages from the shared clocks. M26.5 moves the machine to the floor: a wheeled carriage (`SlabPose::base`, `head`, `clampGrip`, `roll`, `view::kCarriage*`) rolls under the board, a telescoping column rises to a mount head under the slab and an articulated clamp draws it from the bay; `[deploy] floor_z` and the `rig.carriage.*` / `rig.column.*` templates. See `docs/plan/M24.5-deploy-and-stow.md`, `docs/plan/M24.9-rig-polish.md`, `docs/plan/M25-neural-handoff.md` (M25.3/M25.3b) and `docs/plan/M26-adjacent-v2-and-floor-carriage.md` (M26.5) | |
| Neural VR when a game exceeds the rack capacity | `view::needsVr`, `vrEnter`, `vrLeave`, `vrBlink`, `VrSwitch` and `vrRelayoutPlacements` in `src/view/neural_vr.*`; `render::rackBayCount`, `vrStandIn`, `appendNeuralCode`, `carryVr`, `vrPictureCamera` in `src/render/neural_vr.*`. `VrTrack` / `vrFrame` in `src/gui/main.cpp` select the physical rig, stand-in handoff, floating hologram boards or front-on implant picture. `BoardOptions::vrLight` removes hardware, `lucidHorizon` selects the floor/sky in `backdrop.frag`; wake eyelids and implant handshake are reused. Console `vr on\|off\|auto\|status`; CLI `--vr 0\|1`, `--vr-t <s>` (enter), `--stow-t <s>` (leave), `--flat` (picture), with `--lab 1`. M25.6: `render::vrLightColor` lifts lattice tiles and shape patches alike, `appendVrBridges` draws quiet streaks (`kVrBridgeWidth`/`Share`/`Far`, depth fade from the eye), and `vrCarriesLayout` keeps a drawn shape out of the layout glide and its bridges. M25.7: `view::canAddSlabs` (a temporal or multiverse axis) puts such a variant (5D) in VR from the start; `needsVr(variant, cfg)` includes it. See `docs/plan/M25-neural-handoff.md` (M25.5, M25.6, M25.7) | |
| The flexible skin of a lab game on a 2-D shape | `SurfacePose::flex`, `FlexTile`, `flexFractions` and `PlaySurface::flexTiles` in `src/render/play_surface.*` sample the smooth joined sheet; `flexBlend`, `slabBackFade` and `skinHold` in `src/render/slab_skin.*` lift it from the slab and join it to the yoke at one point. `BoardRenderer::buildInstances` draws material seams and preserves LED signals, seam latches and the Klein light band. `appendSkinFrame` / `drawLabGame` in `src/gui/main.cpp` remove ribs and fade the slab back; `appendRig` draws round yokes and bevelled rails. Flat retains the M24.5b slab (`SurfacePose::skin`); lab-off and `--skin 0` retain the plain bent board. Console `skin`, `stretch`, `latch`; CLI `--skin`, `--formed`, `--latch-t`. See `docs/plan/M25-neural-handoff.md` (M25.4) and `docs/plan/M24.5b-slab-skin.md` | |
| The robot (M26.8; replaces M26.5a's carriage): one wheeled robot (M26.5b: the lab's only one, carrying every slab of a layout: the jaws hold group 0's lowest slab, every other slab hangs on a telescoping bracket of its palm head, `view::bracketOf`; bridges are fed from them by `render::bridgeFeeds`) docks on the pad at the rack's foot, rolls to the rack, reaches in with a 2-link arm, closes jaws on the slab's handle (a tab under its back edge), tows it out and seats it on the wrist's mount plates | `view::planRobot`/`robotPose`/`solveArm` in `src/view/robot.*` (pure: IK with joint limits, a chassis ground track, all a function of `SlabPose::pathTime`); `render::appendRobot`/`appendDockedRobot` in `src/render/robot_draw.*`, `rigRobots`/`RigLayout::robots` in `lab_rig.*`; `[deploy] robot_dock/robot_heading`, `rig.robot.*` templates, `dock.*` and `magazine.slab.N.tab` parts in `lab.toml`. M35: a physical relayout (up to the rack's eight slabs, no slab arriving or leaving) takes at most 15 s - `stageRelayout` in `lab_rig.cpp` puts the jaws on one slab (`Relayout::steps`, `RigLayout::head`/`headOf`) while the others ride their rods and move at once, each when its way is clear and its rod in range (`Relayout::startAt`), else carries them one at a time; a slab set down beyond the rods' range (`view::kBracketMaxMetres`) stands on a floor post (`Bracket::stand`, `Relayout::posts`, `RigLayout::stand`), fully down before its rod lets go, and every handover (jaws/rod/post) shares a frame (`Bracket::held`, `kOverlapSeconds`); relayout speed `view::kRelayoutPeak*`, the slabs' clip order `bracketSlots`. M35 round 1: where no one lead reaches every slab (`hyper4_8x8`'s wide row) the jaws take the change in rounds (`rounds` in `stageRelayout`; the empty hand `view::relayoutHandSeconds`), a plan is kept only if the arm clears every slab it does not hold (`armClearance`), and a raised hand stands back so the elbow is behind the grip (`trackedStandoff` in `src/view/robot.cpp`); a view that adds or removes slabs on the rack takes the game into VR instead (`view::changesSlabCount`, `VrTrack::rackSlabs` in `main.cpp`). M32 polish: the finer model is all in `render::appendRobot` (`src/render/robot_draw.cpp`) from the `rig.robot.*` templates in `lab.toml` (bumper skirt, seams, fenders, round-shouldered tyres with caps and bolts, struts, a bearing ring, a tapered pedestal and upper arm, actuator housings and caps, two hose runs, a sensor head with a lens and an eye, fingers with rubber pads, a gripper lamp); the lab kit gained three closed unit shapes for it, `LabShape::Sphere`/`Taper`/`Torus` (`buildLab` in `piece_mesh.cpp`, `io::LabMesh` in the same order, `mesh = "sphere" | "taper" | "torus"`); natural motion is pure in `view::robotPose`: `RobotPose::leanPitch/leanRoll` (a damped spring on the chassis' own acceleration, `Track::ride`, faded out before the lock; drawn on the body alone), `headAt`/`look` (the head leads the hand to the handle by `kRobotLookLead`, then watches the grip), `squeeze` (the pads press home after the jaws close, `kRobotSqueezeSeconds`) and `view::robotIdle(seconds)` (the eye's breath and the head's scan at the dock; `appendRig`/`appendDockedRobot` take the presentation clock). See `docs/plan/M26.8-robot-arm.md`, `docs/plan/M35-relayout-15s.md` and `docs/plan/M32-robot-polish.md` | |
| The multi-slab carriage: racks, departures, relayouts, 5D arrivals and cables, light bridges, stacked shape views as light (M26.5a puts every group on a floor carriage; M26.5b adds the shared bracket head) | `spacingHolds`, `routeGroups`, `departureOrder`, `slabRelayout`, `matchSlabs`, `cablePoints`, `layoutFits` in `src/view/rig_deploy.*`; `lightBridges`, `bridgeRide` in `src/view/light_bridge.*` (`MoveAnimation::setBridge`, `Session::setLightBridges`); `rigLayoutAfter`, `relayoutOf`, `relayoutFrame`, `carryRelayout`, `relayoutBootAge`, `appendBridges`, `rigCables`/`appendCables`, `parkHigh`, `appendStandby` in `src/render/lab_rig.*`; `BoardFxState::cellBootAge`, `BoardOptions::stackedLight`; `RigTrack`/`trackLayout`, `applySlabBoot`, `stackedShapeView` in `src/gui/main.cpp`. See `docs/plan/M24.6-multi-slab-gantry.md` | |
| The lab's practical lights and night sky | `io::LabDoc::lights` in `assets/lab/lab.toml`, `render::labLightBlock` / `lightFalloff` / `spotFactor` in `src/render/lab_light.*`, per-frame uniform binding 1 in `BoardRenderer`, and material `sky` (id 8) in `board.frag`. `roomLight` / `--room-light` scales room lights only; `lights` dumps the loaded list; `--station sky` looks upward. See `docs/plan/M24.2-lab-lights.md` | |
| The launch waking-up sequence (eyelids, blinks, implant handshake) | `view::wakeState` in `src/view/wake.*`; `PostWake` in the post composite (`post_composite.frag`), the handshake in `implant.frag` (`ImplantParams::handshake`/`menuFade`), `stepWake` in `src/gui/main.cpp`; setting `wakeOnLaunch`, CLI `--wake 0\|1`/`--wake-t`/`--handshake-t`, console `wake`/`handshake`. See `docs/plan/M24.7-waking-up.md` | |
| The tiled view (adjacent boards through glued edges) | `view::adjacentCopies`, `copyPlacement`, `sourceCell` in `src/view/adjacent.*` (M22.1, pure); the shared drawing rules `adjacentDrawn`, `fitAdjacent`, `adjacentTokens` there too (M22.2). It is exactly one ring (`kAdjacentRings`, M26.1), so there is no ring count to choose. M26.4 the copies are a **projection thrown by the main board**: `boardEdge`/`edgeDistance`/`projectionStrength`/`copyStrength` give every copy cell its own strength (strongest where it touches the board, weakest at a diagonal copy's far corner), `projectionMask` is the projector's aperture - nothing of a copy is drawn over the main board, so the copies grow out of its edge - `projectedLight` is the identity (M26.7b: I(d) = 1/(1+(d/3)^2) multiplies the cue's own colour once, `projectedInk` for the flat tokens), and the cells and pieces are drawn with `Material::Projected` (id 9, the lab hologram's light model in `board.frag` with a coarse deep per-cell raster, a cell rim, a fringe and drifting noise, calm = static) - never the LED panel, wood, metal or glass - while VR keeps its hologram light. `BoardRenderer::buildInstances` emits the copies into `InstanceSet::adjacent` (blended after the opaque board; lab carry and VR glide include it), the flat tokens are drawn in `Ui::buildGameHud`. `Settings::showAdjacent` (saved as `adjacent_boards`, M22.3) and the transient `adjacentFormed`; the dock's ADJ button (`render::adjacentButton`, lit while on, greyed on the shape) and a Settings -> BOARD checkbox; console `adjacent [on\|off\|status]`, CLI `--adjacent`, `--adjacent-amount A`. Picking and hover (M22.5): `Session::pick` / `setAdjacent` (`AdjacentView`) test the copies and return the source cell, `Session::setHover(..., copyU, copyV)` names the copy under the pointer (for picking only: the hover is drawn on every copy, `fillFor`), `Settings::adjacentPick` (`adjacent_pick`) ignores copies for picking, script `hover <cell> copy <u> <v>`; the front end feeds `setAdjacent` each frame from `adjacentDrawn`. Arrival (M26.4): `adjacentReveal` and `copyPlacement(..., amount)` grow the copies out of the board's edges (offset 0 at the start, never beyond home), `arrivingTokens` carries the warming strength, eased by `advanceAdjacentReveal` in `main.cpp` at the SHAPE morph's pace; `Settings::adjacentLeaving` keeps leaving copies drawn; `adjacentFarZ` widens `boardCamera`'s far plane while the copies are drawn. Legal moves through the seams (M26.3): `Session::refreshCopyHighlights` walks each selected move's traced path with `view::tiledPath` (which folds its portal steps and places the route in the plane, `view::copyLocalCell`/`copyHighlighted`); the renderer marks the reached copy's cell (`BoardOptions::adjacentHighlights`) and `MoveAnimation::routePlacements` draws the flight there with no portal, with the landing cross-fading through `view::tiledHandover` / `Session::tiledLanding`; `syncAdjacent` in `main.cpp` feeds `setAdjacent` from every capture path as well as the frame loop. See `docs/plan/M22-adjacent-boards.md` and `docs/plan/M26-adjacent-v2-and-floor-carriage.md` | |
| A board arriving or going home (the views folding before a stow, and every deploy landing flat) | `view::stowFoldSeconds`, `stowLead` and `stowShutdownProgress` in `src/view/rig_deploy.*`; the fold is fixed in `Ui::build`'s Stow branch (`src/render/ui.cpp`), which also clears `showAdjacent`/`geometryView`, and carried as `Ui::RigMove::fold` / `render::RigFlight::fold` so the shutdown, the camera and the slabs wait for it. `Shell::startGame` (`src/app/shell.cpp`) clears the shape and tiled views so a board always arrives flat. See `docs/plan/M26-adjacent-v2-and-floor-carriage.md` (M26.2), `tests/render/test_rig_fold.cpp` | |
| M27 visual polish: lab glass, the heartbeat in the panels, the check wave across ADJ copies, INITIAL's 2D/3D | Glass: `kLabGlassMaterial` (3.5) in `board_renderer.hpp`, the blended pass in `BoardRenderer::draw` (far to near, after the opaque lab), `glassAlpha` in `board.frag`; `Settings::labGlass`, console `glass [on\|off]`, CLI `--glass 0\|1\|hide`. Heartbeat: the panel block in `implant.frag` (brightening and halo by the beat's excess, none in the outer 4% of the frame). Check wave on copies: `view::planeSteps` (`check_ripple.*`), each drawn copy cell owns an effect record (`InstanceSet::adjacentFx`, filled by `fillCopyFx` in `board_fx.cpp`) so its wave distance is the king-step distance on the tiled plane. INITIAL: `Session::markInitialFlatView` / `atInitialView` include 2D/3D. The INITIAL button is on every board, 2-D included (`--flat` marks the flat view as the initial one). Ledger rows: `render::ledgerRowText`. Pixel tests: `tests/check_m27_*.cmake` with `tests/ppm_region.cmake`. See `docs/plan/M27-visual-polish.md` | |
| A menu's decorative object | `src/render/deco.cpp` + `decoForScreen` | |
| How a menu object answers a drag | `Ui::updateObjectDrag`; the turn is an offset on the object's own animation | |
| The trailer's camera (calm sway, follow, authored keyframes, edit mode) | `Shell::trailerCamera`/`setTrailerEditing` in `src/app/shell.cpp`, `view::steadySway`, the panel in `Ui::buildTrailerEditRows`. Never write the trailer's camera into `Settings`. See `docs/plan/M13-overtures.md` (2026-10-16) | |
| A variant's library animation | `src/render/overture_scene.cpp`; which one, and its cycle, in `src/app/overture.cpp` | |
| A variant with no bespoke overture | nothing - it gets `derivedOvertureScene` from its geometry (`app::overtureSignature`), keyed by `SurfaceKind`, never its name. See `docs/overtures.md` |
| Playing on the shape (a glued 2-D board warped to its surface, or a `torus3d`/`hyper4` authored shape) | `render::PlaySurface` in `src/render/play_surface.cpp` - seats, frames, sizes, tiles and picking, all off one sampling; the D>=3 shapes come from `playShapePosition` in `src/render/overture_scene.cpp`. `BoardRenderer::buildInstances` draws them. The camera frames a shape on its own points, not its padded box (`PlaySurface::framePoints`, `Session::frameOnPoints`/`easeFrameOnPoints`, `view::OrbitCamera::framePoints`, M31.7), so a doughnut fills its stage. The mode is `Settings::geometryView`, offered only where `render::hasPlaySurface`; `Settings::geometryEvert` is the pose. See ADR-0019 and `docs/plan/M17.12-shapes-above-two-dimensions.md` | |
| The tutorial / onboarding (M14, M30/M31): the hub, the lesson cards, the coach, the hints | The hub and the cards are `Screen::Welcome` (`Ui::buildWelcome` in `src/render/ui_menus.cpp`; card mode when `Shell::cardLevel()` is set, with the lesson's variant overture on the bench or deco; hub rows call `Shell::showCard`, START `startLevel`, Esc `back()` = the hub); the lessons are `assets/tutorial/levels/NN-<id>.toml` (`io::parseTutorialLevel`/`loadTutorialLevels`, `app::validateLevel`), the judge `app::Tutorial` (`src/app/tutorial.*`) driven by `Shell::advanceTutorial`, progress in `Settings::tutorialDone/Skipped/Last`, `Shell::continueLevel`. On screen: the coach `##tutor` in `Ui::buildGameHud` (`src/render/ui.cpp`, placed by `render::coachRect` in `hud_layout.*` (top centre, or docked under the status panel when the gap is narrow or the panel would reach below 30% of the screen's height, so the centred board keeps its room); HINT/SKIP, success card NEXT/REPLAY, drawn as M29 icons `hint`/`skip`/`next`/`reset` through `Ui::controlButton` (the `coachControl` lambda in `Ui::buildGameHud`); LIBRARY/LESSONS stay words; keys H, N/Enter; `render::coachWrongText`; restart/skip/next run after the frame is built), the dock ring (`Ui::dockRects_`, `Ui::tutorRing`; UNDO after a wrong move, the step's control at rung 2), RESET = `restartLevel`, the pause menu's Lessons row, no result panel for puzzle lessons (`Shell::tutorialSuppressesResult`). M31.6: lesson 12 is a `play` goal (the computer at level 1 as Black, complete after 16 plies, the game goes on; HINT there is `Session::startHintSearch`/`pollHintSearch`, a level-3 search on its own worker, lit through `setTutorFocus`); a curated hub row teaches its board (`Shell::rowLessons`/`startRow`/`rowEndsHere`, then `startRowGame`: the opening array against the computer for this session only, the success card's button reads PLAY A GAME); the main menu's Tutorial row has the first-run caption and focus while `Shell::offersTutorial()`; SURPRISE ME's caption is `Shell::lastSurprise()`; console `tutorial row <variant>`, CLI `--tutorial-done A,B`, `--tutorial-row <variant>` (to its last card) `--tutorial-row-game`; the first game's HINT is advisory (`TutorFocus::advisory`: the piece and cell are marked, nothing is picked up or forced). M31.7 acceptance: rung 3 in a stack of boards marks the target's whole board with the peek tint (`TutorFocus::board`, built in `Tutorial::applyHelp`) so a piece hidden by the stack is found; the hub's row 01 is `widgets::continueRow` (a short "Continue" row with the lesson in its caption), and a row label too long for its row steps down (`rowControl`, `widgets::fitTitleSize`); `Ui::coachBodyLines` is what the readability test counts; M31.7 round 1: the card's overture takes the lesson's variant even when `--overture-t` pins the progress (`OverturePlayer::showSubject`; `--tutorial-card` pins at 0.78), and a shape is framed by an exact perspective fit of its own points inside the stage (`OrbitCamera::framePoints(..., stageW, stageH)`, crowns only for seats facing the eye); the whole course is walked by `[acceptance]` tests (`tests/unit/app/test_tutor.cpp`, `tests/render/test_offscreen_render.cpp`) and `gui-tutorial-7` (`tests/check_tutorial_7.cmake`). Console `tutorial ...`; CLI `--tutorial <n\|id>` `--tutorial-step/-hint/-wrong/-solved` `--tutorial-card <n\|id>` `--coach 0\|1`; tests `gui-tutorial-3` .. `-6` (`tests/check_tutorial_N.cmake`, shared helpers in `tests/tutorial_common.cmake`). `assets/tutorial` ships in the package. See `docs/plan/M30-tutorial-levels.md` and `docs/plan/M14-onboarding.md` | |
| New module in a layer | that layer's dir + CMake edge + test + this table | `cb-new-module` |
| A decision | `docs/adr/` | `cb-adr` |
| Perft mismatch | bisect with `divide` against the oracle | `cb-perft-golden` |
| Performance work | `bench/baselines/` first, then the hot path | `cb-bench-baseline` |

Variants ship, all as data: `standard`, `cylinder`, `torus`, `mobius`, `klein`,
`mirrorbox`, `cube5` (3-D), `hyper4` (4-D), `torus3d`, `t6` (6-D torus), `atomic`,
`atomic_torus`, `mustcapture`, `charged`, and `5d` (turn and timeline axes). See
[`docs/variants/README.md`](docs/variants/README.md).

Skills live in `.claude/skills/` and are catalogued in
[`docs/plan/skills.md`](docs/plan/skills.md). Prefer them: the procedures are
long, multi-directory, and identical every time.

## Conventions

- C++23. `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`.
- Types `PascalCase`, functions `camelCase`, members `trailing_`, constants `kName`.
- SPDX header on every file: `// SPDX-License-Identifier: GPL-3.0-or-later`.
- Errors: `Result<T, ErrorCode>` in the engine; exceptions only at the IO boundary.
- Tests mirror the source tree: `src/movegen/ray.cpp` → `tests/unit/movegen/test_ray.cpp`.
- Commits: `<area>: <imperative summary>`; a golden change must explain itself.

## Gotchas

These are the ones that have actually cost time here, not hypotheticals.

- **A VariantSpec must outlive, and must not move under, every `Position` and
  `MoveGen` that refers to it.** They hold a pointer to it. Own it somewhere stable;
  the CLI's `Session` is non-movable and heap-held for exactly this reason.
- **Direction transport, not just position.** A piece crossing a seam has its
  *direction* mapped too, or non-orientable boards are silently wrong. The transform's
  action on directions is derived, never authored, so it cannot be declared wrongly.
- **Ray semantics on glued boards are subtle — read ADR-0010 before touching them.**
  Rays end on orbit closure (`cell` *and* `direction` back to the start), duplicates
  are removed from the move list rather than by cutting the ray short, and
  `isAttacked` uses a forward scan on glued boards because the fast backward walk is
  unsound there. Each of those was a real bug first.
- **An oriented atom's direction span is not closed under transport.** A Klein seam
  turns "forward" into "backward", so backward attack search uses the *unoriented*
  expansion, per colour, and checks the arrival direction.
- Direction counts explode with dimension (`[1,2,3]` at D=8 → 2688). There is a
  load-time budget; respect it.
- An atom of order `r > D` expands to *nothing* — deliberate, tested, not an error.
- "Forward", "the last rank", castling and bishop colour-binding are meaningless on
  some topologies. Per-variant policy; never hardcode. A glued board also needs a
  different *opening array* — the usual one starts in check on a torus.
- **Do not specialize on dimension count.** The ray walk iterates a direction's
  support (1–3 axes), not the dimension count; `docs/plan/M2-nd-generalization.md`
  records the measurement reasoning.
- `kMaxDims = 8` lives in `src/space/dims.hpp` and nowhere else.
- **A piece model is integer permille and has no floats in it.** `src/assets` is content:
  it is saved, shared and eventually signed, so two machines must agree on it byte for
  byte. Trigonometry belongs to the assembly step above it. Geometry is cosmetic and does
  **not** enter `VariantId` - changing how a bishop looks must not make a saved game
  unreplayable.
- A flat piece is a figure in its *own* colour on a token that is the **same** for both
  sides. Drawing white as dark-on-light and black as light-on-dark makes the disc the
  thing the eye sorts by, and the disc is the furniture. `Theme::pieceToken` is the one
  colour that has to clear both piece colours, which pins it into a narrow band.
- An editor page that draws its own frame must be dispatched *before* `buildEditor` opens
  the shared one - a page that begins a second pane inside the first leaves ImGui holding
  both, and says so in a red box.
- Placing a widget with `SetCursorScreenPos` moves the layout cursor. Put it back, or
  everything drawn after lands inside whatever you were drawing on.
- **`widgets::fillPolygon`, never `PathFillConcave`, for a piece outline.** ImGui's own
  concave fill closes a valley over - a notch an author cuts comes back filled - so the
  fill here ear-clips instead. It *copies* its points first, and that is not tidiness:
  callers pass `dl->_Path`, and every triangle drawn rewrites `_Path` underneath the loop
  reading it. The symptom is vertices in the 1e33 range, not anything that looks like a
  drawing bug. `triangulate` fills; it does not validate - `assets::validate` is what
  decides whether an outline is a shape at all.
- The piece designer is one pane with three tabs, and the two model tabs draw *inside*
  it. An editor page that opens its own pane must be dispatched before `buildEditor`
  opens the shared one.
- The designer's move preview builds a real `DimSpec` and runs the real `expandAtom`, so
  "what does this piece do on a 4-D board" is answered by the engine rather than by a
  drawing. Extent shrinks as dimension grows - 9, 7, 5 - because 9^4 is unreadable.
- **An atom's magnitudes are units of *movement*, not cells** - see ADR-0013. An axis
  declares a `pitch` for how many cells one unit covers; the turn axis uses 2, because
  boards along it alternate whose move it is and one turn of travel is two boards. The
  scaling is applied once, where the direction table is built, so nothing below the
  variant layer ever sees anything but lattice cells. The oracle applies the same rule
  from its own code, deliberately.
- **Pieces have no imported model files.** A shape is assembled against an archetype
  (`src/render/piece_mesh.cpp`): since M28 from the generated `PieceModel` data in
  `assets/pieces/` (a lathe profile plus placed elements, integer permille, written by
  `tools/figurines.py` - edit the generator, never the files), and from primitives when
  no figurine is loaded; a variant may name an archetype, and anything it leaves out is
  derived from how the piece moves. An unknown name falls back rather than failing - a
  variant is never unplayable for want of a model. The lattice `layout` puts a1 at the
  origin, one cell per unit; `--board-eye`/`--board-aim` speak those cells.
- The palette is `view::Theme`, one struct, and there are two of them: `console()` is
  the shipped candlelit wooden set and `manifold()` the dark LED/hologram alternative.
  Colours live in the theme; shader material branches live in the renderer.
  `tests/unit/view/test_theme.cpp` pins the load-bearing part: both piece colours must
  read on both squares. That test found the old board pair sitting at 1.2:1.
- **LED panels use cell-local UVs**, not world XY. `MeshVertex::panelCoord` carries
  sampled face UVs/tag; top/bottom span [0,1]² and sidewalls disable the emitter grid.
  Slides and inversion preserve the UVs. Ordinary slabs use local-XY fallback;
  other materials retain their existing coordinates. See ADR-0023.
- **A material is sampled in object space** (`fragObject`) and keyed on what the object
  is, not where it is. A piece's grain is keyed by type and colour so it does not swim
  when moved or shrunk; the surface mesh is one identity instance and its wood grain
  currently stays in world space while the square slides (ADR-0021).
- Saturated colour is reserved for geometry that is not flat: seams, wrapped moves,
  extra axes. The shell itself is cool and neutral, so spending a seam hue on a button
  breaks the one rule a player learns by playing.
- **A seam is coloured by the portal it belongs to, not by being a seam.** Both ends of
  one identification share a colour off a hue ramp, so a cylinder reads as one gradient
  repeated and a Moebius band as one folded - and brightness, not hue, distinguishes two
  portals that a twist puts on the same face. `src/view/seams.cpp`.
- **`Move::captureCell` is not `Move::to`.** They differ for exactly one move - en
  passant, where the square landed on is empty - and reading `to` to decide whether a
  capture atom applies made the move look illegal. That left the animation with a route
  of no steps, a one-point polyline, and a crash. `src/view/move_anim.cpp`.
- The three interface typefaces come from the flake as `CB_FONT_DISPLAY`,
  `CB_FONT_BODY` and `CB_FONT_MONO`, and are copied beside the binary by
  `src/render/CMakeLists.txt`. Chakra Petch is not in nixpkgs and is fetched by hash at
  a pinned commit. A missing font is never fatal - the interface falls back and looks
  plainer.
- **Audio is interactive only, and a missing device is never fatal.** `audio::Mixer::create`
  is called solely by the interactive `main` (M18.5); `--shot`/`--clip` never reach it, so a
  capture cannot require an audio device - and `audio::play` with no sink installed is a
  no-op, which is the state every unit test runs in. The mixer logs and returns null when
  SDL has no device, and the game plays on in silence. Off really is off: a gain of zero
  skips the buffer rather than scaling it, and the synthesis normalises each effect to a
  fixed peak so nothing clips.
- **Every hardcoded pixel size in the interface goes through `Ui::px()`.** A missed one
  scales the text and leaves the panel behind. `widgets::menuEntry` takes its scale as a
  required argument for exactly this reason - a default let four menu rows draw at the
  wrong size and the menu looked ragged.
- Draw overlays from `ImGui::GetItemRectMin()`, never from the cursor position captured
  before the item: they are not always the same.
- The seam rim is a constant *world* width, derived in the shader from the instance's
  scale. A fraction-of-the-box band turns the board's plinth into a solid orange slab.
- Debug is pinned to `-O0` because nix injects `-O2`; a Catch2 `[.]`-hidden test still
  runs if a filter matches any of its other tags.
- **An overture is a pure function of `t`.** `overtureScene(which, t, intro, theme)` reads
  no clock and no previous frame, which is what makes reverse playback free - the player
  counts `t` down - and a screenshot reproducible. Anything that needs to remember
  something between frames belongs in `app::OverturePlayer`, not in a scene.
- **`--shot` hands the interface a fixed timestep on purpose**, and the interface hands
  that same timestep to the overture as its dt. `setProgress` therefore *pins* the player
  so the capture stays where it was put; pinning without holding put `--screen newgame`
  almost half a cycle past the `--t` it was given.
- A Klein bottle cannot be closed with a circular cross-section. `klein` glues its ranks
  with the file reversed, and a half-turn brings a circle back *shifted*, not reflected -
  so `kleinSurf` pinches the cross-section into a figure-eight, for which a half-turn
  *is* the reflection. `tests/render/test_overture_scene.cpp` states each variant's own
  gluing as arithmetic, which is the test that caught it.
- `ImDrawList::AddCircle` with `num_segments = 0` divides by a tessellation table that is
  zero-filled until `NewFrame` has run - so it is an integer divide by zero in a headless
  draw list. Always state the segment count.
- **The move camera reads the trace, never the topology.** `view::moveCamera`
  (`src/view/move_camera.cpp`) is a pure function of `MovePath`/`Placement`/`ViewConfig`/
  `CameraPolicy`/`t` - no `Coord`, no dimension count. `Session::camera()` folds it in as
  an offset so the board, the labels and the pick ray agree; picking is locked while a
  shot is in flight, and `clickPixel` uses the *effective* camera, not the raw member, or
  the pause pull-back desyncs it. A camera choice is `CameraPolicy` data, never a branch
  on `dims`. See `docs/camera.md`.
- **`BoardRenderer`'s move operator is written by hand** (`operator=(BoardRenderer&&)`,
  73 swaps) and `create` returns the renderer by value through it. A member it does not
  name is silently left at its default in the object everyone uses: M28b's `deviceLod_`
  was decided in `create` and lost on the way out, so every GPU drew the software profile
  while the test (lavapipe, where the default *is* the right answer) stayed green. Add a
  new member to the swap list, and give it a default that is wrong on every device.
- **A capture's readback is not the frame.** `--bench-frame` repeats `--shot`'s frame,
  which ends in `OffscreenTarget::readPixels`: a staging buffer, a copy, and a host read of
  the whole image. On the RTX 3090 that read was 14–20 ms of a 20 ms "frame" at 720p,
  swinging by 5 ms from one process to the next, and the swing was taken for a piece-set
  regression (M28b review round 1). The staging memory now asks for `HOST_CACHED`
  (`VulkanContext::findMemoryType`'s `preferred`, `chooseMemoryType`), and the bench
  prints the renderer/readback split: read the renderer's number, not the total.
- A capture's `--clip`/`--shot` path is settled by **two thrown-away frames** before the
  real ones: the first lets a screen change reset the pane transition (after the tick),
  the second advances it to done. With one, the library draws at alpha zero; with the
  pane left unsettled the frames come out blank. Lab menus use one further zero-time
  frame so nested child scrollbars settle after the pane's measured centring (M24.4b).
- **The geometry view is the renderer drawing the board on its surface (M17).** A glued
  2-D variant with `Settings::geometryView` on builds its cells from `render::PlaySurface`
  and draws them as ordinary instances in `BoardRenderer::buildInstances` - so the
  session's own camera, depth buffer and MSAA apply, and orbit and zoom work with no
  special path. `render::hasPlaySurface` is the gate: only a glued 2-D variant has a
  surface to become, so nothing else offers the toggle. Picking ray-tests the *same*
  sampling the instances came from, so a click can never select a different cell than the
  one under the cursor. `standard --geometry` is a strict no-op. Read ADR-0019 before
  touching any of it; each bullet below was a bug first.
- **A square on a surface is a patch *of* it, never a rectangle placed on it.** A flat
  tile is tangent at one point, so on anything that curves fast the squares cut into each
  other at one end and stand off it at the other - fish scales, not a board. Each cell is
  built as a grid of corners lying on the surface, with thickness, and the whole board
  goes down as **one mesh** with its colours in its vertices (`MeshVertex::color`, white
  on every authored shape). Pieces stay instanced: a piece *is* an object standing on the
  surface, and it keeps the seat's frame - +X along the files, +Y across the ranks, +Z
  out - as a quaternion.
- **An instance's scale is applied in the mesh's own frame, before its orientation.**
  Scaling after a rotation scales the *world* axes; the two agree only where the
  orientation is identity, which is the whole of the flat board and none of the pieces
  standing on this one.
- **The pose is `SurfacePose`, and it is presentation only** - it never enters
  `VariantId`. `slideU`/`slideV` move the board *along* its surface (middle-drag on the
  shape: left/right along the ranks, up/down along the files; `--slide`/`--slide-v`):
  sliding one cell along the files is sampling at `u + 1/nx`, so a1 lands exactly where b1
  was and a lap of a Moebius band comes home mirrored. The wrap is `fmod(s, 2 * nx)` in
  *cells*, in `PlaySurface` alone - `Settings` does not know the board's extent (M17.9).
  `evert` **swaps the outward side**: past the halfway point the normal is reversed, so the
  pieces stand on the other face while the squares do not move. It is *not* the geometric
  eversion the surface functions carry - that mirrors the whole board about the origin and
  lands every cell somewhere else, which is not a board (M17.7, revised). The `INVERT`
  button and `]`/`[` set a **target** (`Settings::geometryInvert`) the front end eases
  `geometryEvert` to, so the pose stays a pure function of its number.
- **"Outward" is the side away from the shape's axis, not the formula's sign.**
  `cross(dv, du)` alone is not enough once the parametrisation is posed, so `PlaySurface`
  precomputes the cross-section centroid per rank and flips the normal to point away from
  it; the invert then negates that (M17.7).
- **The geometry view is framed with `headroom = 0`.** `OrbitCamera::frame` lifts the
  look-at for piece crowns, but `PlaySurface::bounds()` already pads for the pieces, so
  the default headroom double-counts and drops the shape ~30 px down the window.
  `Session::frameOn` takes a `headroom` for exactly this (M17.11).
- **A ghosted board is a second pipeline, not an alpha on the existing one.** `GHOST`
  (`Settings::geometryGhost`, `--ghost`) puts the board mesh's alpha in
  `MeshVertex::color.a` and draws it, after the opaque pieces, with `blendEnable` and
  `depthWriteEnable = false` (`BoardRenderer::surfaceBlendPipeline_`). The pieces stay
  opaque. Alpha 1 is bit-identical to the opaque path (M17.10).
- **Shapes above two dimensions are authored and keyed by name, and cannot be faithful.**
  `playShapePosition` gives `torus3d`'s nested shells and `hyper4`'s tesseract; they are
  *not* read off the gluing (`hyper4` has none), so they are keyed by the variant's name,
  unlike the derived 2-D surfaces. A `d > 3` manifold cannot embed in 3-D, so these are
  self-intersecting immersions: overlapping cells, hidden sheets, and axes whose adjacency
  is not visual nearness. **A faithful playable `t6` quintic is impossible** - the 6-torus
  folds ~10 lattice cells onto each drawn tile - so `t6` stays on the lattice and any
  playable quintic must be sliced. Read `docs/plan/M17.12-shapes-above-two-dimensions.md`
  before extending this.
- **A stacked (D>=3) tile's frame wraps a periodic axis and one-sides a bounded boundary,
  per axis.** Clamping a periodic neighbour returns the cell's own position and scatters
  the frames as fish scales; halving a bounded boundary's one-sided step draws it half
  size. `PlaySurface::buildStacked` chooses wrap vs one-side from the geometry's
  `boundaryKind` (M17.13).
- **A move on the shape is sampled, not teleported.** `render::surfaceMoveSample` walks the
  seats `view::MoveAnimation::path()` names (a leap arcs, a glide hugs; a seam step is not a
  cut). Following it is **one continuous chase** - `render::surfaceChaseCamera` centres the
  piece and sits the camera behind it along the travel; `Settings::followUpright` rolls the
  frame so the piece's own up (its surface normal) is the view's up, or leaves it unrolled so
  the piece rides the shape. `OrbitCamera::roll` is applied in `viewProj` *and* `pickRay`
  (the one `cameraBasis`), or the draw and the pick disagree; it is 0 for every ordinary view.
  **Anti-clip is on by default** (`Settings::geometryAlign`): `render::alignSlideU` searches
  slide offsets that keep the followed cell facing the camera with nothing of the shape
  between (`PlaySurface::blocked`), so a piece on a torus's inner ring is turned to the
  outer side rather than the camera clipping through the tube. `torus`/`klein` only
  (M17.15-M17.17).
- **A normal field is built by a continuity walk, not a per-point test.** On a non-orientable
  shape one flip is unavoidable; `PlaySurface::build` seeds file 0 against the cross-section
  centroid and then makes each next sample agree with its neighbour, never closing the loop,
  so the flip lands at the seam instead of at the Klein cross-section's pinch, where the
  centroid test divides by ~zero (M17.18).
- **An 8-cell figure-eight is aliased, and that is why `lemniscateAngle` exists.** Equally
  spaced values of the Klein cross-section's angle land in pairs, which made every other
  file twice the width of its neighbour. The curve is walked at constant speed instead;
  the reparametrisation is odd in the angle, which is what keeps the rank seam's file
  reversal closing.
- **A board that is going home folds its views first, and a board that arrives is always
  flat.** The tiled view and the shape are switched off at the one place the stow is
  requested (`Ui::build`'s Stow branch, which every leave routes through), and their own
  leave animations run over `view::stowFoldSeconds` before the shutdown starts and before
  any slab moves; `Ui::RigMove::fold` carries it to the shutdown, the camera flight and the
  poses. With neither drawn the fold is 0, so the stow timing is unchanged. `Shell::startGame`
  clears `geometryView`, `geometryFormed`, `showAdjacent`, `adjacentFormed` and
  `adjacentLeaving`, because both switches used to be sticky in the saved settings - a board
  could come out of the rack already formed, which is the bug M26.2 fixed.
