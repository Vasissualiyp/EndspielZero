// SPDX-License-Identifier: GPL-3.0-or-later
// The tutor's runtime (M30 section 2.4, M31.2): a real Shell, the player's own path
// (clicks), no window. Lessons are the shipped files under assets/tutorial/levels.
#include <algorithm>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "app/debug_console.hpp"
#include "app/shell.hpp"
#include "app/tutorial.hpp"
#include "io/notation.hpp"
#include "io/tutorial_doc.hpp"
#include "support/variants.hpp"

using namespace cb;
using namespace cb::app;

namespace {

std::unique_ptr<Shell> makeShell(const std::filesystem::path& settings = {}) {
  auto shell = Shell::create({"standard", "cylinder", "5d"}, settings);
  shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
    auto v = loadVariantFile(test::variantPath(name));
    if (!v.has_value()) return fail(v.error().code, v.error().message);
    return std::move(*v);
  });
  shell->tutorial().setLevels(
      io::loadTutorialLevels(test::repoRoot() / "assets/tutorial/levels"));
  shell->dismissWelcome();
  return shell;
}

std::filesystem::path tempSettings(const char* name) {
  const auto dir = std::filesystem::temp_directory_path() / "endspielzero-tests";
  std::filesystem::create_directories(dir);
  const auto path = dir / name;
  std::filesystem::remove(path);
  return path;
}

void click(Shell& sh, const char* cell) {
  Session& s = *sh.session();
  Action a;
  a.kind = ActionKind::ClickCell;
  a.cell = *parseCell(s.variant().dims, cell);
  REQUIRE(s.apply(a).has_value());
}
void play(Shell& sh, const char* from, const char* to) {
  click(sh, from);
  click(sh, to);
  while (sh.session()->advanceAnimation(1.0f)) {
  }
  sh.advanceTutorial(0.016f);
}
void act(Shell& sh, ActionKind k) {
  Action a;
  a.kind = k;
  REQUIRE(sh.session()->apply(a).has_value());
  sh.advanceTutorial(0.016f);
}
CellId cellOf(Shell& sh, const char* name) {
  return *parseCell(sh.session()->variant().dims, name);
}
bool has(const std::string& s, const char* t) {
  return s.find(t) != std::string::npos;
}

}  // namespace

TEST_CASE("lesson 1 is solved by the player's own clicks and the progress is kept",
          "[app][tutorial]") {
  const auto path = tempSettings("tutor-solved.conf");
  auto shell = makeShell(path);
  REQUIRE(shell->tutorial().levels().size() >= 2);
  REQUIRE(shell->startLevel(0).has_value());
  CHECK(shell->screen() == Screen::Game);
  CHECK(shell->tutorialActive());
  CHECK(shell->tutorial().phase() == TutorPhase::Playing);
  CHECK(shell->tutorial().step() == 0);
  play(*shell, "d1", "d4");
  CHECK(shell->tutorial().phase() == TutorPhase::Solved);
  CHECK(shell->session()->boardLocked());
  CHECK(has(shell->settings().tutorialDone, "pick-up"));
  CHECK(Settings::load(path).tutorialDone == shell->settings().tutorialDone);
  CHECK(Settings::load(path).tutorialLast == "pick-up");
}

TEST_CASE("lesson 2 is solved by the mate, and the result panel stays out of it",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-mate.conf"));
  REQUIRE(shell->startLevel(1).has_value());
  CHECK(shell->tutorialSuppressesResult());
  play(*shell, "a1", "a8");
  CHECK(shell->tutorial().phase() == TutorPhase::Solved);
  CHECK(has(shell->settings().tutorialDone, "mate"));
  CHECK(shell->tutorialSuppressesResult());
  shell->leaveTutorial();
  CHECK_FALSE(shell->tutorialSuppressesResult());
}

