# Toroidal chess

Definition: [`variants/torus.toml`](../../variants/torus.toml)

After Alberto Monteiro's *Chess in a Toroidal Board* (chessvariants.com), on his 8x14 board.

Both axes glued: the board has no edges at all. Every cell has exactly eight neighbours,
no piece can ever be cornered, and a rank is a closed loop of fourteen cells, a file a
loop of eight.

**Why 8x14.** On an 8x8 torus the ordinary array puts the two back rows in contact, and
even the published 8x8 array (the one from Wikipedia's "Cylinder chess" and Karl Fischer's
*Torus Chess on a Standard Board*, which M26.6 used) leaves the a and h files open across
the rank seam, so the heavy pieces trade at once. Monteiro's fix is a bigger board and a
second pawn row: each army has **two pawn rows, one on each side of its back rank**, and
four empty ranks separate the armies on both sides. Nothing on a torus makes a rank special,
so the array is shifted three ranks from his (M26.7c) and is symmetric: White's pieces stand
on rank 4, his pawns on rank 5 (marching up) and rank 3 (the **backward pawn**, marching down
toward rank 2); Black's pieces are on rank 11, his pawns on rank 10 (down) and rank 12
(backward pawns, up). Ranks 1-2 and 13-14 are empty behind the armies. At the start no file and no diagonal is open across a seam and
no non-pawn piece is attacked.

The **backward pawn** (symbol `W`, `w` for Black) is a piece of its own: a pawn whose
forward is its colour's backward. Its step, double step from its start row, diagonal
capture and en passant are the pawn's, mirrored along the rank axis (`backward = true` in
the piece definition), and it is drawn with its own figure so it can be told from a pawn at
a glance.

Policies we chose where the board has no answer (M26.7a):

- **No promotion**: both axes are glued, so there is no last rank; pawns of both kinds
  never promote.
- **No castling**: with the files glued "between the king and the rook" is ambiguous.
- **En passant** works for both directions: a pawn that double-steps leaves a mark on the
  cell it passed, and an enemy pawn beside it, walking the other way, may take it.
- "A move must change the position": our rays end on orbit closure, so a lap is never
  offered as a null move. This is our choice, not the published rule: Wikipedia's toroidal
  chess text says "bishops can make null moves in toroidal chess"; we do not allow them.

**Rules:** EndspielZero's own torus policies on Monteiro's array. Perft: see the golden
table in `tests/golden/test_shipped_variants.cpp`.
