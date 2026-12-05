// SPDX-License-Identifier: GPL-3.0-or-later
//
// The file/rank coordinate labels, and where they are allowed to appear (M17.21 label
// revision).
//
// They are text projected through the camera, and they read badly in any 3-D view: a
// letter skews, overlaps its neighbour, or goes nearly edge-on. The decision to show them
// is one predicate, so it is pinned here rather than left implicit inside `buildGameHud`.
#include <catch2/catch_test_macros.hpp>

#ifdef CB_HAVE_IMGUI

#include <string>

#include "app/session.hpp"
#include "io/tutorial_doc.hpp"
#include "render/overture_scene.hpp"
#include "render/ui.hpp"
#include "view/adjacent.hpp"
#include "support/variants.hpp"

using namespace cb;
using namespace cb::render;

TEST_CASE("the ledger numbers each pair and stands both moves in one column (M27 item 5)",
          "[render][ledger]") {
  const std::string white = ledgerRowText(0, "e4"), black = ledgerRowText(1, "e5");
  CHECK(white == "  1.  e4");
  CHECK(black == "  1.. e5");
  CHECK(white.find("e4") == black.find("e5"));
  // The next pair is numbered 2, and a three-digit number still leaves the moves aligned.
  CHECK(ledgerRowText(2, "Nf3") == "  2.  Nf3");
  CHECK(ledgerRowText(3, "Nc6") == "  2.. Nc6");
  CHECK(ledgerRowText(198, "Qxh8+").find("Qxh8+") ==
        ledgerRowText(199, "Qxh8+").find("Qxh8+"));
  CHECK(ledgerRowText(198, "x") == "100.  x");
  // Every digit has the same width in the ledger's mono face, so no row is wider than
  // another with the same number of characters; the column the moves start in is fixed.
  for (std::size_t ply = 0; ply < 400; ++ply) CHECK(ledgerRowText(ply, "m").size() == 7);
}

TEST_CASE("the public menu omits unfinished entries and renumbers the remaining rows",
          "[render][dev-overlay]") {
  for (bool dev : {false, true}) {
    const auto entries = mainMenuEntries(dev);
    const std::vector<std::string> expected =
        dev ? std::vector<std::string>{"New game", "Watch a game", "Watch trailer",
                                       "Continue", "Multiplayer",  "Tutorial",
                                       "Editor",   "Settings",     "Quit"}
            : std::vector<std::string>{"New game", "Watch a game", "Watch trailer",
                                       "Tutorial", "Editor",       "Settings",
                                       "Quit"};
    REQUIRE(entries.size() == expected.size());
    for (std::size_t i = 0; i < entries.size(); ++i) {
      CHECK(entries[i].label == expected[i]);
      CHECK(entries[i].index == static_cast<int>(i + 1));
      CHECK(entries[i].enabled ==
            (expected[i] != "Continue" && expected[i] != "Multiplayer"));
    }
  }
}

TEST_CASE("coordinate labels are drawn only in the flat 2-D view", "[render]") {
  app::Settings settings;
  auto session = app::Session::create(test::loadVariant("standard"));
  REQUIRE(session.has_value());
  app::Session& s = **session;

  // The one place they belong: flat, orthographic, two dimensions.
  settings.showCoordinates = true;
  s.setFlatView(true);
  CHECK(coordinateLabelsShown(settings, s));

  // Off the flat 2-D projection - the ordinary solid board and the shape view alike -
  // the camera-projected text is dropped.
  s.setFlatView(false);
  CHECK_FALSE(coordinateLabelsShown(settings, s));

  // The player's toggle still owns them.
  s.setFlatView(true);
  settings.showCoordinates = false;
  CHECK_FALSE(coordinateLabelsShown(settings, s));

  // And they are 2-D only, however flat the view.
  settings.showCoordinates = true;
  auto cube = app::Session::create(test::loadVariant("cube5"));
  REQUIRE(cube.has_value());
  (**cube).setFlatView(true);
  CHECK_FALSE(coordinateLabelsShown(settings, **cube));
}

TEST_CASE(
    "the ADJ button is offered only where there are neighbours, and greyed on the shape",
    "[render]") {
  // M22.3. Offered exactly where `adjacentCopies` is non-empty; lit while the switch is
  // on; live in 2D and 3D; greyed only while the shape stands in for the board.
  app::Settings settings;
  settings.showAdjacent = false;
  {
    const AdjacentButton b = adjacentButton(settings, false, true, false);
    CHECK_FALSE(b.offered);
  }
  {
    const AdjacentButton b = adjacentButton(settings, false, false, true);
    CHECK(b.offered);
    CHECK(b.enabled);
    CHECK_FALSE(b.lit);
  }
  settings.showAdjacent = true;
  for (bool flat : {false, true}) {
    const AdjacentButton b = adjacentButton(settings, flat, false, true);
    CHECK(b.enabled);
    CHECK(b.lit);
  }
  // The shape on a variant that has one (and not flat): greyed, and not lit - the
  // switch is ignored there (`view::adjacentDrawn`).
  settings.geometryView = true;
  {
    const AdjacentButton b = adjacentButton(settings, false, true, true);
    CHECK(b.offered);
    CHECK_FALSE(b.enabled);
    CHECK_FALSE(b.lit);
  }
  // Flat wins over the shape, so the tiling is live again there.
  {
    const AdjacentButton b = adjacentButton(settings, true, true, true);
    CHECK(b.enabled);
    CHECK(b.lit);
  }
}

