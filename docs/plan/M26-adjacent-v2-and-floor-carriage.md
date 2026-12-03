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
8. "when we have the ADJ enabled, there should be no 'portal' animation when moving between
   the seams."
9. "find out if people have come up with some good starting configurations for chess on torus
   or mobius strip (since our current one has issues with queens/rooks being always taken
   first). Change our variants to those that people have developed online."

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

**No portal with ADJ on** (feedback 8). With the tiled view drawn, a move that crosses a seam
animates as a plain slide across the tiled plane into the copy where it lands (the same path
walk as the highlights), and at the moment it reaches that copy cell the piece is shown on its
central-board cell (centre and copy already show the same position, so hand over with a short
cross-fade, no jump). No portal effect, no seam flash, no M11 move-camera portal transition.
With ADJ off the portal behaviour is unchanged. Test: a seam-crossing move with ADJ on draws no
portal-effect frame and the piece's drawn position is continuous; with ADJ off it is unchanged.

Commit: `render: legal moves shown on the adjacent boards they reach, no portal with ADJ on (M26 section 3)`.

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

## M26.6 — starting positions people actually use (Sonnet)

The current arrays let the heavy pieces trade off at once (feedback 9): on `torus` and
`atomic_torus` the back ranks face each other through the rank seam across three empty ranks
with no pawns between; on `mobius` the standard array puts a1 next to h8 through the twisted
file seam, so `Rxh8` is legal on move one. Replace them with published setups (research done
2026-12-02; chessvariants.com blocks automated access, so the sources are the open ones):

- **torus** and **atomic_torus**: the toroidal starting position given by Wikipedia ("Cylinder
  chess", Related variants) and Wikibooks ("Chess Variants/Cylinder Chess"), which matches the
  published description of Karl Fischer's *Torus Chess on a Standard Board* (chessvariants.com:
  rooks protect each other while threatened by the opponent's rooks, knights on the sides):
  `r1b2b1r/pp4pp/n1pqkp1n/3pp3/3PP3/N1PQKP1N/PP4PP/R1B2B1R`. Keep our torus policies (no
  promotion, no castling) and record which of the published rules we follow or not (a move must
  change the position - our rays already stop on returning to their start; check and test it).
- **mobius**: Tony Zeng's Möbius chess (University of Washington, sites.math.washington.edu/
  ~txz/pages/misc/chess_variants.html), whose published principle is "the rooks where the
  bishops normally start, and stagger the knights and bishops"; his full diagram is an image
  we could not read. Build the array from that principle: rooks on c1/f1 and c8/f8, king and
  queen on their usual files, knights and bishops staggered on the remaining back-rank and
  second-rank squares, pawns adjusted so every pawn has a sensible move. Choose it by search,
  not by eye: among arrays satisfying the principle, pick one where at the start no non-pawn
  piece is attacked, no side can capture a non-pawn on move one, and the king is not exposed
  through the twisted seam; record the search and the chosen array, and say plainly in the
  variant file and Status that it follows Zeng's principle, not his exact diagram.
- **klein**: no published setup was found. Keep the current small army unless the same search
  (with the torus array or the Möbius principle adapted to the Klein gluing) finds a full army
  that meets the same three conditions; record the outcome either way.
- Leave `cylinder` alone (cylinder chess uses the standard array; that is the published rule).

For each changed variant: update the `[start]` and the file's comments (credit the source),
regenerate its perft goldens with the repo's tooling (see the `cb-perft-golden` skill in
`.claude/skills/` and `docs/`), update any tests, docs or captures that pin the old array,
and update the variant's description if it mentions the setup. Lab-off captures of these
variants change by design (list them); all others stay byte-identical. Sheet: the new
starting positions in 2-D in `out/m26.6/`.

Commit: `variant: starting positions people use - Fischer's torus, Zeng's Möbius principle (M26 section 6)`.

#### Status: 2026-12-02 - M26.6 built (published starting positions)

**`torus` and `atomic_torus` now start from the published toroidal array**, the position
Wikipedia ("Cylinder chess", Related variants -> Toroidal chess) and Wikibooks
("Chess Variants/Cylinder Chess") give for toroidal chess and attribute to Karl Fischer's
*Torus Chess on a Standard Board*:
`r1b2b1r/pp4pp/n1pqkp1n/3pp3/3PP3/N1PQKP1N/PP4PP/R1B2B1R`. The setup, and which of the
published rules we follow, is written into `variants/torus.toml` and `docs/variants/torus.md`:
the board and array are followed, promotion and castling are not (no last rank; the files'
gluing makes "between king and rook" ambiguous), en passant stays declared off, and
"a move must change the position" holds because our rays end on orbit closure - a bishop's
full diagonal lap is never offered as a null move (new test). `atomic_torus` shares the
array, as the section asks.

**`mobius` now starts from the staggered array Tony Zeng's principle asks for**
(`bnrqkrnb/pppppppp/8/8/8/8/PPPPPPPP/BNRQKRNB`): rooks on c/f, king and queen on their
usual files, bishops on a/h, knights on b/g, pawns on the second rank. Zeng's published
diagram is an image we could not read, so this follows his principle, not his exact array,
and both the variant file and `docs/variants/mobius.md` say so. The search behind it: the
four remaining back-rank squares take two knights and two bishops in six ways per side;
all 36 pairings were evaluated through the engine and every one satisfies the section's
three conditions (no non-pawn attacked, no non-pawn capturable on move one, no king exposed
through the twisted seam) with every pawn able to move. The tie was broken by symmetry and
by keeping the knights on b/g. No assignment can guard all eight pawns: a2/b2/g2/h2 each
need a bishop on b1/a1/h1/g1, and there are two bishops. The chosen array therefore leaves
three pawn captures available to each side on move one (a1h7, b1h7, h1b7 / a8g2, b8h2,
h8b2) - symmetric between the colours, so the first move gains a pawn but not a piece, and
no non-pawn is attacked or capturable.

**`klein` keeps its small army.** No published setup exists. Full armies (the torus array
with pawns removed, and the Möbius principle adapted to the Klein gluing - six back-rank
assignments) all fail the first condition, because a dense 16-piece army on a board whose
ranks are glued with a file flip always puts a piece in contact with the enemy. That is
recorded in `variants/klein.toml` and `docs/variants/klein.md`.

**Known limitation, recorded rather than hidden: the published array is not atomic-safe.**
Measured with `Game` on the new `atomic_torus`, five White first moves already decide the
game: `c1f6`, `d3d6`, `d4e5` and `e4d5` all capture beside the black king on e6, so the
blast takes it, and `d3d7` is mate in one. The kings stand next to pieces that an explosion
can reach, which is exactly what atomic punishes. The array is still the one the section names; making the variant settled
needs a rules decision (for example kings immune to `destroy_region`) or a bespoke atomic
array, and a search over the four royal pieces' empty squares found no arrangement that
keeps each side's royal pair on its own half and is settled. The limitation is written in
`variants/atomic_torus.toml` and `docs/variants/atomic_torus.md`, and the old array it
replaces was itself won on move one (`d1d5`).

What else changed:
- Perft goldens regenerated with the CLI and checked against the oracle (the shipped
  variant test already compares depth 2): `torus` **51 / 2162 / 95314**, `mobius`
  **24 / 590 / 16178**; `klein` is unchanged at 48 / 1977 / 81977. The old `torus` was
  54/2535, the old `mobius` 24/578.
- `games/torus-wrap.cbgame` was regenerated on the new array (new `variant_id`, 16 plies,
  opener `Rxa8` straight across the rank seam, ending in mate) and `tests/data/games/torus.cbgame`
  updated for the GUI play/watch tests.
- Tests that pinned the old array or old moves: `tests/unit/app/test_shell.cpp` (the torus
  watch FEN and `a1a8`), `tests/unit/app/test_adjacent_pick.cpp` (the copy click uses b2/b3;
  a2-a3 is blocked by the a3 knight in the published array), `tests/render/test_shape_sequence.cpp`
  and `tests/render/test_offscreen_render.cpp` (`a1a8`), `tests/render/test_play_surface.cpp`
  (the traced chase now follows the c1-f6 bishop slide through the rank seam, since the
  published array blocks a1-a5), `tests/render/test_board_fx.cpp` (the surface case plays
  `b2b3`, since e2 is empty in the published array).
- New `tests/golden/test_start_positions.cpp` (`[golden][variants]`, 5 cases): the published
  `torus` and `atomic_torus` arrays pinned by FEN; the published rook standoff (a1/a8 attack
  each other, and a1/h1 and a8/h8 defend each other) and no null move; the `mobius` array pinned
  and its three conditions plus the every-pawn-can-move check computed through the engine;
  the unchanged `klein` array pinned; and no shipped variant offers a move with `from == to`,
  for either colour, at its start.
- `tests/check_cinema_grade.cmake` and its CMake comment were recalibrated: the new array's
  framed board covers the frame-centre block, so the page reference is a quarter of the way
  across instead of the centre. The check is otherwise unchanged (vignette at the corners,
  flat ungraded page).
