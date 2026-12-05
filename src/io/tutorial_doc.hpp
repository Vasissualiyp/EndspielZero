// SPDX-License-Identifier: GPL-3.0-or-later
// The tutorial's lesson files (M30 section 2.3): one TOML file per lesson, validated at
// load. This is the shape-only half; `app::validateLevel` checks a lesson against the
// engine.
#pragma once
#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "base/result.hpp"
namespace cb::io {
enum class TutorGoal : std::uint8_t {
  Move,
  Capture,
  Reach,
  Mate,
  TimeTravel,
  Press,
  Play
};
/// Goals decided by one move of the player (everything but `press` and `play`).
[[nodiscard]] bool isMoveGoal(TutorGoal g) noexcept;
[[nodiscard]] std::string_view toString(TutorGoal g) noexcept;
struct TutorialStep {
  std::string text;
  TutorGoal goal{TutorGoal::Move};
  std::string cell;                ///< capture / reach
  std::string piece;               ///< optional, capture / reach: a piece type name
  std::vector<std::string> moves;  ///< move
  std::string control;             ///< press: a dock control's automation name
  int plies{0};                    ///< play
  std::string opponent;            ///< play: "engine:<1..5>"
  std::string hint;
  std::string seam;  ///< an axis name of the variant
};
struct TutorialView {
  bool flat{false}, shape{false}, adjacent{false};
  std::string camera{"off"};  ///< "off" | "route"
  std::string axes{"initial"};
};
struct TutorialLevelDoc {
  std::string id, title, idea, variant;
  std::string start;  ///< FEN-N, or "variant" for the variant's own start
  std::vector<std::string> prelude;
  std::vector<std::string> terms;
  std::string solved;
  int targetSeconds{0};
  std::array<int, 3> hintAfter{10, 20, 30};
  TutorialView view;
  std::vector<TutorialStep> steps;
};
/// A lesson file as the directory loader saw it: the document, or why it is unusable.
struct LoadedLevel {
  std::filesystem::path file;
  std::optional<TutorialLevelDoc> doc;
  std::string error;
};
/// `fileStem` is the file name without ".toml" ("01-pick-up"); the id must equal the part
/// after the two-digit prefix. A failure names the file and the field.
[[nodiscard]] Result<TutorialLevelDoc> parseTutorialLevel(std::string_view text,
                                                          std::string_view fileStem);
/// Every `*.toml` in `dir`, sorted by file name. A file that fails stays in the list with
/// its error, so one bad lesson loses no other.
[[nodiscard]] std::vector<LoadedLevel> loadTutorialLevels(
    const std::filesystem::path& dir);
}  // namespace cb::io
