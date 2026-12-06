// SPDX-License-Identifier: GPL-3.0-or-later
#include <catch2/catch_test_macros.hpp>

#ifdef CB_HAVE_IMGUI
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

#include <imgui.h>

#include "render/ui_widgets.hpp"
#include "view/adjacent.hpp"

using namespace cb;

namespace {
struct WidgetFrame {
  ImGuiContext* context{ImGui::CreateContext()};
  explicit WidgetFrame(float scale) {
    auto& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(640, 360);
    io.IniFilename = nullptr;
    io.FontGlobalScale = scale;
    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    ImGui::NewFrame();
  }
  ~WidgetFrame() {
    ImGui::EndFrame();
    ImGui::DestroyContext(context);
  }
};

bool covers(const ImDrawList& dl, ImVec2 p) {
  const auto cross = [](ImVec2 a, ImVec2 b, ImVec2 c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
  };
  for (int i = 0; i + 2 < dl.IdxBuffer.Size; i += 3) {
    const auto& a = dl.VtxBuffer[dl.IdxBuffer[i]];
    const auto& b = dl.VtxBuffer[dl.IdxBuffer[i + 1]];
    const auto& c = dl.VtxBuffer[dl.IdxBuffer[i + 2]];
    if (((a.col | b.col | c.col) & IM_COL32_A_MASK) == 0) continue;
    if (cross(a.pos, b.pos, c.pos) == 0.0f) continue;
    const float x = cross(a.pos, b.pos, p);
    const float y = cross(b.pos, c.pos, p);
    const float z = cross(c.pos, a.pos, p);
    if ((x >= 0.0f && y >= 0.0f && z >= 0.0f) || (x <= 0.0f && y <= 0.0f && z <= 0.0f))
      return true;
  }
  return false;
}
}  // namespace

TEST_CASE("manifold panels leave their centres transparent", "[render]") {
  for (const bool manifold : {false, true}) {
    for (const float scale : {1.0f, 3.0f}) {
      const auto theme = manifold ? view::Theme::manifold() : view::Theme::console();
      WidgetFrame frame(scale);
      render::widgets::beginPlate("panel", theme, ImVec2(300, 200));
      const auto min = ImGui::GetWindowPos();
      const auto size = ImGui::GetWindowSize();
      const auto& dl = *ImGui::GetWindowDrawList();
      REQUIRE(dl.VtxBuffer.Size > 0);
      const bool filled =
          covers(dl, ImVec2(min.x + size.x * 0.5f, min.y + size.y * 0.5f));
      render::widgets::endPlate();
      CHECK(filled == !manifold);
    }
  }
}
TEST_CASE("neural panes have no hardware corner brackets (M25.1)",
          "[render][implant][neural]") {
  WidgetFrame frame(1);
  auto* dl = ImGui::GetBackgroundDrawList();
  const int before = dl->VtxBuffer.Size;
  render::widgets::panelCorners(dl, {20, 20}, {300, 200},
                                view::implantTheme(view::Theme::manifold()), 1);
  CHECK(dl->VtxBuffer.Size == before);
  render::widgets::panelCorners(dl, {20, 20}, {300, 200}, view::Theme::manifold(), 1);
  CHECK(dl->VtxBuffer.Size > before);
}

TEST_CASE("the neural dock dims the vision behind it, the plate looks do not (M29)",
          "[render][implant][neural][icons]") {
  // The implant draws no panel, so over a busy board (the tiled view) its controls were
  // lost. A soft dim behind the dock, feathered inward so it has no edge, keeps them
  // legible; the console and manifold looks have the HUD panel and get nothing here.
  WidgetFrame frame(1);
  auto* dl = ImGui::GetBackgroundDrawList();
  const auto implant = view::implantTheme(view::Theme::manifold());
  const int before = dl->VtxBuffer.Size;
  render::widgets::implantScrim(dl, {100, 100}, {500, 180}, implant, 1, 1);
  REQUIRE(dl->VtxBuffer.Size > before);
  CHECK(covers(*dl, {300, 140}));
  CHECK(covers(*dl, {300, 101}));       // the feather starts at the edge itself
  CHECK_FALSE(covers(*dl, {98, 140}));  // and nothing spills outside the dock
  // Dark, the implant's own background, never the accent: every vertex is soot.
  for (int i = before; i < dl->VtxBuffer.Size; ++i) {
    const ImU32 c = dl->VtxBuffer[i].col;
    CHECK(((c >> IM_COL32_R_SHIFT) & 255) ==
          static_cast<ImU32>(implant.soot.r * 255 + .5f));
    CHECK(((c >> IM_COL32_G_SHIFT) & 255) ==
          static_cast<ImU32>(implant.soot.g * 255 + .5f));
    CHECK(((c >> IM_COL32_B_SHIFT) & 255) ==
          static_cast<ImU32>(implant.soot.b * 255 + .5f));
    CHECK(((c >> IM_COL32_A_SHIFT) & 255) < 255);
  }
  // Level 0 (the HUD not yet drawn) and the plate themes add nothing.
  const int after = dl->VtxBuffer.Size;
  render::widgets::implantScrim(dl, {100, 100}, {500, 180}, implant, 1, 0);
  render::widgets::implantScrim(dl, {100, 100}, {500, 180}, view::Theme::manifold(), 1,
                                1);
  render::widgets::implantScrim(dl, {100, 100}, {500, 180}, view::Theme::console(), 1, 1);
  CHECK(dl->VtxBuffer.Size == after);
}

