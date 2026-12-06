// SPDX-License-Identifier: GPL-3.0-or-later
// Renders real frames on a real device and asserts on the pixels.
//
// The reason this is possible at all is that the renderer is headless by construction:
// no window, no surface, no display server. A validation-layer message is a failing
// test, not console noise - which is the only way a Vulkan renderer stays correct.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#ifdef CB_HAVE_VULKAN

#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "app/session.hpp"
#include "app/shell.hpp"
#include "io/fen.hpp"
#include "io/notation.hpp"
#include "io/tutorial_doc.hpp"
#include "render/board_renderer.hpp"
#include "render/offscreen_target.hpp"
#include "render/panel_response.hpp"
#include "render/piece_icon.hpp"
#include "render/vulkan_context.hpp"
#ifdef CB_HAVE_IMGUI
#include <SDL3/SDL.h>
#include <imgui_internal.h>

#include "render/hud_layout.hpp"
#include "render/overture_scene.hpp"  // derivedSurfaceAt, for the geometry view (M17)
#include "render/play_surface.hpp"
#include "render/ui.hpp"
#include "render/ui_widgets.hpp"
#endif
#include "support/variants.hpp"
#include "view/adjacent.hpp"
#include "view/theme.hpp"

using namespace cb;
using namespace cb::render;

namespace {

/// A context shared by the tests in this file: creating one per test would multiply the
/// (slow) device setup for no benefit, and validation state is checked per render.
struct Gpu {
  VulkanContext ctx;
  bool available{false};
  std::string reason;

  Gpu() {
    auto c = VulkanContext::create();
    if (c.has_value()) {
      ctx = std::move(*c);
      available = true;
    } else {
      reason = c.error().format();
    }
  }
};

std::optional<Gpu> sharedGpu;

Gpu& gpu() {
  if (!sharedGpu) sharedGpu.emplace();
  return *sharedGpu;
}

// Keep the shared device for the fast pixel-test loop, but release it before the
// validation layer's process-exit cleanup. A function-static device can outlive
// the layer's lazily initialised dispatch registry and abort during destruction.
class GpuLifetime : public Catch::EventListenerBase {
 public:
  using Catch::EventListenerBase::EventListenerBase;
  void testRunEnded(const Catch::TestRunStats&) override { sharedGpu.reset(); }
};
CATCH_REGISTER_LISTENER(GpuLifetime)

/// Where debug captures land, so a human can look at what a failing test saw.
std::filesystem::path capturePath(const std::string& name) {
  const std::filesystem::path dir =
      std::filesystem::path(CB_BINARY_DIR) / "render-captures";
  std::filesystem::create_directories(dir);
  return dir / (name + ".ppm");
}

struct Frame {
  Image image;
  std::size_t validationErrors{0};
  std::vector<std::string> messages;
};

Frame renderVariant(const std::string& name, std::uint32_t w = 512, std::uint32_t h = 384,
                    bool highlight = false, double visualTime = 0) {
  const VariantSpec& v = *new VariantSpec(test::loadVariant(name));  // outlives the frame
  Position p = Position::startPosition(v);
  view::PositionView snap = view::PositionView::capture(p);
  if (highlight) {
    snap.setSelected(0);
    snap.setHighlighted({1, 2, 3});
  }

  auto target = OffscreenTarget::create(gpu().ctx, w, h);
  REQUIRE(target.has_value());
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(renderer.has_value());
  {
    // Plain clear colour behind the board: these tests identify the board as "not the
    // ground", which the LED theme's lit backdrop deliberately is not.
    auto flatGround = view::Theme::manifold();
    flatGround.materials.cells = view::Material::Glass;
    renderer->setTheme(flatGround);
  }

  renderer->setVisualTime(visualTime);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const view::OrbitCamera cam =
      view::OrbitCamera::frame(view::boundsOf(view::layout(v.dims, cfg)));

  (void)gpu().ctx.takeValidationMessages();  // start from a clean slate
  auto img = renderer->renderToImage(*target, snap, cfg, cam);
  REQUIRE(img.has_value());

  Frame f;
  f.image = std::move(*img);
  f.validationErrors = gpu().ctx.validationErrorCount();
  f.messages = gpu().ctx.takeValidationMessages();
  return f;
}

#ifdef CB_HAVE_IMGUI
// Pointer fixtures follow the measured standard-game dock when its panel is moved.
// No button IDs, enable rules or keyboard-ownership assertions depend on coordinates.
ImVec2 standardDockButtonCentre(std::size_t index) {
  const auto* dock = ImGui::FindWindowByName("##controls");
  REQUIRE(dock);
  // M29: every dock control is an icon, a square of the row height (UNDO, RESET, 3D,
  // MENU on a standard game).
  const float side = std::ceil(widgets::controlHeight());
  const float widths[] = {side, side, side, side};
  const auto layout = dockLayout(widths, 2, ImGui::GetMainViewport()->WorkSize.x - 48,
                                 std::ceil(widgets::controlHeight()),
                                 ImGui::GetStyle().ItemSpacing.x, 12);
  const auto& r = layout.buttons.at(index);
  return {dock->Pos.x + 8 + r.x + r.width * .5f, dock->Pos.y + 8 + r.y + r.height * .5f};
}
#endif

}  // namespace

TEST_CASE("a readback staging buffer prefers host-cached memory (M28b)", "[render]") {
  // Review round 1 of M28b: the capture's readback read 3.7 MB out of the first
  // host-visible type, which on NVIDIA is write-combined and uncached, at 14-20 ms a
  // frame - a swing that was taken for a piece-set cost. The chooser takes the first type
  // that has the required bits and the preferred ones, else the first with the required.
  // The layout below is the RTX 3090's: two device-local types, an uncached host type
  // (3) before the cached one (4), and the 246 MB host-visible device-local window (5).
  VkPhysicalDeviceMemoryProperties mem{};
  mem.memoryTypeCount = 6;
  mem.memoryTypes[0].propertyFlags = 0;
  mem.memoryTypes[1].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  mem.memoryTypes[2].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  mem.memoryTypes[3].propertyFlags =
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  mem.memoryTypes[4].propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                     VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                     VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
  mem.memoryTypes[5].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                     VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  const VkMemoryPropertyFlags host =
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  const std::uint32_t all = 0x3Fu;
  // The readback's request: host-visible and coherent, cached if it can be.
  CHECK(render::chooseMemoryType(mem, all, host, VK_MEMORY_PROPERTY_HOST_CACHED_BIT) ==
        4u);
  // With no preference the first fit stands, as every other allocation had it.
  CHECK(render::chooseMemoryType(mem, all, host) == 3u);
  // A buffer the device will not put in type 4 still gets a host type.
  CHECK(render::chooseMemoryType(mem, all & ~(1u << 4), host,
                                 VK_MEMORY_PROPERTY_HOST_CACHED_BIT) == 3u);
  // The preference never overrides a requirement: a device-local host-visible buffer is
  // type 5 whether or not a cached type exists.
  CHECK(render::chooseMemoryType(mem, all, host | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                                 VK_MEMORY_PROPERTY_HOST_CACHED_BIT) == 5u);
  // Nothing fits: no answer, not a wrong one.
  CHECK_FALSE(render::chooseMemoryType(mem, all, VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT)
                  .has_value());
  CHECK_FALSE(render::chooseMemoryType(mem, 0u, host).has_value());
  // A device with one host type (lavapipe's shape) keeps it under either call.
  VkPhysicalDeviceMemoryProperties one{};
  one.memoryTypeCount = 1;
  one.memoryTypes[0].propertyFlags = host | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
  CHECK(render::chooseMemoryType(one, 1u, host, VK_MEMORY_PROPERTY_HOST_CACHED_BIT) ==
        0u);
  CHECK(render::chooseMemoryType(one, 1u, host) == 0u);
}

