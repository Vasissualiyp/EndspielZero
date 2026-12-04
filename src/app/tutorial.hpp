// SPDX-License-Identifier: GPL-3.0-or-later
// The tutorial's pure part (M30 section 2.1-2.3): what a goal means, which moves meet it,
// whether a lesson is playable on the engine, and what a pressed control looks like in
// state. No clock, no rendering, no session of its own.
#pragma once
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
/// The engine half of a lesson's validation: the start and prelude play, both sides have a
/// king, nobody is in check out of turn, the cells, seams and moves exist, and a move step
/// has a solution. The error names the field.
[[nodiscard]] Result<void> validateLevel(const io::TutorialLevelDoc& doc,
                                         const VariantSpec& variant);
/// Whether the dock control named `control` (its automation name) has been pressed, read
/// from the state the UI writes. False for a name that is not a control.
[[nodiscard]] bool pressSatisfied(std::string_view control, const Session& session,
                                  const Settings& settings);
}  // namespace cb::app