TEST_CASE("a wrong move locks the board, UNDO recovers and raises the hint rung",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-wrong.conf"));
  REQUIRE(shell->startLevel(0).has_value());
  play(*shell, "d1", "d3");
  CHECK(shell->tutorial().phase() == TutorPhase::Wrong);
  CHECK(shell->session()->boardLocked());
  // The locked board refuses a click.
  const auto ply = shell->session()->game().plyCount();
  click(*shell, "e1");
  CHECK(shell->session()->game().plyCount() == ply);
  act(*shell, ActionKind::Undo);
  CHECK(shell->tutorial().phase() == TutorPhase::Playing);
  CHECK(shell->tutorial().failures() == 1);
  CHECK(shell->tutorial().rung() == 2);
  CHECK_FALSE(shell->session()->boardLocked());
  // A second wrong move, left alone, is undone by the tutor itself.
  play(*shell, "d1", "d3");
  CHECK(shell->tutorial().phase() == TutorPhase::Wrong);
  shell->advanceTutorial(3.9f);
  CHECK(shell->tutorial().phase() == TutorPhase::Wrong);
  shell->advanceTutorial(0.3f);
  CHECK(shell->tutorial().phase() == TutorPhase::Playing);
  CHECK(shell->tutorial().failures() == 2);
  CHECK(shell->tutorial().rung() == 3);
  // Rung 3: the rook is picked up and only the goal cell is lit.
  Session& s = *shell->session();
  CHECK(s.selected() == cellOf(*shell, "d1"));
  const auto lit = s.snapshot().highlighted();
  REQUIRE(lit.size() == 1);
  CHECK(lit[0] == cellOf(*shell, "d4"));
  // An unlit cell deselects rather than moves.
  const auto before = s.game().plyCount();
  click(*shell, "d2");
  CHECK(s.game().plyCount() == before);
  CHECK(s.selected() == kInvalidCell);
  // ...and the goal still works.
  play(*shell, "d1", "d4");
  CHECK(shell->tutorial().phase() == TutorPhase::Solved);
}

TEST_CASE("restart returns to the lesson's own position with the ladder at rest",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-restart.conf"));
  REQUIRE(shell->startLevel(0).has_value());
  const std::string fen = "4k3/8/8/8/3n4/8/8/3RK3 w - - 0 1";
  play(*shell, "d1", "d3");
  act(*shell, ActionKind::Undo);
  REQUIRE(shell->tutorial().rung() == 2);
  play(*shell, "d1", "d2");
  shell->restartLevel();
  CHECK(shell->tutorial().phase() == TutorPhase::Playing);
  CHECK(shell->tutorial().rung() == 0);
  CHECK(shell->tutorial().failures() == 0);
  CHECK(shell->session()->game().plyCount() == 0);
  CHECK(shell->session()->game().position().at(cellOf(*shell, "d1")).type !=
        shell->session()->game().position().at(cellOf(*shell, "d2")).type);
  // The game's own Reset also lands on the lesson, not on the opening array.
  play(*shell, "d1", "d3");
  act(*shell, ActionKind::Reset);
  CHECK(shell->session()->game().position().at(cellOf(*shell, "d1")).empty() == false);
  (void)fen;
}

TEST_CASE("hints rise on their clock and on request", "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-hints.conf"));
  REQUIRE(shell->startLevel(0).has_value());
  Tutorial& t = shell->tutorial();
  CHECK(t.rung() == 0);
  shell->advanceTutorial(9.9f);
  CHECK(t.rung() == 0);
  shell->advanceTutorial(0.2f);
  CHECK(t.rung() == 1);
  shell->advanceTutorial(10.0f);
  CHECK(t.rung() == 2);
  shell->advanceTutorial(10.0f);
  CHECK(t.rung() == 3);
  CHECK(shell->session()->selected() == cellOf(*shell, "d1"));
  shell->restartLevel();
  CHECK(t.rung() == 0);
  CHECK(shell->session()->selected() == kInvalidCell);
  t.requestHint(*shell->session());
  CHECK(t.rung() == 1);
  t.requestHint(*shell->session());
  t.requestHint(*shell->session());
  t.requestHint(*shell->session());
  CHECK(t.rung() == 3);
}

TEST_CASE("a lesson leaves the player's settings as it found them", "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-restore.conf"));
  Settings& st = shell->settings();
  st.showAdjacent = true;
  st.cameraMode = "route";
  st.geometryGhost = 0.5f;
  st.vsComputer = true;
  st.computerLevel = 4;
  REQUIRE(shell->startLevel(0).has_value());
  st.geometryView = true;
  st.shapePieceCylinders = true;
  st.vsComputer = false;
  shell->leaveTutorial();
  CHECK(shell->screen() == Screen::Welcome);
  CHECK_FALSE(shell->tutorialActive());
  CHECK(st.showAdjacent);
  CHECK(st.cameraMode == "route");
  CHECK(st.geometryGhost == 0.5f);
  CHECK(st.vsComputer);
  CHECK(st.computerLevel == 4);
  CHECK_FALSE(st.geometryView);
  CHECK_FALSE(st.shapePieceCylinders);
}