TEST_CASE("the device's readback memory is host-cached when it offers such a type",
          "[render][gpu]") {
  auto ctx = render::VulkanContext::create();
  REQUIRE(ctx.has_value());
  VkPhysicalDeviceMemoryProperties mem{};
  vkGetPhysicalDeviceMemoryProperties(ctx->physicalDevice(), &mem);
  const VkMemoryPropertyFlags host =
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  bool anyCached = false;
  for (std::uint32_t i = 0; i < mem.memoryTypeCount; ++i) {
    const auto f = mem.memoryTypes[i].propertyFlags;
    anyCached = anyCached || ((f & (host | VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) ==
                              (host | VK_MEMORY_PROPERTY_HOST_CACHED_BIT));
  }
  const std::uint32_t all = (1u << mem.memoryTypeCount) - 1u;
  const auto chosen = ctx->findMemoryType(all, host, VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
  REQUIRE(chosen.has_value());
  const auto flags = mem.memoryTypes[*chosen].propertyFlags;
  CHECK((flags & host) == host);
  CHECK(((flags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0) == anyCached);
}

TEST_CASE("a Vulkan device is available and validation is on", "[render][gpu]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  REQUIRE_FALSE(gpu().ctx.deviceName().empty());
  WARN("rendering on: " << gpu().ctx.deviceName()
                        << (gpu().ctx.validationEnabled() ? " (validation on)"
                                                          : " (validation UNAVAILABLE)"));
  REQUIRE(gpu().ctx.device() != VK_NULL_HANDLE);
}

TEST_CASE("instances are built from a snapshot without a GPU", "[render]") {
  // Pure data in, pure data out - so the part of the renderer most likely to be wrong is
  // testable with no device at all.
  const VariantSpec v = test::loadVariant("standard");
  const Position p = Position::startPosition(v);
  view::PositionView snap = view::PositionView::capture(p);

  BoardRenderer renderer;  // no device needed for buildInstances
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const InstanceSet set = renderer.buildInstances(snap, cfg);

  // 64 cells, 32 pieces, and the plinth the board stands on - which is drawn with the
  // same slab mesh as a cell, so it lands in the cell batch.
  REQUIRE(set.size() == 64 + 32 + 1);
  REQUIRE(set.batches[static_cast<std::size_t>(Archetype::Cell)].count == 64 + 1);
  std::uint32_t counted = 0;
  for (const auto& b : set.batches) counted += b.count;
  REQUIRE(counted == set.size());

  SECTION("highlighting recolours exactly the cells the engine named") {
    snap.setSelected(v.dims.toCell(Coord::of({4, 1})));
    snap.setHighlighted(
        {v.dims.toCell(Coord::of({4, 2})), v.dims.toCell(Coord::of({4, 3}))});
    const InstanceSet lit = renderer.buildInstances(snap, cfg);
    REQUIRE(lit.size() == set.size());

    // The selected cell takes the accent outright; the destinations are *tinted*
    // toward the legal-move colour so the checkerboard still reads underneath.
    int changed = 0;
    for (std::size_t i = 0; i < lit.instances.size(); ++i) {
      const bool differs =
          std::abs(lit.instances[i].color[0] - set.instances[i].color[0]) > 0.02f ||
          std::abs(lit.instances[i].color[1] - set.instances[i].color[1]) > 0.02f;
      if (differs) ++changed;
    }
    // Three cells, and the selected piece itself, which takes the stronger accent tint
    // (M20).
    REQUIRE(changed == 4);

    const auto& ember = renderer.theme().ember;
    int selected = 0;
    for (const Instance& inst : lit.instances) {
      if (std::abs(inst.color[0] - ember.r) < 0.01f &&
          std::abs(inst.color[1] - ember.g) < 0.01f) {
        ++selected;
      }
    }
    REQUIRE(selected == 1);
  }
}

TEST_CASE("wood is confined to board and pieces and never moves with a piece",
          "[render]") {
  const VariantSpec v = test::loadVariant("standard");
  const Position p = Position::startPosition(v);
  const auto snap = view::PositionView::capture(p);
  const auto cfg = view::ViewConfig::forBoard(v.dims);
  BoardRenderer renderer;
  auto wood = view::Theme::console();
  renderer.setTheme(wood);
  const InstanceSet set = renderer.buildInstances(snap, cfg);
  wood.materials = view::Materials{};
  renderer.setTheme(wood);
  const InstanceSet matte = renderer.buildInstances(snap, cfg);
  REQUIRE(set.size() == matte.size());
  REQUIRE(set.size() == 97);
  CHECK(std::memcmp(matte.instances.data(),
                    renderer.buildInstances(snap, cfg).instances.data(),
                    set.size() * sizeof(Instance)) == 0);
  int cells = 0, pieces = 0, plinths = 0;
  for (std::size_t i = 0; i < set.size(); ++i) {
    Instance a = set.instances[i], b = matte.instances[i];
    CHECK(b.material == 0.0f);
    a.material = b.material;
    CHECK(std::memcmp(&a, &b, sizeof(Instance)) == 0);
    const int id = static_cast<int>(set.instances[i].material);
    if (id == 2) {
      if (set.instances[i].material == 2.25f)
        ++plinths;
      else
        ++cells;
    } else if (id == 6)
      ++pieces;
  }
  CHECK(cells == 64);
  CHECK(plinths == 1);
  CHECK(pieces == 32);
  std::vector<float> variations;
  for (const Instance& i : set.instances) {
    if (static_cast<int>(i.material) == 2 && i.material != 2.25f)
      variations.push_back(i.material);
  }
  REQUIRE(variations.size() == 64);
  CHECK(std::adjacent_find(variations.begin(), variations.end(),
                           std::not_equal_to<float>{}) != variations.end());

  auto session = app::Session::create(test::loadVariant("standard"));
  REQUIRE(session.has_value());
  renderer.setTheme(view::Theme::console());
  const auto before =
      renderer.buildInstances((*session)->snapshot(), (*session)->viewConfig());
  const auto pawnMaterial = [&] {
    for (const Instance& i : before.instances) {
      if (static_cast<int>(i.material) == 6 &&
          std::abs(i.color[0] - renderer.theme().whitePiece.r) < 1e-4f)
        return i.material;
    }
    return -1.0f;
  }();
  REQUIRE(pawnMaterial >= 6.0f);
  for (const auto coords : {Coord::of({4, 1}), Coord::of({4, 3})}) {
    app::Action click;
    click.kind = app::ActionKind::ClickCell;
    click.cell = (*session)->variant().dims.toCell(coords);
    REQUIRE((*session)->apply(click).has_value());
  }
  for (float t : {0.2f, 0.5f, 0.8f}) {
    (*session)->setMoveProgress(t);
    const auto at = (*session)->animation().sample();
    const auto moving =
        renderer.buildInstances((*session)->snapshot(), (*session)->viewConfig(),
                                &(*session)->seams(), &(*session)->animation());
    // The mover is handed from panel to panel (M23.9 D): partial copies are blended,
    // one per cell on the route, so look for its material among them and the opaque set.
    (void)at;
    // 31 standing livePieces plus at least the head's copy; the mover keeps its own
    // material.
    int livePieces = 0;
    bool moverMaterial = false;
    for (const auto* group : {&moving.instances, &moving.flourish})
      for (const Instance& i : *group)
        if (static_cast<int>(i.material) == 6) {
          ++livePieces;
          moverMaterial = moverMaterial || i.material == pawnMaterial;
        }
    CHECK(livePieces >= 32);
    CHECK(moverMaterial);
  }
}

TEST_CASE("manifold dispatches glass, holograms and portal glow", "[render]") {
  const VariantSpec v = test::loadVariant("torus");
  const Position p = Position::startPosition(v);
  const auto snap = view::PositionView::capture(p);
  BoardRenderer renderer;
  renderer.setTheme(view::Theme::manifold());
  const auto set = renderer.buildInstances(snap, view::ViewConfig::forBoard(v.dims));
  int glass = 0, crystal = 0, led = 0;
  for (const Instance& i : set.instances) {
    if (i.material == 3.0f) ++glass;
    if (i.material == 4.0f) ++crystal;
    if (i.material == 7.0f) ++led;
  }
  CHECK(glass == 1);
  // M26.7a: Monteiro's 8x14 board - one LED panel per cell, one crystal piece per piece.
  CHECK(led == static_cast<int>(p.cellCount()));
  int occupied = 0;
  for (CellId c = 0; c < p.cellCount(); ++c) occupied += p.isEmpty(c) ? 0 : 1;
  CHECK(crystal == occupied);
  auto glued = app::Session::create(test::loadVariant("torus"));
  REQUIRE(glued.has_value());
  const auto portals = renderer.buildInstances(
      (*glued)->snapshot(), (*glued)->viewConfig(), &(*glued)->seams());
  CHECK(std::any_of(portals.instances.begin(), portals.instances.end(),
                    [](const Instance& i) { return i.material == 5.0f; }));
  auto mirrored = app::Session::create(test::loadVariant("mirrorbox"));
  REQUIRE(mirrored.has_value());
  auto matte = view::Theme::console();
  matte.materials = view::Materials{};
  renderer.setTheme(matte);
  const auto rails = renderer.buildInstances(
      (*mirrored)->snapshot(), (*mirrored)->viewConfig(), &(*mirrored)->seams());
  CHECK(std::any_of(rails.instances.begin(), rails.instances.end(),
                    [](const Instance& i) { return i.material == 1.0f; }));
  CHECK(std::all_of(
      rails.instances.begin(), rails.instances.end(),
      [](const Instance& i) { return i.material == 0.0f || i.material == 1.0f; }));
}

#ifdef CB_HAVE_IMGUI
TEST_CASE("manifold LED shape is opaque unless explicitly ghosted", "[render]") {
  const VariantSpec v = test::loadVariant("torus");
  const Position p = Position::startPosition(v);
  BoardRenderer renderer;
  renderer.setTheme(view::Theme::manifold());
  BoardOptions options;
  options.surface = true;
  renderer.setOptions(options);
  const auto set = renderer.buildInstances(view::PositionView::capture(p),
                                           view::ViewConfig::forBoard(v.dims));
  REQUIRE_FALSE(set.surfaceVertices.empty());
  CHECK(set.instances[set.surfaceInstance].material == 7.0f);
  CHECK(set.surfaceVertices.front().color[3] == 1.0f);
  options.surfaceGhost = 0.4f;
  renderer.setOptions(options);
  const auto ghost = renderer.buildInstances(view::PositionView::capture(p),
                                             view::ViewConfig::forBoard(v.dims));
  CHECK(ghost.surfaceVertices.front().color[3] == 0.4f);
}
#endif

TEST_CASE("hologram scan descends along the piece in upright and rotated poses",
          "[render][gpu][hologram]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  auto target = OffscreenTarget::create(gpu().ctx, 512, 512);
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(target.has_value());
  REQUIRE(renderer.has_value());
  renderer->setTheme(view::Theme::manifold());
  InstanceSet set;
  Instance body;
  body.scale[0] = body.scale[1] = 1;
  body.scale[2] = 2;
  body.color[0] = 0.32f;
  body.color[1] = 0.48f;
  body.color[2] = 0.66f;
  body.color[3] = 1;
  body.material = 4;
  set.instances.push_back(body);
  set.batches[static_cast<std::size_t>(Archetype::Tower)] = {0, 1};
  for (bool rotated : {false, true}) {
    const std::string pose = rotated ? "sideways" : "upright";
    INFO(pose);
    set.instances[0].quat[1] = rotated ? std::sqrt(0.5f) : 0;
    set.instances[0].quat[3] = rotated ? std::sqrt(0.5f) : 1;
    view::OrbitCamera cam;
    cam.target = rotated ? view::Vec3{0.86f, 0, 0} : view::Vec3{0, 0, 0.86f};
    cam.distance = 3.2f;
    cam.yaw = cam.pitch = 0;
    cam.orthographic = true;
    const auto foot = cam.project({0, 0, 0}, 1, 512, 512);
    const auto crown = cam.project(
        rotated ? view::Vec3{1.72f, 0, 0} : view::Vec3{0, 0, 1.72f}, 1, 512, 512);
    REQUIRE(foot.visible);
    REQUIRE(crown.visible);
    const float dx = crown.x - foot.x, dy = crown.y - foot.y;
    const float span = dx * dx + dy * dy;
    REQUIRE(span > 200 * 200);
    if (rotated) {
      CHECK(std::abs(dx) > 200);
      CHECK(std::abs(dy) < 2);
    }
    const auto shot = [&](double seconds) {
      renderer->setVisualTime(seconds);
      REQUIRE(renderer->render(*target, set, cam).has_value());
      auto pixels = target->readPixels();
      REQUIRE(pixels.has_value());
      REQUIRE(gpu().ctx.takeValidationMessages().empty());
      return Image{512, 512, std::move(*pixels)};
    };
    (void)gpu().ctx.takeValidationMessages();
    const auto baseline = shot(0);
    const auto upper = shot(0.9);
    const auto lower = shot(2.8);
    CHECK(shot(0.9).rgba == upper.rgba);
    CHECK(shot(4).rgba == baseline.rgba);
    CHECK(shot(120.9).rgba == upper.rgba);
    CHECK(shot(-1).rgba == baseline.rgba);
    CHECK(shot(std::numeric_limits<double>::quiet_NaN()).rgba == baseline.rgba);
    CHECK(shot(std::numeric_limits<double>::infinity()).rgba == baseline.rgba);
    REQUIRE(writePpm(baseline, capturePath("hologram-" + pose + "-rest")).has_value());
    REQUIRE(writePpm(upper, capturePath("hologram-" + pose + "-upper")).has_value());
    REQUIRE(writePpm(lower, capturePath("hologram-" + pose + "-lower")).has_value());
    struct Energy {
      double total{0}, height{0}, high{0}, low{0};
      int pixels{0};
    };
    const auto measure = [&](const Image& img) {
      Energy e;
      const auto corner = baseline.at(0, 0);
      const int bg = corner.r + corner.g + corner.b;
      for (std::uint32_t y = 1; y < 511; ++y) {
        for (std::uint32_t x = 1; x < 511; ++x) {
          const float px = static_cast<float>(x) + 0.5f - foot.x;
          const float py = static_cast<float>(y) + 0.5f - foot.y;
          const float u = (px * dx + py * dy) / span;
          if (u <= 0.08f || u >= 0.95f ||
              std::abs(px * dy - py * dx) / std::sqrt(span) >= 18)
            continue;
          bool interior = true;
          for (int oy = -1; oy <= 1; ++oy) {
            for (int ox = -1; ox <= 1; ++ox) {
              const auto p =
                  baseline.at(static_cast<std::uint32_t>(static_cast<int>(x) + ox),
                              static_cast<std::uint32_t>(static_cast<int>(y) + oy));
              interior = interior && p.r + p.g + p.b > bg + 30;
            }
          }
          if (!interior) continue;
          const auto a = baseline.at(x, y), b = img.at(x, y);
          const int d = std::max(int(b.r) - int(a.r) - 1, 0) +
                        std::max(int(b.g) - int(a.g) - 1, 0) +
                        std::max(int(b.b) - int(a.b) - 1, 0);
          e.total += d;
          e.height += static_cast<double>(u) * d;
          if (u > 0.55f) e.high += d;
          if (u < 0.50f) e.low += d;
          if (d >= 6) ++e.pixels;
        }
      }
      return e;
    };
    const auto hi = measure(upper), lo = measure(lower), wrap = measure(shot(3.95));
    CAPTURE(hi.total, hi.pixels, lo.total, lo.pixels);
    REQUIRE(hi.total > 500);
    REQUIRE(lo.total > 500);
    CHECK(hi.pixels >= 30);
    CHECK(lo.pixels >= 30);
    CHECK(hi.height / hi.total > 0.60);
    CHECK(lo.height / lo.total < 0.45);
    CHECK(hi.height / hi.total - lo.height / lo.total > 0.30);
    CHECK(hi.high / hi.total > 0.75);
    CHECK(lo.low / lo.total > 0.75);
    CHECK(wrap.high < 1);  // reset is outside the body, never a whole-body flash
    for (float material : {0.0f, 6.0f}) {
      set.instances[0].material = material;
      CHECK(shot(0.75).rgba == shot(2.75).rgba);
    }
    set.instances[0].material = 4;
  }
}

TEST_CASE("hologram scans leave portal colours visually dominant",
          "[render][gpu][hologram]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  for (double seconds : {0.0, 0.75, 1.5, 2.75, 3.95}) {
    CAPTURE(seconds);
    const auto frame = renderVariant("standard", 256, 192, false, seconds);
    CHECK(frame.validationErrors == 0);
    CHECK(frame.image.saturatedPixels() < 256u * 192u / 100u);
  }
}

TEST_CASE("visual time changes hologram pixels without changing instances",
          "[render][gpu][hologram]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  const auto v = test::loadVariant("standard");
  const auto snap = view::PositionView::capture(Position::startPosition(v));
  const auto cfg = view::ViewConfig::forBoard(v.dims);
  const auto cam = view::OrbitCamera::frame(view::boundsOf(view::layout(v.dims, cfg)));
  auto target = OffscreenTarget::create(gpu().ctx, 640, 400);
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(target.has_value());
  REQUIRE(renderer.has_value());
  for (auto theme : {view::Theme::manifold(), view::Theme::console()}) {
    renderer->setTheme(theme);
    const auto shot = [&](double t) {
      renderer->setVisualTime(t);
      auto img = renderer->renderToImage(*target, snap, cfg, cam);
      REQUIRE(img.has_value());
      REQUIRE(gpu().ctx.takeValidationMessages().empty());
      return *img;
    };
    const auto before = renderer->buildInstances(snap, cfg);
    const auto first = shot(0.75), second = shot(2.75), again = shot(0.75);
    CHECK(first.rgba == again.rgba);
    if (theme.materials.pieces == view::Material::Wood)
      CHECK(first.rgba == second.rgba);
    else
      CHECK(first.rgba != second.rgba);
    const auto after = renderer->buildInstances(snap, cfg);
    REQUIRE(before.instances.size() == after.instances.size());
    CHECK(std::memcmp(before.instances.data(), after.instances.data(),
                      before.instances.size() * sizeof(Instance)) == 0);
  }
}

TEST_CASE("adjacent copy pixels have real falloff, scanlines, rims and drift (M26.7b)",
          "[render][gpu][adjacent]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  const VariantSpec v = test::loadVariant("torus");
  const Position position = Position::startPosition(v);
  const view::PositionView snap = view::PositionView::capture(position);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const auto central = view::layout(v.dims, cfg);
  const auto copies = view::fitAdjacent(
      view::adjacentCopies(v, cfg, view::kAdjacentRings), 2 * central.size());
  const view::BoardEdge edge = view::boardEdge(central);
  auto target = OffscreenTarget::create(gpu().ctx, 1200, 800);
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(target.has_value());
  REQUIRE(renderer.has_value());
  renderer->setTheme(
      view::Theme::console());  // the real board itself has no time animation
  const view::SeamMap seams = view::SeamMap::build(v, cfg, renderer->theme());
  // The lab path sets `labMode` (M26.7b review): the falloff holds with it on and off.
  const bool lab = GENERATE(false, true);
  CAPTURE(lab);
  BoardOptions on = renderer->options();
  on.labMode = lab;
  on.showAdjacent = true;
  on.adjacentAmount = 1.0f;
  std::vector<view::Placement> all = central;
  for (const view::AdjacentCopy& copy : copies) {
    if (copy.order == 0) continue;
    for (const view::Placement& pl : central)
      all.push_back(view::copyPlacement(copy, pl, v, cfg));
  }
  const view::OrbitCamera cam =
      view::OrbitCamera::frame(view::boundsOf(all), 1200.0f / 800.0f, 0.0f);
  const auto shot = [&](const BoardOptions& options, double seconds) {
    renderer->setOptions(options);
    renderer->setVisualTime(seconds);
    const InstanceSet instances = renderer->buildInstances(snap, cfg, &seams);
    REQUIRE(renderer->render(*target, instances, cam).has_value());
    auto pixels = target->readPixels();
    REQUIRE(pixels.has_value());
    REQUIRE(gpu().ctx.takeValidationMessages().empty());
    return Image{1200, 800, std::move(*pixels)};
  };
  const auto samePixels = [](const Image& a, const Image& b) { return a.rgba == b.rgba; };
  BoardOptions off = on;
  off.showAdjacent = false;
  const Image background = shot(off, 0.0);
  const Image first = shot(on, 0.0);
  const Image drifted = shot(on, 0.5);
  CHECK(samePixels(first, shot(on, 0.0)));
  CHECK_FALSE(samePixels(first, drifted));
  BoardOptions calm = on;
  calm.presentationIntensity = 0.0f;
  CHECK(samePixels(shot(calm, 0.0), shot(calm, 0.5)));
  float mainMinX = std::numeric_limits<float>::infinity();
  float mainMaxX = -mainMinX, mainMinY = mainMinX, mainMaxY = -mainMinX;
  for (const view::Placement& pl : central) {
    const auto point = cam.project({pl.x, pl.y, pl.z}, 1200.0f / 800.0f, 1200, 800);
    mainMinX = std::min(mainMinX, point.x);
    mainMaxX = std::max(mainMaxX, point.x);
    mainMinY = std::min(mainMinY, point.y);
    mainMaxY = std::max(mainMaxY, point.y);
  }
  int copyChanges = 0, mainChanges = 0;
  for (std::uint32_t y = 0; y < first.height; ++y) {
    for (std::uint32_t x = 0; x < first.width; ++x) {
      if (first.at(x, y) == drifted.at(x, y)) continue;
      const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
      // The central core excludes the outer anti-aliased rim, where the neighbouring
      // projection legitimately touches the board. Nothing of the board itself moves.
      const bool mainBoard = px >= mainMinX + 60.0f && px <= mainMaxX - 60.0f &&
                             py >= mainMinY + 60.0f && py <= mainMaxY - 60.0f;
      if (mainBoard)
        ++mainChanges;
      else
        ++copyChanges;
    }
  }
  CHECK(mainChanges == 0);
  CHECK(copyChanges > 0);

  const auto luminance = [](const Image::Rgba& p) {
    return 0.2126 * static_cast<double>(p.r) + 0.7152 * static_cast<double>(p.g) +
           0.0722 * static_cast<double>(p.b);
  };
  const auto above = [&](const Image& image, const Image& base,
                         const view::OrbitCamera& camera, const view::Vec3& world,
                         int radius = 1) {
    const auto point = camera.project(world, 1200.0f / 800.0f, 1200, 800);
    REQUIRE(point.visible);
    double sum = 0.0;
    int count = 0;
    for (int dy = -radius; dy <= radius; ++dy) {
      for (int dx = -radius; dx <= radius; ++dx) {
        const int x = std::clamp(static_cast<int>(std::lround(point.x)) + dx, 0,
                                 static_cast<int>(image.width) - 1);
        const int y = std::clamp(static_cast<int>(std::lround(point.y)) + dy, 0,
                                 static_cast<int>(image.height) - 1);
        const auto a =
            image.at(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
        const auto b =
            base.at(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
        sum += std::max(0.0, luminance(a) - luminance(b));
        ++count;
      }
    }
    return sum / count;
  };

  renderer->setOptions(on);
  const InstanceSet set = renderer->buildInstances(snap, cfg, &seams);
  double near = 0.0, sideFar = 0.0, diagonalFar = 0.0;
  int nearCount = 0, sideCount = 0, diagonalCount = 0;
  Instance closeCell{};
  bool haveClose = false;
  std::map<int, double> row;
  for (std::uint32_t i = 0;
       i < set.adjacentBatches[static_cast<std::size_t>(Archetype::Cell)].count; ++i) {
    const auto batch = set.adjacentBatches[static_cast<std::size_t>(Archetype::Cell)];
    const Instance& in = set.adjacent[batch.first + i];
    const auto& meta = set.adjacentCells[batch.first + i];
    if (meta.order == 0 || in.fxCell <= 0.0f || static_cast<int>(in.fxCell) % 2 != 0)
      continue;
    const Coord co = v.dims.toCoord(meta.source);
    const int parity = co.c[cfg.screenAxes[0]] + co.c[cfg.screenAxes[1]];
    if (parity % 2 == 0 || !position.at(meta.source).empty()) continue;  // light, empty
    const float d = view::edgeDistance(edge, in.center[0], in.center[1]);
    const double light =
        above(first, background, cam, {in.center[0], in.center[1], in.center[2]});
    if (d <= 0.5001f) {
      near += light;
      ++nearCount;
      if (!haveClose && in.center[0] > edge.maxX) {
        closeCell = in;
        haveClose = true;
      }
    }
    const bool side = in.center[0] > edge.maxX && in.center[1] >= edge.minY &&
                      in.center[1] <= edge.maxY;
    if (side && d >= 7.499f) {
      sideFar += light;
      ++sideCount;
    }
    const bool diagonal = (in.center[0] < edge.minX || in.center[0] > edge.maxX) &&
                          (in.center[1] < edge.minY || in.center[1] > edge.maxY);
    if (diagonal && d >= 10.0f) {
      diagonalFar += light;
      ++diagonalCount;
    }
    if (side && co.c[cfg.screenAxes[1]] == 6) {
      const int file = co.c[cfg.screenAxes[0]];
      if (file % 2 == 1) row[file] = light;
    }
  }
  REQUIRE(nearCount > 0);
  REQUIRE(sideCount > 0);
  REQUIRE(diagonalCount > 0);
  near /= nearCount;
  sideFar /= sideCount;
  diagonalFar /= diagonalCount;
  CAPTURE(near, sideFar, diagonalFar);
  CHECK(near > sideFar);
  CHECK(sideFar > diagonalFar);
  CHECK(diagonalFar > 0.0);
  CHECK(near / diagonalFar >= 6.0);
  REQUIRE(row.size() == 4);
  double previous = std::numeric_limits<double>::infinity();
  for (const auto& [file, light] : row) {
    CAPTURE(file, light);
    CHECK(light < previous);
    previous = light;
  }

  // A close, real capture: the cell is not a flat fill, and its bright rim out-reads its
  // centre. The wide capture above proves falloff; this one resolves the raster.
  REQUIRE(haveClose);
  view::OrbitCamera close;
  close.target = {closeCell.center[0], closeCell.center[1], closeCell.center[2]};
  close.distance = 4.0f;
  close.pitch = 1.2f;
  close.yaw = 0.0f;
  close.orthographic = true;
  close.fovY = 0.8f;
  close.farZ = 100.0f;
  auto closeTarget = OffscreenTarget::create(gpu().ctx, 512, 512);
  REQUIRE(closeTarget.has_value());
  const auto closeShot = [&](double seconds) {
    renderer->setOptions(on);
    renderer->setVisualTime(seconds);
    const InstanceSet instances = renderer->buildInstances(snap, cfg, &seams);
    REQUIRE(renderer->render(*closeTarget, instances, close).has_value());
    auto pixels = closeTarget->readPixels();
    REQUIRE(pixels.has_value());
    REQUIRE(gpu().ctx.takeValidationMessages().empty());
    return Image{512, 512, std::move(*pixels)};
  };
  const Image closeFirst = closeShot(0.0);
  const Image closeDrift = closeShot(0.5);
  const Image closeBackground = [&] {
    renderer->setOptions(off);
    const InstanceSet instances = renderer->buildInstances(snap, cfg, &seams);
    REQUIRE(renderer->render(*closeTarget, instances, close).has_value());
    auto pixels = closeTarget->readPixels();
    REQUIRE(pixels.has_value());
    return Image{512, 512, std::move(*pixels)};
  }();
  const view::Vec3 centre{closeCell.center[0], closeCell.center[1], closeCell.center[2]};
  const view::Vec3 rim{closeCell.center[0] + 0.41f, closeCell.center[1],
                       closeCell.center[2]};
  const auto closeAbove = [&](const Image& image, const view::Vec3& world) {
    const auto point = close.project(world, 1.0f, 512, 512);
    REQUIRE(point.visible);
    double sum = 0.0;
    for (int y = -1; y <= 1; ++y) {
      for (int x = -1; x <= 1; ++x) {
        const int px = std::clamp(static_cast<int>(std::lround(point.x)) + x, 0, 511);
        const int py = std::clamp(static_cast<int>(std::lround(point.y)) + y, 0, 511);
        sum += std::max(
            0.0, luminance(image.at(static_cast<std::uint32_t>(px),
                                    static_cast<std::uint32_t>(py))) -
                     luminance(closeBackground.at(static_cast<std::uint32_t>(px),
                                                  static_cast<std::uint32_t>(py))));
      }
    }
    return sum / 9.0;
  };
  const double centreLight = closeAbove(closeFirst, centre);
  const double rimLight = closeAbove(closeFirst, rim);
  CAPTURE(centreLight, rimLight);
  CHECK(rimLight > centreLight * 1.05);
  const auto c0 = close.project(centre, 1.0f, 512, 512);
  const auto c1 = close.project({centre.x, centre.y + 0.32f, centre.z}, 1.0f, 512, 512);
  std::vector<double> scan;
  const int x = std::clamp(static_cast<int>(std::lround(c0.x)), 0, 511);
  const int y0 = std::clamp(static_cast<int>(std::lround(std::min(c0.y, c1.y))), 0, 511);
  const int y1 = std::clamp(static_cast<int>(std::lround(std::max(c0.y, c1.y))), 0, 511);
  for (int y = y0; y <= y1; ++y) {
    scan.push_back(
        std::max(0.0, luminance(closeFirst.at(static_cast<std::uint32_t>(x),
                                              static_cast<std::uint32_t>(y))) -
                          luminance(closeBackground.at(static_cast<std::uint32_t>(x),
                                                       static_cast<std::uint32_t>(y)))));
  }
  REQUIRE(scan.size() > 4);
  const double mean =
      std::accumulate(scan.begin(), scan.end(), 0.0) / static_cast<double>(scan.size());
  double variance = 0.0;
  for (double value : scan) variance += (value - mean) * (value - mean);
  variance /= static_cast<double>(scan.size());
  CAPTURE(mean, variance);
  CHECK(variance > 1.0);
  CHECK_FALSE(samePixels(closeFirst, closeDrift));
}

TEST_CASE("copy cells show a visible hologram raster at the default framing (M26.7b)",
          "[render][gpu][adjacent]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  const bool manifold = GENERATE(false, true);
  CAPTURE(manifold);
  const VariantSpec v = test::loadVariant("torus");
  const Position position = Position::startPosition(v);
  const view::PositionView snap = view::PositionView::capture(position);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const auto central = view::layout(v.dims, cfg);
  const auto copies = view::fitAdjacent(
      view::adjacentCopies(v, cfg, view::kAdjacentRings), 2 * central.size());
  const view::BoardEdge edge = view::boardEdge(central);
  auto target = OffscreenTarget::create(gpu().ctx, 1200, 800);
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(target.has_value());
  REQUIRE(renderer.has_value());
  renderer->setTheme(manifold ? view::Theme::manifold() : view::Theme::console());
  const view::SeamMap seams = view::SeamMap::build(v, cfg, renderer->theme());
  BoardOptions on = renderer->options();
  on.showAdjacent = true;
  on.adjacentAmount = 1.0f;
  std::vector<view::Placement> all = central;
  for (const view::AdjacentCopy& copy : copies) {
    if (copy.order == 0) continue;
    for (const view::Placement& pl : central)
      all.push_back(view::copyPlacement(copy, pl, v, cfg));
  }
  // The camera a player has: the whole tiled view in the frame, so a cell is only ~20 px.
  const view::OrbitCamera cam =
      view::OrbitCamera::frame(view::boundsOf(all), 1200.0f / 800.0f, 0.0f);
  renderer->setOptions(on);
  renderer->setVisualTime(0.0);
  const InstanceSet set = renderer->buildInstances(snap, cfg, &seams);
  REQUIRE(renderer->render(*target, set, cam).has_value());
  auto pixels = target->readPixels();
  REQUIRE(pixels.has_value());
  const Image image{1200, 800, std::move(*pixels)};
  const auto luminance = [](const Image::Rgba& p) {
    return 0.2126 * static_cast<double>(p.r) + 0.7152 * static_cast<double>(p.g) +
           0.0722 * static_cast<double>(p.b);
  };
  // The spread (p90 - p10) of the luminance down a copy cell's vertical, for the copy
  // cells that touch the board (the brightest ones), over the middle 60% of the cell so
  // the rim at its edge does not count: this is the raster alone.
  int measured = 0;
  const auto& batch = set.adjacentBatches[static_cast<std::size_t>(Archetype::Cell)];
  for (std::uint32_t i = 0; i < batch.count && measured < 6; ++i) {
    const Instance& in = set.adjacent[batch.first + i];
    const auto& meta = set.adjacentCells[batch.first + i];
    if (meta.order == 0 || in.fxCell <= 0.0f || static_cast<int>(in.fxCell) % 2 != 0)
      continue;
    if (view::edgeDistance(edge, in.center[0], in.center[1]) > 0.5001f) continue;
    if (!position.at(meta.source).empty()) continue;
    const auto top = cam.project({in.center[0], in.center[1] + 0.3f, in.center[2]},
                                 1200.0f / 800.0f, 1200, 800);
    const auto bottom = cam.project({in.center[0], in.center[1] - 0.3f, in.center[2]},
                                    1200.0f / 800.0f, 1200, 800);
    REQUIRE(top.visible);
    REQUIRE(bottom.visible);
    const int x = static_cast<int>(std::lround(top.x));
    const int y0 = static_cast<int>(std::lround(std::min(top.y, bottom.y)));
    const int y1 = static_cast<int>(std::lround(std::max(top.y, bottom.y)));
    std::vector<double> column;
    for (int y = y0; y <= y1; ++y)
      column.push_back(luminance(
          image.at(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y))));
    if (column.size() < 6) continue;
    std::sort(column.begin(), column.end());
    const double spread = column[column.size() * 9 / 10] - column[column.size() / 10];
    CAPTURE(spread, column.size(), in.center[0], in.center[1]);
    CHECK(spread >= 8.0);
    ++measured;
  }
  CHECK(measured >= 4);
}

TEST_CASE("every cue of the main board shows its colour on all eight copies (M26.7b)",
          "[render][gpu][adjacent]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  const VariantSpec v = test::loadVariant("torus");
  const Position position = Position::startPosition(v);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const auto central = view::layout(v.dims, cfg);
  const auto copies = view::fitAdjacent(
      view::adjacentCopies(v, cfg, view::kAdjacentRings), 2 * central.size());
  auto target = OffscreenTarget::create(gpu().ctx, 1200, 800);
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(target.has_value());
  REQUIRE(renderer.has_value());
  renderer->setTheme(view::Theme::console());
  const view::SeamMap seams = view::SeamMap::build(v, cfg, renderer->theme());
  BoardOptions on = renderer->options();
  on.showAdjacent = true;
  on.adjacentAmount = 1.0f;
  on.showLegalMoves = true;
  std::vector<view::Placement> all = central;
  for (const view::AdjacentCopy& copy : copies) {
    if (copy.order == 0) continue;
    for (const view::Placement& pl : central)
      all.push_back(view::copyPlacement(copy, pl, v, cfg));
  }
  const view::OrbitCamera cam =
      view::OrbitCamera::frame(view::boundsOf(all), 1200.0f / 800.0f, 0.0f);
  const auto shot = [&](const view::PositionView& snap) {
    renderer->setOptions(on);
    renderer->setVisualTime(0.0);
    const InstanceSet instances = renderer->buildInstances(snap, cfg, &seams);
    REQUIRE(renderer->render(*target, instances, cam).has_value());
    auto pixels = target->readPixels();
    REQUIRE(pixels.has_value());
    return Image{1200, 800, std::move(*pixels)};
  };
  // Empty cells only (ranks 6-9 of the symmetric array): the pixel is the square.
  const CellId selected = v.dims.toCell(Coord::of({1, 7}));
  const CellId legal = v.dims.toCell(Coord::of({4, 7}));
  const CellId peek = v.dims.toCell(Coord::of({6, 5}));
  view::PositionView plain = view::PositionView::capture(position);
  view::PositionView cued = plain;
  cued.setSelected(selected);
  cued.setHighlighted({legal});
  cued.setPeekMoves({peek});
  const Image before = shot(plain);
  const Image after = shot(cued);
  const view::Theme& t = renderer->theme();
  struct Cue {
    CellId cell;
    view::Rgba colour;
    const char* name;
  };
  const Cue cues[] = {{selected, t.ember, "selected"},
                      {legal, t.moss, "legal"},
                      {peek, t.peek, "ctrl-hover"}};
  for (const Cue& cue : cues) {
    int seen = 0;
    for (const view::AdjacentCopy& copy : copies) {
      if (copy.order == 0) continue;
      for (const view::Placement& home : central) {
        if (view::copyPlacement(copy, home, v, cfg).cell != cue.cell) continue;
        const view::Placement at = view::copyPlacement(copy, home, v, cfg);
        const auto pt = cam.project({at.x, at.y, at.z}, 1200.0f / 800.0f, 1200, 800);
        REQUIRE(pt.visible);
        const auto x = static_cast<std::uint32_t>(std::lround(pt.x));
        const auto y = static_cast<std::uint32_t>(std::lround(pt.y));
        const auto a = after.at(x, y);
        const auto b = before.at(x, y);
        // The change the cue made points the way the cue's colour pulls the square: its
        // dominant chroma moves toward the cue's own.
        const double dr = (static_cast<double>(a.r) - b.r) / 255.0;
        const double dg = (static_cast<double>(a.g) - b.g) / 255.0;
        const double db = (static_cast<double>(a.b) - b.b) / 255.0;
        const double norm = std::sqrt(dr * dr + dg * dg + db * db);
        CAPTURE(cue.name, copy.stepU, copy.stepV, dr, dg, db);
        REQUIRE(norm > 0.0);
        // Cosine against the cue colour's deviation from the mean.
        const double cueR = static_cast<double>(cue.colour.r);
        const double cueG = static_cast<double>(cue.colour.g);
        const double cueB = static_cast<double>(cue.colour.b);
        const double mean = (cueR + cueG + cueB) / 3.0;
        const double cr = cueR - mean, cg = cueG - mean, cb = cueB - mean;
        const double cn = std::sqrt(cr * cr + cg * cg + cb * cb);
        const double dm = (dr + dg + db) / 3.0;
        const double dev = std::sqrt((dr - dm) * (dr - dm) + (dg - dm) * (dg - dm) +
                                     (db - dm) * (db - dm));
        CHECK(norm > 0.01);
        if (dev > 0.0 && cn > 0.0)
          CHECK(((dr - dm) * cr + (dg - dm) * cg + (db - dm) * cb) / (dev * cn) > 0.3);
        ++seen;
        break;
      }
    }
    CAPTURE(cue.name);
    CHECK(seen == 8);
  }
  // With ADJ off the cues change nothing outside the main board: the copies are not
  // drawn.
  BoardOptions off = on;
  off.showAdjacent = false;
  renderer->setOptions(off);
  const InstanceSet offSet = renderer->buildInstances(cued, cfg, &seams);
  CHECK(offSet.adjacent.empty());
}

TEST_CASE(
    "every cue on the inventory is the centre's colour on all eight copies, at I(d) "
    "(M26.7b)",
    "[render][adjacent]") {
  const VariantSpec v = test::loadVariant("torus");
  const Position position = Position::startPosition(v);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const auto central = view::layout(v.dims, cfg);
  const view::BoardEdge edge = view::boardEdge(central);
  const auto cell = [&](int file, int rank) {
    return v.dims.toCell(Coord::of({file, rank}));
  };
  // One of each cue, on separate cells: selected, target, capture target, path,
  // Ctrl+hover, last move (both ends), the attack hint (attacker, path, defender, defend
  // path), hover.
  const CellId selected = cell(1, 3), target = cell(4, 3), capture = cell(2, 6),
               path = cell(4, 4), peek = cell(6, 11), lastFrom = cell(2, 2),
               lastTo = cell(2, 4), hintPath = cell(5, 5), defendPath = cell(5, 9),
               hover = cell(3, 10);
  view::PositionView snap = view::PositionView::capture(position);
  snap.setSelected(selected);
  snap.setHighlighted({target, capture});
  snap.setPathCells({path});
  snap.setPeekMoves({peek});
  snap.setHint({cell(0, 6)}, {hintPath}, {cell(0, 7)}, {defendPath});
  snap.setHover(hover);
  for (bool showAdjacent : {true, false}) {
    CAPTURE(showAdjacent);
    BoardRenderer renderer;
    renderer.setTheme(view::Theme::console());
    BoardOptions on = renderer.options();
    on.showAdjacent = showAdjacent;
    on.adjacentAmount = 1.0f;
    on.showLegalMoves = true;
    renderer.setOptions(on);
    renderer.setLastMove(lastFrom, lastTo);
    renderer.setCheckCell(cell(4, 0));  // the white king, in check
    const view::SeamMap seams = view::SeamMap::build(v, cfg, renderer.theme());
    const InstanceSet set = renderer.buildInstances(snap, cfg, &seams);
    if (!showAdjacent) {
      CHECK(set.adjacent.empty());  // with ADJ off nothing is drawn
      continue;
    }
    const auto& centre = set.batches[static_cast<std::size_t>(Archetype::Cell)];
    REQUIRE(centre.count >= central.size());
    std::map<CellId, std::array<float, 3>> fill;
    for (std::size_t i = 0; i < central.size(); ++i) {
      const Instance& in = set.instances[centre.first + i];
      fill[central[i].cell] = {in.color[0], in.color[1], in.color[2]};
    }
    const CellId cues[] = {selected, target,   capture,    path,  peek,       lastFrom,
                           lastTo,   hintPath, defendPath, hover, cell(0, 6), cell(0, 7)};
    const auto& batch = set.adjacentBatches[static_cast<std::size_t>(Archetype::Cell)];
    int seen = 0;
    for (std::uint32_t i = 0; i < batch.count; ++i) {
      const Instance& in = set.adjacent[batch.first + i];
      const auto& meta = set.adjacentCells[batch.first + i];
      if (meta.order == 0 || in.fxCell <= 0.0f || static_cast<int>(in.fxCell) % 2 != 0)
        continue;
      const bool isCue =
          std::find(std::begin(cues), std::end(cues), meta.source) != std::end(cues);
      const float d = view::edgeDistance(edge, in.center[0], in.center[1]);
      const float strength = in.color[3];
      REQUIRE(strength > 0.0f);
      // Brightness follows I(d) (the cue floor for a cue), at the cell's own place.
      const float expected = view::copyStrength(edge, in.center[0], in.center[1]);
      CAPTURE(meta.source, d, strength, expected);
      if (isCue)
        CHECK(strength ==
              Catch::Approx(std::max(expected, view::kProjectionCueFloor)).margin(0.02));
      else
        CHECK(strength == Catch::Approx(expected).margin(0.02));
      // The colour kept is the centre's, premultiplied by that strength.
      for (std::size_t k = 0; k < 3; ++k)
        CHECK(in.color[k] / strength ==
              Catch::Approx(fill[meta.source][k]).margin(0.005));
      if (isCue) ++seen;
    }
    CHECK(seen == 8 * static_cast<int>(std::size(cues)));
    // The mirrored seam rails: every copy carries the centre cell's rails.
    // (Eight copies of every cell; the rails are the extra instances beyond them.)
    CHECK(batch.count > 8 * central.size());
  }
}

TEST_CASE("the checked king and a last move read on the copies' pixels (M26.7b)",
          "[render][gpu][adjacent]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  const bool manifold = GENERATE(false, true);
  CAPTURE(manifold);
  const VariantSpec v = test::loadVariant("torus");
  const Position position = Position::startPosition(v);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const auto central = view::layout(v.dims, cfg);
  const auto copies = view::fitAdjacent(
      view::adjacentCopies(v, cfg, view::kAdjacentRings), 2 * central.size());
  auto target = OffscreenTarget::create(gpu().ctx, 1200, 800);
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(target.has_value());
  REQUIRE(renderer.has_value());
  renderer->setTheme(manifold ? view::Theme::manifold() : view::Theme::console());
  const view::SeamMap seams = view::SeamMap::build(v, cfg, renderer->theme());
  BoardOptions on = renderer->options();
  on.showAdjacent = true;
  on.adjacentAmount = 1.0f;
  std::vector<view::Placement> all = central;
  for (const view::AdjacentCopy& copy : copies) {
    if (copy.order == 0) continue;
    for (const view::Placement& pl : central)
      all.push_back(view::copyPlacement(copy, pl, v, cfg));
  }
  const view::OrbitCamera cam =
      view::OrbitCamera::frame(view::boundsOf(all), 1200.0f / 800.0f, 0.0f);
  const view::PositionView snap = view::PositionView::capture(position);
  const auto shot = [&](CellId checkCell, CellId from, CellId to) {
    renderer->setOptions(on);
    renderer->setVisualTime(0.0);
    renderer->setCheckCell(checkCell);
    renderer->setLastMove(from, to);
    const InstanceSet instances = renderer->buildInstances(snap, cfg, &seams);
    REQUIRE(renderer->render(*target, instances, cam).has_value());
    auto pixels = target->readPixels();
    REQUIRE(pixels.has_value());
    return Image{1200, 800, std::move(*pixels)};
  };
  const CellId king = v.dims.toCell(Coord::of({4, 3}));
  const CellId empty = v.dims.toCell(Coord::of({2, 7}));
  const CellId empty2 = v.dims.toCell(Coord::of({2, 6}));
  const Image plain = shot(kInvalidCell, kInvalidCell, kInvalidCell);
  const Image checked = shot(king, kInvalidCell, kInvalidCell);
  const Image moved = shot(kInvalidCell, empty, empty2);
  const auto redness = [](const Image::Rgba& p) {
    return static_cast<double>(p.r) - 0.5 * (static_cast<double>(p.g) + p.b);
  };
  // The change the cue made points the way the cue's colour pulls the square (dominant
  // chroma, as in the cue test above): the hologram shades the colour, never turns it.
  const auto pulls = [&](const Image::Rgba& a, const Image::Rgba& b,
                         const view::Rgba& cue) {
    const double dr = (static_cast<double>(a.r) - b.r) / 255.0;
    const double dg = (static_cast<double>(a.g) - b.g) / 255.0;
    const double db = (static_cast<double>(a.b) - b.b) / 255.0;
    const double dm = (dr + dg + db) / 3.0;
    const double dev =
        std::sqrt((dr - dm) * (dr - dm) + (dg - dm) * (dg - dm) + (db - dm) * (db - dm));
    const double cue_r = static_cast<double>(cue.r), cue_g = static_cast<double>(cue.g),
                 cue_b = static_cast<double>(cue.b);
    const double cm = (cue_r + cue_g + cue_b) / 3.0;
    const double cr = cue_r - cm, cg = cue_g - cm, cb = cue_b - cm;
    const double cn = std::sqrt(cr * cr + cg * cg + cb * cb);
    return dev > 0.0 && cn > 0.0 &&
           ((dr - dm) * cr + (dg - dm) * cg + (db - dm) * cb) / (dev * cn) > 0.3;
  };
  int kings = 0, lasts = 0;
  for (const view::AdjacentCopy& copy : copies) {
    if (copy.order == 0) continue;
    for (const view::Placement& home : central) {
      const view::Placement at = view::copyPlacement(copy, home, v, cfg);
      if (at.cell != king && at.cell != empty && at.cell != empty2) continue;
      const auto pt = cam.project({at.x, at.y, at.z}, 1200.0f / 800.0f, 1200, 800);
      REQUIRE(pt.visible);
      const auto x = static_cast<std::uint32_t>(std::lround(pt.x));
      const auto y = static_cast<std::uint32_t>(std::lround(pt.y));
      CAPTURE(copy.stepU, copy.stepV, at.cell);
      if (at.cell == king) {
        CHECK(redness(checked.at(x, y)) > redness(plain.at(x, y)));
        CHECK(pulls(checked.at(x, y), plain.at(x, y), renderer->theme().blood));
        ++kings;
      } else {
        CHECK(pulls(moved.at(x, y), plain.at(x, y), renderer->theme().ember));
        ++lasts;
      }
    }
  }
  CHECK(kings == 8);
  CHECK(lasts == 16);
}

#ifdef CB_HAVE_IMGUI
TEST_CASE("LED patch coordinates stay attached through slide and inversion",
          "[render][led]") {
  constexpr int side = PlaySurface::kSubdiv + 1;
  constexpr std::size_t faceVertices = side * side;
  constexpr std::size_t perPatch = 2 * faceVertices + 16 * PlaySurface::kSubdiv;
  for (const char* name : {"torus", "klein"}) {
    INFO(name);
    const auto v = test::loadVariant(name);
    const auto snap = view::PositionView::capture(Position::startPosition(v));
    const auto cfg = view::ViewConfig::forBoard(v.dims);
    BoardRenderer renderer;
    BoardOptions opts;
    opts.surface = true;
    renderer.setOptions(opts);
    const auto first = renderer.buildInstances(snap, cfg);
    REQUIRE(first.surfaceVertices.size() == perPatch * v.dims.cellCount());
    for (std::size_t base = 0; base < first.surfaceVertices.size(); base += perPatch) {
      for (int i = 0; i < side; ++i) {
        for (int j = 0; j < side; ++j) {
          const auto& top =
              first.surfaceVertices[base + static_cast<std::size_t>(i * side + j)];
          const auto& bottom =
              first.surfaceVertices[base + faceVertices +
                                    static_cast<std::size_t>(i * side + j)];
          CHECK(top.panelCoord[0] == static_cast<float>(j) / PlaySurface::kSubdiv);
          CHECK(top.panelCoord[1] == static_cast<float>(i) / PlaySurface::kSubdiv);
          CHECK(top.panelCoord[2] >= 1);  // +1, plus two per cell for its fx record
          CHECK(std::equal(std::begin(top.panelCoord), std::end(top.panelCoord),
                           bottom.panelCoord));
        }
      }
      for (std::size_t k = 2 * faceVertices; k < perPatch; ++k) {
        const auto& vert = first.surfaceVertices[base + k];
        CHECK(vert.panelCoord[2] <= -1);
        CHECK(vert.panelCoord[0] >= 0);
        CHECK(vert.panelCoord[0] <= 1);
        CHECK(vert.panelCoord[1] >= 0);
        CHECK(vert.panelCoord[1] <= 1);
      }
    }
    for (std::size_t k = 0; k < first.surfaceIndices.size(); k += 3) {
      const float tag = first.surfaceVertices[first.surfaceIndices[k]].panelCoord[2];
      CHECK(first.surfaceVertices[first.surfaceIndices[k + 1]].panelCoord[2] == tag);
      CHECK(first.surfaceVertices[first.surfaceIndices[k + 2]].panelCoord[2] == tag);
    }
    opts.surfaceSlideU = 0.6f;
    opts.surfaceEvert = 1;
    renderer.setOptions(opts);
    const auto posed = renderer.buildInstances(snap, cfg);
    REQUIRE(posed.surfaceVertices.size() == first.surfaceVertices.size());
    CHECK(posed.surfaceIndices == first.surfaceIndices);
    bool moved = false;
    for (std::size_t k = 0; k < first.surfaceVertices.size(); ++k) {
      const auto& a = first.surfaceVertices[k];
      const auto& b = posed.surfaceVertices[k];
      CHECK(std::equal(std::begin(a.panelCoord), std::end(a.panelCoord), b.panelCoord));
      moved = moved || !std::equal(std::begin(a.pos), std::end(a.pos), b.pos);
    }
    CHECK(moved);
  }
  const auto lib = MeshLibrary::build();
  for (const auto& v : lib.vertices)
    CHECK(std::all_of(std::begin(v.panelCoord), std::end(v.panelCoord),
                      [](float f) { return f == 0; }));
}
#endif

TEST_CASE("LED panel signal has a dedicated zero-default GPU payload",
          "[render][led][led-ambient]") {
  CHECK(sizeof(MeshVertex) == 88);
  CHECK(offsetof(MeshVertex, panelSignal) == 56);
  CHECK(sizeof(Instance) == 120);
  CHECK(offsetof(Instance, panelSignal) == 88);
  const Instance instance;
  CHECK(std::all_of(std::begin(instance.panelSignal), std::end(instance.panelSignal),
                    [](float f) { return f == 0; }));
  for (const auto& vertex : MeshLibrary::build().vertices)
    CHECK(std::all_of(std::begin(vertex.panelSignal), std::end(vertex.panelSignal),
                      [](float f) { return f == 0; }));
}

#ifdef CB_HAVE_IMGUI
TEST_CASE("LED interference identity follows logical cells across surfaces and rails",
          "[render][led][led-ambient]") {
  constexpr std::size_t side = PlaySurface::kSubdiv + 1;
  constexpr std::size_t faceVertices = side * side;
  constexpr std::size_t perPatch = 2 * faceVertices + 16 * PlaySurface::kSubdiv;
  for (const char* name : {"torus", "klein"}) {
    INFO(name);
    const auto v = test::loadVariant(name);
    const auto snap = view::PositionView::capture(Position::startPosition(v));
    const auto cfg = view::ViewConfig::forBoard(v.dims);
    const auto theme = view::Theme::manifold();
    const auto seams = view::SeamMap::build(v, cfg, theme);
    BoardRenderer renderer;
    renderer.setTheme(theme);
    const auto flat = renderer.buildInstances(snap, cfg, &seams);
    std::vector<float> seeds;
    for (const auto& instance : flat.instances) {
      if (instance.material == 7) {
        CHECK(instance.panelSignal[0] > 0);
        CHECK(instance.panelSignal[0] < 1);
        CHECK(instance.panelSignal[1] == 0);
        CHECK(instance.panelSignal[2] == 1);
        seeds.push_back(instance.panelSignal[0]);
      } else {
        CHECK(std::all_of(std::begin(instance.panelSignal),
                          std::end(instance.panelSignal),
                          [](float f) { return f == 0; }));
      }
    }
    const auto placements = view::layout(v.dims, cfg);
    REQUIRE(seeds.size() == placements.size());
    std::vector<float> byCell(v.dims.cellCount());
    for (std::size_t i = 0; i < placements.size(); ++i)
      byCell[placements[i].cell] = seeds[i];
    REQUIRE(seeds.size() > 1);
    CHECK(seeds[0] != seeds[1]);
    BoardOptions options;
    options.surface = true;
    renderer.setOptions(options);
    const auto shape = renderer.buildInstances(snap, cfg, &seams);
    const auto surface = PlaySurface::build(v);
    REQUIRE(shape.surfaceVertices.size() == surface.patches().size() * perPatch);
    bool protectedRail = false;
    for (std::size_t patch = 0; patch < surface.patches().size(); ++patch) {
      const float seed = byCell[surface.patches()[patch].cell];
      for (std::size_t i = 0; i < perPatch; ++i) {
        const auto& vertex = shape.surfaceVertices[patch * perPatch + i];
        if (i < 2 * faceVertices) {
          CHECK(vertex.panelSignal[0] == seed);
          CHECK(vertex.panelSignal[1] == 0);
          CHECK(vertex.panelSignal[2] >= 0);
          CHECK(vertex.panelSignal[2] <= 1);
          protectedRail |= vertex.panelSignal[2] == 0;
        } else {
          CHECK(std::all_of(std::begin(vertex.panelSignal), std::end(vertex.panelSignal),
                            [](float f) { return f == 0; }));
        }
      }
    }
    CHECK(protectedRail);
    for (const auto& instance : shape.instances)
      CHECK(std::all_of(std::begin(instance.panelSignal), std::end(instance.panelSignal),
                        [](float f) { return f == 0; }));
    options.surfaceSlideU = 0.6f;
    options.surfaceEvert = 1;
    renderer.setOptions(options);
    const auto moved = renderer.buildInstances(snap, cfg, &seams);
    REQUIRE(moved.surfaceVertices.size() == shape.surfaceVertices.size());
    for (std::size_t i = 0; i < shape.surfaceVertices.size(); ++i)
      CHECK(std::equal(std::begin(shape.surfaceVertices[i].panelSignal),
                       std::end(shape.surfaceVertices[i].panelSignal),
                       std::begin(moved.surfaceVertices[i].panelSignal)));
    renderer.setTheme(view::Theme::console());
    const auto console = renderer.buildInstances(snap, cfg, &seams);
    for (const auto& vertex : console.surfaceVertices)
      CHECK(std::all_of(std::begin(vertex.panelSignal), std::end(vertex.panelSignal),
                        [](float f) { return f == 0; }));
  }
}
#endif

TEST_CASE("LED interference is sparse local subtle and reproducible",
          "[render][gpu][led][led-ambient]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  auto target = OffscreenTarget::create(gpu().ctx, 512, 512);
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(target.has_value());
  REQUIRE(renderer.has_value());
  {
    // Calm presentation: these pin the sparse interference strip and the settle response,
    // not the new always-on aliveness (breathing, sweep, flicker, glitches).
    auto calm = renderer->options();
    calm.presentationIntensity = 0.0f;
    renderer->setOptions(calm);
  }
  InstanceSet set;
  Instance cell;
  cell.scale[0] = cell.scale[1] = cell.scale[2] = 1;
  cell.color[0] = cell.color[1] = cell.color[2] = 0.4f;
  cell.color[3] = 1;
  cell.material = 7;
  cell.panelSignal[0] = 0.125f;
  cell.panelSignal[2] = 1;
  set.instances.push_back(cell);
  set.batches[static_cast<std::size_t>(Archetype::Cell)] = {0, 1};
  view::OrbitCamera cam;
  cam.yaw = 0;
  cam.pitch = std::numbers::pi_v<float> * 0.5f;
  cam.orthographic = true;
  cam.distance = 1.4f;
  const auto shot = [&](double seconds) {
    renderer->setVisualTime(seconds);
    REQUIRE(renderer->render(*target, set, cam).has_value());
    auto px = target->readPixels();
    REQUIRE(px.has_value());
    REQUIRE(gpu().ctx.takeValidationMessages().empty());
    return Image{512, 512, std::move(*px)};
  };
  const auto quiet = shot(0);
  // Observed representative fixture: seed 1/8 has a visible event at 6.75s.
  // Phase discovery was done by rendering, not by duplicating the shader hash.
  constexpr double eventTime = 6.75;
  const auto active = shot(eventTime);
  REQUIRE(active.rgba != quiet.rgba);
  for (double t : {1.0, 4.0, 6.5, 7.0, 11.75, 12.0, 119.99, 120.0})
    CHECK(shot(t).rgba == quiet.rgba);
  std::size_t changed = 0, face = 0;
  int minX = 512, minY = 512, maxX = 0, maxY = 0;
  for (std::uint32_t y = 0; y < 512; ++y) {
    for (std::uint32_t x = 0; x < 512; ++x) {
      const auto a = quiet.at(x, y), b = active.at(x, y);
      face += a.r > 50 ? 1u : 0u;
      CHECK(a.a == b.a);
      CHECK(std::abs(int(a.r) - int(b.r)) <= 10);
      CHECK(std::abs(int(a.g) - int(b.g)) <= 10);
      CHECK(std::abs(int(a.b) - int(b.b)) <= 10);
      if (a.r != b.r || a.g != b.g || a.b != b.b) {
        ++changed;
        minX = std::min(minX, static_cast<int>(x));
        minY = std::min(minY, static_cast<int>(y));
        maxX = std::max(maxX, static_cast<int>(x));
        maxY = std::max(maxY, static_cast<int>(y));
      }
    }
  }
  REQUIRE(changed > 0);
  CHECK(changed * 20 < face);
  CHECK(minX > 90);
  CHECK(minY > 90);
  CHECK(maxX < 422);
  CHECK(maxY < 422);
  (void)shot(20);
  CHECK(shot(eventTime).rgba == active.rgba);
  REQUIRE(writePpm(quiet, capturePath("led-ambient-quiet")).has_value());
  REQUIRE(writePpm(active, capturePath("led-ambient-active")).has_value());
  cam.distance = 30;
  const auto farQuiet = shot(0);
  CHECK(shot(eventTime).rgba == farQuiet.rgba);
  cam.distance = 1.4f;
  set.instances[0].panelSignal[0] = 0;
  CHECK(shot(eventTime).rgba == quiet.rgba);
  set.instances[0].panelSignal[0] = 0.125f;
  set.instances[0].material = 3;
  const auto glass = shot(0);
  CHECK(shot(eventTime).rgba == glass.rgba);
  // The same signal on a sampled vertical face uses its UVs, not world XY.
  set.instances[0].material = 7;
  std::fill(std::begin(set.instances[0].panelSignal),
            std::end(set.instances[0].panelSignal), 0);
  set.batches = {};
  for (const auto& uv :
       std::array<std::array<float, 2>, 4>{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}}) {
    MeshVertex vertex{};
    vertex.pos[0] = uv[0] - 0.5f;
    vertex.pos[2] = uv[1] - 0.5f;
    vertex.normal[1] = -1;
    vertex.panelCoord[0] = uv[0];
    vertex.panelCoord[1] = uv[1];
    vertex.panelCoord[2] = 1;
    vertex.panelSignal[0] = 0.125f;
    vertex.panelSignal[2] = 1;
    set.surfaceVertices.push_back(vertex);
  }
  set.surfaceIndices = {0, 1, 2, 0, 2, 3};
  cam.pitch = 0;
  const auto vertical = shot(0);
  const auto verticalActive = shot(eventTime);
  CHECK(vertical.rgba != verticalActive.rgba);
  REQUIRE(writePpm(verticalActive, capturePath("led-ambient-vertical")).has_value());
  for (auto& vertex : set.surfaceVertices) vertex.panelSignal[2] = 0;
  CHECK(shot(eventTime).rgba == vertical.rgba);  // fully coloured portal rail
  for (auto& vertex : set.surfaceVertices) {
    vertex.panelSignal[2] = 1;
    vertex.panelCoord[2] = -1;
  }
  const auto sidewall = shot(0);
  CHECK(shot(eventTime).rgba == sidewall.rgba);
  CHECK(gpu().ctx.validationErrorCount() == 0);
}

TEST_CASE("LCD overdrive settles to the new colour without delaying semantic cues",
          "[render][gpu][panel-response]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  auto target = OffscreenTarget::create(gpu().ctx, 512, 512);
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(target.has_value());
  REQUIRE(renderer.has_value());
  {
    // Calm presentation: these pin the sparse interference strip and the settle response,
    // not the new always-on aliveness (breathing, sweep, flicker, glitches).
    auto calm = renderer->options();
    calm.presentationIntensity = 0.0f;
    renderer->setOptions(calm);
  }
  InstanceSet set;
  Instance cell;
  cell.scale[0] = cell.scale[1] = cell.scale[2] = 1;
  cell.color[0] = cell.color[1] = cell.color[2] = .2f;
  cell.color[3] = 1;
  cell.material = 7;
  cell.panelSignal[0] = .125f;
  cell.panelSignal[2] = 1;
  set.instances.push_back(cell);
  set.batches[static_cast<std::size_t>(Archetype::Cell)] = {0, 1};
  view::OrbitCamera cam;
  cam.yaw = 0;
  cam.pitch = std::numbers::pi_v<float> * .5f;
  cam.orthographic = true;
  cam.distance = 1.4f;
  renderer->setVisualTime(0);  // quiet ambient phase, fixed for every event age
  PanelResponse response;
  std::vector<PanelTarget> targets{
      {1, {.2f, .2f, .2f, 1}, PanelDestination::Instance, 0, 1}};
  response.apply(set, targets, 0);
  const auto shot = [&] {
    REQUIRE(renderer->render(*target, set, cam).has_value());
    auto pixels = target->readPixels();
    REQUIRE(pixels.has_value());
    REQUIRE(gpu().ctx.takeValidationMessages().empty());
    return Image{512, 512, std::move(*pixels)};
  };
  targets[0].color = {.5f, .3f, .2f, 1};
  const auto color = targets[0].color.array();
  std::copy(color.begin(), color.end(), set.instances[0].color);
  const auto settled = shot();
  std::uint64_t previous = std::numeric_limits<std::uint64_t>::max();
  for (const double age : {0.0, .06, .12, .24}) {
    response.apply(set, targets, 1 + age);
    // This pins the 1.8 % overdrive alone; the per-emitter transition has its own test.
    set.instances[0].panelPrev[3] = -1.0f;
    CHECK(std::equal(color.begin(), color.end(), set.instances[0].color));
    const auto image = shot();
    std::uint64_t difference = 0;
    std::size_t changed = 0;
    for (std::size_t i = 0; i < image.rgba.size(); i += 4) {
      CHECK(image.rgba[i + 3] == settled.rgba[i + 3]);
      bool different = false;
      for (std::size_t c = 0; c < 3; ++c) {
        const int delta = int(image.rgba[i + c]) - int(settled.rgba[i + c]);
        CHECK(delta >= 0);
        CHECK(delta <= 5);
        difference += static_cast<std::uint64_t>(delta);
        different = different || delta != 0;
      }
      if (different) ++changed;
    }
    CHECK(difference <= previous);
    if (age < .24) {
      CHECK(difference > 0);
      CHECK(changed > 0);
    } else
      CHECK(image.rgba == settled.rgba);
    previous = difference;
    const std::string name = "lcd-response-" + std::to_string(int(age * 1000));
    REQUIRE(writePpm(image, capturePath(name)).has_value());
  }
  REQUIRE(writePpm(settled, capturePath("lcd-response-settled")).has_value());
  // The payload cannot affect a protected rail or a non-panel material.
  set.instances[0].panelSignal[2] = 0;
  set.instances[0].panelSignal[1] = 0;
  const auto protectedPanel = shot();
  set.instances[0].panelSignal[1] = .018f;
  CHECK(shot().rgba == protectedPanel.rgba);
  set.instances[0].material = 3;
  set.instances[0].panelSignal[2] = 1;
  const auto glass = shot();
  set.instances[0].panelSignal[1] = 0;
  CHECK(shot().rgba == glass.rgba);
  set.instances[0].material = 7;
  cam.distance = 30;
  const auto distant = shot();
  set.instances[0].panelSignal[1] = .018f;
  CHECK(shot().rgba == distant.rgba);
  CHECK(gpu().ctx.validationErrorCount() == 0);
}

TEST_CASE("LED cells resolve a pixel matrix nearby and filter to a steady mean afar",
          "[render][gpu][led]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  auto target = OffscreenTarget::create(gpu().ctx, 512, 512);
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(target.has_value());
  REQUIRE(renderer.has_value());
  InstanceSet set;
  Instance cell;
  cell.scale[0] = cell.scale[1] = cell.scale[2] = 1;
  cell.color[0] = cell.color[1] = cell.color[2] = 0.4f;
  cell.color[3] = 1;
  cell.material = 7;
  set.instances.push_back(cell);
  set.batches[static_cast<std::size_t>(Archetype::Cell)] = {0, 1};
  view::OrbitCamera cam;
  cam.yaw = 0;
  cam.pitch = std::numbers::pi_v<float> * 0.5f;
  cam.orthographic = true;
  const auto shot = [&](float distance) {
    cam.distance = distance;
    (void)gpu().ctx.takeValidationMessages();
    REQUIRE(renderer->render(*target, set, cam).has_value());
    auto pixels = target->readPixels();
    REQUIRE(pixels.has_value());
    REQUIRE(gpu().ctx.takeValidationMessages().empty());
    return Image{512, 512, std::move(*pixels)};
  };
  const auto near = shot(1.4f);
  REQUIRE(writePpm(near, capturePath("led-near")).has_value());
  const auto transitions = [](const Image& img, bool horizontal, bool patterned = true) {
    int count = 0, lo = 255, hi = 0, previous = -1;
    for (std::uint32_t t = 136; t < 376; ++t) {
      const int value = horizontal ? img.at(t, 261).r : img.at(261, t).r;
      lo = std::min(lo, value);
      hi = std::max(hi, value);
      if (previous >= 0 && std::abs(value - previous) >= 4) ++count;
      previous = value;
    }
    if (patterned) CHECK(hi - lo >= 8);
    return count;
  };
  CHECK(transitions(near, true) > 15);
  CHECK(transitions(near, false) > 15);
  const auto far = shot(30);
  REQUIRE(writePpm(far, capturePath("led-far")).has_value());
  int lo = 255, hi = 0;
  for (std::uint32_t y = 254; y <= 258; ++y) {
    for (std::uint32_t x = 254; x <= 258; ++x) {
      const int value = far.at(x, y).r;
      lo = std::min(lo, value);
      hi = std::max(hi, value);
    }
  }
  CHECK(hi - lo <= 2);
  CHECK(lo > 75);
  CHECK(hi < 210);  // emitters now emit (M23.9): the far cell mean sits higher
  set.instances[0].material = 3;  // the plinth remains glass, without an emitter matrix
  const auto glass = shot(1.4f);
  CHECK(transitions(glass, true, false) == 0);
  // A sampled face standing vertically cannot use world XY as its panel UV.
  set.instances[0].material = 7;
  set.batches = {};
  for (const auto& uv :
       std::array<std::array<float, 2>, 4>{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}}) {
    MeshVertex v{};
    v.pos[0] = uv[0] - 0.5f;
    v.pos[2] = uv[1] - 0.5f;
    v.normal[1] = -1;
    v.panelCoord[0] = uv[0];
    v.panelCoord[1] = uv[1];
    v.panelCoord[2] = 1;
    set.surfaceVertices.push_back(v);
  }
  set.surfaceIndices = {0, 1, 2, 0, 2, 3};
  cam.pitch = 0;
  const auto vertical = shot(1.4f);
  REQUIRE(writePpm(vertical, capturePath("led-sampled-vertical")).has_value());
  CHECK(transitions(vertical, true) > 15);
  CHECK(transitions(vertical, false) > 15);
  for (auto& v : set.surfaceVertices) v.panelCoord[2] = -1;
  const auto sidewall = shot(1.4f);
  CHECK(transitions(sidewall, true, false) == 0);
  CHECK(transitions(sidewall, false, false) == 0);
}

TEST_CASE("wood and glass change the rendered board without changing its geometry",
          "[render]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  const VariantSpec v = test::loadVariant("standard");
  const Position p = Position::startPosition(v);
  const auto snap = view::PositionView::capture(p);
  const auto cfg = view::ViewConfig::forBoard(v.dims);
  const auto cam = view::OrbitCamera::frame(view::boundsOf(view::layout(v.dims, cfg)));
  auto target = OffscreenTarget::create(gpu().ctx, 640, 400);
  REQUIRE(target.has_value());
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(renderer.has_value());
  const auto shot = [&](const view::Theme& theme) {
    renderer->setTheme(theme);
    auto img = renderer->renderToImage(*target, snap, cfg, cam);
    REQUIRE(img.has_value());
    REQUIRE(gpu().ctx.takeValidationMessages().empty());
    return *img;
  };
  auto matte = view::Theme::console();
  matte.materials = view::Materials{};
  const auto plain = shot(matte);
  const auto wood = shot(view::Theme::console());
  const auto glass = shot(view::Theme::manifold());
  auto unshadedManifold = view::Theme::manifold();
  unshadedManifold.materials = view::Materials{};
  const auto plainManifold = shot(unshadedManifold);
  REQUIRE(plain.rgba.size() == wood.rgba.size());
  std::size_t changed = 0;
  for (std::size_t i = 0; i < plain.rgba.size(); ++i)
    if (plain.rgba[i] != wood.rgba[i]) ++changed;
  CHECK(changed > plain.rgba.size() / 50);
  const bool otherTheme = glass.rgba != wood.rgba;
  const bool glassShaded = glass.rgba != plainManifold.rgba;
  CHECK(otherTheme);
  CHECK(glassShaded);
}

TEST_CASE("a capture leaves a flourish and a quiet move leaves none", "[render]") {
  // M18.1. The position is already post-move when the renderer sees it, so the captured
  // piece is not on the board - the flourish is rebuilt from the animation's own copy of
  // what was taken, shrunk and faded as a pure function of `t`, plus a blood flash at the
  // square it stood on. A move that takes nothing has none of it.
  const auto click = [](app::Session& s, std::initializer_list<int> at) {
    app::Action a;
    a.kind = app::ActionKind::ClickCell;
    a.cell = s.variant().dims.toCell(Coord::of(at));
    REQUIRE(s.apply(a).has_value());
  };

  BoardRenderer renderer;
  auto session = app::Session::create(test::loadVariant("standard"));
  REQUIRE(session.has_value());
  app::Session& s = **session;
  REQUIRE(s.loadFen("8/8/8/3p4/4P3/8/8/8 w - - 0 1").has_value());  // ranks 5 and 4
  click(s, {4, 3});                                                 // e4
  click(s, {3, 4});                                                 // x d5
  REQUIRE(s.animation().active());
  REQUIRE(s.animation().captures());

  const view::ViewConfig cfg = s.viewConfig();
  const auto buildAt = [&](float t) {
    s.setMoveProgress(t);
    return renderer.buildInstances(s.snapshot(), cfg, &s.seams(), &s.animation());
  };

  // Before the fade begins the captured piece is whole: one instance, fully opaque.
  const InstanceSet whole = buildAt(0.0f);
  REQUIRE(whole.flourish.size() == 1);
  CHECK(std::abs(whole.flourish[0].color[3] - 1.0f) < 1e-5f);

  // Mid-fade the piece is still there but translucent, and the flash is rising.
  const InstanceSet mid = buildAt(0.6f);
  CHECK_FALSE(mid.flourish.empty());
  bool sawBlood = false;
  for (const Instance& f : mid.flourish) {
    if (std::abs(f.color[0] - renderer.theme().blood.r) < 1e-4f &&
        std::abs(f.color[1] - renderer.theme().blood.g) < 1e-4f &&
        std::abs(f.color[2] - renderer.theme().blood.b) < 1e-4f) {
      sawBlood = true;
      CHECK(f.color[3] > 0.0f);
    }
  }
  if (renderer.theme().materials.cells == view::Material::Led) {
    // LED capture (M23.9): no slab above the panel; the captured cell's own emitters
    // switch colour through the per-emitter transition.
    CHECK_FALSE(sawBlood);
    bool pulsed = false;
    for (const Instance& i : mid.instances) pulsed = pulsed || i.panelPrev[3] >= 0.0f;
    CHECK(pulsed);
  } else {
    CHECK(sawBlood);
  }

  // Determinism: the same `t` twice is the same frame, byte for byte.
  const InstanceSet again = buildAt(0.6f);
  REQUIRE(again.flourish.size() == mid.flourish.size());
  CHECK(std::memcmp(again.flourish.data(), mid.flourish.data(),
                    mid.flourish.size() * sizeof(Instance)) == 0);

  // By the time the capturing piece has arrived, the flourish is spent.
  CHECK(buildAt(1.0f).flourish.empty());

  // A move that takes nothing triggers nothing.
  auto quiet = app::Session::create(test::loadVariant("standard"));
  REQUIRE(quiet.has_value());
  click(**quiet, {4, 1});  // e2
  click(**quiet, {4, 3});  // e4
  REQUIRE((*quiet)->animation().active());
  CHECK_FALSE((*quiet)->animation().captures());
  const InstanceSet none =
      renderer.buildInstances((*quiet)->snapshot(), (*quiet)->viewConfig(),
                              &(*quiet)->seams(), &(*quiet)->animation());
  CHECK(none.flourish.empty());
}

TEST_CASE("an occupied cell gets one contact shadow and an empty cell gets none",
          "[render]") {
  // M18.2. One soft decal per occupied cell, at the cell's own surface point; a cell with
  // nothing on it has nothing to ground. No device: this is the instance builder.
  BoardRenderer renderer;

  auto full = app::Session::create(test::loadVariant("standard"));
  REQUIRE(full.has_value());
  const InstanceSet start =
      renderer.buildInstances((*full)->snapshot(), (*full)->viewConfig());
  // The standard opening: 32 pieces, so 32 shadows.
  REQUIRE(start.shadows.size() == 32);
  // Deterministic: the same position twice is the same shadow data, byte for byte.
  const InstanceSet again =
      renderer.buildInstances((*full)->snapshot(), (*full)->viewConfig());
  REQUIRE(again.shadows.size() == start.shadows.size());
  CHECK(std::memcmp(again.shadows.data(), start.shadows.data(),
                    start.shadows.size() * sizeof(Instance)) == 0);
  // The decal is dark and translucent - alpha is what makes it a shadow rather than
  // paint.
  for (const Instance& sh : start.shadows) {
    CHECK(sh.color[3] > 0.0f);
    CHECK(sh.color[3] < 1.0f);
  }

  // An almost-empty board shadows only its pieces.
  auto sparse = app::Session::create(test::loadVariant("standard"));
  REQUIRE(sparse.has_value());
  REQUIRE((*sparse)->loadFen("4k3/8/8/8/8/8/8/4K3 w - - 0 1").has_value());
  const InstanceSet two =
      renderer.buildInstances((*sparse)->snapshot(), (*sparse)->viewConfig());
  REQUIRE(two.shadows.size() == 2);
}

TEST_CASE("the contact shadow mesh is a soft disc, not a hard slab", "[render]") {
  // The point of a dedicated mesh: the alpha is baked into its vertices as a radial ramp,
  // so the existing shader - which multiplies the vertex colour into the instance colour
  // - draws a soft edge with no branch and no second pipeline (M18.2).
  const MeshLibrary lib = MeshLibrary::build();
  const MeshRange& range = lib.ranges[static_cast<std::size_t>(Archetype::Disc)];
  REQUIRE(range.indexCount > 0);
  REQUIRE(range.indexCount % 3 == 0);

  float innerAlpha = -1.0f;
  float rimAlpha = 2.0f;
  float maxRadius = 0.0f;
  for (std::uint32_t k = 0; k < range.indexCount; ++k) {
    const std::uint32_t idx = static_cast<std::uint32_t>(range.vertexOffset) +
                              lib.indices[range.firstIndex + k];
    const MeshVertex& v = lib.vertices[idx];
    const float radius = std::sqrt(v.pos[0] * v.pos[0] + v.pos[1] * v.pos[1]);
    maxRadius = std::max(maxRadius, radius);
    if (radius < 1e-4f) innerAlpha = std::max(innerAlpha, v.color[3]);
    if (radius > maxRadius - 1e-3f) rimAlpha = std::min(rimAlpha, v.color[3]);
  }
  CHECK(innerAlpha > 0.9f);  // solid at the centre
  CHECK(rimAlpha < 0.1f);    // faded to nothing at the rim
}

#ifdef CB_HAVE_IMGUI
TEST_CASE("a capture on the shape leaves a flourish on its own square", "[render]") {
  // The geometry view builds its own pieces from `PlaySurface` seats rather than from the
  // flat placements, so it needs its own version of the M18.1 flourish. No device: this
  // is the instance builder, not a render.
  BoardRenderer renderer;
  auto session = app::Session::create(test::loadVariant("torus"));
  REQUIRE(session.has_value());
  app::Session& s = **session;
  REQUIRE(s.loadFen("8/8/8/8/8/8/8/8/8/3p4/4P3/8/8/8 w - - 0 1")
              .has_value());  // ranks 5 and 4 of 14
  const auto click = [&](std::initializer_list<int> at) {
    app::Action a;
    a.kind = app::ActionKind::ClickCell;
    a.cell = s.variant().dims.toCell(Coord::of(at));
    REQUIRE(s.apply(a).has_value());
  };
  click({4, 3});  // e4
  click({3, 4});  // x d5
  REQUIRE(s.animation().active());
  REQUIRE(s.animation().captures());

  BoardOptions options = renderer.options();
  options.surface = true;
  renderer.setOptions(options);
  s.setMoveProgress(0.45f);
  const InstanceSet set =
      renderer.buildInstances(s.snapshot(), s.viewConfig(), &s.seams(), &s.animation());
  CHECK_FALSE(set.flourish.empty());
  bool translucent = false;
  for (const Instance& f : set.flourish) {
    if (f.color[3] > 0.0f && f.color[3] < 1.0f) translucent = true;
  }
  CHECK(translucent);
}

TEST_CASE("a shaped board shadows every occupied seat", "[render]") {
  // The geometry view builds its own pieces from `PlaySurface` seats, so it needs its own
  // shadows, placed on the surface and turned to its normal. No device: instance data.
  BoardRenderer renderer;
  const VariantSpec v = test::loadVariant("torus");
  const Position p = Position::startPosition(v);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  BoardOptions options = renderer.options();
  options.surface = true;
  renderer.setOptions(options);
  const InstanceSet set = renderer.buildInstances(view::PositionView::capture(p), cfg);

  std::size_t occupied = 0;
  for (CellId c = 0; c < p.cellCount(); ++c) occupied += p.isEmpty(c) ? 0u : 1u;
  REQUIRE(occupied == 48);  // Monteiro's army: 16 pawns and 8 pieces a side (M26.7a)
  REQUIRE(set.shadows.size() == occupied);
  // Each shadow lies on the surface under its seat, facing the seat's own normal.
  const PlaySurface surf = PlaySurface::build(v);
  for (const Instance& sh : set.shadows) {
    CHECK(sh.color[3] > 0.0f);
    CHECK(sh.color[3] < 1.0f);
    // A unit quaternion: the decal was turned onto the surface, not left flat.
    const float qlen = std::sqrt(sh.quat[0] * sh.quat[0] + sh.quat[1] * sh.quat[1] +
                                 sh.quat[2] * sh.quat[2] + sh.quat[3] * sh.quat[3]);
    CHECK(std::abs(qlen - 1.0f) < 1e-3f);
  }
  // ...and there is one near each seat that holds a piece.
  REQUIRE_FALSE(surf.empty());
}

TEST_CASE("flat 2D wins over the shape when both are set", "[render]") {
  // M18.6: a settings-file edit (or a script) can set `flatView` and `geometryView` at
  // once, even though the interface greys each control out in the other's state. The
  // resolution is flat - a shape has no 2D rendering - so the renderer refuses the
  // surface under `options.flat` rather than drawing a donut the 2D control cannot
  // describe.
  BoardRenderer renderer;
  const VariantSpec v = test::loadVariant("torus");
  const Position p = Position::startPosition(v);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  BoardOptions options = renderer.options();
  options.surface = true;
  options.flat = true;
  renderer.setOptions(options);
  const InstanceSet set = renderer.buildInstances(view::PositionView::capture(p), cfg);
  CHECK(set.surfaceVertices.empty());
  CHECK(set.surfaceIndices.empty());
  // It is the ordinary board underneath, not nothing at all.
  CHECK_FALSE(set.instances.empty());
}
#endif

TEST_CASE("a glued board marks each seam with the colour of where it leads", "[render]") {
  // One cyan rail per edge is not enough information: a cylinder and a Moebius band
  // draw the identical picture, and the difference between them is the whole game. So
  // every glued face gets its own rail, coloured by the portal it belongs to, and the
  // two ends of one portal match.
  BoardRenderer renderer;
  const view::Theme theme = renderer.theme();

  const VariantSpec box = test::loadVariant("standard");
  const Position bp = Position::startPosition(box);
  const view::ViewConfig boxCfg = view::ViewConfig::forBoard(box.dims);
  const view::SeamMap boxSeams = view::SeamMap::build(box, boxCfg, theme);
  const InstanceSet plain =
      renderer.buildInstances(view::PositionView::capture(bp), boxCfg, &boxSeams);
  CHECK(boxSeams.empty());

  const VariantSpec torus = test::loadVariant("torus");
  const Position tp = Position::startPosition(torus);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(torus.dims);
  const view::SeamMap seams = view::SeamMap::build(torus, cfg, theme);
  const InstanceSet glued =
      renderer.buildInstances(view::PositionView::capture(tp), cfg, &seams);

  // Both axes are glued, so every cell on the border carries a rail, and the four
  // corners carry two: 2 * (8 + 14) on Monteiro's 8x14 board.
  CHECK(seams.faces().size() == static_cast<std::size_t>(2 * (8 + 14)));
  // The reference is the same torus board without rails: `plain` above is `standard`, a
  // different board entirely and no longer the same cell count (M26.7a).
  BoardOptions quiet = renderer.options();
  quiet.showSeams = false;
  renderer.setOptions(quiet);
  const InstanceSet torusPlain =
      renderer.buildInstances(view::PositionView::capture(tp), cfg, &seams);
  CHECK(glued.size() == torusPlain.size() + seams.faces().size());

  // Switching the marks off leaves the board alone.
  CHECK(torusPlain.size() < glued.size());
  CHECK_FALSE(plain.instances.empty());
}

namespace {

/// The tiled view's instances for `name` at its start position (M22.2): the renderer's
/// options with the switch set, and the seams the game draws.
struct Tiled {
  VariantSpec v;
  view::ViewConfig cfg;
  view::SeamMap seams;
  Position pos;
  Tiled(const char* name, const view::Theme& theme)
      : v(test::loadVariant(name)),
        cfg(view::ViewConfig::forBoard(v.dims)),
        seams(view::SeamMap::build(v, cfg, theme)),
        pos(Position::startPosition(v)) {}
};

bool sameInstances(const std::vector<Instance>& a, const std::vector<Instance>& b) {
  return a.size() == b.size() &&
         (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(Instance)) == 0);
}

bool sameSet(const InstanceSet& a, const InstanceSet& b) {
  bool batches = true;
  for (std::size_t s = 0; s < a.batches.size(); ++s)
    batches = batches && a.batches[s].first == b.batches[s].first &&
              a.batches[s].count == b.batches[s].count;
  return batches && sameInstances(a.instances, b.instances) &&
         sameInstances(a.shadows, b.shadows) && sameInstances(a.flourish, b.flourish) &&
         a.adjacent.empty() && b.adjacent.empty();
}

}  // namespace

