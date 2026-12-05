// SPDX-License-Identifier: GPL-3.0-or-later
// The pure part of the tutor (M30 section 2): goals, the validator, press predicates.
#include "app/tutorial.hpp"

#include <algorithm>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "app/session.hpp"
#include "app/settings.hpp"
#include "game/game.hpp"
#include "io/fen.hpp"
#include "io/notation.hpp"
#include "io/tutorial_doc.hpp"
#include "support/variants.hpp"

using namespace cb;
using namespace cb::app;

namespace {

io::TutorialLevelDoc shipped(const char* id) {
  const auto all = io::loadTutorialLevels(test::repoRoot() / "assets/tutorial/levels");
  for (const auto& l : all)
    if (l.doc && l.doc->id == id) return *l.doc;
  FAIL("lesson not found: " << id);
  return {};
}

io::TutorialStep step(io::TutorGoal g) {
  io::TutorialStep s;
  s.text = "x.";
  s.goal = g;
  return s;
}

io::TutorialLevelDoc lesson(const std::string& variant, const std::string& start,
                            io::TutorialStep s) {
  io::TutorialLevelDoc d;
  d.id = "t";
  d.title = "t";
  d.idea = "t.";
  d.variant = variant;
  d.start = start;
  d.solved = "s.";
  d.targetSeconds = 30;
  d.steps.push_back(std::move(s));
  return d;
}

Game gameFrom(const VariantSpec& v, const std::string& fen) {
  Game g(v);
  auto p = fromFen(v, fen);
  REQUIRE(p.has_value());
  g.setStartPosition(std::move(*p));
  return g;
}

std::vector<std::string> texts(const VariantSpec& v, const std::vector<Move>& ms) {
  std::vector<std::string> out;
  for (const Move& m : ms) out.push_back(moveText(v, m));
  return out;
}

Move find(const Game& g, const std::string& text) {
  for (const Move& m : g.legalMoves())
    if (moveText(g.variant(), m) == text) return m;
  FAIL("not legal: " << text);
  return {};
}

/// Play `text` and evaluate the goal on it, the way the tutor does.
bool plays(Game& g, const std::string& text, const io::TutorialStep& s) {
  const Position before = g.position();
  const Move m = find(g, text);
  REQUIRE(g.play(m).has_value());
  return goalSatisfied(g.variant(), before, m, g, s);
}

}  // namespace

TEST_CASE("lessons 1 and 2 validate and their goal moves are the engine's",
          "[unit][app][tutorial]") {
  const auto standard = test::loadVariant("standard");
  const auto one = shipped("pick-up");
  const auto two = shipped("mate");
  CHECK(validateLevel(one, standard).has_value());
  CHECK(validateLevel(two, standard).has_value());
  const Game g1 = gameFrom(standard, one.start);
  CHECK(texts(standard, goalMoves(g1, one.steps.back())) ==
        std::vector<std::string>{"d1d4"});
  const Game g2 = gameFrom(standard, two.start);
  CHECK(texts(standard, goalMoves(g2, two.steps.back())) ==
        std::vector<std::string>{"a1a8"});
}

TEST_CASE("goalSatisfied decides each goal kind", "[unit][app][tutorial]") {
  const auto standard = test::loadVariant("standard");
  SECTION("move") {
    auto s = step(io::TutorGoal::Move);
    s.moves = {"d1d4"};
    Game g = gameFrom(standard, "4k3/8/8/8/3n4/8/8/3RK3 w - - 0 1");
    CHECK(plays(g, "d1d4", s));
    Game h = gameFrom(standard, "4k3/8/8/8/3n4/8/8/3RK3 w - - 0 1");
    CHECK_FALSE(plays(h, "d1d3", s));
  }
  SECTION("reach and the piece filter") {
    auto s = step(io::TutorGoal::Reach);
    s.cell = "d4";
    Game g = gameFrom(standard, "4k3/8/8/8/3n4/8/8/3RK3 w - - 0 1");
    CHECK(plays(g, "d1d4", s));
    s.piece = "knight";
    Game h = gameFrom(standard, "4k3/8/8/8/3n4/8/8/3RK3 w - - 0 1");
    CHECK_FALSE(plays(h, "d1d4", s));
  }
  SECTION("capture uses the captured cell, not the landing cell (en passant)") {
    const std::string fen = "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1";
    auto s = step(io::TutorGoal::Capture);
    s.cell = "d5";
    Game g = gameFrom(standard, fen);
    CHECK(plays(g, "e5d6", s));
    s.piece = "rook";
    Game h = gameFrom(standard, fen);
    CHECK_FALSE(plays(h, "e5d6", s));
    auto r = step(io::TutorGoal::Capture);
    r.cell = "d6";  // the landing cell holds nothing
    Game k = gameFrom(standard, fen);
    CHECK_FALSE(plays(k, "e5d6", r));
  }
  SECTION("mate is false for a check that is not mate") {
    const std::string fen = "6k1/5ppp/8/8/8/8/8/R5K1 w - - 0 1";
    const auto s = step(io::TutorGoal::Mate);
    Game g = gameFrom(standard, fen);
    CHECK(plays(g, "a1a8", s));
    Game h = gameFrom(standard, "4k3/8/8/8/8/8/8/R3K3 w - - 0 1");
    CHECK_FALSE(plays(h, "a1a8", s));  // check, but the king walks away
    Game i = gameFrom(standard, fen);
    CHECK_FALSE(plays(i, "a1a2", s));
  }
  SECTION("timetravel on the lesson 11 line") {
    const auto v = test::loadVariant("5d");
    const auto s = step(io::TutorGoal::TimeTravel);
    Game g(v);
    for (const char* m : {"(6,0,0,2)-(5,2,0,2)", "(6,7,1,2)-(5,5,1,2)"}) {
      REQUIRE(g.play(find(g, m)).has_value());
    }
    CHECK(plays(g, "(5,2,2,2)-(3,2,0,2)", s));
    Game h(v);
    CHECK_FALSE(plays(h, "(6,0,0,2)-(5,2,0,2)", s));
  }
}

