// SPDX-License-Identifier: GPL-3.0-or-later
//
// The icon set file for the in-game controls (M29): a TOML document of named icons,
// each a list of paths in a tiny SVG-like language on the 24-grid. The parser turns the
// path strings into commands here, so a typo in the data is a load-time message naming
// the icon, never a blank button.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>

#include "io/icon_set.hpp"

using namespace cb;
using Catch::Approx;

namespace {
const std::string minimal = R"(version = 1
grid = 24
safe = 2
stroke = 2
detail = 1.25
radius = 2

[[icon]]
name = "menu"
title = "Menu"
paths = [
  { d = "M 4.5 7 L 19.5 7" },
  { d = "M 4.5 12 L 19.5 12", w = "detail" },
]

[[icon]]
name = "adjacent"
title = "Tiled view"
nudge = [1, 0]
paths = [
  { d = "M 4 4 L 20 4 L 20 20 L 4 20 Z" },
  { d = "A 12 12 8 8 90 270 Z", fill = true, when = "lit" },
  { d = "D 12 12 1.5", a = 0.35, when = "idle" },
  { d = "M 3 12 Q 12 3.5 21 12 C 1 2 3 4 5 6", fill = true },
]
)";
}  // namespace

TEST_CASE("icon set fields, defaults and path commands", "[unit][io][icons]") {
  const auto set = io::parseIconSet(minimal, "controls.toml");
  REQUIRE(set.has_value());
  CHECK(set->grid == 24);
  CHECK(set->safe == 2.0f);
  CHECK(set->stroke == 2.0f);
  CHECK(set->detail == 1.25f);
  CHECK(set->radius == 2.0f);
  REQUIRE(set->icons.size() == 2);

  const io::IconDoc& menu = set->icons[0];
  CHECK(menu.name == "menu");
  CHECK(menu.title == "Menu");
  CHECK(menu.nudge == std::array<float, 2>{0, 0});
  REQUIRE(menu.paths.size() == 2);
  CHECK(menu.paths[0].weight == io::IconWeight::Stroke);
  CHECK(menu.paths[1].weight == io::IconWeight::Detail);
  CHECK_FALSE(menu.paths[0].fill);
  CHECK(menu.paths[0].when == io::IconWhen::Always);
  CHECK(menu.paths[0].alpha == 1.0f);
  REQUIRE(menu.paths[0].commands.size() == 2);
  CHECK(menu.paths[0].commands[0].op == 'M');
  CHECK(menu.paths[0].commands[0].count == 2);
  CHECK(menu.paths[0].commands[0].v[0] == 4.5f);
  CHECK(menu.paths[0].commands[0].v[1] == 7.0f);
  CHECK(menu.paths[0].commands[1].op == 'L');
  CHECK(menu.paths[0].commands[1].v[0] == 19.5f);

  const io::IconDoc& adj = set->icons[1];
  CHECK(adj.nudge == std::array<float, 2>{1, 0});
  REQUIRE(adj.paths.size() == 4);
  // A closed square: M, three L, Z.
  CHECK(adj.paths[0].commands.size() == 5);
  CHECK(adj.paths[0].commands.back().op == 'Z');
  CHECK(adj.paths[0].commands.back().count == 0);
  // The arc: six numbers, filled, lit only.
  REQUIRE(adj.paths[1].commands.size() == 2);
  CHECK(adj.paths[1].commands[0].op == 'A');
  CHECK(adj.paths[1].commands[0].count == 6);
  CHECK(adj.paths[1].commands[0].v[4] == 90.0f);
  CHECK(adj.paths[1].commands[0].v[5] == 270.0f);
  CHECK(adj.paths[1].fill);
  CHECK(adj.paths[1].when == io::IconWhen::Lit);
  // The dot: three numbers, translucent, idle only.
  CHECK(adj.paths[2].commands[0].op == 'D');
  CHECK(adj.paths[2].commands[0].count == 3);
  CHECK(adj.paths[2].alpha == Approx(0.35f));
  CHECK(adj.paths[2].when == io::IconWhen::Idle);
  // Curves carry four and six numbers.
  CHECK(adj.paths[3].commands[1].op == 'Q');
  CHECK(adj.paths[3].commands[1].count == 4);
  CHECK(adj.paths[3].commands[2].op == 'C');
  CHECK(adj.paths[3].commands[2].count == 6);

  CHECK(set->find("menu") == &menu);
  CHECK(set->find("absent") == nullptr);
}

TEST_CASE("icon set diagnoses authoring errors by icon", "[unit][io][icons]") {
  for (const auto& [from, to, mention] :
       std::vector<std::tuple<std::string, std::string, std::string>>{
           {"version = 1", "version = 2", "version"},
           {R"(d = "M 4.5 7 L 19.5 7")", R"(d = "M 4.5 7 X 19.5 7")", "menu"},
           {R"(d = "M 4.5 7 L 19.5 7")", R"(d = "M 4.5 7 L 19.5")", "menu"},
           {R"(d = "M 4.5 7 L 19.5 7")", R"(d = "L 4.5 7")", "menu"},
           {R"(w = "detail")", R"(w = "bold")", "menu"},
           {R"(when = "lit")", R"(when = "sometimes")", "adjacent"},
           {R"(name = "adjacent")", R"(name = "menu")", "menu"},
           {R"(name = "adjacent")", R"(nam = "adjacent")", "name"},
       }) {
    std::string text = minimal;
    const auto at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    const auto set = io::parseIconSet(text, "controls.toml");
    CAPTURE(to);
    REQUIRE_FALSE(set.has_value());
    CHECK(set.error().message.find(mention) != std::string::npos);
  }
}

TEST_CASE("the shipped icon set loads and names every in-game control",
          "[unit][io][icons]") {
  const auto set = io::loadIconSet(std::filesystem::path(CB_SOURCE_DIR) /
                                   "assets/icons/controls.toml");
  REQUIRE(set.has_value());
  for (const char* name :
       {"undo",         "reset",        "axes",     "initial", "view-flat", "view-solid",
        "pieces-flat",  "pieces-solid", "adjacent", "shape",   "camera",    "invert",
        "ghost",        "noclip",       "upright",  "tilt",    "menu",      "step-back",
        "step-forward", "exit-review",  "stop",     "restart", "play",      "pause",
        "render",       "review",       "close",    "resign",  "draw"}) {
    CAPTURE(name);
    const io::IconDoc* icon = set->find(name);
    REQUIRE(icon != nullptr);
    CHECK_FALSE(icon->title.empty());
    CHECK_FALSE(icon->paths.empty());
  }
  // A missing file is a message, not a crash: the interface falls back to words.
  CHECK_FALSE(io::loadIconSet("/nonexistent/controls.toml").has_value());
}
