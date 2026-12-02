// SPDX-License-Identifier: GPL-3.0-or-later
// The starting positions of the glued variants, pinned against the published setups
// (M26.6). These are data, but data that decides whether a variant is playable: on a
// torus the ordinary array starts in check, on a Möbius band the ordinary rooks are
// adjacent through the seam, and on a closed board a king beside a capturable piece is
// simply lost. The tests here state those facts as engine queries rather than as a
// comment nobody re-checks.
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "game/game.hpp"
#include "io/fen.hpp"
#include "io/notation.hpp"
#include "position/position.hpp"
#include "support/variants.hpp"

using namespace cb;

namespace {

/// The cell of `square` (algebraic, e.g. "a1") on `v`.
CellId cell(const VariantSpec& v, std::string_view square) {
  REQUIRE(square.size() >= 2);
  Coord c(2);
  c.c[0] = static_cast<std::int16_t>(square[0] - 'a');
  c.c[1] = static_cast<std::int16_t>(square[1] - '1');
  return v.dims.toCell(c);
}

bool isPawn(const VariantSpec& v, const Piece& p) {
  return !p.empty() && v.pieces[p.type].name == "pawn";
}

/// The published array for toroidal chess: Wikipedia, "Cylinder chess" (Related
/// variants), and Wikibooks, "Chess Variants/Cylinder Chess"; it is the position of
/// Karl Fischer's *Torus Chess on a Standard Board*.
constexpr const char* kPublishedTorus =
    "r1b2b1r/pp4pp/n1pqkp1n/3pp3/3PP3/N1PQKP1N/PP4PP/R1B2B1R";

/// Zeng's principle applied to the Möbius gluing, chosen by search (see the M26.6
/// Status): rooks on c/f, king and queen on their usual files, bishops on a/h, knights
/// on b/g, pawns on the second rank. Follows Zeng's principle, not his diagram.
constexpr const char* kMobiusStart = "bnrqkrnb/pppppppp/8/8/8/8/PPPPPPPP/BNRQKRNB";

std::string startFen(const VariantSpec& v) {
  return toFen(Position::startPosition(v));
}

}  // namespace

TEST_CASE("torus starts from the published toroidal array", "[golden][variants]") {
  const VariantSpec v = test::loadVariant("torus");
  REQUIRE(startFen(v) == std::string(kPublishedTorus) + " w - - 0 1");

  const Position p = Position::startPosition(v);
  const MoveGen gen(v);

  // The published description, as arithmetic: the rooks protect each other while the
  // opponent's rook threatens them. a1/h1 and a8/h8 are adjacent through the file seam,
  // and a1/a8 through the rank seam.
  CHECK(gen.isAttacked(p, cell(v, "h1"), Color::White));  // h1 defended by a1
  CHECK(gen.isAttacked(p, cell(v, "a1"), Color::White));  // and a1 by h1
  CHECK(gen.isAttacked(p, cell(v, "h8"), Color::Black));
  CHECK(gen.isAttacked(p, cell(v, "a8"), Color::Black));
  CHECK(gen.isAttacked(p, cell(v, "a8"), Color::White));  // a1 threatens a8 ...
  CHECK(gen.isAttacked(p, cell(v, "a1"), Color::Black));  // ... and a8 threatens a1

  // The side to move is not in check and has moves (the shipped-variant test repeats
  // this for every variant; here it is the point of the setup).
  CHECK_FALSE(gen.inCheck(p, Color::White));
  Position mutableP = p;
  MoveList legal(v.moveUpperBound());
  gen.generateLegal(mutableP, legal);
  CHECK(legal.size() > 0);

  // "A move must change the position": our rays end on orbit closure, so a bishop's
  // full diagonal lap or a rook's rank lap is not offered as a null move. The general
  // no-op test below covers every shipped variant; this states it where the published
  // rules make it explicit.
  for (const Move& m : legal) CHECK(m.from != m.to);
}

TEST_CASE("atomic_torus uses the same published array", "[golden][variants]") {
  const VariantSpec v = test::loadVariant("atomic_torus");
  REQUIRE(startFen(v) == std::string(kPublishedTorus) + " w - - 0 1");
}

TEST_CASE("mobius starts from the staggered array Zeng's principle asks for",
          "[golden][variants]") {
  const VariantSpec v = test::loadVariant("mobius");
  REQUIRE(startFen(v) == std::string(kMobiusStart) + " w - - 0 1");

  const Position p = Position::startPosition(v);
  const MoveGen gen(v);

  // The three start conditions the M26.6 search required, checked through the engine.
  // 1. No non-pawn piece of either colour is attacked.
  for (CellId c = 0; c < p.cellCount(); ++c) {
    const Piece pc = p.at(c);
    if (pc.empty() || isPawn(v, pc)) continue;
    CAPTURE(c, v.pieces[pc.type].name);
    CHECK_FALSE(gen.isAttacked(p, c, opponent(static_cast<Color>(pc.color))));
  }

  // 2. No side can capture a non-pawn on move one, and 3. every pawn has a move. Both
  // need the position from each side's point of view.
  for (Color side : {Color::White, Color::Black}) {
    Position q = p;
    q.setSideToMove(side);
    Game g(v);
    g.setStartPosition(q);
    CHECK_FALSE(g.inCheck());
    REQUIRE_FALSE(g.legalMoves().empty());

    std::vector<bool> pawnMoved(q.cellCount(), false);
    for (const Move& m : g.legalMoves()) {
      if (m.captureCell != kInvalidCell) {
        const Piece captured = q.at(m.captureCell);
        CAPTURE(side, moveText(v, m), v.pieces[captured.type].name);
        CHECK(isPawn(v, captured));
      }
      const Piece mover = q.at(m.from);
      if (isPawn(v, mover)) pawnMoved[m.from] = true;
    }
    for (CellId c = 0; c < q.cellCount(); ++c) {
      const Piece pc = q.at(c);
      if (pc.empty() || static_cast<Color>(pc.color) != side || !isPawn(v, pc)) continue;
      CAPTURE(side, c);
      CHECK(pawnMoved[c]);
    }
  }
}

TEST_CASE("klein keeps its small army", "[golden][variants]") {
  // No full army passed the M26.6 start conditions (see the Status), so the small army
  // stays and its array is pinned here.
  const VariantSpec v = test::loadVariant("klein");
  REQUIRE(startFen(v) == "8/8/8/4rnkr/8/8/8/RNKR4 w - - 0 1");
}

TEST_CASE("no shipped variant offers a null move", "[golden][variants]") {
  // "A move must change the position" is a rule on the published toroidal board (a
  // bishop can lap its diagonal), and it is what our ray closure gives everywhere: a
  // ray stops when it returns to the state it started in, so from == to is never
  // emitted. Check every shipped variant at its start, both sides.
  const std::vector<std::string> names{
      "standard",    "cylinder",   "torus",  "mobius",  "klein",
      "mirrorbox",   "cube5",      "hyper4", "torus3d", "torus3d_twist",
      "torus3d_8x8", "hyper4_8x8", "t6",     "atomic",  "atomic_torus",
      "mustcapture", "charged"};
  for (const std::string& name : names) {
    CAPTURE(name);
    const VariantSpec v = test::loadVariant(name);
    for (Color side : {Color::White, Color::Black}) {
      Position p = Position::startPosition(v);
      p.setSideToMove(side);
      Game g(v);
      g.setStartPosition(p);
      for (const Move& m : g.legalMoves()) {
        CAPTURE(side, moveText(v, m));
        CHECK(m.from != m.to);
      }
    }
  }
}