TEST_CASE("neural headings carry text without hardware rules (M25.1)",
          "[render][implant][neural]") {
  WidgetFrame frame(1);
  ImGui::Begin("neural-headings");
  const auto theme = view::implantTheme(view::Theme::manifold());
  auto* dl = ImGui::GetWindowDrawList();
  const int before = dl->VtxBuffer.Size;
  render::widgets::eyebrow("", theme, nullptr, 1);
  render::widgets::sectionHead("", theme, nullptr, 1);
  render::widgets::heading("", theme, nullptr);
  CHECK(dl->VtxBuffer.Size == before);
  ImGui::End();
}

namespace {
struct ControlVertex {
  float x, y, u, v;
  ImU32 colour;
  friend bool operator==(const ControlVertex&, const ControlVertex&) = default;
};
struct ControlSample {
  std::array<float, 4> rect{};
  std::vector<ControlVertex> vertices;
  std::vector<std::array<float, 4>> glyphs;
  std::vector<std::array<float, 4>> clips;
  bool pressed{false}, focused{false}, held{false};
};
struct ControlHarness {
  ImGuiContext* previous{ImGui::GetCurrentContext()};
  ImGuiContext* context{ImGui::CreateContext()};
  float scale;
  int kind;
  float available{1200};
  float requested{240};
  std::string caption{"Play"};
  std::string value{"Standard"};
  bool pane{false};
  bool autoResize{false};
  float paneScale{1};
  ControlHarness(float s, int k) : scale(s), kind(k) {
    ImGui::SetCurrentContext(context);
    auto& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1920, 1080);
    io.IniFilename = nullptr;
    io.FontGlobalScale = s;
    ImFontConfig font;
    font.SizePixels = 15;
    io.Fonts->AddFontDefault(&font);
    unsigned char* pixels = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    io.AddMousePosEvent(-100, -100);
    (void)read(view::Theme::manifold(), 0);
    (void)read(view::Theme::manifold(), 0);
  }
  ~ControlHarness() {
    ImGui::DestroyContext(context);
    ImGui::SetCurrentContext(previous);
  }
  ControlSample read(const view::Theme& theme, std::optional<double> time = {},
                     bool enabled = true, bool clipped = false) {
    ImGui::SetCurrentContext(context);
    std::optional<render::widgets::ScopedVisualTime> clock;
    if (time) clock.emplace(*time);
    ImGui::NewFrame();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(autoResize ? ImVec2(0, 0)
                                        : ImVec2(40 + available * scale, 1080));
    if (pane)
      render::widgets::beginPane("transition-controls", ImVec2(0, 0),
                                 ImVec2(40 + available * scale, 1080), paneScale, 1, 0,
                                 false);
    else
      ImGui::Begin(autoResize ? "auto-controls" : "controls", nullptr,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground |
                       (autoResize ? ImGuiWindowFlags_AlwaysAutoResize : 0));
    ImGui::SetCursorScreenPos(ImVec2(40, 40));
    ImGui::PushItemWidth(available * scale);
    auto* dl = ImGui::GetWindowDrawList();
    // Keep stroke UVs distinct from glyph UVs for text-position measurements.
    dl->Flags &= ~ImDrawListFlags_AntiAliasedLinesUseTex;
    if (clipped)
      dl->PushClipRect(ImVec2(44, 42), ImVec2(40 + 220 * scale, 40 + 35 * scale), true);
    const int start = dl->VtxBuffer.Size;
    if (!enabled) ImGui::BeginDisabled();
    bool pressed = false;
    if (kind == 0)
      pressed = render::widgets::menuEntry(caption.c_str(), 1, theme, nullptr,
                                           requested * scale, enabled, scale);
    if (kind == 1)
      pressed = render::widgets::button(caption.c_str(), theme, requested * scale, false,
                                        false, enabled);
    if (kind == 2)
      pressed = render::widgets::cycleButton(caption.c_str(), value, theme, scale,
                                             requested * scale);
    ControlSample out;
    out.pressed = pressed;
    out.focused = ImGui::IsItemFocused();
    out.held = ImGui::IsItemActive();
    const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    out.rect = {min.x, min.y, max.x, max.y};
    if (!enabled) ImGui::EndDisabled();
    if (clipped) dl->PopClipRect();
    ImGui::PopItemWidth();
    if (pane)
      render::widgets::endPane();
    else
      ImGui::End();
    const auto white = ImGui::GetFontTexUvWhitePixel();
    for (int i = start; i < dl->VtxBuffer.Size; ++i) {
      const auto& v = dl->VtxBuffer[i];
      out.vertices.push_back({v.pos.x, v.pos.y, v.uv.x, v.uv.y, v.col});
      if (v.uv.x != white.x || v.uv.y != white.y)
        out.glyphs.push_back({v.pos.x, v.pos.y, v.uv.x, v.uv.y});
    }
    for (const auto& cmd : dl->CmdBuffer)
      if (cmd.ElemCount > 0)
        out.clips.push_back(
            {cmd.ClipRect.x, cmd.ClipRect.y, cmd.ClipRect.z, cmd.ClipRect.w});
    ImGui::PopStyleVar();
    ImGui::EndFrame();
    return out;
  }
  void mouse(bool down, bool inside = true) {
    ImGui::SetCurrentContext(context);
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(inside ? 80.0f : -100.0f, inside ? 60.0f : -100.0f);
    io.AddMouseButtonEvent(0, down);
  }
};
bool sameDrawing(const ControlSample& a, const ControlSample& b) {
  return a.vertices == b.vertices;
}
bool sameVertices(const std::vector<ControlVertex>& a,
                  const std::vector<ControlVertex>& b) {
  return a == b;
}
}  // namespace

