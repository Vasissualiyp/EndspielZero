// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <initializer_list>
#include <string>
#include <vector>

#include <imgui.h>

#include "render/control_icons.hpp"
#include "view/theme.hpp"

/// Small drawing helpers shared by the game's HUD and its menus.
///
/// They exist because Dear ImGui's stock widgets are built for tools: a plain Button is
/// a flat tint and a plain header is just text. The game wants the opposite of a tool -
/// chunky cards, hard bevels, a drop shadow you could stand a coin on - so each control
/// here is a real draw-list sprite with the stock widget underneath only for input.
namespace cb::render::widgets {

/// Explicit, nested presentation-time input for widgets on the current ImGui context.
/// No backend clock is read; leaving the scope restores the caller's input.
class ScopedVisualTime {
 public:
  explicit ScopedVisualTime(double seconds) noexcept;
  ~ScopedVisualTime();
  ScopedVisualTime(const ScopedVisualTime&) = delete;
  ScopedVisualTime& operator=(const ScopedVisualTime&) = delete;

 private:
  ImGuiContext* previousContext_;
  double previousSeconds_;
};

inline ImVec4 col(const view::Rgba& c, float alpha = 1.0f) {
  return ImVec4{c.r, c.g, c.b, c.a * alpha};
}
inline ImU32 u32(const view::Rgba& c, float alpha = 1.0f) {
  return ImGui::ColorConvertFloat4ToU32(col(c, alpha));
}

/// Header-only tracking, in pixels of extra advance per glyph. Uses the active font
/// and text colour; never changes ImGui's layout cursor.
float trackedText(ImDrawList* drawList, ImVec2 pos, const char* text, float tracking);

inline std::string upper(std::string s) {
  for (char& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
  return s;
}

/// Blend two colours, alpha included.
view::Rgba mix(const view::Rgba& a, const view::Rgba& b, float t);
/// Multiply a colour's brightness without touching its alpha.
view::Rgba shade(const view::Rgba& c, float factor);

/// An open frame, with no fill behind the subject or text. Sizes follow the UI scale.
void panelCorners(ImDrawList* dl, ImVec2 min, ImVec2 max, const view::Theme& theme,
                  float scale);

/// One instrument-frame panel of the game HUD (M23.10 section 7): a chamfered,
/// translucent fill, a thin accent edge and L-shaped corner brackets. `draw` 0..1 traces
/// the edge on around the perimeter (the boot), `level` scales the fill and edge (the end
/// power-down dims it). Themes with brackets (the manifold) get emissive edges and a
/// faint scanline texture; the plate theme gets the same cut in its own ink and brass.
void hudPanel(ImDrawList* dl, ImVec2 min, ImVec2 max, const view::Theme& theme,
              float scale, float draw = 1.0f, float level = 1.0f, float corner = 1.0f);

/// The neural look's backing for the dock (M29): the implant draws no panel, so over a
/// busy board (the tiled view) its controls were lost. A soft dim in the implant's own
/// `soot`, feathered inward from the dock's edge so it has no outline and spills nothing
/// outside `min`..`max`; `level` scales it (the HUD's own level). Nothing is drawn for a
/// theme that is not `implantFrameless` - those have `hudPanel`.
void implantScrim(ImDrawList* dl, ImVec2 min, ImVec2 max, const view::Theme& theme,
                  float scale, float level = 1.0f);

/// The same panel at screen size (M23.11 section 5): chamfer and brackets `corner` times
/// the HUD's, so a pane reads as a larger sibling of the status panel rather than a
/// different object.
inline constexpr float kScreenPanelCorner = 1.6f;

/// A section heading with a rule running out to the right, the way a plate is labelled.
void heading(const char* text, const view::Theme& theme, ImFont* font);

/// A right-aligned label and value pair, for readouts.
void keyValue(const char* key, const std::string& value, const view::Theme& theme,
              bool cold = false);

/// An action sharing its input and treatment with menu rows. Manifold uses finite
/// plates and local hover glitches; console retains its hairline and pointer wash.
/// "primary" sets the label in the accent; "cold" marks a control that acts on geometry
/// or time rather than on the game; `font` is the label typeface, the same one a menu
/// entry passes, or null for the interface's body font.
/// Triangulate a simple polygon, by ear clipping. Indices into `pts`, three per triangle.
///
/// ImGui's own concave fill does not handle every simple polygon, and the case it gets
/// wrong is the one an author reaches for first: a valley - a notch cut into an outline -
/// comes back filled in, so the notch disappears. This is the whole reason a piece's
/// outline needs a fill of its own rather than the draw list's.
///
/// This fills; it does not validate. Whether an outline is a shape at all - whether it
/// crosses itself - is `assets::validate`'s job, and the designers ask it before they let
/// an author save. What is guaranteed here is only that a polygon with no ear anywhere
/// comes back empty instead of spinning.
void triangulate(const ImVec2* pts, int n, std::vector<int>& outIndices);

/// Fill a simple polygon, valleys and all.
void fillPolygon(ImDrawList* dl, const ImVec2* pts, int n, ImU32 col);

/// A heading with a rule running to the right of it, the way a plate is labelled.
///
/// Shared because a screen made of unlabelled rows of controls is the thing that makes
/// an editor feel like a pile of widgets rather than a tool: the rule is what says where
/// one job ends and the next begins.
void sectionHead(const char* label, const view::Theme& theme, void* displayFont,
                 float scale);

/// A row of tabs. Returns true when the selection changed.
///
/// Underlined rather than boxed: a box around the active tab is a second rectangle
/// fighting the pane it sits in, and the only thing that has to read is which of the
/// words is the live one.
bool tabRow(std::initializer_list<const char*> labels, int& selected,
            const view::Theme& theme, void* displayFont, float scale);

/// A number with a step above it and a step below it, in a cell of its own.
///
/// Stacked rather than `- n +` in a line: the axes of a move sit next to each other, and
/// a row of horizontal steppers runs into one long strip where it is not obvious which
/// sign belongs to which number. Clicking the number opens a box to type it in, because
/// stepping from 1 to 9 is eight clicks.
bool stepper(const char* id, int& value, int lo, int hi, const view::Theme& theme,
             float scale, float width = 0.0f);

bool button(const char* label, const view::Theme& theme, float width = 0.0f,
            bool primary = false, bool cold = false, bool enabled = true,
            ImFont* font = nullptr, bool compact = false);

/// An in-game control drawn as an icon instead of a word (M29). The same input target
/// and plate as `button` - the id is the automation name tests and the console click by,
/// unchanged - with the icon drawn where the caption was, in the caption's ink for the
/// same state: `cold` in the geometry hue, `primary` or `lit` in the accent, disabled
/// faint. `lit` is a toggle that is on: the accent, the icon's own lit paths, and a dot
/// under it. A missing icon (`icon == nullptr`) falls back to the word, never to an empty
/// button. `title` (with `shortcut`) is the control's name on hover.
struct IconButton {
  const ControlIcon* icon{nullptr};
  const ControlIcons* set{nullptr};
  const char* title{nullptr};
  const char* shortcut{nullptr};
  ImFont* tooltipFont{nullptr};
  bool lit{false};
  bool primary{false};
  bool cold{false};
  bool enabled{true};
  bool compact{false};
};
/// Returns true on a press. `width` 0 is a square of the control height; `font` is the
/// word's typeface for the fallback.
bool iconButton(const char* id, const IconButton& button, const view::Theme& theme,
                float width = 0.0f, ImFont* font = nullptr);

/// The side of the icon's design box inside a `width` x `height` control at UI scale
/// `scale`: 24 px of a 42 px square at 1x, so the 2-unit stroke is 2 px.
[[nodiscard]] float iconBox(float width, float height, float scale) noexcept;

/// Draw one flattened icon with its design box centred on `centre` and `box` px wide:
/// strokes as anti-aliased polylines with round caps and joins, fills as polygons, dots
/// as discs, every width scaled from the set's grid units. `lit` selects the paths drawn
/// only in that state.
void drawControlIcon(ImDrawList* dl, const ControlIcon& icon, const ControlIcons& set,
                     ImVec2 centre, float box, bool lit, ImU32 colour);

/// The name of the control under the pointer (and its shortcut, dim), as a tooltip in
/// the interface's own panel colours. Shown for a disabled control too, so a greyed
/// button still says what it would do. Call right after the control.
void controlTooltip(const char* title, const char* shortcut, const view::Theme& theme,
                    ImFont* font = nullptr);

/// A settings control that cycles its value on press. There are no drop-downs in the
/// interface: a settings screen is a list of states, and hiding the states behind a
/// second click makes the reader open a menu to learn what the options even are. The name
/// is on the left and the current value on the right; pressing advances to the next
/// value.
bool cycleButton(const char* label, const std::string& value, const view::Theme& theme,
                 float scale, float width = 0.0f);

/// Measured action pair. The same widths feed button() and the footer reservation;
/// narrow panes compact captions first, then stack instead of losing the second action.
struct ActionPairLayout {
  ImVec2 first, second;
  float height{};
  bool stacked{};
};
[[nodiscard]] ActionPairLayout actionPairLayout(const char* first, const char* second,
                                                const view::Theme& theme,
                                                float firstWidth, float secondWidth,
                                                ImFont* font = nullptr,
                                                float available = 0);

/// The height a `button` row draws at, so a layout can reserve room for one and the row
/// is never the thing that gets clipped when the interface scale grows.
[[nodiscard]] float controlHeight();

/// A large menu entry. The label is the whole entry: a control says what it is by being
/// named, and a line of grey text under every row is exactly the developer-tool look
/// this interface is trying not to have. Disabled entries stay visible.
/// A small monospaced label with a rule running out to the right. Marks what screen you
/// are on without spending the title's weight on it.
void eyebrow(const char* text, const view::Theme& theme, ImFont* monoFont, float scale);

/// The hub's caption under "Play the lessons": how many lessons loaded and about how long
/// they take, from their `target_seconds` ("Two short lessons, about a minute").
[[nodiscard]] std::string lessonsCaption(const std::vector<int>& targetSeconds);

/// The line under the main menu's Tutorial row for a first-run player (M31.6): "New here?
/// Twelve short lessons, about 10 minutes." - empty when no lesson loaded.
[[nodiscard]] std::string firstRunCaption(const std::vector<int>& targetSeconds);

/// The hub's "continue" row (M31.7): a short label that fits a row at any scale, with the
/// lesson named in the caption under it. `index` is the 0-based lesson.
struct ContinueRow {
  std::string label;
  std::string note;
};
[[nodiscard]] ContinueRow continueRow(std::size_t index, const std::string& title);

/// The size a title of natural `size` and width `wide` is set at in a pane `room` wide:
/// it steps down to fit, to half at the least (M31.3 review, round 2).
[[nodiscard]] float fitTitleSize(float size, float wide, float room) noexcept;

/// The screen's name, set large. Drawn through the draw list rather than as ordinary
/// text because ImGui has one size per font, and a title wants several times the body.
void screenTitle(const char* text, const view::Theme& theme, ImFont* displayFont,
                 float scale, float sizeMul = 2.1f);

/// A menu row: console uses a hairline; manifold uses a bounded signal plate.
///
/// `index` is the row's number, set small and monospaced at the left - it says the list
/// is ordered and gives the eye somewhere to start. `scale` is required rather than
/// defaulted: a missed call site would silently draw one row at a different size from
/// the rest, which is exactly the bug that once made the main menu look ragged.
bool menuEntry(const char* label, int index, const view::Theme& theme, ImFont* labelFont,
               float width, bool enabled, float scale);

/// A framed card centred in the viewport, used by every screen that sits over the board.
/// One half of the shell: the menu column beside the screen's object.
///
/// `scale` grows or shrinks the whole card and its text about the pane's centre, and
/// `alpha` fades it. Both are supplied by the shell's transition rather than derived
/// here, so an arriving screen can grow from small while a departing one swells and
/// fades, and the two moves can be exact reverses of each other. `remember` is false for
/// a departing ghost: its scaled measurement must not become the height the settled pane
/// is later centred from. With `fadeFinished`, layout runs at full alpha and endPane
/// fades all finished vertices, including custom chrome and child windows (Station).
/// True under the frameless implant theme: pane frames keep a faint outline (M24.4c).
bool& framelessControls();
void beginPane(const char* id, ImVec2 min, ImVec2 max, float scale, float alpha,
               float pad, bool remember = true, bool fadeFinished = false);
void endPane();
/// Frame the pane just begun in the screen panel, around its measured content (the last
/// frame's height; nothing on the first), kept `8 * scale` inside the limits. Call
/// between beginPane and the content, so the content draws over it and the pane's
/// transition scales it with the rest.
void paneFrame(const view::Theme& theme, float scale, ImVec2 limitMin, ImVec2 limitMax,
               float draw = 1.0f, float level = 1.0f);
/// The same bounds using this frame's completed content when measured is true.
/// Call before endPane, while the window and layout cursor are current.
[[nodiscard]] std::array<float, 4> paneBounds(float scale, ImVec2 limitMin,
                                              ImVec2 limitMax, bool measured);

void beginPlate(const char* id, const view::Theme& theme, ImVec2 size,
                float yBias = 0.5f);
void endPlate();

}  // namespace cb::render::widgets
