// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "base/result.hpp"

namespace cb::io {

/// The icon set for the in-game controls (M29), as authored data.
///
/// `assets/icons/controls.toml` is written by `tools/gen_icons.py` and read here. An icon
/// is a list of paths on a 24-unit design grid, each path a short SVG-like command string
/// (`M x y`, `L x y`, `Q cx cy x y`, `C ax ay bx by x y`, `A cx cy rx ry a0 a1`, `D x y
/// r`, `Z`). The parser turns the strings into commands so a typo is a load-time message
/// that names the icon; the renderer flattens the curves (`render::flattenIcon`). Nothing
/// here draws: this layer owns the file format, the way `lab_doc` owns the lab's.

enum class IconWeight : std::uint8_t { Stroke, Detail };
/// Which state a path is drawn in: always, only while the control is lit, or only while
/// it is not. This is how a toggle's picture can change (the tiled view's centre cell).
enum class IconWhen : std::uint8_t { Always, Lit, Idle };

struct IconCommand {
  char op{'M'};
  std::array<float, 6> v{};
  std::uint8_t count{0};

  friend bool operator==(const IconCommand&, const IconCommand&) = default;
};

struct IconPathDoc {
  std::vector<IconCommand> commands;
  IconWeight weight{IconWeight::Stroke};
  bool fill{false};
  IconWhen when{IconWhen::Always};
  float alpha{1.0f};
};

struct IconDoc {
  std::string name;
  /// The control's name on hover, when the caller has no better one.
  std::string title;
  /// An optical offset of the geometric centre, in grid units (a play triangle sits a
  /// little right of the box's middle).
  std::array<float, 2> nudge{0, 0};
  std::vector<IconPathDoc> paths;
};

struct IconSetDoc {
  int grid{24};
  float safe{2.0f};
  float stroke{2.0f};
  float detail{1.25f};
  float radius{2.0f};
  std::vector<IconDoc> icons;

  [[nodiscard]] const IconDoc* find(std::string_view name) const noexcept;
};

/// Parse the text of an icon set. `sourceName` is for messages.
[[nodiscard]] Result<IconSetDoc> parseIconSet(std::string_view text,
                                              std::string_view sourceName);
/// Read and parse a file. A missing file is an error the caller reports; the interface
/// then falls back to words.
[[nodiscard]] Result<IconSetDoc> loadIconSet(const std::filesystem::path& file);

}  // namespace cb::io