TEST_CASE("manifold menu plates have finite hit targets and measured wrapped captions",
          "[render][control-layout]") {
  for (float scale : {1.0f, 3.0f}) {
    for (float width : {600.0f, 260.0f, 110.0f}) {
      CAPTURE(scale, width);
      ControlHarness h(scale, 0);
      h.available = width;
      h.requested = width;
      h.caption = "Show me all the boards";
      const auto theme = view::Theme::manifold();
      const auto a = h.read(theme, 0.3);
      const float expected =
          std::min(320.0f, width - (width >= 200 ? 24 : std::min(8.0f, width * 0.04f))) *
          scale;
      CHECK(std::abs(a.rect[2] - a.rect[0] - expected) < 0.001f);
      CHECK(a.rect[3] - a.rect[1] >= 42 * scale);
      REQUIRE_FALSE(a.glyphs.empty());
      for (const auto& v : a.glyphs) {
        CHECK(v[0] >= a.rect[0]);
        CHECK(v[0] <= a.rect[2]);
        CHECK(v[1] >= a.rect[1]);
        CHECK(v[1] <= a.rect[3]);
      }
      auto& io = ImGui::GetIO();
      io.AddMousePosEvent(a.rect[2] + 8 * scale, (a.rect[1] + a.rect[3]) * 0.5f);
      io.AddMouseButtonEvent(0, true);
      CHECK_FALSE(h.read(theme, 0.3).pressed);
      io.AddMouseButtonEvent(0, false);
      CHECK_FALSE(h.read(theme, 0.3).pressed);
      CHECK(h.read(theme, 0.3).rect == a.rect);
      if (width == 110) CHECK(a.rect[3] - a.rect[1] > 42 * scale);
      const auto disabled = h.read(theme, 0.3, false);
      CHECK(disabled.rect[2] == a.rect[2]);
      CHECK(disabled.rect[3] >= a.rect[3]);
    }
  }
}

TEST_CASE("manifold values and automatic actions measure visible text",
          "[render][control-layout]") {
  for (float scale : {1.0f, 3.0f}) {
    ControlHarness h(scale, 2);
    h.caption = "Mode";
    h.value = "A deliberately long setting value";
    h.available = 150;
    h.requested = 150;
    const auto a = h.read(view::Theme::manifold(), 0.3);
    CHECK(a.rect[3] - a.rect[1] > 42 * scale);
    for (const auto& v : a.glyphs) CHECK(v[0] <= a.rect[2]);
    h.available = 600;
    h.requested = 0;
    const auto automatic = h.read(view::Theme::manifold(), 0.3);
    CHECK(automatic.rect[2] - automatic.rect[0] > 200 * scale);
    CHECK(automatic.rect[2] - automatic.rect[0] <= 600 * scale);
  }
}

TEST_CASE("auto-fit HUD controls retain their explicit width from the first frame",
          "[render][control-layout]") {
  ControlHarness h(1, 1);
  h.autoResize = true;
  h.requested = 78;
  h.caption = "UNDO";
  const auto first = h.read(view::Theme::manifold(), 0.3);
  CHECK(first.rect[2] - first.rect[0] == 78);
  for (int i = 0; i < 4; ++i) {
    const auto next = h.read(view::Theme::manifold(), 0.3);
    CHECK(next.rect[2] - next.rect[0] == 78);
    CHECK(next.rect[3] - next.rect[1] == first.rect[3] - first.rect[1]);
  }
}

TEST_CASE("manifold footer pairs compact then stack without losing either action",
          "[render][control-layout]") {
  for (float scale : {1.0f, 3.0f}) {
    for (float available : {700.0f, 300.0f, 150.0f}) {
      CAPTURE(scale, available);
      WidgetFrame frame(scale);
      ImGui::SetNextWindowSize(ImVec2(available * scale + 32, 1000));
      ImGui::Begin("pair");
      const auto pair = render::widgets::actionPairLayout(
          "BACK", "RESET TO DEFAULTS", view::Theme::manifold(), 120 * scale, 200 * scale,
          nullptr, available * scale);
      CHECK(pair.first.x > 0);
      CHECK(pair.second.x > 0);
      CHECK(pair.first.x <= available * scale);
      CHECK(pair.second.x <= available * scale);
      if (available == 150) REQUIRE(pair.stacked);
      render::widgets::button("BACK", view::Theme::manifold(), pair.first.x);
      const auto firstMin = ImGui::GetItemRectMin(), firstMax = ImGui::GetItemRectMax();
      if (!pair.stacked) ImGui::SameLine();
      render::widgets::button("RESET TO DEFAULTS", view::Theme::manifold(),
                              pair.second.x);
      const auto secondMin = ImGui::GetItemRectMin(), secondMax = ImGui::GetItemRectMax();
      CHECK(std::abs(firstMax.y - firstMin.y - pair.first.y) < 0.001f);
      CHECK(std::abs(secondMax.y - secondMin.y - pair.second.y) < 0.001f);
      CHECK(std::abs(secondMax.y - firstMin.y - pair.height) < 0.01f);
      if (pair.stacked)
        CHECK(secondMin.y >= firstMax.y);
      else
        CHECK(secondMin.x >= firstMax.x);
      ImGui::End();
    }
  }
}