TEST_CASE("validateLevel refuses what the engine cannot play", "[unit][app][tutorial]") {
  const auto standard = test::loadVariant("standard");
  const auto cylinder = test::loadVariant("cylinder");
  auto capture = step(io::TutorGoal::Capture);
  capture.cell = "d4";
  const std::string good = "4k3/8/8/8/3n4/8/8/3RK3 w - - 0 1";
  REQUIRE(validateLevel(lesson("standard", good, capture), standard).has_value());
  const auto refused = [&](const io::TutorialLevelDoc& d, const VariantSpec& v,
                           const std::string& word) {
    auto r = validateLevel(d, v);
    REQUIRE_FALSE(r.has_value());
    CAPTURE(r.error().message);
    CHECK(r.error().message.find(word) != std::string::npos);
  };
  SECTION("a king missing") {
    refused(lesson("standard", "8/8/8/8/3n4/8/8/3RK3 w - - 0 1", capture), standard,
            "king");
  }
  SECTION("the side not to move is in check") {
    refused(lesson("standard", "4k3/8/8/8/8/8/4R3/4K3 w - - 0 1", capture), standard,
            "check");
  }
  SECTION("a seam on an unglued axis") {
    auto s = capture;
    s.seam = "file";
    refused(lesson("standard", good, s), standard, "seam");
    CHECK(validateLevel(lesson("cylinder", good, s), cylinder).has_value());
  }
  SECTION("an illegal prelude move") {
    auto d = lesson("standard", "variant", capture);
    d.prelude = {"e2e5"};
    refused(d, standard, "prelude");
  }
  SECTION("a cell that does not parse") {
    auto s = capture;
    s.cell = "z99";
    refused(lesson("standard", good, s), standard, "cell");
  }
  SECTION("a move step nobody can satisfy") {
    auto s = step(io::TutorGoal::Move);
    s.moves = {"d1d4"};
    CHECK(validateLevel(lesson("standard", good, s), standard).has_value());
    s.moves = {"d1d9"};
    refused(lesson("standard", good, s), standard, "moves");
    s.moves = {"d1d3"};  // legal but not a capture of anything: still a goal move
    CHECK(validateLevel(lesson("standard", good, s), standard).has_value());
  }
  SECTION("a goal nothing satisfies") {
    auto s = step(io::TutorGoal::Capture);
    s.cell = "a8";
    refused(lesson("standard", good, s), standard, "goal");
  }
  SECTION("timetravel only on a temporal variant") {
    refused(lesson("standard", good, step(io::TutorGoal::TimeTravel)), standard,
            "timetravel");
  }
  SECTION("INITIAL follows AXES") {
    auto s = step(io::TutorGoal::Press);
    s.control = "INITIAL";
    refused(lesson("standard", good, s), standard, "INITIAL");
  }
  SECTION("an unknown glossary term") {
    auto d = lesson("standard", good, capture);
    d.terms = {"flibbertigibbet"};
    refused(d, standard, "term");
    d.terms = {"torus"};
    CHECK(validateLevel(d, standard).has_value());
  }
  SECTION("a variant that is not the lesson's") {
    refused(lesson("cylinder", good, capture), standard, "variant");
  }
}

TEST_CASE("press predicates read the state the UI writes", "[unit][app][tutorial]") {
  auto made = Session::create(test::loadVariant("cube5"));
  REQUIRE(made.has_value());
  Session& s = **made;
  Settings st;
  CHECK_FALSE(pressSatisfied("ADJ", s, st));
  st.showAdjacent = true;
  CHECK(pressSatisfied("ADJ", s, st));
  CHECK_FALSE(pressSatisfied("SHAPE", s, st));
  st.geometryView = true;
  CHECK(pressSatisfied("SHAPE", s, st));
  CHECK_FALSE(pressSatisfied("CAMERA", s, st));
  st.cameraMode = "route";
  CHECK(pressSatisfied("CAMERA", s, st));
  CHECK(pressSatisfied("INITIAL", s, st));
  CHECK_FALSE(pressSatisfied("AXES", s, st));
  CHECK(pressSatisfied("2D", s, st) == s.flatView());
  CHECK(pressSatisfied("3D", s, st) == !s.flatView());
  CHECK_FALSE(pressSatisfied("FLY", s, st));
  Action axes;
  axes.kind = ActionKind::SetScreenAxes;
  axes.text = "file,level";
  REQUIRE(s.apply(axes).has_value());
  CHECK(pressSatisfied("AXES", s, st));
  CHECK_FALSE(pressSatisfied("INITIAL", s, st));
}
