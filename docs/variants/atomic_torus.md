# Atomic chess on a torus

Definition: [`variants/atomic_torus.toml`](../../variants/atomic_torus.toml)

The atomic rules on a board with no edges - Alberto Monteiro's toroidal 8x14 board - and the
point is that it is not a feature.

Nobody wrote code to make an explosion wrap. The rule says "destroy the cells around
this one"; the geometry decides which cells those are; on a torus the cells around a4
include h4. Rules and geometry are orthogonal, and this variant exists to hold that
claim to a test.

As with the plain torus there is no promotion (no last rank) and no castling (the files
wrap). The starting array is Monteiro's, shared with `torus`
(`8/8/wwwwwwww/rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR/WWWWWWWW/8/8`, `W` the backward
pawn). Both pawn kinds are spared by the blast, as the pawn always is under the atomic
rules. Four empty ranks on each side of the armies keep every king away from a capture on
move one; the 8x8 published array did not (M26.6 measured five first moves that decided
the game), so that limitation no longer holds.

Rule syntax: [writing rules](rules.md).