TEST_CASE("menu transition scales control and glitch clips with their vertices",
          "[render][live-controls]") {
  ControlHarness h(1, 0);
  h.available = 1880;
  h.pane = true;
  h.mouse(false);
  const auto theme = view::Theme::manifold();
  (void)h.read(theme, 0.3);
  (void)h.read(theme, 0.3);
  const auto base = h.read(theme, 0.3);
  for (float k : {0.8f, 1.1f}) {
    h.paneScale = k;
    const auto sample = h.read(theme, 0.3);
    CHECK(sample.rect == base.rect);
    REQUIRE(sample.clips.size() == base.clips.size());
    REQUIRE(sample.glyphs.size() == base.glyphs.size());
    for (std::size_t i = 0; i < base.clips.size(); ++i) {
      const auto& a = base.clips[i];
      if (a == std::array<float, 4>{0, 0, 1920, 1080}) continue;
      const std::array<float, 4> want{std::clamp(960 + (a[0] - 960) * k, 0.0f, 1920.0f),
                                      std::clamp(540 + (a[1] - 540) * k, 0.0f, 1080.0f),
                                      std::clamp(960 + (a[2] - 960) * k, 0.0f, 1920.0f),
                                      std::clamp(540 + (a[3] - 540) * k, 0.0f, 1080.0f)};
      for (std::size_t j = 0; j < 4; ++j)
        CHECK(std::abs(sample.clips[i][j] - want[j]) < 0.01f);
    }
    for (std::size_t i = 0; i < base.glyphs.size(); ++i) {
      CHECK(std::abs(sample.glyphs[i][0] - (960 + (base.glyphs[i][0] - 960) * k)) <
            0.01f);
      CHECK(std::abs(sample.glyphs[i][1] - (540 + (base.glyphs[i][1] - 540) * k)) <
            0.01f);
    }
  }
}

TEST_CASE("hover glitches use explicit time behind intact text and fixed hit rectangles",
          "[render][live-controls]") {
  for (float scale : {1.0f, 3.0f}) {
    for (int kind : {0, 1, 2}) {
      CAPTURE(scale, kind);
      ControlHarness h(scale, kind);
      const auto theme = view::Theme::manifold();
      const auto a = h.read(theme, 0.3), b = h.read(theme, 2.3),
                 again = h.read(theme, 0.3);
      CHECK(sameDrawing(a, b));
      CHECK(sameDrawing(a, again));
      CHECK(a.rect == b.rect);
      CHECK(bool(a.glyphs == b.glyphs));
      h.mouse(false);
      const auto hover = h.read(theme, 0.3);
      CHECK(hover.rect == a.rect);
      REQUIRE(hover.glyphs.size() > a.glyphs.size());
      CHECK(std::equal(a.glyphs.rbegin(), a.glyphs.rend(), hover.glyphs.rbegin()));
      std::vector<ControlSample> phases;
      for (double t : {0.3, 0.425, 0.55, 0.675}) {
        phases.push_back(h.read(theme, t));
        REQUIRE(phases.back().glyphs.size() >= a.glyphs.size());
        CHECK(std::equal(a.glyphs.rbegin(), a.glyphs.rend(),
                         phases.back().glyphs.rbegin()));
        CHECK(phases.back().rect == a.rect);
      }
      CHECK(std::any_of(phases.begin() + 1, phases.end(), [&](const auto& sample) {
        return !sameDrawing(phases.front(), sample);
      }));
      CHECK(sameDrawing(hover, h.read(theme, 0.3)));
      CHECK_FALSE(sameDrawing(a, hover));
      h.mouse(false, false);
      (void)h.read(theme, 0.3);
      const auto console = view::Theme::console();
      CHECK(sameDrawing(h.read(console, 0.3), h.read(console, 2.3)));
      CHECK(sameDrawing(h.read(theme, 0.3), a));  // immediate live theme round trip
      const auto clip = h.read(theme, 0.3, true, true);
      CHECK(std::any_of(clip.clips.begin(), clip.clips.end(), [&](const auto& c) {
        return c[0] >= 44 && c[1] >= 42 && c[2] <= 40 + 220 * scale &&
               c[3] <= 40 + 35 * scale;
      }));
    }
  }
}

