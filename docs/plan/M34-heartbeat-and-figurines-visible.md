# M34 - A much weaker heartbeat, and the new figurines must be seen in the game

Status: **planned 2026-12-04.** The user: "I got a message that Fable's better 3D models of the pieces are in - I
don't see them in the game. Also, the heartbeat is TOO strong - make it much weaker".

## 1. Heartbeat much weaker
M27 item 6 made the neural-panel heartbeat visible with a halo whose gain is hard-coded in
`src/render/shaders/implant.frag` (the block "The heartbeat reads in the panels themselves": `...*pulse*7.0*outside`
for the colour and `*3.0` for the alpha), scaled by `kHeartbeatAmplitude` (.20, `src/view/implant_fx.hpp`).
It is far too strong. Make it **much weaker** - about four times less light at each beat (colour gain 7.0 -> about
1.7, alpha gain 3.0 -> about 0.7; or an equivalent change you justify), still just perceptible as a subtle
breathing of the panel text halos, never a flash; no effect at the screen's edge (as now) and none at calm
intensity. Do not change the heartbeat's rate or the tremor. Add a setting-free constant for the gain in
`implant_fx.hpp` (so it is tunable in one place) instead of the literals in the shader, passed through the existing
push constants/uniform, if that is cheap; otherwise keep the literals and say so.
The M27 test `tests/check_m27_heartbeat.cmake` asserts the beat differs by at least 300 (thousandths): re-measure and
set the floor to a third of the new measured value (still "visible at all"), keep the "rest equals off" and
"outer 4% untouched" assertions. Capture the pause screen at systole before and after (lab on, manifold theme) and
look: sheets in `out/m34/`.

## 2. The Fable figurines must be visible in the game
M28 (generated piece models, `assets/pieces/*.toml`, `tools/figurines.py`) and M28b (LOD by device) are merged
into main (commit 8623a0c), but the user does not see them. Find out why and fix it:
- Build main and capture a standard 3-D game with default settings at the **default play camera** (both themes,
  lab on and off, white and black), `--figurines 0` against `--figurines 1`, crops at 4x; and the same on the
  real GPU (the desktop has an RTX 3090: run outside the lavapipe-forcing g.sh wrapper with the NVIDIA ICD, only
  if the card has free memory; otherwise say so). Look at them.
- Known suspects: (a) the LOD (`kPieceLods`, `lodFor`) picks the coarsest levels at the default camera, so the
  pieces still look like the old ones (M28 Status: "in a 1280x720 game a piece stands 30-65 px tall, so the army is
  drawn at levels 2 and 3"); (b) the `figurines` setting defaulting off or being overridden by a saved settings
  file that predates it; (c) `assets/pieces` not found relative to the binary the user runs (the load path is
  `variantDir().parent_path() / "assets/pieces"`; compare with how the lab finds `assets/lab`; an installed or
  differently-located build must find them too); (d) the board renderer not using them in the lab game, the ADJ
  copies, the shape view or VR.
- Fix whatever the cause is, with a test that fails without the fix. If the cause is the LOD: on a real GPU the
  full model must be used at the default camera (level 0 up to a much smaller projected height, e.g. 30 px), keep
  lavapipe's thresholds, selected by device type; a pixel/triangle-count test of the chosen level at the default
  camera for the standard game on each device class. If a stale saved setting hides them, migrate it
  (a one-time reset of `figurines` to on, versioned). Also make the game print one line at start-up when the
  figurines fail to load (it does for errors; add the missing-directory case) so this is never silent again.
- Record in the Status what the cause was and show the before/after captures (`out/m34/`).

Rules: test first; gates `precommit: OK`, `[render]`, `[app]`, `[view]`, `ctest -L gui` serially; lab-off captures
that do not draw pieces or panels byte-identical. Status entry under this heading; list this file in `.files`.
Commit: `render: a much weaker heartbeat; the new figurines are drawn at the default camera (M34)`.

## Status
Planned 2026-12-04.

**Built 2026-12-04.**
1. *Heartbeat.* The halo's colour gain is now `view::kHeartbeatHaloGain` = 1.75 (was the literal 7.0) in
   `implant_fx.hpp`, passed to `implant.frag` in the free `Params.hand.w`; the alpha gain is 3/7 of it (0.75, was
   3.0). Rate, tremor, the edge exclusion and calm are untouched. The M27 test measured 2188 (thousandths) at
   systole before and 569 after; its floor is now 190 (a third), plus a new ceiling of 800 so it cannot creep back.
   Sheet: `out/m34/hb-sheet.png` (before / after / heartbeat off, pause screen, manifold, lab on, systole).
2. *Figurines - what I found.* I could **not** reproduce "not seen": from the repo root, in 1920x1080 default-camera
   captures of the standard game, `--figurines 1` differs from `--figurines 0` and shows the new bodies in both themes,
   lab on and off, on lavapipe (`out/m34/s1.png`, `s3.png`) and on the RTX 3090 through the NVIDIA ICD (3.8 GB free,
   `out/m34/s2.png`: the full model at the default camera), and in the shape view and the ADJ copies (the frames
   differ). Suspects checked: (a) LOD - the GPU profile already draws level 0 down to 24 px, below the 30 px
   asked; pinned by a new test; (b) the saved settings file of this machine has `figurines = true`, but a file saved
   with `false` by an older build would hide them silently - now migrated; (c) `assets/pieces` was found only relative
   to the working directory and a missing directory was silent; (d) the lab game, ADJ, shape view draw them. The
   main-tree binary was built at 09:47, after the merge (09:46). Most likely cause on the user's side is a stale
   binary or a different launch directory; I could not tell which, so I closed the silent paths instead.
   Fixes, each with a test: `settings_version` (2) - a file older than that has `figurines` reset to on once
   (`tests/unit/app/test_shell.cpp`); `piecesDir()` falls back to the executable's own tree (build tree or
   install prefix) when none is beside the variants; the game prints
   `figurines: no pieces found in '<dir>'; drawing the primitive pieces` when none load; new `--pieces-dir DIR`
   (`tests/check_m34_figurines_missing.cmake`, ctest `gui-m34-figurines-missing`); the default-camera LOD pin
   (`[render][figurines][lod]`: 30-65 px is level 0 on GPU device types, level 1-2 in software).
   *Deviation:* the LOD test checks the chosen level for the default-camera pixel range, not a triangle count of
   a live frame. Lab-off captures that draw neither pieces nor panels are untouched (the menu check in
   `check_figurines.cmake` still passes).