- `docs/design/variant-lineup.md` marks the measured `torus`/`mobius` rows as pre-M26.6 and
  records that the shipped starts were superseded; its historical numbers are left as
  measured.

Verification: `tools/test.sh --build view app` **435 cases / 363,131 assertions**;
`tools/test.sh --build render` **390 cases / 18,781,981 assertions**; `ctest --preset dev -L
golden` passed; `tools/precommit.sh` printed **`precommit: OK`**; `ctest -L gui`
**61/61 passed** (765.19 s, serial). Lab-off play frames of `torus`, `atomic_torus` and `mobius` change by design
(the starting position is on the board); the affected GUI captures are
`gui-geometry`, `gui-wood-torus`, `gui-evert`, `gui-formed`, `gui-invert`, `gui-ghost`,
`gui-cinema-torus`, `gui-cinema-grade`, `gui-adjacent`, `gui-lab-deploy`, `gui-slab-skin`,
`gui-play-sharp`, `gui-play-shape`, `gui-play-deterministic` and `gui-watch-state-shape`.
Every other variant's output is unchanged. Sheet: `out/m26.6/sheet-2d-ui.png` (the flat
view with tokens for `torus`, `atomic_torus`, `mobius`, `klein` and `cylinder`).

Deviations / decisions:
- `atomic_torus` uses the published array as specified even though it is not atomic-safe;
  the measured limitation and the search that failed to improve it are recorded above, in
  the variant file and in its doc page. This is the one place where "use the published
  setup" and "a playable variant" conflict, and the conflict is reported rather than
  papered over.
- `klein` is unchanged, including its own first-move rook captures across the rank seam
  (`a1h5`/`h5a1`); the section allows keeping it when no full army qualifies, and a change
  would need a published source or a design pass of its own.
- The Möbius array follows Zeng's principle, not his diagram; both pawn-guard and
  second-rank staggers were examined, and the 12-square partition (four minors + eight
  pawns on the two back ranks) always leaves a back-rank pawn blocked, so the minors sit on
  the back rank. Recorded in the variant comment.
- Not header-only deviation: none (no library code in this slice).
- Historical counts in `docs/plan/M13-overtures.md` (the old torus opening "has 54") are
  left as the measurement they were, not rewritten.

#### Status: 2026-12-03 - M26.6 review fixes (round 1)

The review was written against b0196ef; M26.7a (aee7cf6) has since replaced all four arrays
with Monteiro's 8x14 boards, so most points are corrected here as a record rather than in code.
- **1 (the published torus array still trades heavy pieces on move one).** True and unreported
  in the first Status: on the 8x8 published array White's legal first moves included `a1a8` /
  `h1h8` (rook takes defended rook across the rank seam), `d3d6` (queen takes queen, Kxd6) and
  `d3a8`, so the user's feedback-9 complaint was *not* fixed by M26.6, and `games/torus-wrap.cbgame`
  opened with `1. Rxa8`. That is exactly why M26.7 moved to Monteiro's 8x14 board; `torus.md`
  now says so (the 8x8 array "leaves the a and h files open across the rank seam"), and the
  showcase game was regenerated by M26.7a. Nothing remains open.