TEST_CASE("the tiled view draws a board's neighbours, and nothing with the switch off",
          "[render]") {
  BoardRenderer renderer;
  const Tiled t("torus", renderer.theme());
  const view::PositionView snap = view::PositionView::capture(t.pos);
  const InstanceSet before = renderer.buildInstances(snap, t.cfg, &t.seams);
  const std::size_t cells = t.v.dims.cellCount();
  REQUIRE(before.adjacent.empty());

  BoardOptions on = renderer.options();
  on.showAdjacent = true;
  on.adjacentAmount = 1.0f;

  SECTION("off, or at amount zero, the instance list is bit-identical to today's") {
    BoardOptions zero = on;
    zero.adjacentAmount = 0.0f;
    renderer.setOptions(zero);
    CHECK(sameSet(renderer.buildInstances(snap, t.cfg, &t.seams), before));
    BoardOptions off = on;
    off.showAdjacent = false;
    renderer.setOptions(off);
    CHECK(sameSet(renderer.buildInstances(snap, t.cfg, &t.seams), before));
    // The flat board's cells too.
    off.flat = true;
    renderer.setOptions(off);
    const InstanceSet flatOff = renderer.buildInstances(snap, t.cfg, &t.seams);
    zero.flat = true;
    renderer.setOptions(zero);
    CHECK(sameSet(renderer.buildInstances(snap, t.cfg, &t.seams), flatOff));
  }

  SECTION("a torus at one ring draws nine boards of cells, the centre opaque") {
    renderer.setOptions(on);
    const InstanceSet set = renderer.buildInstances(snap, t.cfg, &t.seams);
    // The centre is untouched apart from its glued rails, which fade into the blended
    // pass now that their edges lead somewhere.
    CHECK(set.batches[static_cast<std::size_t>(Archetype::Cell)].count ==
          before.batches[static_cast<std::size_t>(Archetype::Cell)].count -
              t.seams.faces().size());
    REQUIRE(set.adjacentCells.size() == set.adjacent.size());
    std::size_t copyCells = 0;
    std::size_t rails = 0;
    const auto& cellBatch =
        set.adjacentBatches[static_cast<std::size_t>(Archetype::Cell)];
    for (std::uint32_t i = 0; i < cellBatch.count; ++i) {
      const Instance& in = set.adjacent[cellBatch.first + i];
      if (set.adjacentCells[cellBatch.first + i].order >= 1 && in.fxCell > 0.0f)
        ++copyCells;
      else
        ++rails;
    }
    CHECK(copyCells + cells == 9 * cells);
    // M26.7b: the seam/portal colour cue is mirrored too - one projected rail per face
    // on each of the eight copies, plus the centre's existing faded rails.
    CHECK(rails == 9 * t.seams.faces().size());
    // Every copy also shows every piece once: 8 copies of 48 (Monteiro's army).
    std::size_t pieces = 0;
    for (std::size_t s = 0; s < set.adjacentBatches.size(); ++s)
      if (s != static_cast<std::size_t>(Archetype::Cell))
        pieces += set.adjacentBatches[s].count;
    CHECK(pieces == 8 * 48);
    // Contact shadows and the plinth stay on the centre.
    CHECK(sameInstances(set.shadows, before.shadows));
    std::uint32_t total = 0;
    for (const auto& b : set.adjacentBatches) total += b.count;
    CHECK(total == set.adjacent.size());
    CHECK(set.adjacent.size() <= view::kAdjacentMaxInstances);
  }

  SECTION("a copy's cell is projected light: its source's colour, lifted, no hardware") {
    const CellId sel = t.v.dims.toCell(Coord::of({4, 1}));
    const CellId dest = t.v.dims.toCell(Coord::of({4, 3}));
    const CellId lastFrom = t.v.dims.toCell(Coord::of({2, 6}));
    const CellId lastTo = t.v.dims.toCell(Coord::of({2, 4}));
    renderer.setLastMove(lastFrom, lastTo);
    renderer.setOptions(on);
    view::PositionView lit = snap;
    lit.setSelected(sel);
    lit.setHighlighted({dest});
    const InstanceSet plain = [&] {
      BoardOptions quiet = on;
      quiet.showAdjacent = false;
      renderer.setOptions(quiet);
      auto r = renderer.buildInstances(lit, t.cfg, &t.seams);
      renderer.setOptions(on);
      return r;
    }();
    const InstanceSet set = renderer.buildInstances(lit, t.cfg, &t.seams);
    // The centre's untinted colour per cell, from the plain (no selection) board.
    std::map<CellId, view::Rgba> centre;
    const auto& pc = plain.batches[static_cast<std::size_t>(Archetype::Cell)];
    for (std::uint32_t i = 0; i < pc.count; ++i) {
      const Instance& in = plain.instances[pc.first + i];
      if (in.fxCell <= 0.0f) continue;
      const auto cell = static_cast<CellId>(in.fxCell / 2.0f - 1.0f);
      centre[cell] = view::Rgba{in.color[0], in.color[1], in.color[2], in.color[3]};
    }
    REQUIRE(centre.size() == cells);
    const view::BoardEdge edge = view::boardEdge(view::layout(t.v.dims, t.cfg));
    const float projected = shaderMaterial(view::Material::Projected, Cut::Plank, 0.0f);
    const auto& cb = set.adjacentBatches[static_cast<std::size_t>(Archetype::Cell)];
    int checked = 0;
    int selectedSeen = 0;
    int targetSeen = 0;
    for (std::uint32_t i = 0; i < cb.count; ++i) {
      const auto& meta = set.adjacentCells[cb.first + i];
      const Instance& in = set.adjacent[cb.first + i];
      if (meta.order == 0 || in.fxCell <= 0.0f) continue;
      // M26.4: the board's colour carried into light - never mixed toward the background.
      const view::Rgba src = view::projectedLight(centre.at(meta.source));
      const float base = view::copyStrength(edge, in.center[0], in.center[1]);
      const bool cue = meta.source == sel || meta.source == dest ||
                       meta.source == lastFrom || meta.source == lastTo;
      const float strength = cue ? std::max(base, view::kProjectionCueFloor) : base;
      CHECK(std::abs(in.color[0] - src.r * strength) < 1e-5f);
      CHECK(std::abs(in.color[1] - src.g * strength) < 1e-5f);
      CHECK(std::abs(in.color[2] - src.b * strength) < 1e-5f);
      CHECK(std::abs(in.color[3] - strength) < 1e-6f);
      // No LED panel and no hardware: a copy is light.
      CHECK(in.material == projected);
      for (float s : in.panelSignal) CHECK(s == 0.0f);
      // M26.7b: every main-board cell cue is mirrored at the same source cell on every
      // copy, before the hologram and falloff are applied.
      if (meta.source == sel) ++selectedSeen;
      if (meta.source == dest) ++targetSeen;
      ++checked;
    }
    CHECK(checked == static_cast<int>(8 * cells));
    CHECK(selectedSeen == 8);
    CHECK(targetSeen == 8);
    // The last move's tint does carry: its copies differ from a plain cell of its parity.
    CHECK(centre.at(lastTo).r != centre.at(t.v.dims.toCell(Coord::of({2, 2}))).r);
  }

  SECTION("every copy instance is light, never LED or hardware (M26.4)") {
    renderer.setOptions(on);
    const InstanceSet set = renderer.buildInstances(snap, t.cfg, &t.seams);
    REQUIRE_FALSE(set.adjacent.empty());
    const float projected = shaderMaterial(view::Material::Projected, Cut::Plank, 0.0f);
    const float hologram = shaderMaterial(view::Material::Hologram, Cut::Plank, 0.0f);
    for (std::size_t i = 0; i < set.adjacent.size(); ++i) {
      const Instance& in = set.adjacent[i];
      const auto& meta = set.adjacentCells[i];
      if (meta.order == 0) continue;  // the centre's faded seam rails
      CHECK(in.material == projected);
      CHECK(in.material != shaderMaterial(view::Material::Led, Cut::Plank, 0.0f));
      CHECK(in.material != hologram);
      CHECK(in.material != shaderMaterial(view::Material::Wood, Cut::Plank, 0.0f));
      CHECK(in.material != shaderMaterial(view::Material::Metal, Cut::Plank, 0.0f));
      CHECK(in.material != shaderMaterial(view::Material::Glass, Cut::Plank, 0.0f));
      for (float s : in.panelSignal) CHECK(s == 0.0f);
    }
    // In neural VR the copies are the implant's light, like the rest of the board there.
    BoardOptions vr = on;
    vr.vrLight = true;
    renderer.setOptions(vr);
    const InstanceSet space = renderer.buildInstances(snap, t.cfg, &t.seams);
    REQUIRE_FALSE(space.adjacent.empty());
    for (std::size_t i = 0; i < space.adjacent.size(); ++i) {
      if (space.adjacentCells[i].order == 0) continue;
      CHECK(space.adjacent[i].material == hologram);
    }
    renderer.setOptions(on);
  }

  SECTION("a selected piece is mirrored with its cue floor on every copy (M26.7b)") {
    const CellId selected = t.v.dims.toCell(Coord::of({4, 4}));
    view::PositionView lit = snap;
    lit.setSelected(selected);
    renderer.setOptions(on);
    const InstanceSet plain = renderer.buildInstances(snap, t.cfg, &t.seams);
    const InstanceSet set = renderer.buildInstances(lit, t.cfg, &t.seams);
    const view::BoardEdge edge = view::boardEdge(view::layout(t.v.dims, t.cfg));
    int selectedCopies = 0;
    for (std::size_t i = 0; i < set.adjacent.size(); ++i) {
      if (set.adjacentCells[i].order == 0) continue;
      const Instance& now = set.adjacent[i];
      if (static_cast<int>(now.fxCell) % 2 == 0) continue;  // cells: pieces only here
      const Instance& old = plain.adjacent[i];
      if (set.adjacentCells[i].source != selected) {
        CHECK(std::memcmp(&now, &old, sizeof(Instance)) == 0);
        continue;
      }
      if (std::memcmp(&now, &old, sizeof(Instance)) == 0) continue;
      ++selectedCopies;
      const float base = view::copyStrength(edge, now.center[0], now.center[1]);
      CHECK(std::abs(now.color[3] - std::max(base, view::kProjectionCueFloor)) < 1e-6f);
      CHECK((now.color[0] != old.color[0] || now.color[1] != old.color[1] ||
             now.color[2] != old.color[2]));
    }
    CHECK(selectedCopies == 8);
  }

  SECTION("hover is mirrored on the centre and every copy (M26.7b)") {
    const CellId hovered = t.v.dims.toCell(Coord::of({3, 7}));
    renderer.setOptions(on);
    const InstanceSet plain = renderer.buildInstances(snap, t.cfg, &t.seams);
    const view::BoardEdge edge = view::boardEdge(view::layout(t.v.dims, t.cfg));
    view::PositionView hot = snap;
    hot.setHover(hovered);
    // Whether the pointer is on the centre or on any one copy, the source cell is hovered
    // everywhere. The copy under the pointer gets no exclusive cue.
    const InstanceSet centreHot = renderer.buildInstances(hot, t.cfg, &t.seams);
    const auto changed = [&](const InstanceSet& a, const InstanceSet& b) {
      int n = 0;
      REQUIRE(a.adjacent.size() == b.adjacent.size());
      for (std::size_t i = 0; i < a.adjacent.size(); ++i) {
        if (std::memcmp(&a.adjacent[i], &b.adjacent[i], sizeof(Instance)) == 0) continue;
        ++n;
        CHECK(a.adjacentCells[i].source == hovered);
        const float base =
            view::copyStrength(edge, a.adjacent[i].center[0], a.adjacent[i].center[1]);
        CHECK(std::abs(a.adjacent[i].color[3] -
                       std::max(base, view::kProjectionCueFloor)) < 1e-6f);
      }
      return n;
    };
    CHECK(changed(centreHot, plain) == 8);
  }

  SECTION("one ring: every copy cell's opacity is its own projector strength (M26.4)") {
    renderer.setOptions(on);
    const InstanceSet set = renderer.buildInstances(snap, t.cfg, &t.seams);
    for (const Instance& in : set.instances) CHECK(in.color[3] == 1.0f);
    const view::BoardEdge edge = view::boardEdge(view::layout(t.v.dims, t.cfg));
    int copies = 0;
    float nearest = 0.0f;
    float farthest = 1.0f;
    const auto& cellBatch =
        set.adjacentBatches[static_cast<std::size_t>(Archetype::Cell)];
    for (std::uint32_t i = 0; i < cellBatch.count; ++i) {
      const auto& meta = set.adjacentCells[cellBatch.first + i];
      const Instance& in = set.adjacent[cellBatch.first + i];
      if (meta.order == 0 || in.fxCell <= 0.0f) continue;
      // The tiled view draws the ring that touches the board and nothing beyond it.
      CHECK(meta.order == 1);
      const float s = view::copyStrength(edge, in.center[0], in.center[1]);
      CHECK(std::abs(in.color[3] - s) < 1e-6f);
      CHECK(s > 0.0f);
      CHECK(s <= 1.0f);
      nearest = std::max(nearest, s);
      farthest = std::min(farthest, s);
      ++copies;
    }
    CHECK(copies == static_cast<int>(8 * cells));
    // The cell of a side copy touching the board is the brightest, a diagonal copy's far
    // corner the faintest - the projector, not a ring.
    CHECK(std::abs(nearest - view::projectionStrength(0.5f, edge)) < 1e-6f);
    const float farD = std::hypot(t.v.dims.extent(t.cfg.screenAxes[0]) - 0.5f,
                                  t.v.dims.extent(t.cfg.screenAxes[1]) - 0.5f);
    CHECK(std::abs(farthest - view::projectionStrength(farD, edge)) < 1e-6f);
    // Farthest first within each batch: the blended pass draws back to front.
    for (const auto& batch : set.adjacentBatches) {
      int last = 255;
      for (std::uint32_t i = 0; i < batch.count; ++i) {
        const int order = set.adjacentCells[batch.first + i].order;
        if (order == 0) continue;
        CHECK(order <= last);
        last = order;
      }
    }
  }

  SECTION("mid-arrival the copies grow out of the board and the projector warms up") {
    renderer.setOptions(on);
    const InstanceSet home = renderer.buildInstances(snap, t.cfg, &t.seams);
    BoardOptions mid = on;
    mid.adjacentAmount = 0.5f;
    renderer.setOptions(mid);
    const InstanceSet set = renderer.buildInstances(snap, t.cfg, &t.seams);
    // The centre does not move: the arrival is the motion.
    CHECK(sameInstances(set.shadows, home.shadows));
    const auto central = view::layout(t.v.dims, t.cfg);
    const view::BoardEdge edge = view::boardEdge(central);
    float cx = 0.0f;
    float cy = 0.0f;
    for (const view::Placement& pl : central) {
      cx += pl.x / static_cast<float>(central.size());
      cy += pl.y / static_cast<float>(central.size());
    }
    const auto placementOf = [&](CellId cell) {
      for (const view::Placement& pl : central)
        if (pl.cell == cell) return pl;
      FAIL("no such central cell");
      return central.front();
    };
    const auto& mb = set.adjacentBatches[static_cast<std::size_t>(Archetype::Cell)];
    int ring1 = 0;
    for (std::uint32_t i = 0; i < mb.count; ++i) {
      const auto& meta = set.adjacentCells[mb.first + i];
      const Instance& now = set.adjacent[mb.first + i];
      if (meta.order == 0 || now.fxCell <= 0.0f) continue;
      const view::Placement pl = placementOf(meta.source);
      // M26.4 round 1: a copy still over the main board is not drawn - only its light
      // past the board's edge is - so the copies never paint over the real board.
      CHECK(view::edgeDistance(edge, now.center[0], now.center[1]) > 0.0f);
      // It is on its copy's way in: the same cell is drawn between the board and its
      // settled place, and the projector is fainter than it will be there.
      const float e = view::adjacentReveal(0.5f, meta.order);
      const float homeX = pl.x + (now.center[0] - pl.x) / e;
      const float homeY = pl.y + (now.center[1] - pl.y) / e;
      CHECK(std::hypot(now.center[0] - cx, now.center[1] - cy) <
            std::hypot(homeX - cx, homeY - cy));
      CHECK(now.center[2] == pl.z);
      const float strength = view::copyStrength(edge, homeX, homeY);
      CHECK(now.color[3] < strength);
      CHECK(std::abs(now.color[3] - e * strength *
                                        view::projectionMask(edge, now.center[0],
                                                             now.center[1])) < 1e-6f);
      if (meta.order == 1) ++ring1;
    }
    // Half the ring is still hidden over the board, the half past its edge has appeared.
    CHECK(mb.count <
          home.adjacentBatches[static_cast<std::size_t>(Archetype::Cell)].count);
    CHECK(ring1 > 0);
  }

  SECTION("at every amount, no copy light is drawn over the main board (M26.4 round 1)") {
    // The review's test: for every amount in (0, 1), no drawn copy cell or piece has
    // non-zero alpha while its centre is inside the board's footprint. The aperture is
    // applied where the copy is drawn now, not at its settled place.
    const auto central = view::layout(t.v.dims, t.cfg);
    const view::BoardEdge edge = view::boardEdge(central);
    renderer.setOptions(on);
    std::size_t lastDrawn = 0;
    for (int k = 1; k <= 20; ++k) {
      const float amount = static_cast<float>(k) / 20.0f;
      CAPTURE(amount);
      BoardOptions mid = on;
      mid.adjacentAmount = amount;
      renderer.setOptions(mid);
      const InstanceSet set = renderer.buildInstances(snap, t.cfg, &t.seams);
      std::size_t drawn = 0;
      for (std::size_t i = 0; i < set.adjacent.size(); ++i) {
        // The centre's faded glued rails ride the same batch and are not copy light.
        if (set.adjacentCells[i].order == 0) continue;
        const Instance& in = set.adjacent[i];
        if (in.fxCell <= 0.0f) continue;
        ++drawn;
        CHECK(in.color[3] > 0.0f);
        CHECK(view::edgeDistance(edge, in.center[0], in.center[1]) > 0.0f);
      }
      // The arrival is visible from early on (it grows out of the edge), only ever shows
      // more of the ring as it travels, and draws all of it once arrived.
      if (amount >= 0.5f) CHECK(drawn > 0);
      CHECK(drawn >= lastDrawn);
      lastDrawn = drawn;
    }
    renderer.setOptions(on);
  }

  SECTION("every glued 2-D board copies whole boards: cells and pieces") {
    for (const char* name : {"cylinder", "mobius", "klein"}) {
      CAPTURE(name);
      const Tiled g(name, renderer.theme());
      renderer.setOptions(on);
      const InstanceSet set =
          renderer.buildInstances(view::PositionView::capture(g.pos), g.cfg, &g.seams);
      const auto copies = view::adjacentCopies(g.v, g.cfg, 1);
      std::size_t copyInstances = 0;
      for (const auto& m : set.adjacentCells)
        if (m.order >= 1) ++copyInstances;
      const std::size_t n = g.v.dims.cellCount();
      // Every copy is a whole board: its cells and its pieces.
      std::size_t pieceCount = 0;
      for (CellId c = 0; c < n; ++c)
        if (!g.pos.at(c).empty()) ++pieceCount;
      CHECK(copyInstances ==
            (copies.size() - 1) * (n + pieceCount + g.seams.faces().size()));
      CHECK(copies.size() ==
            (std::string(name) == "klein" ? std::size_t{9} : std::size_t{3}));
    }
  }

  SECTION("no seams on a board with nowhere to go") {
    const Tiled box("standard", renderer.theme());
    renderer.setOptions(on);
    const view::PositionView bs = view::PositionView::capture(box.pos);
    const InstanceSet set = renderer.buildInstances(bs, box.cfg, &box.seams);
    CHECK(set.adjacent.empty());
    BoardOptions off = on;
    off.showAdjacent = false;
    renderer.setOptions(off);
    CHECK(sameSet(set, renderer.buildInstances(bs, box.cfg, &box.seams)));
  }

  SECTION("a legal target is marked on the copy its move reaches (M26.3)") {
    // The copies are the same board shown again, so a target is marked on the copy the
    // route travels into - named by (step, source), never on every copy that happens to
    // show that source.
    const CellId target = t.v.dims.toCell(Coord::of({0, 7}));
    const CellId other = t.v.dims.toCell(Coord::of({2, 3}));
    const auto central = view::layout(t.v.dims, t.cfg);
    const auto homeOf = [&](CellId c) {
      for (const view::Placement& pl : central)
        if (pl.cell == c) return pl;
      FAIL("no such cell");
      return view::Placement{};
    };
    const float w = static_cast<float>(t.v.dims.extent(t.cfg.screenAxes[0]));
    const float h = static_cast<float>(t.v.dims.extent(t.cfg.screenAxes[1]));

    renderer.setOptions(on);
    const InstanceSet plain = renderer.buildInstances(snap, t.cfg, &t.seams);
    BoardOptions lit = on;
    lit.adjacentHighlights = {{0, 1, target}, {1, 0, other}};
    renderer.setOptions(lit);
    const InstanceSet set = renderer.buildInstances(snap, t.cfg, &t.seams);
    renderer.setOptions(on);
    REQUIRE(set.adjacent.size() == plain.adjacent.size());

    // The target's whole colour: the centre's own cue (the parity fill mixed with moss,
    // exactly as a legal destination is drawn) lifted into the projector's light, and the
    // strength of that cell's own place (M26.4).
    const view::Theme& theme = renderer.theme();
    const view::BoardEdge edge = view::boardEdge(central);
    const auto expected = [&](CellId source, const Instance& at) {
      const Coord co = t.v.dims.toCoord(source);
      std::uint8_t drawn[3] = {};
      std::size_t count = 0;
      for (std::uint8_t a : t.cfg.screenAxes) drawn[count++] = a;
      const int parity = squareParity(co, drawn, count, false);
      view::Rgba c = (parity % 2 == 0) ? theme.boardDark : theme.boardLight;
      // A target that would take something is marked as a capture, as on the centre.
      const view::Rgba cue = snap.at(source).empty() ? theme.moss : theme.blood;
      const float k = snap.at(source).empty() ? 0.72f : 0.62f;
      c = {c.r + (cue.r - c.r) * k, c.g + (cue.g - c.g) * k, c.b + (cue.b - c.b) * k,
           c.a};
      c = view::projectedLight(c);
      const float base = view::copyStrength(edge, at.center[0], at.center[1]);
      const float strength = std::max(base, view::kProjectionCueFloor);
      c.r *= strength;
      c.g *= strength;
      c.b *= strength;
      c.a = strength;
      return c;
    };
    const view::Placement& homeTarget = homeOf(target);
    const view::Placement& homeOther = homeOf(other);
    int marked = 0;
    int onTargetCopy = 0;
    int onOtherCopy = 0;
    for (std::size_t i = 0; i < set.adjacent.size(); ++i) {
      if (std::memcmp(&set.adjacent[i], &plain.adjacent[i], sizeof(Instance)) == 0)
        continue;
      ++marked;
      const Instance& now = set.adjacent[i];
      const auto& meta = set.adjacentCells[i];
      REQUIRE(meta.order == 1);
      CellId markedSource = kInvalidCell;
      if (meta.source == target && now.center[0] == homeTarget.x &&
          now.center[1] == homeTarget.y + h && now.center[2] == homeTarget.z) {
        ++onTargetCopy;
        markedSource = target;
      } else if (meta.source == other && now.center[0] == homeOther.x + w &&
                 now.center[1] == homeOther.y && now.center[2] == homeOther.z) {
        ++onOtherCopy;
        markedSource = other;
      } else {
        FAIL("a copy cell other than the route's own is marked");
      }
      const view::Rgba want = expected(markedSource, now);
      CHECK(std::abs(now.color[0] - want.r) < 1e-5f);
      CHECK(std::abs(now.color[1] - want.g) < 1e-5f);
      CHECK(std::abs(now.color[2] - want.b) < 1e-5f);
      CHECK(std::abs(now.color[3] - want.a) < 1e-6f);
    }
    CHECK(marked == 2);
    CHECK(onTargetCopy == 1);
    CHECK(onOtherCopy == 1);

    // No legal-move marks at all means no copy changes.
    BoardOptions quiet = lit;
    quiet.showLegalMoves = false;
    renderer.setOptions(quiet);
    CHECK(sameInstances(renderer.buildInstances(snap, t.cfg, &t.seams).adjacent,
                        plain.adjacent));
    renderer.setOptions(on);
    // And with the switch off the marks change nothing, exactly as every other option.
    BoardOptions off = on;
    off.showAdjacent = false;
    renderer.setOptions(off);
    const InstanceSet offPlain = renderer.buildInstances(snap, t.cfg, &t.seams);
    off.adjacentHighlights = lit.adjacentHighlights;
    renderer.setOptions(off);
    CHECK(sameInstances(renderer.buildInstances(snap, t.cfg, &t.seams).adjacent,
                        offPlain.adjacent));
    renderer.setOptions(on);
  }
}

