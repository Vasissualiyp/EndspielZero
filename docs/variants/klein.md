# Klein bottle chess

Definition: [`variants/klein.toml`](../../variants/klein.toml)

After Alberto Monteiro's *Chess in a Klein Bottle* (chessvariants.com), on his 8x14 board.

The files are glued straight and the ranks are glued with a flip of the file coordinate -
the Möbius board of `mobius` with the files a/h glued as well - giving a closed,
non-orientable surface. It has a consequence you can feel while playing: **a bishop is no
longer colour-bound.** No global two-colouring of a Klein bottle exists, so a bishop can reach
every cell. The test suite asserts exactly that, with a torus as the control showing the
usual half.

Since M26.7a the variant fields the **full army**, with two pawn rows (one of them
**backward pawns**, symbol `W`) around each back rank and four empty ranks between the
armies; it replaces the small army of kings, rooks and knights that earlier versions needed
because a dense army on an 8x8 Klein bottle always starts in contact. The start is
`8/8/wwwwwwww/rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR/WWWWWWWW/8/8` (the seam is
renumbered as in `mobius`: ours = ((his + 2) mod 14) + 1).

Policies we chose (M26.7a): no promotion (the ranks are glued, so there is no last rank), no
castling (the files are glued, so "between king and rook" is ambiguous), en passant for both
pawn directions. The twist reverses the files, not the direction a pawn walks, so no pawn
turns round at the seam.