TEST_CASE("skip records skipped, not done, and moves on", "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-skip.conf"));
  REQUIRE(shell->startLevel(0).has_value());
  shell->skipLevel();
  CHECK(has(shell->settings().tutorialSkipped, "pick-up"));
  CHECK_FALSE(has(shell->settings().tutorialDone, "pick-up"));
  REQUIRE(shell->tutorial().current().has_value());
  CHECK(*shell->tutorial().current() == 1);  // same variant: in place
  CHECK(shell->screen() == Screen::Game);
  CHECK(shell->session()->game().plyCount() == 0);
}

TEST_CASE("NEXT after the last lesson ends the course at the hub", "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-end.conf"));
  const std::size_t last = shell->tutorial().levels().size() - 1;
  REQUIRE(shell->startLevel(last).has_value());
  shell->nextLevel();
  CHECK(shell->screen() == Screen::Welcome);
  CHECK_FALSE(shell->tutorialActive());
}

TEST_CASE("a different variant goes through the card (a stow), the same stays in place",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-card.conf"));
  // Two test lessons on different variants.
  auto levels = shell->tutorial().levels();
  io::LoadedLevel third = levels[0];
  third.doc->id = "door";
  third.doc->variant = "cylinder";
  third.doc->start = "4k3/8/8/8/RP5n/8/8/4K3 w - - 0 1";
  third.doc->steps[0].cell = "h4";
  levels.push_back(third);
  shell->tutorial().setLevels(levels);
  REQUIRE(shell->startLevel(0).has_value());
  shell->nextLevel();  // lesson 2: standard, in place
  CHECK(shell->screen() == Screen::Game);
  CHECK(*shell->tutorial().current() == 1);
  shell->nextLevel();  // lesson 3: cylinder
  CHECK(shell->screen() == Screen::Welcome);
  REQUIRE(shell->cardLevel().has_value());
  CHECK(*shell->cardLevel() == 2);
  REQUIRE(shell->startLevel(*shell->cardLevel()).has_value());
  CHECK(shell->screen() == Screen::Game);
  CHECK(shell->currentVariant() == "cylinder");
  CHECK_FALSE(shell->cardLevel().has_value());
}

TEST_CASE("no dead end: from every phase a short way back to play exists",
          "[app][tutorial]") {
  const auto count =
      makeShell(tempSettings("tutor-count.conf"))->tutorial().levels().size();
  for (std::size_t i = 0; i < count; ++i) {
    for (const char* phase : {"playing", "wrong", "solved"}) {
      INFO("lesson " << i << " phase " << phase);
      auto shell = makeShell(tempSettings("tutor-dead.conf"));
      REQUIRE(shell->startLevel(i).has_value());
      Session& s = *shell->session();
      const auto& step = shell->tutorial().levels()[i].doc->steps.back();
      const auto moves = goalMoves(s.game(), step);
      REQUIRE_FALSE(moves.empty());
      const Move goal = moves.front();
      if (std::string(phase) == "wrong") {
        for (const Move& m : s.game().legalMoves()) {
          if (std::find_if(moves.begin(), moves.end(), [&](const Move& g) {
                return g.from == m.from && g.to == m.to;
              }) == moves.end()) {
            Action a;
            a.kind = ActionKind::ClickCell;
            a.cell = m.from;
            (void)s.apply(a);
            a.cell = m.to;
            (void)s.apply(a);
            break;
          }
        }
        while (s.advanceAnimation(1.0f)) {
        }
        shell->advanceTutorial(0.016f);
        REQUIRE(shell->tutorial().phase() == TutorPhase::Wrong);
      } else if (std::string(phase) == "solved") {
        Action a;
        a.kind = ActionKind::ClickCell;
        a.cell = goal.from;
        (void)s.apply(a);
        a.cell = goal.to;
        (void)s.apply(a);
        while (s.advanceAnimation(1.0f)) {
        }
        shell->advanceTutorial(0.016f);
        REQUIRE(shell->tutorial().phase() == TutorPhase::Solved);
      }
      // One of: wait 4 s (wrong), undo (wrong), next (solved), restart, leave: any one
      // action lands on Playing of a lesson or on the hub.
      if (std::string(phase) == "wrong") {
        shell->advanceTutorial(4.1f);
      } else if (std::string(phase) == "solved") {
        shell->nextLevel();
      } else {
        shell->restartLevel();
      }
      const bool playing = shell->screen() == Screen::Game && shell->tutorialActive() &&
                           shell->tutorial().phase() == TutorPhase::Playing;
      const bool atHub = shell->screen() == Screen::Welcome;
      CHECK((playing || atHub));
      // And RESTART (while a lesson runs) and LEAVE always work, whatever the phase.
      if (shell->tutorialActive()) {
        shell->restartLevel();
        CHECK(shell->tutorial().phase() == TutorPhase::Playing);
      }
      shell->leaveTutorial();
      CHECK(shell->screen() == Screen::Welcome);
    }
  }
}

