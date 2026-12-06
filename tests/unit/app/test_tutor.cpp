// SPDX-License-Identifier: GPL-3.0-or-later
// The tutor's runtime (M30 section 2.4, M31.2): a real Shell, the player's own path
// (clicks), no window. Lessons are the shipped files under assets/tutorial/levels.
#include <algorithm>
#include <chrono>
#include <string>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#include "app/debug_console.hpp"
#include "app/screen_transition.hpp"
#include "app/shell.hpp"
#include "app/tutorial.hpp"
#include "io/notation.hpp"
#include "io/tutorial_doc.hpp"
#include "support/variants.hpp"
#include "view/rig_deploy.hpp"

using namespace cb;
using namespace cb::app;

namespace {

std::unique_ptr<Shell> makeShell(const std::filesystem::path& settings = {}) {
  auto shell = Shell::create({"standard", "cylinder", "torus", "5d"}, settings);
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

void doPresses(Shell& sh) {
  // Satisfy each press step in order, the way the dock buttons would.
  while (sh.tutorial().phase() == TutorPhase::Playing) {
    const auto& steps = sh.tutorial().levels()[*sh.tutorial().current()].doc->steps;
    const auto& step = steps[sh.tutorial().step()];
    if (step.goal != io::TutorGoal::Press) return;
    const std::size_t at = sh.tutorial().step();
    if (step.control == "ADJ") sh.settings().showAdjacent = true;
    if (step.control == "SHAPE") sh.settings().geometryView = true;
    if (step.control == "CAMERA") sh.settings().cameraMode = "route";
    if (step.control == "AXES" || step.control == "INITIAL") {
      // The dock's AXES lays the boards out along another pair of axes; INITIAL undoes it.
      Action a;
      a.kind = ActionKind::SetScreenAxes;
      const DimSpec& d = sh.session()->variant().dims;
      a.text = step.control == "INITIAL" ? std::string("initial") : d.name(0) + "," + d.name(1);
      a.gridVertical = false;  // the dock's first AXES press (`ui.cpp`: s == 0)
      REQUIRE(sh.session()->apply(a).has_value());
    }
    sh.advanceTutorial(0.016f);
    REQUIRE(sh.tutorial().step() == at + 1);
  }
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
      doPresses(*shell);
      Session& s = *shell->session();
      const auto& step = shell->tutorial().levels()[i].doc->steps.back();
      if (step.goal == io::TutorGoal::Play) {
        // A game has no wrong move and no success card: restart and leave still work.
        shell->restartLevel();
        CHECK(shell->tutorial().phase() == TutorPhase::Playing);
        shell->leaveTutorial();
        CHECK(shell->screen() == Screen::Welcome);
        continue;
      }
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

// The course, table-driven: every shipped lesson that loads is validated, solved by the
// player's own clicks (press steps through the state their control writes) and failed on
// purpose (a wrong move, UNDO, the ladder, then rung 3 shows exactly the goal moves).

TEST_CASE("every shipped lesson is solved and failed through the player's path",
          "[app][tutorial]") {
  auto first = makeShell(tempSettings("tutor-course-count.conf"));
  const auto count = first->tutorial().levels().size();
  REQUIRE(count >= 6);
  for (std::size_t i = 0; i < count; ++i) {
    const std::string id = first->tutorial().levels()[i].doc->id;
    INFO("lesson " << i + 1 << " " << id);
    REQUIRE(first->tutorial().levels()[i].doc.has_value());
    if (first->tutorial().levels()[i].doc->steps.back().goal == io::TutorGoal::Play)
      continue;  // lesson 12 is a game: it has its own test
    for (const bool fail : {false, true}) {
      auto shell = makeShell(tempSettings("tutor-course.conf"));
      REQUIRE(shell->startLevel(i).has_value());
      doPresses(*shell);
      Session& s = *shell->session();
      const auto& step = shell->tutorial().levels()[i].doc->steps.back();
      const auto goals = goalMoves(s.game(), step);
      REQUIRE_FALSE(goals.empty());
      const auto isGoal = [&](const Move& m) {
        return std::any_of(goals.begin(), goals.end(), [&](const Move& g) {
          return g.from == m.from && g.to == m.to;
        });
      };
      const auto clickMove = [&](const Move& m) {
        Action a;
        a.kind = ActionKind::ClickCell;
        a.cell = m.from;
        REQUIRE(s.apply(a).has_value());
        a.cell = m.to;
        REQUIRE(s.apply(a).has_value());
        while (s.advanceAnimation(1.0f)) {
        }
        shell->advanceTutorial(0.016f);
      };
      if (!fail) {
        clickMove(goals.front());
        CHECK(shell->tutorial().phase() == TutorPhase::Solved);
        CHECK(has(shell->settings().tutorialDone, id.c_str()));
        continue;
      }
      const auto legal = s.game().legalMoves();
      const auto wrong = std::find_if(legal.begin(), legal.end(),
                                      [&](const Move& m) { return !isGoal(m); });
      REQUIRE(wrong != legal.end());
      clickMove(*wrong);
      CHECK(shell->tutorial().phase() == TutorPhase::Wrong);
      act(*shell, ActionKind::Undo);
      CHECK(shell->tutorial().phase() == TutorPhase::Playing);
      CHECK(shell->tutorial().rung() >= 2);
      clickMove(*wrong);
      shell->advanceTutorial(4.1f);
      CHECK(shell->tutorial().phase() == TutorPhase::Playing);
      CHECK(shell->tutorial().rung() == 3);
      // Rung 3 lights exactly the goal targets of the shown piece.
      std::vector<CellId> want;
      for (const Move& g : goals)
        if (g.from == goals.front().from) want.push_back(g.to);
      auto lit = s.snapshot().highlighted();
      std::vector<CellId> got(lit.begin(), lit.end());
      std::sort(want.begin(), want.end());
      std::sort(got.begin(), got.end());
      want.erase(std::unique(want.begin(), want.end()), want.end());
      got.erase(std::unique(got.begin(), got.end()), got.end());
      CHECK(got == want);
      CHECK(s.selected() == goals.front().from);
    }
  }
}

TEST_CASE("lessons 3-6 are the cylinder and the torus, in course order", "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-order.conf"));
  const auto& lv = shell->tutorial().levels();
  REQUIRE(lv.size() >= 6);
  const char* ids[] = {"pick-up", "mate", "door", "neighbours", "doughnut", "behind-you"};
  const char* variants[] = {"standard", "standard", "cylinder", "cylinder", "torus", "torus"};
  for (std::size_t i = 0; i < 6; ++i) {
    REQUIRE(lv[i].doc.has_value());
    CHECK(lv[i].doc->id == ids[i]);
    CHECK(lv[i].doc->variant == variants[i]);
  }
  CHECK(lv[3].doc->steps[0].control == "ADJ");
  CHECK(lv[4].doc->steps[0].control == "SHAPE");
}

TEST_CASE("lessons 7-10 are the twist, the colour, the cube and the fourth axis, in order",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-order2.conf"));
  const auto& lv = shell->tutorial().levels();
  REQUIRE(lv.size() >= 10);
  const char* ids[] = {"twist", "colour", "up", "fourth"};
  const char* variants[] = {"mobius", "klein", "cube5", "hyper4"};
  for (std::size_t i = 0; i < 4; ++i) {
    REQUIRE(lv[6 + i].doc.has_value());
    CHECK(lv[6 + i].doc->id == ids[i]);
    CHECK(lv[6 + i].doc->variant == variants[i]);
  }
  const auto& twist = lv[6].doc->steps;
  REQUIRE(twist.size() == 3);
  CHECK(twist[0].control == "SHAPE");
  CHECK(twist[1].control == "CAMERA");
  CHECK(twist[2].goal == io::TutorGoal::Capture);
  const auto& up = lv[8].doc->steps;
  REQUIRE(up.size() == 3);
  CHECK(up[0].control == "AXES");
  CHECK(up[1].control == "INITIAL");
  CHECK(lv[9].doc->steps.size() == 1);
}

TEST_CASE("lesson 9's AXES then INITIAL steps run in order and INITIAL cannot come first",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-axes.conf"));
  REQUIRE(shell->tutorial().levels().size() >= 9);
  REQUIRE(shell->startLevel(8).has_value());
  CHECK(shell->tutorial().step() == 0);
  shell->advanceTutorial(0.016f);
  CHECK(shell->tutorial().step() == 0);  // the initial view is not the AXES answer
  // The dock draws INITIAL only off the initial view (`offInitialView`), and a lesson starts on
  // it: the button is not there to be pressed before AXES.
  CHECK(shell->session()->atInitialView());
  doPresses(*shell);
  CHECK(shell->tutorial().step() == 2);
  CHECK(shell->session()->atInitialView());
  // The validator refuses INITIAL before AXES.
  auto levels = shell->tutorial().levels();
  io::LoadedLevel bad = levels[8];
  std::swap(bad.doc->steps[0], bad.doc->steps[1]);
  const VariantSpec v = test::loadVariant("cube5");
  CHECK_FALSE(validateLevel(*bad.doc, v).has_value());
}

TEST_CASE("rung 3 marks the whole board the target stands on, in a stack (M31.7)",
          "[app][tutorial]") {
  // The stacked view hides most of every lower board; the goal's whole board is lit so the
  // piece can be found anywhere in the stack.
  auto shell = makeShell(tempSettings("tutor-board.conf"));
  REQUIRE(shell->startLevel(8).has_value());
  doPresses(*shell);
  for (int i = 0; i < 3; ++i) shell->tutorial().requestHint(*shell->session());
  REQUIRE(shell->tutorial().rung() == 3);
  const Session& s = *shell->session();
  const DimSpec& d = s.variant().dims;
  const CellId knight = cellOf(*shell, "(2,0,3)");
  std::size_t marked = 0;
  for (const CellId c : s.snapshot().peekMoves()) {
    CHECK(d.toCoord(c).c[2] == d.toCoord(knight).c[2]);
    ++marked;
  }
  CHECK(marked == 25);  // the fourth board of the cube5 stack: 5 x 5 cells
  // The rook stays selected and only the knight's cell is a lit target.
  CHECK(s.selected() == cellOf(*shell, "(2,0,0)"));
  // A flat lesson marks no board.
  REQUIRE(shell->startLevel(0).has_value());
  for (int i = 0; i < 3; ++i) shell->tutorial().requestHint(*shell->session());
  CHECK(shell->session()->snapshot().peekMoves().empty());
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
  // A move made while a press is asked for is a wrong move, whatever it is.
  play(*shell, "a1", "a2");
  CHECK(shell->tutorial().phase() == TutorPhase::Wrong);
  CHECK(shell->session()->boardLocked());
  act(*shell, ActionKind::Undo);
  CHECK(shell->tutorial().phase() == TutorPhase::Playing);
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

TEST_CASE("`tutorial solve live` solves the lesson but leaves its move animating",
          "[app][tutorial][debug]") {
  auto shell = makeShell(tempSettings("tutor-live.conf"));
  DebugConsole c;
  REQUIRE(has(c.run(*shell, "tutorial start twist"), "twist"));
  while (shell->tutorial().step() < 2) (void)c.run(*shell, "tutorial press");
  CHECK(has(c.run(*shell, "tutorial solve live"), "solved"));
  CHECK(shell->tutorial().phase() == TutorPhase::Solved);
  CHECK(shell->session()->animation().active());
  shell->session()->setMoveProgress(0.5f);
  CHECK(shell->session()->animation().active());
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

TEST_CASE(
    "a play lesson sets the opponent, completes after its plies and lets the game go on",
    "[app][tutorial]") {
  const auto path = tempSettings("tutor-play.conf");
  auto shell = makeShell(path);
  auto levels = shell->tutorial().levels();
  io::LoadedLevel lv = levels[0];
  lv.doc->id = "game";
  lv.doc->start = "variant";
  io::TutorialStep step;
  step.text = "Play.";
  step.goal = io::TutorGoal::Play;
  step.plies = 2;
  step.opponent = "engine:3";
  lv.doc->steps = {step};
  levels.push_back(lv);
  shell->tutorial().setLevels(levels);
  REQUIRE(shell->startLevel(levels.size() - 1).has_value());
  CHECK(shell->settings().vsComputer);
  CHECK(shell->settings().computerLevel == 3);
  REQUIRE(shell->session()->engineSide().has_value());
  CHECK(*shell->session()->engineSide() == Color::Black);
  CHECK_FALSE(shell->tutorialSuppressesResult());
  play(*shell, "e2", "e4");
  CHECK(shell->tutorial().phase() == TutorPhase::Playing);
  shell->session()->finishEngineMove();
  while (shell->session()->advanceAnimation(1.0f)) {
  }
  CHECK(shell->session()->game().plyCount() == 2);
  shell->advanceTutorial(0.016f);
  CHECK(shell->tutorial().phase() == TutorPhase::Complete);
  CHECK(shell->session()->game().result() == GameResult::InProgress);
  CHECK(has(shell->settings().tutorialDone, "game"));
  CHECK_FALSE(shell->tutorialSuppressesResult());
}

TEST_CASE("leaving a lesson by any other route ends the tutor", "[app][tutorial]") {
  SECTION("a new game") {
    auto shell = makeShell(tempSettings("tutor-exit-new.conf"));
    shell->settings().vsComputer = true;
    shell->settings().cameraMode = "route";
    REQUIRE(shell->startLevel(0).has_value());
    REQUIRE(shell->startGame("standard").has_value());
    CHECK_FALSE(shell->tutorialActive());
    CHECK_FALSE(shell->tutorialSuppressesResult());
    CHECK(shell->settings().vsComputer);
    CHECK(shell->settings().cameraMode == "route");
    // e2e4 is not lesson 1's goal, and nothing judges it or takes it back.
    shell->settings().vsComputer = false;
    shell->applySettings();
    play(*shell, "e2", "e4");
    shell->advanceTutorial(5.0f);
    CHECK_FALSE(shell->session()->boardLocked());
    CHECK(shell->session()->game().plyCount() == 1);
  }
  SECTION("the pause menu's Main menu") {
    auto shell = makeShell(tempSettings("tutor-exit-menu.conf"));
    shell->settings().showAdjacent = true;
    REQUIRE(shell->startLevel(0).has_value());
    shell->back();  // Paused
    CHECK(shell->screen() == Screen::Paused);
    CHECK(shell->tutorialActive());
    shell->go(Screen::MainMenu);
    CHECK_FALSE(shell->tutorialActive());
    CHECK(shell->settings().showAdjacent);
  }
  SECTION("a cancelled quit from the pause menu keeps the lesson") {
    auto shell = makeShell(tempSettings("tutor-exit-quit.conf"));
    shell->settings().vsComputer = true;
    REQUIRE(shell->startLevel(0).has_value());
    shell->back();  // Paused
    shell->go(Screen::PauseQuitConfirm);
    shell->back();
    CHECK(shell->screen() == Screen::Paused);
    CHECK(shell->tutorialActive());
    CHECK_FALSE(shell->settings().vsComputer);
    CHECK_FALSE(shell->session()->engineSide().has_value());
    shell->back();
    CHECK(shell->screen() == Screen::Game);
    CHECK(shell->tutorial().phase() == TutorPhase::Playing);
  }
  SECTION("a saved game loaded on the same variant") {
    auto shell = makeShell(tempSettings("tutor-exit-load.conf"));
    REQUIRE(shell->startGame("standard").has_value());
    REQUIRE(shell->saveGame("exit-load").has_value());
    REQUIRE(shell->startLevel(0).has_value());
    REQUIRE(shell->loadGame("exit-load").has_value());
    CHECK_FALSE(shell->tutorialActive());
    CHECK_FALSE(shell->session()->boardLocked());
    std::filesystem::remove(shell->gamesDir() / "exit-load.cbgame");  // the dir is shared
  }
}

TEST_CASE("a lesson's view is never saved, on any exit", "[app][tutorial]") {
  const auto path = tempSettings("tutor-unsaved.conf");
  auto shell = makeShell(path);
  auto levels = shell->tutorial().levels();
  io::LoadedLevel third = levels[0];
  third.doc->id = "door";
  third.doc->variant = "cylinder";
  third.doc->start = "4k3/8/8/8/RP5n/8/8/4K3 w - - 0 1";
  third.doc->steps[0].cell = "h4";
  levels.push_back(third);
  shell->tutorial().setLevels(levels);
  shell->settings().vsComputer = true;
  shell->settings().cameraMode = "route";
  REQUIRE(shell->startLevel(1).has_value());
  CHECK_FALSE(shell->settings().vsComputer);  // the lesson's own view is live...
  {
    const Settings disk = Settings::load(path);  // ...and the file keeps the player's
    CHECK(disk.vsComputer);
    CHECK(disk.cameraMode == "route");
  }
  shell->nextLevel();  // a variant change: the card
  REQUIRE(shell->cardLevel().has_value());
  {
    const Settings disk = Settings::load(path);
    CHECK(disk.vsComputer);
    CHECK(disk.cameraMode == "route");
  }
  shell->back();  // the card abandoned: Esc returns to the hub (M30 2.6)
  CHECK(shell->screen() == Screen::Welcome);
  CHECK_FALSE(shell->cardLevel().has_value());
  CHECK_FALSE(shell->tutorialActive());
  shell->back();
  CHECK(shell->screen() == Screen::MainMenu);
  CHECK(shell->settings().vsComputer);
  CHECK(shell->settings().cameraMode == "route");
  const Settings disk = Settings::load(path);
  CHECK(disk.vsComputer);
  CHECK(disk.cameraMode == "route");
  // Quitting from a lesson keeps them too.
  REQUIRE(shell->startLevel(0).has_value());
  shell->requestQuit();
  CHECK(shell->settings().vsComputer);
  CHECK(Settings::load(path).cameraMode == "route");
}

TEST_CASE("the session's Reset restarts the lesson instead of desynchronising the tutor",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-reset.conf"));
  REQUIRE(shell->startLevel(0).has_value());
  play(*shell, "d1", "d4");
  REQUIRE(shell->tutorial().phase() == TutorPhase::Solved);
  act(*shell, ActionKind::Reset);
  CHECK(shell->tutorial().phase() == TutorPhase::Playing);
  CHECK(shell->tutorial().rung() == 0);
  CHECK_FALSE(shell->session()->boardLocked());
  CHECK(shell->session()->game().plyCount() == 0);
  // At rung 3 the focus survives a Reset: the tutor puts it back.
  shell->tutorial().requestHint(*shell->session());
  shell->tutorial().requestHint(*shell->session());
  shell->tutorial().requestHint(*shell->session());
  REQUIRE(shell->tutorial().rung() == 3);
  REQUIRE(shell->session()->tutorFocus().has_value());
  act(*shell, ActionKind::Reset);
  CHECK(shell->tutorial().phase() == TutorPhase::Playing);
  CHECK(shell->tutorial().rung() == 0);
  CHECK_FALSE(shell->session()->tutorFocus().has_value());
}

TEST_CASE("a lesson that cannot be played changes nothing", "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-badlesson.conf"));
  REQUIRE(shell->startGame("standard").has_value());
  REQUIRE(shell->session()->startFrom("4k3/8/8/8/8/8/8/4K3 w - - 0 1").has_value());
  auto levels = shell->tutorial().levels();
  io::LoadedLevel bad = levels[0];
  bad.doc->id = "bad";
  bad.doc->variant = "cylinder";
  bad.doc->start = "4k3/8/8/8/8/8/8/8 w - - 0 1";  // no white king
  levels.push_back(bad);
  shell->tutorial().setLevels(levels);
  shell->settings().vsComputer = true;
  const auto epoch = shell->session()->presentationEpoch();
  CHECK_FALSE(shell->startLevel(levels.size() - 1).has_value());
  CHECK(shell->currentVariant() == "standard");
  CHECK(shell->session()->presentationEpoch() == epoch);
  CHECK_FALSE(shell->tutorialActive());
  CHECK(shell->settings().vsComputer);
  // ...and a later good lesson still snapshots the player's own values.
  REQUIRE(shell->startLevel(0).has_value());
  shell->leaveTutorial();
  CHECK(shell->settings().vsComputer);
}

TEST_CASE("a focus filters the copies' marks too, and clearing it brings them back",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-copies.conf"));
  REQUIRE(shell->startGame("cylinder").has_value());
  Session& s = *shell->session();
  REQUIRE(s.loadFen("8/8/8/8/8/8/8/6PR w - - 0 1").has_value());
  Session::AdjacentView on;
  on.on = true;
  s.setAdjacent(on);
  click(*shell, "h1");
  const std::size_t all = s.copyHighlights().size();
  REQUIRE(all > 1);
  TutorFocus f;
  f.from = cellOf(*shell, "h1");
  f.targets = {cellOf(*shell, "a1")};
  s.setTutorFocus(f);
  REQUIRE(s.copyHighlights().size() == 1);
  CHECK(s.copyHighlights()[0].source == cellOf(*shell, "a1"));
  s.setTutorFocus(std::nullopt);
  CHECK(s.copyHighlights().size() == all);
}

TEST_CASE("the hub opens a lesson's card, Continue resumes after the last lesson started",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-hub.conf"));
  REQUIRE(shell->tutorial().levels().size() >= 2);
  shell->go(Screen::Welcome);
  // Nothing played: Continue is lesson 1.
  REQUIRE(shell->continueLevel().has_value());
  CHECK(*shell->continueLevel() == 0);
  shell->showCard(1);
  CHECK(shell->screen() == Screen::Welcome);
  REQUIRE(shell->cardLevel().has_value());
  CHECK(*shell->cardLevel() == 1);
  REQUIRE(shell->startLevel(0).has_value());
  play(*shell, "d1", "d4");
  CHECK(shell->tutorial().phase() == TutorPhase::Solved);
  shell->leaveTutorial();
  // Lesson 1 is done and was the last started: Continue is the next one.
  REQUIRE(shell->continueLevel().has_value());
  CHECK(*shell->continueLevel() == 1);
  shell->showCard(0);
  CHECK(*shell->cardLevel() == 0);
  shell->back();  // the hub, not the menu
  CHECK(shell->screen() == Screen::Welcome);
  CHECK_FALSE(shell->cardLevel().has_value());
}

// ---- M31.6: the time lesson, the first game and the front door -------------------

namespace {
std::size_t lessonIndex(Shell& sh, const char* id) {
  const auto& lv = sh.tutorial().levels();
  for (std::size_t i = 0; i < lv.size(); ++i)
    if (lv[i].doc && lv[i].doc->id == id) return i;
  FAIL("no lesson " << id);
  return 0;
}
}  // namespace

TEST_CASE("lessons 11 and 12 are the time lesson and the first game, last in the course",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-order3.conf"));
  const auto& lv = shell->tutorial().levels();
  REQUIRE(lv.size() == 12);
  REQUIRE(lv[10].doc.has_value());
  REQUIRE(lv[11].doc.has_value());
  CHECK(lv[10].doc->id == "time");
  CHECK(lv[10].doc->variant == "5d");
  CHECK(lv[10].doc->start == "variant");
  CHECK(lv[10].doc->prelude.size() == 2);
  CHECK(lv[10].doc->steps[0].goal == io::TutorGoal::TimeTravel);
  CHECK(lv[11].doc->id == "first-game");
  CHECK(lv[11].doc->variant == "cylinder");
  CHECK(lv[11].doc->steps[0].goal == io::TutorGoal::Play);
  CHECK(lv[11].doc->steps[0].plies == 16);
  CHECK(lv[11].doc->steps[0].opponent == "engine:1");
  int total = 0;
  for (std::size_t i = 0; i < 11; ++i) total += lv[i].doc->targetSeconds;
  CHECK(total <= 540);
}

TEST_CASE("lesson 11: every rung-3 target is a time-travel move, and the prelude stays",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-time.conf"));
  REQUIRE(shell->startLevel(lessonIndex(*shell, "time")).has_value());
  Session& s = *shell->session();
  CHECK(s.game().plyCount() == 2);  // 1. Nf3 Nf6 were played for the player
  const auto& step = *shell->tutorial().currentStep();
  const auto goals = goalMoves(s.game(), step);
  REQUIRE_FALSE(goals.empty());
  for (const Move& g : goals) {
    // The destination is on another turn or timeline than the source: the two temporal
    // axes of `5d` are the third and fourth coordinates, read here directly rather than
    // through `goalMoves`' own definition.
    const Coord a = s.variant().dims.toCoord(g.from);
    const Coord b = s.variant().dims.toCoord(g.to);
    CHECK((a.c[2] != b.c[2] || a.c[3] != b.c[3]));
    CHECK(moveText(s.variant(), g) != "");
  }
  // UNDO cannot take the prelude back: a plain UNDO at the lesson's position...
  Action undo;
  undo.kind = ActionKind::Undo;
  (void)s.apply(undo);
  CHECK(s.game().plyCount() == 2);
  // ...nor after a wrong move: the player's UNDO takes back the move and stops at the
  // floor, and the tutor's own undo (4 s later) does the same.
  {
    const Move* wrong = nullptr;
    for (const Move& m : s.game().legalMoves()) {
      const bool isGoal = std::any_of(goals.begin(), goals.end(), [&](const Move& g) {
        return g.from == m.from && g.to == m.to;
      });
      if (!isGoal) {
        wrong = &m;
        break;
      }
    }
    REQUIRE(wrong != nullptr);
    const Move pick = *wrong;
    Action a;
    a.kind = ActionKind::ClickCell;
    a.cell = pick.from;
    REQUIRE(s.apply(a).has_value());
    a.cell = pick.to;
    REQUIRE(s.apply(a).has_value());
    while (s.advanceAnimation(1.0f)) {
    }
    shell->advanceTutorial(0.016f);
    REQUIRE(shell->tutorial().phase() == TutorPhase::Wrong);
    CHECK(s.game().plyCount() == 3);
    (void)s.apply(undo);
    CHECK(s.game().plyCount() == 2);
    (void)s.apply(undo);  // the floor holds
    CHECK(s.game().plyCount() == 2);
    shell->advanceTutorial(0.016f);
    CHECK(shell->tutorial().phase() == TutorPhase::Playing);
    // The tutor's own undo of a second wrong move.
    a.cell = pick.from;
    REQUIRE(s.apply(a).has_value());
    a.cell = pick.to;
    REQUIRE(s.apply(a).has_value());
    while (s.advanceAnimation(1.0f)) {
    }
    shell->advanceTutorial(0.016f);
    REQUIRE(shell->tutorial().phase() == TutorPhase::Wrong);
    shell->advanceTutorial(4.5f);
    CHECK(s.game().plyCount() == 2);
    CHECK(shell->tutorial().phase() == TutorPhase::Playing);
  }
  // Rung 3: the knight selected, only its time-travel targets lit.
  shell->tutorial().requestHint(s);
  shell->tutorial().requestHint(s);
  shell->tutorial().requestHint(s);
  CHECK(shell->tutorial().rung() == 3);
  CHECK(s.selected() == goals.front().from);
  std::vector<CellId> want;
  for (const Move& g : goals)
    if (g.from == goals.front().from) want.push_back(g.to);
  auto lit = s.snapshot().highlighted();
  std::vector<CellId> got(lit.begin(), lit.end());
  std::sort(want.begin(), want.end());
  std::sort(got.begin(), got.end());
  want.erase(std::unique(want.begin(), want.end()), want.end());
  got.erase(std::unique(got.begin(), got.end()), got.end());
  CHECK(got == want);
  // The player's own clicks solve it.
  // Four goal moves: two knights, two time-travel jumps each (the b1 knight is first in
  // the legal order, and rung 3 shows its two).
  CHECK(goals.size() == 4);
  shell->restartLevel();  // the hinted piece is selected: a click on it would put it down
  Action first;
  first.kind = ActionKind::ClickCell;
  first.cell = goals.front().from;
  REQUIRE(s.apply(first).has_value());
  first.cell = goals.front().to;
  REQUIRE(s.apply(first).has_value());
  while (s.advanceAnimation(1.0f)) {
  }
  shell->advanceTutorial(0.016f);
  CHECK(shell->tutorial().phase() == TutorPhase::Solved);
}

TEST_CASE("lesson 12 completes after 16 plies and the game goes on, its result unsuppressed",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-game.conf"));
  REQUIRE(shell->startLevel(lessonIndex(*shell, "first-game")).has_value());
  Session& s = *shell->session();
  CHECK(shell->settings().vsComputer);
  CHECK(shell->settings().computerLevel == 1);
  REQUIRE(s.engineSide().has_value());
  CHECK(*s.engineSide() == Color::Black);
  CHECK_FALSE(shell->tutorialSuppressesResult());
  int guard = 0;
  while (shell->tutorial().phase() == TutorPhase::Playing && ++guard < 40) {
    // The player's moves are a level-2 search's choices: a game that lasts.
    s.startHintSearch(2);
    const std::optional<Move> pick = s.finishHintSearch();
    REQUIRE(pick.has_value());
    const Move m = *pick;
    Action a;
    a.kind = ActionKind::ClickCell;
    a.cell = m.from;
    REQUIRE(s.apply(a).has_value());
    a.cell = m.to;
    REQUIRE(s.apply(a).has_value());
    while (s.advanceAnimation(1.0f)) {
    }
    s.finishEngineMove();
    while (s.advanceAnimation(1.0f)) {
    }
    shell->advanceTutorial(0.016f);
    if (s.game().result() != GameResult::InProgress) break;
  }
  CHECK(shell->tutorial().phase() == TutorPhase::Complete);
  CHECK((s.game().plyCount() >= 16 || s.game().result() != GameResult::InProgress));
  CHECK(has(shell->settings().tutorialDone, "first-game"));
  // Still a game: the player may move on.
  if (s.game().result() == GameResult::InProgress) {
    CHECK_FALSE(s.boardLocked());
    CHECK_FALSE(shell->tutorialSuppressesResult());
  }
  CHECK(shell->screen() == Screen::Game);
}

TEST_CASE("HINT in the first game asks a search for the player's move and lights it",
          "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-hint-game.conf"));
  REQUIRE(shell->startLevel(lessonIndex(*shell, "first-game")).has_value());
  Session& s = *shell->session();
  CHECK(s.hintLevel() == 3);  // the spec's level; the Debug test below searches shallower
  s.setHintLevel(1);
  CHECK_FALSE(s.hintSearching());
  shell->tutorial().requestHint(s);
  CHECK(shell->tutorial().rung() >= 1);
  CHECK(s.hintSearching());
  // The frame loop polls the worker; wait for it the same way.
  for (int i = 0; i < 4000 && shell->tutorial().rung() < 3; ++i) {
    shell->advanceTutorial(0.016f);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  INFO("searching " << s.hintSearching() << " phase " << static_cast<int>(shell->tutorial().phase()));
  REQUIRE(shell->tutorial().rung() == 3);
  CHECK_FALSE(s.hintSearching());
  REQUIRE(s.tutorFocus().has_value());
  const TutorFocus focus = *s.tutorFocus();
  REQUIRE(focus.targets.size() == 1);
  bool legal = false;
  for (const Move& m : s.game().legalMoves())
    legal = legal || (m.from == focus.from && m.to == focus.targets[0]);
  CHECK(legal);
  // The hint is advice (M31.6 round 1): nothing is picked up and nothing is forced. The
  // hinted piece and cell are marked, and the piece still moves anywhere it legally can.
  CHECK(focus.advisory);
  CHECK(s.selected() == kInvalidCell);
  CHECK(s.snapshot().highlighted().empty());
  const auto marked = s.snapshot().peekMoves();
  CHECK(std::find(marked.begin(), marked.end(), focus.from) != marked.end());
  CHECK(std::find(marked.begin(), marked.end(), focus.targets[0]) != marked.end());
  // Pick the hinted piece up: every legal target is lit, not just the hinted one.
  Action a;
  a.kind = ActionKind::ClickCell;
  a.cell = focus.from;
  REQUIRE(s.apply(a).has_value());
  std::vector<CellId> legalTo;
  for (const Move& m : s.game().legalMoves())
    if (m.from == focus.from) legalTo.push_back(m.to);
  std::sort(legalTo.begin(), legalTo.end());
  legalTo.erase(std::unique(legalTo.begin(), legalTo.end()), legalTo.end());
  const auto lit = s.snapshot().highlighted();
  CHECK(std::vector<CellId>(lit.begin(), lit.end()) == legalTo);
  // Play a different legal target of that piece: the move is made and the hint is cleared.
  CellId other = kInvalidCell;
  for (const CellId c : legalTo)
    if (c != focus.targets[0]) other = c;
  REQUIRE(other != kInvalidCell);
  a.cell = other;
  REQUIRE(s.apply(a).has_value());
  CHECK(s.game().plyCount() >= 1);
  while (s.advanceAnimation(1.0f)) {
  }
  shell->advanceTutorial(0.016f);
  CHECK_FALSE(s.tutorFocus().has_value());
  CHECK(shell->tutorial().rung() == 0);
}