TEST_CASE("every control a lesson asks the player to press is offered on its variant (M31.4)",
          "[render][tutorial]") {
  const auto levels = io::loadTutorialLevels(test::repoRoot() / "assets/tutorial/levels");
  REQUIRE(levels.size() >= 10);
  int pressed = 0;
  for (const io::LoadedLevel& lv : levels) {
    REQUIRE(lv.doc.has_value());
    const VariantSpec v = test::loadVariant(lv.doc->variant);
    app::Settings settings;
    // The lesson's own starting view: the control is not yet pressed, and not flat.
    settings.showAdjacent = lv.doc->view.adjacent;
    settings.geometryView = lv.doc->view.shape;
    const bool copies =
        !view::adjacentCopies(v, view::ViewConfig::forBoard(v.dims), view::kAdjacentRings).empty();
    for (const io::TutorialStep& step : lv.doc->steps) {
      if (step.goal != io::TutorGoal::Press) continue;
      INFO(lv.doc->id << " presses " << step.control);
      ++pressed;
      if (step.control == "ADJ") {
        const AdjacentButton b = adjacentButton(settings, false, hasPlaySurface(v), copies);
        CHECK(b.offered);
        CHECK(b.enabled);
        CHECK_FALSE(b.lit);
      } else if (step.control == "SHAPE" || step.control == "CAMERA") {
        // CAMERA is offered only while SHAPE is on, so the lesson's variant needs a surface.
        CHECK(hasPlaySurface(v));
      } else if (step.control == "AXES" || step.control == "INITIAL") {
        CHECK(v.dims.dims() > 2);  // the dock draws AXES only when there is a third axis
      }
    }
  }
  CHECK(pressed >= 6);
}

TEST_CASE("the 2D/3D button is re-purposed on the shape view", "[render]") {
  // Off the shape view it is the original flat/solid board toggle, with its original
  // enabled state - exactly as before M17.25. On a shape that actually exists the old
  // flat meaning is dead (a shape has no 2D board), so the button becomes live again and
  // names the piece style instead. A board with `geometryView` but no surface must not
  // move.
  app::Settings settings;

  settings.geometryView = false;
  settings.flatView = true;
  {
    const ViewModeButton b = viewModeButton(settings, true, false);
    CHECK(std::string(b.label) == "2D");
    CHECK(b.enabled);
    CHECK_FALSE(b.pieceStyle);
  }
  settings.flatView = false;
  {
    const ViewModeButton b = viewModeButton(settings, false, false);
    CHECK(std::string(b.label) == "3D");
    CHECK(b.enabled);
    CHECK_FALSE(b.pieceStyle);
  }

  // Reported directly: `geometryView` left on from a *different*, glued variant (SHAPE
  // has no way to turn itself off on a plain switch to e.g. standard or cube5) must not
  // disable the board toggle there - there is no surface for it to have any effect on,
  // so disabling it serves no purpose and only breaks the ordinary flat/solid toggle on
  // every variant without a shape. Live, and still the plain board meaning, not the
  // piece-style one - `surfaceAvailable` is false, so the first branch cannot fire.
  settings.geometryView = true;
  {
    const ViewModeButton b = viewModeButton(settings, false, false);
    CHECK(std::string(b.label) == "3D");
    CHECK(b.enabled);
    CHECK_FALSE(b.pieceStyle);
  }

  // The real shape view: live, and naming the piece style.
  settings.shapePieceCylinders = false;
  {
    const ViewModeButton b = viewModeButton(settings, false, true);
    CHECK(std::string(b.label) == "3D");
    CHECK(b.enabled);  // live on the shape view, where it used to be greyed out
    CHECK(b.pieceStyle);
  }
  settings.shapePieceCylinders = true;
  {
    const ViewModeButton b = viewModeButton(settings, false, true);
    CHECK(std::string(b.label) == "2D");
    CHECK(b.enabled);
    CHECK(b.pieceStyle);
  }
  // Flat wins over the shape, so there the board toggle is in charge - and live, because
  // it is the only way back: SHAPE is greyed in 2D, so a greyed toggle too was a dead
  // end.
  {
    const ViewModeButton b = viewModeButton(settings, true, true);
    CHECK(std::string(b.label) == "2D");
    CHECK(b.enabled);
    CHECK_FALSE(b.pieceStyle);
  }
}

#endif  // CB_HAVE_IMGUI

#ifdef CB_HAVE_IMGUI
TEST_CASE("editor projector picking follows visible depth and rejects collapsed quads",
          "[render][implant][neural]") {
  const std::array<ImVec2, 4> square{{{10, 10}, {30, 10}, {30, 30}, {10, 30}}};
  std::vector<EditorPickQuad> quads{{square, 0, 10, true},
                                    {square, 1, 5, true},
                                    {square, 2, 1, false},
                                    {{}, 3, .1f, true}};
  CHECK(pickEditorPreview(quads, {20, 20}) == 1);
  quads[1].visible = false;
  CHECK(pickEditorPreview(quads, {20, 20}) == 0);
  CHECK_FALSE(pickEditorPreview(quads, {31, 20}));
  CHECK_FALSE(pickEditorPreview({}, {20, 20}));
}
#endif
