# M26 — Adjacent boards v2, and the floor carriage

Status: **planned 2026-12-02** from the user's play-test of M22 (adjacent boards) and the
M24/M25 rig. Implementers: opencode-DeepSeek for M26.1, Claude Sonnet for M26.2–M26.5.

Read first: `AGENTS.md`; `docs/plan/M22-adjacent-boards.md` (the tiled view, all of it,
including its Status entries); `docs/plan/M25-neural-handoff.md` sections M25.3, M25.3b
(gantry speed caps), M25.4 (flexible skin), M25.5 (neural VR) and M25.7b (the board stays on
its base); `docs/plan/M24-the-rig.md` and `M24.6-multi-slab-gantry.md` for the rig.

## The user's feedback (2026-12-02, verbatim where quoted)

1. "Too many adjacent boards in my opinion. Just 1 in either direction is enough."
2. "When I chose to move a piece, it only shows possible moves on the current board. i.e. on
   a torus, if I want to move queen to the back, it doesn't show these possible moves on the
   board on the back - just on the main board."
3. "Instead of having the boards coming in from infinity, make them come in from some
   distance away (i.e. the projector that is showing these boards is in the main board, and
   it gets weaker as you move outwards). Likewise decrease the strength of the boards'
   projection as you go further out (so the corner squares of the diagonal board should be
   weaker than the ones adjacent to the main board vertically/horizontally immediately)."
4. "NO need to have the squares for those boards have the LED texture - they are projected,
   right?"
5. "There is a vertical arm coming from the ceiling, and intersecting with these boards.
   Maybe a better idea would be to put the arm in the ground instead? Have it to be on the
   wheels or something. This would also fix the current problem with how the boards are
   being 'extracted' from the rack - they 'fly' detached into the arm. Maybe would be a
   better idea to have a 'clamp' placing them onto the arm, which then would be arranging
   them appropriately?"
6. "Also, disable 'adj' or 'shape' before moving the board back into the rack (before even
   starting the 'turn off' animation)."
7. "make sure that the board NEVER has SHAPE activated by itself when it comes from the rack
   ... it should always start as the flat board".

## Rules for every M26 slice

- Test first. Gates: `$G tools/precommit.sh` prints `precommit: OK`; the `[render]`,
  `[app]`, `[view]` tests pass; `ctest -L gui` passes (serially).
- Lab-off output of every existing capture stays byte-identical unless the slice says
  otherwise. With ADJ off, lab-on game frames are unchanged by M26.1–M26.4.
- Look at every contact sheet you make. Sheets go in `out/m26.N/` (untracked).
- Add a dated Status entry under your section, listing deviations.

## M26.1 — one ring (opencode-DeepSeek)

The tiled view draws exactly one ring: the 8 neighbours on a torus/Klein bottle, 2 on a
cylinder/Möbius band (`adjacentCopies(v, cfg, 1)`).

- Remove the "Adjacent board rings" slider (`src/render/ui_menus.cpp`) and the console's ring
  argument (`src/app/debug_console.cpp`); the console command keeps on/off/status.
- `Settings::adjacentRings` goes away; an old settings file's `adjacent_rings` line is read
  and ignored (test: a settings file with `adjacent_rings = 3` loads, and saving drops it).
  `BoardOptions::adjacentRings`, `--adjacent-rings` and `gAdjacentRings` go too; callers pass
  `kAdjacentRings = 1` (a named constant in `src/view/adjacent.hpp`).