TEST_CASE("a hint answer for a position that has moved on is dropped", "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-hint-stale.conf"));
  REQUIRE(shell->startLevel(lessonIndex(*shell, "first-game")).has_value());
  Session& s = *shell->session();
  s.startHintSearch(3);
  click(*shell, "e2");
  click(*shell, "e4");
  while (s.advanceAnimation(1.0f)) {
  }
  CHECK_FALSE(s.finishHintSearch().has_value());
}

TEST_CASE("a curated row teaches its board, then plays it against the computer",
          "[app][tutorial]") {
  struct Row {
    const char* variant;
    std::vector<const char*> ids;
  };
  const std::vector<Row> rows{{"standard", {"pick-up", "mate"}},
                              {"cylinder", {"door", "neighbours"}},
                              {"torus", {"doughnut", "behind-you"}},
                              {"cube5", {"up"}},
                              {"5d", {"time"}}};
  for (const Row& row : rows) {
    INFO(row.variant);
    const auto path = tempSettings("tutor-row.conf");
    auto shell = makeShell(path);
    shell->settings().vsComputer = false;
    const auto lessons = shell->rowLessons(row.variant);
    REQUIRE(lessons.size() == row.ids.size());
    REQUIRE(shell->startRow(row.variant).has_value());
    for (std::size_t k = 0; k < row.ids.size(); ++k) {
      REQUIRE(shell->tutorialActive());
      CHECK(shell->tutorial().doc()->id == row.ids[k]);
      CHECK(shell->currentVariant() == row.variant);
      CHECK(shell->screen() == Screen::Game);
      doPresses(*shell);
      Session& s = *shell->session();
      const auto goals = goalMoves(s.game(), shell->tutorial().currentStep()[0]);
      REQUIRE_FALSE(goals.empty());
      Action a;
      a.kind = ActionKind::ClickCell;
      a.cell = goals.front().from;
      REQUIRE(s.apply(a).has_value());
      a.cell = goals.front().to;
      REQUIRE(s.apply(a).has_value());
      while (s.advanceAnimation(1.0f)) {
      }
      shell->advanceTutorial(0.016f);
      REQUIRE(shell->tutorial().phase() == TutorPhase::Solved);
      CHECK(shell->rowEndsHere() == (k + 1 == row.ids.size()));
      shell->nextLevel();
    }
    // After the last lesson of the row: an ordinary game on that variant, against the
    // computer at level 1, from the opening array.
    CHECK_FALSE(shell->tutorialActive());
    CHECK(shell->screen() == Screen::Game);
    CHECK(shell->currentVariant() == row.variant);
    Session& s = *shell->session();
    CHECK(s.game().plyCount() == 0);
    REQUIRE(s.engineSide().has_value());
    CHECK(*s.engineSide() == Color::Black);
    CHECK(s.engineOptions().level == 1);
    CHECK_FALSE(shell->tutorialSuppressesResult());
    // The game is the session's only: the saved settings keep the player's own.
    CHECK_FALSE(Settings::load(path).vsComputer);
    shell->go(Screen::MainMenu);
    CHECK_FALSE(shell->settings().vsComputer);
  }
}

