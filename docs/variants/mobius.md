# Möbius chess

Definition: [`variants/mobius.toml`](../../variants/mobius.toml)

After Alberto Monteiro's *Chess in a Moebius Strip* (chessvariants.com), on his 8x14 board.

The **ranks** are glued into a loop with a half-twist and the files are walls: leave the top
of the board and you come back at the bottom with the files mirrored ("a11 would join h12,
b11 would join g12" in his numbering). A rook riding a file comes home mirrored and needs two
circuits to return. (Until M26.7a this variant glued the *files* of an 8x8 board; the
twist is now where Monteiro puts it.)

Monteiro puts the twisted junction between his ranks 11 and 12, inside the empty zone; ours
is at the board's edge, so his ranks are renumbered ours = ((his + 2) mod 14) + 1 and the
start is `8/8/wwwwwwww/rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR/WWWWWWWW/8/8` (`W` the
backward pawn; the engine tests that each piece's neighbourhood across the seam is his).
Each army has two pawn rows around its back rank and four empty ranks separate the armies on
both sides, so no file or diagonal is open across a seam at the start, no non-pawn piece is
attacked and no capture of a non-pawn is legal on move one.

The board is non-orientable, but its pawns do not feel it: the twist reverses the files,
never the direction a pawn walks, so "forward" means the same everywhere and nothing is
ever turned round by the seam.

Policies we chose (M26.7a): **no promotion** (the ranks are glued, so there is no last rank);
**castling is kept**, as Monteiro keeps it, because the files are not glued here;
**en passant** for both pawn directions.