- `kAdjacentMaxInstances` is re-derived for one ring (keep the "drop whole rings, never part
  of one" rule; with one ring that means all or nothing) and documented.
- Update `docs/debug-console.md` and the M22 spec's Status with a pointer here.

Commit: `view: the tiled view draws one ring (M26 section 1)`.

## M26.2 — ADJ and SHAPE off before the board goes home (Sonnet)

Whenever a physically deployed board is about to return to the rack (leaving a game to the
menu, a finished game, a new game, a VR handoff's stand-in stow, the console, anything else
you find), the tiled view and the shape view are switched off **first**, and their own
leave animations (M22.4's copies leaving, the M25.4 skin unforming) play to the end **before**
the turn-off/shutdown animation and the stow start. Only then does the board shut down and
the gantry/carriage move.

**And the other direction: a board always arrives flat.** The user (2026-12-02): "make sure
that the board NEVER has SHAPE activated by itself when it comes from the rack. i.e. I had a
case when the board went from the rack into the main area, and it suddenly had SHAPE
activated - it should always start as the flat board". Every deploy - new game, resumed or
loaded game, restart, variant change, returning from VR, console - lands with SHAPE off and
ADJ off, and stays that way until the player presses SHAPE/ADJ. Nothing restores a previous
shape state on deploy (no saved or carried-over `surface`/`formed`, no default-to-shape
variant or view config). Find and remove the path that turned SHAPE on by itself (reproduce
it first: check every way a game starts or resumes, including a game started while the
previous one was in shape mode) and record it in the Status entry. Test: every deploy path,
over every physical variant, starting from a previous game left in SHAPE and ADJ, shows
`formed == 0` and no copies at the first settled frame and throughout the deploy.

- One sequencing point, not per-caller patches: find where the stow is requested and insert a
  "fold views" phase in front of it. It is skippable together with the rest of the stow.
- A board that is not physical (trailer, attract, a VR game after its handoff - see M25.7's
  `Shell::boardIsReal()`) has nothing to fold: no added delay.
- Test: a scripted leave with ADJ on and with SHAPE on records, frame by frame, that the
  copies' reveal and `formed` reach 0 before the first shutdown/stow frame; with both off the
  leave timing is unchanged. Sheet: the leave with ADJ on and with SHAPE on, 0.1 s steps.

Commit: `app: fold ADJ and SHAPE before the board goes home, and it always arrives flat (M26 section 2)`.

## M26.3 — moves shown through the seams (Sonnet)

Selecting a piece highlights its legal targets on the copies too, where the move actually
goes. On a torus, a queen moving "to the back" through the rank seam shows its target on the
back copy - the board the move visually travels into - not only on the central board.

- For each legal move of the selected piece, follow its path in the tiled plane (the M11 move
  camera and M22.1's `viaSeams` already know the face transforms crossed; reuse them, do not
  re-derive gluing). Highlight the target on the copy the path ends in (one ring only, so
  paths that leave the ring are shown only on the central board's cell as today).
- Keep today's central-board highlight for every target (the central board stays the real
  board); the copy highlight is the same cue at the copy's projection strength (M26.4).
- Picking a highlighted copy cell plays that move (M22.5 already maps copy picks to source
  cells; keep it). Hover/seam cues stay consistent.
- Works in 2-D (flat tokens) and 3-D, lab on and off, and on Möbius/Klein (reflected copies).
- Test first: for torus, cylinder, Möbius and Klein positions with a rook/queen/knight next to
  a seam, the set of highlighted copy cells equals the expected set from the path walk;
  a cell is never highlighted on a copy the move does not reach. Sheet in `out/m26.3/`.

Commit: `render: legal moves shown on the adjacent boards they reach (M26 section 3)`.

## M26.4 — projected copies (Sonnet)

The copies are a projection thrown by the main board, not more hardware:

- **No LED texture.** Copy cells are drawn as projected light: flat, emissive, slightly
  translucent squares in the board's light/dark colours (no LED dot grid, no slab, no rails
  of hardware, no wood grain in the console theme either - a soft light version of the
  colours). Pieces on copies are the same light treatment (ghostly, no specular hardware).
- **Strength falls off with distance from the main board, per cell.** Replace the per-ring
  alpha with a per-cell strength `s(d)` where `d` is the distance (in board units, in the
  board plane) from the cell centre to the nearest point of the central board's edge:
  `s = kProjectionNear` at d = 0 falling smoothly to `kProjectionFar` at the far corner of a
  diagonal copy. So the cells of the side copies touching the main board are the strongest,
  and the far corner squares of the diagonal copies the weakest. Pieces and highlights use
  their cell's strength. Pick constants so the far corners are still readable (record them).
- **Arrival from the projector, not from infinity.** Switching ADJ on, the copies grow out of
  the main board's edges: they start at the main board (offset 0, strength 0) and move out to
  their place over the existing arrival time while their strength rises - a projector warming
  up. Switching off reverses it. `kAdjacentFar` (12 boards) goes; nothing comes from beyond the
  frame. Keep the M22.4 easing family; ring stagger is moot with one ring.
- Lab-on, lab-off, 2-D and 3-D, both themes; VR copies use VR's light material (M25.5/M25.6).
- Test first: `s(d)` monotone, side-adjacent cells stronger than diagonal-copy far corners;
  a copy cell's draw has no LED/hardware material id; the arrival offset is 0 at the start
  and never exceeds the final placement. Sheets: standard torus and Klein, lab on/off, 2-D/3-D,
  and the arrival in 0.1 s steps.

Commit: `render: adjacent boards are a projection from the main board (M26 section 4)`.

## M26.5 — the floor carriage (Sonnet)

The ceiling gantry goes. Today a vertical arm comes down from the ceiling through the board's
plane - it now cuts through the adjacent copies - and slabs "fly" detached from the rack into
the arm. Replace it with a floor carriage:

- **The carriage**: a low wheeled base on the lab floor (casters or a small wheeled chassis
  that visibly rolls - wheels turn with the distance travelled), a vertical column rising from
  it to a mount head under the board. Nothing of the carriage is above the board's plane or
  inside the footprint of the adjacent copies (one ring, M26.1) at any point of play.
- **The clamp**: an articulated clamp arm (on the carriage, or on the rack - choose one and
  record why) that reaches into the rack bay, grips the slab, draws it out and seats it onto
  the carriage's mount head; stow reverses it. A slab is always held by the clamp or the mount
  - never moving free in the air. The latch drop, hesitation, tilt and settle of M25.3/M25.3b
  stay, re-expressed on the clamp and mount.
- **Several slabs** (multi-slab games up to the rack's 8 bays, M24.6): the clamp places each
  slab onto the carriage's head, which carries an arrangement of arms/brackets holding the
  slabs in the game's layout ("which then would be arranging them appropriately"). Relayouts
  move those brackets, not free-flying slabs. Light bridges (M24.6) attach to the brackets.
- **Speeds**: M25.3b's caps hold for every moving part carrying a load (≤ 0.8 m/s,
  vertical ≤ 0.5 m/s, |a| ≤ 1.5 m/s²), the carriage's rolling included; the whole deploy stays
  ≤ 9 s and skippable. Extend `tests/render/test_rig_weight.cpp`'s cap test to the new parts.
- **Unchanged contracts**: the board stays on its base (M25.7b's 0.5 mm / 0.05° test must pass
  with the mount head as the base); the flexible skin never leaves the rack formed (M25.4);
  VR's single stand-in slab (M25.5) uses the same carriage and clamp; the camera stations
  (M24.4a/e) still frame the board and the rack; the rack position does not change (the user
  likes it). Remove the ceiling gantry, its masts and bridges, and its lab.toml entries;
  keep `gantry.centre`'s meaning as the board's play position (rename if clearer, recording it).
- **Models**: build the carriage, wheels, column, head, brackets and clamp from the rig's
  procedural templates (smooth: 32-segment tubes as in M25.4) or CC0/public-domain models with
  provenance recorded in `assets/lab/models/README.md`. Match the rig's existing materials.
- **Performance**: lab menu and standard game no slower than before (M24.8 method); record.
- Test first (poses as pure functions, no free-flying slab: at every 60 Hz frame of every
  physical variant's deploy/stow/relayout, each slab is attached to the clamp or a mount within
  0.5 mm; no carriage part intersects the board plane's copy footprint). Sheets in
  `out/m26.5/`: deploy and stow of standard, cube5 and a 4-slab game in 0.25 s steps from the
  library and game stations, the clamp hand-off close up, ADJ on over the carriage, lab-off.

Commit: `render: the floor carriage - a clamp seats the board on a wheeled mount (M26 section 5)`.

## Order of work

M26.1 → M26.2 → M26.3 → M26.4 → M26.5. M26.5 is the largest and can be split by its
implementer into M26.5a (carriage + single slab, ceiling gantry removed) and M26.5b (multi-slab
brackets and relayouts), each committed separately.

## Status

Planned 2026-12-02; nothing built.