TEST_CASE("live controls retain one activation and a visible stationary keyboard focus",
          "[render][live-controls]") {
  for (float scale : {1.0f, 3.0f}) {
    for (int kind : {0, 1, 2}) {
      CAPTURE(scale, kind);
      ControlHarness h(scale, kind);
      const auto theme = view::Theme::manifold();
      const auto idle = h.read(theme, 0.3);
      h.mouse(false);
      (void)h.read(theme, 0.3);
      h.mouse(true);
      const auto held = h.read(theme, 0.3);
      h.mouse(false);
      const auto release = h.read(theme, 0.3);
      CHECK(held.held);
      CHECK_FALSE(held.pressed);
      CHECK(release.pressed);
      CHECK_FALSE(h.read(theme, 0.3).pressed);
      CHECK(held.rect == idle.rect);
      REQUIRE(held.glyphs.size() >= idle.glyphs.size());
      CHECK(std::equal(idle.glyphs.rbegin(), idle.glyphs.rend(), held.glyphs.rbegin()));
      h.mouse(false, false);
      auto& io = ImGui::GetIO();
      io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
      io.AddKeyEvent(ImGuiKey_Tab, true);
      (void)h.read(theme, 0.3);
      io.AddKeyEvent(ImGuiKey_Tab, false);
      const auto focused = h.read(theme, 0.3);
      CAPTURE(io.NavVisible, io.NavActive, idle.focused);
      REQUIRE(focused.focused);
      CHECK_FALSE(sameDrawing(idle, focused));
      CHECK(focused.rect == idle.rect);
      REQUIRE(focused.glyphs.size() >= idle.glyphs.size());
      CHECK(
          std::equal(idle.glyphs.rbegin(), idle.glyphs.rend(), focused.glyphs.rbegin()));
      const auto disabled = h.read(theme, 0.3, false);
      CHECK(sameDrawing(disabled, h.read(theme, 2.3, false)));
      h.mouse(true);
      CHECK_FALSE(h.read(theme, 0.3, false).pressed);
      h.mouse(false);
      CHECK_FALSE(h.read(theme, 0.3, false).pressed);
    }
  }
}

TEST_CASE("scoped widget time restores nesting and is local to its ImGui context",
          "[render][live-controls]") {
  ControlHarness h(1, 1);
  const auto theme = view::Theme::manifold();
  h.mouse(false);
  const auto zero = h.read(theme, 0), one = h.read(theme, 1);
  CHECK_FALSE(sameDrawing(zero, one));
  CHECK(sameDrawing(zero, h.read(theme, -1)));
  CHECK(sameDrawing(zero, h.read(theme, std::numeric_limits<double>::quiet_NaN())));
  {
    render::widgets::ScopedVisualTime outer(1);
    CHECK(sameDrawing(one, h.read(theme)));
    {
      render::widgets::ScopedVisualTime inner(2);
      CHECK_FALSE(sameDrawing(one, h.read(theme)));
    }
    CHECK(sameDrawing(one, h.read(theme)));
    {
      ControlHarness other(1, 1);
      CHECK(sameDrawing(other.read(theme), other.read(theme, 0)));
    }
    CHECK(sameDrawing(one, h.read(theme)));
  }
  CHECK(sameDrawing(zero, h.read(theme)));
}
#endif

#ifdef CB_HAVE_IMGUI
TEST_CASE("tracked headers add advance without moving the layout cursor",
          "[render][hud-layout]") {
  WidgetFrame frame(1);
  ImGui::Begin("tracking");
  const auto pos = ImGui::GetCursorScreenPos();
  const float plain = ImGui::CalcTextSize("MOVES").x;
  const float tracked =
      render::widgets::trackedText(ImGui::GetWindowDrawList(), pos, "MOVES", 2);
  CHECK(std::abs(tracked - plain - 8) < .01f);
  CHECK(ImGui::GetCursorScreenPos().x == pos.x);
  CHECK(ImGui::GetCursorScreenPos().y == pos.y);
  ImGui::End();
}
#endif

