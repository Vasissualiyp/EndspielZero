// SPDX-License-Identifier: GPL-3.0-or-later
#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <string>
#include "io/tutorial_doc.hpp"
#include "support/variants.hpp"
using namespace cb;
namespace {
const std::string kHead = R"(schema = 1
id = "door"
title = "The edge is a door"
idea = "On a cylinder the left and right edges are one edge."
variant = "cylinder"
start = "4k3/8/8/8/RP5n/8/8/4K3 w - - 0 1"
solved = "Leaving by one coloured edge brings you in through its partner."
target_seconds = 35
)";
const std::string kStep = R"(
[[step]]
text = "Take the knight."
goal = "capture"
cell = "h4"
hint = "The stripes mark the joined edges."
)";
Result<io::TutorialLevelDoc> parse(const std::string& t, const char* stem = "03-door") {
  return io::parseTutorialLevel(t, stem);
}
void refuses(const std::string& text, const std::string& field,
             const char* stem = "03-door") {
  CAPTURE(field);
  auto d = parse(text, stem);
  REQUIRE_FALSE(d.has_value());
  CHECK(d.error().message.find(field) != std::string::npos);
  CHECK(d.error().message.find(stem) != std::string::npos);
}
std::string replaceOnce(std::string s, const std::string& a, const std::string& b) {
  const auto at = s.find(a);
  REQUIRE(at != std::string::npos);
  return s.replace(at, a.size(), b);
}
}  // namespace

TEST_CASE("a valid lesson file parses with its defaults", "[unit][io][tutorial]") {
  auto d = parse(kHead + kStep);
  REQUIRE(d.has_value());
  CHECK(d->id == "door");
  CHECK(d->variant == "cylinder");
  CHECK(d->targetSeconds == 35);
  CHECK(d->hintAfter == std::array<int, 3>{10, 20, 30});
  CHECK_FALSE(d->view.flat);
  CHECK(d->view.camera == "off");
  CHECK(d->view.axes == "initial");
  REQUIRE(d->steps.size() == 1);
  CHECK(d->steps[0].goal == io::TutorGoal::Capture);
  CHECK(d->steps[0].cell == "h4");
  CHECK(d->steps[0].hint == "The stripes mark the joined edges.");
}

TEST_CASE("a lesson file is refused with the field named", "[unit][io][tutorial]") {
  SECTION("missing key") {
    refuses(replaceOnce(kHead, "title = \"The edge is a door\"\n", "") + kStep, "title");
  }
  SECTION("bad schema") {
    refuses(replaceOnce(kHead, "schema = 1", "schema = 2") + kStep, "schema");
  }
  SECTION("id and file name disagree") {
    refuses(kHead + kStep, "id", "03-window");
  }
  SECTION("unknown key") {
    refuses(kHead + "colour = 3\n" + kStep, "colour");
  }
  SECTION("no steps") {
    refuses(kHead, "step");
  }
  SECTION("five steps") {
    std::string s = kHead;
    for (int i = 0; i < 4; ++i)
      s += "\n[[step]]\ntext = \"Press it.\"\ngoal = \"press\"\ncontrol = \"ADJ\"\n";
    s += kStep;
    refuses(s, "step");
  }
  SECTION("two move steps") {
    refuses(kHead + kStep + kStep, "step");
  }
  SECTION("move step not last") {
    refuses(kHead + kStep +
                "\n[[step]]\ntext = \"Press it.\"\ngoal = \"press\"\ncontrol = \"ADJ\"\n",
            "step");
  }
  SECTION("play with another step") {
    refuses(kHead +
                "\n[[step]]\ntext = \"Press it.\"\ngoal = \"press\"\ncontrol = \"ADJ\"\n"
                "\n[[step]]\ntext = \"Play.\"\ngoal = \"play\"\nplies = 16\nopponent = "
                "\"engine:1\"\n",
            "play");
  }
  SECTION("three sentences") {
    refuses(kHead + replaceOnce(kStep, "Take the knight.", "One. Two. Three."), "text");
  }
  SECTION("161 characters") {
    refuses(kHead + replaceOnce(kStep, "Take the knight.", std::string(161, 'a')),
            "text");
    CHECK(parse(kHead + replaceOnce(kStep, "Take the knight.", std::string(160, 'a')))
              .has_value());
  }
  SECTION("decreasing hint_after") {
    refuses(replaceOnce(kHead, "target_seconds = 35",
                        "target_seconds = 35\nhint_after = [10, 30, 20]") +
                kStep,
            "hint_after");
  }
  SECTION("goal needs its data") {
    refuses(kHead + "\n[[step]]\ntext = \"Go.\"\ngoal = \"reach\"\n", "cell");
    refuses(kHead + "\n[[step]]\ntext = \"Go.\"\ngoal = \"move\"\n", "moves");
    refuses(kHead + "\n[[step]]\ntext = \"Go.\"\ngoal = \"press\"\ncontrol = \"FLY\"\n",
            "control");
    refuses(kHead + "\n[[step]]\ntext = \"Go.\"\ngoal = \"nonsense\"\n", "goal");
  }
  SECTION("target_seconds out of range") {
    refuses(replaceOnce(kHead, "target_seconds = 35", "target_seconds = 5") + kStep,
            "target_seconds");
  }
}

TEST_CASE("the shipped lessons parse and load in order", "[unit][io][tutorial]") {
  const auto dir = test::repoRoot() / "assets/tutorial/levels";
  const auto all = io::loadTutorialLevels(dir);
  REQUIRE(all.size() >= 2);
  for (const auto& l : all) {
    INFO(l.file.string() << ": " << l.error);
    CHECK(l.doc.has_value());
  }
  CHECK(all[0].doc->id == "pick-up");
  CHECK(all[1].doc->id == "mate");
}

TEST_CASE("a broken lesson file stays in the list with its error",
          "[unit][io][tutorial]") {
  const auto dir = std::filesystem::temp_directory_path() / "cb_tutorial_doc_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  {
    std::ofstream(dir / "01-door.toml") << kHead << kStep;
  }
  {
    std::ofstream(dir / "02-broken.toml") << "schema = 1\n";
  }
  const auto all = io::loadTutorialLevels(dir);
  REQUIRE(all.size() == 2);
  CHECK(all[0].doc.has_value());
  CHECK_FALSE(all[1].doc.has_value());
  CHECK_FALSE(all[1].error.empty());
  std::filesystem::remove_all(dir);
}
