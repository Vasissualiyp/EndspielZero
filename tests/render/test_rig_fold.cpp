// SPDX-License-Identifier: GPL-3.0-or-later
//
// M26.2: a board that is going home folds its views first - the tiled view's copies and
// the shape view's sheet leave by their own animations - and only then does the board
// shut down and the gantry move. With neither on, the leave takes exactly as long as it
// did before.
#include <algorithm>
#include <cmath>
#include <memory>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#ifdef CB_HAVE_VULKAN
#include <SDL3/SDL.h>

#include "app/shell.hpp"
#include "render/ui.hpp"
#include "render/vulkan_context.hpp"
#include "support/variants.hpp"
#include "view/adjacent.hpp"
#include "view/morph.hpp"
#include "view/rig_deploy.hpp"
#include "view/theme.hpp"

using namespace cb;
using Catch::Approx;

namespace {

struct Harness {
  SDL_Window* window{nullptr};
  std::unique_ptr<render::VulkanContext> ctx;
  std::unique_ptr<render::Ui> ui;
  std::unique_ptr<app::Shell> shell;

  explicit Harness(const char* variant = "torus") {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("rig fold", 960, 540, SDL_WINDOW_HIDDEN);
    REQUIRE(window);
    auto context = render::VulkanContext::create();
    REQUIRE(context);
    ctx = std::make_unique<render::VulkanContext>(std::move(*context));
    auto made = render::Ui::create(*ctx, window, view::Theme::manifold());
    REQUIRE(made);
    ui = std::move(*made);
    shell = app::Shell::create({"standard", "torus"}, {});
    REQUIRE(shell);
    shell->dismissWelcome();
    shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
      return test::loadVariant(name);
    });
    REQUIRE(shell->startGame(variant));
    ui->setPresentationIntensity(1.0f);
  }
  ~Harness() {
    ui.reset();
    ctx.reset();
    if (window != nullptr) SDL_DestroyWindow(window);
    SDL_Quit();
  }
  Harness(const Harness&) = delete;
  Harness& operator=(const Harness&) = delete;

  void frame(float age) {
    ui->setRigMoves(true, view::deployLastLock(1), app::kStowShutdownSeconds,
                    view::stowTravelSeconds(1));
    ui->pinTransitionAge(age);
    ui->tick(0);
    ui->newFrame();
    (void)ui->build(*shell, 60);
    ui->endFrame();
  }
  /// The front end's own per-frame ease of the two views (`main.cpp`'s loop), for the
  /// frame after the one just built. `wasOn` tracks the tiled view's switch as that loop
  /// does.
  static void ease(app::Settings& s, bool& wasOn, float dt) {
    s.geometryFormed = view::advanceFormMorph(
        s.geometryFormed, s.geometryView ? 1.f : 0.f, dt, s.geometryFormSpeed);
    const view::AdjacentReveal r =
        view::advanceAdjacentReveal({s.adjacentFormed, s.adjacentLeaving, wasOn},
                                    s.showAdjacent, dt, s.geometryFormSpeed);
    s.adjacentFormed = r.formed;
    s.adjacentLeaving = r.leaving;
    wasOn = r.wasOn;
  }
};

constexpr float kDt = 1.0f / 60.0f;

float leaveTotal(float fold) {
  return fold + app::kStowShutdownSeconds +
         std::max(view::stowTravelSeconds(1), app::kStowFlightMinSeconds) +
         app::kStowMenuSeconds;
}

}  // namespace

TEST_CASE("a leave folds SHAPE before the shutdown and the slabs (M26.2)",
          "[render][rig][fold]") {
  Harness h;
  app::Settings& s = h.shell->settings();
  s.geometryView = true;
  s.geometryFormed = 1.0f;
  h.shell->previewTransition(app::Screen::Game, app::Screen::MainMenu);

  const float fold = view::stowFoldSeconds(true, false, s.geometryFormSpeed);
  REQUIRE(fold == Approx(view::kRigUnformSeconds));
  bool wasOn = s.showAdjacent;
  const float total = leaveTotal(fold);
  float firstShutdown = -1.0f;
  for (int i = 0; i <= static_cast<int>(total * 60) + 2; ++i) {
    const float age = static_cast<float>(i) * kDt;
    CAPTURE(age);
    h.frame(age);
    const auto move = h.ui->rigMove();
    REQUIRE(move);
    CHECK(move->fold == Approx(fold));
    CHECK(move->shutdown == Approx(fold + app::kStowShutdownSeconds));
    CHECK(move->lock == Approx(move->shutdown + std::max(view::stowTravelSeconds(1),
                                                         app::kStowFlightMinSeconds)));
    CHECK(move->total == Approx(total));
    // The views are switched off at the one place the stow is requested, so their own
    // animations can play before anything else moves.
    CHECK_FALSE(s.showAdjacent);
    CHECK_FALSE(s.geometryView);
    // The board stays lit until the fold has finished; then the shutdown runs.
    const auto progress = view::stowShutdownProgress(age, move->fold, move->shutdown,
                                                     app::kStowShutdownSeconds);
    if (age < move->fold) {
      CHECK_FALSE(progress.has_value());
    } else {
      if (firstShutdown < 0.0f) firstShutdown = age;
      REQUIRE(progress.has_value());
      // M25.3's gate still says flat before any slab leaves, and M26.2's fold has
      // finished the shape by this frame.
      CHECK(view::stowFormGate(age, 1.0f) == 0.0f);
      CHECK(s.geometryFormed == 0.0f);
      CHECK(s.adjacentFormed == 0.0f);
      CHECK_FALSE(s.adjacentLeaving);
    }
    Harness::ease(s, wasOn, kDt);
  }
  // The fold really was played, not skipped: the shutdown begins at the fold, not before.
  REQUIRE(firstShutdown > 0.0f);
  CHECK(firstShutdown == Approx(fold).margin(kDt));
}

