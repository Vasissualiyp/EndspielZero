// SPDX-License-Identifier: GPL-3.0-or-later
//
// The TOML spelling of a piece body (M7.3), and the M28 figurine fields: a file written
// before them reads with the old meaning, a default model writes none of them, and what
// the designer saves is what the loader reads back.
#include <catch2/catch_test_macros.hpp>

#include <sstream>

#include "io/model_toml.hpp"

using namespace cb;
using namespace cb::assets;

TEST_CASE("a body round-trips through its TOML form with the figurine fields",
          "[unit][io][figurines]") {
  PieceModel m = archetypeModel("wedge");
  m.scale = 1180;
  m.smooth = true;
  m.segments = 48;
  m.elements[0].round = 450;
  const toml::table t = bodyToToml(m);
  const auto back = bodyFromToml(t);
  REQUIRE(back.has_value());
  CHECK(*back == m);
  // And through text, which is what a file is.
  std::ostringstream text;
  text << t;
  const toml::table parsed = toml::parse(text.str());
  const auto again = bodyFromToml(parsed);
  REQUIRE(again.has_value());
  CHECK(*again == m);
}

TEST_CASE("a pre-M28 body table reads with the old meaning", "[unit][io][figurines]") {
  const toml::table old = toml::parse(R"(
segments = 20
symmetry = "mirror"
k = 2
profile = [[0, 0], [360, 0], [330, 100], [0, 520]]
[[element]]
outline = [[0, 0], [250, 90], [300, 300], [120, 420], [-120, 380], [-60, 180]]
radius = 0
height = 480
thickness = 120
)");
  const auto m = bodyFromToml(old);
  REQUIRE(m.has_value());
  CHECK(m->scale == 1000);
  CHECK_FALSE(m->smooth);
  REQUIRE(m->elements.size() == 1);
  CHECK(m->elements[0].round == 0);
}

TEST_CASE("a default body writes none of the figurine keys", "[unit][io][figurines]") {
  const toml::table t = bodyToToml(archetypeModel("tower"));
  CHECK_FALSE(t.contains("scale"));
  CHECK_FALSE(t.contains("smooth"));
  const auto* elems = t["element"].as_array();
  REQUIRE(elems != nullptr);
  REQUIRE(elems->size() == 1);
  CHECK_FALSE(elems->front().as_table()->contains("round"));
}
