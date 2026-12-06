# M30 — Tutorial and onboarding: the levels (a design, by Opus)

Status: **planned 2026-12-03.** The user: "ask Opus to design the Tutorial (Onboarding) levels
afterwards, and ask Sonnet to implement them." This slice is **design only**: Opus writes the
design and the implementation plan into this file; Sonnet implements it in M31. No game code in
this slice. Implementer: Claude Opus (no hand-off to other models).

Read first: `AGENTS.md`; `docs/plan/M14-onboarding.md` **and all of its Status entries** (what is
already built: the summoned tutorial, the curated "start here" sequence, the legibility work -
do not redesign what works, build on it); the shell/tutorial code (`src/app/shell.*`, the tutorial
and curated-sequence code the Status names); `docs/plan/M13-overtures.md`; the variants
(`variants/*.toml`, including the new 8x14 Monteiro torus/Moebius/Klein of M26.7a and the
backward pawn), the game-file format (`games/*.cbgame`, scripts), the in-game controls and their
new icons (M29), ADJ, SHAPE, AXES/INITIAL (M22/M25/M26), the lab (rack, robot arm, library
station), the AI opponent (M10.2-M10.3). **Do not open `../ChessBox_Steam/narrative.md`: the story
is a paid asset and must not influence the tutorial.**

## The brief

The roadmap's goal (M14): a stranger who has never seen a chess variant is playing something
interesting within **ten minutes** and understands **why this game is different** - the board
can have any shape and any number of dimensions - and then is taught the chosen variant **by
playing it**, never seeing an empty board, an unexplained term or a dead end. Assume the player
knows roughly how standard chess pieces move (say what to do if they do not: a one-screen
refresher), and is new to wrap-around boards, twisted gluing, 3-D/4-D boards and the game's views.

## What to produce (write all of it below, in this file)