TEST_CASE("a seam crossing with the copies on draws no portal (M26.3)", "[render]") {
  // With the tiled view drawn the piece slides across the tiled plane into the copy it
  // lands in, so there is no portal to open - and no cut for the move camera to make.
  // With the copies off the portal is exactly what it always was.
  const VariantSpec v = test::loadVariant("cylinder");
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const view::Theme theme = BoardRenderer{}.theme();
  const view::SeamMap seams = view::SeamMap::build(v, cfg, theme);
  auto pos = fromFen(v, "8/8/8/8/8/8/8/7R w - - 0 1");
  REQUIRE(pos.has_value());
  const auto central = view::layout(v.dims, cfg);
  const auto copies = view::adjacentCopies(v, cfg, view::kAdjacentRings);
  Move m;
  m.from = v.dims.toCell(Coord::of({7, 0}));  // h1
  m.to = v.dims.toCell(Coord::of({0, 0}));    // a1, one step across the file seam
  const view::MovePath path =
      view::tracePath(v, *pos, v.findPiece("rook"), Color::White, m);
  REQUIRE(path.steps.back().kind == view::StepKind::Portal);
  const view::TiledPath tiled = view::tiledPath(v, cfg, copies, central, path);
  REQUIRE(tiled.onCopy());
  // The position the move has already produced: the handoff draws the mover from here.
  auto after = fromFen(v, "8/8/8/8/8/8/8/R7 w - - 0 1");
  REQUIRE(after.has_value());
  const view::PositionView snap = view::PositionView::capture(*after);
  const auto portals = [](const InstanceSet& set) {
    return set.batches[static_cast<std::size_t>(Archetype::Portal)].count;
  };

  view::MoveAnimation plain;
  plain.start(cfg, central, seams, theme, path, 0.12f);
  for (int i = 0; i < 500 && plain.active() && plain.openPortals().empty(); ++i)
    plain.advance(0.005f);
  REQUIRE_FALSE(plain.openPortals().empty());
  CHECK(portals(BoardRenderer{}.buildInstances(snap, cfg, &seams, &plain)) > 0);

  view::MoveAnimation moved;
  moved.start(cfg, tiled.route, seams, theme, tiled.path, 0.12f, &tiled.route);
  REQUIRE(moved.active());
  REQUIRE(moved.routePlacements().size() == tiled.route.size());
  for (int i = 0; i <= 40; ++i) {
    moved.setProgress(static_cast<float>(i) / 40.0f);
    CHECK(moved.openPortals().empty());
  }
  // Mid-flight the piece is drawn where the copies put the cell it is on, and the copy it
  // will land on still waits for it.
  const view::Placement& end = tiled.route.back();
  const std::size_t tower = static_cast<std::size_t>(Archetype::Tower);
  const auto towersAtEnd = [&](const InstanceSet& s) {
    int n = 0;
    const auto& batch = s.adjacentBatches[tower];
    for (std::uint32_t i = 0; i < batch.count; ++i) {
      const Instance& in = s.adjacent[batch.first + i];
      if (in.center[0] == end.x && in.center[1] == end.y) ++n;
    }
    return n;
  };
  // The copies are drawn, as they are while such a move plays.
  BoardRenderer drawn;
  BoardOptions tiledOn = drawn.options();
  tiledOn.showAdjacent = true;
  tiledOn.adjacentAmount = 1.0f;
  drawn.setOptions(tiledOn);
  moved.setProgress(0.5f);
  const InstanceSet mid = drawn.buildInstances(snap, cfg, &seams, &moved);
  CHECK(portals(mid) == 0);
  CHECK(towersAtEnd(mid) == 0);

  // At the landing the flight has faded out (M26.3's cross-fade) and the copy's own piece
  // is there, at the copy's strength: nothing to jump to when the animation ends.
  moved.setProgress(1.0f);
  const InstanceSet set = drawn.buildInstances(snap, cfg, &seams, &moved);
  CHECK(portals(set) == 0);
  CHECK(set.batches[tower].count == 0);  // no opaque mover left standing on the board
  REQUIRE(towersAtEnd(set) == 1);
  const auto& batch = set.adjacentBatches[tower];
  const float landed = view::copyStrength(view::boardEdge(central), end.x, end.y);
  for (std::uint32_t i = 0; i < batch.count; ++i) {
    const Instance& in = set.adjacent[batch.first + i];
    if (in.center[0] != end.x || in.center[1] != end.y) continue;
    CHECK(std::abs(in.color[3] - landed) < 1e-6f);
  }
  // And the piece is shown on its central-board cell as the flight reaches the copy: the
  // real board holds the position too, so the hand-over is the same square twice.
  const view::Placement* home = nullptr;
  for (const view::Placement& pl : central)
    if (pl.cell == tiled.path.to) home = &pl;
  REQUIRE(home != nullptr);
  bool onBoard = false;
  const auto& fb = set.flourishBatches[tower];
  for (std::uint32_t i = 0; i < fb.count; ++i) {
    const Instance& in = set.flourish[fb.first + i];
    if (in.center[0] == home->x && in.center[1] == home->y) {
      onBoard = true;
      CHECK(std::abs(in.color[3] - 1.0f) < 1e-5f);
    }
  }
  CHECK(onBoard);
}

TEST_CASE("a portal is a doorway standing across its seam",
          "[render]") {  // The portal used to be drawn with the flat cell slab, which
                         // lies on the board however
  // it is scaled - so a portal on a vertical file seam came out horizontal. It is a cube
  // now, scaled thin on the axis it faces.
  const VariantSpec v = test::loadVariant("cylinder");
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const view::Theme theme = BoardRenderer{}.theme();
  const view::SeamMap seams = view::SeamMap::build(v, cfg, theme);

  auto pos = fromFen(v, "8/8/8/8/8/8/8/R7 w - - 0 1");
  REQUIRE(pos.has_value());
  const PieceTypeId rook = v.findPiece("rook");
  Move m;
  m.from = v.dims.toCell(Coord::of({0, 0}));
  m.to = v.dims.toCell(Coord::of({6, 0}));
  const view::MovePath path = view::tracePath(v, *pos, rook, Color::White, m);

  view::MoveAnimation anim;
  anim.start(cfg, view::layout(v.dims, cfg), seams, theme, path, 0.12f);
  for (int i = 0; i < 500 && anim.active() && anim.openPortals().empty(); ++i) {
    anim.advance(0.005f);
  }
  REQUIRE_FALSE(anim.openPortals().empty());

  const InstanceSet set = BoardRenderer{}.buildInstances(
      view::PositionView::capture(*pos), cfg, &seams, &anim);
  const auto& batch = set.batches[static_cast<std::size_t>(Archetype::Portal)];
  REQUIRE(batch.count > 0);
  for (std::uint32_t i = 0; i < batch.count; ++i) {
    const Instance& iris = set.instances[batch.first + i];
    // Thin across the file seam (X), wide along it (Y), tall (Z): a vertical doorway.
    CHECK(iris.scale[0] < iris.scale[1]);
    CHECK(iris.scale[0] < iris.scale[2]);
  }
}

TEST_CASE("pieces get a shape from how they move", "[render]") {
  // A variant can declare a piece nobody anticipated, so a shape has to be derivable.
  const VariantSpec v = test::loadVariant("standard");
  REQUIRE(archetypeFor(v.pieces[v.findPiece("pawn")]) == Archetype::Dome);
  // M26.7a: the backward pawn is the pawn's figure with a collar turned down - its own
  // archetype, so a pawn and a backward pawn never look alike.
  const VariantSpec torus = test::loadVariant("torus");
  REQUIRE(archetypeFor(torus.pieces[torus.findPiece("pawn")]) == Archetype::Dome);
  REQUIRE(archetypeFor(torus.pieces[torus.findPiece("backward pawn")]) ==
          Archetype::Chevron);
  REQUIRE(archetypeFor(v.pieces[v.findPiece("king")]) == Archetype::Monolith);
  REQUIRE(archetypeFor(v.pieces[v.findPiece("rook")]) == Archetype::Tower);
  REQUIRE(archetypeFor(v.pieces[v.findPiece("bishop")]) == Archetype::Spire);
  REQUIRE(archetypeFor(v.pieces[v.findPiece("queen")]) == Archetype::Crown);
  REQUIRE(archetypeFor(v.pieces[v.findPiece("knight")]) == Archetype::Wedge);

  // A piece that needs three axes at once only exists above two dimensions, and gets a
  // shape that says so.
  const VariantSpec cube = test::loadVariant("cube5");
  REQUIRE(archetypeFor(cube.pieces[cube.findPiece("unicorn")]) == Archetype::Horn);

  // Height encodes value, so an unfamiliar army still reads at a glance.
  REQUIRE(heightFor(v.pieces[v.findPiece("king")]) >
          heightFor(v.pieces[v.findPiece("pawn")]));
  REQUIRE(heightFor(v.pieces[v.findPiece("queen")]) >
          heightFor(v.pieces[v.findPiece("pawn")]));

  // An explicit declaration always wins over the inference.
  PieceTypeDef custom;
  custom.name = "thing";
  custom.shape = "horn";
  custom.heightPermille = 1500;
  REQUIRE(archetypeFor(custom) == Archetype::Horn);
  REQUIRE(heightFor(custom) == 1.5f);
  // And an unknown name falls back rather than failing - a variant is never unplayable
  // for want of a model.
  custom.shape = "tesseract";
  REQUIRE(archetypeFor(custom) == Archetype::Tower);
}

// M26.7a review fix 1: the backward pawn's mesh is radially symmetric, so nothing in it
// can "point its way" - the silhouette itself has to differ from a pawn's, or the two
// read as one piece. The mesh is rasterised side-on (x against z) into a mask, the way
// the eye sees a figure in front of the camera, and the two masks must differ by a wide
// margin.
TEST_CASE("the backward pawn's silhouette is not a pawn's", "[render]") {
  const MeshLibrary lib = MeshLibrary::build();
  constexpr int kW = 64, kH = 96;
  const auto mask = [&](Archetype which) {
    std::vector<bool> m(static_cast<std::size_t>(kW * kH), false);
    const MeshRange& r = lib.ranges[static_cast<std::size_t>(which)];
    const auto vert = [&](std::uint32_t k) -> const MeshVertex& {
      return lib.vertices[static_cast<std::size_t>(r.vertexOffset) +
                          lib.indices[r.firstIndex + k]];
    };
    for (std::uint32_t k = 0; k + 2 < r.indexCount; k += 3) {
      // Sample the triangle densely: its edges, which for a swept figure bound the mask.
      for (int a = 0; a <= 24; ++a) {
        for (int b = 0; a + b <= 24; ++b) {
          const float u = static_cast<float>(a) / 24.0f,
                      v = static_cast<float>(b) / 24.0f, w = 1.0f - u - v;
          const float x =
              u * vert(k).pos[0] + v * vert(k + 1).pos[0] + w * vert(k + 2).pos[0];
          const float z =
              u * vert(k).pos[2] + v * vert(k + 1).pos[2] + w * vert(k + 2).pos[2];
          const int px = static_cast<int>((x + 0.5f) * kW);
          const int pz = static_cast<int>(z * 128.0f);  // 128 px per local unit of height
          if (px >= 0 && px < kW && pz >= 0 && pz < kH)
            m[static_cast<std::size_t>(pz * kW + px)] = true;
        }
      }
    }
    return m;
  };
  const auto pawn = mask(Archetype::Dome);
  const auto back = mask(Archetype::Chevron);
  int both = 0, either = 0;
  for (std::size_t i = 0; i < pawn.size(); ++i) {
    both += (pawn[i] && back[i]) ? 1 : 0;
    either += (pawn[i] || back[i]) ? 1 : 0;
  }
  REQUIRE(either > 0);
  const float iou = static_cast<float>(both) / static_cast<float>(either);
  CAPTURE(iou);
  // The old chevron (a bulge and the pawn's own point) scored about 0.9 here.
  CHECK(iou < 0.75f);

  // The width above the stem: the pawn narrows to its point, the backward pawn's head is
  // its widest part, a cup, so at 0.5 of the height it is at least half as wide again.
  const auto widthAt = [&](const std::vector<bool>& m, int row) {
    int w = 0;
    for (int x = 0; x < kW; ++x) w += m[static_cast<std::size_t>(row * kW + x)] ? 1 : 0;
    return w;
  };
  CHECK(widthAt(back, 62) >= widthAt(pawn, 62) * 3 / 2);
}

TEST_CASE("every archetype produces a usable mesh", "[render]") {
  const MeshLibrary lib = MeshLibrary::build();
  REQUIRE_FALSE(lib.vertices.empty());
  for (std::size_t i = 0; i < static_cast<std::size_t>(Archetype::Count); ++i) {
    CAPTURE(archetypeName(static_cast<Archetype>(i)));
    const MeshRange& r = lib.ranges[i];
    REQUIRE(r.indexCount > 0);
    REQUIRE(r.indexCount % 3 == 0);
    // Indices are relative to the range's vertex offset, so every one must land inside
    // that archetype's own vertices - a stray index would draw another piece's geometry.
    std::uint16_t maxIndex = 0;
    for (std::uint32_t k = 0; k < r.indexCount; ++k) {
      maxIndex = std::max(maxIndex, lib.indices[r.firstIndex + k]);
    }
    REQUIRE(static_cast<std::size_t>(r.vertexOffset) + maxIndex < lib.vertices.size());
  }

  // M17.25: every archetype that is a piece also builds a valid icon-faced cylinder,
  // and every archetype that is *not* a piece has an empty range rather than a stray
  // mesh. Same buffer, so the same index-bounds check applies.
  for (std::size_t i = 0; i < static_cast<std::size_t>(Archetype::Count); ++i) {
    CAPTURE(archetypeName(static_cast<Archetype>(i)));
    const PieceIcon icon = pieceIcon(IconStyle::Primitive, static_cast<Archetype>(i));
    const MeshRange& r = lib.cylinderRanges[i];
    if (icon.fills.empty()) {
      CHECK(r.indexCount == 0);
      continue;
    }
    REQUIRE(r.indexCount > 0);
    REQUIRE(r.indexCount % 3 == 0);
    std::uint16_t maxIndex = 0;
    for (std::uint32_t k = 0; k < r.indexCount; ++k) {
      maxIndex = std::max(maxIndex, lib.indices[r.firstIndex + k]);
    }
    REQUIRE(static_cast<std::size_t>(r.vertexOffset) + maxIndex < lib.vertices.size());
  }

  // M17.26: every archetype that is a piece also builds a valid token disc, with the
  // same buffer/index-bounds contract; a non-piece has an empty range.
  for (std::size_t i = 0; i < static_cast<std::size_t>(Archetype::Count); ++i) {
    CAPTURE(archetypeName(static_cast<Archetype>(i)));
    const PieceIcon icon = pieceIcon(IconStyle::Primitive, static_cast<Archetype>(i));
    const MeshRange& r = lib.discRanges[i];
    if (icon.fills.empty()) {
      CHECK(r.indexCount == 0);
      continue;
    }
    REQUIRE(r.indexCount > 0);
    REQUIRE(r.indexCount % 3 == 0);
    std::uint16_t maxIndex = 0;
    for (std::uint32_t k = 0; k < r.indexCount; ++k) {
      maxIndex = std::max(maxIndex, lib.indices[r.firstIndex + k]);
    }
    REQUIRE(static_cast<std::size_t>(r.vertexOffset) + maxIndex < lib.vertices.size());
  }
}

TEST_CASE("a token disc is a closed, round, plain-white solid", "[render]") {
  // M17.26. The disc is the flat view's token circle carried into the shape view: a real
  // cylinder - two round caps and a round wall - not the icon's own outline stamped into
  // a slab. Its vertices are plain white, exactly like the icon mesh's, because the token
  // colour is the *instance's* and is read fresh off the theme every frame; baking it
  // here would freeze the disc to whichever theme was live when the mesh was built.
  const MeshLibrary lib = MeshLibrary::build();
  constexpr Archetype kPieces[] = {
      Archetype::Dome,  Archetype::Tower,    Archetype::Wedge, Archetype::Spire,
      Archetype::Crown, Archetype::Monolith, Archetype::Horn,  Archetype::Chevron};
  using Key = std::array<int, 3>;
  using Edge = std::pair<Key, Key>;
  const auto key = [](float x, float y, float z) {
    return Key{static_cast<int>(std::lround(x * 10000.0f)),
               static_cast<int>(std::lround(y * 10000.0f)),
               static_cast<int>(std::lround(z * 10000.0f))};
  };
  for (const Archetype a : kPieces) {
    CAPTURE(archetypeName(a));
    const auto i = static_cast<std::size_t>(a);
    const MeshRange& r = lib.discRanges[i];
    REQUIRE(r.indexCount > 0);

    float maxRadius = 0.0f;
    float minPositiveRadius = 1e9f;
    for (std::uint32_t k = 0; k < r.indexCount; ++k) {
      const std::uint16_t local = lib.indices[r.firstIndex + k];
      const MeshVertex& v =
          lib.vertices[static_cast<std::size_t>(r.vertexOffset) + local];
      // Colour lives in the instance, never the mesh. Full white, every vertex.
      CHECK(v.color[0] == 1.0f);
      CHECK(v.color[1] == 1.0f);
      CHECK(v.color[2] == 1.0f);
      CHECK(v.color[3] == 1.0f);
      // The wall is a true circle: every *rim* vertex sits at one radius. Cap centres
      // are at radius zero and are allowed to be the only ones there.
      const float radius = std::sqrt(v.pos[0] * v.pos[0] + v.pos[1] * v.pos[1]);
      if (radius > 1e-4f) {
        maxRadius = std::max(maxRadius, radius);
        minPositiveRadius = std::min(minPositiveRadius, radius);
      }
    }
    // Round, not the icon's outline: all rim vertices share the disc's radius.
    CHECK(std::abs(maxRadius - minPositiveRadius) < 1e-4f);
    CHECK(maxRadius > 0.05f);
  }
  // The surface is closed: every geometric edge is shared by an even number of
  // triangles, so the caps and wall really meet rather than leaving a crack.
  for (const Archetype a : kPieces) {
    CAPTURE(archetypeName(a));
    const auto i = static_cast<std::size_t>(a);
    const MeshRange& r = lib.discRanges[i];
    std::map<Edge, int> edges;
    for (std::uint32_t k = 0; k + 2 < r.indexCount; k += 3) {
      Key tri[3];
      for (int c = 0; c < 3; ++c) {
        const std::uint16_t local =
            lib.indices[r.firstIndex + k + static_cast<std::uint32_t>(c)];
        const MeshVertex& v =
            lib.vertices[static_cast<std::size_t>(r.vertexOffset) + local];
        tri[c] = key(v.pos[0], v.pos[1], v.pos[2]);
      }
      for (int c = 0; c < 3; ++c) {
        Edge e{tri[c], tri[(c + 1) % 3]};
        if (e.second < e.first) std::swap(e.first, e.second);
        edges[e] += 1;
      }
    }
    for (const auto& [edge, uses] : edges) {
      INFO("edge (" << edge.first[0] << "," << edge.first[1] << "," << edge.first[2]
                    << ")-(" << edge.second[0] << "," << edge.second[1] << ","
                    << edge.second[2] << ")");
      CHECK(uses >= 2);
      CHECK(uses % 2 == 0);
    }
  }
}

TEST_CASE("the disc instance carries the token colour live from the theme", "[render]") {
  // M17.26. The token colour must come from the disc *instance*, read off the current
  // theme each time instances are built - the same way the icon instance reads
  // whitePiece/blackPiece - so a palette switch repaints the disc with no mesh rebuild.
  // Baking theme_.pieceToken into the mesh would have failed this: MeshLibrary::build()
  // runs once and setTheme never reruns it.
  BoardRenderer renderer;
  const VariantSpec v = test::loadVariant("torus");
  const Position p = Position::startPosition(v);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  BoardOptions options = renderer.options();
  options.surface = true;
  options.shapePieceCylinders = true;
  renderer.setOptions(options);

  const auto near = [](float x, float y) { return std::abs(x - y) < 1e-5f; };
  const auto countsDiscs = [&](const InstanceSet& set) {
    std::size_t discs = 0;
    for (std::size_t sh = 0; sh < static_cast<std::size_t>(Archetype::Count); ++sh) {
      CHECK(set.discCounts[sh] <= set.batches[sh].count);
      discs += set.discCounts[sh];
    }
    return discs;
  };

  const view::Theme firstTheme = renderer.theme();
  const InstanceSet first = renderer.buildInstances(view::PositionView::capture(p), cfg);
  std::size_t occupied = 0;
  for (CellId c = 0; c < p.cellCount(); ++c) occupied += p.isEmpty(c) ? 0u : 1u;
  REQUIRE(countsDiscs(first) == occupied);  // one disc per surface piece
  for (std::size_t sh = 0; sh < static_cast<std::size_t>(Archetype::Count); ++sh) {
    const auto& batch = first.batches[sh];
    for (std::uint32_t k = 0; k < first.discCounts[sh]; ++k) {
      const Instance& disc = first.instances[batch.first + k];
      CHECK(near(disc.color[0], firstTheme.pieceToken.r));
      CHECK(near(disc.color[1], firstTheme.pieceToken.g));
      CHECK(near(disc.color[2], firstTheme.pieceToken.b));
      CHECK(near(disc.color[3], 1.0f));
      // No check tint on the disc: it is furniture, exactly as in the flat view.
      const bool bloodTinted = near(disc.color[0], firstTheme.blood.r) &&
                               near(disc.color[1], firstTheme.blood.g);
      CHECK_FALSE(bloodTinted);
    }
    // The icon decal after the discs keeps the piece colour, not the token.
    for (std::uint32_t k = first.discCounts[sh]; k < batch.count; ++k) {
      const Instance& icon = first.instances[batch.first + k];
      const bool tokenColoured = near(icon.color[0], firstTheme.pieceToken.r) &&
                                 near(icon.color[1], firstTheme.pieceToken.g) &&
                                 near(icon.color[2], firstTheme.pieceToken.b);
      CHECK_FALSE(tokenColoured);
    }
  }

  // Switching theme repaints the disc on the next build, with no mesh rebuild anywhere.
  const view::Theme other = view::Theme::console();
  REQUIRE_FALSE(near(other.pieceToken.r, firstTheme.pieceToken.r));
  renderer.setTheme(other);
  const InstanceSet second = renderer.buildInstances(view::PositionView::capture(p), cfg);
  REQUIRE(countsDiscs(second) == occupied);
  for (std::size_t sh = 0; sh < static_cast<std::size_t>(Archetype::Count); ++sh) {
    const auto& batch = second.batches[sh];
    for (std::uint32_t k = 0; k < second.discCounts[sh]; ++k) {
      const Instance& disc = second.instances[batch.first + k];
      CHECK(near(disc.color[0], other.pieceToken.r));
      CHECK(near(disc.color[1], other.pieceToken.g));
      CHECK(near(disc.color[2], other.pieceToken.b));
    }
  }
}