**Review fixes 2026-12-04 (round 1).**
1. *Differently-located build (review defect 1: right).* The earlier fallback in `piecesDir()` was dead code,
   because `variantDir()` itself only looked relative to the working directory and the game would not start from
   elsewhere at all. Corrected the Status claim above: it was **not** fixed by the first commit. Now `variantDir()` and
   `gameDir()` fall back to the executable's own tree (`besideExecutable`, walking up from `/proc/self/exe` to a
   directory holding `variants/` or `share/endspielzero/variants`), the working-directory candidates still come
   first; `piecesDir()` and `loadLab()` follow `variantDir()`, so every data directory resolves the same way; the
   moveset library (`movesetDirs()`) got the same fallback, without which `standard` did not parse from another
   directory. Test first: ctest `gui-m34-pieces-cwd` (`tests/check_m34_pieces_cwd.cmake`) runs the binary from
   `build/dev/m34-elsewhere` with no `--pieces-dir`: the capture succeeds (it failed with
   "cannot open variant file" before), stderr has no `figurines` line, the frame differs from `--figurines 0` and
   equals the one from the repo root.
2. *Capture set (defect 2: right).* `out/m34r/`: 32 captures at 1920x1080, default camera, standard game,
   {lavapipe, RTX 3090 (NVIDIA ICD, 3.3 GB free; its md5s differ from lavapipe's, so it really ran)} x
   {console, manifold} x {lab off, lab on} x {white's side, black's side (`--script 'orbit 3.14159 0'`)} x
   `--figurines 0|1`, run from `/tmp/m34cwd` (not the repo root). Labelled contact sheets `contact-lvp.png`,
   `contact-gpu.png` (every tile labelled); 4x crops of the near and far ranks per case, `sheet4x-<dev>-<theme>-lab<n>-<w|b>.png`
   (left `--figurines 0`, right `1`; top near rank, bottom far rank). I looked at both contact sheets and the 4x
   sheets for GPU console lab-on, white and black (the user's configuration): in every pair `--figurines 1` shows the
   turned figurines (rounded pawns, carved knights, crowned rooks) against the faceted primitives, in both themes,
   lab on and off, both sides, on both devices. The ADJ/shape-view claim stays "the frames differ" (not re-sheeted).
3. *Root cause (defect 3).* Still not reproduced; with defect 1 fixed, a launch from another directory (which
   previously failed outright, so it cannot have been the user's case unless they have a `variants/` there) is now
   also covered. Open question for the user: how they launch the game.
4. *Minor (defect 4).* No change asked; agreed.

**Review fixes 2026-12-04 (round 2).**
1. *Installed build (review defect 1: right).* No install rule shipped `movesets/`, so an installed copy could not parse
   `standard`; round 1's claim that an install prefix is covered was **wrong** and is withdrawn. Fixed: `install(DIRECTORY
   movesets/ ... share/endspielzero/movesets *.moveset)` in `CMakeLists.txt`, and the old `share/chessbox/...` candidates in
   `movesetDirs()` renamed to `share/endspielzero/...`. Test first: ctest `gui-m34-install`
   (`tests/check_m34_install.cmake`) runs `cmake --install` into `/tmp/endspielzero-m34-install` (outside the repo, or the
   executable walk would find the source tree's `movesets/`), starts the installed binary from an unrelated directory and
   from the prefix, and requires success, no `figurines` line on stderr and a frame equal to the repo-root frame. It failed
   before the fix with `no moveset is called 'queen'`, and passes now.
2. *Sheets (defect 2: right).* My round-1 sheets had no text (ImageMagick had no font). Regenerated with DejaVu: every
   tile of `out/m34/contact-lvp.png`, `contact-gpu.png` carries "device theme lab side figurines"; every
   `out/m34/sheet4x-*.png` has a caption (left `--figurines 0`, right `1`; top near rank, bottom far rank). Moved from
   `out/m34r/` to `out/m34/` as the spec asks (the raw `.ppm` captures stay in `out/m34r/`). Looked at the GPU contact
   sheet and the GPU console lab-on white 4x sheet: the turned figurines against the faceted primitives, as before.
3. *Root cause (defect 3).* Still **unknown**. New fact: the user's main-tree binary draws the figurines from the repo root
   with their own settings file (`settings_version = 2`, `figurines = true`). Remaining suspects: an installed or `nix run`
   copy (the install gap above was real and is closed) or how the game is launched. Question for the user stands.
4. *Nit (defect 4).* Agreed; the two exe-walks stay duplicated because `io` must not depend on `gui`.