#ifdef CB_HAVE_IMGUI
TEST_CASE("the compact dock button keeps its ID in a shorter row",
          "[render][hud-layout]") {
  WidgetFrame frame(1);
  ImGui::SetNextWindowSize(ImVec2(320, 200));
  ImGui::Begin("compact");
  const auto id = ImGui::GetID("UNDO");
  render::widgets::button("UNDO", view::Theme::manifold(), 100, false, false, true,
                          nullptr, true);
  CHECK(ImGui::GetItemID() == id);
  CHECK(ImGui::GetItemRectSize().y <= 27);
  ImGui::End();
}
TEST_CASE("station pane fades include custom chrome and child draw lists",
          "[render][rig]") {
  for (float alpha : {0.f, .5f, 1.f}) {
    WidgetFrame frame(1);
    render::widgets::beginPane("station-fade", ImVec2(0, 0), ImVec2(640, 360), 1, alpha,
                               20, true, true);
    auto* parent = ImGui::GetWindowDrawList();
    const int parentFirst = parent->VtxBuffer.Size;
    parent->AddRectFilled(ImVec2(30, 30), ImVec2(60, 60), IM_COL32_WHITE);
    ImGui::TextUnformatted("measured even while invisible");
    ImGui::BeginChild("child", ImVec2(100, 80));
    auto* child = ImGui::GetWindowDrawList();
    const int childFirst = child->VtxBuffer.Size;
    child->AddRectFilled(ImVec2(40, 80), ImVec2(80, 100), IM_COL32_WHITE);
    ImGui::EndChild();
    render::widgets::endPane();
    const auto expected = static_cast<ImU32>(255 * alpha + .5f);
    CHECK(((parent->VtxBuffer[parentFirst].col & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT) ==
          expected);
    CHECK(((child->VtxBuffer[childFirst].col & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT) ==
          expected);
  }
}

TEST_CASE("a flat copy token's packed ink carries I(d) in alpha once (M26.7b)",
          "[render][ui]") {
  // The token path packs `u32(projectedInk(c, a), 1.0f)`: the colour stays straight and
  // the alpha byte is I(d). A premultiplied colour or a second alpha would dim it by
  // I(d)^2.
  const view::Rgba c{0.8f, 0.6f, 0.4f, 1.0f};
  for (const float a : {0.97f, 0.5f, 0.14f, 0.07f}) {
    const ImU32 packed = render::widgets::u32(view::projectedInk(c, a), 1.0f);
    const auto byte = [&](int shift) {
      return static_cast<int>((packed >> shift) & 0xFFu);
    };
    CHECK(std::abs(byte(IM_COL32_A_SHIFT) - static_cast<int>(std::lround(a * 255.0f))) <=
          1);
    CHECK(std::abs(byte(IM_COL32_R_SHIFT) - 204) <= 1);
    CHECK(std::abs(byte(IM_COL32_G_SHIFT) - 153) <= 1);
    CHECK(std::abs(byte(IM_COL32_B_SHIFT) - 102) <= 1);
  }
}
TEST_CASE("a screen title steps down to fit its pane, never below half (M31.3 round 2)",
          "[render][widgets]") {
  CHECK(render::widgets::fitTitleSize(40, 300, 400) == 40);   // it fits: untouched
  CHECK(render::widgets::fitTitleSize(40, 800, 400) == 20);   // twice too wide: half
  CHECK(render::widgets::fitTitleSize(40, 500, 400) == 32);   // a quarter too wide
  CHECK(render::widgets::fitTitleSize(40, 4000, 400) == 20);  // never below half
  CHECK(render::widgets::fitTitleSize(40, 500, 0) == 40);  // no pane measured: untouched
}
TEST_CASE(
    "the hub caption counts the loaded lessons and sums their target seconds (M31.3 "
    "round 2)",
    "[render][widgets]") {
  using render::widgets::lessonsCaption;
  CHECK(lessonsCaption({30, 30}) == "Two short lessons, about a minute");
  CHECK(lessonsCaption({45}) == "One short lesson, about a minute");
  CHECK(lessonsCaption({60, 60, 60}) == "Three short lessons, about 3 minutes");
  CHECK(lessonsCaption(std::vector<int>(13, 60)) == "13 short lessons, about 13 minutes");
}
TEST_CASE("the first-run offer names the lessons and their time (M31.6)",
          "[render][widgets][tutorial]") {
  using render::widgets::firstRunCaption;
  CHECK(firstRunCaption(std::vector<int>(12, 50)) ==
        "New here? Twelve short lessons, about 10 minutes.");
  CHECK(firstRunCaption({30, 30}) == "New here? Two short lessons, about a minute.");
  CHECK(firstRunCaption({}).empty());
}
TEST_CASE("the hub's continue row is a short word, the lesson is its caption (M31.7)",
          "[render][widgets][tutorial]") {
  const auto row = render::widgets::continueRow(2, "A board with no edges");
  CHECK(row.label == "Continue");
  CHECK(row.note == "Lesson 3 - A board with no edges. Where you left off");
  // The row's label has to fit a pane at 3x, where a row is about 14 capital letters wide.
  CHECK(row.label.size() <= 12);
}
#endif

// ---------------------------------------------------------------------- M29 icon buttons
#ifdef CB_HAVE_IMGUI
#include <filesystem>
#include <string>

#include <imgui_internal.h>

#include "io/icon_set.hpp"
#include "render/control_icons.hpp"

namespace {
const render::ControlIcons& shippedIcons() {
  static const render::ControlIcons set = [] {
    auto doc = io::loadIconSet(std::filesystem::path(CB_SOURCE_DIR) /
                               "assets/icons/controls.toml");
    REQUIRE(doc.has_value());
    return render::ControlIcons::fromDoc(*doc);
  }();
  return set;
}

struct IconSample {
  std::array<float, 4> rect{};
  std::vector<ControlVertex> vertices;
  int glyphs{0};
  int ink{0};
  float maxLuminance{0};
  bool pressed{false}, held{false}, tooltip{false};
  std::string tooltipText;
};

/// One icon button per frame, the pointer where the test puts it, the tooltip read back
/// from the windows the frame created.
struct IconHarness {
  ImGuiContext* previous{ImGui::GetCurrentContext()};
  ImGuiContext* context{ImGui::CreateContext()};
  float scale;
  IconHarness(float s) : scale(s) {
    ImGui::SetCurrentContext(context);
    auto& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 720);
    io.IniFilename = nullptr;
    io.FontGlobalScale = s;
    ImFontConfig font;
    font.SizePixels = 15;
    io.Fonts->AddFontDefault(&font);
    unsigned char* pixels = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    io.AddMousePosEvent(-100, -100);
    (void)read(view::Theme::console(), "undo");
    (void)read(view::Theme::console(), "undo");
  }
  ~IconHarness() {
    ImGui::DestroyContext(context);
    ImGui::SetCurrentContext(previous);
  }
  IconSample read(const view::Theme& theme, const char* icon, bool lit = false,
                  bool enabled = true, bool cold = false, const char* title = "Undo",
                  const char* shortcut = "U") {
    ImGui::SetCurrentContext(context);
    const render::widgets::ScopedVisualTime clock(0.3);
    ImGui::NewFrame();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(400, 300));
    ImGui::Begin("icons", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground);
    ImGui::SetCursorScreenPos(ImVec2(40, 40));
    auto* dl = ImGui::GetWindowDrawList();
    // Stroke UVs stay on the white pixel, so a textured vertex is a glyph.
    dl->Flags &= ~ImDrawListFlags_AntiAliasedLinesUseTex;
    const int start = dl->VtxBuffer.Size;
    render::widgets::IconButton b;
    b.icon = icon != nullptr ? shippedIcons().find(icon) : nullptr;
    b.set = &shippedIcons();
    b.title = title;
    b.shortcut = shortcut;
    b.lit = lit;
    b.cold = cold;
    b.enabled = enabled;
    IconSample out;
    out.pressed = render::widgets::iconButton("UNDO", b, theme, 0, nullptr);
    out.held = ImGui::IsItemActive();
    const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    out.rect = {min.x, min.y, max.x, max.y};
    ImGui::End();
    ImGui::PopStyleVar();
    const auto white = ImGui::GetFontTexUvWhitePixel();
    for (int i = start; i < dl->VtxBuffer.Size; ++i) {
      const auto& v = dl->VtxBuffer[i];
      out.vertices.push_back({v.pos.x, v.pos.y, v.uv.x, v.uv.y, v.col});
      if (v.uv.x != white.x || v.uv.y != white.y) ++out.glyphs;
      const float r = static_cast<float>((v.col >> IM_COL32_R_SHIFT) & 255) / 255.0f;
      const float g = static_cast<float>((v.col >> IM_COL32_G_SHIFT) & 255) / 255.0f;
      const float bl = static_cast<float>((v.col >> IM_COL32_B_SHIFT) & 255) / 255.0f;
      const float a = static_cast<float>((v.col >> IM_COL32_A_SHIFT) & 255) / 255.0f;
      if (a > 0.9f) {
        out.maxLuminance =
            std::max(out.maxLuminance, 0.2126f * r + 0.7152f * g + 0.0722f * bl);
        ++out.ink;
      }
    }
    for (const ImGuiWindow* w : GImGui->Windows) {
      if (!(w->Flags & ImGuiWindowFlags_Tooltip) ||
          w->LastFrameActive != GImGui->FrameCount)
        continue;
      out.tooltip = true;
      for (const auto& v : w->DrawList->VtxBuffer)
        if (v.uv.x != white.x || v.uv.y != white.y) out.tooltipText += "g";
    }
    ImGui::EndFrame();
    return out;
  }
  void mouse(bool down, bool inside = true) {
    ImGui::SetCurrentContext(context);
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(inside ? 61.0f : -100.0f, inside ? 61.0f : -100.0f);
    io.AddMouseButtonEvent(0, down);
  }
};
}  // namespace