TEST_CASE("a leave folds the tiled view before the shutdown and the slabs (M26.2)",
          "[render][rig][fold]") {
  Harness h;
  app::Settings& s = h.shell->settings();
  s.showAdjacent = true;
  s.adjacentFormed = 1.0f;
  h.shell->previewTransition(app::Screen::Game, app::Screen::MainMenu);

  const float fold = view::stowFoldSeconds(false, true, s.geometryFormSpeed);
  REQUIRE(fold == Approx(view::adjacentLeaveSeconds(s.geometryFormSpeed)));
  bool wasOn = s.showAdjacent;
  const float total = leaveTotal(fold);
  float firstShutdown = -1.0f;
  for (int i = 0; i <= static_cast<int>(total * 60) + 2; ++i) {
    const float age = static_cast<float>(i) * kDt;
    CAPTURE(age);
    h.frame(age);
    const auto move = h.ui->rigMove();
    REQUIRE(move);
    CHECK(move->fold == Approx(fold));
    CHECK(move->shutdown == Approx(fold + app::kStowShutdownSeconds));
    CHECK(move->total == Approx(total));
    CHECK_FALSE(s.showAdjacent);
    const auto progress = view::stowShutdownProgress(age, move->fold, move->shutdown,
                                                     app::kStowShutdownSeconds);
    if (age < move->fold) {
      CHECK_FALSE(progress.has_value());
    } else {
      if (firstShutdown < 0.0f) firstShutdown = age;
      REQUIRE(progress.has_value());
      // The copies' reveal reaches zero inside the fold: by the first shutdown frame
      // they are gone and their leave is over.
      CHECK(s.adjacentFormed == 0.0f);
      CHECK_FALSE(s.adjacentLeaving);
      CHECK(s.geometryFormed == 0.0f);
    }
    Harness::ease(s, wasOn, kDt);
  }
  REQUIRE(firstShutdown > 0.0f);
  CHECK(firstShutdown == Approx(fold).margin(kDt));
}

TEST_CASE("a leave with nothing to fold takes exactly as long as before (M26.2)",
          "[render][rig][fold]") {
  Harness h;
  app::Settings& s = h.shell->settings();
  s.geometryView = false;
  s.geometryFormed = 0.0f;
  s.showAdjacent = false;
  s.adjacentFormed = 0.0f;
  h.shell->previewTransition(app::Screen::Game, app::Screen::MainMenu);
  h.frame(0.0f);
  const auto move = h.ui->rigMove();
  REQUIRE(move);
  CHECK(move->fold == 0.0f);
  CHECK(move->shutdown == Approx(app::kStowShutdownSeconds));
  CHECK(move->total == Approx(leaveTotal(0.0f)));
  // No fold means the shutdown is already running on its first frame.
  const auto progress = view::stowShutdownProgress(0.0f, move->fold, move->shutdown,
                                                   app::kStowShutdownSeconds);
  REQUIRE(progress.has_value());
  CHECK(*progress == 0.0f);
}

TEST_CASE("a switch on a board with no neighbours folds nothing (M26.2)",
          "[render][rig][fold]") {
  // `standard` has no glued face, so the ADJ switch (the console can set it) has nothing
  // to leave: the stow must not grow a fold for a picture that was never drawn.
  Harness h("standard");
  app::Settings& s = h.shell->settings();
  s.showAdjacent = true;
  s.adjacentFormed = 1.0f;
  h.shell->previewTransition(app::Screen::Game, app::Screen::MainMenu);
  h.frame(0.0f);
  const auto move = h.ui->rigMove();
  REQUIRE(move);
  CHECK(move->fold == 0.0f);
  CHECK(move->total == Approx(leaveTotal(0.0f)));
}

#endif  // CB_HAVE_VULKAN