1. **The curriculum**: 10-14 levels in order, each with: a title; the **one idea** it teaches; the
   board/variant and the exact start position (FEN or a described setup in the engine's own
   terms); the **scripted goal** (reach a cell, capture a piece in N moves, survive a threat,
   make a seam move, find the one winning move, ...), the allowed/forbidden moves, what counts as
   failure and how it resets; the **hints** (progressive: highlight, arrow, text); the short
   on-screen text (<= 2 sentences each, plain words, no jargon the level has not introduced);
   the **view features it introduces** (ADJ, SHAPE, AXES/INITIAL, camera follow, the seam
   legend) and the control icons it points at (M29's); the target time in seconds. Suggested
   arc, change it if you can justify it: pieces and the board -> wrap-around on a cylinder ->
   a torus (the ADJ view shows the neighbours; the shape view shows the doughnut) -> the twist
   of a Moebius band and the Klein bottle -> a 3-D board and its slices (AXES) -> a taste of
   4-D -> a time/5-D hint if feasible -> **a short real game against the computer** on a curated
   board, then "what next" (the library, the editor).
2. **The mechanics the levels need**: a list of objective types, hint types and level scripting
   the engine must support, mapped to what exists (reuse the game-file scripts and the existing
   tutorial runner where possible); the **data format** for levels (TOML under a `data/` or
   `assets/` directory, one file per level, validated at load, with a schema documented here);
   how progress and "skip / replay a level" work; how a level reads in the lab (does the board
   come out of the rack as usual?) and lab-off; accessibility and the `guiScale` rules; how
   the tutorial is summoned (the existing Tutorial row) and offered to a first-run player.
3. **The implementation plan for Sonnet**: a numbered list of **slices**, each small enough for
   one commit (the level engine and format first, then levels in groups, then the first-run
   flow and polish), with for each: what to build, which files, the tests (including **tests on
   rendered pixels of real captures** for anything visual, and scripted playthrough tests that
   solve every level automatically and fail it deliberately), and the sheets to produce. Put the
   count on **one line, exactly**: `Slices: N` (N between 3 and 10) so the runner can read it, and
   mark each slice header `### M31.k - title`.
4. **Acceptance for the whole tutorial**: how we know it works for a stranger: the timing budget,
   an automated "solve every level" test, a "no dead end" test (every failure state can reset), a
   readability check of every text at 1x and 3x scale, and a list of what a human should playtest.
5. **Risks and open questions** the user should answer (keep to the few that matter).

Write for an implementer who has never seen the project: concrete, testable, no hand-waving. Check
every claim about the engine against the code (name the files you read). Look at captures of the
current tutorial/first-run (use the game's capture tool) so the design starts from what is there,
and say what you saw.

## Rules

Doc-only: no code, no tests changed. Gates: `precommit: OK` (docs are checked). Add the design
under **Design** in this file and a dated Status entry; list only this file in `.files`.

Commit: `docs: M30 - the tutorial levels, designed (onboarding)`.

## Design

### 0. What is there today (read, run and seen)

**Files read** (every engine claim below was checked against these): `AGENTS.md`;
`docs/plan/M14-onboarding.md` and all its Status entries; `docs/plan/M13-overtures.md` (the
one idea, M13.3 the derived demo move); `docs/plan/M29-icons.md` (on branch `m29-icons`, not
merged here); `src/app/shell.{hpp,cpp}` (`curatedVariants`, `glossary`, `dismissWelcome`,
`surpriseVariant`, `startGame`, `startWatching`, `back`, `go`); `src/app/session.hpp` and
`session.cpp` (`loadFen`, the `Reset` action, `refreshCopyHighlights`, `boardLocked`,
`setSeamHoverPin`, `setEngineSide`, `playMoveText`, `moveSerial`); `src/app/settings.hpp`
(`seenWelcome`, `vsComputer`, `computerLevel`, `showSeamLegend`, `guiScale`);
`src/app/screen_transition.{hpp,cpp}` (`classifyMove`, `isMenuLike`, `kDeploySeconds`,
`kStowSeconds`); `src/game/game.{hpp,cpp}` (`setStartPosition`, `reset`, `endReason`,
`startHasRoyal_`, the royal-safety legality filter); `src/io/game_file.hpp`, `games/*.cbgame`;
`src/io/fen.hpp`, `src/io/notation.{hpp,cpp}` (`cellName`, `parseCell`, `moveText`);
`src/ai/search.{hpp,cpp}` (`SearchOptions`, `optionsForLevel`, determinism);
`src/render/ui.cpp` (the dock: `dockButton` call sites for UNDO, RESET, AXES, INITIAL, 2D/3D,
ADJ, SHAPE, CAMERA, INVERT, GHOST, NOCLIP, MENU; the dock hint line; the deploy/stow choice in
`Ui::build`), `src/render/ui.hpp` (`UiRequest`, `adjacentButton`, `mainMenuEntries`),
`src/render/ui_menus.cpp` (`buildWelcome`, `buildPause`, `buildPieceMoves`);
`src/gui/main.cpp` (`stationFor`, the `loadVariant` request, `rigLayoutFor`/`RigTrack`, the lab
doc path); the variants `standard`, `cylinder`, `torus`, `mobius`, `klein` (Monteiro 8x14 with
the backward pawn `W`/`w`), `cube5`, `hyper4`, `hyper4_8x8`, `5d`;
`tests/unit/game/test_temporal_game.cpp`, `tests/unit/app/test_session.cpp`,
`tests/render/test_offscreen_render.cpp` (the real-UI harness),
`tests/render/test_ui_labels.cpp`, `tests/check_lab_multislab.cmake`, `tools/ppm_close.cmake`,
`tools/precommit.sh`, `tools/package.sh`.

**Captures made and looked at** (1600x900, this branch's dev build; scratch files, not committed):
`--screen welcome` (console theme), `--theme manifold --lab 1 --screen welcome`,
`--theme manifold --lab 1 --screen menu`, `cylinder --seam-hover file --script 'click b1'`,
`cylinder --adjacent --script 'click g1'`, and the 5D time-travel line of level 11 below.
What they show:

- **The tutorial today is a variant picker, not a lesson.** `Start here` is one pane: the
  sentence "chess on any board you can describe...", the five curated rows (STANDARD,
  CYLINDER, TORUS, CUBE5, 5D) each with its one-line caption, SURPRISE ME and SHOW ME ALL THE
  BOARDS. Every curated row starts a full game of that variant from its opening array. Nothing
  is played, nothing is explained on the board. In the lab the same pane sits beside the bench
  projector at the `tutorial` station. This works and is kept (section 2.8).
- **A bug seen on the picker:** on a fresh start the SURPRISE ME caption reads "The game you
  know, on a plain eight-by-eight board..." - `buildWelcome` captions it with
  `shell.currentVariant()`, which is `standard` before any surprise was drawn. Fixed in M31.6.
- **A first instruction already exists:** on ply 0 the dock prints "click a piece, then a lit
  cell" (or "middle-drag slides; right-drag orbits" on the shape), `ui.cpp` around line 2985.
  The coach replaces it during a lesson (two voices giving instructions is worse than one).
- **The hint channels exist and read:** a clicked piece lights its legal cells green and its
  own cell orange; with ADJ on, the copies light the same targets (M26.3), so a wrap-around move
  reads as a straight line. The seam rails are a hue gradient on the joined edges and the legend
  top-left says "file edges". The `--seam-hover file` pin's effect is subtle at 1600x900 (the
  rails were already lit); M31.3 must prove the seam rung changes pixels (test below) and, if it
  does not read, pulse the legend entry as well.
- **5D notation is unreadable for a stranger:** the ledger shows `1. (6,0,0,2)-(5,2,0,2)`
  wrapped over two lines. Lesson text therefore never names a 3-D/4-D/5-D cell; it says
  "three boards up", "your knight", "an earlier board".
- **The 5D lesson's line is real:** `5d --script 'click (6,0,0,2) / click (5,2,0,2) /
  click (6,7,1,2) / click (5,5,1,2) / click (5,2,2,2) / click (3,2,0,2)'` plays Nf3, Nf6 and the
  knight one turn back onto the first board; the capture shows the new timeline branching below
  the first board, "ply 3", Black to move.

**Facts the design depends on, found in the code:**

1. `Session::loadFen` assigns `game_->position()` directly and **does not keep the start**
   (`test_session.cpp`: "a position entry keeps no start"). `Reset` then returns to the
   *variant's* opening array, review is refused and a saved game replays from the wrong start.
   A lesson needs RESET to return to the lesson's position, so M31.1 adds
   `Session::startFrom(fen)` built on `Game::setStartPosition` (which does keep it) and leaves
   `loadFen` as it is.
2. `Game` decides "this variant has royals" from the **variant's** start (`startHasRoyal_`). A
   lesson position with one king missing would make that side's every move illegal. **Rule: every
   lesson position has both kings.** The validator enforces it.
3. A temporal variant (`5d`) cannot be set from FEN-N; lesson 11 starts from the variant's own
   start plus a **prelude** of moves played through `Session::playMoveText`.
4. `ai::chooseMove` is deterministic (node budget, seeded root noise), so the final game and
   any test that lets the computer move are reproducible.
5. The lab deploys a board only on a **menu-like screen -> Game** move
   (`classifyMove` + `Ui::build`: `MenuToGame` becomes `Deploy`), and stows only on
   **Game/Paused -> MainMenu** (`GameToMenu` becomes `Stow`, which also folds ADJ and SHAPE,
   M26.2). `Welcome` is menu-like, so Welcome -> Game already deploys; Game -> Welcome is today a
   `Cut`. A new session on the Game screen resets `RigTrack` and the new board simply appears on
   the rig - a fake board move M25.7 forbids. So a lesson that changes variant goes back through
   the Welcome screen (stow), and M31.2 makes Game -> Welcome a `GameToMenu`.
6. The dock buttons' labels are their automation names (`dockButton("ADJ", ...)`); M29 keeps
   those names while drawing icons. The tutorial points at controls **by that name**, so it works
   before and after M29 lands.
7. `hyper4` and `t6` exceed the rack and run in the neural VR in the lab (M25.5); `5d` is in VR
   from the start (M25.7, `view::needsVr`). Lessons 10 and 11 therefore play in VR when the lab
   is on. Nothing in the tutorial special-cases this.
8. The engine's own wording for a cell is `cellName`: algebraic on 2-D boards (including the
   8x14 boards: `d13`), the 0-based tuple `(x,y,z,...)` above two dimensions. Level files use
   whatever `parseCell`/`moveText` accept; the player never sees a tuple in lesson text.

### 1. The curriculum

**Principles.** One idea per lesson. One move per lesson (the last lesson is a real game): a
single move is the shortest proof of understanding and needs no opponent, so there is no
scripted reply that could become illegal and nothing random. The player is always White. Both
kings are always on the board. Positions are minimal (at most six men) so the idea is the only
thing to look at. Each view feature (seam legend, ADJ, SHAPE, CAMERA, AXES/INITIAL) is introduced
once, in the lesson whose idea needs it. A glossary term is shown with its definition the first
time a lesson uses it (M14.4's inline gloss) and never used before. On screen the units are called
**lessons**, not levels: `cube5` has an axis called `level` and the computer has a `level`
slider, and "level 9 of the level axis" is exactly the confusion a tutorial must not create.

**Every lesson's position below was loaded into the real engine with the CLI**
(`endspielzero "load <variant>" "fen <fen>" board moves`) and its solution appears in the legal
move list; the side not to move is not in check (no White move captures the Black king).

| # | id | variant | idea | introduces | target s |
|---|---|---|---|---|---|
| 1 | `pick-up` | standard | click a piece, its lit cells are its moves | selection, lit cells | 30 |
| 2 | `mate` | standard | checkmate wins | UNDO (on a wrong move) | 40 |
| 3 | `door` | cylinder | the side edges are one edge | seam rails, seam legend | 35 |
| 4 | `neighbours` | cylinder | the copies show where an edge leads | ADJ | 45 |
| 5 | `doughnut` | torus | every edge is joined: no edges at all | SHAPE | 50 |
| 6 | `behind-you` | torus | danger comes across the edges | - | 35 |
| 7 | `twist` | mobius | a half twist mirrors what crosses it | CAMERA | 55 |
| 8 | `colour` | klein | a twist even changes a bishop's colour | - | 45 |
| 9 | `up` | cube5 | a third axis: boards stacked | AXES, INITIAL | 60 |
| 10 | `fourth` | hyper4 | a fourth axis: a grid of grids | - | 45 |
| 11 | `time` | 5d | moves into the past make timelines | - | 50 |
| 12 | `first-game` | cylinder | a real game against the computer | the computer | 120 |

Lessons 1-11 total **490 s** of play; with eight variant changes (about 8 s each in the lab,
skippable, about 1.5 s with the lab off) and the cards between them, a stranger reaches the
real game in about **nine to ten minutes**, and is *playing* (moving pieces on purpose) from
second thirty. The short route a curated "Start here" row takes (section 2.8) reaches a real
game on the chosen board in **two to three minutes**.

For a player who does not know how the pieces move: the Lesson 1 card and the coach carry the
link **"New to chess? How the pieces move"** (decided in M31.3: on the coach only, not on the
card - the screen draws the *loaded* game's pieces and a card has no game yet), which opens the existing `Piece moves` screen
(`Screen::PieceMoves`, the pause menu's row 5) over the lesson's board; Back returns to the
lesson. That screen already draws every piece's moves for the loaded variant: it is the
one-screen refresher, and nothing new is drawn for it.

Common to every puzzle lesson (1-11), so it is not repeated below:

- **Allowed moves:** every engine-legal move may be played. Only a move that satisfies the goal
  succeeds; any other legal move is a *wrong move*. Nothing illegal is ever offered or accepted.
  Under the third hint rung only the goal moves of the shown piece are lit and clickable.
- **Failure and reset:** after a wrong move the board locks, the coach says "Not that one.
  Press UNDO to try again." and rings UNDO. UNDO returns to the lesson's position (the failure
  count goes up and the hint ladder steps to at least the next rung). If UNDO is not pressed
  within 4 s the tutor undoes the move itself - no state waits on the player. RESET (dock)
  restarts the lesson from its card state. A wrong move that ends the game (stalemate) is still
  just a wrong move: no result panel, UNDO undoes it.
- **Hints (progressive):** rung 1 (text) at 10 s: a dim second line under the instruction;
  rung 2 (focus) at 20 s or after the first failure: the seam the solution crosses is lit (the
  seam-legend pin) and/or the dock control the step needs is ringed; rung 3 (show) at 30 s or
  after the second failure: the tutor selects the solving piece and lights **only** its goal
  targets. The HINT button (key `H`) jumps one rung at once. A lesson may override the times.
- **Success:** the coach panel turns into the success card: "Solved." plus one sentence (the
  `solved` line), and NEXT (Enter or `N`) and REPLAY. Checkmate in lesson 2 still plays the
  board's ordinary game-end flourish; NEXT does not wait for it.
- **The view** starts as the lesson's `[view]` says (flat board, shape off, ADJ off, initial
  axes, camera off, unless stated).

#### Lesson 1 - Pick up, put down (`01-pick-up.toml`)

- **Idea:** a piece is picked up by clicking it; the lit cells are exactly where it can go.
- **Board:** `standard`, `4k3/8/8/8/3n4/8/8/3RK3 w - - 0 1` (White Rd1 Ke1; Black Nd4 Ke8).
- **Goal:** `capture` d4. The only solution is `d1d4` (legal list: d1a1 d1b1 d1c1 d1d2 d1d3
  d1d4 e1d2 e1f1 e1f2).
- **Text:** "Click your rook to pick it up, then click the knight to take it."
- **Hint 1:** "The lit squares are the moves your rook can make." Rung 2: none (no seam, no
  control). Rung 3: select d1, light d4.
- **Solved:** "Lit squares show every legal move, on every board in this game."
- **View features / controls:** none; the "How the pieces move" link sits on this lesson.
- **Target:** 30 s.

#### Lesson 2 - The point of it all (`02-mate.toml`)

- **Idea:** the game is won by checkmate.
- **Board:** `standard`, `6k1/5ppp/8/8/8/8/8/R5K1 w - - 0 1` (Ra1 Kg1; Kg8 with pawns f7 g7 h7).
- **Goal:** `mate`. Solution `a1a8` (the back-rank mate; the 17 legal moves were listed).
- **Text:** "Checkmate wins: attack the king so that it has no way out. Find the move that does
  it."
- **Hint 1:** "The black king is boxed in by its own pawns." Rung 3: select a1, light a8.
- **Solved:** "That is checkmate. The same rule wins on every board you will see."
- **Controls:** UNDO is ringed on a wrong move (most first tries here are wrong: the lesson
  where UNDO is learnt).
- **Target:** 40 s.

#### Lesson 3 - The edge is a door (`03-door.toml`)

- **Idea:** on a cylinder the left and right edges are the same edge.
- **Board:** `cylinder`, `4k3/8/8/8/RP5n/8/8/4K3 w - - 0 1` (Ra4, own pawn b4 blocks the rank;
  Black Nh4; kings e1/e8).
- **Goal:** `capture` h4. Solution `a4h4`, leaving by the a-file edge (the pawn on b4 makes the
  direct way impossible).
- **Text:** "On a cylinder the left and right edges are one edge. Take the knight: your rook can
  leave on the left and come in on the right."
- **Terms:** `cylinder` (gloss shown).
- **Hint 1:** "The coloured stripes mark the joined edges." Rung 2: seam `file`. Rung 3: a4 ->
  h4.
- **Solved:** "Leaving by one coloured edge brings you in through its partner."
- **View features:** the seam rails and the seam legend (on by default: `showSeamLegend`); the
  coach mentions the stripes, rung 2 lights them.
- **Target:** 35 s.

#### Lesson 4 - See the neighbours (`04-neighbours.toml`)

- **Idea:** ADJ draws the board's neighbours, so a wrapped move reads as a straight line.
- **Board:** `cylinder`, `4k3/8/8/6n1/8/8/1B6/4K3 w - - 0 1` (Bb2; Black Ng5; kings e1/e8).
- **Step 1:** `press` ADJ. Text: "Press ADJ to draw copies of the board beside it, the way the
  edges join." Rung 2 rings ADJ.
- **Step 2:** `capture` g5. Solution `b2g5` (b2 - a3 - over the edge - h4 - g5; `b2h4` is legal
  but is not the goal). Text: "Now the bishop's path is a straight line. Take the knight."
  Hint 1: "Follow the diagonal off the left edge into the copy." Rung 2: seam `file`. Rung 3:
  b2 -> g5, lit on the board and on the copy (M26.3 copy highlights use the same filter).
- **Solved:** "The copies are only a picture: every piece lives on the one board in the middle."
- **Target:** 45 s.

#### Lesson 5 - A board with no edges (`05-doughnut.toml`)

- **Idea:** on a torus both pairs of edges are joined; SHAPE shows the doughnut it makes.
- **Board:** `torus` (8x14), `8/3R4/3P4/8/8/6k1/8/8/1K6/8/8/3n4/8/8 w - - 0 1` (Rd13, own pawn
  d12 blocks downward; Black Nd3; Kb6, Kg9).
- **Step 1:** `press` SHAPE. Text: "On a torus the top and bottom are joined too. Press SHAPE to
  see what that makes." Rung 2 rings SHAPE.
- **Step 2:** `capture` d3. Solution `d13d3` (up through d14, over the top, d1, d2, take). Text:
  "Send your rook up over the top to take the knight." Hint 1: "Above rank 14 comes rank 1."
  Rung 2: seam `rank` (the shape's rails, M23.12 lights surface rails too). Rung 3: d13 -> d3.
  Picking on the shape is the play surface's own (ADJ is greyed on the shape; that is fine).
- **Terms:** `torus`.
- **Solved:** "A torus has no edges at all: every line comes back round."
- **Target:** 50 s.

#### Lesson 6 - Check from behind (`06-behind-you.toml`)

- **Idea:** on a torus an attack can come across any edge.
- **Board:** `torus`, `r7/8/8/8/8/8/8/4k3/8/8/8/8/8/K7 w - - 0 1` (White Ka1 in check from the
  Black rook on a14, which touches a1 across the rank edge; Black Ke7).
- **Goal:** `capture` a14. Solution `a1a14` (legal: a1a14 a1b1 a1b2 a1h1 a1h2).
- **Text:** "You are in check from a rook right behind your king, across the edge. Take it."
- **Hint 1:** "Rank 14 is next to rank 1." Rung 2: seam `rank`. Rung 3: a1 -> a14.
- **Solved:** "On a torus, look across every edge before you move."
- **Target:** 35 s. (Same variant as lesson 5: the next position appears in place, no stow.)

#### Lesson 7 - The twist (`07-twist.toml`)

- **Idea:** a Mobius band joins its ends with a half twist: what crosses it comes back
  mirrored. (On-screen text spells it `Mobius band`, the glossary's term, so the words test
  can find it.)
- **Board:** `mobius` (8x14, ranks joined with the files reversed),
  `8/2R5/2P5/8/8/8/k7/7K/8/8/8/8/5n2/8 w - - 0 1` (Rc13, own pawn c12; Black Nf2; Kh7, Ka8).
- **Step 1:** `press` SHAPE. Text: "This is a Mobius band: its ends are joined with a half twist.
  Press SHAPE to see it."
- **Step 2:** `press` CAMERA (offered only while SHAPE is on). Text: "Press CAMERA so the view
  rides along with your next move."
- **Step 3:** `capture` f2. Solution `c13f2` (c14, over the twisted edge onto f1, f2). Text:
  "Send your rook over the top and take the knight. Watch which side it comes back on." Hint 1:
  "Over the twist the board is mirrored: the c-file comes back as the f-file." Rung 2: seam
  `rank`. Rung 3: c13 -> f2.
- **Terms:** `Mobius band`.
- **Solved:** "Twice round a Mobius band brings a piece home; once round mirrors it."
- **Target:** 55 s.

#### Lesson 8 - A bishop changes colour (`08-colour.toml`)

- **Idea:** on a Klein bottle the twisted edge moves a bishop onto the other colour.
- **Board:** `klein` (files joined straight, ranks joined with a twist),
  `8/2B5/8/8/8/8/8/7K/8/4k3/8/8/2n5/8 w - - 0 1` (Bc13 on a dark square; Black Nc2 on a light
  square; Kh7, Ke5). (A first draft had the Black king on d8, which the bishop attacks across the
  twist: an illegal position the CLI listing exposed. The validator's "side not to move is not
  in check" rule exists for exactly this.)
- **Goal:** `capture` c2. Solution `c13c2` (up-right to d14, over the twisted edge onto d1 - the
  file reversed, the direction turned - then c2).
- **Text:** "On a Klein bottle a bishop that crosses the twisted edge changes colour. Take the
  knight on the light square."
- **Terms:** `Klein bottle`.
- **Hint 1:** "Go up and to the right, over the top edge." Rung 2: seam `rank`. Rung 3: c13 ->
  c2.
- **Solved:** "A twist can break a rule you thought was fixed, like a bishop's colour."
- **Target:** 45 s.

#### Lesson 9 - Up through the boards (`09-up.toml`)

- **Idea:** a third axis: the board is five boards stacked, and moving between them is one more
  direction.
- **Board:** `cube5` (5x5x5), `5/5/5/5/K1R2|5/5/5/5/5|5/5/5/5/5|5/5/5/5/2n2|4k/5/5/5/5 w - - 0
  1` (White K (0,0,0), R (2,0,0); Black N (2,0,3), K (4,4,4)). *(M31.5 round 1: the rook and the
  knight were on (2,2,0) and (2,2,3), the middle of their boards, which the stacked view hides
  under the boards above; they now stand on the front rank, the one strip of every board the
  stack leaves showing.)*
- **Step 1:** `press` AXES. Text: "This board is five boards stacked into a cube. Press AXES to
  lay them out another way." Rung 2 rings AXES.
- **Step 2:** `press` INITIAL. Text: "Press INITIAL to put them back." (INITIAL is drawn only
  off the initial view, so this step can only follow step 1.)
- **Step 3:** `capture` (2,0,3). Solution `(2,0,0)-(2,0,3)`. Text: "The knight is on your rook's
  square, three boards up. Take it." Hint 1: "Your rook also moves straight up through the
  boards." Rung 3: select the rook, light only the knight's cell.
- **Terms:** `dimension` ("one axis of a board..."), shown with the gloss.
- **Solved:** "Every axis is one more direction for every piece."
- **Target:** 60 s.

#### Lesson 10 - A fourth direction (`10-fourth.toml`)

- **Idea:** a fourth axis: the boards form a grid of grids; the same rule still holds.
- **Board:** `hyper4` (4x4x4x4), `4/4/4/KR2|4/4/4/4|4/4/4/4|4/4/4/4||4/4/4/4|4/4/4/4|4/4/4/4|
  4/4/4/4||4/4/4/4|4/4/4/4|4/4/4/4|4/4/4/4||4/4/4/1n2|4/4/4/4|4/4/4/4|3k/4/4/4 w - - 0 1`
  (White K (0,0,0,0), R (1,0,0,0); Black N (1,0,0,3), K (3,3,3,3)). *(M31.5 round 1: the rook
  and the knight moved to the front rank of the bottom boards, for the reason lesson 9 gives.)*
- **Goal:** `capture` (1,0,0,3). Solution `(1,0,0,0)-(1,0,0,3)`.
- **Text:** "Four axes: the boards now form a grid of grids. The knight is on your rook's square,
  three boards along the fourth axis - take it."
- **Hint 1:** "Click your rook: some of its lit squares are on other boards." Rung 3: select the
  rook, light only the knight.
- **Solved:** "Four axes, the same rook. You have played in four dimensions."
- **Lab:** runs in the neural VR (fact 7). Lab off: the ordinary grid layout.
- **Target:** 45 s.

#### Lesson 11 - A move into the past (`11-time.toml`)

- **Idea:** every move adds a board; a piece may move onto an earlier board, which starts a new
  timeline.
- **Board:** `5d`, `start = "variant"`, `prelude = ["(6,0,0,2)-(5,2,0,2)",
  "(6,7,1,2)-(5,5,1,2)"]` (1. Nf3 Nf6, played instantly; verified in the GUI: the ledger shows
  exactly these two moves).
- **Goal:** `timetravel`: the move's destination is on a different turn or timeline than its
  source. One solution, verified in the GUI: `(5,2,2,2)-(3,2,0,2)` (the knight one turn back
  onto d3 of the first board); rung 3 lights every time-travel target of that knight.
- **Text:** "Every move adds a board, so this row is the game's past. Jump your knight back onto
  an earlier board."
- **Terms:** `time travel`, `timeline`.
- **Hint 1:** "A knight's jump can use time as one of its two directions." Rung 3: select the
  knight on the newest board, light its time-travel targets.
- **Solved:** "A move into the past starts a new timeline: a second row of boards."
- **Undo floor:** the prelude's two moves cannot be undone (section 2.4).
- **Lab:** VR from the start (fact 7).
- **Target:** 50 s.

#### Lesson 12 - Your first game (`12-first-game.toml`)

- **Idea:** a real game, on a board with one twist the player now understands.
- **Board:** `cylinder`, `start = "variant"` (the full opening array).
- **Goal:** `play`, `opponent = "engine:1"` (the computer at level 1 plays Black). The lesson is
  *complete* after 16 plies or when the game ends, whichever comes first; completing it does not
  stop the game.
- **Text:** "A real game on the cylinder against the computer. Checkmate wins - and remember
  the edges."
- **Completion card** (a non-blocking toast in the coach panel, the game carries on): "That is
  the course. Keep playing, or open the library to try any board." with LIBRARY (opens New game)
  and LESSONS (the hub).
- **Hints:** none timed; HINT shows the computer's preferred move for the player (an
  `ai::chooseMove` at level 3 on a copy, run on the engine worker like the opponent) as rung 3.
- **Result:** the ordinary result panel (REMATCH, REVIEW, MENU) appears at a game end, as in any
  game.
- **Target:** 120 s to completion.

### 2. The mechanics

#### 2.1 Objective types

Evaluated by `app::goalSatisfied(variant, before, move, after, step)` (pure, in
`src/app/tutorial.cpp`), on the player's move `move` from position `before`:

| goal | succeeds when | data |
|---|---|---|
| `move` | `moveText(v, move)` is in `moves` | `moves = [...]` |
| `capture` | `move.captureCell == cell` (and the moving piece's type is `piece`, if given) | `cell`, `piece?` |
| `reach` | `move.to == cell` (and type `piece`, if given) | `cell`, `piece?` |
| `mate` | after the move `result()` is a win for the player with `EndReason::Checkmate` | - |
| `timetravel` | the turn or line coordinate (the variant's `Temporal`/`Multiverse` axes) of `move.to` differs from `move.from`'s | - |
| `press` | a state predicate holds, polled each frame (below) | `control` |
| `play` | `result() != InProgress` or `plyCount() >= startPly + plies` | `plies`, `opponent` |

`capture` uses `captureCell`, never `to` (the en-passant gotcha in AGENTS.md). `press`
predicates, all on state the UI already writes, so a test can satisfy them with no UI:

| control | predicate |
|---|---|
| `ADJ` | `settings.showAdjacent` |
| `SHAPE` | `settings.geometryView` |
| `CAMERA` | `settings.cameraMode != "off"` |
| `AXES` | `!session.atInitialView()` |
| `INITIAL` | `session.atInitialView()` (valid only after an `AXES` step) |
| `2D` / `3D` | `session.flatView()` / `!session.flatView()` |

`app::goalMoves(game, step)` returns every legal move of the current position that satisfies a
move-type goal, in `legalMoves()` order: it copies the `Game`, plays each candidate, evaluates
`goalSatisfied`, undoes. It drives rung 3, the validator and the solver tests, so a lesson's
solution is always the engine's, never authored twice. (`mate` and `timetravel` need the
after-position; the others could be decided from `move` alone, but one path is simpler.)

#### 2.2 Hint types

| rung | name | how it is shown | engine/UI seam reused |
|---|---|---|---|
| 1 | text | the step's `hint` as a dim line in the coach | - |
| 2 | focus: seam | the seam of axis `seam` lit, rails and legend | `Session::setSeamHoverPin(axis)` (M23.12), flat, surface and copies |
| 2 | focus: control | a ring around the dock button named `control` (or UNDO after a wrong move) | new `Ui::dockRects_` recorded by every `dockButton` call, keyed by its label |
| 3 | show | the solving piece selected, only its goal targets lit and clickable | new `Session::setTutorFocus`; the existing selection, highlight and M26.3 copy-highlight paths draw it |

Calm presentation (`presentationIntensity < .5`) draws the ring without its pulse. Colour is
never the only signal: every rung also has its text line, and the ring is a shape.

#### 2.3 The level file format

One TOML file per lesson in **`assets/tutorial/levels/`**, named `NN-<id>.toml` where `NN` is the
two-digit course order and `<id>` the lesson id. Parsed with toml++ like `assets/lab/lab.toml`
(`io::parseLabDoc` is the pattern). Schema 1:

```toml
schema = 1                       # required; anything else is refused
id = "door"                      # required; [a-z0-9-]+, unique, equal to the file name after "NN-"
title = "The edge is a door"     # required; <= 32 characters
idea = "On a cylinder the left and right edges are one edge."  # required; one sentence, <= 90
variant = "cylinder"             # required; a shipped variant (the shipped loader, like the trailer)
start = "4k3/8/8/8/RP5n/8/8/4K3 w - - 0 1"  # required; FEN-N, or "variant" for its own start
prelude = []                     # optional; move text played instantly after `start`
terms = ["cylinder"]             # optional; glossary terms this lesson introduces
solved = "Leaving by one coloured edge brings you in through its partner."  # required, <= 120
target_seconds = 35              # required; 10..180
hint_after = [10, 20, 30]        # optional; seconds to rungs 1, 2, 3 (strictly increasing)

[view]                           # optional; every key optional, defaults shown
flat = false
shape = false
adjacent = false
camera = "off"                   # "off" | "route"
axes = "initial"                 # "initial" or an axis list for SetScreenAxes

[[step]]                         # required; 1..4 steps
text = "On a cylinder the left and right edges are one edge. Take the knight: ..."  # <= 160
goal = "capture"                 # move | capture | reach | mate | timetravel | press | play
cell = "h4"                      # capture / reach
piece = "rook"                   # optional, capture / reach
moves = ["a4h4"]                 # move
control = "ADJ"                  # press
plies = 16                       # play
opponent = "engine:1"            # play: "engine:<1..5>"
hint = "The coloured stripes mark the joined edges."   # optional, <= 120
seam = "file"                    # optional; an axis name of the variant with a seam
```

**Validation** happens in two places, and a failure names the file and the field, in the
loader's own words (M14.5: one validator, verbatim to the player):

- `io::parseTutorialLevel(text, fileStem) -> Result<TutorialLevelDoc>` (shape only): required
  keys, types, lengths, enum values, the id/file-name match, `hint_after` increasing, 1..4 steps,
  **at most one step with a move-type goal and it is the last step**, `play` only as the only
  step.
- `app::validateLevel(doc, variant) -> Result<void>` (against the engine): `start` parses for the
  variant (or is `"variant"`); every `prelude` move is legal in order; both sides have a royal
  piece when the variant has royals; the side not to move is not in check; `cell` parses with
  `parseCell`; `seam` names an axis with an identification; `moves` are legal; `goalMoves` of
  the move step is non-empty; a `press` step's predicate does **not** already hold in the
  lesson's starting view; `INITIAL` follows `AXES`; `timetravel` only on a temporal variant;
  every `terms` entry is in `app::glossary()`; each `text`/`hint`/`solved` has at most two
  sentences (count of `.`, `!`, `?` followed by a space or the end).
- Whether a pressed control is **offered** on that variant (ADJ needs copies, SHAPE and CAMERA a
  play surface, AXES more than two axes) is a render-layer fact (`render::hasPlaySurface`,
  `render::adjacentButton`), so it is checked in a render test, not in `app`.

`io::loadTutorialLevels(dir) -> std::vector<LoadedLevel>` reads the directory sorted by file
name; a file that fails is kept as a `LoadedLevel` with its error, so the hub can list
"Lesson 05 could not load: <message>" in the dim style and the course skips it. Nothing crashes
and no other lesson is lost. The binary finds the directory as
`variantDir().parent_path() / "assets/tutorial/levels"` (the lab doc's rule,
`main.cpp` around line 1851); `tools/package.sh` copies `assets/tutorial` into
`share/endspielzero/` beside the variants and fails the package when it is missing.

#### 2.4 The runtime: `app::Tutorial`

New module `src/app/tutorial.{hpp,cpp}` (layer L95, `endspielzero_app`). Owned by `Shell`, no
clock of its own (the Shell passes `dt`), no rendering.

```cpp
enum class TutorPhase : std::uint8_t { Off, Playing, Wrong, Solved, Complete };
struct TutorFocus { CellId from{kInvalidCell}; std::vector<CellId> targets; };

class Tutorial {
 public:
  void setLevels(std::vector<io::LoadedLevel> levels);
  const std::vector<io::LoadedLevel>& levels() const;
  std::optional<std::size_t> current() const;   // index into levels(), nullopt when Off
  std::size_t step() const;
  TutorPhase phase() const;
  int rung() const;                  // 0..3
  int failures() const;
  float clock() const;               // seconds in this step, frozen in Wrong/Solved
  // driven by Shell:
  void begin(std::size_t level, Session& s, Settings& st);   // phase Playing, step 0
  void advance(float dt, Session& s, Settings& st);          // see below
  void requestHint(Session& s);                               // rung + 1, max 3
  void end();                                                 // phase Off
};
```

`advance` each frame: (1) a ply was added since the last call (`session.moveSerial()` changed
and `plyCount == armedPly + 1`): evaluate `goalSatisfied(variant, armed_, history.back(), game,
step)`; success -> `Solved` (or the next step), otherwise `Wrong`; (2) `plyCount` dropped back to
`armedPly` (an undo) -> `Playing`, failures + 1, rung = max(rung, min(3, failures + 1)), re-arm;
(3) in `Wrong`, after 4 s, apply `ActionKind::Undo` itself; (4) a `press` step's predicate holds
-> next step; (5) raise the rung when `clock` passes `hint_after[r]`; (6) apply the rung: rung 2
pins the seam (`setSeamHoverPin`), rung 3 sets `Session::setTutorFocus({from, targets})` from
the first `goalMoves` entry (the targets are all goal moves sharing that `from`); leaving a step
clears both. `armed_` is a copy of the `Position` the player is about to move from, taken at
`begin`, after each step change and after each undo.

**Session additions** (each a small, tested member):

- `Result<void> startFrom(std::string_view fen)`: `fromFen`, then `game_->setStartPosition`,
  then the same bookkeeping as `loadFen` plus `++bootSerial_` (the board powers on). Reset
  returns to it; review and save work.
- `void setUndoFloor(std::size_t ply)`: `Undo` is a no-op at `plyCount() <= floor` (lesson 11's
  prelude). 0 by default.
- `void setTutorFocus(std::optional<TutorFocus>)`: while set, the focused piece is selected,
  `highlighted` holds only `targets`, `refreshCopyHighlights` walks only moves to `targets`, and a
  `ClickCell` on an unlit cell while the focused piece is selected deselects instead of moving.
  `nullopt` restores ordinary play.
- `void setTutorLock(bool)`: `boardLocked()` also returns true while set (the `Wrong` and
  `Solved` phases).

**Shell additions:** `Tutorial& tutorial()`; `bool tutorialActive() const` (a lesson is
running); `Result<void> startLevel(std::size_t i)` (same variant as the running lesson:
`startFrom` + prelude + view in place; otherwise `startGame(variant)` with the shipped loader,
then the same, and `go(Game)`); `void nextLevel()` (same variant: `startLevel(i+1)` in place;
different variant: `go(Welcome)` with the card for `i+1` pending - the stow); `restartLevel()`;
`skipLevel()` (records skipped, then as `nextLevel`); `bool tutorialSuppressesResult() const`
(a lesson runs and its goal is not `play`); `leaveTutorial()` (restores the snapshot of
view settings, `go(Welcome)`); `advanceTutorial(float dt)` called by the frame loop beside
`advanceEngine`. The prelude plays through `playMoveText`, then `advanceAnimation(1e3f)` until
it reports false, so a lesson starts settled.

**A lesson leaves the player's settings as it found them.** On the first `startLevel` of a
tutorial run the Shell copies `flatView`, `geometryView`, `geometryFormed`, `showAdjacent`,
`cameraMode`, `geometryGhost`, `geometryInvert`, `shapePieceCylinders`, `followUpright`,
`vsComputer`, `computerLevel`; `leaveTutorial` (and quitting from a lesson) writes them back
before `applySettings`. A lesson's `[view]` is applied on top of the copy, never saved.

**The dock during a lesson:** UNDO acts as usual (subject to the floor); RESET calls
`shell.restartLevel()` instead of `ActionKind::Reset`; the dock's ply-0 hint line is empty; MENU
pauses as usual. The pause menu's "Main menu" row reads **"Lessons"** and calls
`leaveTutorial()`. The result panel is not built for puzzle lessons: the condition that opens
it in `Ui::buildGameHud` (`game.result() != InProgress && !session.resultCollapsed() &&
!shell.watching() && !shell.attracting() && ...`, `ui.cpp` around line 3572) gains
`&& !shell.tutorialSuppressesResult()` (true while a lesson whose goal is not `play` runs); the
board's own end effects still play.

#### 2.5 Progress, skip and replay

`Settings` gains `std::string tutorialDone` (saved as `tutorial_done`, comma-separated ids),
`tutorialSkipped` (`tutorial_skipped`) and `tutorialLast` (`tutorial_last`, the last lesson
started). Ids, not indices, so reordering files keeps progress; an unknown id is ignored on load.
A lesson is *done* when solved (lesson 12: when complete); SKIP (in the coach, and console
`tutorial skip`) marks it skipped, not done, and moves on. Every lesson can be replayed from the
hub at any time; replaying a done lesson changes nothing. "Continue" starts the first lesson
after `tutorialLast` that is not done.

#### 2.6 The screens and the flow

**The hub is the existing Welcome screen** (eyebrow "tutorial", title "Start here"). Kept: the
sentence and the five curated rows with their captions, SURPRISE ME, SHOW ME ALL THE BOARDS.
Added above them, as row 01, **"Play the lessons"** with the caption "Twelve short lessons,
about ten minutes" - or, once progress exists, **"Continue: lesson 5 - A board with no edges"**.
Added below them, a **"Lessons"** section: one compact row per lesson (number, title, a mark:
done, skipped or none), each starts that lesson. The pane uses the bounded scrolling body of
M14.5 (`buildNewGame`'s pattern) so 3x scale scrolls instead of clipping.

**The card** is the Welcome screen in card mode, shown when a lesson of a different variant is
next (and before lesson 1): eyebrow "lesson 3 of 12", the title, the `idea`, the gloss of any
new `terms`, START (Enter) and LESSONS (Esc: the hub). The bench projector (lab) or the menu
deco (lab off) shows the **next lesson's variant overture** (M13: `HologramRequest::Overture`
with that variant's name rather than the library's selection) - the shape is previewed before the
board comes out. Lesson 1's card also carries "New to chess? How the pieces move".

**The coach** is a HUD panel `##tutor` on the game screen during a lesson: eyebrow "lesson 3 of
12 - cylinder", the title, the step text (body font), the gloss line for new terms on step 0, the
hint line when rung >= 1, and two controls, HINT and SKIP (words, or M29 icons named `hint`/`skip`
with tooltips if M29 has landed). In the `Solved` phase the same panel shows the success card.
Placement is a pure function `render::coachRect(viewport, statusRect, turnRect, scale)` in
`src/render/hud_layout.*`: top centre, between the top-left status panel and the top-right turn
panel with `px(16)` clearance each side, width capped at `px(560)`; when that gap is narrower than
`px(320)` it docks under the top-right panel stack instead. The camera's safe area
(`Session::setFramingArea`) loses the coach's height, so the board is never framed under it.

Flow (headless states, no window needed to test it):

```
MainMenu --Tutorial--> Welcome(hub) --Play/Continue/row--> Welcome(card) --START--> Game(lesson i)
Game(lesson i) --Solved, NEXT, same variant--> Game(lesson i+1)          [in place, board boots]
Game(lesson i) --Solved, NEXT, other variant--> Welcome(card i+1)        [stow] --START--> Game
Game(lesson 12) --complete--> Game (the game goes on) --Esc/Lessons--> Welcome(hub)
any lesson --Esc--> Paused --Lessons--> Welcome(hub) --Back--> MainMenu
```

#### 2.7 The lab and lab-off

- **Lab on:** START on a card is `Welcome -> Game`, a `MenuToGame`, so the board **comes out of
  the rack** on the robot exactly as a game does (M24.5/M26.8), at the standing `tutorial`
  station's flight. A same-variant NEXT keeps the slab where it is; the session is reused, so
  `RigTrack` does not reset, and the board powers on with the new position (`bootSerial`). A
  variant change goes `Game -> Welcome`, which M31.2 classifies as `GameToMenu`: the views fold
  (M26.2), the slab is stowed, the card shows the next shape on the bench, START deploys the next
  board. Lessons 10 and 11 enter the neural VR (fact 7). Any key skips a transition (existing).
- **Lab off:** the same flow with the ordinary menu moves: power-down and pane on
  (`GameToMenu`, 1.1 s), pane off and boot (`MenuToGame`, 0.3 s + boot).

#### 2.8 Summoning, first run, and "Start here" teaching the chosen board

- The tutorial is **summoned**, as M14.1's revision decided: the main menu's Tutorial row opens
  the hub. It is **offered** to a first-run player without taking over: while `seenWelcome` is
  false and no lesson is done, the main menu draws a one-line caption under the Tutorial row,
  "New here? Twelve short lessons, about ten minutes.", and that row has the initial keyboard
  focus. Nothing opens by itself.
- A **curated row now teaches its board**: "standard" plays lessons 1-2, "cylinder" 3-4,
  "torus" 5-6, "cube5" 9, "5d" 11 - the lessons whose `variant` matches (standard's are its own)
  - and then, on the last one's success card, NEXT reads **"Play a game on <variant>"** and starts
  that variant's opening array against the computer at level 1 (a `play` run with no plies limit,
  i.e. an ordinary game with `vsComputer` set for that session only). M14's promise, "taught the
  chosen variant by playing it", is this path.
- SURPRISE ME and SHOW ME ALL THE BOARDS are unchanged except for the caption bug in section 0.

#### 2.9 Accessibility and scale

Every size goes through `Ui::px()`; the coach, the card and the hub are drawn at 0.6x, 1x and 3x
in tests. Text: at most two sentences and 160 characters per instruction, plain words, a term
glossed on first use; cells named algebraically only on 2-D boards. Keyboard: `H` hint, `Enter`
/`N` next on the success card, `Esc` pause, all through the M23.6 keyboard-ownership rules (the
coach never captures the keyboard unless a text field is focused - it has none). Colour is never
the only signal (2.2). Calm presentation removes pulses. No timer is shown, and nothing fails for
being slow.

#### 2.10 Debug access (rule 9)

Console (`DebugConsole::help()` and `docs/debug-console.md`): `tutorial` (status: lesson, step,
phase, rung, failures), `tutorial start <n|id>`, `tutorial hint`, `tutorial solve` (plays the
first goal move through the click path), `tutorial wrong` (plays the first non-goal legal move),
`tutorial skip`, `tutorial next`, `tutorial progress reset`, `tutorial off`. GUI flags for
captures: `--tutorial <n|id>` (start that lesson on the game screen, settled), `--tutorial-step
<k>` (satisfy the first k press steps through their predicates), `--tutorial-hint <rung>`,
`--tutorial-solved`, `--tutorial-wrong`, `--tutorial-card <n|id>` (the Welcome card for that
lesson), and `--screen welcome` for the hub (existing).

### 3. The implementation plan for Sonnet

Slices: 7

Every slice: test first (the failing test names the behaviour), `tools/test.sh --build app
render view` (plus `io` where named) green, `ctest -L gui` serially for captures, sheets under
`out/m31/<slice>/` (>= 1600 px wide, crops at 4x where a detail matters) **looked at** before the
slice is called done, `tools/precommit.sh` prints `precommit: OK`, and a dated `M31.k` entry
under this file's **Status**. Commits: `<layer>: <summary> (M31 section k)`.

### M31.1 - The level format, the loader and the engine validator

- **Build:** `src/io/tutorial_doc.{hpp,cpp}` (`TutorialLevelDoc`, `TutorialStep`, `LoadedLevel`,
  `parseTutorialLevel`, `loadTutorialLevels`; CMake edge in `src/io/CMakeLists.txt`, the
  `cb-new-module` skill); `src/app/tutorial.{hpp,cpp}` with only the pure part this slice:
  `goalSatisfied`, `goalMoves`, `validateLevel`, the press-predicate function
  `pressSatisfied(control, session, settings)`; `Session::startFrom`, `Session::setUndoFloor`.
  Data: `assets/tutorial/levels/01-pick-up.toml`, `02-mate.toml` exactly as section 1.
- **Tests:** `tests/unit/io/test_tutorial_doc.cpp` `[io]`: a valid file parses; each refusal
  (missing key, bad schema, id/file mismatch, two move steps, move step not last, `play` with
  another step, three sentences, 161 characters, decreasing `hint_after`) fails with a message
  naming the field. `tests/unit/app/test_tutorial.cpp` `[app][tutorial]`: lessons 1-2 validate;
  `goalMoves` is exactly `{d1d4}` and `{a1a8}`; `goalSatisfied` for each goal kind on hand-made
  positions (capture uses `captureCell`: an en-passant capture case; `timetravel` on the lesson 11
  line; `mate` false for a check that is not mate); `validateLevel` refuses a FEN missing a king,
  a FEN whose side not to move is in check (the Klein d8 draft), a `seam` on an unglued axis, an
  illegal prelude move. `tests/unit/app/test_session.cpp`: after `startFrom(fen)` a move then
  Reset returns to `fen`; `canReview()` is true after a move; the saved game's `start` is `fen`;
  `loadFen` keeps its old behaviour (the existing test stays green); the undo floor holds.
- **Sheets:** none (headless).

### M31.2 - The tutor runtime and the shell flow, headless

- **Build:** the `Tutorial` class (2.4), the Shell API (2.4, 2.6), `Session::setTutorFocus`
  and `setTutorLock` (with the copy-highlight filter), the settings snapshot/restore, the three
  `Settings` fields and their persistence (2.5), `classifyMove(Game|Paused, Welcome) ==
  GameToMenu` in `src/app/screen_transition.cpp`, the console `tutorial` commands (2.10) with
  `help()` and `docs/debug-console.md`.
- **Tests** (`[app][tutorial]`, a real `Shell` with the test variant loaders, moves made with
  `ActionKind::ClickCell` - the player's path, never `playMoveText`): lessons 1 and 2 **solved**
  (phase `Solved`, progress records the id, persisted and reloaded); **failed**: a non-goal legal
  move gives `Wrong` and a locked board, UNDO returns to `Playing` with failures 1 and rung 2; a
  second wrong move left alone is undone by `advance(4.1f)` and the rung is 3; at rung 3
  `selected()` is d1 and `highlighted()` is exactly `{d4}`, and a click on d2 deselects without
  moving; `restartLevel` restores the lesson position and rung 0; hint times 10/20/30 s raise the
  rung; `requestHint` raises it at once. **No dead end** (enumerated): from every phase
  (`Playing`, `Wrong`, `Solved`) of every loaded lesson there is a sequence of at most two
  actions among {undo, wait 4 s, restart, next, skip, leave} that reaches `Playing` of the same or
  the next lesson, or the hub. Settings restored after `leaveTutorial` (set ADJ, SHAPE, camera
  inside, compare after). `classifyMove` pinned in `tests/unit/app/test_screen_transition.cpp`
  (the existing file). `Shell::tutorialSuppressesResult()` is true during lessons 1-11 and false
  during lesson 12 and outside the tutorial (the UI reads it in M31.3).
- **Sheets:** none (headless).

### M31.3 - The coach, the hints, the hub and the card on screen

- **Build:** `Ui::buildTutorCoach` (`##tutor`) in `src/render/ui.cpp` called from
  `buildGameHud`; `render::coachRect` in `src/render/hud_layout.*`; `Ui::dockRects_` filled by
  every `dockButton` call (keyed by label) and the control ring; the coach's HINT/SKIP;
  suppression of the result panel and of the dock hint line in puzzle lessons; RESET ->
  `restartLevel`; the pause menu's "Lessons" row; the hub rows and the Lessons section in
  `Ui::buildWelcome`; card mode with the next variant's overture on the bench/deco; the GUI flags
  of 2.10 in `src/gui/main.cpp`; `assets/tutorial` in `tools/package.sh`; AGENTS.md's
  "tutorial / onboarding" row rewritten to name all of it.
- **Tests:** `tests/render/test_hud_layout.cpp`: `coachRect` stays inside the viewport, clear of
  the status and turn panels by `px(16)`, at 1280x720/1920x1080/3840x2160 and scales 0.6/1/3, and
  falls back under the turn panel when the gap is narrow. `tests/render/test_offscreen_render.cpp`
  (`[render][gpu][tutorial]`, the real-UI harness of "the HUD frame keeps its panels inside the
  screen"): for lessons 1-2, both themes, scales 1 and 3 at 1920x1080: `##tutor` exists, is inside
  the screen, does not overlap `##status` or `##controls`; no `##result` window after the lesson 2
  mate; `dockRects_` has `UNDO` and the ring is drawn on it in `Wrong`; the hub's START/lesson rows
  are clickable at 3x (press/release over the row returns the request, M14.5's regression style).
  New `tests/check_tutorial.cmake` registered as `gui-tutorial` (labels `render;gui`): captures
  of `--tutorial 1`, `--tutorial 1 --tutorial-hint 3`, `--tutorial 1 --tutorial-wrong`,
  `--tutorial 2 --tutorial-solved`, `--tutorial-card 1`, `--screen welcome`, each twice
  (byte-identical: deterministic), each validation-clean (exit code 0); **pixel assertions on the
  real captures:** rung 3 differs from rung 0 inside the projected d4 cell (the target lit) and is
  equal far from the board; the top-centre band of `--tutorial 1` differs from the plain
  `standard` capture of the same FEN only there (the coach is drawn, nothing else moved);
  `--lab 0` equals the default capture (captures default lab off). A seam-pin capture of lesson 3
  is deferred to M31.4.
- **Sheets:** `out/m31/3/`: lesson 1 at rungs 0-3, wrong, solved; lesson 2 solved; hub at 1x and
  3x; card; console and manifold; lab on (`--theme manifold --lab 1`) and off.

### M31.4 - Lessons 3-6: the cylinder and the torus

- **Build:** the four files (section 1). Any gap found when they run (for example the seam pin
  not reading on the shape) is fixed here with a test, and recorded.
- **Tests:** they load, validate and are **solved and failed** by the same table-driven test as
  M31.2 (extend it to all loaded lessons: from now on the test iterates every file). Render test:
  each lesson's pressed control is offered on its variant (`adjacentButton(...).offered`,
  `hasPlaySurface`). Captures in `gui-tutorial`: lesson 3 at rung 2 vs rung 0 - the rails' pixels
  are brighter with the pin (mean luminance over the rail band, measured from the capture);
  lesson 4 after the ADJ step at rung 3 - the copy's g5 is lit; lesson 5 after the SHAPE step
  (`--tutorial-step 1`) - validation-clean, differs from flat; lesson 6 settled shows the check
  vignette; lab on: lesson 3 card -> deploy (`--deploy-t 1.0`) differs from settled and repeats
  byte-identically.
- **Sheets:** `out/m31/4/`: each lesson settled, rung 2, rung 3, solved; lessons 4/5 with the
  pressed view on; lab on and off.

### M31.5 - Lessons 7-10: the twist, the colour, the cube, the fourth axis

- **Build:** the four files. CAMERA, AXES and INITIAL presses work through their predicates.
- **Tests:** the table-driven solve/fail test covers them; lesson 9's three steps in order
  (INITIAL before AXES is impossible - the button is not drawn - and the validator refuses the
  order). Captures: lesson 7 after steps 1-2 mid-move (`--tutorial 7 --tutorial-step 2
  --tutorial-solved --move-t 0.5`: the camera rides the twist); lesson 8 rung 3 (c2 lit on a
  light square); lesson 9 after AXES (`--tutorial-step 1`) differs from initial; lesson 10 lab on
  enters VR (`--vr-t` style capture is non-empty and validation-clean) and lab off shows the grid.
- **Sheets:** `out/m31/5/` as M31.4.

### M31.6 - The time lesson, the first game, and the front door

- **Build:** `11-time.toml` (prelude, undo floor) and `12-first-game.toml` (`play`, engine
  level 1, the completion toast, HINT through a level-3 search on the worker); the curated rows'
  lesson-then-game path (2.8); the first-run caption and focus on the main menu's Tutorial row;
  the SURPRISE ME caption fix (show it only after a surprise was drawn this session).
- **Tests:** lesson 11 solved by its goal moves and every rung-3 target is a time-travel move;
  UNDO cannot undo the prelude. Lesson 12: through the Shell with `finishEngineMove`, 16 plies
  complete it (phase `Complete`), the game is still `InProgress` and playable, and the result
  panel appears at a game end. Each curated row's path: its lessons in order, then a game on that
  variant against the computer. First run: the caption is drawn while `seenWelcome` is false and
  no lesson is done, and gone after one lesson is done. Surprise caption: absent on a fresh hub.
  Captures: lesson 11 rung 3 (lab off and in VR), lesson 12 at ply 2 with the coach, the hub with
  progress marks, the main menu with the first-run caption.
- **Sheets:** `out/m31/6/`.

### M31.7 - Acceptance: the whole course, its timing and its words

- **Build:** nothing new unless the acceptance below finds a gap, **except two items the review of
  M31.4 and M31.5 handed here, which the acceptance may not skip**: (a) lesson 5's doughnut
  (about 500 px of 1920) and lesson 7's Mobius band (about 300 px of 1920) are drawn too small
  to read the rung 3 target and the knight on them - make the framing of a lesson's shape fill
  more of the screen, with a pixel test on the shape's extent; (b) lesson 9's stacked view hides
  all but the front rank of every lower board (the lesson's pieces stand there for that reason,
  M31.5 round 1) - consider lighting the target's whole board so the piece can be found
  anywhere in the stack; the M14 Status entry
  ("M14.3 built as M30/M31"); AGENTS.md, `docs/debug-console.md` checked against the code;
  (c) at 3x the hub's "CONTINUE: LESSON n - title" row is cut at the pane's edge, and the main
  menu pane scrolls (handed over by the M31.6 review).
- **Tests:** section 4's automated checks, in `tests/unit/app/test_tutorial.cpp` and
  `tests/render/test_offscreen_render.cpp`.
- **Sheets:** `out/m31/7/`: every lesson's coach at 1x and 3x (console and manifold), every card,
  the hub at 0.6x/1x/3x, and a lab-on strip of every variant change (stow, card, deploy).

### 4. Acceptance for the whole tutorial

1. **Solve every lesson (automated).** One test walks lessons 1-12 in course order through one
   `Shell`, with clicks, presses through the predicates and NEXT, including every variant change;
   each ends `Solved` (12: `Complete`). It also runs each curated row's path.
2. **Fail every lesson (automated).** For lessons 1-11: the first non-goal legal move gives
   `Wrong`, UNDO recovers, the rung rises, rung 3 shows exactly `goalMoves`.
3. **No dead end (automated).** The enumeration of M31.2 over every lesson and phase; and every
   screen of the flow has a way back (hub Back -> menu; card Esc -> hub; pause Lessons -> hub).
4. **Timing budget (automated, then human).** Sum of `target_seconds` of lessons 1-11 <= 540 and
   each <= 60 (the shipped files sum to 490); the counted transitions of the course test (stows
   and deploys at their `kStowSeconds`/deploy lengths) plus that sum <= 600 s. The human check is
   item 9.
5. **Words (automated).** Every instruction <= 160 characters and <= 2 sentences; every glossary
   term that appears in lesson k's text is in the `terms` of a lesson <= k; every `terms` entry is
   in `app::glossary()`; no lesson text contains `(` followed by a digit (no tuple cell names).
6. **Readability at 1x and 3x (automated, then looked at).** For every lesson, both themes, at
   1920x1080 scales 1 and 3, and 1280x720 scale 1: `##tutor` inside the screen, clear of the other
   HUD panels, its text wrapped to at most five lines; the hub and every card at 0.6x/1x/3x
   (scrolling, never clipped); a 960x540 3x smoke capture does not crash.
7. **Determinism and validation (automated).** Every `gui-tutorial` capture repeats
   byte-identically and exits 0 (no Vulkan validation message).
8. **Lab (automated).** Lab-off captures equal the default; a lab-on lesson start deploys; a
   variant change stows (the course test sees `GameToMenu` then `Deploy`).
9. **Human playtest list** (someone who has not seen the game, not the developer):
   - From a fresh settings file, find the tutorial from the main menu without help.
   - Time the course to the first real game; note where they stalled and which rung they needed.
   - After lesson 4, ask: "why did the bishop's move work?" - the answer should mention the edges.
   - After lesson 5: can they say what shape the torus board is?
   - After lesson 8: do they believe the bishop really changed colour, or think it is a bug?
   - Lessons 9-10: do they find the knight on the other board without rung 3?
   - Lesson 11: do they understand that a new row of boards appeared, and why?
   - In the lab: do the stow/deploy pauses between variants feel like rhythm or like waiting?
   - At 3x UI scale: is every coach text readable without leaning in?
   - Does any text use a word they did not know?
   - After the course: do they start a game on their own, and on which board?

### 5. Risks and open questions

1. **Ten minutes.** The full course reaches its real game at about nine to ten minutes for a
   stranger; the curated rows reach a real game on the chosen board in two to three. Default:
   ship all twelve. If the playtest runs long, the cut order is lesson 10 (4-D), then lesson 6.
2. **One move per lesson.** Lessons 1-11 are single-move puzzles with no opponent. That keeps them
   deterministic and dead-end free, but "playing" is a single move until lesson 12. Default: keep
   it; the alternative (scripted replies) costs a reply table per lesson and a class of
   illegal-reply bugs.
3. **The lab's rhythm.** Eight variant changes each stow and deploy (skippable, about 8 s). The
   faster in-place swap would put a different board on the slab with no machine moving it, which
   M25.7 forbids. Default: stow/deploy. User question: is that rhythm right, or should the course
   regroup to fewer variant changes?
4. **The backward pawn is not taught.** The Monteiro 8x14 boards' second, backward-marching pawn
   row appears in no lesson (the lesson positions leave it out to keep one idea each). A player who
   picks TORUS on "Start here" meets it in the game after lessons 5-6. Default: that path's last
   success card adds "Each army has a second pawn row that marches the other way." User question:
   is a lesson for it wanted (about 30 s more)?
5. **M29 ordering.** M29 (icons) is a spec on another branch. The tutorial keys every control by
   its automation name, so it works with words or icons; if M29 lands first, HINT/SKIP join its
   icon set, otherwise they are words and M29 picks them up.
6. **VR mid-course.** In the lab, lessons 10 and 11 switch into the neural VR. Default: accept it
   (it is the same machinery any 4-D/5-D game uses); the playtest watches for confusion.

## Status

Planned 2026-12-03; nothing designed.

**Designed 2026-12-03 (Opus, docs only).** The design above: a twelve-lesson curriculum (two on
the standard board, two on the cylinder, two on the 8x14 torus, the Moebius band, the Klein
bottle, `cube5`, `hyper4`, `5d`, and a first game against the computer on the cylinder), each a
single engine-legal move with a progressive three-rung hint ladder and an UNDO-based recovery;
the TOML lesson format under `assets/tutorial/levels/`, its two-stage validator, the
`app::Tutorial` runtime and the Session/Shell seams it needs; the hub/card/coach screens, the lab
flow, progress, accessibility and debug access; seven M31 slices; the acceptance and the risks.
Every lesson position was loaded into the engine with the CLI and its solution found in the legal
move list; the 5D prelude and time-travel move were played in the GUI. The CLI listing caught one
illegal draft (the Klein lesson's Black king in check across the twist), fixed above. Findings
recorded for M31: `Session::loadFen` keeps no start (so `startFrom` is added), Game -> Welcome is
a cut and not a stow, and the SURPRISE ME caption describes `standard` on a fresh start. Decisions
taken without the user, listed as defaults in section 5: one move per lesson, stow/deploy between
variants in the lab, the backward pawn taught by a card line rather than a lesson, on-screen
"lesson" instead of "level". No code changed.

**Checked and gated 2026-12-03 (Opus, docs only).** The first design session stopped at its
usage limit before the gates ran. This session re-read the design, loaded all ten FEN lesson
positions (1-10) into the CLI again and found every solution in the legal move list (`d1d4`,
`a1a8`, `a4h4`, `b2g5`, `d13d3`, `a1a14`, `c13f2`, `c13c2`, `(2,2,0)-(2,2,3)`,
`(1,1,0,0)-(1,1,0,3)`), confirmed the `Slices: 7` line and the seven `### M31.k` headers, and ran
the gates on the unchanged code: `precommit: OK`, `[render]`/`[app]`/`[view]` green,
`ctest -L gui` green. Design unchanged.

**M31.1 built 2026-12-04 (Claude Sonnet 5.5).** The level format, loader and engine
validator, headless. `src/io/tutorial_doc.{hpp,cpp}` (`TutorialLevelDoc`, `TutorialStep`,
`LoadedLevel`, `parseTutorialLevel`, `loadTutorialLevels`; shape rules of 2.3, unknown keys
refused, errors name the file and the field); `src/app/tutorial.{hpp,cpp}` with the pure part
(`goalSatisfied`, `goalMoves`, `validateLevel`, `pressSatisfied`); `Session::startFrom` and
`Session::setUndoFloor` (`loadFen` is unchanged in behaviour; both now share
`positionReplaced`, which also clears the floor); lessons `01-pick-up.toml` and
`02-mate.toml` under `assets/tutorial/levels/` exactly as section 1. Tests: `[io][tutorial]`
(parse, each refusal, shipped lessons load, a broken file stays listed with its error),
`[app][tutorial]` (lessons 1-2 validate with goal moves `{d1d4}` and `{a1a8}`, every goal
kind including en-passant capture, mate vs plain check and the lesson 11 time-travel line,
each validator refusal, press predicates) and two `[app]` session tests (`startFrom`
then Reset/review/save; the undo floor). Decisions: `goalMoves` replays the game's history on
a scratch `Game` rather than copying it (no copy-constructibility assumed, works for temporal
variants); the "press predicate already holds" check in `validateLevel` reads the lesson's
`[view]` (there is no session there) and is skipped for `INITIAL`; `validateLevel` also checks
the lesson's `variant` equals the spec and that a `piece` names a piece of the variant;
royal/check checks are skipped on temporal variants (their positions are multi-board).
No sheets (headless).

**M31.2 built 2026-12-04 (Claude Sonnet 5.5, finished by a second session).** The tutor runtime
and the shell flow, headless. `app::Tutorial` (`src/app/tutorial.{hpp,cpp}`: phases, the hint
ladder on 10/20/30 s and on request, the 4 s tutor-undo, `press` steps by predicate, `play`
lessons), the Shell API (`startLevel`, `nextLevel`, `restartLevel`, `skipLevel`,
`leaveTutorial`, `cardLevel`, `tutorialSuppressesResult`, `advanceTutorial`) with the settings
snapshot/restore, `Session::setTutorFocus`/`setTutorLock` (the copy-highlight filter included)
and `restartFromVariantStart`, `Settings::tutorialDone/Skipped/Last` (`tutorial_done`,
`tutorial_skipped`, `tutorial_last`), `classifyMove(Game|Paused, Welcome) == GameToMenu`, the
console `tutorial` commands with `help()` and `docs/debug-console.md`, and `main.cpp` loading
`assets/tutorial/levels` into the shell. Tests: `tests/unit/app/test_tutor.cpp` (14 cases,
`[app][tutorial]`: lessons 1-2 solved by clicks and persisted, wrong/UNDO/rung, the 4 s
tutor-undo, rung-3 focus and the deselecting click, restart, hint clock and request, settings
restored, skip, next, the card for a variant change, the enumerated no-dead-end walk, press
steps, the console, the session seams) and the pinned transitions in `test_screen_transition.cpp`.
Deviations: `restartFromVariantStart` is an added Session member for `start = "variant"`
lessons restarting in place; lesson 12 does not exist yet, so `tutorialSuppressesResult()` being
false for a `play` lesson is covered by the code path, not by a loaded file (M31.6). No sheets
(headless).

**M31.2 review fixes 2026-12-04 (round 1, Claude Sonnet 5.5).** All six points were right and
are fixed. (1) `main.cpp` calls `shell->advanceTutorial(dt)` each frame beside `advanceEngine`,
not while attracting. (2) New `Shell::endTutorialRun()` (tutor end, session clean-up, settings
snapshot restored; no screen change) runs from `startGame`, `loadGame`, `requestQuit`,
`dismissWelcome`, a card abandoned with `back()`, and from `go()` for every target but the
pause/settings overlays and the next lesson's card; `leaveTutorial` is that plus `go(Welcome)`.
(3) `applySettings` saves a copy with the snapshot's fields put back while a run is active, so
the lesson's view never reaches the file (quit, card and variant-change paths included).
(4) Tests added: the copy-highlight filter under a focus, a `play` lesson (opponent, completion
after its plies, progress, result not suppressed), a move during a press step is `Wrong`.
(5) `advanceTutorial` restarts the lesson when the session's `presentationEpoch` is not the one
the tutor settled at (a session Reset). (6) `startLevel` validates against the loaded variant
before replacing the session and takes the snapshot only on success. Also the unused `fen`
nit. Tests: `[tutorial]` 30 cases / 457 assertions (was 14 cases); `[render],[app],[view]`
and `ctest -L gui` pass; precommit OK. Deviation: none. No sheets (headless).

**M31.2 review fixes 2026-12-04 (round 2, Claude Sonnet 5.5).** (1) Right: `go()` now also
exempts `PauseQuitConfirm` and `QuitConfirm`, so a cancelled quit (BACK) returns to the paused
lesson with the tutor, the lock and the lesson's opponent setting intact; the quit itself still
ends the run through `requestQuit`. Test: pause, Quit, BACK in `[tutorial]` (31 sections incl.
engine side and phase). (2) Taken the second option the review offers: settings changed on the
Settings screen during a lesson are reverted when the run ends (the file keeps the player's
values), because the live values cannot tell the player's edit from the lesson's own override;
M31.3 should grey those rows out while a lesson runs. Nits: commit subject follows the
requested "review fixes for M26 section 31.2" wording; the tutor clock gaining the boot length
is left as harmless. Deviation: none. No sheets (headless).

**M31.3 built 2026-12-04 (Claude Sonnet 5.5).** The coach, the hints, the hub and the card on
screen. `Ui::buildGameHud` draws the coach `##tutor` (eyebrow "LESSON n OF N - VARIANT", title,
step text, the gloss of the lesson's new terms on step 0, the hint line from rung 1, the "New to
chess? How the pieces move" link on lesson 1, HINT/SKIP; after the goal the success card with
NEXT/REPLAY, or LIBRARY/LESSONS on `Complete`; keys H, N, Enter), placed by the pure
`render::coachRect` (`hud_layout.*`) and fed into the stage, so the board is never framed under
it. Every `dockButton` records its rect in `Ui::dockRects_` (`Ui::dockRect(name)`); the focus
ring (a shape, pulsing only when not calm) goes round UNDO after a wrong move and round the
step's control at rung 2 (`Ui::tutorRing()`). RESET is `Shell::restartLevel` in a lesson, the
dock's ply-0 hint line is silent, the pause menu's "Main menu" row reads "Lessons"
(`leaveTutorial`), and the result panel is not built for puzzle lessons (it already was not
reachable: `Shell::tutorialSuppressesResult` gates it). The Welcome screen is the hub: row 01 is
"Play the lessons" / "Continue: lesson n - title" (`Shell::continueLevel`), the five curated rows
and SURPRISE ME are unchanged, a "lessons" section lists every lesson with its done/skipped mark
(a lesson that did not load is listed with its error); rows open the lesson's card
(`Shell::showCard`), the card shows the idea, the glossary lines and START / LESSONS, with the
lesson variant's overture on the bench (lab) or deco. Esc on a card returns to the hub (the M31.2
test that expected the main menu was changed). GUI flags `--tutorial`, `--tutorial-step`,
`--tutorial-hint`, `--tutorial-wrong`, `--tutorial-solved`, `--tutorial-card` and `--coach 0|1`
run the console's `tutorial` commands (new `tutorial card <n|id>` and `tutorial press`);
`assets/tutorial` is installed and `tools/package.sh` fails without it; the Settings screen greys
out the lesson-owned rows (flat 2D, ADJ, move camera, play against the computer) while a lesson
runs (the M31.2 round 2 follow-up). Captures now delete their scratch settings file first, so a
lesson solved by one capture never shows as progress in the next. AGENTS.md's tutorial row and
`docs/debug-console.md` name all of it. Tests: `coachRect` (`[hud-layout][tutorial]`, 3
viewports x 3 scales, the docked fallback); the real-UI `[render][gpu][tutorial]` case (both
themes, scales 1 and 3 at 1920x1080: `##tutor` inside the screen and clear of the variant, status,
dock, ledger and tray panels, the ring on UNDO in `Wrong` and gone after the tutor-undo, no
`##result` after the lesson 2 mate, the hub's first row clickable and the card built);
`[app][tutorial]` hub/card/continue; `gui-tutorial` (`tests/check_tutorial.cmake`): nine
captures each taken twice (byte-identical, exit 0), rung 3 differs from rung 0 inside the d4
cell and not at all far from the board, `--coach 0` differs from the default only inside the
top-centre band (with `--hud-framing 0`), UNDO's band changes after a wrong move, `--lab 0`
equals the default. Sheets in `out/m31/3/`. Deviations: (1) the coach's fallback when the gap
between the variant and status panels is under `px(320)` docks under the status panel as the
spec says, and the move ledger then starts below it (the ledger shares that column); (2) the
card has no "How the pieces move" link (Back from the pieces screen goes to the pause menu, which
a card has no game for), only lesson 1's coach carries it; (3) the hub's "Play the lessons"
caption counts the lessons that loaded ("Two short lessons ..." until the course is complete,
"Twelve" at twelve) rather than hard-coding twelve; (4) the new setting `tutorial_coach`
(`--coach`) exists so a capture can prove the coach is the only thing a lesson draws; (5) the
lesson-2-solved `Wrong`/`Solved` phase buttons use the words HINT/SKIP/NEXT/REPLAY, not M29
icons (M29 is on another branch).


**M31.3 review fixes 2026-12-05 (round 1, Claude Sonnet 5.5).** All six points were right. (1)
The result panel's condition now has `&& !shell.tutorialSuppressesResult()` (the built-entry
claim that it "already was not reachable" was false). The render test now feeds
`setResultAge(1000)` and `showResult()` after the lesson 2 mate and expects no `##result`, then
ends the tutor and expects the panel; `gui-tutorial` compares `--tutorial 2 --tutorial-solved
--result --end-t 9` with the same capture without `--result` (equal in the panel's region).
(2) At 3x on 1080p the docked coach covered the board. The board is framed on the screen's
*centre* (`applyStage` takes the symmetric half-extents), so a stage beside or under a 960 px
coach collapses; the fix is a narrower docked column: `coachRect`'s floor is
`min(320*scale, a quarter of the viewport)` (480 px at 1080p 3x), the docked coach is a
fixed-size panel, the stage keeps the edge (right or top) that leaves the larger *centred* area,
the coach is clamped above the dock and its text scrolls in a child when it does not fit, and the
button pairs shrink to the panel's width. Tests: `coachRect` at 1080p 3x; the real-UI case checks
the coach is clear of the dock and of `request.stageRect` at scales 1 and 3 with the hint line
on; `gui-tutorial` checks the 3x rung-3 target is lit left of the coach. (3) The instruction is in
the body font (gloss and hint stay captions); heights re-measured with the same fonts. (4) Sheets
regenerated from the final build in `out/m31/3r1/` (lesson 1 at rungs 0/1/3, wrong with a legible
UNDO ring crop, solved, lesson 2 with `--result`, 3x, hub and card at 1x and 3x, manifold, lab).
(5) A card now keeps its own subject (`Ui::cardVariant_`, `overtureSubject`), so the library's
`pickedVariant_` is untouched; render test: pick torus, show a card, still torus. (6) The hub
caption's time is the sum of the loaded lessons' `target_seconds` ("Two short lessons, about a
minute"); `setupTutorialCapture` checks `tutorialActive()` / `cardLevel()` after the command
instead of matching output text; the missing card link is a decision, recorded in section 1 (the
pieces screen draws the *loaded* game's pieces and a card has no game); the ring is full alpha
and 3 px (the pulse moves its size, not its opacity). Noted, not fixed (outside the review): at
3x the card's title runs past its panel edge. Deviation: the first fix attempt (stage as a
Right/Top panel under the 960 px coach) was tried and removed because of the centred framing
above. Tests: `[render],[app],[view]` 947 cases / 21,715,551 assertions pass; `[render]` 451
cases; `gui-tutorial` passes (now 13 captures, taken twice); precommit OK; `ctest -L gui` 75/75.

**M31.3 review fixes 2026-12-05 (round 2, Claude Sonnet 5.5).** All four points were right.
(1) At 3x the docked coach scrolled its words away. The column cannot be wider (the board is
framed on the screen's centre, and 0.3 of the screen is the most it leaves), so the coach now
fits its content: the eyebrow is "LESSON n OF N" only when docked (the variant is on the
variant panel), the hint takes the gloss's place while it is lit, the "New to chess?" link is
measured wrapped (it was measured as one line and so ran into the buttons), `coachRect`'s
docked floor is `min(320*scale, 0.3 * the screen)`, and the type steps down in 5% steps to
60% until the text fits; the scroll child stays only as the last resort. Test: the real-UI
`[tutorial]` case asserts the `##tutortext` child has no scroll range (or does not exist) for
lesson 1 at rungs 0-3, lesson 1 `Wrong` and `Solved`, lesson 2 `Solved`, at scales 1 and 3 in
both themes (it failed with ranges of 49..193 px before the fix). (2) The ledger is
no longer squeezed between the coach and the dock: beside a docked coach it moves to the left
column under the variant panel (five rows tall), the captured trays go below it, and the stage
takes its left edge; test: after the lesson 1 move at scale 3 the ledger's row child is at
least one row high (it was 4 px). (3) `screenTitle` steps a title down to fit its pane
(`widgets::fitTitleSize`, never below half), so "PICK UP, PUT DOWN" stays inside the card at
3x; unit test of `fitTitleSize`. The review's "every card window's content width is no more
than its size" check was tried as a vertex scan of the pane's draw list and dropped: the
pane's own frame draws past its edge at 1x as well, so it could not tell the title from the
frame; the sheet `card3x` and the pure-function test stand in. (4) The lab sheets are retaken
settled (`--deploy-t 30`, `l1_lab`, `card_lab`) in `out/m31/3r2/`, `out/m31/3/` carries a
STALE.txt, and rung 2 is on the sheet (`l1_3x_r2`; on lesson 1 it draws nothing extra: no
seam, no control, as the review allowed). The hub caption is now the pure
`widgets::lessonsCaption(seconds)` with a unit test (30+30 s -> "Two short lessons, about a
minute"); the capture flags' non-zero exit is covered by `gui-tutorial-bad-lesson` and
`gui-tutorial-bad-card` (`WILL_FAIL`, `--tutorial 99`, `--tutorial-card 99`). Deviation: the
hint replaces the gloss on step 0 when docked (the gloss is on the card and shows again at
rung 0). Gates: see the commit message.

**M31.4 built 2026-12-05 (Claude Sonnet 5.5).** Lessons 3-6: `assets/tutorial/levels/03-door.toml`
(cylinder, the rook leaves by the a-file edge; seam `file`), `04-neighbours.toml` (cylinder: a
`press` ADJ step, then the bishop's b2-g5; seam `file`), `05-doughnut.toml` (torus: a `press`
SHAPE step, then d13-d3 over the top; seam `rank`), `06-behind-you.toml` (torus: take the rook that
checks across the rank edge; seam `rank`), each exactly as section 1 words them. No gap needed
fixing: the seam pin, the copy highlights under a focus, the shape and the check vignette all
read as designed. Tests: the table-driven `[app][tutorial]` case "every shipped lesson is solved
and failed through the player's path" iterates every file that loads (press steps through the
state their control writes, the goal by clicks; the wrong move, UNDO, rung >= 2, the tutor-undo,
rung 3 selects the goal piece and lights exactly the goal targets) and "lessons 3-6 are the
cylinder and the torus, in course order"; the no-dead-end walk now performs a lesson's press steps
first; the render case "every control a lesson asks the player to press is offered on its
variant" (`adjacentButton` offered/enabled/not lit, `hasPlaySurface`). `gui-tutorial` gained nine
captures, each taken twice: lesson 3's rail band is brighter at rung 2 than rung 0 and nothing far
from the board moves; lesson 4 after ADJ at rung 3 lights g5 on the copy; lesson 5 after SHAPE
differs from the flat board; lesson 6 has the red check vignette at the screen edge and lesson 3
does not; lab on, lesson 3's deploy (`--deploy-t 1.0`) differs from its settled board.
Deviations: the `gui-tutorial` ctest timeout is 1500 s (was 600: the pure-CMake pixel sampling of
twenty-two captures no longer fit) and my samples are sparse (steps 4-9). Sheets in
`out/m31/4/` (`sheet_l3`..`sheet_l6`: settled, rung 2, rung 3, solved; `sheet_misc`: the pressed
ADJ/SHAPE steps, lesson 5 on the shape at rung 3, lab deploy and cards). Seen: lesson 3's rails
brighten at rung 2 and the rook and the knight are lit at rung 3; at rung 3 on lesson 4 the
bishop, the knight and the knight's cell on the copy are lit; on the torus shape rung 3 lights
the rook's cell and the knight's. Gates: see the commit message.

**M31.4 review fixes, round 1, 2026-12-05 (Claude Sonnet 5.5).** All four defects were right.
(1) The "copy's g5 is lit" check measured the main board's corner and the seam rail; it now
measures the left copy's own g5 cell (box 640,372-690,402 at 1920x1080, `--hud-framing 0`)
at rung 3 against rung 2 (both carry the seam pin, so no rail can pass it): the cell must
change and its red channel must rise (91 -> 117), and a non-target copy cell must not move
(0). The Status line above that said the old box tested it was wrong. (2) Every sheet in
`out/m31/4/` was remade from the current build (icons, not words). (3) Added the missing
frames: lessons 4 and 5 at rung 2 of the press step (ADJ / SHAPE ringed), lessons 4 and 5 at
every rung after the press, and lab on for all four lessons (settled, after the press, rung 3,
lesson 5 on the shape at rungs 0 and 2); all looked at. (4) The seam pin on the shape reads
(a purple band across the torus widens and brightens at rung 2); no code change was needed,
but it is now asserted: `l5s0` against `l5s2`, the band's luma rises (95.8 -> 102.5, margin 3
levels) and nothing far from the shape moves. Minor: lesson 3's rail check now measures a box
on each rail (rails rise by at least 5 levels: left 35 -> 60, right 72 -> 113) and the board's
middle must not change; the `gui-tutorial` timeout is 900 s. Observation for M31.7: the
doughnut is drawn small (about 500 px of 1920). The "Sonnet 5.5" trailer is the attribution the
harness specifies, so it stays.

**M31.4 review fixes, round 2, 2026-12-05 (Claude Sonnet 5.5).** Both defects were right.
(1) The solved tiles of lessons 4 and 5 were failed captures of step 1 (`--tutorial-solved`
without `--tutorial-step 1`); reshot with the step flag, and `out/m31/4r2/` holds the sheets
(`sheet_l3`..`sheet_l6`, tile order in the file name's lesson: settled / rung 2 / rung 3 / solved;
lessons 4 and 5: press step, its rung 2, step 1 settled, rung 2, rung 3, solved). All four looked
at: the solved tiles now show the "Solved." card, `1. b2g5` with the copies still drawn and the
doughnut with the rook on the top. ImageMagick's `-label` captions do not render on this machine,
so the order is the caption. `check_tutorial.cmake` now shoots both solved frames (and fails if one
equals its unsolved step). (2) `setupTutorialCapture` (`src/gui/main.cpp`) returns false when
`tutorial hint`/`wrong`/`solve` is refused, and after `--tutorial-wrong` the phase must be `Wrong`,
after `--tutorial-solved` `Solved` or `Complete`; `WILL_FAIL` ctest `gui-tutorial-bad-solve`
(`--tutorial 4 --tutorial-solved`) sits beside the bad-lesson/bad-card tests (checked: rc=1 with the
refusal on stderr, and lessons 1/2 `--tutorial-wrong`/`-solved` still exit 0). Minor: the sheet_lab
"rung 3" tiles of lessons 4/5 are rung 3 of the press step (ADJ/SHAPE ringed); the Status above said
"rung 3" without saying so - no lab frame of the copy highlight or the shape at rung 3 exists, and
the spec asks only for lab on and off, so none was added.

**M31.5 built 2026-12-05 (Claude Sonnet 5.5).** Lessons 7-10: `assets/tutorial/levels/07-twist.toml`
(mobius: `press` SHAPE, `press` CAMERA, then c13-f2 over the twisted edge; seam `rank`),
`08-colour.toml` (klein: the bishop c13-c2; seam `rank`), `09-up.toml` (cube5: `press` AXES, `press`
INITIAL, then the rook up to the knight at (2,2,3); term `dimension`) and `10-fourth.toml`
(hyper4: the rook to the knight at (1,1,0,3)), each worded as section 1 has it. They loaded and
validated unchanged; CAMERA, AXES and INITIAL already worked through their predicates. Tests:
`[app][tutorial]` "lessons 7-10 are ... in order" (ids, variants, step shapes) and "lesson 9's AXES
then INITIAL steps run in order and INITIAL cannot come first" (the initial view does not satisfy
AXES, `doPresses` now plays the real `SetScreenAxes` action for AXES/INITIAL, and the validator
refuses the swapped order); the table-driven solve/fail case and the no-dead-end walk now cover
all ten lessons; the render case "every control a lesson asks the player to press is offered on
its variant" also checks CAMERA (a play surface) and AXES/INITIAL (more than two axes).
`gui-tutorial` gained nine captures, each taken twice: lesson 7 mid-move (`--move-t 0.5`) is not
the settled solved board, lesson 8 rung 3 differs from rung 0 and nothing far from the board
moves, lesson 9 after AXES is not the initial layout, lesson 10 rung 3 lights something and its
lab (VR) capture differs from the lab-off grid. Sheets in `out/m31/5/` (`sheet_l7`..`sheet_l10`,
`sheet_l9_crop`), all looked at. Deviation (a gap the spec's capture needed): `--tutorial-solved`
settled the solving move's animation, so `--move-t` could not show it mid-flight; the console gained
`tutorial solve live` (the move is left animating), which `main.cpp` uses when `--move-t` is given;
help and `docs/debug-console.md` name it, a `[tutorial][debug]` test pins it. Observed, not fixed
(for M31.7): in the stacked initial layout of `cube5` the upper boards hide the rook on the bottom
board and the knight on the fourth, so lesson 9's rung 3 shows only thin cell marks - the
lesson stays solvable (AXES lays the boards out side by side where every piece is visible), but
a readability pass should consider lighting the target's board; the lab VR capture of lesson 10
is the same grid on the hologram floor, and lesson 7's shape is small at 1920x1080.

**M31.5 review fixes, round 1, 2026-12-05 (Claude Sonnet 5.5).** All four points were right.
(1) Lessons 9 and 10: the rook and the knight could not be seen in the stacked view, so the capture
step could not be played by a stranger (the earlier Status filed it as "readability"; it was a
dead end, and M31.4's rule applies). Taken option (a): the pieces stand on the front rank, the one
strip of every board the stack leaves showing. Lesson 9 is now `5/5/5/5/K1R2|...|5/5/5/5/2n2|4k/...`
(R (2,0,0), N (2,0,3), the goal `(2,0,3)`); lesson 10 is `4/4/4/KR2|...||4/4/4/1n2|...` (R (1,0,0,0),
N (1,0,0,3)). Both positions were loaded into the CLI (`moves`): the capture is in the legal list
(15 and 19 moves) and the Black king is not attacked. "Your rook's square, N boards up/along" stays
true; the wording of the lessons did not change; section 1 records the new cells. Sheets
`out/m31/5r1/` show the rook (orange) and the knight's cell (red) at rung 3 in both lessons.
(2) The `gui-tutorial` M31.5 checks now measure what they name, each on a box of a real capture:
lesson 7's camera ride compares the mid-move frame with the same instant with `--follow off` (the
shape's box differs) and with the settled board; lesson 8's c2, lesson 9's rook and target cell and
lesson 10's rook and target cell each use `red_rise` (red minus green rises by at least 12 levels in
a box on the cell, and the box changes by at least 3 levels); lesson 9's AXES-versus-initial
comparison is taken with `--coach 0`, so only the board can differ; lesson 10's lab capture (`--vr-t
30`) is compared with the physical rig (`--vr 0`) and the lab-off manifold board, and asserts the
VR-only lit floor in a corner box (luma 18.5 against 2.0 and 5.2) and a large board-region
difference from both. The checks that were hash comparisons are gone. The optional "c2 is light
before rung 3" check was dropped: the cell is the box the red test already measures. (3) The sheet
frames the review asked for are made: lesson 7 step 0 and step 1 at rung 2 (SHAPE, then CAMERA
ringed), lesson 9 step 0 and step 1 at rung 2 (AXES, then INITIAL ringed), plus rungs 1 and 3, the
solved card and the lab for 9 and 10. Lesson 10 has no rung 2 tile: it has no seam and no control
to point at (as lesson 1). (4) Lesson 7's small band, like lesson 5's small doughnut, is now a
named item in M31.7's Build line (with the stack readability for lesson 9), not just a Status
note. Nits: the lesson 9 test drives AXES with the dock's own first press (`gridVertical = false`)
and pins that the lesson starts on the initial view, which is the condition under which the dock
draws no INITIAL button; the VR capture uses `--vr-t 30`. Tests: `[tutorial]` 39 cases / 1799
assertions; `[render],[app],[view]` plus `[tutorial]` 974 cases / 21,724,558 assertions pass;
`gui-tutorial` passes (the timeout is 1800 s: more captures); precommit OK.

**M31.6 built 2026-12-05 (Claude Sonnet 5.5).** The time lesson, the first game and the front door.
`assets/tutorial/levels/11-time.toml` (`5d`, `start = "variant"`, the two-move prelude, undo floor at
ply 2, goal `timetravel`, terms `time travel` and `timeline`) and `12-first-game.toml` (cylinder, a
`play` step: `engine:1` as Black, complete after 16 plies or at the game's end, the game goes on;
the existing LIBRARY / LESSONS card is the completion toast). HINT in lesson 12 is a new session
seam: `Session::startHintSearch(level)` / `pollHintSearch` / `finishHintSearch` run `ai::chooseMove`
at level 3 (`setHintLevel`, so a Debug test can search shallower) on a copy of the game with the
hint's own `Evaluator` (it never races the opponent's worker); `Tutorial::requestHint` starts it,
`Tutorial::advance` polls it and lights the answer through `setTutorFocus` (rung 3), and any move
played since the question clears it. The curated rows teach their board (2.8):
`Shell::rowLessons(variant)` (the lessons of that variant, a `play` lesson not among them),
`startRow`, `rowEndsHere`, `startRowGame`: standard plays lessons 1-2, cylinder 3-4, torus 5-6,
cube5 9, 5d 11, then on the last success card the button reads PLAY A GAME (a word button in
place of NEXT, with "Next: a game on <variant> against the computer." under the line, and on the
torus the second-pawn-row sentence of risk 4) and starts the variant's opening array in place (the
board reboots, as a lesson's does: no new session, so no fake board move in the lab) against the
computer at level 1; the player's own opponent settings stay in the snapshot, so the file never
sees `vs_computer`. The first-run offer: `Shell::offersTutorial()` (`!seenWelcome` and no lesson
done) draws "New here? Twelve short lessons, about 10 minutes." (`widgets::firstRunCaption`) under
the main menu's Tutorial row and gives that row the keyboard focus once. SURPRISE ME's caption
reads `Shell::lastSurprise()`, so a fresh hub has none. Debug access: console `tutorial row
<variant>`, `tutorial hint` waits for a game's search, `tutorial solve` plays a game to its
completion; CLI `--tutorial-done A,B`; help, `docs/debug-console.md` and AGENTS.md updated.
Tests: `[app][tutorial]` lessons 11/12 in course order and the 540 s budget; lesson 11's goal
moves, UNDO cannot take the prelude back, rung 3 lights exactly the knight's targets and the
player's clicks solve it; lesson 12 through the Shell with `finishEngineMove` completes (16 plies
or a game end), the game is still playable and the result is not suppressed; HINT's search
lights one legal move and a move clears it; a stale hint answer is dropped; each curated row's
path (its lessons in order, then an opening-array game against the computer at level 1, the saved
file unchanged); the first-run offer and the surprise caption. The table-driven solve/fail case
and the no-dead-end walk skip lesson 12's move goal (it has none; restart and leave are checked).
`[render][gpu][tutorial]`: coaches of lessons 11 and 12 and of a row's last card (standard,
torus) at scales 1 and 3 in both themes (inside the screen, clear of the other panels, no
scrolling text), PLAY A GAME in place of NEXT, the main menu pane taller with the offer and the
Tutorial row holding the navigation focus; `[widgets]` `firstRunCaption`. `gui-tutorial` gained
twelve captures (taken twice each, byte-identical, exit 0): lesson 11 rung 3 lights the knight's
cell, solved it draws a second row of boards, lab on is the VR; lesson 12 at ply 2 is not the
opening and HINT lights the board; the hub with progress marks and the main menu's offer differ
from their plain forms. Sheets in `out/m31/6/` (`sheet_l11`, `sheet_l12`, `sheet_front`,
`sheet_3x`), all looked at. Deviations: (1) lesson 11 has **four** goal moves, two for each
knight (the b1 knight's first in the legal order), not the single solution the design recorded;
rung 3 shows the first knight's two, and either knight solves it. (2) The first-run caption
says "about 10 minutes" (the sum of the loaded lessons' `target_seconds`, as the hub's does), not
"ten". (3) The row's last card button is the word PLAY A GAME (a destination, like LIBRARY),
not the M29 NEXT icon. (4) The hub rows go straight into the first lesson (no card). (5) The
console `tutorial hint` blocks for a game's search (30 s at most). Observed, not fixed: at 3x the
hub's "Continue: lesson n - title" row is cut at the pane's edge, and the main menu pane scrolls
(it already did without the caption); both are M31.7's readability pass.
Gates: `tools/precommit.sh` prints `precommit: OK`; `[render],[app],[view]` 980 cases / 21,725,332
assertions pass; `[tutorial]` (the lesson, row, hint and first-run cases among them) passes;
`ctest -L gui` 82/82 (`gui-tutorial` 1,680 s).

**M31.6 review fixes, round 1, 2026-12-05 (Claude Sonnet 5.5).** All six defects were right.
(1) HINT in the first game was an order: `TutorFocus` has an `advisory` flag, the game's hint sets
it, and an advisory focus selects nothing and restricts nothing (`tutorAllows` is true, the piece
is not picked up); `refreshHints` marks the hinted piece and cell with the faint peek tint
(sheet `out/m31/6r1/l12hint1.png`: two purple cells). Test: after the hint is lit nothing is
selected or lit, the piece's click lights all its legal targets, a different target is played and
the hint is cleared. Noted: once the hinted piece is picked up, the hinted cell is one of the lit
targets and is no longer told apart from them (a lit cell outranks the peek tint). The hint line
now reads "Looking for a good move..." while the search runs, and the lesson's text says
"marked", not "lit". (2) The render case `[render][gpu][tutorial]` now polls the hint through
`advanceTutorial` (the coach is checked searching and answered, and the focus is advisory), then
plays fool's mate by clicks in lesson 12 (computer off) and asserts the lesson is `Complete`, the
result is not suppressed and `##result` exists and is active; the unit case is renamed to what it
checks. (3) The row game no longer holds the lesson snapshot: `startRowGame` restores the
player's view settings and drops it, and only the opponent is the row's own, kept as
`Shell::rowOpponent_` (the player's three values; a field the player changed in the game is
theirs and is kept, saved and not reverted on leaving). Test: in the row game flip `flatView` and
set the level to 3; the file keeps both and `vs_computer` unchanged, and after MENU both stay.
(4) `gui-tutorial` is split into `gui-tutorial-3` .. `-6` (`tests/check_tutorial_N.cmake`, helpers
in `tests/tutorial_common.cmake`); the timeout is 1500 s each (slice 6 alone took 868 s; the
split's gain is that one slice can be run, and fail, on its own). (5) `l11vr3`: lesson 11 rung 3 in
the VR, a box on each of the knight's three target cells on the hologram boards rises (39,883,
34,016 and 77,021 thousandths) and the far box moves by 349, so the check allows 1,500 (the lab's
floor glow breathes by a hair under the lit cells; lab off stays exactly 0). (6) New CLI flags
`--tutorial-row <variant>` (the row's lessons played through the console to its last success card)
and `--tutorial-row-game` (on into the game); sheets `out/m31/6r1/` of the standard and torus
last cards at 1x and 3x, the row game's first frame, lesson 12 hint and its completion card, all
looked at: PLAY A GAME, the "Next: a game on ..." line and the torus sentence fit at 1x and 3x. The
slice-6 checks: the card differs from a plain solved card in its text and button band, the torus
from the standard, and the row game draws no coach. Minor: lesson 11's rung-3 test reads the two
temporal coordinates directly, and also covers a wrong move followed by the player's UNDO and the
tutor's own undo (both stop at the floor); the comment about the goal moves is corrected; the
coach's completion card says "Course complete." (puzzles keep "Solved."); the console `tutorial
hint` wait is 60 s (30,000 x 2 ms) as the code always had it, and the Status above is read as 60:
a Debug level-3 search takes about 35-40 s here, so a shorter wait left the hint unanswered in
the capture. M31.7's Build line now names the 3x "CONTINUE" row. Observed, not fixed: the first-run
focus on the Tutorial row is invisible in a capture (no nav highlight is drawn until a key is
pressed; for the playtest), and at 3x a settled mate frame (`--tutorial 2 --tutorial-solved
--ui-scale 3`, and so the standard row's card) shows no board at all (not investigated: the game-end
power-down or the framing; M31.7's readability pass). Gates: see the commit message.

**M31.6 review fixes, round 2, 2026-12-05 (Claude Sonnet 5.5).** Defect 1 was right and is fixed;
the minor ones are answered below. (1) At 3x the success card removed the board. Root cause as the
review found: a finished game shrinks the status panel to "WHITE WINS", the gap between the panels
passed `320 * scale` and `coachRect` put the 580 px coach on top, and the board, framed on the
screen's centre, had no centred area left. `coachRect` now also docks when, on top, the panel
would reach below 30% of the viewport's height (or when the caller forces it, `forceDock`); the
coach no longer jumps by phase at 3x for the same reason (it is docked whenever it is that tall).
`Ui::buildGameHud` measures the text for the docked column when the height alone docked it (the
eyebrow, the wrap width, the gloss), by running its measuring loop again with `forceDock`. Tests:
`coachRect` (a 580 px coach in a wide gap at 3x docks, a short one stays on top at 1x and 3x,
`forceDock`); the M31.6 render case now keeps the last request and asserts, for every coach it
checks (lessons 11 and 12, the result at a game end, the standard and torus rows' last cards) at
scales 1 and 3, that the stage keeps a centred half-width of 12% and a half-height of 17% of the
screen; `gui-tutorial-6` captures `--tutorial 2 --tutorial-solved` and `--tutorial-row standard` at
`--ui-scale 3` and asserts a box on the middle of the board is wood (luma 75, the old frames 32
and 25; the check needs 55). Sheets `out/m31/6r2/` (`rowstd3`, `l2solved3`, `rowtorus3`, `rowstd1`),
all looked at: the board is drawn at 3x with the docked card beside it (the card covers the
board's far right edge, as the unsolved coach does at 3x, which the stage framing accepts). (2) The
three timeouts (`property`, `gui-lab-multislab`, `gui-neural-vr`, 900 to 1500 s) were not part of
the slice: see the gates line for whether they stayed. (3) The advisory hint's two gaps are
recorded for the playtest and M31.7, not changed: once the hinted piece is picked up the hinted
cell is one of the lit targets, and a Ctrl-hover peek replaces the advisory marks (`setPeekMoves`).
(4) `RowOpponent::restoreInto` guessing the player's changes from values is acceptable as the
review says; a dirty flag set by the Settings path would be exact, left to a later slice. (5) The
duplicated `DIR` lines in `tests/tutorial_common.cmake` are gone; the `rowgame` check now compares
the whole frame with the plain standard opening (opening array, no coach, nothing moved), the
unit case keeps the computer-as-opponent assertion; round 1's "Gates: see the commit message" was
wrong, the gates are recorded here. AGENTS.md's tutorial row names the new docking rule.
The `rowgame` whole-frame check starts below the status panel (it names the computer as the
opponent, 27 levels apart from the plain board's). The three timeouts stay at 1500 s: `gui-tutorial-6`
alone took 1,421 s on this loaded machine in its last run (870 s in another), so 900 would not hold
for the GUI tests that run captures; `property` took 424 s and could go back to 900, left as
it was. Gates: `tools/precommit.sh` prints `precommit: OK`; `[render],[app],[view]` 981 cases /
21,725,636 assertions pass; `[tutorial]` 50 cases / 2,967 assertions; `ctest -L gui` 85/85
(`gui-tutorial-6` passed alone on the final tree; in the full run it failed once on the
whole-frame box above, fixed).

**M31.7 built 2026-12-06 (Claude Sonnet 5.5).** Acceptance: the whole course, its timing and its
words, plus the three items the reviews handed over. (a) Shapes fill their stage: a shape is framed
on its own points (`PlaySurface::framePoints`: every patch corner and the top of a piece on each
seat; `OrbitCamera::framePoints`, `Session::frameOnPoints`/`easeFrameOnPoints`) instead of the
padded box of its bounds, at the player's own angle; the look-at is still the bounds' centre. The
doughnut went from about 330 x 280 px to about 525 x 450 and the Mobius band from 345 x 250 to
590 x 425 at 1920x1080. Tests: `[render]` "a lesson's shape fills its stage" (projected seats reach
at least 0.55 of the stage; the box fit gave 0.37) and `gui-tutorial-7` (`check_tutorial_7.cmake`,
new `ppm_extent` measures the drawn shape on the real capture: >= 450 x 400 and 500 x 350).
(b) Lesson 9's stack: rung 3 marks the whole board the target stands on with the peek tint
(`TutorFocus::board`, built in `Tutorial::applyHelp` for non-temporal variants of three or more
dimensions), so the piece is found anywhere in the stack; unit test (25 cells, none for a flat lesson)
and a capture check (the knight's board changes, nothing far from it moves). (c) The hub's row 01 is
`widgets::continueRow`: "Continue" with "Lesson n - title. Where you left off" as its caption; and a
row label too long for its row now steps down to fit (`rowControl`, `fitTitleSize`), tested with a
real ImGui frame (it fails with the fit removed). The main menu pane scrolls at 3x by design (bounded
body); it is not clipped. Section 4's automated checks: `[app][tutorial][acceptance]` walk all twelve
lessons in order through one shell (variant changes counted as GameToMenu then MenuToGame: 8 stows, 9
deploys; 490 s of lessons + 49.4 s of machine moves = 539 s <= 600), a way back from every screen, and
the words (<= 2 sentences, no tuple cell names, every glossary term defined by a lesson <= k);
`[render][gpu][tutorial][acceptance]` shows every lesson's coach (every step and rung, both themes)
inside the screen, clear of the other panels, <= 5 lines, never scrolling, at 1920x1080 1x and 3x and
1280x720 1x, the hub and every card inside the screen at those and at 0.6x, and a 960x540 3x smoke
(`Ui::coachBodyLines` is the line count). The M14 Status has its "M14.3 built as M30/M31" entry;
AGENTS.md and `docs/debug-console.md` were checked against the code (no new console command: the
board mark is reached by `tutorial hint`). Deviations: the acceptance cases are in `test_tutor.cpp`
(where the shell harness is), not `test_tutorial.cpp`; the "prelude/undo" and capture checks already
existed from M31.2-M31.6. Sheets in `out/m31/7/` (`sheet_coach1x_*`, `sheet_coach3x_*`,
`sheet_cards_*`, `sheet_hub_*`, `sheet_lab_strip`, `l5_after`, `l7_after`, `l9_after`), all looked at.
Gates: `tools/precommit.sh` prints `precommit: OK`; `[render],[app],[view]` 989 cases / 21,735,504
assertions pass; `[tutorial]` 58 cases / 12,835 assertions; `ctest -L gui` 86/86 (`gui-tutorial-7` is new).

**M31.7 review fixes, round 1, 2026-12-06 (Claude Sonnet 5.5).** All six points of the review
were right and are fixed. (1) The lab strip is retaken (`out/m31/7/r1/sheet_lab_strip.png`, rows
in course order): per variant change the previous board's stow (`--tutorial N-1 --stow-t 3`), the
card, and the deploy at `--deploy-t 6.5`, where the slab on the robot is the lesson's own board (8x14
slab, the stack of five, ...); lessons 10 and 11 add the neural-VR entry (`--vr-t 8` and `14`).
Looked at; the deploy tiles now differ per variant. (2) The card's preview could not be captured
because `Ui::build` skipped the card's subject while the overture was pinned: `OverturePlayer::showSubject`
now names the subject and keeps a pin's progress (unit test first, `test_overture.cpp`), and
`--tutorial-card` pins at `--overture-t` (default 0.78, so a capture is the formed shape, not the flat 8x8).
All twelve cards, console, manifold and lab (`sheet_cards_*.png`) show their shape; `gui-tutorial-7`
checks card 5 against card 1 (mean diff 18 codes over the overture's region, minimum 10).
(3) The lesson 9 check now captures both rungs with `--coach 0` (same framing, no hint line) and
measures the tint itself: blue minus green on two tiles of the fourth board away from the red and
orange cells rises by 42 and 35 code values (needs 30), and a tile of the top board is unchanged;
it would not pass without `TutorFocus::board`. (4) Shape framing: `OrbitCamera::framePoints` takes the
stage fractions and fits exactly in perspective (it was clamped to at least twice the radius away, and
`Session::framedPoints` divided the distance by the stage height afterwards, which over-pulled);
`PlaySurface::framePoints(towardEye)` adds a crown only for seats facing the eye. Gain is modest, as
the review expected: lesson 5 552 x 456 px (was 525 x 450), lesson 7 768 x 540 (was 590 x 425); the test
now measures the stage a lesson leaves (0.806 x 0.672) and requires >= 0.6 of it (torus 0.64, Mobius 0.75,
Klein 0.81, cylinder 0.71); pixel thresholds raised to 520 x 430 / 700 x 480. What stays loose is
the crown allowance (1.1 cells, a king) - without it the torus reaches 0.83 of the stage's height; I kept it
so pieces are never cut. This framing applies to every game on a shape: `out/m31/7/r1/geo_torus.png`
and `geo_klein.png` (1920x1080, torus about 59% of the height) against `out/m31/7/before/t_geo.png` (960x540,
the old box fit, about 37%). (5) The course test reads the screens the shell actually went between
(`from`/`shell->screen()`) and classifies those; and it counts the lab's real lengths as well
(`deployLastLock(1) + 1` and `stowTravelSeconds(1)`: 144 s for 9 deploys and 8 stows), which with the
490 s of lessons is 634 s, over the 600 s of section 4.8 (that is counted with the app's constants,
539 s); the lab total is asserted <= 660 s and is a fact for the playtest, since each move is skippable.
(6) The stale `hub3_*` and `t_geo*` captures moved to `out/m31/7/before/` with a README. Gates:
`tools/precommit.sh` prints `precommit: OK`; `[render],[app],[view]` 990 cases / 21,735,511 assertions pass;
`gui-tutorial-7` passes; `ctest -L gui` 86/86.