TEST_CASE("an icon button is a square that keeps its id and draws no word",
          "[render][icons]") {
  for (const bool manifold : {false, true}) {
    for (const float scale : {1.0f, 2.0f, 3.0f}) {
      CAPTURE(manifold, scale);
      const auto theme = manifold ? view::Theme::manifold() : view::Theme::console();
      IconHarness h(scale);
      const auto idle = h.read(theme, "undo");
      // A square of the control height, whatever the theme or scale.
      const float side = std::ceil(render::widgets::controlHeight());
      CHECK(std::abs(idle.rect[2] - idle.rect[0] - side) < 1.01f);
      CHECK(std::abs(idle.rect[3] - idle.rect[1] - side) < 1.01f);
      // Ink, but no glyph: the word is gone and the icon is there.
      CHECK(idle.glyphs == 0);
      CHECK(idle.ink > 0);
      CHECK_FALSE(idle.tooltip);
      // The ink stays inside the button (the plate's own edge lines straddle it by half
      // their width).
      for (const auto& v : idle.vertices) {
        CHECK(v.x >= idle.rect[0] - 1 - scale);
        CHECK(v.x <= idle.rect[2] + 1 + scale);
        CHECK(v.y >= idle.rect[1] - 1 - scale);
        CHECK(v.y <= idle.rect[3] + 1 + scale);
      }
    }
  }
  // The automation name is the id, as it was for the word.
  IconHarness h(1);
  ImGui::NewFrame();
  ImGui::Begin("ids");
  const auto id = ImGui::GetID("UNDO");
  render::widgets::IconButton b;
  b.icon = shippedIcons().find("undo");
  b.set = &shippedIcons();
  render::widgets::iconButton("UNDO", b, view::Theme::manifold());
  CHECK(ImGui::GetItemID() == id);
  ImGui::End();
  ImGui::EndFrame();
}

