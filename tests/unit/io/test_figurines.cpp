// SPDX-License-Identifier: GPL-3.0-or-later
//
// The shipped figurines (M28): every file under assets/pieces loads through the body
// loader, validates, carries the figurine fields the generator promises, and round-trips
// through the designer's TOML form without change.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>
#include <sstream>
#include <string>

#include "io/figurines.hpp"
#include "io/model_toml.hpp"
#include "io/variant_toml.hpp"

using namespace cb;
using namespace cb::io;

namespace {
const std::filesystem::path kPieces =
    std::filesystem::path(CB_SOURCE_DIR) / "assets/pieces";
const std::set<std::string> kArchetypes = {"dome",  "wedge",    "spire", "tower",
                                           "crown", "monolith", "horn",  "chevron"};
}  // namespace

TEST_CASE("the shipped figurines load, one per sculptural archetype",
          "[unit][io][figurines]") {
  const auto loaded = loadFigurines(kPieces);
  REQUIRE(loaded.has_value());
  std::set<std::string> names;
  for (const Figurine& f : *loaded) names.insert(f.name);
  CHECK(names == kArchetypes);
  CHECK(std::is_sorted(
      loaded->begin(), loaded->end(),
      [](const Figurine& a, const Figurine& b) { return a.name < b.name; }));
}

TEST_CASE("every figurine is smooth, finely swept and validates",
          "[unit][io][figurines]") {
  const auto loaded = loadFigurines(kPieces);
  REQUIRE(loaded.has_value());
  for (const Figurine& f : *loaded) {
    INFO(f.name);
    CHECK(f.body.smooth);
    CHECK(f.body.segments >= 48);
    CHECK(f.body.scale >= 600);
    CHECK(f.body.scale <= 1200);
    CHECK(assets::validate(f.body).has_value());
    // The foot sits on the board and the piece fills its box top to bottom.
    int top = 0;
    int lowest = 1000;
    for (const auto& p : f.body.profile.points) {
      top = std::max<int>(top, p.y);
      lowest = std::min<int>(lowest, p.y);
    }
    for (const auto& e : f.body.elements)
      for (const auto& p : e.outline.points) top = std::max<int>(top, e.height + p.y);
    CHECK(lowest == 0);
    CHECK(top == 1000);
  }
}

TEST_CASE("a figurine round-trips through the designer's TOML form unchanged",
          "[unit][io][figurines]") {
  const auto loaded = loadFigurines(kPieces);
  REQUIRE(loaded.has_value());
  for (const Figurine& f : *loaded) {
    INFO(f.name);
    const toml::table saved = bodyToToml(f.body);
    std::ostringstream text;
    text << saved;
    const auto again = parseFigurine(text.str(), f.name);
    REQUIRE(again.has_value());
    CHECK(again->body == f.body);
    CHECK(again->name == f.name);  // the stem names a file that states no name
  }
}

TEST_CASE("a missing figurine directory is an empty set, a broken file an error",
          "[unit][io][figurines]") {
  const auto none = loadFigurines(kPieces / "nowhere");
  REQUIRE(none.has_value());
  CHECK(none->empty());
  CHECK_FALSE(parseFigurine("segments = [", "bad").has_value());
  // A body that does not validate is refused: this one's foot floats above the board.
  CHECK_FALSE(parseFigurine(R"(name = "x"
profile = [[0, 100], [300, 100], [0, 500]]
)",
                            "x")
                  .has_value());
  const auto named = parseFigurine(R"(profile = [[0, 0], [300, 0], [0, 500]]
)",
                                   "stem");
  REQUIRE(named.has_value());
  CHECK(named->name == "stem");
}

TEST_CASE("the designer fixture carries the shipped knight body, field for field (M28b)",
          "[unit][io][figurines]") {
  // `tests/data/variants/figurine_body.toml` is what `ctest gui-figurines` opens in the
  // designer's BODY tab: a knight whose `[piece.body]` is the shipped wedge figurine. The
  // designer opens a piece on its authored body, so the capture shows a figurine only if
  // the fixture's body *is* the figurine - every M28 field (scale, smooth, round, the
  // mirrored elements) included. A regenerated wedge makes this fail until the fixture
  // is refreshed from assets/pieces/wedge.toml.
  const auto loaded = loadFigurines(kPieces);
  REQUIRE(loaded.has_value());
  const auto wedge = std::find_if(loaded->begin(), loaded->end(),
                                  [](const Figurine& f) { return f.name == "wedge"; });
  REQUIRE(wedge != loaded->end());
  const auto v = loadVariantFile(std::filesystem::path(CB_SOURCE_DIR) /
                                 "tests/data/variants/figurine_body.toml");
  REQUIRE(v.has_value());
  const PieceTypeId knight = v->findPiece("knight");
  REQUIRE(knight != kNoPiece);
  REQUIRE(v->pieces[knight].body.has_value());
  CHECK(*v->pieces[knight].body == wedge->body);
  CHECK(v->pieces[knight].body->smooth);
  CHECK(v->pieces[knight].body->scale == 880);
  CHECK(v->pieces[knight].body->elements.size() == wedge->body.elements.size());
}