TEST_CASE("the row game keeps what the player changes in it (M31.6 round 1)",
          "[app][tutorial]") {
  const auto path = tempSettings("tutor-row-own.conf");
  auto shell = makeShell(path);
  shell->settings().vsComputer = false;
  shell->settings().computerLevel = 2;
  const bool flat = shell->settings().flatView;
  REQUIRE(shell->startRow("standard").has_value());
  for (int k = 0; k < 2; ++k) {
    doPresses(*shell);
    Session& s = *shell->session();
    const auto goals = goalMoves(s.game(), shell->tutorial().currentStep()[0]);
    REQUIRE_FALSE(goals.empty());
    Action a;
    a.kind = ActionKind::ClickCell;
    a.cell = goals.front().from;
    REQUIRE(s.apply(a).has_value());
    a.cell = goals.front().to;
    REQUIRE(s.apply(a).has_value());
    while (s.advanceAnimation(1.0f)) {
    }
    shell->advanceTutorial(0.016f);
    shell->nextLevel();
  }
  REQUIRE_FALSE(shell->tutorialActive());
  CHECK(shell->settings().computerLevel == 1);  // the row's own opponent
  // The player changes the view and the computer's level inside the row game.
  shell->settings().flatView = !flat;
  shell->settings().computerLevel = 3;
  shell->applySettings();
  const Settings saved = Settings::load(path);
  CHECK(saved.flatView == !flat);
  CHECK(saved.computerLevel == 3);
  CHECK_FALSE(saved.vsComputer);  // the row's opponent is for this game only
  shell->go(Screen::MainMenu);
  CHECK(shell->settings().flatView == !flat);
  CHECK(shell->settings().computerLevel == 3);
  CHECK_FALSE(shell->settings().vsComputer);
  CHECK(Settings::load(path).flatView == !flat);
}