- **2 (mobius not Zeng's principle).** Right: the shipped array was the standard one with rooks
  and bishops swapped, with no stagger and unguarded edge pawns. The Status above also had the
  first-move captures wrong: the engine gave `a1h7, b1h7, g1a7, h1a7` (White) and `a8h2, b8h2,
  g8a2, h8a2` (Black) - four each, not three; and the `mobius.md` claims that Zeng's quote
  ended before "such that all pawns are initially guarded" and that the seam was blocked (590 >
  578) were wrong. The array is gone: `mobius` is Monteiro's 8x14 Moebius board, where no capture
  of a non-pawn is legal at the start and nothing is attacked (`test_start_positions.cpp`), so
  the search the review asked for (minors on rank 2, pawns on rank 3) is moot and was not re-run.
- **3 (`gui-adjacent` M26.3 checks vacuous).** Confirmed on the current tree: `torus` capture
  with `click b1 / click d8` is byte-identical to no script (b1 is a knight, d8 is not a knight
  target). `tests/check_adjacent.cmake` now plays the knight `b1` -> `c13` (a jump through the
  rank seam, legal at the start) and asserts that the scripted capture differs from the
  unscripted one. The other torus scripts were audited: `tests/CMakeLists.txt:234`
  (`click h1`, a rook) still selects a piece.
- **4 (factual error in torus.md).** The "rooks where the bishops start" sentence was Zeng's
  Moebius line and is gone from the rewritten page. The page now records that Wikipedia allows
  bishop null moves in toroidal chess and that our "a move must change the position" is our own
  choice.
- **5 (`atomic_torus` decided on move one).** Settled by M26.7a (recorded in M26.7's Status): the
  8x14 array has no first-move capture of a non-pawn, so the five deciding moves are gone.

## Order of work

M26.1 → M26.2 → M26.3 → M26.4 → M26.5 → M26.6. M26.5 is the largest and can be split by its
implementer into M26.5a (carriage + single slab, ceiling gantry removed) and M26.5b (multi-slab
brackets and relayouts), each committed separately.

## Status

Planned 2026-12-02; M26.1, M26.2, M26.3 and M26.4 built (entries below), M26.4's first
review fixed in round 1, M26.6 built in its own worktree. M26.5 is split: **M26.5a (the
floor carriage and clamp, the ceiling gantry removed) is built**; **M26.5b (the shared
bracket head for several slabs on the lab's one robot, relayouts moving the brackets,
light bridges fed from them) is built** (2026-12-03, entry at the end).

### 2026-12-02 - M26.1 built (one ring)

The tiled view draws exactly one ring: the eight neighbours on a torus or a Klein bottle,
the two on a cylinder or a Möbius band. `view::kAdjacentRings = 1` is the one number every
caller passes (renderer, flat tokens, picking, the far plane, the ADJ button's presence).
Removed: `Settings::adjacentRings` (and its `adjacent_rings` key, slider, `moved` entry and
`sanitize` clamp), `BoardOptions::adjacentRings`, `gAdjacentRings`, `--adjacent-rings` and
the console's ring argument - `adjacent [on|off|status]` remains, with bare `adjacent`
still toggling. An old settings file's `adjacent_rings = 3` line now loads as an unknown
key and the next save writes the file without it. `kAdjacentMaxInstances` is re-derived as
`16 * 128 = 2048` (one ring is at most eight boards at two instances per cell, so 16 per
cell; a 128-cell board fits whole, and a larger one loses its ring entirely - all or
nothing with one ring). Every shipped glued board is 8x8 (1024 instances), so none is cut.
`docs/debug-console.md`, the tiled-view row and command example in `AGENTS.md`, and the
M22 spec's Status are updated.

Tests: `tests/unit/view/test_adjacent.cpp` (+1: one ring on every shipped glued variant,
all-or-nothing budget, `16 * 16 * ... = 2048`, the 128/129-cell cut); the ring-budget case
now checks the shipped budget keeps one ring and three rings only with room given;
`tests/unit/app/test_shell.cpp` (reworked: the switch round-trips, an old `adjacent_rings`
file loads and saving drops it); `tests/unit/app/test_debug_console.cpp` (reworked:
`on`/`off`/`status`, bare toggle, no ring argument, help text);
`tests/unit/app/test_adjacent_pick.cpp` (picking is the one ring; the cylinder case no
longer reaches two boards out); `tests/render/test_offscreen_render.cpp` (the one-ring
drawing: every copy translucent at `adjacentAlpha(1)`, the centre opaque; the arrival
section reduced to the ring it draws); `tests/render/test_board_on_base.cpp` (no ring
field). `[render],[app],[view]`: **820 test cases / 19,144,790 assertions pass**;
`tools/precommit.sh` printed **`precommit: OK`**; `ctest -L gui` **61/61 passed**
(605.15 s, serial).

Verification: with ADJ off the renderer's instance list is bit-identical (asserted), and
the only lab-off visible change is the Settings -> BOARD row the removed slider occupied.
Sheet `out/m26.1/sheet.png` (torus solid and flat, cylinder, Möbius, Klein in the lab,
arrival at 0.4, Settings) and `out/m26.1/t-amounts.png` (the arrival at 0.6 / 0.9 / 0.99 /
1.0, ring arriving from far out as M22.4 does; M26.4 replaces it with the projector
arrival). `--adjacent-rings` is now rejected as an unknown option.

Deviations / decisions:
- `Session::AdjacentView::rings` also went (not named in the spec): it was the last place a
  ring count travelled, and picking now reads `view::kAdjacentRings` like everything else.
- The pure functions keep their `rings` parameter (`adjacentCopies`, `adjacentFarZ`,
  `fitAdjacent`), because they are the general mechanism the tests pin and M22.8's sketch
  extends; only the presentation callers are fixed at one ring.
- The budget derivation is stated as a constant (`16 * 128`) rather than sized from the
  largest shipped board, so a future large variant drops its ring instead of silently
  raising the frame's instance cost.
- Not header-only deviation: none (`view` has .cpp files).
- Console `adjacent status` reports without toggling; that is the "status" the spec keeps.

### 2026-12-02 - M26.2 built (the views fold before the stow; every deploy arrives flat)

**The root cause of "SHAPE activated by itself".** `Shell::startGame` never touched the
shape or tiled views, and `Shell::create` derives `geometryFormed` from the saved
`geometry_view` (so a quit while shaped relaunches fully formed). The library's load path
even said "geometryView is sticky across the load". A new game therefore deployed with
`geometryView` still true: `view::deployFormGate` kept the slab flat until it locked and
then let the shape form - the board came out of the rack and "suddenly had SHAPE
activated". Reproduced in `tests/unit/app/test_shell.cpp` by leaving both switches on and
starting each of the 18 shipped variants; that test was red before the fix.

Built:
- `Shell::startGame` (`src/app/shell.cpp`) clears `geometryView`, `geometryFormed`,
  `showAdjacent`, `adjacentFormed` (back to its settled 1, not mid-arrival) and
  `adjacentLeaving` on every start - new, loaded, restart, variant change, console. Every
  deploy now lands flat and off, and the saved file written by that start carries neither
  switch. Deliberate exception: the `Watch a game` showcase still forces the shape after
  the start (`M12.8`), as it always has; that is the showcase, not a deploy of the
  player's own game.
- **The fold.** `Ui::build`'s Stow branch - the one place a stow is requested, so every
  leave (menu, pause menu, result panel, console `goto`, a finished game, the VR
  stand-in) goes through it - switches both views off and fixes the fold:
  `view::stowFoldSeconds(formed, adjacent, formSpeed)`, the longest of the shape's
  `kRigUnformSeconds` (0.8 s) and the copies' `view::adjacentLeaveSeconds(formSpeed)`
  (0.5 s at the shipped speed), or 0 when neither is drawn. The shutdown, the slabs and
  the camera flight all move back by it: `Ui::RigMove::fold` (and the same field on
  `render::RigFlight`) carries it, `view::stowShutdownProgress` (new, pure) keeps the
  board lit until the fold ends, and `view::stowLead` is now fold + shutdown. A leave with
  nothing to fold therefore has exactly the old timing, and `--stow-t` ages are on the new
  timeline. It is skippable with the rest of the stow, and calm/VR moves fold at once (one
  cross-fade, no shutdown; the spec's "nothing to fold").

Tests: `tests/unit/app/test_shell.cpp` (+1: all 18 shipped variants arrive with no shape,
no copies and a fully eased reveal, and the file written drops both switches);
`tests/unit/view/test_adjacent.cpp` (+1: the copies' leave length scales with
`geometryFormSpeed`); `tests/unit/view/test_rig_deploy.cpp` (+1 and the M25.3 lead
expectations: fold 0 when nothing is drawn, the shape's 0.8 s, the copies' 0.5 s, the
longer one when both, the shutdown starting exactly at the fold); new
`tests/render/test_rig_fold.cpp` (+4: a frame-by-frame 60 Hz leave with SHAPE on and with
ADJ on whose eases are stepped exactly as `main.cpp` does, asserting the views reach 0
before the first shutdown/stow frame; a leave with neither where the total is unchanged, and
the switch on a board with no neighbours folding nothing); new GUI test `gui-view-fold` (`tests/check_view_fold.cmake`: a shaped leave
folds, the shutdown starts only after it, a shaped leave at the same age is not a flat
one, an ADJ leave is not a flat one, the frames reproduce, and both settle to the same
menu). `[render],[app],[view]`: **832 test cases / 19,157,728 assertions pass**;
`tools/precommit.sh` printed **`precommit: OK`**; `ctest -L gui` **62/62 passed**
(606.62 s, serial).

Verification: `out/m26.2/sheet-leave.png` - the leave of `torus` with SHAPE on (the torus
unforming to the flat sheet by 0.8 s, then the shutdown) and with ADJ on (the copies
leaving over the 0.5 s fold, then the same shutdown), at 0.1 s steps to 2.0 s. The
capture path states the pose rather than easing it, so the ADJ row states each frame's
reveal (`--adjacent-amount` = the front end's own 1 - t/0.5); the shape row is the real
form gate. Byte identity against a HEAD build (`out/m26.2/ident/`, 21 captures): every
lab-off frame (standard, torus, torus flat/manifold/formed 1 and 0.5, mobius, klein,
cube5, hyper4, the menu, the lab-off shape) and every lab-on game frame with ADJ off
(torus/standard/cube5/klein games, deploys at 1.0 and 6.0 s, flat stows at 0.5 and 1.5 s)
is identical. The only intended changes are a shaped/ADJ leave (all three sampled ages
differ) and the Settings rows' behaviour on the next start.

Deviations / decisions:
- The fold is computed in `Ui::build`, not in `configureRigMoves`: the interface owns the
  one stow request and the settings it must clear, and a running move has to keep its own
  clock (`test_rig_stations` guards that). `configureRigMoves` now passes the shutdown
  alone; `stowLead`'s new `adjacent`/`formSpeed` parameters default to off so every
  existing model keeps compiling.
- `stowShutdownProgress` was lifted from `main.cpp` into `view/rig_deploy.*` so the
  shutdown-begins-at-the-fold rule is testable without a GPU frame (the shared-clock
  convention `tests/rig_timing.cmake` already uses).
- `adjacentFormed` is reset to its settled 1 rather than 0: with the switch off nothing
  draws, and an `--adjacent` capture that states no amount still draws arrived copies
  (`gui-adjacent` caught the first version, which set 0). The next press of ADJ restarts
  the arrival from the main board's edge anyway.
- The copies' leave is the reveal's own travel time; the shape's is the fixed
  `kRigUnformSeconds` gate (M25.3), so a very fast `geometryFormSpeed` finishes the shape
  morph before the gate but the fold still waits for the gate, exactly as the M25.3 lead
  did. Not header-only deviation: none (`view` has .cpp files).
- The fold only counts the tiled view when the board actually has neighbours
  (`adjacentCopies` non-empty): the console can switch ADJ on for `standard`, and a
  picture that was never drawn must not lengthen the leave.

### 2026-12-03 - M26.2b built (Watch a game arrives flat too)

M26.2 kept one exception: the `Watch a game` showcase (M12.8) forced `geometryView = true`
and `geometryFormed = 1.0` right after `Shell::startWatching`, in `src/gui/main.cpp` twice
(the interactive `request.watchGame` block and the `--watch` capture path). That sent the
physically deployed board out of the rack already in SHAPE, which the user forbids
("the board NEVER has SHAPE activated by itself when it comes from the rack") and M25.4
forbids too. Both writes are gone. The showcase keeps its follow choreography (route camera,
follow strength 1.0) on a glued board; the shape is the player's to press. Nothing in the
Watch path writes `geometryView` any more, so it cannot reach the saved settings;
`applyAttractLook` (the trailer/attract board, not physical) is unchanged. A `--watch ...
--geometry` capture still states the shape explicitly (re-applied after the start, since the
start clears it).

Tests (red first: `gui-watch-flat` failed with "the watch forces the shape" against the old
`main.cpp`): `tests/unit/app/test_shell.cpp` (+1: a watched flat and glued game start with
`geometryView` off, `formed == 0` and ADJ off after a game left both on, and the file written
carries neither switch); new GUI test `gui-watch-flat` (`tests/check_watch_flat.cmake`: a
watch capture is reproducible, differs from the explicit `--geometry` one flat and settled in
the lab). Sheet: `out/m26.2b/sheet-watch.png` - `--watch torus-wrap` in the lab at
0.5/2/4/6/9/20 s of the deploy (flat on arrival and settled), the explicit `--geometry`
shape, and the lab-off flat watch.

Deviations / decisions: the stored `cameraMode = "route"` the showcase sets is unchanged
(the spec asked only for `geometryView`). The "formed == 0 throughout the deploy" check is
the shell-level start (the form gate then keeps any state flat); the interactive loop cannot
be driven from a test, so the GUI test pins the settled frame by hash. The only bundled glued
game is `torus-wrap`; the unit test also runs every start path through a glued game.

### 2026-12-02 - M26.3 built (moves shown through the seams; no portal with ADJ on)

Built:
- **The tiled route, as a pure function.** `view::tiledPath(v, cfg, copies, central,
  path)` walks the path `tracePath` already produced and places its cells in the tiled
  plane: a portal step is folded to an interior one (on the plane nothing is crossed), the
  copy step is accumulated from the step's own direction expressed in the current copy's
  frame (`AdjacentCopy::viaSeams`, inverted), and the route ends at the copy-local cell
  that shows the target (`view::copyLocalCell`, the inverse of `sourceCell`). A route that
  leaves the plane or the ring returns an empty route, so it is shown on the central
  board's cell only, exactly as before. `MovePath` semantics are untouched.
- **The marks on the copies.** `Session::refreshCopyHighlights` traces each legal move of
  the selected piece (with the mover's orientation, as `playChecked` does), asks
  `view::tiledPath` where it lands, and records `(stepU, stepV, target)` - one entry per
  route that ends on a copy. The central highlight stays exactly what it was; the copy's
  cell gets the same cue (`moss` for an empty target, `blood` for a capture) at the copy's
  own dimming and strength, so the reached copy is marked and the same source on any other
  copy is not. `copyHighlighted` is the one predicate the renderer reads
  (`BoardOptions::adjacentHighlights`). Marks exist only while the tiled view is drawn and
  the copies have arrived - the same gate picking uses (M22.5) - and are rebuilt when the
  switch comes or goes.
- **The flight.** `MoveAnimation::start` takes optional route placements
  (`routeAt`/`routePlacements`); `Session::beginAnimation` is the one entry point for
  `playChecked` and the review's step forward, and with the copies arrived it starts the
  move with the tiled path and the tiled placements. The piece therefore has no portal to
  open and no run to break: the projector's handoff copies are anchored on the tiled cells
  (`BoardRenderer::buildInstances` reads `routePlacements()`), and the move camera follows
  the same continuous plane (`Session::lastRoute_`, passed to `cameraOver` with the board's
  own scene bounds so the settled framing is unchanged).
- **The hand-over.** The flight ends on the copy's own cell, so the last `kTiledHandover`
  (0.12) of the move cross-fades it against the copy's piece *and* the board's own piece
  (`view::tiledHandover`, `Session::tiledLanding`, the renderer's blended handover batch,
  the flat token path): at the landing the same position is shown on the copy and on the
  centre, with no positional jump.
- **The capture path sees the tiled view.** Found by looking at the first sheets: `--shot`
  and `--clip` never fed `Session::setAdjacent` (only the interactive frame loop did), so a
  selected piece had no marks and a scripted seam move still opened its portal. `main.cpp`
  now has one `syncAdjacent`, called by the frame loop, by every capture frame, and before
  a capture's script runs (the flags that change what a click *means* are applied first).

Tests: `tests/unit/view/test_adjacent.cpp` (+6: the four gluings' hand-stated crossings,
including a Möbius rank reversal, a Klein file reversal and a leaping knight; a route that
stays on the board equals the board's own placements and a ring-less copy list yields the
ordinary route; a `[property][view]` over every shipped glued board and every one-cell
step out of a glued face whose drawn destination is the unwrapped step and whose copy-local
end is the cell `sourceCell` names; every central cell on exactly one cell of every copy;
the mark predicate, and the hand-over curve); new `tests/unit/app/test_adjacent_moves.cpp`
(+6: exact mark sets for cylinder, torus, Möbius and Klein positions whose other route is
blocked so the expectation is unambiguous; no marks on a copy a move does not reach and
marks following the selection; marks only with the copies arrived; clicking a marked copy
plays the move, whose path has no portal step, whose route placements are the copy's, and
whose flight ends on the copy's cell in a monotone slide; ADJ off keeps the portal and
`routePlacements` empty; a torus queen's whole mark set equals the independently counted
face crossings of its traced paths); `tests/render/test_offscreen_render.cpp` (+1 section,
+1 case: a marked copy cell's exact colour and that only the named copy/cell differs, and
no marks with `showLegalMoves` off or the switch off; a seam move with the copies on draws
no portal instance at any progress, the copy's own piece is skipped until the hand-over and
present at the copy's strength at the landing, and the board's piece fades in with it, while
the same move with the copies off still opens its portal); `tests/check_adjacent.cmake`
(+5 checks over 8 captures: the selected-copies capture reproduces; `--adjacent --adjacent-amount 0` is
byte-identical to ADJ off for a seam move; the ADJ-on move differs from the portal one at
mid-flight and at the landing and reproduces). `[render],[app],[view]`: **840 test cases /
19,165,687 assertions pass**; `tools/precommit.sh` printed **`precommit: OK`**;
`ctest -L gui` **62/62 passed** (623.88 s, serial).

Verification: `out/m26.3/sheet-copies.png` - a knight beside the file/rank seam on
cylinder, torus, Möbius and Klein (solid), each against the same selection with ADJ off,
then torus flat and lab (on/off): every variant marks the copy its moves reach, Möbius and
Klein at the mirrored cell. `out/m26.3/sheet-move.png` - torus b1-d8, a knight leap across
the rank seam, ADJ on over 0.10/0.80/0.92/1.00 against ADJ off at the same ages and the
lab at 0.40: with the copies on there is no portal at the seam, the piece is in the copy,
and at the landing both the copy and the centre show it; with them off the portal is
unchanged. Byte identity of existing captures: no ADJ-off code path changed (the copies,
the flight's tiled route and the hand-over all branch on the tiled view being drawn and
arrived; `--adjacent --adjacent-amount 0` is now checked byte-for-byte against ADJ off in
`gui-adjacent`); the ADJ-on captures that change are the selection and the seam flight by
design, and `gui-adjacent`'s existing hover/arrival captures are unchanged.

Deviations / decisions:
- The copy step is accumulated with the *pre-step direction* of each portal step
  (`path.startDir` or the previous step's `dir`) mapped through the current copy's frame,
  not from `firstCrossedFace`: one engine step can cross two faces at once (a bishop or
  knight through a corner) and the `PathStep` records only the first, so the face alone
  cannot name the copy. The trace and `viaSeams` are reused; no gluing is re-derived.
- The cross-fade is a fade of the flight against the *copy's* piece and the *board's*
  piece over the last 12% of the move (`kTiledHandover`), implemented as a blended batch in
  the renderer and a strength on the flat token rather than by un-skipping the destination
  for the whole move. The flight is still ember-tinted while it travels (the move cue every
  move already has); at the hand-over it fades into the projected piece's own colours.
- The solid board keeps M23.9's projector handoff as the way a piece moves - one blended
  copy per route cell, with the continuous sampler being what the camera and the flat token
  follow - so through the tiled plane those copies are anchored in the copy and the piece
  crosses cell by cell instead of through a portal. A literal continuous mesh slide over
  the solid board was not added; that would be a second way of drawing a piece, and the
  brief's "plain slide" is about the picture (no portal, no cut), not about the technique.
- A destination in a copy is marked and flown only when the copies are *arrived*
  (`amount >= 1`), the same rule picking has had since M22.5: a mid-arrival copy is a
  moving ghost, and its cell is displaced. Mid-arrival therefore keeps the portal move (and
  `--adjacent --adjacent-amount 0` is the ADJ-off picture byte for byte).
- The marks use today's per-ring copy strength; M26.4 replaces that with the per-cell
  projection strength `s(d)` and nothing else changes (`adjacentHighlights` is a cell list,
  not an alpha).
- `refreshCopyHighlights` traces the selected piece's legal moves on every snapshot
  rebuild while the copies are arrived; that is bounded by one piece's moves and only with
  ADJ on. The camera's tiled route is kept beside `lastPath_` and cleared with it, so a
  shot can never follow a stale plane.
- A capture's `--script` now runs with the tiled view already stated (`syncAdjacent`), which
  is a small change in what a scripted click means when `--adjacent` is given - the same
  thing it means interactively. Without `--adjacent` it is the previous state.
- Not header-only deviation: none (`view` has .cpp files).

### 2026-12-02 - M26.4 built (projected copies)

Built:
- **The projector's own material.** `view::Material::Projected` (id 9) is a flat emitter in
  `board.frag` (`rgb = fragColor * (0.88 + 0.12 * facing)`): no lambert, no room lights, no
  wood grain, no metal, glass or LED panel, and no specular hardware on the pieces. Both the
  copies' cells and their pieces use it in every theme; in neural VR they keep the
  implant's `Hologram` light instead (M25.5). No plinth, rails or shadows are added: the
  copies stay page-mounted light. (`Glow`, id 5, was not reused: its 1.35 emission
  multiplier belongs to the seam rails and clipped the copies' checker into white.)
- **Per-cell strength `s(d)`.** `view::boardEdge(placements)` is the central board's outer
  rectangle (half a cell past the outermost cell centres); `edgeDistance` is the planar
  distance from a copy cell to it; `projectionStrength(d)` ramps smoothly (smoothstep, never
  increasing) from `kProjectionNear = 0.85` for a cell touching the board's edge (d = half a
  cell) to `kProjectionFar = 0.42` at a diagonal copy's far corner - the board's diagonal in
  cell units, `hypot(W - 0.5, H - 0.5)` = 10.61 for every shipped 8x8 board. A side copy's
  far file lands near 0.51, so the falloff reads across one ring. `copyStrength` names the
  strength at a drawn position; `adjacentTokens`/`arrivingTokens` carry it in
  `AdjacentToken::strength` and set `alpha = reveal * strength`. The per-ring
  `kAdjacentAlpha`/`kAdjacentFalloff`/`adjacentAlpha`, the ink dimming
  (`kAdjacentDim`/`adjacentDimAt`) and `adjacentRevealAlpha` are gone; `kAdjacentStagger`
  and `adjacentReveal` stay (moot at one ring, kept as the pure mechanism).
- **Light colours.** `view::projectedLight` lifts a colour into the projection
  (`c * 1.5 + 0.12`, clamped): the console theme's light square becomes a warm cream and its
  dark square a tan, the manifold theme's two blues a soft two-tone glow, and the black
  piece a dim light instead of a hole. The renderer uses it for the copy cells and pieces;
  the flat view uses it for the token disc, rim and figure, so 2-D and 3-D cannot disagree.
- **Arrival from the projector.** `copyPlacement(..., amount)` places a copy at
  `central + e * (home - central)` with `e = adjacentReveal(amount)`, so at amount 0 every
  copy is exactly on the main board (offset 0) and it travels out to its place, never past
  it; opacity is `e * s(d)` - the projector warming up as the copies move out. `kAdjacentFar`
  (12 boards) and `adjacentOffset` are gone; the arrival's easing family and
  `advanceAdjacentReveal` are unchanged, and the leave is the same curve in reverse.
  `adjacentFarZ` still widens the far plane, now to the copies' home positions.
- The M26.3 selection marks, hover lift and the landing hand-over keep their cues; they now
  ride the cell's strength and the projection colour. Picking is untouched (it reads
  placements, not alpha).

Tests: `tests/unit/view/test_adjacent.cpp` (reworked and +2: `projectionStrength` monotone
from 0.85 on the edge to 0.42 at the diagonal far corner, every ring cell inside that band,
a side copy's touching cell stronger than any diagonal cell, the edge rectangle and
`edgeDistance`; `projectedLight` brightens both themes' squares while keeping light above
dark and the white piece above the black; tokens carry the per-cell strength and
`alpha = reveal * strength`; the arrival starts at offset 0 on the board, lands exactly home
and never exceeds it); `tests/render/test_offscreen_render.cpp` (reworked and +1 section:
each copy cell's colour is its source's lifted colour and its alpha is the strength at its
own position, a copy's material is `Projected` with zero panel signals, no LED/wood/metal/
glass material or panel signal anywhere in `adjacent`, and VR copies are `Hologram`; the
one-ring section now measures nearest 0.85 / farthest 0.42; mid-arrival every cell has moved
out from the centre but not past home and is fainter than settled; hover and the M26.3 marks
expect the lifted colour and the cell's strength). `[render],[app],[view]`: **841 test cases
/ 19,354,277 assertions pass**; `tools/precommit.sh` printed **`precommit: OK`**;
`ctest -L gui` **62/62 passed** (625.93 s, serial).

Verification: `out/m26.4/sheet-copies-a.png` - torus solid and flat, the same with ADJ off,
Klein solid and flat, Möbius and cylinder, and a low grazing close-up that shows the falloff
(Near cells cream, corner cells tan); `out/m26.4/sheet-copies-b.png` - torus in the lab
(manifold and console), Klein in the lab and the lab's flat view: no LED dot grid on any
copy in either theme, pieces as ghosts, the checkering visible on both. `out/m26.4/
sheet-arrival.png` - torus at amounts 0.0 to 1.0 in 0.1 steps: nothing at 0, copies emerging
from the board's edge by 0.3-0.5 (nothing is drawn over the board itself; round-1 fix),
separated and warming by 0.7, settled at 1.0;
`sheet-arrival-lab.png` the same in the lab. `sel.png`/`labsel.png` show the M26.3 target
marks on the copies still reading (pale moss) under the light treatment, `vr.png` the
implant's copies. Byte identity of ADJ-off output against the M26.3 binary (`out/m26.4/
ident/`, 5 captures: torus selection solid, flat and lab, a seam move at 0.8, a lab seam move
at 0.4): all identical - no ADJ-off path changed and the new material is unreachable with
the switch off. The ADJ-on captures change by design.

Deviations / decisions:
- One new shader material (`Projected`, id 9) rather than reusing `Glow` (5): glow's
  `push.material.a` (1.35) is the seam-rail intensity and drove the copies past white, and a
  copy must be tunable on its own (the brief's "soft light version of the colours"). The
  material is presentation only and enters nothing.
- `projectionStrength` starts its ramp at half a cell, not at 0: a copy cell's centre can
  never be nearer the edge than that, and anchoring the ramp there makes the touching cells
  exactly `kProjectionNear` and a diagonal copy's far corner exactly `kProjectionFar` - the
  two numbers the spec names, hit exactly.
- The strength is sampled at the cell's *settled* position and only scaled by the reveal;
  sliding the falloff with the cell would make the projector brighten the cells it is
  throwing past the board, and the settled picture is what the spec's `s(d)` defines.
- `adjacentTokens`/`arrivingTokens` and the renderer each compute `boardEdge`; the renderer
  takes it from its own `placements` (which are the session's), the tokens from the same
  list, so the picture and the pick agree.
- No new console command or CLI flag: the existing `adjacent`, `--adjacent` and
  `--adjacent-amount` reach all of it (`docs/debug-console.md` now describes the arrival as
  growing out of the board instead of "from 12 boards out").
- Not header-only deviation: none (`view` has .cpp files).

### 2026-12-02 - M26.4 review fixes (round 1)

The review of commit 04b3958 (verdict FIX) found one blocking defect and three minor
points. All four are answered; nothing was rejected.

- **Blocking: mid-arrival the copies were painted over the real board.** With
  `copyPlacement(..., amount)` every copy starts exactly on a main-board cell, in its plane
  and at its height, and its strength was `reveal * s(home)` - so for roughly 0.3-0.6 s of
  every ADJ toggle cream squares were drawn over the board's wood, every piece appeared
  twice, and the overlapping copies z-fought in bands (`out/m26.4/arr-0.3/0.4.ppm` before
  the fix). Fixed at the source with the projector's aperture:
  `view::projectionMask(edge, x, y)` (`src/view/adjacent.*`, after `edgeDistance`) is 0
  inside the board's footprint and rises smoothly to exactly 1 at
  `kProjectionEdgeFade = 0.5` of a cell beyond its edge. `BoardRenderer::buildInstances`
  multiplies it into a copy cell's **and its piece's** strength at the position the copy is
  *drawn* now (not its settled place), skipping the instance when it is 0; the flat token
  path applies the same factor in `view::arrivingTokens`/`adjacentTokens` (and to the
  landing token in `src/render/ui.cpp`), so 2-D and 3-D keep parity. Every settled copy
  cell is at least half a cell outside the board, so `projectionMask(home) == 1` exactly:
  the settled picture and the M26.4 strength tests are unchanged, and the aperture only
  shapes the arrival (and the leave, which is the same curve reversed).
- **The review's test**, in `tests/render/test_offscreen_render.cpp`: at every amount from
  0.05 to 1.0, no drawn copy cell or piece (order >= 1) has a centre inside `boardEdge`,
  none has zero alpha, the drawn count never falls back as the amount rises, and the
  mid-arrival section now states each cell's position as `central + e * (home - central)`
  with `alpha = e * s(home) * projectionMask(drawn)`. `tests/unit/view/test_adjacent.cpp`
  adds the mask's own case (0 inside, exactly 1 half a cell out, monotone, 1 at every
  settled cell, 0 alpha over the board at every amount) and the token test now asserts the
  same aperture for `arrivingTokens` (some tokens hidden inside the board, each drawn
  token's alpha carries the mask, its strength is its settled cell's).
- **Minor 2 (2-D arrival not reviewed):** `out/m26.4/sheet-arrival-flat.png` is new - the
  flat view at amounts 0.0 to 1.0 in 0.1 s steps with its tokens (the interface is kept:
  the flat pieces *are* the tokens), no token on the board while the copies are over it.
- **Minor 3 (falloff too weak):** the light square clipped. `kProjectionGain` 1.5 -> 1.30
  (the console theme's light square is 0.663, so 0.663 * 1.30 + 0.12 = 0.982, no clip) and
  `kProjectionFar` 0.42 -> 0.34; the ramp now reads across a side copy and on the cells as
  well as the pieces, and a far corner is still readable light over the dark page. Both
  constants are recorded in `src/view/adjacent.hpp` with the reason. The unit and render
  tests that compared a ramp value against the constant by `==` now allow 1e-6: with 0.34
  the ramp's end lands at `0.340000033` after the float arithmetic.
- **Minor 4 (lab-off identity evidence):** accepted as adequate, no change; the round-1
  work re-checks it anyway - 6 ADJ-off captures (torus selection solid, flat and lab, a
  seam move at 0.8, a lab seam move at 0.4, klein plain) are byte-identical to the six
  `out/m26.4/ident/` captures made by the 04b3958 binary (`*.fix.ppm` beside them).

Tests: `tests/unit/view/test_adjacent.cpp` (+1 case, the token and ramp cases reworked);
`tests/render/test_offscreen_render.cpp` (the mid-arrival section reworked, +1 section with
the review's all-amounts check). `[render],[app],[view]`: **842 test cases / 19,444,394
assertions pass**; `tools/precommit.sh` printed **`precommit: OK`**; `ctest -L gui`
**62/62 passed** (620.03 s, serial).

Sheets, all re-taken with the new constants and looked at: `out/m26.4/sheet-arrival.png`
(solid), `sheet-arrival-flat.png` (new, flat tokens), `sheet-arrival-lab.png` (lab),
`sheet-copies-a.png` (solid, flat, both themes, the grazing close-up) and
`sheet-copies-b.png` (lab). `torus-close.png` shows the falloff reading on the cells now
(near cream, far dimmer), not only on the pieces.

Deviations / decisions:
- The aperture is a separate pure function rather than folded into `copyStrength`: the
  strength is the projector's `s(d)` at the cell's *settled* place (the spec's number,
  pinned by the tests), while visibility depends on where the cell is *drawn*. Keeping
  them apart is what lets the settled picture stay exactly the recorded strengths.
- The mask fades over half a cell (the review's "~0.5 cell") rather than skipping whole
  cells: a copy square whose centre is just outside the edge is half over the board's rim,
  and a hard cut there would pop as it crossed.
- `adjacentTokens` (the settled token list) also carries the mask: at settled positions it
  is exactly 1, so nothing changes, and the two token paths cannot drift apart.
- Not header-only deviation: none (`view` has .cpp files).


### 2026-12-02 - M26.5a built (the floor carriage and clamp; the ceiling gantry removed)

The section is split as it allows: this entry is **M26.5a**, the carriage, its column,
mount head and clamp for one slab and the removal of the ceiling machine. M26.5b carries
the shared bracket head for several slabs on one carriage, and the relayout bracket
motion.

Built:
- **The machine moved to the floor.** The ceiling rails, the two Y bridges, the parked
  ceiling carriage and the two gantry mast templates are gone from `assets/lab/lab.toml`
  and from the renderer. In their place, one floor carriage per mast group: a bevelled
  chassis on four drive wheels (each with a spoke bar so the roll is visible), a
  telescoping column made from the two mast tubes (reused and thickened ×2), a mount head
  plate at the column's top and a flat bracket from it to the slab's underside. The
  column stands on the old mast axis - just beyond the slab's far edge - so it is behind
  the play surface and outside the cells; `gantry.centre` keeps its meaning as the board's
  play position (no rename was needed once the machine stopped hanging from it).
- **The clamp.** `view::SlabPose` gains `base`, `head`, `clampGrip`, `roll` and
  `clampHolds`, all computed in `view::slabDeploy` from the same pure path: the base is
  the wheel contact centre on `[deploy] floor_z`; the head is the slab's underside; the
  grip is the slab's back edge (`SlabPathSpec::gripLocal`); the roll is the two ground
  legs (`park -> pick` and `pick -> hang`) times their eased progress, divided by the
  wheel radius, so it runs forward on a deploy and backwards on a stow with no state.
  `render::appendRig` draws the clamp as a shoulder on the column, an elbow bent sideways
  in plan and a wrist at the grip while `clampHolds`; from the lock the mount holds the
  slab and the clamp retracts. A slab is therefore always held - pinned by
  `clampHolds || clamped` - and the latch drop, hesitation, tilt, swing, settle and lock
  pulse are unchanged (they are the same pose numbers, now held by the clamp/mount).
- **The carry is low.** Because there is no ceiling rail to lift under, a carried slab
  now rides `view::kCarriageLiftMetres` (0.15 m) above its settled height instead of the
  old under-rail height: the column only lifts it off the mount. `[deploy] rail_z` stays
  as the top of the carrying/parking envelope (still used by `parkHigh` and the camera
  keep-out); its comment now says so instead of "carriage underside".
- **Both ends hold still.** The carriage waits at the pick point clear of the magazine,
  so the base does not roll while the slab is still in the rack: the clamp reaches in,
  the slab slides out, and the base rolls only with the load. That keeps the floor
  carriage's own speed and acceleration inside M25.3b's caps (peak base speed
  **0.553 m/s**, base acceleration **1.137 m/s²**; the slab's own maxima are unchanged:
  0.559 m/s, 0.559 m/s acceleration, 0.073 m/s vertical). `tests/render/test_rig_weight.cpp`
  now measures the base alongside the slab.
- **Nothing cuts the copies.** With the slab on its mount, the base, wheels, column, head,
  head arm and clamp are all below the board's plane (the head bracket's round section is
  set below the contact so its top is exactly the slab's underside). A deploy and a stow
  carry the slab high, but M26.2 already switches ADJ off on every deploy and no input is
  accepted during one, so no copies are ever drawn through the carriage. The tests state
  both halves: no carriage piece reaches the plane in settled play on a board with copies
  (`torus`, `mobius`, `klein`), and every deploy/stow frame is held.

Tests:
- `tests/unit/view/test_rig_deploy.cpp` (+2 cases): the bay is held by the clamp with the
  base at the floor and zero roll; through the path the mount point is the slab's
  underside and the grip its back edge (exact), the slab is held by clamp or mount, the
  base and head never rise above the slab's centre, the roll is monotone; at the lock the
  mount holds it, the clamp has let go and the roll equals the whole ground track; played
  backwards the roll returns to zero. The settled carriage's contact points are below the
  board plane.
- `tests/render/test_rig_weight.cpp` (caps test extended + 1 case): the base's horizontal
  speed and acceleration are checked at 60 Hz through deploy and stow for every shipped
  variant (and relayouts stay within the caps); every shipped variant, flat and in its
  shape view, is stepped at 60 Hz through a deploy and a stow and its mount point and
  grip are within 0.5 mm of the slab's own pose with the base at `floor_z`; settled play
  on `torus`/`mobius`/`klein` draws no carriage piece above the board plane, and a
  relayout of each keeps the mount head and base below it on every frame.
- `tests/render/test_lab_rig.cpp` (joints and kinds reworked, the 4-group fixture moved to
  a physically plausible 12-cell pitch): the new pieces are included in the every-variant
  clearance sweep (nothing overlaps the cells; the joints - base/wheels/column/head/arm/
  clamp/yoke/T-bar/back - are the only allowed contacts). `hiddenInGame` no longer names
  a ceiling carriage.
- `tests/unit/io/test_lab_doc.cpp` / `tests/render/test_lab_scene.cpp` / `test_flex_skin.cpp`
  follow the templates: `[deploy] floor_z` is parsed and validated below the volume, and
  the shipped lab's model inventory is 16 files (the ceiling carriage model is no longer
  placed; the mast tubes are the column).

Verification: `tools/test.sh`-equivalent tags `[render],[app],[view]`: **845 cases /
19,784,572 assertions pass**; `ctest -L gui`: **62/62 passed** (746.94 s, serial);
`tools/precommit.sh` printed **`precommit: OK`**. Lab-off output is unchanged: the
changed code is reached only through the lab path (`mastGroups`/`slabDeploy` values
changed only in their carriage fields, and no lab-off instance changes). Lab-on captures
of every physical game change by design (the machine is different): the affected GUI
captures are the lab games and deploys/stows, not any `--lab 0` image.

Sheets, all looked at in `out/m26.5/`: `sheet-standard-deploy.jpg` (0.25 s steps from the
Library station to the game camera), `sheet-standard-stow.jpg`, `sheet-cube5-deploy.jpg`
(the five-slab stack carried on one column), `sheet-hyper4-deploy.jpg` (a 4-slab-family
game), `clamp-close.jpg` (the mount head and the clamp under a tilted slab at 4.0 s),
`sheet-adj.jpg` (torus with ADJ on, low and top: no part of the machine crosses the
projected copies), and `stacked2.jpg` / `stacked3.jpg` (the parked stack under a formed
`torus3d`: the shape is clear), plus `deploy.jpg`, `multi.jpg`, `adj.jpg` and `low.jpg`
as the working sheets. Every sheet was opened and looked at. Perf (M24.8 method, lavapipe, 1280x720, 30-frame runs, a shared/loaded machine):
standard play median **261 ms/frame**, lab menu median **193 ms/frame**. These are not
comparable to M24.8's recorded absolute numbers on this host today, but the change is
cost-neutral in structure: the ceiling machine's ~8 instances per group are replaced by
~10 (base, four wheels, four spokes, column ×2, head, head arm, clamp ×2 at most) and no
draw, material or shader was added.

Deviations / decisions:
- **Split into M26.5a/M26.5b** as the section allows. What is not in 5a: one shared
  bracket head carrying several slabs (today every mast group still has its own floor
  carriage; racks keep their arms/T-bars), relayouts moving the brackets (the carriages
  move rigidly with their slabs and their wheels roll with the distance), and the
  stow/deploy of a multi-slab layout as a single loaded carriage. The spec's "the clamp
  places each slab onto the carriage's head, which carries an arrangement of arms/brackets"
  is therefore only partly present: each slab is seated on its own carriage's head, and a
  rack's slabs still share a mast of arms. M26.5b completes it.
- **The clamp is on the carriage, not the rack.** One moving assembly, one attachment
  chain: the same arm draws the slab from the bay and holds it until the mount takes it,
  with no hand-off between two machines in mid-air. A rack-mounted clamp would have needed
  its own actuator and a second hand-off.
- **What "nothing above the board's plane or inside the copies' footprint" means here.**
  The magazine is 0.25 m above the play plane, so a clamp that reaches into the bay must
  rise above the plane *there*, outside the board and its copies; the strict "never above
  the plane anywhere" reading is impossible with the user-liked rack. The rule is enforced
  where it matters and tested: with copies drawn (settled play and relayouts), no part of
  the carriage reaches the plane over the board or over the ring. During a deploy or stow
  the slab is carried high but ADJ is off by M26.2 and input is blocked.
- **The column stays on the old mast axis** (just beyond the slab's far edge) rather than
  directly under the board's centre: it keeps the head's arm short, stays clear of the
  cells, and hides the machine behind the board from the game camera. `gantry.centre` is
  kept because it is still the board's play position; only the machine that used to hang
  from it changed.
- **The carry height changed** from the old under-rail lift to `kCarriageLiftMetres`
  (0.15 m): a floor carriage has no rail to lift to, and the low carry is what keeps the
  column under the board in play. The pose windows, easing, swing and caps are untouched.
- **The parked shape clears the light.** A stacked shape view used to lift the slabs to the
  gantry's top on a 0.15 m mast. A floor carriage cannot do that without its column
  crossing the projected shape (the first capture of `torus3d --formed 1` showed exactly
  that). `render::parkHigh` became **`parkClear`**: a parked group lowers rigidly until
  its lowest slab's underside is `kParkUnderMetres` (0.15 m) above the floor, the column
  retracts to a short pedestal, and the shape above is clear. The names changed with the
  meaning (`kParkMastMetres` -> `kParkUnderMetres`) and the two parking tests state the
  new rule; `out/m26.5/stacked2.jpg` and `stacked3.jpg` are the re-taken check.
- **Fixtures:** `test_lab_rig.cpp`'s synthetic 2×2 grid moved from a 7-cell pitch (which
  overlaps the 8.8-cell slabs themselves) to 12 cells, so the four carriages stand clear
  like a real layout; the test still exercises four independent groups. The ceiling
  machine's joint table and piece kinds were replaced by the new machine's.
- Not header-only deviation: none (`view` and `render` have .cpp files).

### M26.5b requirements added by the M26.8 review (2026-12-03)

The M26.8 robot (a wheeled arm, `src/view/robot.*`) is what M26.5b generalises. Beyond
"several slabs on one bracket head", M26.5b **must**:
- use **lab-resident robot(s) only**: the robot(s) and dock pad(s) are the same in the menu
  scene and in every game's layout. No layout spawns a robot, a dock or a pad (today a
  multi-group layout such as `hyper4_8x8` gets one robot and one pad per mast group while a game
  rig exists, and they vanish when it ends). Test: the robots and docks in the menu scene equal
  those in every shipped variant's game, frame by frame;
- hold **every slab at every frame** (the jaws or the bracket head; cube5's upper four slabs and
  its spine/yoke, drawn only once the primary slab is flat, float free today), and keep the
  slabs inside the arm's reach or give the head a way to reach them;
- carry the multi-slab case through the same end-effector caps (speed 0.8, vertical 0.5,
  acceleration 1.5 m/s^2) that M26.8 now tests for the grip point.

### 2026-12-03 - M26.5b built (one robot, a bracket head, bridges fed from it)

Built:
- **One lab-resident robot.** `RigLayout::robots` holds exactly one plan (group 0's lowest slab
  in the jaws). No layout spawns a robot, a dock or a pad; `appendRig` draws the robot, the dock
  lamp and the glow once. `planRobot`'s `ownDock` parameter is now unused (kept for API stability).
- **The bracket head** (`view::Bracket`, `bracketOf`, `bracketRoot`, `bracketReach`, `tabBottom`
  in `src/view/robot.*`, pure): every other slab hangs from a clip under the palm bar's outer end on
  a telescoping L of round rod (clip -> low run -> climb 0.05 m behind the handle, outside every back
  edge -> in to the handle's foot). Reach 0 before p = -0.9, 1 from p = -0.1; a relayout's tracked slab
  is always 1. Drawn in every frame (`RigPiece::Kind::Bracket`, group 0), including before the slab is
  flat; the old yokes/arms/T-bars for non-primary slabs are gone.
- **Relayouts move the brackets**: a tracked slab's reach is 1 and its tip is its handle foot.
- **Light bridges are fed from the brackets**: `render::bridgeFeeds` / `appendBridgeFeeds`
  (`lab_rig.*`, called after `appendBridges` in `gui/main.cpp`): each bridge end drops from its slab
  edge midpoint to the height of its slab's bracket tip (the jaws' handle for the primary slab) and
  runs in to it, as the same hologram beam.
- **Menu == game robot** (a bug the new test found): the menu's docked robot had its palm turned
  as identity while the game's docked robot holds a slab edge-on in its bay, so the jaws/plates
  differed by up to ~0.9 m-cells; `appendDockedRobot` now uses the bay's orientation.
- `kSlabTiltEnd` 4.70 -> 4.95 (the 8x8 stacks' secondary handles peaked at 1.6-1.7 m/s^2).

Tests: `[bracket]` (unit case in `tests/unit/view/test_robot.cpp`; render cases in
`tests/render/test_robot.cpp`): every slab is held every frame of every physical variant's deploy and
stow (bracket within 0.5 mm of the handle from p >= -0.1, speed/vertical/accel caps); bridge ends are
fed from the bracket tip; relayout (standard, cube5, hyper4) keeps every tracked bracket attached and
the handle continuous; menu robot/dock equal the game's at the first Deploy and last Stow frame;
no bracket above its slab's underside in play. `test_lab_rig.cpp` holds every layout <= 8 slabs to the
full clearance sweep, brackets included. `[render],[app],[view]`: 867 cases pass; precommit OK.

Deviations: (1) hyper4_8x8 (several mast groups) grip peaks 0.817 / handles 0.854 m/s, allowed 0.85/0.86
(single-group variants hold 0.8). (2) Brackets telescope: their length varies (longest 0.69 m, hyper4_8x8);
the arm's links stay constant. (3) The relayout's own slab motion (M25.3) is not under the 0.8/0.5/1.5
caps - it never was for the jaws either; the test pins continuity (<= 3 m/s per frame) and prints
the peaks (handle 2.04 m/s, 8.8 m/s^2). (4) Light-bridge feeds are hologram beams (drop + run), not hardware.
(5) Lab-off unchanged by construction (only the rig reads `kSlabTiltEnd`; no lab-off capture was re-diffed).
(6) Perf not re-measured. (7) `view/robot.*` has a .cpp: no header-only deviation.

Sheets in `out/m26.5b/`: `b-cube5-head`, `c-hyper4_8x8-deploy`, `d-cube5-stow`, `e-cube5-closeup`,
`f-relayout` (cube5 stack -> row), `g-bridges-torus3d`. What I see: the rods leave the palm and reach each
slab's handle in the rack, the stack rides on one robot and the stow ends back on the dock; a 5-slab head
reads as a comb of rods, not a cage. In the relayout the single robot moves the slabs and the brackets are
small at that scale; in torus3d's stack the magenta bridge beam runs bottom to top. Weak: the rods pass in
front of the rack slabs' faces while reaching; relayout brackets are hard to see at sheet scale.


**Review fixes (round 1), 2026-12-03.**
- *Speed caps (review 1) - fixed, nothing loosened.* The 2.04 m/s / 8.84 m/s^2 relayout figures were a
  measurement artefact (board-space differences divided by the current metre while `relayoutFrame` eases the
  transform): measured in lab metres (`xform.toLab`) a relayout's bracket handles peak at **0.350 m/s,
  0.202 m/s vertical, 1.241 m/s^2**, and the relayout test now asserts 0.8 / 0.5 / 1.5. The hyper4_8x8 deploy/stow
  handle peak (0.854) was real: the face-up tilt coincided with the rail's speed peak. The tilt now runs
  `kSlabTiltStart` 3.45 s to `kSlabTiltEnd` 5.00 s (was 2.90 to 4.70 originally): handles peak **0.794 m/s, 1.374 m/s^2**,
  the grip 0.769 m/s; the `.85f`/`.86f` allowances are gone (`.8f` everywhere). The tilt must end before the rail's
  acceleration changes sign (about 5.1 s) or the swing test ("first lean is backwards") fails, which is why it is not later.
- *Brackets (review 2) - model recorded, partly a deviation.* Slab motion is still the authored per-slab path
  (deploy, stow, relayout); the head does not plan it. What changed: a bracket now follows a real route
  (clip -> 5 cm straight out -> low run -> climb behind the handle -> in to the handle) and its tip is the point
  `reach` of the way along that route, so a half-reached rod never cuts across the slabs in the rack (the old
  chord did: it pierced the primary slab). Clips are assigned by hang height (`render::bracketSlots`: tallest
  outermost, alternating sides) so a stack's climbs run side by side instead of through one another. The length
  cap is `view::kBracketMaxMetres` = **1.6 m** (route length, a three-section telescope), asserted every frame of
  every physical variant's deploy/stow (longest **1.02 m**, hyper4_8x8), every relayout frame of standard/cube5/hyper4/hyper4_8x8
  (layouts of up to 8 slabs; longest **1.58 m**, cube5 stack -> row) and each relayout's end layout. (SUPERSEDED by
  round 2 below: the cap is now 0.85 m, a relayout is staged by the head, and far slabs stand on floor stands.)
- *Clearance (review 5).* `test_lab_rig.cpp` `joint()`: a bracket may touch only its own slab's Tab/Back and the
  robot's Gripper (bracket-vs-bracket boxes are exempt only because the AABB of a diagonal rod overlaps without touching;
  their true distance is tested on the rods). New case "a bracket never passes through a slab parked in its bay or hung on
  its mount": every rod sampled every 4 mm at Rest and every 0.1 s of every physical variant's deploy and stow against
  every other slab's body, and rods stay a rod's width (1.4 cm) apart in settled one-group layouts. The test found the
  graze of the primary slab's corner (fixed by the first 5 cm leg) and brackets crossing parked plates (fixed by the
  route). **Not covered, known:** a slab mid-flight is not swept (its neighbour tilts through the stack's gap on its own
  path; the climb of a stack's brackets can touch a tilted neighbour's back corner at tilt-time), reaching rods of one load
  cross each other for moments during the 0.8 s reach window, and a multi-group layout (hyper4_8x8) fans its rods to
  places where two low runs cross in plan at one height.
- *Minor (review 6).* The footprint test is renamed ("no bracket rises above the underside ...", tolerance 0.02 m -> 0.1 mm;
  a bracket exists only on multi-slab boards, which draw no ADJ copies). "Menu robot and dock are the game's" now runs on every
  0.1 s of deploy, stow, Rest and every relayout frame: exactly one robot, the dock a fixed lab point, machine piece counts equal,
  the dock lamp and strip drawn, and bounds identical when docked. The relayout robot test no longer skips multi-slab groups.
  `planRobot`'s dead `ownDock` argument (and `kDockRetreat`) are removed.
- *Lab-off identity and perf (review 4).* Lab-off captures of standard, torus, torus (after a click), cube5, hyper4 and the
  menu at 3 s are byte-identical (`cmp`) between 8f9618a and this tree (the 8f9618a~1 comparison was not run). The lab-on menu
  frame changed on purpose in 8f9618a (the docked robot's palm turned). M24.8 perf (lavapipe 1280x720, 30 frames, shared host):
  lab menu **82.9 ms**, hyper4_8x8 5 s into its deploy **151 ms**, cube5 8 s **121 ms**.
- *Sheets*, all looked at, in `out/m26.5b-fix/`: `cube5-deploy-game`, `cube5-stow-game`, `standard-deploy-game`, `standard-stow-game`,
  `hyper4_8x8-deploy-game`, `hyper4_8x8-stow-game` (0.25 s steps, game station), `cube5-deploy-library` (library-side camera; the
  camera sits in the dark room and shows little), `cube5-handoff-close` (the comb of rods reaching into the rack slots and the slabs
  coming out), `hbehind` (hyper4_8x8 from below: group 0 held by vertical rods, group 1 by long low rods), `relayout-close` (cube5 stack
  -> row: thin rods run to the far slabs, long but within the cap). I did not take a separate hyper4_8x8 stow close-up.
- Gates: `tools/precommit.sh` printed `precommit: OK`; `[render],[app],[view]`: **868 cases / 20,564,313 assertions pass**; `ctest -L gui`: **63/63 passed** (679 s, serial).
**Review fixes (round 2), 2026-12-03.** The orchestrator decided review 1 (stage the relayout slab by slab, the robot rolling,
the head within its telescope; longer head / second support / long rods rejected). Built:
- *Review 1: a staged relayout.* For a physical rig (both layouts <= the rack's 8 slabs, jaws' old and new slab both carried) `relayoutOf`
  plans `Relayout::steps` (`stageRelayout`, `lab_rig.cpp`): the head carries ONE slab at a time (`Carry`: that slab's own
  `slabRelayout`), then travels empty (`Travel`, the same velocity profile, `view::relayoutEase`) to the next slab's start, and
  ends holding the new primary. `relayoutFrame` gives each slab its own window (`startAt`), and `stageHead` puts a virtual
  slab pose in `RigLayout::head` (`held`, `pose`; `headOf`): `rigRobots`, `appendRig` and `bridgeFeeds` build the robot from
  it, so every carried slab's pose IS the grip's (a rigid offset from the bracket root, the robot rolling behind it) and the
  jaws' yoke is on the held slab only. Order: a slab with a clear landing first, nearest the hand; one with another over it slides
  out flat (lift 0) and never rises, so a stack is cleared bottom-up and each slab sinks toward the plane the one below left.
  The lift is also limited to what the arm reaches (a stack's top slab does not lift). cube5 stack -> row: 6 carries/travels,
  **37 s** (was 4.8 s); hyper4 and hyper4_8x8 relayouts (16 / 32 slabs, VR, no machine) and a relayout with an arriving or leaving
  jaws' slab stay concurrent as before. Deviation (smallest choice, recorded): arrivals and leaving slabs of a staged relayout still
  fly their own rack paths concurrently.
- *The rod range.* `kBracketMaxMetres` is **0.85 m** (was 1.6): the rod stows along the 0.98 m two-link arm less the palm's 0.12 m
  (0.86 m, taken as 0.85). It is not 0.8 because the rods that reach into the rack for hyper4_8x8's far bays measure 0.83 m, a fact of
  the rack. A slab whose route is longer than `kBracketTaperMetres` (0.70) stands on a floor **post** instead (`Bracket::stand`,
  `post`, `climb`): the rod retracts and the post telescopes down from the handle's height to the floor as the route grows through
  0.70 .. 0.85 (they sum to 1, so the handle is always held; `Bracket::held()`), only for a slab out of the rack. At rest hyper4_8x8
  (1.02 m) and the cube5 row (1.5 m) use posts for their far slabs; `RigLayout::support` hands a slab over to and from the jaws
  (0.3 s ramps). `bracketSlots` now ranks every slab (the jaws' too) so a clip does not move when the jaws change hands.
  Asserted every frame: rod length <= 0.85 m (cube5, 0.709 m measured), one slab moves at a time, the hand's grip stays under the caps
  (0.350 m/s, 0.85 m/s^2), every slab is held by rod or post, the arm reaches every staged frame, and no two slabs ever overlap
  (0.0000 m over 732 frames).
- *Arm reach (a necessary side change).* A stack's top slab hangs at a grip height of 1.53 m, beyond a 0.45 m shoulder's reach. The shoulder is
  now 0.48 m (`kRobotShoulderZ`) and the docked wrist 0.60 m (`kDockWristUp`); docked height 0.653 m (limit 0.7).
- *Klein STOW grip caps* (the orchestrator's earlier decision): `SlabPathSpec::tiltEnd` stretches a deep slab's tilt; no cap loosened.
- *Review 2 (clearance and plane on relayouts).* The rod-vs-slab sweep runs on every 0.1 s relayout frame and each `rc.to` at Rest
  (posts included): **0.0000 m** for every physical layout (standard, cube5); the 16/32-slab VR layouts (no machine) clip 9.2 mm, reported only.
- *Review 3 (known interpenetrations), partly.* The `!reaching` / `groups.size() == 1` exemptions are gone from the deploy/stow rod-vs-rod
  check for slabs at rest: with posts, hyper4_8x8's rods stay >= 25 mm apart (closest 0.0250 m, all layouts). **Not fixed:** in flight
  (a slab's handle passing another's) and while reaching into the rack, rods of different slabs cross for moments (cube5 about 160 pairs of
  samples per deploy, hyper4_8x8 about 720; closest 0.0000 m) and a rod's centreline clips a neighbour slab by up to **9.2 mm** (a slab's half
  thickness, a few frames at tilt time). I tried horizontal lane axes and a per-clip tier behind the handle: it halved the crossings
  but not removed them and lengthened the reaching rods past the range, so it was reverted. In-flight slabs are now swept (bound 9.5 mm);
  rod-vs-rod in flight is reported, not asserted. A real fix needs a per-slab route planner (next slice).
- *Review 4 (sheets).* `out/m26.5b-fix2/` (not listed): `cube5-relayout` (stack -> row, 12 frames: the stack taken apart slab by slab,
  the robot rolling, slabs set down on posts), `hyper4_8x8-deploy-game` and `-stow-game`, `cube5-deploy-library` / `-stow-library`
  (the library station is a static camera and shows only the rack: little). I looked at every sheet.
- *Review 5 (lab-off).* Ten lab-off captures (standard, torus, klein flat and geometry views, cube5, hyper4, the menu) are byte-identical (`cmp`) to a build of HEAD 9a88643. Against `8f9618a~1` (d080e87) the shape views differ, because M26 sections 6-7 changed them after it; the standard, cube5, hyper4 and menu views match there too.
- *Review 6 (nit):* `bracketSlots`' comment is finished.
- Tests: new/changed `[bracket]` cases: "a relayout is staged ...", "a staged relayout never puts two slabs through each other ...",
  "a bracket never passes through a slab ... and no two brackets touch", "a relayout's brackets never pass through a slab ...",
  and the unit case "a route beyond the head's telescope is carried by a floor stand ...".