TEST_CASE("icon button states: lit and idle differ, disabled is dimmer, hover names it",
          "[render][icons]") {
  for (const bool manifold : {false, true}) {
    CAPTURE(manifold);
    const auto theme = manifold ? view::Theme::manifold() : view::Theme::console();
    IconHarness h(1);
    const auto idle = h.read(theme, "adjacent");
    const auto lit = h.read(theme, "adjacent", true);
    const auto disabled = h.read(theme, "adjacent", false, false);
    const auto cold = h.read(theme, "adjacent", false, true, true);
    CHECK_FALSE(sameVertices(idle.vertices, lit.vertices));
    CHECK_FALSE(sameVertices(idle.vertices, cold.vertices));
    CHECK(disabled.maxLuminance < idle.maxLuminance - 0.1f);
    CHECK(disabled.glyphs == 0);
    CHECK(lit.glyphs == 0);
    // Hover: the pointer over the button changes the drawing and raises the tooltip,
    // which carries text (the name and the shortcut); nothing is pressed by hovering.
    h.mouse(false);
    (void)h.read(theme, "adjacent");
    const auto hover = h.read(theme, "adjacent");
    CHECK_FALSE(hover.pressed);
    CHECK_FALSE(sameVertices(idle.vertices, hover.vertices));
    CHECK(hover.tooltip);
    CHECK(hover.tooltipText.size() > 4);
    // Held: the button down is its own state, and the release inside presses it.
    h.mouse(true);
    const auto held = h.read(theme, "adjacent");
    CHECK(held.held);
    CHECK_FALSE(sameVertices(hover.vertices, held.vertices));
    h.mouse(false);
    CHECK(h.read(theme, "adjacent").pressed);
    // A disabled control still says what it is, and never presses.
    h.mouse(true);
    const auto heldDisabled = h.read(theme, "adjacent", false, false);
    CHECK(heldDisabled.tooltip);
    h.mouse(false);
    CHECK_FALSE(h.read(theme, "adjacent", false, false).pressed);
    h.mouse(false, false);
    (void)h.read(theme, "adjacent");
  }
}

TEST_CASE("a missing icon falls back to the word, never an empty button",
          "[render][icons]") {
  IconHarness h(1);
  const auto word = h.read(view::Theme::manifold(), nullptr);
  CHECK(word.glyphs > 0);
  CHECK(word.rect[2] - word.rect[0] > std::ceil(render::widgets::controlHeight()) + 1);
  const auto icon = h.read(view::Theme::manifold(), "undo");
  CHECK(icon.glyphs == 0);
  // No title, no tooltip.
  h.mouse(false);
  (void)h.read(view::Theme::manifold(), "undo", false, true, false, nullptr, nullptr);
  CHECK_FALSE(
      h.read(view::Theme::manifold(), "undo", false, true, false, nullptr, nullptr)
          .tooltip);
}

TEST_CASE("a menu row's label steps down rather than running past its row (M31.7)",
          "[render][widgets][tutorial]") {
  // The hub's lesson rows carry a title and a mark ("5  A board with no edges   done");
  // at 3x in a narrow pane they used to run out of the row and be cut by the pane.
  ImGuiContext* previous = ImGui::GetCurrentContext();
  ImGuiContext* context = ImGui::CreateContext();
  ImGui::SetCurrentContext(context);
  auto& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(1280, 720);
  io.IniFilename = nullptr;
  ImFontConfig font;
  font.SizePixels = 15;
  io.Fonts->AddFontDefault(&font);
  unsigned char* pixels = nullptr;
  int w = 0, h = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
  const auto glyphRight = [&](const char* label, float width) {
    ImGui::NewFrame();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(1000, 300));
    ImGui::Begin("rows", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground);
    auto* dl = ImGui::GetWindowDrawList();
    dl->Flags &= ~ImDrawListFlags_AntiAliasedLinesUseTex;
    const int start = dl->VtxBuffer.Size;
    (void)render::widgets::menuEntry(label, 3, view::Theme::console(), ImGui::GetFont(),
                                     width, true, 3.0f);
    const ImVec2 max = ImGui::GetItemRectMax();
    ImGui::End();
    ImGui::PopStyleVar();
    const auto white = ImGui::GetFontTexUvWhitePixel();
    float right = 0;
    for (int i = start; i < dl->VtxBuffer.Size; ++i) {
      const auto& v = dl->VtxBuffer[i];
      if (v.uv.x != white.x || v.uv.y != white.y) right = std::max(right, v.pos.x);
    }
    ImGui::EndFrame();
    return std::pair<float, float>{right, max.x};
  };
  (void)glyphRight("warm up", 300);
  const auto longRow =
      glyphRight("5  A board with no edges   done", 300);
  CHECK(longRow.first <= longRow.second);
  const auto shortRow = glyphRight("Continue", 300);
  CHECK(shortRow.first <= shortRow.second);
  ImGui::DestroyContext(context);
  ImGui::SetCurrentContext(previous);
}

#endif