TEST_CASE("a variant with no lesson has no row path", "[app][tutorial]") {
  auto shell = makeShell(tempSettings("tutor-row-none.conf"));
  CHECK(shell->rowLessons("klein").size() == 1);  // lesson 8
  CHECK(shell->rowLessons("mustcapture").empty());
}

TEST_CASE("the first-run offer and the surprise caption", "[app][tutorial]") {
  const auto path = tempSettings("tutor-firstrun.conf");
  auto shell = Shell::create({"standard", "cylinder", "torus"}, path);
  shell->tutorial().setLevels(
      io::loadTutorialLevels(test::repoRoot() / "assets/tutorial/levels"));
  CHECK(shell->offersTutorial());
  shell->settings().tutorialDone = "pick-up";
  CHECK_FALSE(shell->offersTutorial());
  shell->settings().tutorialDone.clear();
  CHECK(shell->offersTutorial());
  shell->dismissWelcome();
  CHECK_FALSE(shell->offersTutorial());
  // Nothing was drawn by SURPRISE ME on a fresh hub, so there is nothing to caption.
  CHECK(shell->lastSurprise().empty());
  const std::string v = shell->surpriseVariant();
  CHECK(shell->lastSurprise() == v);
}

// ---------------------------------------------------------------------------------- M31.7
// The acceptance of the whole course (M30 section 4): one walk through every lesson in order,
// its timing, its words, and a way back from every screen of the flow.

