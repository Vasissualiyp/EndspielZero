# Toroidal chess

Definition: [`variants/torus.toml`](../../variants/torus.toml)

Both axes glued: the board has no edges at all. Every cell has exactly eight
neighbours, no piece can ever be cornered, and a rook's rank is a closed loop of eight
cells.

Pawns survive - a torus is orientable, so "forward" still has a consistent global
meaning - but promotion does not, because there is no last rank to reach. No
`[promotion]` block is declared and pawns simply never promote. Castling is dropped:
with the files glued, "between the king and the rook" is ambiguous.

**The opening setup is the published toroidal one, not the usual array.** On a torus
rank 1 and rank 8 are adjacent, so the standard array puts the two back rows in contact
and White begins in an inescapable check. The position used here is the one Wikipedia
("Cylinder chess", Related variants) and Wikibooks ("Chess Variants/Cylinder Chess") give
for toroidal chess, which is Karl Fischer's *Torus Chess on a Standard Board*: the rooks
sit where the bishops normally start, protected by each other and threatened by the
opponent's rooks, with the knights supporting them from the sides.

Of the published rules, the board, the array and "a move must change the position" are
followed (our rays end on orbit closure, so a bishop's full diagonal lap is not a null
move). Promotion and castling are not: there is no last rank to reach and "between king
and rook" is ambiguous once the files are glued. En passant is declared off for this
variant.

**Rules:** EndspielZero's own torus policies on the published array. Perft: 51, 2162 and
95314.