TEST_CASE("a press step is satisfied by its predicate and a move during it is wrong",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-press.conf"));
  auto levels = shell->tutorial().levels();
  io::LoadedLevel lv = levels[1];
  io::TutorialStep press;
  press.text = "Press ADJ.";
  press.goal = io::TutorGoal::Press;
  press.control = "ADJ";
  lv.doc->steps.insert(lv.doc->steps.begin(), press);
  levels.push_back(lv);
  shell->tutorial().setLevels(levels);
  REQUIRE(shell->startLevel(levels.size() - 1).has_value());
  CHECK(shell->tutorial().step() == 0);
  shell->advanceTutorial(0.016f);
  CHECK(shell->tutorial().step() == 0);
  shell->settings().showAdjacent = true;
  shell->advanceTutorial(0.016f);
  CHECK(shell->tutorial().step() == 1);
  CHECK(shell->tutorial().phase() == TutorPhase::Playing);
}

TEST_CASE("the console drives the tutor", "[app][tutorial][debug]") {
  auto shell = makeShell(tempSettings("tutor-console.conf"));
  DebugConsole c;
  CHECK(has(c.run(*shell, "tutorial"), "off"));
  CHECK(has(c.run(*shell, "tutorial start pick-up"), "pick-up"));
  CHECK(has(c.run(*shell, "tutorial"), "playing"));
  CHECK(has(c.run(*shell, "tutorial wrong"), "wrong"));
  CHECK(shell->tutorial().phase() == TutorPhase::Wrong);
  CHECK(has(c.run(*shell, "tutorial off"), "off"));
  CHECK(has(c.run(*shell, "tutorial start 1"), "pick-up"));
  CHECK(has(c.run(*shell, "tutorial hint"), "rung 1"));
  CHECK(has(c.run(*shell, "tutorial solve"), "solved"));
  CHECK(shell->tutorial().phase() == TutorPhase::Solved);
  CHECK(has(c.run(*shell, "tutorial next"), "mate"));
  CHECK(has(c.run(*shell, "tutorial skip"), "skipped"));
  CHECK(has(c.run(*shell, "tutorial progress reset"), "reset"));
  CHECK(shell->settings().tutorialDone.empty());
  CHECK(shell->settings().tutorialSkipped.empty());
  CHECK(has(c.run(*shell, "tutorial nonsense"), "usage"));
  CHECK(has(DebugConsole::help(), "tutorial [start"));
}

TEST_CASE("the session's tutor focus and lock", "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-focus.conf"));
  REQUIRE(shell->startGame("standard").has_value());
  Session& s = *shell->session();
  CHECK_FALSE(s.boardLocked());
  s.setTutorLock(true);
  CHECK(s.boardLocked());
  s.setTutorLock(false);
  TutorFocus f;
  f.from = cellOf(*shell, "e2");
  f.targets = {cellOf(*shell, "e4")};
  s.setTutorFocus(f);
  CHECK(s.selected() == cellOf(*shell, "e2"));
  REQUIRE(s.snapshot().highlighted().size() == 1);
  CHECK(s.snapshot().highlighted()[0] == cellOf(*shell, "e4"));
  s.setTutorFocus(std::nullopt);
  CHECK(s.snapshot().highlighted().size() == 2);  // e3 and e4 again
}

TEST_CASE("the session can restart from the variant's own start", "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-variant.conf"));
  REQUIRE(shell->startGame("standard").has_value());
  Session& s = *shell->session();
  REQUIRE(s.startFrom("4k3/8/8/8/3n4/8/8/3RK3 w - - 0 1").has_value());
  s.restartFromVariantStart();
  CHECK(s.game().position().at(cellOf(*shell, "a2")).empty() == false);
  Action a;
  a.kind = ActionKind::Reset;
  REQUIRE(s.apply(a).has_value());
  CHECK(s.game().position().at(cellOf(*shell, "a2")).empty() == false);
}