namespace {
/// Play a lesson's move step the way a player would: its presses, then the first goal move.
void solveLesson(Shell& shell) {
  doPresses(shell);
  Session& s = *shell.session();
  const auto& step = shell.tutorial().levels()[*shell.tutorial().current()].doc->steps.back();
  if (step.goal == io::TutorGoal::Play) {
    // A game: the player's moves are a level-2 search's choices, the computer answers.
    int guard = 0;
    while (shell.tutorial().phase() == TutorPhase::Playing && ++guard < 40) {
      s.startHintSearch(2);
      const std::optional<Move> pick = s.finishHintSearch();
      REQUIRE(pick.has_value());
      Action a;
      a.kind = ActionKind::ClickCell;
      a.cell = pick->from;
      REQUIRE(s.apply(a).has_value());
      a.cell = pick->to;
      REQUIRE(s.apply(a).has_value());
      while (s.advanceAnimation(1.0f)) {
      }
      s.finishEngineMove();
      while (s.advanceAnimation(1.0f)) {
      }
      shell.advanceTutorial(0.016f);
      if (s.game().result() != GameResult::InProgress) break;
    }
    return;
  }
  const auto goals = goalMoves(s.game(), step);
  REQUIRE_FALSE(goals.empty());
  Action a;
  a.kind = ActionKind::ClickCell;
  a.cell = goals.front().from;
  REQUIRE(s.apply(a).has_value());
  a.cell = goals.front().to;
  REQUIRE(s.apply(a).has_value());
  while (s.advanceAnimation(1.0f)) {
  }
  shell.advanceTutorial(0.016f);
}
}  // namespace

