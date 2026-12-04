// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/tutorial.hpp"
#include <algorithm>
#include <string>
#include "app/session.hpp"
#include "app/settings.hpp"
#include "app/shell.hpp"
#include "io/fen.hpp"
#include "io/notation.hpp"
namespace cb::app {
namespace {
std::optional<PieceTypeId> pieceNamed(const VariantSpec& v, std::string_view name) {
  for (std::size_t i = 1; i < v.pieces.size(); ++i)
    if (v.pieces[i].name == name) return static_cast<PieceTypeId>(i);
  return std::nullopt;
}
bool crossesTime(const VariantSpec& v, const Move& m) {
  const Coord a = v.dims.toCoord(m.from);
  const Coord b = v.dims.toCoord(m.to);
  for (std::uint8_t i = 0; i < v.dims.dims(); ++i)
    if (v.dims.kind(i) != AxisKind::Spatial && a.c[i] != b.c[i]) return true;
  return false;
}
const Move* findMove(const Game& g, std::string_view text) {
  for (const Move& m : g.legalMoves())
    if (moveText(g.variant(), m) == text) return &m;
  return nullptr;
}
Result<void> bad(const std::string& field, const std::string& message) {
  return fail(ErrorCode::ValidationError, field + ": " + message);
}
}  // namespace
bool goalSatisfied(const VariantSpec& v, const Position& before, const Move& move,
                   const Game& after, const io::TutorialStep& step) {
  const auto mover = [&](CellId c) { return before.at(c).type; };
  const auto pieceOk = [&](CellId c) {
    if (step.piece.empty()) return true;
    const auto want = pieceNamed(v, step.piece);
    return want && mover(c) == *want;
  };
  switch (step.goal) {
    case io::TutorGoal::Move:
      return std::find(step.moves.begin(), step.moves.end(), moveText(v, move)) !=
             step.moves.end();
    case io::TutorGoal::Capture: {
      const auto cell = parseCell(v.dims, step.cell);
      return cell && move.isCapture() && move.captureCell == *cell && pieceOk(move.from);
    }
    case io::TutorGoal::Reach: {
      const auto cell = parseCell(v.dims, step.cell);
      return cell && move.to == *cell && pieceOk(move.from);
    }
    case io::TutorGoal::Mate: {
      const GameResult want = before.sideToMove() == Color::White ? GameResult::WhiteWins
                                                                  : GameResult::BlackWins;
      return after.result() == want && after.endReason() == EndReason::Checkmate;
    }
    case io::TutorGoal::TimeTravel:
      return crossesTime(v, move);
    case io::TutorGoal::Press:
    case io::TutorGoal::Play:
      return false;
  }
  return false;
}
std::vector<Move> goalMoves(const Game& game, const io::TutorialStep& step) {
  std::vector<Move> out;
  if (!io::isMoveGoal(step.goal)) return out;
  const VariantSpec& v = game.variant();
  const Position before = game.position();
  for (const Move& m : game.legalMoves()) {
    // A scratch game replayed to the same point: the caller's is never touched.
    Game scratch(v);
    scratch.setStartPosition(game.startPosition());
    bool ok = true;
    for (const Move& h : game.moveHistory()) ok = ok && scratch.play(h).has_value();
    if (ok && scratch.play(m).has_value() && goalSatisfied(v, before, m, scratch, step))
      out.push_back(m);
  }
  return out;
}
Result<void> validateLevel(const io::TutorialLevelDoc& doc, const VariantSpec& v) {
  const std::string who = doc.id;
  if (doc.variant != v.name)
    return bad(who + " variant", "the lesson is for variant '" + doc.variant +
                                     "', not '" + v.name + "'");
  Game g(v);
  if (doc.start != "variant") {
    auto p = fromFen(v, doc.start);
    if (!p) return bad(who + " start", p.error().message);
    g.setStartPosition(std::move(*p));
  }
  for (const std::string& text : doc.prelude) {
    const Move* m = findMove(g, text);
    if (m == nullptr)
      return bad(who + " prelude", "move '" + text + "' is not legal in this position");
    const Move copy = *m;
    if (auto ok = g.play(copy); !ok) return bad(who + " prelude", ok.error().message);
  }
  if (!g.isTemporal()) {
    const bool royals = std::any_of(v.pieces.begin(), v.pieces.end(),
                                    [](const PieceTypeDef& d) { return d.royal; });
    if (royals) {
      for (Color c : {Color::White, Color::Black})
        if (g.position().findRoyal(c) == kInvalidCell)
          return bad(who + " start", std::string(c == Color::White ? "White" : "Black") +
                                         " has no king");
      const Color waiting =
          g.position().sideToMove() == Color::White ? Color::Black : Color::White;
      if (g.moveGen().inCheck(g.position(), waiting))
        return bad(who + " start", "the side not to move is in check");
    }
  }
  for (const std::string& term : doc.terms)
    if (glossaryFor(term).empty())
      return bad(who + " terms", "unknown term '" + term + "' (not in the glossary)");
  bool sawAxes = false;
  for (std::size_t i = 0; i < doc.steps.size(); ++i) {
    const io::TutorialStep& s = doc.steps[i];
    const std::string at = who + " step " + std::to_string(i + 1);
    if ((s.goal == io::TutorGoal::Capture || s.goal == io::TutorGoal::Reach) &&
        !parseCell(v.dims, s.cell))
      return bad(at + " cell", "'" + s.cell + "' is not a cell of this board");
    if (!s.piece.empty() && !pieceNamed(v, s.piece))
      return bad(at + " piece", "'" + s.piece + "' is not a piece of this variant");
    if (!s.seam.empty()) {
      const int axis = v.dims.axisIndex(s.seam);
      const bool glued = axis >= 0 &&
          v.geom.boundaryKind(static_cast<std::uint8_t>(axis), Side::Max) ==
              BoundaryKind::Periodic;
      if (!glued) return bad(at + " seam", "axis '" + s.seam + "' has no seam to light");
    }
    if (s.goal == io::TutorGoal::TimeTravel && !g.isTemporal())
      return bad(at + " goal", "timetravel needs a temporal variant");
    if (s.goal == io::TutorGoal::Move) {
      for (const std::string& text : s.moves)
        if (findMove(g, text) == nullptr)
          return bad(at + " moves", "'" + text + "' is not legal in the lesson's position");
    }
    if (io::isMoveGoal(s.goal) && goalMoves(g, s).empty())
      return bad(at + " goal", "no legal move satisfies the goal");
    if (s.goal == io::TutorGoal::Press) {
      if (s.control == "AXES") sawAxes = true;
      if (s.control == "INITIAL") {
        if (!sawAxes) return bad(at + " control", "INITIAL must follow an AXES step");
      } else {
        const auto& view = doc.view;
        const bool already = (s.control == "ADJ" && view.adjacent) ||
                             (s.control == "SHAPE" && view.shape) ||
                             (s.control == "CAMERA" && view.camera != "off") ||
                             (s.control == "AXES" && view.axes != "initial") ||
                             (s.control == "2D" && view.flat) ||
                             (s.control == "3D" && !view.flat);
        if (already)
          return bad(at + " control", s.control + " already holds in the lesson's starting view");
      }
    }
  }
  return {};
}
bool pressSatisfied(std::string_view control, const Session& session, const Settings& st) {
  if (control == "ADJ") return st.showAdjacent;
  if (control == "SHAPE") return st.geometryView;
  if (control == "CAMERA") return st.cameraMode != "off";
  if (control == "AXES") return !session.atInitialView();
  if (control == "INITIAL") return session.atInitialView();
  if (control == "2D") return session.flatView();
  if (control == "3D") return !session.flatView();
  return false;
}
}  // namespace cb::app
