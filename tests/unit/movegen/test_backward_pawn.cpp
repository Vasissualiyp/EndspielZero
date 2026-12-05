// SPDX-License-Identifier: GPL-3.0-or-later
//
// The backward pawn (PieceTypeDef::backward) and Alberto Monteiro's 8x14 boards (M26.7a):
// the piece whose forward is its colour's backward, on the torus, Möbius and Klein boards
// that glue the ranks. Every position here is also run against the oracle.

#include <algorithm>
#include <set>

#include <catch2/catch_test_macros.hpp>

#include "game/game.hpp"
#include "io/fen.hpp"
#include "io/notation.hpp"
#include "movegen/movegen.hpp"
#include "oracle/oracle.hpp"
#include "support/geometry_helpers.hpp"
#include "support/variants.hpp"

namespace cb {
namespace {

CellId at(const VariantSpec& v, int file, int rank) {
  return v.dims.toCell(Coord::of({file, rank}));
}

Position fen(const VariantSpec& v, std::string_view text) {
  auto p = fromFen(v, text);
  if (!p.has_value()) FAIL(p.error().format());
  return std::move(*p);
}

std::set<CellId> targets(const VariantSpec& v, Position& p, CellId from) {
  const MoveGen gen(v);
  MoveList legal(v.moveUpperBound());
  gen.generateLegal(p, legal);
  std::set<CellId> out;
  for (const Move& m : legal) {
    if (m.from == from) out.insert(m.to);
  }
  return out;
}

// A board of 14 ranks, listed from rank 14 down. Only the pieces a test names are
// present.
std::string board14(std::initializer_list<std::pair<int, std::string>> rows) {
  std::string out;
  for (int rank = 14; rank >= 1; --rank) {
    std::string row = "8";
    for (const auto& [r, text] : rows) {
      if (r == rank) row = text;
    }
    out += row;
    if (rank > 1) out += '/';
  }
  return out;
}

constexpr const char* kMonteiro =
    "8/8/wwwwwwww/rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR/WWWWWWWW/8/8";
constexpr const char* kMonteiroTwisted =
    "8/8/wwwwwwww/rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR/WWWWWWWW/8/8";

}  // namespace

TEST_CASE("the backward pawn is its own piece with its own symbol", "[unit][movegen]") {
  for (const char* name : {"torus", "atomic_torus", "mobius", "klein"}) {
    CAPTURE(name);
    const VariantSpec v = test::loadVariant(name);
    REQUIRE(v.dims.extent(0) == 8);
    REQUIRE(v.dims.extent(1) == 14);
    const PieceTypeId back = v.findPiece("backward pawn");
    REQUIRE(back != kNoPiece);
    CHECK(v.pieces[back].symbol == 'W');
    CHECK(v.pieces[back].backward);
    CHECK(v.pieces[back].resetsDrawClock);
    CHECK_FALSE(v.pieces[v.findPiece("pawn")].backward);
  }
}

TEST_CASE("a backward pawn walks against its colour's direction", "[unit][movegen]") {
  const VariantSpec v = test::loadVariant("torus");
  // White's backward pawn on its start rank 3 (index 2): single and double step DOWN.
  Position p = fen(v, board14({{3, "W7"}, {5, "4K3"}, {12, "4k3"}}) + " w - - 0 1");
  CHECK(targets(v, p, at(v, 0, 2)) == std::set<CellId>{at(v, 0, 1), at(v, 0, 0)});
  // A normal White pawn on its start rank 5 walks up.
  Position q = fen(v, board14({{5, "P3K3"}, {12, "4k3"}}) + " w - - 0 1");
  CHECK(targets(v, q, at(v, 0, 4)) == std::set<CellId>{at(v, 0, 5), at(v, 0, 6)});
  // Black's backward pawn (lower-case w) walks UP; its normal pawn down.
  Position b = fen(v, board14({{12, "w7"}, {4, "4K3"}, {8, "4k3"}}) + " b - - 0 1");
  CHECK(targets(v, b, at(v, 0, 11)) == std::set<CellId>{at(v, 0, 12), at(v, 0, 13)});
}

TEST_CASE("a backward pawn captures on its forward diagonals and only there",
          "[unit][movegen]") {
  const VariantSpec v = test::loadVariant("torus");
  // White W on b8 (1,7) with black knights on a7, c7 (behind it in its direction: ahead)
  // and a9, c9 (behind it): it takes down-left and down-right only.
  Position p =
      fen(v, board14({{9, "n1n5"}, {8, "1W6"}, {7, "n1n5"}, {1, "4K3"}, {13, "4k3"}}) +
                 " w - - 0 1");
  const auto t = targets(v, p, at(v, 1, 7));
  CHECK(t.count(at(v, 0, 6)) == 1);
  CHECK(t.count(at(v, 2, 6)) == 1);
  CHECK(t.count(at(v, 0, 8)) == 0);
  CHECK(t.count(at(v, 2, 8)) == 0);
}

TEST_CASE("en passant works for both pawn directions", "[unit][movegen]") {
  const VariantSpec v = test::loadVariant("torus");
  // Black's backward pawn on a12 (0,11) double-steps UP to a14 (0,13), passing a13.
  // White's backward pawn on b14 (1,13) takes it en passant, landing on a13 (0,12).
  Game g(v);
  Position start =
      fen(v, board14({{14, "1W6"}, {12, "w7"}, {4, "4K3"}, {2, "4k3"}}) + " b - - 0 1");
  g.setStartPosition(start);
  const auto m = g.legalMoves();
  const auto dbl = std::find_if(m.begin(), m.end(), [&](const Move& x) {
    return x.from == at(v, 0, 11) && x.to == at(v, 0, 13);
  });
  REQUIRE(dbl != m.end());
  g.play(*dbl);
  bool ep = false;
  for (const Move& x : g.legalMoves()) {
    if (x.from == at(v, 1, 13) && x.to == at(v, 0, 12) && x.captureCell == at(v, 0, 13)) {
      ep = true;
    }
  }
  CHECK(ep);

  // And Black's backward pawn takes White's backward pawn that double-stepped DOWN past
  // it: White's W on c3 (2,2) steps to c1 (2,0); Black's w on b1 (1,0) walks UP, so it
  // lands on c2 (2,1) taking c1. (A pawn walking the same way as the stepper cannot: the
  // passed cell is behind it.)
  Game h(v);
  h.setStartPosition(
      fen(v, board14({{3, "2W5"}, {1, "1w6"}, {5, "4K3"}, {12, "4k3"}}) + " w - - 0 1"));
  const auto m2 = h.legalMoves();
  const auto d2 = std::find_if(m2.begin(), m2.end(), [&](const Move& x) {
    return x.from == at(v, 2, 2) && x.to == at(v, 2, 0);
  });
  REQUIRE(d2 != m2.end());
  h.play(*d2);
  bool ep2 = false;
  for (const Move& x : h.legalMoves()) {
    if (x.from == at(v, 1, 0) && x.to == at(v, 2, 1) && x.captureCell == at(v, 2, 0)) {
      ep2 = true;
    }
  }
  CHECK(ep2);
}

TEST_CASE(
    "the backward pawn never turns round on a board whose twist keeps the rank direction",
    "[unit][movegen]") {
  // Möbius and Klein glue the ranks with a flip of the FILE. The pawns' orientation axis
  // is the rank, which the twist leaves alone, so nothing reorients: a pawn and a
  // backward pawn keep their direction across the seam and the piece type is unchanged.
  for (const char* name : {"mobius", "klein"}) {
    CAPTURE(name);
    const VariantSpec v = test::loadVariant(name);
    const MoveGen gen(v);
    // A backward pawn on its start row (our rank 3) steps down, twice from there ...
    Position p = fen(v, kMonteiroTwisted + std::string(" w - - 0 1"));
    CHECK(targets(v, p, at(v, 0, 2)) == std::set<CellId>{at(v, 0, 1), at(v, 0, 0)});
    // ... and through the seam: a W on a1 (moved) steps down onto h14, the file mirrored;
    // a normal pawn on a14 steps up onto h1.
    Position w = fen(v, board14({{1, "W7"}, {5, "4K3"}, {9, "4k3"}}) + " w - - 0 1");
    CHECK(targets(v, w, at(v, 0, 0)) == std::set<CellId>{at(v, 7, 13)});
    Position q = fen(v, board14({{14, "P7"}, {5, "4K3"}, {9, "4k3"}}) + " w - - 0 1");
    CHECK(targets(v, q, at(v, 0, 13)) == std::set<CellId>{at(v, 7, 0)});
    MoveList all(v.moveUpperBound());
    gen.generatePseudoLegal(q, all);
    for (const Move& m : all) CHECK_FALSE(has(m.flags, MoveFlag::Reorient));
  }
}

TEST_CASE("the Möbius seam joins his a11 to his h12", "[unit][movegen]") {
  // Our rank 14 is his 11 and our rank 1 his 12: a rook on a14 (file 0) going up arrives
  // on h1 (file 7, the file mirrored), and one on b14 on g1.
  const VariantSpec v = test::loadVariant("mobius");
  Position p = fen(v, board14({{14, "R7"}, {7, "4K3"}, {8, "4k3"}}) + " w - - 0 1");
  MoveList moves(v.moveUpperBound());
  MoveGen(v).generatePseudoLegal(p, moves);
  std::set<CellId> to;
  for (const Move& m : moves) {
    if (m.from == at(v, 0, 13)) to.insert(m.to);
  }
  CHECK(to.count(at(v, 7, 0)) == 1);
  CHECK(to.count(at(v, 7, 1)) == 1);
  CHECK(to.count(at(v, 7, 12)) == 1);  // and on up the h-file to h13
  Position q = fen(v, board14({{14, "1R6"}, {7, "4K3"}, {8, "4k3"}}) + " w - - 0 1");
  MoveList moves2(v.moveUpperBound());
  MoveGen(v).generatePseudoLegal(q, moves2);
  bool g1 = false;
  for (const Move& m : moves2) g1 |= m.from == at(v, 1, 13) && m.to == at(v, 6, 0);
  CHECK(g1);
  // The files are NOT glued on the Möbius board (they are on the Klein bottle): a rook on
  // a7 boxed in on the right by its own pawn can go left only where the files wrap.
  // (Going up the Möbius file reaches every h-file cell through the twist, so check the
  // wall itself.)
  const VariantSpec klein = test::loadVariant("klein");
  const std::string boxed = board14({{7, "RP6"}, {5, "4K3"}, {9, "4k3"}}) + " w - - 0 1";
  Position k = fen(klein, boxed);
  CHECK(targets(klein, k, at(klein, 0, 6)).count(at(klein, 7, 6)) == 1);
  Walker off = v.geom.start(at(v, 0, 6), test::dir(v.dims, {-1, 0}));
  CHECK_FALSE(v.geom.step(off));  // the Möbius board's files are walls
}

TEST_CASE("Monteiro's start: no non-pawn is attacked and none can be captured",
          "[unit][movegen]") {
  for (const char* name : {"torus", "atomic_torus", "mobius", "klein"}) {
    CAPTURE(name);
    const VariantSpec v = test::loadVariant(name);
    const Position start = Position::startPosition(v);
    const MoveGen gen(v);
    for (CellId c = 0; c < start.cellCount(); ++c) {
      const Piece pc = start.at(c);
      if (pc.empty()) continue;
      const std::string& pn = v.pieces[pc.type].name;
      if (pn == "pawn" || pn == "backward pawn") continue;
      CAPTURE(pn, c);
      CHECK_FALSE(gen.isAttacked(start, c, opponent(pc.colorOf())));
    }
    for (Color side : {Color::White, Color::Black}) {
      Position q = start;
      q.setSideToMove(side);
      MoveList legal(v.moveUpperBound());
      gen.generateLegal(q, legal);
      CHECK(legal.size() > 0);
      for (const Move& m : legal) {
        if (m.captureCell == kInvalidCell) continue;
        CAPTURE(moveText(v, m));
        FAIL("a capture is legal at the start");
      }
    }
  }
}

TEST_CASE("the 8x14 boards agree with the oracle", "[unit][movegen]") {
  for (const char* name : {"torus", "mobius", "klein"}) {
    CAPTURE(name);
    const VariantSpec v = test::loadVariant(name);
    const MoveGen gen(v);
    const std::string startFen =
        std::string(name) == "torus" ? kMonteiro : kMonteiroTwisted;
    for (const std::string& text :
         {startFen + " w - - 0 1", startFen + " b - - 0 1",
          // a loose middlegame full of both pawn kinds in contact
          board14({{12, "1p2k3"},
                   {11, "W1w5"},
                   {10, "p1P5"},
                   {9, "1W3w2"},
                   {4, "4K3"},
                   {3, "2w2P2"}}) +
              " w - - 0 1",
          board14({{14, "W1w1k3"}, {13, "1P1p4"}, {1, "4K3"}, {2, "p1W5"}}) +
              " b - - 0 1"}) {
      CAPTURE(text);
      Position p = fen(v, text);
      Position q = fen(v, text);
      CHECK(gen.perft(p, 2) == oracle::perft(q, 2));
    }
  }
}

TEST_CASE("the backward pawn is spared by the atomic blast, like the pawn",
          "[unit][movegen]") {
  const VariantSpec v = test::loadVariant("atomic_torus");
  // White rook takes a black knight on d6 (3,5); a black backward pawn on c6 (2,5) and a
  // black pawn on e6 (4,5) beside it must survive, a bishop on d7 must not.
  Game g(v);
  g.setStartPosition(fen(
      v, board14({{6, "2wnp3"}, {7, "3b4"}, {1, "3RK3"}, {13, "4k3"}}) + " w - - 0 1"));
  const auto m = g.legalMoves();
  const auto cap = std::find_if(m.begin(), m.end(), [&](const Move& x) {
    return x.from == at(v, 3, 0) && x.to == at(v, 3, 5);
  });
  REQUIRE(cap != m.end());
  g.play(*cap);
  const Position& p = g.position();
  CHECK_FALSE(p.at(at(v, 2, 5)).empty());
  CHECK_FALSE(p.at(at(v, 4, 5)).empty());
  CHECK(p.at(at(v, 3, 6)).empty());
}

TEST_CASE("cells on a 14-rank board have algebraic names and round-trip through FEN",
          "[unit][movegen]") {
  const VariantSpec v = test::loadVariant("torus");
  CHECK(cellName(v.dims, at(v, 0, 13)) == "a14");
  CHECK(cellName(v.dims, at(v, 7, 9)) == "h10");
  CHECK(cellName(v.dims, at(v, 4, 0)) == "e1");
  CHECK(parseCell(v.dims, "a14").value() == at(v, 0, 13));
  CHECK(parseCell(v.dims, "h10").value() == at(v, 7, 9));
  CHECK_FALSE(parseCell(v.dims, "a15").has_value());
  CHECK_FALSE(parseCell(v.dims, "a0").has_value());
  CHECK_FALSE(parseCell(v.dims, "a01").has_value());
  CHECK_FALSE(parseCell(v.dims, "a1x").has_value());
  CHECK(moveText(v, Move{.from = at(v, 0, 13), .to = at(v, 0, 11)}) == "a14a12");

  // A mid-game FEN lists unmoved pieces by cell name: with "(0,1),(1,1)" the commas would
  // split the list, so the names must be the algebraic ones.
  Game g(v);
  const auto legal = g.legalMoves();
  const auto m = std::find_if(legal.begin(), legal.end(), [&](const Move& x) {
    return x.from == at(v, 0, 2) && x.to == at(v, 0, 1);
  });
  REQUIRE(m != legal.end());
  REQUIRE(g.play(*m).has_value());
  const std::string text = toFen(g.position());
  const Position back = fen(v, text);
  CHECK(toFen(back) == text);
  CHECK(back.hash() == g.position().hash());
}

}  // namespace cb