TEST_CASE("the whole course is solved in order through one shell, and its time adds up",
          "[app][tutorial][acceptance]") {
  auto shell = makeShell(tempSettings("tutor-whole.conf"));
  const auto count = shell->tutorial().levels().size();
  REQUIRE(count == 12);
  // Section 4 item 4: each puzzle at most a minute, the eleven of them at most nine.
  int puzzleSeconds = 0;
  for (std::size_t i = 0; i < count; ++i) {
    const auto& doc = *shell->tutorial().levels()[i].doc;
    if (doc.steps.back().goal == io::TutorGoal::Play) continue;  // the game: 120 s by design
    CHECK(doc.targetSeconds <= 60);
    puzzleSeconds += doc.targetSeconds;
  }
  CHECK(puzzleSeconds <= 540);
  // The hub's first row opens lesson 1's card; START deploys it.
  shell->leaveTutorial();
  shell->showCard(0);
  REQUIRE(shell->cardLevel().has_value());
  // Two tallies of the machine's moves: the app's own constants (lab off) and the lab's
  // real lengths for one slab (the robot's path: `deployLastLock` + 1 s, `stowTravelSeconds`).
  float transitions = 0;
  float labTransitions = 0;
  const float labDeploy = view::deployLastLock(1) + 1.0f;
  const float labStow = view::stowTravelSeconds(1);
  transitions += kDeploySeconds;
  labTransitions += labDeploy;
  int stows = 0, deploys = 1;
  // The moves the shell actually made, read off the screens it went between.
  Screen from = shell->screen();
  REQUIRE(shell->startLevel(0).has_value());
  CHECK(classifyMove(from, shell->screen()) == ScreenMove::MenuToGame);
  for (std::size_t i = 0; i < count; ++i) {
    INFO("lesson " << i + 1);
    REQUIRE(shell->tutorialActive());
    REQUIRE(shell->tutorial().current() == std::optional<std::size_t>(i));
    const std::string id = shell->tutorial().levels()[i].doc->id;
    solveLesson(*shell);
    const bool game = shell->tutorial().levels()[i].doc->steps.back().goal ==
                      io::TutorGoal::Play;
    CHECK(shell->tutorial().phase() == (game ? TutorPhase::Complete : TutorPhase::Solved));
    CHECK(has(shell->settings().tutorialDone, id.c_str()));
    if (i + 1 == count) break;
    const std::string before = shell->currentVariant();
    from = shell->screen();
    shell->nextLevel();
    if (shell->screen() == Screen::Welcome) {
      // A variant change: the board stows to the card, START deploys the next one.
      CHECK(shell->tutorial().levels()[i + 1].doc->variant != before);
      REQUIRE(shell->cardLevel().has_value());
      CHECK(classifyMove(from, shell->screen()) == ScreenMove::GameToMenu);
      transitions += kStowSeconds + kDeploySeconds;
      labTransitions += labStow + labDeploy;
      ++stows;
      ++deploys;
      from = shell->screen();
      REQUIRE(shell->startLevel(*shell->cardLevel()).has_value());
      CHECK(classifyMove(from, shell->screen()) == ScreenMove::MenuToGame);
    } else {
      CHECK(shell->screen() == Screen::Game);
      CHECK(shell->tutorial().levels()[i + 1].doc->variant == before);
    }
  }
  // Eight variant changes: standard, cylinder, torus, mobius, klein, cube5, hyper4, 5d,
  // and back to the cylinder for the game.
  CHECK(stows == 8);
  CHECK(deploys == 9);
  // The machine's moves plus the lessons' own time, before the game: the ten-minute promise.
  INFO("lessons " << puzzleSeconds << " s, transitions " << transitions << " s, lab "
                  << labTransitions << " s");
  CHECK(static_cast<float>(puzzleSeconds) + transitions <= 600.0f);
  CHECK(static_cast<float>(puzzleSeconds) + labTransitions <= 660.0f);
  CHECK(shell->settings().tutorialDone.size() > 0);
}

