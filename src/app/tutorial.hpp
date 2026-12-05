// SPDX-License-Identifier: GPL-3.0-or-later
// The tutorial's pure part (M30 section 2.1-2.3): what a goal means, which moves meet it,
// whether a lesson is playable on the engine, and what a pressed control looks like in
// state. No clock, no rendering, no session of its own.
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "base/result.hpp"
#include "game/game.hpp"
#include "io/tutorial_doc.hpp"
#include "position/position.hpp"
#include "variant/variant.hpp"
namespace cb::app {
class Session;
struct Settings;
/// Did the player's `move`, made from `before` and leaving the game in `after`, meet the
/// step's move goal? `press` and `play` goals are never decided by a move.
[[nodiscard]] bool goalSatisfied(const VariantSpec& variant, const Position& before,
                                 const Move& move, const Game& after,
                                 const io::TutorialStep& step);
/// Every legal move of the game's current position that meets the step's move goal, in
/// `legalMoves()` order. The game itself is left untouched.
[[nodiscard]] std::vector<Move> goalMoves(const Game& game, const io::TutorialStep& step);
/// The engine half of a lesson's validation: the start and prelude play, both sides have
/// a king, nobody is in check out of turn, the cells, seams and moves exist, and a move
/// step has a solution. The error names the field.
[[nodiscard]] Result<void> validateLevel(const io::TutorialLevelDoc& doc,
                                         const VariantSpec& variant);
/// Whether the dock control named `control` (its automation name) has been pressed, read
/// from the state the UI writes. False for a name that is not a control.
[[nodiscard]] bool pressSatisfied(std::string_view control, const Session& session,
                                  const Settings& settings);

// ---- progress lists (M30 section 2.5): comma-separated lesson ids in `Settings` ------
[[nodiscard]] bool idListHas(std::string_view list, std::string_view id);
void idListAdd(std::string& list, std::string_view id);

// ---- the runtime (M30 section 2.4) --------------------------------------------------
enum class TutorPhase : std::uint8_t { Off, Playing, Wrong, Solved, Complete };

/// The tutor's state machine for one lesson at a time. No clock of its own (the Shell
/// hands it `dt`), no rendering; it watches the session's move count and the settings the
/// dock writes, and drives the hint ladder through the session's own seams.
class Tutorial {
 public:
  void setLevels(std::vector<io::LoadedLevel> levels) { levels_ = std::move(levels); }
  [[nodiscard]] const std::vector<io::LoadedLevel>& levels() const noexcept {
    return levels_;
  }
  /// The running lesson's index into `levels()`, or nullopt when off.
  [[nodiscard]] std::optional<std::size_t> current() const noexcept { return current_; }
  [[nodiscard]] std::size_t step() const noexcept { return step_; }
  [[nodiscard]] TutorPhase phase() const noexcept { return phase_; }
  [[nodiscard]] int rung() const noexcept { return rung_; }
  [[nodiscard]] int failures() const noexcept { return failures_; }
  /// Seconds in this step; frozen in `Wrong`, `Solved` and `Complete`.
  [[nodiscard]] float clock() const noexcept { return clock_; }
  /// The running lesson's document (valid while `current()` has a value).
  [[nodiscard]] const io::TutorialLevelDoc* doc() const noexcept;
  /// The running step.
  [[nodiscard]] const io::TutorialStep* currentStep() const noexcept;

  /// Start lesson `level` (a loadable one) on the session as it stands: phase `Playing`,
  /// step 0, the ladder at rest. A `play` lesson also sets the opponent in `st`.
  void begin(std::size_t level, Session& s, Settings& st);
  /// One frame: judge a move just made, notice an undo, let the 4 s tutor-undo run,
  /// satisfy a `press` step, raise the hint rung on its clock.
  void advance(float dt, Session& s, Settings& st);
  /// One rung up at once (max 3).
  void requestHint(Session& s);
  /// Phase `Off`. The caller cleans the session (`Shell::leaveTutorial`).
  void end() noexcept;

 private:
  void arm(const Session& s);
  void applyHelp(Session& s);
  void clearHelp(Session& s);
  void nextStep(Session& s);

  std::vector<io::LoadedLevel> levels_;
  std::optional<std::size_t> current_;
  std::size_t step_{0};
  TutorPhase phase_{TutorPhase::Off};
  int rung_{0};
  int failures_{0};
  float clock_{0.0f};
  float wrongClock_{0.0f};
  std::optional<Position> armed_;  ///< the position the player is about to move from
  std::size_t armedPly_{0};
  std::size_t hintPly_{0};  ///< the ply a `play` lesson's HINT was asked at
};

}  // namespace cb::app