TEST_CASE("an icon-faced cylinder is a closed double-sided puck", "[render]") {
  // The puck is a union of one prism per icon sub-polygon, so it is a watertight solid:
  // every *geometric* edge is shared by an even number of triangles, with no crack
  // between a cap and its rim or between two rim quads. Two is the clean count; four is
  // two sub-polygons meeting at a shared corner. Edges are matched by position, not by
  // vertex index, because a hard edge deliberately duplicates vertices for its own normal
  // - the same thing `addBox` does for every face of an ordinary mesh.
  const MeshLibrary lib = MeshLibrary::build();
  constexpr Archetype kPieces[] = {
      Archetype::Dome,  Archetype::Tower,    Archetype::Wedge, Archetype::Spire,
      Archetype::Crown, Archetype::Monolith, Archetype::Horn,  Archetype::Chevron};
  using Key = std::array<int, 3>;
  using Edge = std::pair<Key, Key>;
  const auto key = [](float x, float y, float z) {
    return Key{static_cast<int>(std::lround(x * 10000.0f)),
               static_cast<int>(std::lround(y * 10000.0f)),
               static_cast<int>(std::lround(z * 10000.0f))};
  };
  for (const Archetype a : kPieces) {
    const auto i = static_cast<std::size_t>(a);
    const MeshRange& r = lib.cylinderRanges[i];
    REQUIRE(r.indexCount > 0);
    std::map<Edge, int> edges;
    for (std::uint32_t k = 0; k + 2 < r.indexCount; k += 3) {
      Key tri[3];
      for (int c = 0; c < 3; ++c) {
        const std::uint16_t local =
            lib.indices[r.firstIndex + k + static_cast<std::uint32_t>(c)];
        const MeshVertex& v =
            lib.vertices[static_cast<std::size_t>(r.vertexOffset) + local];
        tri[c] = key(v.pos[0], v.pos[1], v.pos[2]);
      }
      for (int c = 0; c < 3; ++c) {
        Edge e{tri[c], tri[(c + 1) % 3]};
        if (e.second < e.first) std::swap(e.first, e.second);
        edges[e] += 1;
      }
    }
    CAPTURE(archetypeName(a));
    for (const auto& [edge, uses] : edges) {
      INFO("edge (" << edge.first[0] << "," << edge.first[1] << "," << edge.first[2]
                    << ")-(" << edge.second[0] << "," << edge.second[1] << ","
                    << edge.second[2] << ")");
      // Two is the clean count; four is two sub-polygons whose shared corner each
      // contribute their own rim wall. What is forbidden is *one* - a dangling edge, a
      // crack between a cap and its rim or between two rim quads.
      CHECK(uses >= 2);
      CHECK(uses % 2 == 0);
    }
  }
}

TEST_CASE("the puck stamps the same icon on both faces", "[render]") {
  // A flipped seat is a seat the tangent-field walk has turned about-face (M17.18). The
  // whole point of the puck is that a piece reads the same from either side, so both caps
  // must carry the *same* outline - the identical polygon, not a mirrored or reversed
  // pair. A mirrored pair would still pass a naive silhouette/congruence test for a
  // symmetric glyph, so this compares the two caps point-for-point in buffer order, and
  // against the Primitive icon itself.
  const MeshLibrary lib = MeshLibrary::build();
  constexpr Archetype kPieces[] = {
      Archetype::Dome,  Archetype::Tower,    Archetype::Wedge, Archetype::Spire,
      Archetype::Crown, Archetype::Monolith, Archetype::Horn,  Archetype::Chevron};
  for (const Archetype a : kPieces) {
    CAPTURE(archetypeName(a));
    const auto i = static_cast<std::size_t>(a);
    const PieceIcon icon = pieceIcon(IconStyle::Primitive, a);
    std::vector<IconPoint> flat;
    for (const IconPoly& poly : icon.fills) {
      for (const IconPoint& p : poly) flat.push_back(p);
    }

    // The archetype's own vertex span in the shared buffer: contiguous, in build order.
    const std::size_t begin =
        static_cast<std::size_t>(lib.cylinderRanges[i].vertexOffset);
    const std::size_t end =
        i + 1 < static_cast<std::size_t>(Archetype::Count)
            ? static_cast<std::size_t>(lib.cylinderRanges[i + 1].vertexOffset)
            // the last archetype's pucks end where the token discs (the next block) begin
            : static_cast<std::size_t>(lib.discRanges[0].vertexOffset);
    std::vector<MeshVertex> top;
    std::vector<MeshVertex> bottom;
    for (std::size_t v = begin; v < end; ++v) {
      if (lib.vertices[v].normal[2] > 0.9f) {
        top.push_back(lib.vertices[v]);
      } else if (lib.vertices[v].normal[2] < -0.9f) {
        bottom.push_back(lib.vertices[v]);
      }
    }

    REQUIRE(top.size() == flat.size());
    REQUIRE(bottom.size() == flat.size());

    // Recentring: the icon's own centroid, exactly as `addIconCylinder` does.
    float cx = 0.0f;
    float cy = 0.0f;
    for (const IconPoint& p : flat) {
      cx += p.x;
      cy += p.y;
    }
    cx /= static_cast<float>(flat.size());
    cy /= static_cast<float>(flat.size());

    const auto near = [](float x, float y) { return std::abs(x - y) < 1e-5f; };
    for (std::size_t k = 0; k < flat.size(); ++k) {
      // M17.26: the icon is now the decal on the token disc, shrunk to the flat view's
      // glyph-to-circle ratio.
      const float ex = (flat[k].x - cx) * kCylinderDecalScale;
      const float ey = (cy - flat[k].y) * kCylinderDecalScale;
      // The top cap is the icon, the bottom cap is the *same* polygon pushed down.
      CHECK(near(top[k].pos[0], ex));
      CHECK(near(top[k].pos[1], ey));
      CHECK(near(top[k].pos[2], kCylinderHalfThick));
      CHECK(near(bottom[k].pos[0], ex));
      CHECK(near(bottom[k].pos[1], ey));
      CHECK(near(bottom[k].pos[2], -kCylinderHalfThick));
    }
  }
}

TEST_CASE("a 2-D board renders with no validation errors", "[render][gpu]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  const Frame f = renderVariant("standard");
  CAPTURE(f.messages);
  REQUIRE(f.validationErrors == 0);

  REQUIRE(f.image.width == 512);
  REQUIRE(f.image.height == 384);
  REQUIRE(f.image.rgba.size() == 512u * 384u * 4u);

  // Something was actually drawn, and it is not a solid fill. The ground comes from the
  // theme rather than being written out here: a retheme is allowed, a board that stops
  // being drawn is not.
  const view::Theme theme = BoardRenderer{}.theme();
  const auto byte = [](float v) {
    return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
  };
  const Image::Rgba background{byte(theme.ink.r), byte(theme.ink.g), byte(theme.ink.b),
                               255};
  const int coverage = f.image.coveragePerMille(background);
  CAPTURE(coverage);
  REQUIRE(coverage > 200);
  REQUIRE(coverage < 1000);
  // Shading over two cell colours and two piece colours gives a wide palette; a single
  // flat colour would mean the instance data never reached the shader.
  REQUIRE(f.image.distinctColors() > 8);
  // The camera frames the board with margin, so the corners stay background.
  REQUIRE(f.image.at(0, 0) == background);
  REQUIRE(f.image.at(511, 0) == background);

  REQUIRE(writePpm(f.image, capturePath("standard")).has_value());
}

TEST_CASE("rendering is deterministic", "[render][gpu]") {
  // Two identical frames must be bit-identical. Without this, an image assertion is
  // untrustworthy and every later golden would be flaky.
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  const Frame a = renderVariant("standard");
  const Frame b = renderVariant("standard");
  REQUIRE(a.image.rgba == b.image.rgba);
}

TEST_CASE("highlighting changes the picture", "[render][gpu]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  const Frame plain = renderVariant("standard", 512, 384, /*highlight=*/false);
  const Frame lit = renderVariant("standard", 512, 384, /*highlight=*/true);
  REQUIRE(plain.image.rgba != lit.image.rgba);
  REQUIRE(lit.validationErrors == 0);
}

TEST_CASE("3-D and 4-D boards render, and look different from each other",
          "[render][gpu]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  // The theme's ground: a brown-biased near-black, not a neutral grey.
  const Image::Rgba background{13, 11, 10, 255};

  const Frame cube = renderVariant("cube5");
  CAPTURE(cube.messages);
  REQUIRE(cube.validationErrors == 0);
  REQUIRE(cube.image.coveragePerMille(background) > 150);
  REQUIRE(writePpm(cube.image, capturePath("cube5")).has_value());

  const Frame hyper = renderVariant("hyper4");
  CAPTURE(hyper.messages);
  REQUIRE(hyper.validationErrors == 0);
  // A 4-D board is drawn as a row of sub-boards, so it covers the frame differently.
  REQUIRE(hyper.image.coveragePerMille(background) > 100);
  REQUIRE(writePpm(hyper.image, capturePath("hyper4")).has_value());

  REQUIRE(cube.image.rgba != hyper.image.rgba);
}

TEST_CASE("every shipped variant renders cleanly", "[render][gpu]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  for (const char* name : {"standard", "cylinder", "torus", "mobius", "klein",
                           "mirrorbox", "cube5", "hyper4", "torus3d"}) {
    CAPTURE(name);
    const Frame f = renderVariant(name, 256, 192);
    CAPTURE(f.messages);
    REQUIRE(f.validationErrors == 0);
    REQUIRE(f.image.coveragePerMille(Image::Rgba{13, 11, 10, 255}) > 50);
    REQUIRE(writePpm(f.image, capturePath(name)).has_value());
  }
}

TEST_CASE("a branch connector turns into its rail on a rounded corner", "[render]") {
  // The corner of a timeline elbow used to be two rectangles overlapping at a right
  // angle. A quarter-round fillet is placed in the empty inside of the bend, turned by
  // the instance's roll into the right quadrant. Built with no GPU: it is instance data.
  auto session = app::Session::create(test::loadVariant("5d"));
  REQUIRE(session.has_value());
  app::Session& s = **session;
  const auto click = [&](CellId c) {
    app::Action a;
    a.kind = app::ActionKind::ClickCell;
    a.cell = c;
    REQUIRE(s.apply(a).has_value());
  };
  const auto boardOf = [&](CellId c) {
    const Coord co = s.variant().dims.toCoord(c);
    return std::pair<int, int>{co.c[2], co.c[3]};
  };
  const auto playFirst = [&](bool normal) {
    Move chosen{};
    bool found = false;
    for (const Move& m : s.game().legalMoves()) {
      if ((boardOf(m.from) == boardOf(m.to)) == normal) {
        chosen = m;
        found = true;
        break;
      }
    }
    REQUIRE(found);
    click(chosen.from);
    click(chosen.to);
  };
  playFirst(true);   // White advances.
  playFirst(true);   // Black advances.
  playFirst(false);  // Black travels into the past and branches.
  REQUIRE_FALSE(s.timelineLinks().empty());

  BoardRenderer renderer;
  const view::ViewConfig cfg = view::ViewConfig::forBoard(s.variant().dims);
  const InstanceSet set = renderer.buildInstances(
      s.snapshot(), cfg, nullptr, nullptr, [&](CellId c) { return s.boardVisible(c); },
      {}, s.timelineLinks());
  const auto& batch = set.batches[static_cast<std::size_t>(Archetype::Fillet)];
  REQUIRE(batch.count >= 1);
  const Instance& fil = set.instances[batch.first];
  // A quarter-turn multiple of the roll, and the fillet as thick as the rail it sits on.
  const float quarter = fil.roll / (0.5f * std::numbers::pi_v<float>);
  CHECK(std::abs(quarter - std::round(quarter)) < 0.01f);
  CHECK(std::abs(fil.scale[2] - 0.025f / 0.055f) < 0.05f);
}

TEST_CASE("a board renders a picture, not a fill", "[render][gpu]") {
  // The screenshot tests elsewhere only check the exit code; this checks the pixels are
  // a board - structure, and no saturated colour on a flat board (the theme's own law).
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  for (const char* name : {"standard", "cube5", "hyper4", "torus", "5d", "klein"}) {
    CAPTURE(name);
    const Frame f = renderVariant(name, 256, 192);
    CAPTURE(f.messages);
    REQUIRE(f.validationErrors == 0);
    // Structure: a blank or solid frame has near-zero luminance variance.
    CHECK(f.image.luminanceVariance() > 50.0);
    CHECK(f.image.distinctColors() > 8);
    // Faceted indigo pieces may now be saturated even on a flat board, but the
    // frame remains restrained: saturated pixels cannot dominate it.
    if (std::string(name) == "standard") {
      CHECK(f.image.saturatedPixels() < 256u * 192u / 100u);
    }
  }
}

TEST_CASE("the renderer draws straight into an image it does not own", "[render][gpu]") {
  // The interactive path no longer renders offscreen and blits: it draws into the
  // acquired swapchain image, whose colour-attachment, sampled and transfer-source usages
  // this image imitates. Without a window this is the closest a test can get to it
  // (ADR-0018); only `vkAcquireNextImageKHR` / `vkQueuePresentKHR` themselves go
  // unexercised. The async `record` path is driven here, including both frame slots, so
  // the per-frame instance buffer and blur descriptors are covered too.
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);

  constexpr std::uint32_t w = 256;
  constexpr std::uint32_t h = 192;

  const VariantSpec& v = *new VariantSpec(test::loadVariant("torus"));
  const Position p = Position::startPosition(v);
  const view::PositionView snap = view::PositionView::capture(p);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const view::OrbitCamera cam =
      view::OrbitCamera::frame(view::boundsOf(view::layout(v.dims, cfg)));
  const InstanceSet set = BoardRenderer{}.buildInstances(snap, cfg);

  VkImageCreateInfo ici{};
  ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  ici.imageType = VK_IMAGE_TYPE_2D;
  ici.format = OffscreenTarget::kColorFormat;
  ici.extent = {w, h, 1};
  ici.mipLevels = 1;
  ici.arrayLayers = 1;
  ici.samples = VK_SAMPLE_COUNT_1_BIT;
  ici.tiling = VK_IMAGE_TILING_OPTIMAL;
  ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
              VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkImage image = VK_NULL_HANDLE;
  REQUIRE(vkCreateImage(gpu().ctx.device(), &ici, nullptr, &image) == VK_SUCCESS);
  VkMemoryRequirements req{};
  vkGetImageMemoryRequirements(gpu().ctx.device(), image, &req);
  const auto type =
      gpu().ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  REQUIRE(type.has_value());
  VkMemoryAllocateInfo mai{};
  mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  mai.allocationSize = req.size;
  mai.memoryTypeIndex = *type;
  VkDeviceMemory mem = VK_NULL_HANDLE;
  REQUIRE(vkAllocateMemory(gpu().ctx.device(), &mai, nullptr, &mem) == VK_SUCCESS);
  REQUIRE(vkBindImageMemory(gpu().ctx.device(), image, mem, 0) == VK_SUCCESS);

  auto target =
      OffscreenTarget::wrapColor(gpu().ctx, image, OffscreenTarget::kColorFormat, w, h);
  REQUIRE(target.has_value());
  CHECK(target->width() == w);
  CHECK(target->colorFormat() == OffscreenTarget::kColorFormat);

  auto renderer = BoardRenderer::create(gpu().ctx, OffscreenTarget::kColorFormat);
  REQUIRE(renderer.has_value());

  (void)gpu().ctx.takeValidationMessages();
  std::vector<std::uint8_t> first;
  for (std::uint32_t frame = 0; frame < BoardRenderer::kFramesInFlight; ++frame) {
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = gpu().ctx.commandPool();
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    REQUIRE(vkAllocateCommandBuffers(gpu().ctx.device(), &ai, &cmd) == VK_SUCCESS);
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);

    REQUIRE(renderer->record(cmd, *target, set, cam, {}, {}, {}, frame).has_value());

    // The renderer leaves the image a colour attachment; the test wants it readable.
    VkImageMemoryBarrier2 b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    b.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    b.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    b.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo dep{};
    dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &dep);
    vkEndCommandBuffer(cmd);

    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence = VK_NULL_HANDLE;
    REQUIRE(vkCreateFence(gpu().ctx.device(), &fci, nullptr, &fence) == VK_SUCCESS);
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    REQUIRE(vkQueueSubmit(gpu().ctx.queue(), 1, &si, fence) == VK_SUCCESS);
    vkWaitForFences(gpu().ctx.device(), 1, &fence, VK_TRUE, UINT64_MAX);
    vkDestroyFence(gpu().ctx.device(), fence, nullptr);
    vkFreeCommandBuffers(gpu().ctx.device(), gpu().ctx.commandPool(), 1, &cmd);

    auto pixels = target->readPixels();
    REQUIRE(pixels.has_value());
    if (frame == 0) {
      first = std::move(*pixels);
    } else {
      // Both frame slots must produce the identical board: the per-frame resources are
      // interchangeable.
      REQUIRE(*pixels == first);
    }
  }

  CAPTURE(gpu().ctx.takeValidationMessages());
  REQUIRE(gpu().ctx.validationErrorCount() == 0);

  Image img;
  img.width = w;
  img.height = h;
  img.rgba = std::move(first);
  CHECK(img.distinctColors() > 8);

  vkDestroyImage(gpu().ctx.device(), image, nullptr);
  vkFreeMemory(gpu().ctx.device(), mem, nullptr);
}

TEST_CASE("the background callback draws behind the board, not over it",
          "[render][gpu]") {
  // The board's own pass takes a `background` callback invoked before its viewport and
  // draws. A solid fill there must be covered by the board's opaque geometry; the same
  // fill submitted as the late `overlay` must instead cover the board. No ImGui here - a
  // raw attachment clear is enough to prove the ordering - and the ImGui field itself is
  // driven end to end in the test below.
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);

  constexpr std::uint32_t w = 256;
  constexpr std::uint32_t h = 192;
  const VariantSpec& v = *new VariantSpec(test::loadVariant("standard"));
  const Position p = Position::startPosition(v);
  const view::PositionView snap = view::PositionView::capture(p);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const view::OrbitCamera cam =
      view::OrbitCamera::frame(view::boundsOf(view::layout(v.dims, cfg)));
  const InstanceSet set = BoardRenderer{}.buildInstances(snap, cfg);

  auto target = OffscreenTarget::create(gpu().ctx, w, h);
  REQUIRE(target.has_value());
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(renderer.has_value());
  {
    // Plain clear colour behind the board: these tests identify the board as "not the
    // ground", which the LED theme's lit backdrop deliberately is not.
    auto flatGround = view::Theme::manifold();
    flatGround.materials.cells = view::Material::Glass;
    renderer->setTheme(flatGround);
  }

  const auto read = [&](const std::function<void(VkCommandBuffer)>& overlay,
                        const std::function<void(VkCommandBuffer)>& background) {
    REQUIRE(renderer->render(*target, set, cam, overlay, background).has_value());
    auto px = target->readPixels();
    REQUIRE(px.has_value());
    Image img;
    img.width = target->width();
    img.height = target->height();
    img.rgba = std::move(*px);
    return img;
  };

  const Image::Rgba magenta{255, 0, 255, 255};
  const auto fill = [&](VkCommandBuffer cmd) {
    VkClearAttachment att{};
    att.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    att.colorAttachment = 0;
    att.clearValue.color.float32[0] = 1.0f;
    att.clearValue.color.float32[1] = 0.0f;
    att.clearValue.color.float32[2] = 1.0f;
    att.clearValue.color.float32[3] = 1.0f;
    VkClearRect rect{};
    rect.rect = {{0, 0}, {w, h}};
    rect.layerCount = 1;
    vkCmdClearAttachments(cmd, 1, &att, 1, &rect);
  };

  (void)gpu().ctx.takeValidationMessages();
  const Image none = read({}, {});
  const Image early = read({}, fill);
  const Image late = read(fill, {});

  // A pixel well inside the board: every neighbour in `none` is board, not the ground.
  const auto byte = [](float c) {
    return static_cast<std::uint8_t>(std::lround(std::clamp(c, 0.0f, 1.0f) * 255.0f));
  };
  const view::Theme theme = BoardRenderer{}.theme();
  const Image::Rgba ground{byte(theme.ink.r), byte(theme.ink.g), byte(theme.ink.b), 255};
  const auto solidAt = [&](std::uint32_t x, std::uint32_t y) {
    for (int dy = -3; dy <= 3; ++dy) {
      for (int dx = -3; dx <= 3; ++dx) {
        const auto sx = static_cast<std::uint32_t>(static_cast<int>(x) + dx);
        const auto sy = static_cast<std::uint32_t>(static_cast<int>(y) + dy);
        if (none.at(sx, sy) == ground) return false;
      }
    }
    return true;
  };
  std::uint32_t bx = w / 2;
  std::uint32_t by = h / 2;
  bool found = false;
  for (std::uint32_t y = 4; y + 4 < h && !found; ++y) {
    for (std::uint32_t x = 4; x + 4 < w; ++x) {
      if (solidAt(x, y)) {
        bx = x;
        by = y;
        found = true;
        break;
      }
    }
  }
  CAPTURE(found);
  REQUIRE(found);

  // Behind the board: the fill is invisible where the board sits.
  CHECK(early.at(bx, by) == none.at(bx, by));
  // But it did run: a frame corner has no board, so the fill shows there.
  CHECK(early.at(0, 0) == magenta);
  // Over the board: the same fill drawn last covers the board - the bug being fixed.
  CHECK(late.at(bx, by) != none.at(bx, by));

  CAPTURE(gpu().ctx.takeValidationMessages());
  REQUIRE(gpu().ctx.validationErrorCount() == 0);
  REQUIRE(writePpm(early, capturePath("background-behind")).has_value());
}

#ifdef CB_HAVE_IMGUI
// The surface's own placement, frames, sizes, seams, eversion and picking are pinned
// in `test_play_surface.cpp`: they are arithmetic and need no device. What is left here
// is the one thing that does - that the instances it produces actually draw.
TEST_CASE("the geometry view renders the board on its surface", "[render][gpu]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  const VariantSpec& v = *new VariantSpec(test::loadVariant("torus"));
  const Position p = Position::startPosition(v);
  const view::PositionView snap = view::PositionView::capture(p);
  auto target = OffscreenTarget::create(gpu().ctx, 512, 384);
  REQUIRE(target.has_value());
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(renderer.has_value());
  BoardOptions options = renderer->options();
  options.surface = true;
  renderer->setOptions(options);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const view::OrbitCamera cam =
      view::OrbitCamera::frame(view::boundsOf(view::layout(v.dims, cfg)));

  (void)gpu().ctx.takeValidationMessages();
  auto img = renderer->renderToImage(*target, snap, cfg, cam);
  REQUIRE(img.has_value());
  CAPTURE(gpu().ctx.takeValidationMessages());
  REQUIRE(gpu().ctx.validationErrorCount() == 0);
  CHECK(img->distinctColors() > 8);
  CHECK(img->luminanceVariance() > 20.0);
  REQUIRE(writePpm(*img, capturePath("surface-torus")).has_value());
}

TEST_CASE("a ghosted board shows the far side through the near side", "[render][gpu]") {
  // M17.10. The board mesh is drawn after the opaque pieces with depth writes off, so the
  // far side blends over the near one. The picture gains structure; the pieces, drawn
  // opaque first, are unaffected.
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  const VariantSpec& v = *new VariantSpec(test::loadVariant("torus"));
  const Position p = Position::startPosition(v);
  const view::PositionView snap = view::PositionView::capture(p);
  auto target = OffscreenTarget::create(gpu().ctx, 512, 384);
  REQUIRE(target.has_value());
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(renderer.has_value());
  BoardOptions options = renderer->options();
  options.surface = true;
  renderer->setOptions(options);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const PlaySurface surf = PlaySurface::build(v);
  const view::OrbitCamera cam =
      view::OrbitCamera::frame(surf.bounds(), 512.0f / 384.0f, 0.0f);

  (void)gpu().ctx.takeValidationMessages();
  const auto opaque = renderer->renderToImage(*target, snap, cfg, cam);
  REQUIRE(opaque.has_value());
  REQUIRE(gpu().ctx.validationErrorCount() == 0);
  const auto opaquePixels = *opaque;  // keep the image, the target is drawn over

  options.surfaceGhost = 0.35f;
  renderer->setOptions(options);
  const auto ghost = renderer->renderToImage(*target, snap, cfg, cam);
  REQUIRE(ghost.has_value());
  CAPTURE(gpu().ctx.takeValidationMessages());
  REQUIRE(gpu().ctx.validationErrorCount() == 0);
  // The far side now contributes, so the picture is different (blending averages the two
  // sheets, so its variance is lower, not higher - the plan guessed the sign).
  CHECK(ghost->rgba != opaquePixels.rgba);
  CHECK(ghost->distinctColors() > 8);
  REQUIRE(writePpm(*ghost, capturePath("surface-ghost")).has_value());

  // And 1 is a strict no-op: the ghost alpha is the only thing that changed.
  options.surfaceGhost = 1.0f;
  renderer->setOptions(options);
  const auto restored = renderer->renderToImage(*target, snap, cfg, cam);
  REQUIRE(restored.has_value());
  CHECK(restored->rgba == opaquePixels.rgba);
}

TEST_CASE("the shapes above two dimensions render on the board", "[render][gpu]") {
  // M17.12: `torus3d`'s nested shells and `hyper4`'s tesseract, drawn through the same
  // renderer and camera as the 2-D surfaces.
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  for (const char* name : {"torus3d", "hyper4"}) {
    CAPTURE(name);
    const VariantSpec& v = *new VariantSpec(test::loadVariant(name));
    const Position p = Position::startPosition(v);
    const view::PositionView snap = view::PositionView::capture(p);
    auto target = OffscreenTarget::create(gpu().ctx, 512, 384);
    REQUIRE(target.has_value());
    auto renderer = BoardRenderer::create(gpu().ctx);
    REQUIRE(renderer.has_value());
    BoardOptions options = renderer->options();
    options.surface = true;
    renderer->setOptions(options);
    const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
    const PlaySurface surf = PlaySurface::build(v);
    REQUIRE_FALSE(surf.empty());
    const view::OrbitCamera cam =
        view::OrbitCamera::frame(surf.bounds(), 512.0f / 384.0f, 0.0f);

    (void)gpu().ctx.takeValidationMessages();
    const auto img = renderer->renderToImage(*target, snap, cfg, cam);
    REQUIRE(img.has_value());
    CAPTURE(gpu().ctx.takeValidationMessages());
    REQUIRE(gpu().ctx.validationErrorCount() == 0);
    CHECK(img->distinctColors() > 8);
    CHECK(img->luminanceVariance() > 20.0);
    REQUIRE(writePpm(*img, capturePath(std::string("surface-") + name)).has_value());
  }
}

TEST_CASE("a move in flight on the shape renders cleanly", "[render][gpu]") {
  // M17.15: the moving piece is drawn from the surface sampler, not left at its landing
  // seat. This drives the renderer's travelling-piece path under the validation layers.
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  const VariantSpec& v = *new VariantSpec(test::loadVariant("torus"));
  auto session = app::Session::create(test::loadVariant("torus"));
  REQUIRE(session.has_value());
  app::Session& s = **session;
  REQUIRE_FALSE(s.game().legalMoves().empty());
  const Move m = s.game().legalMoves().front();
  const auto click = [&](CellId c) {
    app::Action a;
    a.kind = app::ActionKind::ClickCell;
    a.cell = c;
    REQUIRE(s.apply(a).has_value());
  };
  click(m.from);
  click(m.to);
  REQUIRE(s.animation().active());
  s.setMoveProgress(0.5f);

  auto target = OffscreenTarget::create(gpu().ctx, 512, 384);
  REQUIRE(target.has_value());
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(renderer.has_value());
  BoardOptions options = renderer->options();
  options.surface = true;
  renderer->setOptions(options);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const PlaySurface surf = PlaySurface::build(v);
  const view::OrbitCamera cam =
      view::OrbitCamera::frame(surf.bounds(), 512.0f / 384.0f, 0.0f);
  const InstanceSet set =
      renderer->buildInstances(s.snapshot(), cfg, &s.seams(), &s.animation(),
                               [&](CellId c) { return s.boardVisible(c); });

  (void)gpu().ctx.takeValidationMessages();
  REQUIRE(renderer->render(*target, set, cam).has_value());
  CAPTURE(gpu().ctx.takeValidationMessages());
  REQUIRE(gpu().ctx.validationErrorCount() == 0);
  const auto px = target->readPixels();
  REQUIRE(px.has_value());
}

TEST_CASE("the shape tints its seam rails into the board mesh", "[render]") {
  // M17.21. The rail is not a pipeline or an edge: it is the seam's own colour written
  // into the patch's vertex colours at the wrap edge, the same one mesh the ghost rides.
  // No device needed - `buildInstances` is pure data in, pure data out.
  BoardRenderer renderer;
  const view::Theme theme = renderer.theme();
  const VariantSpec v = test::loadVariant("torus");
  const Position p = Position::startPosition(v);
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const view::SeamMap seams = view::SeamMap::build(v, cfg, theme);

  BoardOptions options = renderer.options();
  options.surface = true;
  renderer.setOptions(options);
  const view::PositionView snap = view::PositionView::capture(p);
  const InstanceSet set = renderer.buildInstances(snap, cfg, &seams);

  // The flat view's own colour for the file seam at (0,3); the shape must carry it.
  const CellId railCell = v.dims.toCell(Coord::of({0, 3}));
  view::Rgba want{};
  bool foundFace = false;
  for (const view::SeamFace& f : seams.at(railCell)) {
    if (f.screenAxis == 0 && f.side == Side::Min) {
      want = f.color;
      foundFace = true;
    }
  }
  REQUIRE(foundFace);
  const auto carriesRail = [&](const InstanceSet& s) {
    int n = 0;
    for (const MeshVertex& mv : s.surfaceVertices) {
      if (std::abs(mv.color[0] - want.r) < 1e-4f &&
          std::abs(mv.color[1] - want.g) < 1e-4f &&
          std::abs(mv.color[2] - want.b) < 1e-4f) {
        ++n;
      }
    }
    return n;
  };
  CHECK(carriesRail(set) > 0);

  // Turning the seam marks off leaves no rail colour in the mesh - the same toggle the
  // flat view's rim answers to.
  options.showSeams = false;
  renderer.setOptions(options);
  const InstanceSet bare = renderer.buildInstances(snap, cfg, &seams);
  CHECK(carriesRail(bare) == 0);
}

TEST_CASE("the tesseract scaffold is drawn only for hyper4 and only with seams on",
          "[render]") {
  // M17.12 part D. The wireframe is a structural (non-gameplay) marking, so it rides the
  // same `showSeams` toggle every other one does, and it is specific to the tesseract -
  // `torus3d`'s nested shells get none. It lives in its own blended batch, so it never
  // touches the pick path (`PlaySurface::pick` reads `patches_` alone). No device needed:
  // `buildInstances` is pure data in, pure data out.
  BoardRenderer renderer;
  const auto scaffoldCells = [&](const char* name, bool seams) {
    const VariantSpec v = test::loadVariant(name);
    const Position p = Position::startPosition(v);
    const view::PositionView snap = view::PositionView::capture(p);
    const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
    BoardOptions options = renderer.options();
    options.surface = true;
    options.showSeams = seams;
    renderer.setOptions(options);
    const InstanceSet set = renderer.buildInstances(snap, cfg);
    return set.scaffoldBatches[static_cast<std::size_t>(Archetype::Cell)].count;
  };
  CHECK(scaffoldCells("hyper4", true) == 32u);
  CHECK(scaffoldCells("hyper4", false) == 0u);
  CHECK(scaffoldCells("torus3d", true) == 0u);
}

TEST_CASE("the fps window is submitted only when developer presentation is enabled",
          "[render][gpu][dev-overlay]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("dev-overlay", 1920, 1080, SDL_WINDOW_HIDDEN);
  REQUIRE(window != nullptr);
  struct WindowGuard {
    SDL_Window* window;
    ~WindowGuard() { SDL_DestroyWindow(window); }
  } guard{window};
  auto shell = app::Shell::create(
      {"standard"}, std::filesystem::path(CB_BINARY_DIR) / "dev-overlay.conf");
  shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
    return test::loadVariant(name);
  });
  REQUIRE(shell->startGame("standard").has_value());
  for (const auto& theme : {view::Theme::console(), view::Theme::manifold()}) {
    auto ui = Ui::create(gpu().ctx, window, theme);
    REQUIRE(ui.has_value());
    const auto frame = [&](bool enabled) {
      (*ui)->tick(1);
      (*ui)->newFrame();
      (void)(*ui)->build(*shell, 60);
      const auto* fps = ImGui::FindWindowByName("##fps");
      if (enabled) {
        REQUIRE(fps != nullptr);
        CHECK(fps->Active);
        CHECK(fps->LastFrameActive == ImGui::GetFrameCount());
      } else if (fps != nullptr) {
        CHECK_FALSE(fps->Active);
        CHECK(fps->LastFrameActive < ImGui::GetFrameCount());
      }
      (*ui)->endFrame();
    };
    for (bool enabled : {false, true, false}) {
      shell->settings().devOverlay = enabled;
      frame(enabled);
    }
    (*ui)->forceDevOverlay(true);
    frame(true);
    CHECK_FALSE(shell->settings().devOverlay);
    (*ui)->forceDevOverlay(false);
    frame(false);
  }
  CHECK(gpu().ctx.takeValidationMessages().empty());
}

