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

bool isPawn(const VariantSpec& v, const Piece& p) {
  return !p.empty() &&
         (v.pieces[p.type].name == "pawn" || v.pieces[p.type].name == "backward pawn");
}

/// Alberto Monteiro's toroidal array on his 8x14 board (chessvariants.com, "Chess in a
/// Toroidal Board"), shifted three ranks (M26.7c) so both armies have two empty ranks
/// behind them and four between them, listed from rank 14 down: W/w is the backward pawn
/// (White's on rank 3, Black's on rank 12).
constexpr const char* kMonteiroTorus =
    "8/8/wwwwwwww/rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR/WWWWWWWW/8/8";

/// The Möbius and Klein arrays: the same army with the twisted seam moved to the board's
/// edge, our rank = ((his + 2) mod 14) + 1 (his 12 is our 1, his 1 is our 4, his 11 our
/// 14).
constexpr const char* kMonteiroTwisted =
    "8/8/wwwwwwww/rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR/WWWWWWWW/8/8";

std::string startFen(const VariantSpec& v) {
  return toFen(Position::startPosition(v));
}

/// Monteiro's claim, as engine queries: at the start no non-pawn piece is attacked, and
/// for either side to move no capture of a non-pawn is legal and the side to move is
/// neither in check nor without a move.
void checkSettledStart(const VariantSpec& v) {
  const Position p = Position::startPosition(v);
  const MoveGen gen(v);
  for (CellId c = 0; c < p.cellCount(); ++c) {
    const Piece pc = p.at(c);
    if (pc.empty() || isPawn(v, pc)) continue;
    CAPTURE(c, v.pieces[pc.type].name);
    CHECK_FALSE(gen.isAttacked(p, c, opponent(static_cast<Color>(pc.color))));
  }
  for (Color side : {Color::White, Color::Black}) {
    Position q = p;
    q.setSideToMove(side);
    Game g(v);
    g.setStartPosition(q);
    CHECK_FALSE(g.inCheck());
    REQUIRE_FALSE(g.legalMoves().empty());
    for (const Move& m : g.legalMoves()) {
      if (m.captureCell == kInvalidCell) continue;
      const Piece captured = q.at(m.captureCell);
      CAPTURE(side, moveText(v, m), v.pieces[captured.type].name);
      CHECK(isPawn(v, captured));
    }
  }
}

}  // namespace

TEST_CASE("torus starts from Monteiro's 8x14 array", "[golden][variants]") {
  const VariantSpec v = test::loadVariant("torus");
  REQUIRE(startFen(v) == std::string(kMonteiroTorus) + " w - - 0 1");
  // The 8x8 published array of M26.6 left the a/h files open across the rank seam (a1
  // touched a8) and the d-file open from d3 through the seam to d6: here every heavy
  // piece is shielded on both sides, so the position is settled.
  checkSettledStart(v);

  // "A move must change the position": our rays end on orbit closure, so a lap is never
  // offered as a null move (the general test below covers every shipped variant).
  Game g(v);
  for (const Move& m : g.legalMoves()) CHECK(m.from != m.to);
}

TEST_CASE("cylinder's standard start is settled across its file seam",
          "[golden][variants]") {
  // The spec asks for every glued variant; the 3-D ones are out of scope for that
  // sentence.
  checkSettledStart(test::loadVariant("cylinder"));
}

TEST_CASE("atomic_torus uses the same array, and the blast spares both pawns",
          "[golden][variants]") {
  const VariantSpec v = test::loadVariant("atomic_torus");
  REQUIRE(startFen(v) == std::string(kMonteiroTorus) + " w - - 0 1");
  // Nothing can be captured at the start, so no king can be blown up on move one (the 8x8
  // array of M26.6 had five such first moves).
  checkSettledStart(v);
}

TEST_CASE("mobius starts from Monteiro's array with the twisted seam at the edge",
          "[golden][variants]") {
  const VariantSpec v = test::loadVariant("mobius");
  // Castling is kept, as Monteiro keeps it: this board's files are not glued, so the
  // rights are the ordinary ones and the start FEN carries them.
  REQUIRE(startFen(v) == std::string(kMonteiroTwisted) + " w KQkq - 0 1");
  checkSettledStart(v);
}

TEST_CASE("klein starts from the same array: the full army replaces the small one",
          "[golden][variants]") {
  const VariantSpec v = test::loadVariant("klein");
  REQUIRE(startFen(v) == std::string(kMonteiroTwisted) + " w - - 0 1");
  checkSettledStart(v);
  // Sixteen pawns and eight pieces a side.
  const Position p = Position::startPosition(v);
  int white = 0;
  for (CellId c = 0; c < p.cellCount(); ++c) {
    if (!p.at(c).empty() && p.at(c).colorOf() == Color::White) ++white;
  }
  CHECK(white == 24);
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
