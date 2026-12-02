# Atomic chess on a torus

Definition: [`variants/atomic_torus.toml`](../../variants/atomic_torus.toml)

The atomic rules on a board with no edges — and the point is that it is not a feature.

Nobody wrote code to make an explosion wrap. The rule says "destroy the cells around
this one"; the geometry decides which cells those are; on a torus the cells around a4
include h4. Rules and geometry are orthogonal, and this variant exists to hold that
claim to a test.

As with the plain torus there is no promotion (no last rank) and no castling (the files
wrap). The starting array is the published toroidal one, shared with `torus`
(`r1b2b1r/pp4pp/n1pqkp1n/3pp3/3PP3/N1PQKP1N/PP4PP/R1B2B1R`).

**Known limitation (M26.6).** That array is a *chess* torus setup, not an atomic one: at
the start five White moves already decide the game - `c1f6`, `d3d6`, `d4e5` and `e4d5`
all capture beside the black king on e6, so the blast takes it (a non-pawn), while `d3d7`
is mate in one. It is kept
because it is the published toroidal array and choosing an atomic-safe start needs a rules
decision (for example kings immune to blasts) rather than a data tweak; the measurement is
recorded in the M26.6 Status.

Rule syntax: [writing rules](rules.md).