TEST_CASE(
    "the game screen draws the star room, not the wireframe field, on an emitting board",
    "[render][gpu][stars]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("stars", 1280, 720, SDL_WINDOW_HIDDEN);
  REQUIRE(window != nullptr);
  struct WindowGuard {
    SDL_Window* window;
    ~WindowGuard() { SDL_DestroyWindow(window); }
  } guard{window};
  auto shell = app::Shell::create({"standard"},
                                  std::filesystem::path(CB_BINARY_DIR) / "stars.conf");
  shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
    return test::loadVariant(name);
  });
  REQUIRE(shell->startGame("standard").has_value());
  CHECK(view::gameScreenHasStars(view::Theme::manifold()));
  CHECK_FALSE(view::gameScreenHasStars(view::Theme::console()));
  for (const auto& theme : {view::Theme::console(), view::Theme::manifold()}) {
    auto ui = Ui::create(gpu().ctx, window, theme);
    REQUIRE(ui.has_value());
    for (int i = 0; i < 3;
         ++i) {  // the field advances over frames; it stays absent or present
      (*ui)->tick(0.1f);
      (*ui)->newFrame();
      (void)(*ui)->build(*shell, 60);
      if (view::gameScreenHasStars(theme))
        CHECK((*ui)->boardFieldVertexCount() == 0);
      else
        CHECK((*ui)->boardFieldVertexCount() > 0);
      (*ui)->endFrame();
    }
  }
  CHECK(gpu().ctx.takeValidationMessages().empty());
}

TEST_CASE("the HUD frame keeps its panels inside the screen, with a ledger and trays",
          "[render][gpu][hud-chrome]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("hud-chrome", 1920, 1080, SDL_WINDOW_HIDDEN);
  REQUIRE(window != nullptr);
  struct WindowGuard {
    SDL_Window* window;
    ~WindowGuard() { SDL_DestroyWindow(window); }
  } guard{window};
  for (const auto& theme : {view::Theme::console(), view::Theme::manifold()}) {
    for (float scale : {1.0f, 3.0f}) {
      CAPTURE(scale, theme.liveControls);
      auto shell = app::Shell::create(
          {"standard"}, std::filesystem::path(CB_BINARY_DIR) / "hud-chrome.conf");
      shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
        return test::loadVariant(name);
      });
      REQUIRE(shell->startGame("standard").has_value());
      app::Session& session = *shell->session();
      auto ui = Ui::create(gpu().ctx, window, theme);
      REQUIRE(ui.has_value());
      REQUIRE((*ui)->setScale(scale).has_value());
      const auto frame = [&] {
        (*ui)->tick(0.1f);
        (*ui)->newFrame();
        (void)(*ui)->build(*shell, 60);
        (*ui)->endFrame();
      };
      frame();
      CHECK(ImGui::FindWindowByName("##recent") == nullptr);  // nothing played
      CHECK(ImGui::FindWindowByName("##captured") == nullptr);
      // Knights out and back: a long ledger and no captures.
      for (int i = 0; i < 3; ++i)
        for (const char* m : {"g1f3", "g8f6", "f3g1", "f6g8"}) {
          if (session.game().result() != GameResult::InProgress) break;
          REQUIRE(session.playMoveText(m).has_value());
        }
      frame();
      const ImGuiWindow* recent = ImGui::FindWindowByName("##recent");
      REQUIRE(recent != nullptr);
      CHECK(recent->Active);
      const auto* status = ImGui::FindWindowByName("##status");
      const auto* dock = ImGui::FindWindowByName("##controls");
      REQUIRE(status != nullptr);
      REQUIRE(dock != nullptr);
      CHECK(recent->Pos.y >= status->Pos.y + status->Size.y + 16 * scale - 1);
      CHECK(recent->Pos.y + recent->Size.y <= dock->Pos.y - 16 * scale + 1);
      CHECK(recent->Pos.y + recent->Size.y <= 1080);
      CHECK(recent->Pos.x + recent->Size.x <= 1920.0f);
      CHECK(recent->Pos.y >= 0.0f);
      CHECK(ImGui::FindWindowByName("##captured") == nullptr);
      // A capture opens the tray, inside the screen. (A FEN-set game keeps no history to
      // replay, so its tray stays closed; `capturedBySide` is tested on its own.)
      app::Action reset;
      reset.kind = app::ActionKind::Reset;
      REQUIRE(session.apply(reset).has_value());
      for (const char* m : {"e2e4", "d7d5", "e4d5"})
        REQUIRE(session.playMoveText(m).has_value());
      frame();
      const ImGuiWindow* tray = ImGui::FindWindowByName("##captured");
      REQUIRE(tray != nullptr);
      CHECK(tray->Active);
      CHECK(tray->Pos.x >= 0.0f);
      CHECK(tray->Pos.y >= 0.0f);
      CHECK(tray->Pos.y + tray->Size.y <= 1080.0f);
      const ImGuiWindow* controls = ImGui::FindWindowByName("##controls");
      REQUIRE(controls != nullptr);
      CHECK(controls->Pos.x >= 0.0f);
      CHECK(controls->Pos.y + controls->Size.y <= 1080.0f + 1.0f);
    }
  }
  CHECK(gpu().ctx.takeValidationMessages().empty());
}

TEST_CASE("HUD panel bands leave a framed board clear at every supported size",
          "[render][gpu][hud-layout-gpu]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("HUD bands", 1280, 720, SDL_WINDOW_HIDDEN);
  REQUIRE(window);
  struct WindowGuard {
    SDL_Window* w;
    ~WindowGuard() { SDL_DestroyWindow(w); }
  } guard{window};
  std::map<std::pair<int, float>, float> ledgerWidths;
  for (const char* variant : {"standard", "torus", "cube5"}) {
    auto shell = app::Shell::create(
        {variant}, std::filesystem::path(CB_BINARY_DIR) / "hud-bands.conf");
    shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
      return test::loadVariant(name);
    });
    REQUIRE(shell->startGame(variant).has_value());
    auto& session = *shell->session();
    if (std::string(variant) == "standard")
      for (const char* m : {"e2e4", "d7d5", "e4d5", "d8d5"})
        REQUIRE(session.playMoveText(m).has_value());
    else if (std::string(variant) == "torus")
      REQUIRE(session.playMoveText("b4a2").has_value());
    else {
      const auto move = session.game().legalMoves().front();
      REQUIRE(session
                  .apply(app::Action{
                      .kind = app::ActionKind::ClickCell, .cell = move.from, .text = {}})
                  .has_value());
      REQUIRE(session
                  .apply(app::Action{
                      .kind = app::ActionKind::ClickCell, .cell = move.to, .text = {}})
                  .has_value());
    }
    BoardOptions options;
    options.surface = std::string(variant) == "torus";
    shell->settings().geometryView = options.surface;
    auto renderer = BoardRenderer::create(gpu().ctx);
    REQUIRE(renderer);
    renderer->setOptions(options);
    renderer->setTheme(view::Theme::console());
    renderer->setPost(false, 1);
    for (const auto& theme : {view::Theme::console(), view::Theme::manifold()}) {
      auto ui = Ui::create(gpu().ctx, window, theme);
      REQUIRE(ui);
      for (int height : {720, 1080, 1440}) {
        const int width = height * 16 / 9;
        SDL_SetWindowSize(window, width, height);
        auto target =
            OffscreenTarget::create(gpu().ctx, static_cast<std::uint32_t>(width),
                                    static_cast<std::uint32_t>(height));
        REQUIRE(target);
        for (float scale : {1.0f, 2.0f, 3.0f, autoUiFactor(height)}) {
          CAPTURE(variant, theme.liveControls, height, scale);
          REQUIRE((*ui)->setScale(scale).has_value());
          (*ui)->newFrame();
          const auto request = (*ui)->build(*shell, 60);
          std::vector<ImRect> panels;
          for (const char* name :
               {"##variant", "##status", "##controls", "##recent", "##captured"}) {
            const auto* w = ImGui::FindWindowByName(name);
            if (!w || !w->Active) continue;
            CAPTURE(name);
            const ImRect r(w->Pos, ImVec2(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y));
            CHECK(r.Min.x >= 0);
            CHECK(r.Min.y >= 0);
            CHECK(r.Max.x <= static_cast<float>(width) + 1);
            CHECK(r.Max.y <= static_cast<float>(height) + 1);
            for (const auto& previous : panels) CHECK_FALSE(r.Overlaps(previous));
            panels.push_back(r);
            if (std::string(name) == "##recent") {
              const auto key = std::pair{height, scale};
              if (std::string(variant) == "standard")
                ledgerWidths[key] = r.GetWidth();
              else
                CHECK(r.GetWidth() == ledgerWidths.at(key));
              CHECK(std::abs(r.Max.x - (static_cast<float>(width) - 16 * scale)) < 2);
              const auto* status = ImGui::FindWindowByName("##status");
              const auto* dock = ImGui::FindWindowByName("##controls");
              CHECK(std::abs(r.Min.y - status->Pos.y - status->Size.y - 16 * scale) < 2);
              CHECK(r.Max.y <= dock->Pos.y - 16 * scale + 1);
            }
            if (std::string(name) == "##captured") {
              CHECK(std::abs(r.Min.x - 16 * scale) < 2);
              const auto* plate = ImGui::FindWindowByName("##variant");
              CHECK(std::abs(r.Min.y - plate->Pos.y - plate->Size.y - 16 * scale) < 2);
            }
          }
          (*ui)->endFrame();
          const float cx = static_cast<float>(width) * .5f,
                      cy = static_cast<float>(height) * .5f;
          const auto* stage = request.stageRect;
          const float halfW = std::min(cx - stage[0], stage[0] + stage[2] - cx);
          const float halfH = std::min(cy - stage[1], stage[1] + stage[3] - cy);
          REQUIRE(halfW > 0);
          REQUIRE(halfH > 0);
          session.setBoardAspect(static_cast<float>(width) / static_cast<float>(height));
          session.setFramingArea(halfW / cx, halfH / cy);
          frameGeometryCamera(session, options, {});
          // Board-only capture: no panel, backdrop or stars can mask an overlap. The
          // clear colour is sampled in the empty corner, so both palettes work.
          const auto instances =
              renderer->buildInstances(session.snapshot(), session.viewConfig());
          REQUIRE(renderer->render(*target, instances, session.camera()).has_value());
          const auto pixels = target->readPixels();
          REQUIRE(pixels);
          std::size_t overlaps = 0, visible = 0;
          for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
              const std::size_t offset = static_cast<std::size_t>(y * width + x) * 4;
              const bool board = (*pixels)[offset] != (*pixels)[0] ||
                                 (*pixels)[offset + 1] != (*pixels)[1] ||
                                 (*pixels)[offset + 2] != (*pixels)[2];
              if (!board) continue;
              ++visible;
              for (const auto& panel : panels)
                if (panel.Contains(
                        ImVec2(static_cast<float>(x), static_cast<float>(y)))) {
                  ++overlaps;
                  break;
                }
            }
          CHECK(visible > 0);
          CHECK(overlaps == 0);
        }
      }
    }
  }
  CHECK(gpu().ctx.takeValidationMessages().empty());
}

TEST_CASE("the move ledger opens scrolled to its newest row",
          "[render][gpu][hud-scroll]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("ledger scroll", 1280, 720, SDL_WINDOW_HIDDEN);
  REQUIRE(window);
  struct WindowGuard {
    SDL_Window* w;
    ~WindowGuard() { SDL_DestroyWindow(w); }
  } guard{window};
  auto shell = app::Shell::create({"standard"}, {});
  shell->setVariantLoader(
      [](const std::string& n) -> Result<VariantSpec> { return test::loadVariant(n); });
  REQUIRE(shell->startGame("standard").has_value());
  std::vector<std::string> history;
  for (char file : {'a', 'b', 'c', 'd', 'e', 'h'}) {
    for (const char* m : {"g1f3", "g8f6", "f3g1", "f6g8"}) history.emplace_back(m);
    history.push_back(std::string{file} + "2" + file + "3");
    history.push_back(std::string{file} + "7" + file + "6");
  }
  REQUIRE(shell->session()->playMoveText(history.front()).has_value());
  auto ui = Ui::create(gpu().ctx, window, view::Theme::manifold());
  REQUIRE(ui);
  REQUIRE((*ui)->setScale(3).has_value());
  float firstHeight = 0;
  for (int frame = 0; frame < 3; ++frame) {
    if (frame == 1)
      for (std::size_t i = 1; i < history.size(); ++i)
        REQUIRE(shell->session()->playMoveText(history[i]).has_value());
    (*ui)->newFrame();
    (void)(*ui)->build(*shell, 60);
    const auto* ledger = ImGui::FindWindowByName("##recent");
    const auto* status = ImGui::FindWindowByName("##status");
    const auto* dock = ImGui::FindWindowByName("##controls");
    REQUIRE(ledger);
    REQUIRE(status);
    REQUIRE(dock);
    REQUIRE(ledger->DC.ChildWindows.size() == 1);
    const float band = dock->Pos.y - 48 - ledger->Pos.y;
    const auto* rows = ledger->DC.ChildWindows[0];
    CHECK(ledger->Pos.y >= status->Pos.y + status->Size.y + 48 - 1);
    CHECK(ledger->Size.y <= band + 1);
    if (frame == 0) {
      firstHeight = ledger->Size.y;
      CHECK(firstHeight < band - 1);
      CHECK(rows->ScrollMax.y == 0);
    } else {
      CHECK(ledger->Size.y > firstHeight);
      CHECK(std::abs(ledger->Size.y - band) < 1);
      CHECK(rows->ScrollMax.y > 0);
    }
    CHECK(std::abs(rows->Scroll.y - rows->ScrollMax.y) < 1);
    // The newest row's bottom and its complete 36px line are inside the child clip.
    CHECK(rows->DC.CursorMaxPos.y <= rows->InnerRect.Max.y + 1);
    CHECK(rows->DC.CursorMaxPos.y - 36 >= rows->InnerRect.Min.y - 1);
    (*ui)->endFrame();
  }
}

TEST_CASE("boot-dimmed dock controls are invisible at zero and cannot reset",
          "[render][gpu][hud-boot]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("dock boot", 1280, 720, SDL_WINDOW_HIDDEN);
  REQUIRE(window);
  struct WindowGuard {
    SDL_Window* w;
    ~WindowGuard() { SDL_DestroyWindow(w); }
  } guard{window};
  auto shell = app::Shell::create({"standard"}, {});
  shell->setVariantLoader(
      [](const std::string& n) -> Result<VariantSpec> { return test::loadVariant(n); });
  REQUIRE(shell->startGame("standard").has_value());
  REQUIRE(shell->session()->playMoveText("e2e4").has_value());
  auto ui = Ui::create(gpu().ctx, window, view::Theme::manifold());
  REQUIRE(ui);
  const auto frame = [&] {
    (*ui)->newFrame();
    (void)(*ui)->build(*shell, 60);
    (*ui)->endFrame();
  };
  (*ui)->setHudFx(0, 0, 1);
  frame();
  const auto* dock = ImGui::FindWindowByName("##controls");
  REQUIRE(dock);
  for (const auto& vertex : dock->DrawList->VtxBuffer)
    CHECK((vertex.col & IM_COL32_A_MASK) == 0);
  const auto clickReset = [&] {
    auto& io = ImGui::GetIO();
    const ImVec2 at = standardDockButtonCentre(1);
    io.AddMousePosEvent(at.x, at.y);
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMouseButtonEvent(0, false);
    frame();
  };
  (*ui)->setHudFx(1, .5f, 1);
  frame();
  clickReset();
  CHECK(shell->session()->game().plyCount() == 1);
  (*ui)->setHudFx(1, 1, 1);
  frame();
  clickReset();
  CHECK(shell->session()->game().plyCount() == 0);
  CHECK(shell->session()->bootSerial() == 2);
}

namespace {
/// Whether a draw-list vertex samples a glyph of any loaded font: text, as opposed to the
/// white pixel strokes and fills use, or the baked line texture anti-aliased lines use.
bool glyphVertex(const ImDrawVert& v) {
  for (const ImFont* font : ImGui::GetIO().Fonts->Fonts)
    for (const ImFontGlyph& g : font->Glyphs)
      if (g.U1 > g.U0 && g.V1 > g.V0 && v.uv.x >= g.U0 && v.uv.x <= g.U1 &&
          v.uv.y >= g.V0 && v.uv.y <= g.V1)
        return true;
  return false;
}
int glyphVertices(const ImDrawList& dl) {
  int n = 0;
  for (const auto& v : dl.VtxBuffer) n += glyphVertex(v) ? 1 : 0;
  return n;
}
}  // namespace

TEST_CASE("the dock is icon squares with no words, centred, named on hover (M29)",
          "[render][gpu][icons][hud-layout]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("dock icons", 1280, 720, SDL_WINDOW_HIDDEN);
  REQUIRE(window);
  struct WindowGuard {
    SDL_Window* w;
    ~WindowGuard() { SDL_DestroyWindow(w); }
  } guard{window};
  auto shell = app::Shell::create({"standard"}, {});
  shell->setVariantLoader(
      [](const std::string& n) -> Result<VariantSpec> { return test::loadVariant(n); });
  REQUIRE(shell->startGame("standard").has_value());
  // One move in, so the dock carries no opening hint: every glyph left is a label.
  REQUIRE(shell->session()->playMoveText("e2e4").has_value());
  for (const bool manifold : {true, false}) {
    CAPTURE(manifold);
    auto ui = Ui::create(gpu().ctx, window,
                         manifold ? view::Theme::manifold() : view::Theme::console());
    REQUIRE(ui);
    REQUIRE((*ui)->controlIcons().size() >= 32);  // the shipped set was found
    const auto frame = [&] {
      (*ui)->newFrame();
      (void)(*ui)->build(*shell, 60);
      (*ui)->endFrame();
    };
    for (const float scale : {1.0f, 2.0f, 3.0f}) {
      CAPTURE(scale);
      REQUIRE((*ui)->setScale(scale).has_value());
      frame();
      frame();
      const auto* dock = ImGui::FindWindowByName("##controls");
      REQUIRE(dock);
      // No word on any control (the only text a dock may carry is the opening hint).
      CHECK(glyphVertices(*dock->DrawList) == 0);
      // Uniform squares of the row height, in the order the words had.
      const float side = std::ceil(widgets::controlHeight());
      std::size_t found = 0;
      for (const char* name : {"UNDO", "RESET", "3D", "MENU"}) {
        CAPTURE(name);
        const auto r = (*ui)->controlRect(name);
        REQUIRE(r.has_value());
        ++found;
        CHECK(std::abs((*r)[2] - (*r)[0] - side) < 1.01f);
        CHECK(std::abs((*r)[3] - (*r)[1] - side) < 1.01f);
        CHECK((*r)[0] >= dock->Pos.x);
        CHECK((*r)[2] <= dock->Pos.x + dock->Size.x);
      }
      CHECK(found == 4);
      // Centred at the bottom, clear of the HUD panels (the ledger ends above it).
      const auto* vp = ImGui::GetMainViewport();
      CHECK(std::abs(dock->Pos.x + dock->Size.x * .5f -
                     (vp->WorkPos.x + vp->WorkSize.x * .5f)) <= 1.0f);
      CHECK(std::abs(dock->Pos.y + dock->Size.y -
                     (vp->WorkPos.y + vp->WorkSize.y - 16 * scale)) <= 1.0f);
      if (const auto* recent = ImGui::FindWindowByName("##recent"); recent != nullptr)
        CHECK(recent->Pos.y + recent->Size.y <= dock->Pos.y + 1);
    }
    REQUIRE((*ui)->setScale(1).has_value());
    frame();
    frame();
    // Hover names the control: a tooltip window with text, while the dock stays wordless.
    const auto undo = (*ui)->controlRect("UNDO");
    REQUIRE(undo.has_value());
    (*ui)->injectMouse(((*undo)[0] + (*undo)[2]) * .5f, ((*undo)[1] + (*undo)[3]) * .5f,
                       false);
    frame();
    frame();
    bool tooltip = false;
    for (const ImGuiWindow* w : GImGui->Windows) {
      if (!(w->Flags & ImGuiWindowFlags_Tooltip) ||
          w->LastFrameActive != GImGui->FrameCount)
        continue;
      tooltip = true;
      CHECK(glyphVertices(*w->DrawList) > 0);
    }
    CHECK(tooltip);
    CHECK(glyphVertices(*ImGui::FindWindowByName("##controls")->DrawList) == 0);
    CHECK(shell->session()->game().plyCount() == 1);
    (*ui)->injectMouse(-10, -10, false);
    frame();
    // With the icons switched off the words come back, and so do their widths.
    shell->settings().controlIcons = false;
    frame();
    frame();
    CHECK(glyphVertices(*ImGui::FindWindowByName("##controls")->DrawList) > 0);
    const auto word = (*ui)->controlRect("UNDO");
    REQUIRE(word.has_value());
    CHECK((*word)[2] - (*word)[0] > std::ceil(widgets::controlHeight()) + 1);
    shell->settings().controlIcons = true;
    CHECK(gpu().ctx.takeValidationMessages().empty());
  }
}

TEST_CASE(
    "INITIAL is an icon square on a 2-D board off its initial view; the hint is one line "
    "(M29 merge review)",
    "[render][gpu][icons][hud-layout]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("initial icon", 1280, 720, SDL_WINDOW_HIDDEN);
  REQUIRE(window);
  struct WindowGuard {
    SDL_Window* w;
    ~WindowGuard() { SDL_DestroyWindow(w); }
  } guard{window};
  auto shell = app::Shell::create({"standard"}, {});
  shell->setVariantLoader(
      [](const std::string& n) -> Result<VariantSpec> { return test::loadVariant(n); });
  REQUIRE(shell->startGame("standard").has_value());
  for (const bool manifold : {true, false}) {
    CAPTURE(manifold);
    auto ui = Ui::create(gpu().ctx, window,
                         manifold ? view::Theme::manifold() : view::Theme::console());
    REQUIRE(ui);
    const auto frame = [&] {
      (*ui)->newFrame();
      (void)(*ui)->build(*shell, 60);
      (*ui)->endFrame();
    };
    const auto glyphSpread = [&](const ImDrawList& dl) {
      float lo = 1e9f, hi = -1e9f, quad = 0;
      for (const auto& v : dl.VtxBuffer)
        if (glyphVertex(v)) {
          lo = std::min(lo, v.pos.y);
          hi = std::max(hi, v.pos.y);
        }
      for (int i = 0; i + 2 < dl.VtxBuffer.Size; ++i)
        if (glyphVertex(dl.VtxBuffer[i]) && glyphVertex(dl.VtxBuffer[i + 2]))
          quad =
              std::max(quad, std::abs(dl.VtxBuffer[i + 2].pos.y - dl.VtxBuffer[i].pos.y));
      return std::pair{hi - lo, quad};
    };
    SECTION("the opening hint is one line at 1x and 2x") {
      for (const float scale : {1.0f, 2.0f}) {
        CAPTURE(scale);
        REQUIRE((*ui)->setScale(scale).has_value());
        frame();
        frame();
        REQUIRE(shell->session()->game().plyCount() == 0);
        const auto* dock = ImGui::FindWindowByName("##controls");
        REQUIRE(dock);
        const auto [spread, quad] = glyphSpread(*dock->DrawList);
        REQUIRE(quad > 0);
        CHECK(spread < quad * 1.3f);  // a second line would add a full line height
        // The widened panel keeps the button row centred in it.
        const auto undo = (*ui)->controlRect("UNDO");
        const auto menu = (*ui)->controlRect("MENU");
        REQUIRE(undo.has_value());
        REQUIRE(menu.has_value());
        CHECK(std::abs(((*undo)[0] + (*menu)[2]) * .5f -
                       (dock->Pos.x + dock->Size.x * .5f)) <= 1.5f);
      }
    }
    SECTION("INITIAL follows the view on a 2-D board") {
      REQUIRE((*ui)->setScale(1).has_value());
      frame();
      frame();
      const float side = std::ceil(widgets::controlHeight());
      CHECK_FALSE((*ui)->controlRect("INITIAL", "##controls").has_value());
      app::Action a;
      a.kind = app::ActionKind::SetScreenAxes;
      a.text = "rank,file";
      REQUIRE(shell->session()->apply(a).has_value());
      frame();
      frame();
      const auto* dock = ImGui::FindWindowByName("##controls");
      REQUIRE(dock);
      const auto initial = (*ui)->controlRect("INITIAL", "##controls");
      REQUIRE(initial.has_value());
      const auto reset = (*ui)->controlRect("RESET", "##controls");
      const auto mode = (*ui)->controlRect("3D", "##controls");
      REQUIRE(reset.has_value());
      REQUIRE(mode.has_value());
      CHECK(std::abs((*initial)[2] - (*initial)[0] - side) < 1.01f);
      CHECK(std::abs((*initial)[3] - (*initial)[1] - side) < 1.01f);
      CHECK((*initial)[0] >= dock->Pos.x);
      CHECK((*initial)[2] <= dock->Pos.x + dock->Size.x);
      CHECK((*initial)[0] >= (*reset)[2]);
      CHECK((*initial)[2] <= (*mode)[0]);
      shell->settings().controlIcons = false;
      frame();
      frame();
      const auto word = (*ui)->controlRect("INITIAL", "##controls");
      REQUIRE(word.has_value());
      CHECK((*word)[2] - (*word)[0] > side + 1);
      shell->settings().controlIcons = true;
      app::Action back;
      back.kind = app::ActionKind::SetScreenAxes;
      back.text = "file,rank";
      REQUIRE(shell->session()->apply(back).has_value());
      frame();
      frame();
      CHECK_FALSE((*ui)->controlRect("INITIAL", "##controls").has_value());
      // The 2D/3D toggle is a view change too (M27 item 1).
      shell->session()->setFlatView(true);
      frame();
      frame();
      const auto flat = (*ui)->controlRect("INITIAL", "##controls");
      REQUIRE(flat.has_value());
      CHECK(std::abs((*flat)[2] - (*flat)[0] - side) < 1.01f);
      shell->session()->setFlatView(false);
    }
  }
}

TEST_CASE(
    "the trailer's shape controls are the dock's icons; the neural dock is backed "
    "(M29 review)",
    "[render][gpu][icons][hud-layout]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("trailer icons", 1280, 720, SDL_WINDOW_HIDDEN);
  REQUIRE(window);
  struct WindowGuard {
    SDL_Window* w;
    ~WindowGuard() { SDL_DestroyWindow(w); }
  } guard{window};
  auto shell = app::Shell::create({"torus"}, {});
  shell->setVariantLoader(
      [](const std::string& n) -> Result<VariantSpec> { return test::loadVariant(n); });
  shell->setShippedVariantLoader(
      [](const std::string& n) -> Result<VariantSpec> { return test::loadVariant(n); });
  // The control height reads the interface's font, so it is measured once a Ui exists.
  const auto side = [] { return std::ceil(widgets::controlHeight()); };
  const auto square = [&](const std::array<float, 4>& r) {
    return std::abs(r[2] - r[0] - side()) < 1.01f &&
           std::abs(r[3] - r[1] - side()) < 1.01f;
  };

  SECTION("trailer rows") {
    // A shaped beat in edit mode offers SHAPE, INVERT, GHOST and PIECES above the dock:
    // the same controls the game dock draws as icons, so they are the same pictures.
    app::AttractStep step;
    step.variant = "torus";
    step.moves = {"e2e4"};
    shell->startAttract({step});
    REQUIRE(shell->attracting());
    shell->setTrailerEditing(true);
    auto ui = Ui::create(gpu().ctx, window, view::Theme::manifold());
    REQUIRE(ui);
    const auto frame = [&] {
      (*ui)->newFrame();
      (void)(*ui)->build(*shell, 60);
      (*ui)->endFrame();
    };
    frame();
    frame();
    for (const char* name : {"SHAPE", "INVERT", "GHOST", "PIECES"}) {
      CAPTURE(name);
      const auto r = (*ui)->controlRect(name, "##controls");
      REQUIRE(r.has_value());
      CHECK(square(*r));
    }
    // The camera cycle and the edit toggle stay words (decision 1), wider than a square.
    const auto cam = (*ui)->controlRect("CAM: AUTHORED", "##controls");
    REQUIRE(cam.has_value());
    CHECK((*cam)[2] - (*cam)[0] > side() + 1);
    const auto done = (*ui)->controlRect("DONE", "##controls");
    REQUIRE(done.has_value());
    CHECK((*done)[2] - (*done)[0] > side() + 1);
    // With the icons off the four take their words' widths back.
    shell->settings().controlIcons = false;
    frame();
    frame();
    for (const char* name : {"SHAPE", "INVERT", "GHOST", "PIECES"}) {
      CAPTURE(name);
      const auto r = (*ui)->controlRect(name, "##controls");
      REQUIRE(r.has_value());
      CHECK((*r)[2] - (*r)[0] > side() + 1);
    }
    shell->settings().controlIcons = true;
    shell->setTrailerEditing(false);
    shell->stopAttract();
    CHECK(gpu().ctx.takeValidationMessages().empty());
  }

  SECTION("neural dock backing") {
    // The implant look draws no HUD panel; the dock gets a soft dim in the implant's
    // soot behind its icons (the tiled view used to swallow them), the manifold does not.
    REQUIRE(shell->startGame("torus").has_value());
    REQUIRE(shell->session()->playMoveText("e5e7").has_value());
    shell->settings().showAdjacent = true;
    const auto sootVertices = [](const view::Theme& theme) {
      const auto* dock = ImGui::FindWindowByName("##controls");
      REQUIRE(dock);
      int n = 0;
      for (const auto& v : dock->DrawList->VtxBuffer) {
        const auto ch = [&](int shift, float want) {
          return ((v.col >> shift) & 255) == static_cast<ImU32>(want * 255 + .5f);
        };
        if (ch(IM_COL32_R_SHIFT, theme.soot.r) && ch(IM_COL32_G_SHIFT, theme.soot.g) &&
            ch(IM_COL32_B_SHIFT, theme.soot.b) && ((v.col >> IM_COL32_A_SHIFT) & 255) > 0)
          ++n;
      }
      return n;
    };
    for (const bool implant : {true, false}) {
      CAPTURE(implant);
      const view::Theme theme =
          implant ? view::implantTheme(view::Theme::manifold()) : view::Theme::manifold();
      auto ui = Ui::create(gpu().ctx, window, theme);
      REQUIRE(ui);
      for (int i = 0; i < 2; ++i) {
        (*ui)->newFrame();
        (void)(*ui)->build(*shell, 60);
        (*ui)->endFrame();
      }
      const auto* dock = ImGui::FindWindowByName("##controls");
      REQUIRE(dock);
      // The icons are still squares of the row height, inside the dock.
      const auto adj = (*ui)->controlRect("ADJ", "##controls");
      REQUIRE(adj.has_value());
      CHECK(square(*adj));
      CHECK((*adj)[0] >= dock->Pos.x);
      if (implant)
        CHECK(sootVertices(theme) > 0);
      else
        CHECK(sootVertices(theme) == 0);
      CHECK(gpu().ctx.takeValidationMessages().empty());
    }
  }

  SECTION("a click that adds controls") {
    // Switching the follow camera on offers NOCLIP and UPRIGHT/TILT. The dock is measured
    // before its buttons are drawn, so the two join on the next frame rather than being
    // drawn into a layout that has no slot for them (found by the follow-camera sheet:
    // the click threw out_of_range and the capture aborted).
    REQUIRE(shell->startGame("torus").has_value());
    shell->settings().geometryView = true;
    shell->settings().cameraMode = "off";
    auto ui = Ui::create(gpu().ctx, window, view::Theme::console());
    REQUIRE(ui);
    const auto frame = [&] {
      (*ui)->newFrame();
      (void)(*ui)->build(*shell, 60);
      (*ui)->endFrame();
    };
    frame();
    frame();
    const auto camera = (*ui)->controlRect("CAMERA", "##controls");
    REQUIRE(camera.has_value());
    CHECK_FALSE((*ui)->controlRect("UPRIGHT", "##controls").has_value());
    const float cx = ((*camera)[0] + (*camera)[2]) * .5f;
    const float cy = ((*camera)[1] + (*camera)[3]) * .5f;
    (*ui)->injectMouse(cx, cy, false);
    frame();
    (*ui)->injectMouse(cx, cy, true);
    frame();
    (*ui)->injectMouse(cx, cy, false);
    frame();  // the frame of the click: the setting flips, the dock keeps its count
    CHECK(shell->settings().cameraMode == "route");
    frame();
    CHECK((*ui)->controlRect("NOCLIP", "##controls").has_value());
    CHECK((*ui)->controlRect("UPRIGHT", "##controls").has_value());
    (*ui)->injectMouse(-10, -10, false);
    frame();
    CHECK(gpu().ctx.takeValidationMessages().empty());
  }
}

TEST_CASE("the first HUD frame measures current turn and recent rows",
          "[render][gpu][capture-hud]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("hud-history", 1920, 1080, SDL_WINDOW_HIDDEN);
  REQUIRE(window != nullptr);
  struct WindowGuard {
    SDL_Window* window;
    ~WindowGuard() { SDL_DestroyWindow(window); }
  } guard{window};
  for (const auto& theme : {view::Theme::console(), view::Theme::manifold()}) {
    for (float scale : {1.0f, 3.0f}) {
      CAPTURE(scale, theme.liveControls);
      auto shell = app::Shell::create(
          {"standard"}, std::filesystem::path(CB_BINARY_DIR) / "hud-history.conf");
      shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
        return test::loadVariant(name);
      });
      REQUIRE(shell->startGame("standard").has_value());
      auto ui = Ui::create(gpu().ctx, window, theme);
      REQUIRE(ui.has_value());
      REQUIRE((*ui)->setScale(scale).has_value());
      (*ui)->setVisualTime(0.75);
      auto target = OffscreenTarget::create(gpu().ctx, 1920, 1080);
      auto renderer = BoardRenderer::create(gpu().ctx);
      REQUIRE(target.has_value());
      REQUIRE(renderer.has_value());
      renderer->setTheme(theme);
      renderer->setVisualTime(0.75);
      const auto cam = view::OrbitCamera::frame(
          view::boundsOf(view::layout(shell->session()->variant().dims,
                                      shell->session()->viewConfig())),
          1920.0f / 1080.0f);
      const auto frame = [&](float dt, bool inspect) {
        (*ui)->tick(dt);
        (*ui)->newFrame();
        (void)(*ui)->build(*shell, 60);
        if (inspect) {
          const auto* status = ImGui::FindWindowByName("##status");
          REQUIRE(status != nullptr);
          CHECK_FALSE(status->Hidden);
          CHECK(status->DrawList->VtxBuffer.Size > 0);
          const auto* recent = ImGui::FindWindowByName("##recent");
          if (shell->session()->game().plyCount() > 0) {
            REQUIRE(recent != nullptr);
            CHECK(recent->Active);
            CHECK_FALSE(recent->Hidden);
            CHECK(recent->DrawList->VtxBuffer.Size >
                  0);  // normal text glyphs, no window background
            CHECK(recent->Pos.x >= 0);
            CHECK(recent->Pos.y >= 0);
            CHECK(recent->Pos.x + recent->Size.x <= 1920);
            CHECK(recent->Pos.y + recent->Size.y <= 1080);
          } else if (recent != nullptr)
            CHECK_FALSE(recent->Active);
        }
        (*ui)->endFrame();
        const auto set = renderer->buildInstances(shell->session()->snapshot(),
                                                  shell->session()->viewConfig());
        REQUIRE(renderer
                    ->render(
                        *target, set, cam,
                        [&](VkCommandBuffer cmd) { (*ui)->record(cmd); },
                        [&](VkCommandBuffer cmd) { (*ui)->recordBackground(cmd); })
                    .has_value());
        auto pixels = target->readPixels();
        REQUIRE(pixels.has_value());
        REQUIRE(gpu().ctx.takeValidationMessages().empty());
        return Image{1920, 1080, std::move(*pixels)};
      };
      for (int i = 0; i < 3; ++i) (void)frame(1, false);
      const auto equalFrames = [&] {
        const auto first = frame(0, true), next = frame(0, true);
        if (first.rgba != next.rgba) {
          REQUIRE(writePpm(first, capturePath("m237-hud-first")).has_value());
          REQUIRE(writePpm(next, capturePath("m237-hud-next")).has_value());
        }
        CHECK(bool(first.rgba == next.rgba));
      };
      for (const char* move :
           {"e2e4", "e7e5", "g1f3", "b8c6", "f1b5", "a7a6", "b5a4", "g8f6"}) {
        INFO(move);
        REQUIRE(shell->session()->playMoveText(move).has_value());
        shell->session()->setMoveProgress(1);
        equalFrames();
      }
      for (int i = 0; i < 3; ++i) {
        REQUIRE(shell->session()
                    ->apply(app::Action{.kind = app::ActionKind::Undo, .text = {}})
                    .has_value());
        equalFrames();
      }
      REQUIRE(shell->session()
                  ->apply(app::Action{.kind = app::ActionKind::Reset, .text = {}})
                  .has_value());
      equalFrames();
      REQUIRE(shell->session()->loadFen("4k3/8/8/8/8/8/4R3/4K3 b - - 0 1").has_value());
      REQUIRE(shell->session()->game().inCheck());
      equalFrames();
      REQUIRE(shell->session()
                  ->apply(app::Action{.kind = app::ActionKind::Resign, .text = {}})
                  .has_value());
      REQUIRE(shell->session()->game().result() != GameResult::InProgress);
      equalFrames();
    }
  }
}