namespace cb {
namespace {

/// The torus start is symmetric (M26.7c): each army has the same empty ranks behind it,
/// so turning the board half-way round the ring and swapping colours gives the other
/// army. Moving "down" is what a White backward pawn and a Black pawn have in common, so
/// those two stand in each other's place.
TEST_CASE("the torus start is symmetric under a half turn and a colour swap",
          "[unit][movegen]") {
  for (const char* name : {"torus", "atomic_torus"}) {
    CAPTURE(name);
    const VariantSpec v = test::loadVariant(name);
    const Position p = Position::startPosition(v);
    const PieceTypeId pawn = v.findPiece("pawn");
    const PieceTypeId back = v.findPiece("backward pawn");
    for (int file = 0; file < 8; ++file) {
      for (int rank = 0; rank < 14; ++rank) {
        const Piece a = p.at(at(v, file, rank));
        const Piece b = p.at(at(v, file, (rank + 7) % 14));
        CAPTURE(file, rank);
        REQUIRE(a.empty() == b.empty());
        if (a.empty()) continue;
        CHECK(a.colorOf() != b.colorOf());
        PieceTypeId expect = a.type;
        if (a.type == pawn) expect = back;
        if (a.type == back) expect = pawn;
        CHECK(b.type == expect);
      }
    }
  }
}

TEST_CASE("every torus pawn has its double step on move one, for both sides",
          "[unit][movegen]") {
  for (const char* name : {"torus", "atomic_torus"}) {
    CAPTURE(name);
    const VariantSpec v = test::loadVariant(name);
    const PieceTypeId pawn = v.findPiece("pawn");
    const PieceTypeId back = v.findPiece("backward pawn");
    for (Color side : {Color::White, Color::Black}) {
      Position p = Position::startPosition(v);
      p.setSideToMove(side);
      const MoveGen gen(v);
      MoveList legal(v.moveUpperBound());
      gen.generateLegal(p, legal);
      int doubles[2] = {0, 0};  // forward pawns, backward pawns
      for (const Move& m : legal) {
        const Piece pc = p.at(m.from);
        if (pc.type != pawn && pc.type != back) continue;
        const Coord from = v.dims.toCoord(m.from);
        const Coord to = v.dims.toCoord(m.to);
        const int d = ((to[1] - from[1]) % 14 + 14) % 14;
        if (from[0] == to[0] && (d == 2 || d == 12)) ++doubles[pc.type == back ? 1 : 0];
      }
      CHECK(doubles[0] == 8);
      CHECK(doubles[1] == 8);
    }
  }
}

}  // namespace
}  // namespace cb