TEST_CASE("every screen of the tutorial has a way back", "[app][tutorial][acceptance]") {
  auto shell = makeShell(tempSettings("tutor-back.conf"));
  // MainMenu -> hub -> card -> hub -> menu.
  shell->leaveTutorial();
  CHECK(shell->screen() == Screen::Welcome);
  CHECK_FALSE(shell->cardLevel().has_value());
  shell->showCard(2);
  REQUIRE(shell->cardLevel().has_value());
  shell->back();  // Esc on a card: the hub
  CHECK(shell->screen() == Screen::Welcome);
  CHECK_FALSE(shell->cardLevel().has_value());
  shell->back();  // Back on the hub: the main menu
  CHECK(shell->screen() == Screen::MainMenu);
  // A lesson: Esc pauses, the pause menu's Lessons row returns to the hub.
  shell->showCard(0);
  REQUIRE(shell->startLevel(0).has_value());
  CHECK(shell->screen() == Screen::Game);
  shell->back();
  CHECK(shell->screen() == Screen::Paused);
  shell->leaveTutorial();
  CHECK(shell->screen() == Screen::Welcome);
  CHECK_FALSE(shell->tutorialActive());
}

TEST_CASE("the words of the course: short, plain, defined before use",
          "[app][tutorial][acceptance]") {
  auto shell = makeShell(tempSettings("tutor-words.conf"));
  const auto& levels = shell->tutorial().levels();
  REQUIRE(levels.size() == 12);
  const auto lower = [](std::string t) {
    for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return t;
  };
  const auto sentences = [](const std::string& t) {
    int n = 0;
    for (std::size_t i = 0; i < t.size(); ++i)
      if ((t[i] == '.' || t[i] == '!' || t[i] == '?') && (i + 1 == t.size() || t[i + 1] == ' '))
        ++n;
    return n;
  };
  // A term counts as used when it appears as a whole word (so "dimension" is not found in
  // "dimensions" only if the lesson spells the plural: the glossary lists the singular).
  const auto uses = [&](const std::string& text, std::string_view term) {
    const std::string t = lower(text);
    const std::string w = lower(std::string(term));
    for (std::size_t at = t.find(w); at != std::string::npos; at = t.find(w, at + 1)) {
      const bool before = at == 0 || !std::isalpha(static_cast<unsigned char>(t[at - 1]));
      const std::size_t end = at + w.size();
      const bool after = end >= t.size() || !std::isalpha(static_cast<unsigned char>(t[end]));
      if (before && after) return true;
    }
    return false;
  };
  std::vector<std::string> introduced;
  for (std::size_t k = 0; k < levels.size(); ++k) {
    REQUIRE(levels[k].doc.has_value());
    const io::TutorialLevelDoc& d = *levels[k].doc;
    INFO("lesson " << k + 1 << " " << d.id);
    for (const std::string& term : d.terms) {
      bool known = false;
      for (const GlossaryEntry& g : glossary()) known = known || g.term == term;
      CHECK(known);
      introduced.push_back(term);
    }
    std::vector<std::string> texts{d.title, d.idea, d.solved};
    for (const io::TutorialStep& st : d.steps) {
      texts.push_back(st.text);
      if (!st.hint.empty()) texts.push_back(st.hint);
      CHECK(st.text.size() <= 160);
      CHECK(st.hint.size() <= 120);
    }
    for (const std::string& text : texts) {
      INFO("text: " << text);
      CHECK(sentences(text) <= 2);
      // No cell on a board above two dimensions is ever named to the player.
      for (std::size_t i = 0; i + 1 < text.size(); ++i)
        CHECK_FALSE((text[i] == '(' && std::isdigit(static_cast<unsigned char>(text[i + 1]))));
      for (const GlossaryEntry& g : glossary()) {
        if (!uses(text, g.term)) continue;
        INFO("term " << g.term);
        CHECK(std::find(introduced.begin(), introduced.end(), std::string(g.term)) !=
              introduced.end());
      }
    }
  }
}