TEST_CASE("SDL keyboard ownership distinguishes navigation from active UI",
          "[render][gpu][keyboard-routing]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("keyboard-routing", 1280, 720, SDL_WINDOW_HIDDEN);
  REQUIRE(window != nullptr);
  struct WindowGuard {
    SDL_Window* window;
    ~WindowGuard() { SDL_DestroyWindow(window); }
  } guard{window};
  for (const auto& theme : {view::Theme::console(), view::Theme::manifold()}) {
    DYNAMIC_SECTION("live controls " << theme.liveControls) {
      auto shell = app::Shell::create(
          {"standard"}, std::filesystem::path(CB_BINARY_DIR) / "keyboard-routing.conf");
      shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
        return test::loadVariant(name);
      });
      REQUIRE(shell->startGame("standard").has_value());
      auto ui = Ui::create(gpu().ctx, window, theme);
      REQUIRE(ui.has_value());
      auto& u = **ui;
      auto& session = *shell->session();
      auto& io = ImGui::GetIO();
      const auto frame = [&] {
        u.tick(0.25f);
        u.newFrame();
        (void)u.build(*shell, 60.0f);
        u.endFrame();
      };
      const auto settle = [&] {
        for (int i = 0; i < 4; ++i) frame();
      };
      const auto key = [&](SDL_Keycode code, SDL_Scancode scan, bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.windowID = SDL_GetWindowID(window);
        event.key.key = code;
        event.key.scancode = scan;
        event.key.down = down;
        event.key.repeat = false;
        const bool consumed = u.processEvent(event);
        CHECK(consumed == u.capturesKeyboard());
        return consumed;
      };
      const auto press = [&](SDL_Keycode code, SDL_Scancode scan) {
        const bool consumed = key(code, scan, true);
        frame();
        (void)key(code, scan, false);
        settle();
        return consumed;
      };
      const auto mouse = [&](bool down) {
        const ImVec2 at = standardDockButtonCentre(2);
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.windowID = SDL_GetWindowID(window);
        event.motion.x = at.x;
        event.motion.y = at.y;
        (void)u.processEvent(event);
        event = {};
        event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.windowID = SDL_GetWindowID(window);
        event.button.button = SDL_BUTTON_LEFT;
        event.button.down = down;
        event.button.x = at.x;
        event.button.y = at.y;
        (void)u.processEvent(event);
      };
      const auto idleKeys = [&] {
        REQUIRE_FALSE(io.WantTextInput);
        REQUIRE(GImGui->ActiveId == 0);
        for (const auto& [code, scan] :
             {std::pair{SDLK_U, SDL_SCANCODE_U},
              {SDLK_R, SDL_SCANCODE_R},
              {SDLK_F, SDL_SCANCODE_F},
              {SDLK_G, SDL_SCANCODE_G},
              {SDLK_LEFTBRACKET, SDL_SCANCODE_LEFTBRACKET},
              {SDLK_RIGHTBRACKET, SDL_SCANCODE_RIGHTBRACKET}}) {
          CAPTURE(code);
          CHECK_FALSE(press(code, scan));
        }
      };
      settle();
      REQUIRE(session.playMoveText("e2e4").has_value());
      settle();

      SECTION(
          "idle pointer and visible navigation focus pass app keys; Enter undoes once") {
        // Hold and release the view-mode button without changing the game.
        mouse(false);
        frame();
        mouse(true);
        frame();
        frame();  // capture flags describe the owner established by the previous frame
        CHECK(io.WantCaptureKeyboard);  // a held widget still owns keys
        CHECK(key(SDLK_U, SDL_SCANCODE_U, true));
        (void)key(SDLK_U, SDL_SCANCODE_U, false);
        mouse(false);
        settle();
        REQUIRE(session.game().plyCount() == 1);
        REQUIRE(io.NavActive);
        idleKeys();
        (void)press(SDLK_TAB, SDL_SCANCODE_TAB);
        REQUIRE(io.NavVisible);
        const ImGuiID first = GImGui->NavId;
        (void)press(SDLK_TAB, SDL_SCANCODE_TAB);
        CHECK(GImGui->NavId != first);
        idleKeys();
        ImGuiWindow* controls = ImGui::FindWindowByName("##controls");
        REQUIRE(controls != nullptr);
        const ImGuiID undo = controls->GetID("UNDO");
        for (int i = 0; i < 8 && GImGui->NavId != undo; ++i)
          (void)press(SDLK_TAB, SDL_SCANCODE_TAB);
        REQUIRE(GImGui->NavId == undo);
        (void)press(SDLK_RETURN, SDL_SCANCODE_RETURN);
        CHECK(session.game().plyCount() == 0);
        settle();
        CHECK(session.game().plyCount() == 0);
        CHECK_FALSE(press(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE));
      }

      SECTION("the real F12 text field captures shortcuts and accepts SDL text") {
        (void)press(SDLK_F12, SDL_SCANCODE_F12);
        REQUIRE(io.WantTextInput);
        REQUIRE(GImGui->ActiveId != 0);
        REQUIRE(key(SDLK_U, SDL_SCANCODE_U, true));
        SDL_Event text{};
        text.type = SDL_EVENT_TEXT_INPUT;
        text.text.windowID = SDL_GetWindowID(window);
        text.text.text = "u";
        CHECK(u.processEvent(text));
        frame();
        (void)key(SDLK_U, SDL_SCANCODE_U, false);
        settle();
        const ImGuiInputTextState* input = ImGui::GetInputTextState(GImGui->ActiveId);
        REQUIRE(input != nullptr);
        CHECK(std::string(input->TextA.Data) == "u");
        CHECK(session.game().plyCount() == 1);
        (void)press(SDLK_F12, SDL_SCANCODE_F12);
        idleKeys();
      }

      SECTION("hot-seat Tab belongs to the board; menus restore navigation") {
        session.setHotSeat(true);
        settle();
        CHECK_FALSE(io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard);
        const ImGuiID focus = GImGui->NavId;
        CHECK_FALSE(press(SDLK_Y, SDL_SCANCODE_Y));
        CHECK_FALSE(press(SDLK_TAB, SDL_SCANCODE_TAB));
        CHECK_FALSE(press(SDLK_BACKSLASH, SDL_SCANCODE_BACKSLASH));
        CHECK(GImGui->NavId == focus);
        CHECK(session.game().plyCount() == 1);
        shell->pause();
        settle();
        CHECK(io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard);
        (void)press(SDLK_TAB, SDL_SCANCODE_TAB);
        CHECK(io.NavVisible);
        shell->resume();
        settle();
        CHECK_FALSE(io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard);
        (void)press(SDLK_F12, SDL_SCANCODE_F12);
        CHECK(io.WantTextInput);
        CHECK(press(SDLK_R, SDL_SCANCODE_R));
      }

      SECTION(
          "hot-seat move confirmation captures app keys and permits modal navigation") {
        session.setHotSeat(true);
        session.setConfirmMoves(true);
        REQUIRE(session.applyScript("click e7\nclick e5").has_value());
        REQUIRE(session.pendingMove().active);
        frame();
        CHECK(u.capturesKeyboard());
        CHECK(key(SDLK_U, SDL_SCANCODE_U, true));
        (void)key(SDLK_U, SDL_SCANCODE_U, false);
        CHECK(key(SDLK_R, SDL_SCANCODE_R, true));
        (void)key(SDLK_R, SDL_SCANCODE_R, false);
        settle();
        CHECK(io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard);
        CHECK(io.WantCaptureKeyboard);
        CHECK(press(SDLK_U, SDL_SCANCODE_U));
        CHECK(press(SDLK_R, SDL_SCANCODE_R));
        CHECK(press(SDLK_Y, SDL_SCANCODE_Y));
        CHECK(session.game().plyCount() == 1);
        auto* modal = ImGui::FindWindowByName("confirmmove");
        REQUIRE(modal != nullptr);
        const ImGuiID play = modal->GetID("PLAY");
        (void)press(SDLK_TAB, SDL_SCANCODE_TAB);
        for (int i = 0; i < 5 && GImGui->NavId != play; ++i)
          (void)press(SDLK_TAB, SDL_SCANCODE_TAB);
        REQUIRE(GImGui->NavId == play);
        (void)key(SDLK_RETURN, SDL_SCANCODE_RETURN, true);
        frame();
        CHECK_FALSE(session.pendingMove().active);
        CHECK(ImGui::GetTopMostPopupModal() == nullptr);
        CHECK_FALSE(io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard);
        (void)key(SDLK_RETURN, SDL_SCANCODE_RETURN, false);
        const ImGuiID closedFocus = GImGui->NavId;
        (void)key(SDLK_TAB, SDL_SCANCODE_TAB, true);
        frame();
        CHECK(GImGui->NavId == closedFocus);
        (void)key(SDLK_TAB, SDL_SCANCODE_TAB, false);
        frame();
        CHECK_FALSE(u.capturesKeyboard());
        CHECK_FALSE(press(SDLK_TAB, SDL_SCANCODE_TAB));
        CHECK(session.game().plyCount() == 2);
        CHECK_FALSE(io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard);
      }

      SECTION("trailer authoring keys do not also activate HUD navigation") {
        app::AttractStep step;
        step.variant = "standard";
        step.moves = {"e2e4"};
        shell->startAttract({step});
        REQUIRE(shell->attracting());
        settle();
        CHECK_FALSE(io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard);
        const bool paused = shell->trailerPaused();
        CHECK_FALSE(press(SDLK_SPACE, SDL_SCANCODE_SPACE));
        CHECK_FALSE(press(SDLK_LEFT, SDL_SCANCODE_LEFT));
        CHECK_FALSE(press(SDLK_RIGHT, SDL_SCANCODE_RIGHT));
        CHECK_FALSE(press(SDLK_RETURN, SDL_SCANCODE_RETURN));
        CHECK_FALSE(press(SDLK_DELETE, SDL_SCANCODE_DELETE));
        CHECK(shell->attracting());
        CHECK(shell->trailerPaused() == paused);
        CHECK_FALSE(io.NavVisible);
        shell->stopAttract();
        settle();
        CHECK(io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard);
      }

      SECTION("promotion choices retain modal capture") {
        REQUIRE(session.loadFen("4k3/1P6/8/8/8/8/8/4K3 w - - 0 1").has_value());
        REQUIRE(session.applyScript("click b7\nclick b8").has_value());
        REQUIRE(session.pendingPromotion().active);
        frame();
        CHECK(u.capturesKeyboard());
        CHECK(key(SDLK_U, SDL_SCANCODE_U, true));
        (void)key(SDLK_U, SDL_SCANCODE_U, false);
        CHECK(key(SDLK_R, SDL_SCANCODE_R, true));
        (void)key(SDLK_R, SDL_SCANCODE_R, false);
        settle();
        CHECK(press(SDLK_U, SDL_SCANCODE_U));
        CHECK(press(SDLK_R, SDL_SCANCODE_R));
        CHECK(session.game().plyCount() == 0);
        auto* modal = ImGui::FindWindowByName("promotion");
        REQUIRE(modal != nullptr);
        const ImGuiID queen = modal->GetID("QUEEN");
        for (int i = 0; i < 7 && GImGui->NavId != queen; ++i)
          (void)press(SDLK_TAB, SDL_SCANCODE_TAB);
        REQUIRE(GImGui->NavId == queen);
        (void)press(SDLK_SPACE, SDL_SCANCODE_SPACE);
        CHECK_FALSE(session.pendingPromotion().active);
        CHECK(session.game().plyCount() == 1);
      }
    }
  }
  CHECK(gpu().ctx.validationErrorCount() == 0);
}

TEST_CASE("console submission resets LCD history in the same UI frame",
          "[render][gpu][panel-response]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("panel-console", 1280, 720, SDL_WINDOW_HIDDEN);
  REQUIRE(window != nullptr);
  struct WindowGuard {
    SDL_Window* window;
    ~WindowGuard() { SDL_DestroyWindow(window); }
  } guard{window};
  auto shell = app::Shell::create(
      {"standard"}, std::filesystem::path(CB_BINARY_DIR) / "panel-console.conf");
  shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
    return test::loadVariant(name);
  });
  REQUIRE(shell->startGame("standard").has_value());
  const auto theme = view::Theme::manifold();
  auto ui = Ui::create(gpu().ctx, window, theme);
  REQUIRE(ui.has_value());
  auto& u = **ui;
  BoardRenderer renderer;
  renderer.setTheme(theme);
  PanelResponse response;
  std::vector<PanelTarget> targets;
  InstanceSet set;
  auto* session = shell->session();
  const auto frame = [&] {
    u.tick(.016f);
    u.setVisualTime(100);
    u.newFrame();
    (void)u.build(*shell, 60);
    // This boundary is after console_.run, exactly as in interactive main.
    REQUIRE(response.prepare(shell->session(), renderer.theme(), renderer.options()));
    set = renderer.buildInstances(session->snapshot(), session->viewConfig(),
                                  &session->seams(), nullptr, {}, {}, {}, &targets);
    response.apply(set, targets, 100);
    u.endFrame();
  };
  const auto key = [&](SDL_Keycode code, SDL_Scancode scan, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.windowID = SDL_GetWindowID(window);
    event.key.key = code;
    event.key.scancode = scan;
    event.key.down = down;
    (void)u.processEvent(event);
  };
  const auto anyActive = [&] {
    return std::any_of(targets.begin(), targets.end(), [&](const auto& target) {
      return set.instances[target.first].panelSignal[1] > 0;
    });
  };
  for (int i = 0; i < 4; ++i) frame();
  key(SDLK_F12, SDL_SCANCODE_F12, true);
  frame();
  key(SDLK_F12, SDL_SCANCODE_F12, false);
  for (int i = 0; i < 4; ++i) frame();
  REQUIRE(ImGui::GetIO().WantTextInput);
  const auto epoch = session->presentationEpoch();
  const std::string command = "setfen " + toFen(session->game().position());
  SDL_Event text{};
  text.type = SDL_EVENT_TEXT_INPUT;
  text.text.windowID = SDL_GetWindowID(window);
  text.text.text = command.c_str();
  CHECK(u.processEvent(text));
  frame();
  REQUIRE(session->applyScript("click e2").has_value());
  frame();
  REQUIRE(anyActive());
  key(SDLK_RETURN, SDL_SCANCODE_RETURN, true);
  frame();
  CHECK(shell->session() == session);
  CHECK(session->presentationEpoch() != epoch);
  CHECK_FALSE(anyActive());
  key(SDLK_RETURN, SDL_SCANCODE_RETURN, false);
  for (int i = 0; i < 4; ++i) frame();
  CHECK_FALSE(anyActive());
  CHECK(gpu().ctx.validationErrorCount() == 0);
}

TEST_CASE("manifold settings footer actions remain clickable after responsive reflow",
          "[render][gpu][control-layout]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  for (const auto& size :
       {std::array{1920, 1080, 1}, std::array{1920, 1080, 3}, std::array{960, 540, 3}}) {
    for (bool reset : {false, true}) {
      CAPTURE(size, reset);
      SDL_Window* window =
          SDL_CreateWindow("responsive-footer", size[0], size[1], SDL_WINDOW_HIDDEN);
      REQUIRE(window != nullptr);
      struct WindowGuard {
        SDL_Window* window;
        ~WindowGuard() { SDL_DestroyWindow(window); }
      } guard{window};
      auto shell = app::Shell::create(
          {"standard"}, std::filesystem::path(CB_BINARY_DIR) / "responsive-footer.conf");
      shell->go(app::Screen::Settings);
      shell->settings().guiScale = static_cast<float>(size[2]);
      shell->settings().vsync = false;  // Reset has a measurable independent result.
      auto ui = Ui::create(gpu().ctx, window, view::Theme::manifold());
      REQUIRE(ui.has_value());
      REQUIRE((*ui)->setScale(static_cast<float>(size[2])).has_value());
      const auto frame = [&] {
        (*ui)->tick(1);
        (*ui)->newFrame();
        auto request = (*ui)->build(*shell, 60);
        (*ui)->endFrame();
        return request;
      };
      for (int i = 0; i < 4; ++i) (void)frame();
      ImGuiWindow* footer = nullptr;
      for (auto* candidate : GImGui->Windows)
        if (std::strstr(candidate->Name, "settingsfooter")) footer = candidate;
      REQUIRE(footer != nullptr);
      const ImGuiID id = footer->GetID(reset ? "RESET TO DEFAULTS" : "BACK");
      // Locate the actual real widget via its navigation rectangle, and use normal
      // scrolling to bring it into view. No assumed screen pixel or forced capture.
      ImGui::FocusWindow(footer);
      ImGui::SetFocusID(id, footer);
      (void)frame();
      const auto rect = [&] {
        ImRect r = footer->NavRectRel[ImGuiNavLayer_Main];
        r.Translate(footer->Pos);
        return r;
      };
      for (int i = 0; i < 3; ++i) {
        ImGui::ScrollToRect(footer, rect(), ImGuiScrollFlags_KeepVisibleCenterY);
        (void)frame();
      }
      const ImRect target = rect();
      REQUIRE(target.GetWidth() > 0);
      REQUIRE(target.GetHeight() > 0);
      const ImVec2 center = target.GetCenter();
      CHECK(center.x >= 0);
      CHECK(center.x < static_cast<float>(size[0]));
      CHECK(center.y >= 0);
      CHECK(center.y < static_cast<float>(size[1]));
      (*ui)->injectMouse(center.x, center.y, false);
      (void)frame();
      (*ui)->injectMouse(center.x, center.y, true);
      (void)frame();
      (*ui)->injectMouse(center.x, center.y, false);
      const auto request = frame();
      if (reset) {
        CHECK(request.applyScale);
        CHECK(request.settingsChanged);
        CHECK(shell->settings().vsync);
      } else {
        CHECK(shell->screen() == app::Screen::MainMenu);
      }
    }
  }
  CHECK(gpu().ctx.validationErrorCount() == 0);
}

TEST_CASE("the library Start action is clickable at three times UI scale",
          "[render][gpu]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("library-footer", 1920, 1080, SDL_WINDOW_HIDDEN);
  REQUIRE(window != nullptr);
  struct WindowGuard {
    SDL_Window* window;
    ~WindowGuard() { SDL_DestroyWindow(window); }
  } guard{window};
  for (const auto& theme : {view::Theme::console(), view::Theme::manifold()}) {
    auto shell = app::Shell::create(
        {"standard"}, std::filesystem::path(CB_BINARY_DIR) / "library-footer.conf");
    shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
      return test::loadVariant(name);
    });
    shell->go(app::Screen::NewGame);
    auto ui = Ui::create(gpu().ctx, window, theme);
    REQUIRE(ui.has_value());
    REQUIRE((*ui)->setScale(3.0f).has_value());
    const auto frame = [&] {
      (*ui)->tick(1.0f);
      (*ui)->newFrame();
      auto request = (*ui)->build(*shell, 60.0f);
      (*ui)->endFrame();
      return request;
    };
    for (int i = 0; i < 3; ++i) (void)frame();
    (*ui)->injectMouse(1200.0f, 850.0f, false);
    (void)frame();
    (*ui)->injectMouse(1200.0f, 850.0f, true);
    (void)frame();
    (*ui)->injectMouse(1200.0f, 850.0f, false);
    const auto request = frame();
    CHECK(request.loadVariant == "standard");
  }
  CHECK(gpu().ctx.validationErrorCount() == 0);
}

TEST_CASE("the board screen's real ambient field is submitted behind the board",
          "[render][gpu]") {
  // The synthetic fill above proves the callback ordering; this proves the real wiring -
  // `Ui::build` fills the field's dedicated list and `Ui::recordBackground` submits it -
  // by comparing the field drawn before the board against the same field drawn after it.
  // With the field behind, the board's opaque geometry hides part of it; drawn last, the
  // field covers the board instead, so strictly more field pixels survive.
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);

  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdlGuard;
  constexpr int kSize = 256;
  SDL_Window* window =
      SDL_CreateWindow("field-test", kSize, kSize * 3 / 4, SDL_WINDOW_HIDDEN);
  REQUIRE(window != nullptr);
  struct WinGuard {
    SDL_Window* window;
    ~WinGuard() { SDL_DestroyWindow(window); }
  } winGuard{window};

  auto shell = app::Shell::create(
      {"standard"}, std::filesystem::path(CB_BINARY_DIR) / "field-test.conf");
  REQUIRE(shell != nullptr);
  shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
    try {
      return test::loadVariant(name);
    } catch (const std::exception& e) {
      return fail(ErrorCode::ParseError, e.what());
    }
  });
  REQUIRE(shell->startGame("standard").has_value());

  // The wood theme: the manifold game screen shows stars instead of this field (M23.10
  // 6).
  auto ui = Ui::create(gpu().ctx, window, view::Theme::console());
  REQUIRE(ui.has_value());
  Ui& u = **ui;

  const VariantSpec& v = shell->session()->variant();
  const view::ViewConfig cfg = view::ViewConfig::forBoard(v.dims);
  const view::OrbitCamera cam =
      view::OrbitCamera::frame(view::boundsOf(view::layout(v.dims, cfg)));
  const InstanceSet set =
      BoardRenderer{}.buildInstances(shell->session()->snapshot(), cfg);

  auto target = OffscreenTarget::create(gpu().ctx, kSize, kSize * 3 / 4);
  REQUIRE(target.has_value());
  auto renderer = BoardRenderer::create(gpu().ctx);
  REQUIRE(renderer.has_value());

  const auto read = [&](const std::function<void(VkCommandBuffer)>& overlay,
                        const std::function<void(VkCommandBuffer)>& background) {
    REQUIRE(renderer->render(*target, set, cam, overlay, background).has_value());
    auto px = target->readPixels();
    REQUIRE(px.has_value());
    Image img;
    img.width = target->width();
    img.height = target->height();
    img.rgba = std::move(*px);
    return img;
  };
  const auto diffCount = [](const Image& a, const Image& b) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < a.rgba.size(); i += 4) {
      if (std::memcmp(&a.rgba[i], &b.rgba[i], 4) != 0) ++n;
    }
    return n;
  };

  (void)gpu().ctx.takeValidationMessages();
  Image none{}, bestNone{}, bestEarly{}, bestLate{};
  std::size_t bestGain = 0;
  std::size_t fieldPixels = 0;
  // A handful of field frames: bodies orbit, so at least one puts a stroke over the
  // board, which is the case the fix has to get right.
  for (int frame = 0; frame < 24; ++frame) {
    u.tick(0.15f);
    u.newFrame();
    (void)u.build(*shell, 60.0f);
    u.endFrame();
    none = read({}, {});
    const Image early = read({}, [&](VkCommandBuffer c) { u.recordBackground(c); });
    const Image late = read([&](VkCommandBuffer c) { u.recordBackground(c); }, {});
    const std::size_t earlyDiff = diffCount(early, none);
    const std::size_t lateDiff = diffCount(late, none);
    if (earlyDiff > 0) fieldPixels = earlyDiff;
    if (lateDiff > earlyDiff && lateDiff - earlyDiff > bestGain) {
      bestGain = lateDiff - earlyDiff;
      bestNone = none;
      bestEarly = early;
      bestLate = late;
    }
  }

  // The field reaches the frame at all through `recordBackground`...
  REQUIRE(fieldPixels > 0);
  // ...and the board occludes it: drawn first it loses pixels to the board, drawn last it
  // does not.
  REQUIRE(bestGain > 0);
  CHECK(diffCount(bestEarly, none) < diffCount(bestLate, none));

  CAPTURE(gpu().ctx.takeValidationMessages());
  REQUIRE(gpu().ctx.validationErrorCount() == 0);
  // Three frames of the same moment, for a human: the board alone, the field drawn behind
  // it (the fix), and the field drawn over it (the bug). `field-behind` must show the
  // board intact where `field-over` shows the wireframe lying across it.
  REQUIRE(writePpm(bestNone, capturePath("field-none")).has_value());
  REQUIRE(writePpm(bestEarly, capturePath("field-behind")).has_value());
  REQUIRE(writePpm(bestLate, capturePath("field-over")).has_value());
}

TEST_CASE("result panel rematches, returns to menu and collapses without pausing",
          "[render][gpu][result]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  auto* window = SDL_CreateWindow("result", 1920, 1080, SDL_WINDOW_HIDDEN);
  REQUIRE(window);
  struct WindowGuard {
    SDL_Window* w;
    ~WindowGuard() { SDL_DestroyWindow(w); }
  } guard{window};
  auto shell = app::Shell::create(
      {"standard"}, std::filesystem::path(CB_BINARY_DIR) / "result-panel.conf");
  shell->settings() = app::Settings{};
  shell->setVariantLoader(
      [](const std::string& n) -> Result<VariantSpec> { return test::loadVariant(n); });
  REQUIRE(shell->startGame("standard").has_value());
  auto& session = *shell->session();
  const auto mate = [&] {
    REQUIRE(session
                .applyScript("click f2\nclick f3\nclick e7\nclick e5\nclick g2\nclick "
                             "g4\nclick d8\nclick h4")
                .has_value());
    REQUIRE(session.showResult());
  };
  mate();
  auto ui = Ui::create(gpu().ctx, window, view::Theme::manifold());
  REQUIRE(ui);
  const auto frame = [&] {
    (*ui)->newFrame();
    (void)(*ui)->build(*shell, 60);
    (*ui)->endFrame();
  };
  frame();
  frame();
  REQUIRE(ImGui::FindWindowByName("##result")->Active);
  shell->back();
  frame();
  CHECK(shell->screen() == app::Screen::Game);
  CHECK(session.resultCollapsed());
  CHECK_FALSE(ImGui::FindWindowByName("##result")->Active);
  REQUIRE(session.showResult());
  frame();
  frame();
  // The controls use measured panel coordinates; existing dock fixtures stay untouched.
  const auto* result = ImGui::FindWindowByName("##result");
  REQUIRE(result != nullptr);
  // The action row stays inside the panel.
  const auto click = [&](ImVec2 p) {
    (*ui)->injectMouse(p.x, p.y, true);
    frame();
    (*ui)->injectMouse(p.x, p.y, false);
    frame();
  };
  const auto boot = session.bootSerial();
  // M29: REMATCH, REVIEW and MENU are one row of icon squares; the interface reports
  // where it drew each control, by its automation name.
  // The dock has a MENU too: the panel's controls are asked for by their window.
  const auto centre = [&](const char* name) {
    const auto r = (*ui)->controlRect(name, "##result");
    REQUIRE(r.has_value());
    return ImVec2(((*r)[0] + (*r)[2]) * .5f, ((*r)[1] + (*r)[3]) * .5f);
  };
  const auto rematch = centre("REMATCH"), menu = centre("MENU");
  CHECK(rematch.y == menu.y);
  CHECK(rematch.x < menu.x);
  CHECK(rematch.x > result->Pos.x);
  CHECK(menu.x < result->Pos.x + result->Size.x);
  CHECK(menu.y < result->Pos.y + result->Size.y);
  click(rematch);
  CHECK(session.game().plyCount() == 0);
  CHECK(session.bootSerial() == boot + 1);
  mate();
  frame();
  frame();
  click(centre("MENU"));
  CHECK(shell->screen() == app::Screen::MainMenu);
  CHECK(gpu().ctx.takeValidationMessages().empty());
}

TEST_CASE("result panel offers review, which esc leaves",
          "[render][gpu][result][review]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  auto* window = SDL_CreateWindow("review", 1920, 1080, SDL_WINDOW_HIDDEN);
  REQUIRE(window);
  struct WindowGuard {
    SDL_Window* w;
    ~WindowGuard() { SDL_DestroyWindow(w); }
  } guard{window};
  auto shell = app::Shell::create(
      {"standard"}, std::filesystem::path(CB_BINARY_DIR) / "review-panel.conf");
  shell->settings() = app::Settings{};
  shell->setVariantLoader(
      [](const std::string& n) -> Result<VariantSpec> { return test::loadVariant(n); });
  REQUIRE(shell->startGame("standard").has_value());
  auto& session = *shell->session();
  REQUIRE(session
              .applyScript("click f2\nclick f3\nclick e7\nclick e5\nclick g2\nclick "
                           "g4\nclick d8\nclick h4")
              .has_value());
  REQUIRE(session.showResult());
  auto ui = Ui::create(gpu().ctx, window, view::Theme::manifold());
  REQUIRE(ui);
  const auto frame = [&] {
    (*ui)->newFrame();
    (void)(*ui)->build(*shell, 60);
    (*ui)->endFrame();
  };
  frame();
  frame();
  auto* result = ImGui::FindWindowByName("##result");
  REQUIRE(result->Active);
  const auto click = [&](ImVec2 p) {
    (*ui)->injectMouse(p.x, p.y, true);
    frame();
    (*ui)->injectMouse(p.x, p.y, false);
    frame();
  };
  // REVIEW is the middle of three stacked rows.
  click(ImVec2(result->Pos.x + result->Size.x * .5f,
               result->Pos.y + result->Size.y * .69f));
  REQUIRE(session.reviewPly());
  CHECK(*session.reviewPly() == 4);
  CHECK(session.game().plyCount() == 4);
  CHECK(session.resultCollapsed());  // the panel gives way to the RESULT tab
  frame();
  CHECK_FALSE(ImGui::FindWindowByName("##result")->Active);
  CHECK(ImGui::FindWindowByName("##controls")->Active);
  // Esc leaves review first; the next one collapses nothing more, then pauses.
  shell->back();
  CHECK_FALSE(session.reviewPly());
  CHECK(shell->screen() == app::Screen::Game);
  frame();
  CHECK(gpu().ctx.takeValidationMessages().empty());
}

TEST_CASE("every screen builds cleanly and stays inside the viewport at scales 1 and 3",
          "[render][gpu][screens]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  using S = app::Screen;
  for (const S screen :
       {S::Welcome, S::MainMenu, S::NewGame, S::Watch, S::Game, S::Paused, S::Settings,
        S::GameInfo, S::PieceMoves, S::QuitConfirm, S::PauseQuitConfirm}) {
    for (const float scale : {1.0f, 3.0f}) {
      CAPTURE(static_cast<int>(screen), scale);
      SDL_Window* window = SDL_CreateWindow("screens", 1920, 1080, SDL_WINDOW_HIDDEN);
      REQUIRE(window != nullptr);
      struct WindowGuard {
        SDL_Window* window;
        ~WindowGuard() { SDL_DestroyWindow(window); }
      } guard{window};
      auto shell = app::Shell::create(
          {"standard"}, std::filesystem::path(CB_BINARY_DIR) / "screens.conf");
      shell->settings().guiScale = scale;
      shell->settings().vsync = false;
      if (screen == S::Paused || screen == S::PauseQuitConfirm) shell->pause();
      if (screen != S::Game && screen != S::Paused) shell->go(screen);
      auto ui = Ui::create(gpu().ctx, window, view::Theme::manifold());
      REQUIRE(ui.has_value());
      REQUIRE((*ui)->setScale(scale).has_value());
      for (int i = 0; i < 6; ++i) {
        (*ui)->tick(1);
        (*ui)->newFrame();
        (void)(*ui)->build(*shell, 60);
        (*ui)->endFrame();
      }
      const ImVec2 size = ImGui::GetMainViewport()->Size;
      int pane = 0;
      for (const ImGuiWindow* w : GImGui->Windows) {
        if (!w->Active || w->Name[0] != '#') continue;
        if (std::strncmp(w->Name, "##", 2) != 0) continue;
        // Only the menu panes are bounded; the game's HUD windows have their own tests.
        if (screen == S::Game || w->ChildId != 0) continue;
        ++pane;
        // A pane is laid out centred on its content, so the window may be taller than the
        // screen while what it holds is not: bound the content, and the width.
        const float bottom = w->Pos.y + std::min(w->Size.y, w->ContentSize.y);
        CHECK(w->Pos.x >= -0.5f);
        CHECK(w->Pos.y >= -0.5f);
        CHECK(w->Pos.x + w->Size.x <= size.x + 0.5f);
        CHECK(bottom <= size.y + 0.5f);
      }
      if (screen != S::Game) CHECK(pane >= 1);
      CHECK(gpu().ctx.takeValidationMessages().empty());
    }
  }
}

