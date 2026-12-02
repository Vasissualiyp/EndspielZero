# Möbius chess

Definition: [`variants/mobius.toml`](../../variants/mobius.toml)

The files are glued into a loop with a half-twist: crossing the file seam reverses the
rank coordinate. A rook travelling along a rank returns on the mirrored rank and needs
two full circuits to come home - a fact asserted directly as a test.

The surface is non-orientable, so there is no consistent notion of which way is up -
and that is what the pawns are for. **A pawn's forward is carried across the seam like
everything else.** Pushes run along the ranks, which are not glued, so a pawn only
meets the twist when it captures diagonally across the file seam: it lands on the
mirrored rank facing the other way, and from then on it moves, double-steps and
promotes like a pawn of the other colour. Its colour is unchanged - it is a White pawn
walking towards White's home, and it promotes on White's first rank. Cross back and it
turns round again. The engine calls this *flipped* (`Piece::flipped`, toggled by a move
flagged `Reorient`); FEN writes a flipped piece with a trailing `'` (`P'`). Any piece
with a `forward = true` atom behaves this way on any board with an orientation-reversing
seam or wall unless it declares `flips_on_mirror = false`.

**The opening setup is the staggered one Tony Zeng's Möbius chess asks for**, not the
usual array. Zeng's principle (University of Washington,
`sites.math.washington.edu/~txz/pages/misc/chess_variants.html`) puts "the rooks where the
bishops normally start, and stagger[s] the knights and bishops" so that the first move is
not `Rxh8`: on the ordinary array a1 and h8 are adjacent through the twisted file seam. We
follow his principle, not his exact diagram (that is an image we could not read): rooks on
c1/f1 and c8/f8, king and queen on their usual files, bishops on a1/h1 and a8/h8, knights
on b1/g1 and b8/g8, pawns on the second rank. The array was chosen by search over the
six assignments of two knights and two bishops to the four remaining back-rank squares on
each side (36 pairings): all of them satisfy the start conditions (no non-pawn attacked,
no non-pawn capturable on move one, no king exposed through the seam), and this one was
chosen for symmetry and for keeping the knights on their usual files. No assignment guards
all eight pawns - that needs four bishops in the corner-guard squares - so the knights
still eye the opposite edge pawns through the seam, exactly as Zeng describes.

**Rules:** EndspielZero's own; no castling. En passant works as on any board, and the twist
makes it stranger: a black pawn on h7 answers White's a2-a4, because h7's forward diagonal
wraps across the file seam and lands on a3 - exactly the square the White pawn passed over.
Perft: 24, 590 and 16178 - about the same as standard chess at move one, because the
staggered array replaces the old contact with a position where the seam is blocked.