TEST_CASE("a screen move runs on the shell clock, holds the board, and a skip ends it",
          "[render][gpu][screens][transition]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("moves", 1920, 1080, SDL_WINDOW_HIDDEN);
  REQUIRE(window != nullptr);
  struct WindowGuard {
    SDL_Window* window;
    ~WindowGuard() { SDL_DestroyWindow(window); }
  } guard{window};
  auto shell = app::Shell::create({"standard"},
                                  std::filesystem::path(CB_BINARY_DIR) / "moves.conf");
  shell->settings().vsync = false;
  shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
    return test::loadVariant(name);
  });
  REQUIRE(shell->startGame("standard").has_value());
  auto ui = Ui::create(gpu().ctx, window, view::Theme::manifold());
  REQUIRE(ui.has_value());
  const auto frame = [&](float dt) {
    (*ui)->tick(dt);
    (*ui)->newFrame();
    (void)(*ui)->build(*shell, 60);
    (*ui)->endFrame();
  };
  frame(1);  // the game screen, settled
  CHECK((*ui)->screenMove() == app::ScreenMove::Cut);

  shell->pause();
  frame(0);
  CHECK((*ui)->screenMove() == app::ScreenMove::GameToPause);
  frame(0.1f);   // 0.1 s of 0.3: still running, on the one clock
  frame(0.25f);  // past the end
  CHECK_FALSE((*ui)->holdsBoard());

  shell->go(app::Screen::MainMenu);
  frame(0);
  CHECK((*ui)->screenMove() == app::ScreenMove::GameToMenu);
  CHECK((*ui)->holdsBoard());
  frame(0.3f);
  CHECK((*ui)->holdsBoard());
  CHECK((*ui)->powerDownProgress() > 0.3f);
  CHECK((*ui)->powerDownProgress() < 0.5f);
  (*ui)->skipTransition();
  frame(0);
  CHECK_FALSE((*ui)->holdsBoard());
  CHECK((*ui)->powerDownProgress() == 0.0f);

  // Calm: the same move is a single 0.3 s cross-fade and never holds the board.
  (*ui)->setPresentationIntensity(0.0f);
  shell->go(app::Screen::Game);
  frame(0);
  shell->pause();
  frame(0);
  shell->go(app::Screen::MainMenu);
  frame(0);
  CHECK_FALSE((*ui)->holdsBoard());
  CHECK(gpu().ctx.takeValidationMessages().empty());
}

TEST_CASE("seam legend hover covers swatches and labels and clears each frame",
          "[render][gpu][seams]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  auto* window = SDL_CreateWindow("seam hover", 1280, 720, SDL_WINDOW_HIDDEN);
  REQUIRE(window);
  struct WindowGuard {
    SDL_Window* w;
    ~WindowGuard() { SDL_DestroyWindow(w); }
  } guard{window};
  auto shell = app::Shell::create({"torus"}, {});
  shell->setVariantLoader(
      [](const std::string& n) -> Result<VariantSpec> { return test::loadVariant(n); });
  REQUIRE(shell->startGame("torus").has_value());
  auto ui = Ui::create(gpu().ctx, window, view::Theme::manifold());
  REQUIRE(ui);
  const auto frame = [&](ImVec2 pos) {
    (*ui)->injectMouse(pos.x, pos.y, false);
    (*ui)->tick(1);
    (*ui)->newFrame();
    (void)(*ui)->build(*shell, 60);
    (*ui)->endFrame();
  };
  frame({-100, -100});
  frame({-100, -100});
  CHECK((*ui)->seamHover() == -1);
  const auto* plate = ImGui::FindWindowByName("##variant");
  REQUIRE(plate);
  const auto legend =
      view::seamLegend(shell->session()->seams(), shell->session()->viewConfig(),
                       shell->session()->variant().dims);
  REQUIRE(legend.size() == 2);
  std::vector<ImVec2> swatches;
  for (const auto& entry : legend) {
    ImVec2 lo(FLT_MAX, FLT_MAX), hi(-FLT_MAX, -FLT_MAX);
    for (const auto& vertex : plate->DrawList->VtxBuffer) {
      if (vertex.col != widgets::u32(entry.color)) continue;
      lo.x = std::min(lo.x, vertex.pos.x);
      lo.y = std::min(lo.y, vertex.pos.y);
      hi.x = std::max(hi.x, vertex.pos.x);
      hi.y = std::max(hi.y, vertex.pos.y);
    }
    REQUIRE(lo.x < hi.x);
    swatches.push_back({(lo.x + hi.x) * .5f, (lo.y + hi.y) * .5f});
  }
  for (std::size_t i = 0; i < swatches.size(); ++i) {
    frame(swatches[i]);
    CHECK((*ui)->seamHover() == legend[i].screenAxis);
    frame({swatches[i].x + 26, swatches[i].y});
    CHECK((*ui)->seamHover() == legend[i].screenAxis);
  }
  shell->session()->setSeamHoverPin(legend[0].screenAxis);
  frame(swatches[1]);
  CHECK((*ui)->seamHover() == legend[0].screenAxis);
  shell->session()->setSeamHoverPin(std::nullopt);
  frame({-100, -100});
  CHECK((*ui)->seamHover() == -1);
  frame(swatches[0]);
  CHECK((*ui)->seamHover() == legend[0].screenAxis);
  shell->pause();
  frame({-100, -100});
  CHECK((*ui)->seamHover() == -1);
  shell->go(app::Screen::MainMenu);
  frame({-100, -100});
  CHECK((*ui)->seamHover() == -1);
  REQUIRE(shell->startGame("mirrorbox").has_value());
  frame(swatches[0]);
  CHECK((*ui)->seamHover() == -1);
  CHECK(gpu().ctx.takeValidationMessages().empty());
}

TEST_CASE("the tutor coach, ring and hub sit inside the screen and take clicks (M31.3)",
          "[render][gpu][tutorial]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("tutor", 1920, 1080, SDL_WINDOW_HIDDEN);
  REQUIRE(window != nullptr);
  struct WindowGuard {
    SDL_Window* window;
    ~WindowGuard() { SDL_DestroyWindow(window); }
  } guard{window};
  const auto clickCell = [](app::Shell& sh, const char* name) {
    app::Session& s = *sh.session();
    app::Action a;
    a.kind = app::ActionKind::ClickCell;
    a.cell = *parseCell(s.variant().dims, name);
    REQUIRE(s.apply(a).has_value());
  };
  const auto overlaps = [](const ImGuiWindow* a, const ImGuiWindow* b) {
    return a->Pos.x < b->Pos.x + b->Size.x && b->Pos.x < a->Pos.x + a->Size.x &&
           a->Pos.y < b->Pos.y + b->Size.y && b->Pos.y < a->Pos.y + a->Size.y;
  };
  for (const auto& theme : {view::Theme::console(), view::Theme::manifold()}) {
    for (const float scale : {1.0f, 3.0f}) {
      CAPTURE(scale, theme.liveControls);
      auto shell = app::Shell::create(
          {"standard"}, std::filesystem::path(CB_BINARY_DIR) / "tutor-ui.conf");
      shell->settings().vsync = false;
      shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
        return test::loadVariant(name);
      });
      shell->tutorial().setLevels(
          io::loadTutorialLevels(test::repoRoot() / "assets/tutorial/levels"));
      REQUIRE(shell->tutorial().levels().size() >= 2);
      auto ui = Ui::create(gpu().ctx, window, theme);
      REQUIRE(ui.has_value());
      REQUIRE((*ui)->setScale(scale).has_value());
      UiRequest lastRequest;
      const auto frame = [&](float dt = 0.1f) {
        (*ui)->tick(dt);
        (*ui)->newFrame();
        lastRequest = (*ui)->build(*shell, 60);
        (*ui)->endFrame();
      };
      const auto settle = [&] {
        for (int i = 0; i < 12; ++i) frame(1.0f);
      };
      const auto checkCoach = [&] {
        const auto* coach = ImGui::FindWindowByName("##tutor");
        REQUIRE(coach != nullptr);
        CHECK(coach->Active);
        // Never into the dock, and never over the board's stage (M31.3 review 2).
        const auto* dockWin = ImGui::FindWindowByName("##controls");
        REQUIRE(dockWin != nullptr);
        CHECK(coach->Pos.y + coach->Size.y <= dockWin->Pos.y + 0.5f);
        const float* st = lastRequest.stageRect;
        const bool onStage =
            (coach->Pos.x < st[0] + st[2] && st[0] < coach->Pos.x + coach->Size.x) &&
            (coach->Pos.y < st[1] + st[3] && st[1] < coach->Pos.y + coach->Size.y);
        INFO("coach " << coach->Pos.x << "," << coach->Pos.y << " " << coach->Size.x
                      << "x" << coach->Size.y << " stage " << st[0] << "," << st[1] << " "
                      << st[2] << "x" << st[3]);
        CHECK_FALSE(onStage);
        // The text fits: the coach never scrolls its words away (M31.3 review, round 2).
        for (const ImGuiWindow* c : coach->DC.ChildWindows)
          if (std::strstr(c->Name, "##tutortext") != nullptr) {
            INFO("scroll range " << c->ScrollMax.y << " at " << scale);
            CHECK(c->ScrollMax.y <= 0.5f);
          }
        CHECK(coach->Pos.x >= 0);
        CHECK(coach->Pos.y >= 0);
        CHECK(coach->Pos.x + coach->Size.x <= 1920.5f);
        CHECK(coach->Pos.y + coach->Size.y <= 1080.5f);
        for (const char* other : {"##status", "##controls", "##variant"}) {
          const auto* w = ImGui::FindWindowByName(other);
          REQUIRE(w != nullptr);
          CHECK_FALSE(overlaps(coach, w));
        }
        // The coach gives the right-hand ledger and trays room too.
        for (const char* other : {"##recent", "##captured"}) {
          const auto* w = ImGui::FindWindowByName(other);
          if (w != nullptr && w->Active) CHECK_FALSE(overlaps(coach, w));
        }
      };
      // Lesson 1: the coach is there, the dock hint line is not, no ring yet.
      REQUIRE(shell->startLevel(0).has_value());
      settle();
      checkCoach();
      {
        // M29 picks up M30's HINT / SKIP: square icon buttons in the coach's own window,
        // no word drawn for them, the words back with `control_icons false`.
        const float side = std::ceil(widgets::controlHeight());
        const auto* coach = ImGui::FindWindowByName("##tutor");
        REQUIRE(coach != nullptr);
        for (const char* id : {"HINT", "SKIP"}) {
          CAPTURE(id);
          const auto r = (*ui)->controlRect(id, "##tutor");
          REQUIRE(r.has_value());
          CHECK(std::abs((*r)[2] - (*r)[0] - side) < 1.01f);
          CHECK(std::abs((*r)[3] - (*r)[1] - side) < 1.01f);
        }
        const int iconGlyphs = glyphVertices(*coach->DrawList);
        shell->settings().controlIcons = false;
        frame();
        frame();
        const auto word = (*ui)->controlRect("HINT", "##tutor");
        REQUIRE(word.has_value());
        CHECK((*word)[2] - (*word)[0] > side + 1);
        // "HINT" and "SKIP": eight letters, four vertices each, and nothing else changed.
        CHECK(glyphVertices(*ImGui::FindWindowByName("##tutor")->DrawList) ==
              iconGlyphs + 8 * 4);
        shell->settings().controlIcons = true;
        settle();
        // A press on the HINT icon climbs the ladder; a press on SKIP leaves the lesson.
        const auto hint = (*ui)->controlRect("HINT", "##tutor");
        REQUIRE(hint.has_value());
        REQUIRE(shell->tutorial().rung() == 0);
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(((*hint)[0] + (*hint)[2]) * .5f,
                            ((*hint)[1] + (*hint)[3]) * .5f);
        io.AddMouseButtonEvent(0, true);
        frame();
        io.AddMouseButtonEvent(0, false);
        frame();
        CHECK(shell->tutorial().rung() == 1);
        shell->restartLevel();
        settle();
      }
      // The hint ladder's text and the lesson-1 link make the coach as tall as it gets.
      shell->tutorial().requestHint(*shell->session());
      settle();
      checkCoach();
      for (int rung = 2; rung <= 3; ++rung) {
        shell->tutorial().requestHint(*shell->session());
        settle();
        checkCoach();
      }
      shell->restartLevel();
      settle();
      CHECK((*ui)->tutorRing().empty());
      {
        // RESET inside a lesson restarts the lesson (the tutor too), by a real press.
        clickCell(*shell, "d1");
        clickCell(*shell, "d2");
        while (shell->session()->advanceAnimation(1.0f)) {
        }
        shell->advanceTutorial(0.016f);
        REQUIRE(shell->tutorial().phase() == app::TutorPhase::Wrong);
        REQUIRE(shell->session()->game().plyCount() == 1);
        settle();
        const auto reset = (*ui)->controlRect("RESET", "##controls");
        REQUIRE(reset.has_value());
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(((*reset)[0] + (*reset)[2]) * .5f,
                            ((*reset)[1] + (*reset)[3]) * .5f);
        io.AddMouseButtonEvent(0, true);
        frame();
        io.AddMouseButtonEvent(0, false);
        frame();
        CHECK(shell->tutorial().phase() == app::TutorPhase::Playing);
        CHECK(shell->tutorial().step() == 0);
        CHECK(shell->tutorial().current() == std::optional<std::size_t>(0));
        CHECK(shell->session()->game().plyCount() == 0);
        settle();
      }
      CHECK((*ui)->dockRect("UNDO").has_value());
      CHECK((*ui)->dockRect("RESET").has_value());
      CHECK((*ui)->dockRect("MENU").has_value());
      // Solved: the success line is whole too (a move is on the ledger, it keeps its
      // rows).
      clickCell(*shell, "d1");
      clickCell(*shell, "d4");
      while (shell->session()->advanceAnimation(1.0f)) {
      }
      shell->advanceTutorial(0.016f);
      REQUIRE(shell->tutorial().phase() == app::TutorPhase::Solved);
      settle();
      checkCoach();
      {
        // At least the newest row of the move ledger is drawn beside the dock (round 2).
        const auto* ledger = ImGui::FindWindowByName("##recent");
        REQUIRE(ledger != nullptr);
        REQUIRE(ledger->DC.ChildWindows.size() == 1);
        INFO("ledger " << ledger->Size.y << " rows "
                       << ledger->DC.ChildWindows[0]->Size.y);
        CHECK(ledger->DC.ChildWindows[0]->Size.y >= 10.0f * scale);
      }
      shell->restartLevel();
      settle();
      // A wrong move: the coach says so and UNDO is ringed.
      clickCell(*shell, "d1");
      clickCell(*shell, "d2");
      while (shell->session()->advanceAnimation(1.0f)) {
      }
      shell->advanceTutorial(0.016f);
      REQUIRE(shell->tutorial().phase() == app::TutorPhase::Wrong);
      frame();
      checkCoach();
      CHECK((*ui)->tutorRing() == "UNDO");
      // The ring is drawn: the dock's draw list holds more vertices than without it.
      const auto* dock = ImGui::FindWindowByName("##controls");
      REQUIRE(dock != nullptr);
      const int withRing = dock->DrawList->VtxBuffer.Size;
      shell->advanceTutorial(4.5f);  // the tutor undoes it itself
      frame();
      CHECK((*ui)->tutorRing().empty());
      CHECK(dock->DrawList->VtxBuffer.Size < withRing);
      // Lesson 2, mate: no result panel for a puzzle lesson.
      REQUIRE(shell->startLevel(1).has_value());
      settle();
      checkCoach();
      clickCell(*shell, "a1");
      clickCell(*shell, "a8");
      while (shell->session()->advanceAnimation(1.0f)) {
      }
      shell->advanceTutorial(0.016f);
      REQUIRE(shell->tutorial().phase() == app::TutorPhase::Solved);
      REQUIRE(shell->session()->game().result() != GameResult::InProgress);
      // The front end feeds the end event's age every frame; it must not open the panel.
      (*ui)->setResultAge(1000.0f);
      (void)shell->session()->showResult();
      for (int i = 0; i < 40; ++i) frame(0.5f);
      checkCoach();
      CHECK(shell->tutorialSuppressesResult());
      const auto* result = ImGui::FindWindowByName("##result");
      CHECK((result == nullptr || !result->Active));
      // The control: outside a lesson the same mate shows its result panel.
      shell->tutorial().end();
      REQUIRE_FALSE(shell->tutorialSuppressesResult());
      for (int i = 0; i < 10; ++i) frame(0.5f);
      result = ImGui::FindWindowByName("##result");
      REQUIRE(result != nullptr);
      CHECK(result->Active);
      CHECK(gpu().ctx.takeValidationMessages().empty());
      // The hub: the first row is clickable and opens that lesson's card.
      shell->leaveTutorial();
      REQUIRE(shell->screen() == app::Screen::Welcome);
      settle();
      const auto* body = ImGui::FindWindowByName("##welcomebody");
      // A child's name is prefixed by its parent's; find it by suffix.
      const ImGuiWindow* hub = nullptr;
      for (const ImGuiWindow* w : GImGui->Windows)
        if (w->Active && std::strstr(w->Name, "##welcomebody") != nullptr) hub = w;
      (void)body;
      REQUIRE(hub != nullptr);
      CHECK(hub->Pos.x + hub->Size.x <= 1920.5f);
      CHECK(hub->Pos.y + hub->Size.y <= 1080.5f);
      bool opened = false;
      for (float y = hub->Pos.y + 4 * scale; y < hub->Pos.y + 200 * scale && !opened;
           y += 6 * scale) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(hub->Pos.x + 100 * scale, y);
        frame();
        io.AddMouseButtonEvent(0, true);
        frame();
        io.AddMouseButtonEvent(0, false);
        frame();
        opened = shell->cardLevel().has_value();
      }
      INFO("hub " << hub->Pos.x << "," << hub->Pos.y << " " << hub->Size.x << "x"
                  << hub->Size.y << " screen " << static_cast<int>(shell->screen()));
      CHECK(opened);
      settle();
      CHECK(shell->screen() == app::Screen::Welcome);
      bool card = false;
      for (const ImGuiWindow* w : GImGui->Windows)
        if (w->Active && std::strstr(w->Name, "##cardbody") != nullptr) {
          card = true;
          CHECK(w->Pos.y + w->Size.y <= 1080.5f);
        }
      CHECK(card);
      // Looking at a card leaves the library's selection alone (M31.3 review 5).
      (*ui)->pickVariant("torus");
      shell->showCard(0);
      settle();
      CHECK((*ui)->pickedVariant() == "torus");
      CHECK(gpu().ctx.takeValidationMessages().empty());
    }
  }
}

TEST_CASE(
    "the time lesson, the first game, a row's last lesson and the first-run offer "
    "(M31.6)",
    "[render][gpu][tutorial]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  SDL_Window* window = SDL_CreateWindow("tutor6", 1920, 1080, SDL_WINDOW_HIDDEN);
  REQUIRE(window != nullptr);
  struct WindowGuard {
    SDL_Window* window;
    ~WindowGuard() { SDL_DestroyWindow(window); }
  } guard{window};
  const auto overlaps = [](const ImGuiWindow* a, const ImGuiWindow* b) {
    return a->Pos.x < b->Pos.x + b->Size.x && b->Pos.x < a->Pos.x + a->Size.x &&
           a->Pos.y < b->Pos.y + b->Size.y && b->Pos.y < a->Pos.y + a->Size.y;
  };
  for (const auto& theme : {view::Theme::console(), view::Theme::manifold()}) {
    for (const float scale : {1.0f, 3.0f}) {
      CAPTURE(scale, theme.liveControls);
      const auto path = std::filesystem::path(CB_BINARY_DIR) / "tutor6-ui.conf";
      std::filesystem::remove(path);
      auto shell = app::Shell::create({"standard"}, path);
      shell->settings().vsync = false;
      shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
        return test::loadVariant(name);
      });
      shell->tutorial().setLevels(
          io::loadTutorialLevels(test::repoRoot() / "assets/tutorial/levels"));
      REQUIRE(shell->tutorial().levels().size() == 12);
      auto ui = Ui::create(gpu().ctx, window, theme);
      REQUIRE(ui.has_value());
      REQUIRE((*ui)->setScale(scale).has_value());
      UiRequest lastRequest;
      const auto frame = [&](float dt = 0.1f) {
        (*ui)->tick(dt);
        (*ui)->newFrame();
        lastRequest = (*ui)->build(*shell, 60);
        (*ui)->endFrame();
      };
      const auto settle = [&] {
        for (int i = 0; i < 12; ++i) frame(1.0f);
      };
      const auto checkCoach = [&] {
        const auto* coach = ImGui::FindWindowByName("##tutor");
        REQUIRE(coach != nullptr);
        CHECK(coach->Active);
        CHECK(coach->Pos.x >= 0);
        CHECK(coach->Pos.y >= 0);
        CHECK(coach->Pos.x + coach->Size.x <= 1920.5f);
        CHECK(coach->Pos.y + coach->Size.y <= 1080.5f);
        {
          // The board is framed on the screen's centre (M31.6 round 2): the stage must
          // keep a centred area, or a tall coach on top (a finished game's card at 3x)
          // leaves no board at all.
          const float* st = lastRequest.stageRect;
          const float halfW = std::min(960.0f - st[0], st[0] + st[2] - 960.0f);
          const float halfH = std::min(540.0f - st[1], st[1] + st[3] - 540.0f);
          INFO("stage " << st[0] << "," << st[1] << " " << st[2] << "x" << st[3]);
          CHECK(halfW >= 1920.0f * 0.12f);
          CHECK(halfH >= 1080.0f * 0.17f);
        }
        const auto* dockWin = ImGui::FindWindowByName("##controls");
        REQUIRE(dockWin != nullptr);
        CHECK(coach->Pos.y + coach->Size.y <= dockWin->Pos.y + 0.5f);
        for (const ImGuiWindow* c : coach->DC.ChildWindows)
          if (std::strstr(c->Name, "##tutortext") != nullptr)
            CHECK(c->ScrollMax.y <= 0.5f);
        for (const char* other : {"##status", "##controls", "##variant"}) {
          const auto* w = ImGui::FindWindowByName(other);
          REQUIRE(w != nullptr);
          CHECK_FALSE(overlaps(coach, w));
        }
      };
      // Lesson 11 on the five-dimensional board, lab-less: the coach and its hint ladder.
      REQUIRE(shell->startLevel(10).has_value());
      settle();
      checkCoach();
      for (int rung = 1; rung <= 3; ++rung) {
        shell->tutorial().requestHint(*shell->session());
        settle();
        checkCoach();
      }
      // Lesson 12 at ply 2 (the player moved, the computer answered), HINT asks the
      // search.
      REQUIRE(shell->startLevel(11).has_value());
      {
        app::Session& s = *shell->session();
        app::Action a;
        a.kind = app::ActionKind::ClickCell;
        a.cell = *parseCell(s.variant().dims, "e2");
        REQUIRE(s.apply(a).has_value());
        a.cell = *parseCell(s.variant().dims, "e4");
        REQUIRE(s.apply(a).has_value());
        while (s.advanceAnimation(1.0f)) {
        }
        s.finishEngineMove();
        while (s.advanceAnimation(1.0f)) {
        }
        shell->advanceTutorial(0.016f);
        REQUIRE(s.game().plyCount() == 2);
      }
      settle();
      checkCoach();
      // The hint is asked and polled the way the frame loop does it (a Debug build
      // searches shallower), so the coach is checked in its lit, answered state too.
      shell->session()->setHintLevel(1);
      shell->tutorial().requestHint(*shell->session());
      frame();
      checkCoach();  // still searching: "Looking for a good move..."
      for (int i = 0; i < 4000 && shell->tutorial().rung() < 3; ++i) {
        shell->advanceTutorial(0.016f);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
      REQUIRE(shell->tutorial().rung() == 3);
      REQUIRE(shell->session()->tutorFocus().has_value());
      CHECK(shell->session()->tutorFocus()->advisory);
      settle();
      checkCoach();
      // The game's end builds the ordinary result panel (the lesson is Complete, the game
      // is not a puzzle): fool's mate by clicks, both sides, the computer off.
      REQUIRE(shell->startLevel(11).has_value());
      shell->settings().vsComputer = false;
      shell->applySettings();
      int click = 0;
      for (const char* mv : {"f2", "f3", "e7", "e5", "g2", "g4", "d8", "h4"}) {
        app::Session& s = *shell->session();
        app::Action a;
        a.kind = app::ActionKind::ClickCell;
        a.cell = *parseCell(s.variant().dims, mv);
        REQUIRE(s.apply(a).has_value());
        if (++click % 2 == 0) {  // a move was made: let it land
          while (s.advanceAnimation(1.0f)) {
          }
        }
      }
      shell->advanceTutorial(0.016f);
      REQUIRE(shell->session()->game().result() != GameResult::InProgress);
      CHECK(shell->tutorial().phase() == app::TutorPhase::Complete);
      CHECK_FALSE(shell->tutorialSuppressesResult());
      (*ui)->setResultAge(1000.0f);
      (void)shell->session()->showResult();
      for (int i = 0; i < 40; ++i) frame(0.5f);
      {
        const auto* result = ImGui::FindWindowByName("##result");
        REQUIRE(result != nullptr);
        CHECK(result->Active);
      }
      checkCoach();
      CHECK(gpu().ctx.takeValidationMessages().empty());
      // The row's last lesson: PLAY A GAME in place of NEXT; the same coach, still whole.
      REQUIRE(shell->startRow("standard").has_value());
      REQUIRE(shell->tutorial().doc()->id == "pick-up");
      shell->nextLevel();
      REQUIRE(shell->tutorial().doc()->id == "mate");
      REQUIRE(shell->rowEndsHere());
      {
        app::Session& s = *shell->session();
        app::Action a;
        a.kind = app::ActionKind::ClickCell;
        a.cell = *parseCell(s.variant().dims, "a1");
        REQUIRE(s.apply(a).has_value());
        a.cell = *parseCell(s.variant().dims, "a8");
        REQUIRE(s.apply(a).has_value());
        while (s.advanceAnimation(1.0f)) {
        }
        shell->advanceTutorial(0.016f);
      }
      REQUIRE(shell->tutorial().phase() == app::TutorPhase::Solved);
      settle();
      checkCoach();
      CHECK_FALSE((*ui)->controlRect("NEXT", "##tutor").has_value());
      CHECK((*ui)->controlRect("REPLAY", "##tutor").has_value());
      CHECK(gpu().ctx.takeValidationMessages().empty());
      // A curated row on a torus names its second pawn row on the last card too.
      shell->leaveTutorial();
      REQUIRE(shell->startRow("torus").has_value());
      shell->nextLevel();
      REQUIRE(shell->rowEndsHere());
      settle();
      checkCoach();
      shell->leaveTutorial();
      // The main menu: a first-run player gets the caption (a taller pane) and the focus.
      shell->go(app::Screen::MainMenu);
      shell->settings().tutorialDone.clear();  // the lessons above solved some
      REQUIRE(shell->offersTutorial());
      settle();
      const auto* menu = ImGui::FindWindowByName("##mainmenu");
      REQUIRE(menu != nullptr);
      float offered = 0;
      for (const ImGuiWindow* w : GImGui->Windows)
        if (w->Active && std::strstr(w->Name, "##mainmenu") != nullptr)
          offered = std::max(offered, w->ContentSize.y);
      CHECK(offered > 0);
      {
        // The Tutorial row has the keyboard focus (the first-run offer, never a
        // takeover).
        const ImGuiID tutorialRow = ImGui::GetCurrentContext()->NavId;
        ImGuiWindow* navWindow = ImGui::GetCurrentContext()->NavWindow;
        INFO("nav window " << (navWindow != nullptr ? navWindow->Name : "none"));
        REQUIRE(navWindow != nullptr);
        CHECK(std::strstr(navWindow->Name, "mainmenu") != nullptr);
        CHECK(tutorialRow != 0);
        CHECK(tutorialRow == navWindow->GetID("##Tutorial"));
      }
      shell->dismissWelcome();
      REQUIRE_FALSE(shell->offersTutorial());
      shell->go(app::Screen::MainMenu);
      settle();
      float plain = 0;
      for (const ImGuiWindow* w : GImGui->Windows)
        if (w->Active && std::strstr(w->Name, "##mainmenu") != nullptr)
          plain = std::max(plain, w->ContentSize.y);
      INFO("offered " << offered << " plain " << plain);
      CHECK(offered > plain + 4.0f);
      // One lesson done also takes the offer away.
      shell->settings().seenWelcome = false;
      shell->settings().tutorialDone = "pick-up";
      CHECK_FALSE(shell->offersTutorial());
      CHECK(gpu().ctx.takeValidationMessages().empty());
    }
  }
}

TEST_CASE(
    "every lesson's coach, the hub and every card read at 0.6x, 1x and 3x (M31.7)",
    "[render][gpu][tutorial][acceptance]") {
  if (!gpu().available) SKIP("no Vulkan device: " + gpu().reason);
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  REQUIRE(SDL_Init(SDL_INIT_VIDEO));
  struct SdlGuard {
    ~SdlGuard() { SDL_Quit(); }
  } sdl;
  const auto overlaps = [](const ImGuiWindow* a, const ImGuiWindow* b) {
    return a->Pos.x < b->Pos.x + b->Size.x && b->Pos.x < a->Pos.x + a->Size.x &&
           a->Pos.y < b->Pos.y + b->Size.y && b->Pos.y < a->Pos.y + a->Size.y;
  };
  struct Setup {
    int width, height;
    float scale;
  };
  // Section 4.6: 1920x1080 at 1x and 3x, 1280x720 at 1x; the hub and the cards also at
  // 0.6x; and a 960x540 3x smoke frame that must not crash.
  for (const Setup& setup : {Setup{1920, 1080, 1.0f}, Setup{1920, 1080, 3.0f},
                             Setup{1280, 720, 1.0f}, Setup{1920, 1080, 0.6f},
                             Setup{960, 540, 3.0f}}) {
    SDL_Window* window =
        SDL_CreateWindow("acceptance", setup.width, setup.height, SDL_WINDOW_HIDDEN);
    REQUIRE(window != nullptr);
    struct WindowGuard {
      SDL_Window* window;
      ~WindowGuard() { SDL_DestroyWindow(window); }
    } guard{window};
    const bool smoke = setup.width == 960;
    const bool coaches = setup.scale >= 1.0f && !smoke;
    const float W = static_cast<float>(setup.width), H = static_cast<float>(setup.height);
    for (const auto& theme : {view::Theme::console(), view::Theme::manifold()}) {
      CAPTURE(setup.width, setup.scale, theme.liveControls);
      const auto path = std::filesystem::path(CB_BINARY_DIR) / "acceptance-ui.conf";
      std::filesystem::remove(path);
      auto shell = app::Shell::create({"standard"}, path);
      shell->settings().vsync = false;
      shell->setVariantLoader([](const std::string& name) -> Result<VariantSpec> {
        return test::loadVariant(name);
      });
      shell->tutorial().setLevels(
          io::loadTutorialLevels(test::repoRoot() / "assets/tutorial/levels"));
      REQUIRE(shell->tutorial().levels().size() == 12);
      auto ui = Ui::create(gpu().ctx, window, theme);
      REQUIRE(ui.has_value());
      REQUIRE((*ui)->setScale(setup.scale).has_value());
      const auto frame = [&](float dt = 0.1f) {
        (*ui)->tick(dt);
        (*ui)->newFrame();
        (void)(*ui)->build(*shell, 60);
        (*ui)->endFrame();
      };
      const auto settle = [&] {
        for (int i = 0; i < 12; ++i) frame(1.0f);
      };
      const auto checkCoach = [&](const std::string& what) {
        INFO(what);
        const auto* coach = ImGui::FindWindowByName("##tutor");
        REQUIRE(coach != nullptr);
        CHECK(coach->Active);
        CHECK(coach->Pos.x >= 0);
        CHECK(coach->Pos.y >= 0);
        CHECK(coach->Pos.x + coach->Size.x <= W + 0.5f);
        CHECK(coach->Pos.y + coach->Size.y <= H + 0.5f);
        for (const char* other : {"##status", "##controls", "##variant"}) {
          const auto* w = ImGui::FindWindowByName(other);
          REQUIRE(w != nullptr);
          CHECK_FALSE(overlaps(coach, w));
        }
        for (const char* other : {"##recent", "##captured"}) {
          const auto* w = ImGui::FindWindowByName(other);
          if (w != nullptr && w->Active) CHECK_FALSE(overlaps(coach, w));
        }
        CHECK((*ui)->coachBodyLines() >= 1);
        CHECK((*ui)->coachBodyLines() <= 5);
        for (const ImGuiWindow* c : coach->DC.ChildWindows)
          if (std::strstr(c->Name, "##tutortext") != nullptr)
            CHECK(c->ScrollMax.y <= 0.5f);
      };
      // The press that satisfies a step, the way the dock's button writes its state.
      const auto press = [&](const io::TutorialStep& step) {
        if (step.control == "ADJ") shell->settings().showAdjacent = true;
        if (step.control == "SHAPE") shell->settings().geometryView = true;
        if (step.control == "CAMERA") shell->settings().cameraMode = "route";
        if (step.control == "AXES" || step.control == "INITIAL") {
          app::Action a;
          a.kind = app::ActionKind::SetScreenAxes;
          const DimSpec& d = shell->session()->variant().dims;
          a.text = step.control == "INITIAL" ? std::string("initial")
                                             : d.name(0) + "," + d.name(1);
          a.gridVertical = false;
          REQUIRE(shell->session()->apply(a).has_value());
        }
        shell->advanceTutorial(0.016f);
      };
      if (coaches || smoke) {
        for (std::size_t i = 0; i < shell->tutorial().levels().size(); ++i) {
          CAPTURE(i);
          REQUIRE(shell->startLevel(i).has_value());
          settle();
          for (;;) {
            const auto* step = shell->tutorial().currentStep();
            REQUIRE(step != nullptr);
            if (!smoke)
              checkCoach("lesson " + std::to_string(i + 1) + " step " +
                         std::to_string(shell->tutorial().step()));
            if (step->goal != io::TutorGoal::Press) break;
            const io::TutorialStep pressed = *step;
            press(pressed);
            settle();
          }
          // The longest the coach gets: every rung of the hint ladder, then solved.
          for (int rung = 1; rung <= 3 && !smoke; ++rung) {
            shell->tutorial().requestHint(*shell->session());
            settle();
            checkCoach("lesson " + std::to_string(i + 1) + " rung " + std::to_string(rung));
          }
          CHECK(gpu().ctx.takeValidationMessages().empty());
        }
      }
      // The hub and every card: scrolling, never clipped.
      shell->leaveTutorial();
      shell->settings().tutorialDone = "pick-up,mate";
      shell->settings().tutorialLast = "mate";
      REQUIRE(shell->screen() == app::Screen::Welcome);
      settle();
      const auto paneInside = [&](const char* name) {
        const ImGuiWindow* body = nullptr;
        for (const ImGuiWindow* w : GImGui->Windows)
          if (w->Active && std::strstr(w->Name, name) != nullptr) body = w;
        REQUIRE(body != nullptr);
        CHECK(body->Pos.x >= -0.5f);
        CHECK(body->Pos.y >= -0.5f);
        CHECK(body->Pos.x + body->Size.x <= W + 0.5f);
        CHECK(body->Pos.y + body->Size.y <= H + 0.5f);
      };
      paneInside("##welcomebody");
      for (std::size_t i = 0; i < shell->tutorial().levels().size(); ++i) {
        CAPTURE(i);
        shell->showCard(i);
        settle();
        paneInside("##cardbody");
        CHECK(gpu().ctx.takeValidationMessages().empty());
      }
      CHECK(gpu().ctx.takeValidationMessages().empty());
    }
  }
}

#endif  // CB_HAVE_IMGUI

#endif  // CB_HAVE_VULKAN
