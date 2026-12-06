// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/debug_console.hpp"

#include <cstdio>

#include <algorithm>
#include <chrono>
#include <thread>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <optional>
#include <sstream>
#include "io/lab_doc.hpp"

#include "app/session.hpp"
#include "app/settings.hpp"
#include "app/shell.hpp"
#include "app/tutorial.hpp"
#include "io/fen.hpp"
#include "io/moveset_library.hpp"
#include "io/notation.hpp"
#include "io/rule_parse.hpp"
#include "movegen/movegen.hpp"
#include "pieces/moveset.hpp"
#include "rules/vm.hpp"

namespace cb::app {
namespace {

std::vector<std::string> words(std::string_view line) {
  std::vector<std::string> out;
  std::istringstream in{std::string(line)};
  std::string w;
  while (in >> w) out.push_back(w);
  return out;
}

/// Everything after the first word, trimmed: the argument of a command that takes free
/// text.
std::string rest(std::string_view line) {
  const auto start = line.find_first_not_of(" \t");
  if (start == std::string_view::npos) return {};
  const auto space = line.find_first_of(" \t", start);
  if (space == std::string_view::npos) return {};
  const auto arg = line.find_first_not_of(" \t", space);
  return arg == std::string_view::npos ? std::string{} : std::string(line.substr(arg));
}

std::optional<int> asInt(const std::string& s) {
  int v = 0;
  const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc{} || p != s.data() + s.size()) return std::nullopt;
  return v;
}

std::string cellText(const VariantSpec& v, CellId c) {
  return c == kInvalidCell ? std::string("-") : cellName(v.dims, c);
}

/// The settings as the file spells them, one `key = value` per line.
std::string settingsText(const Settings& s) {
  const auto path =
      std::filesystem::temp_directory_path() / "chessbox-debug-settings.conf";
  if (!s.save(path).has_value()) return {};
  std::ifstream in(path);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

std::string perftLines(const VariantSpec& v, const Position& start, int depth,
                       bool divide) {
  Position p = start;
  const MoveGen gen(v);
  std::ostringstream out;
  if (!divide) {
    out << gen.perft(p, depth);
    return out.str();
  }
  MoveList moves(v.moveUpperBound());
  gen.generateLegal(p, moves);
  std::uint64_t total = 0;
  for (const Move& m : moves) {
    Undo u;
    p.make(m, u);
    const std::uint64_t n = depth <= 1 ? 1 : gen.perft(p, depth - 1);
    p.unmake(m, u);
    out << moveText(v, m) << ": " << n << '\n';
    total += n;
  }
  out << "total: " << total;
  return out.str();
}

const char* phaseName(TutorPhase p) {
  switch (p) {
    case TutorPhase::Off:
      return "off";
    case TutorPhase::Playing:
      return "playing";
    case TutorPhase::Wrong:
      return "wrong";
    case TutorPhase::Solved:
      return "solved";
    case TutorPhase::Complete:
      return "complete";
  }
  return "off";
}

std::string tutorStatus(const Shell& shell) {
  const Tutorial& t = shell.tutorial();
  if (!t.current() || t.doc() == nullptr) return "tutorial: off";
  return "tutorial: lesson " + std::to_string(*t.current() + 1) + " " + t.doc()->id +
         ", step " + std::to_string(t.step() + 1) + "/" +
         std::to_string(t.doc()->steps.size()) + ", " + phaseName(t.phase()) + ", rung " +
         std::to_string(t.rung()) + ", failures " + std::to_string(t.failures());
}

/// Play `from` -> `to` through the click path, settling the animation (unless `live`) and the
/// tutor. A live move stays mid-animation, so a capture can pin `--move-t` on it.
void tutorClicks(Shell& shell, CellId from, CellId to, bool live = false) {
  Session& s = *shell.session();
  Action a;
  a.kind = ActionKind::ClickCell;
  a.cell = from;
  (void)s.apply(a);
  a.cell = to;
  (void)s.apply(a);
  while (!live && s.advanceAnimation(1.0f)) {
  }
  shell.advanceTutorial(0.0f);
}

std::string tutorialCommand(Shell& shell, const std::vector<std::string>& w) {
  const std::string usage =
      "usage: tutorial [start <n|id>|card <n|id>|row <variant>|hint|solve [live]|wrong|"
      "press|skip|next|progress reset|off]";
  if (w.size() == 1) return tutorStatus(shell);
  const std::string& sub = w[1];
  Tutorial& t = shell.tutorial();
  if (sub == "start" || sub == "card") {
    if (w.size() != 3) return usage;
    std::optional<std::size_t> which;
    char* end = nullptr;
    const long n = std::strtol(w[2].c_str(), &end, 10);
    if (end != w[2].c_str() && *end == '\0' && n >= 1)
      which = static_cast<std::size_t>(n - 1);
    for (std::size_t i = 0; i < t.levels().size() && !which; ++i)
      if (t.levels()[i].doc && t.levels()[i].doc->id == w[2]) which = i;
    if (!which) return "no such lesson: " + w[2];
    if (sub == "card") {
      shell.showCard(*which);
      return "card of lesson " + std::to_string(*which + 1);
    }
    if (auto ok = shell.startLevel(*which); !ok) return ok.error().message;
    return tutorStatus(shell);
  }
  if (sub == "row") {
    // A curated "Start here" row: its lessons, then a game on that board (M31.6).
    if (w.size() != 3) return usage;
    if (auto ok = shell.startRow(w[2]); !ok) return "cannot: " + ok.error().message;
    return tutorStatus(shell);
  }
  if (sub == "progress") {
    if (w.size() != 3 || w[2] != "reset") return usage;
    shell.settings().tutorialDone.clear();
    shell.settings().tutorialSkipped.clear();
    shell.settings().tutorialLast.clear();
    shell.applySettings();
    return "tutorial progress reset";
  }
  if (sub == "off") {
    shell.leaveTutorial();
    return tutorStatus(shell);
  }
  if (sub == "next") {
    shell.nextLevel();
    return tutorStatus(shell);
  }
  if (sub == "skip") {
    const std::string id = t.doc() != nullptr ? t.doc()->id : std::string{};
    shell.skipLevel();
    return "skipped " + id + "; " + tutorStatus(shell);
  }
  if (sub == "hint" || sub == "solve" || sub == "wrong" || sub == "press") {
    Session* s = shell.session();
    if (!shell.tutorialActive() || s == nullptr) return "no lesson is running";
    if (sub == "press") {
      // Satisfy the running press step through the state its dock control writes.
      const io::TutorialStep* step = t.currentStep();
      if (step == nullptr || step->goal != io::TutorGoal::Press)
        return "this step is not a press: play its move";
      Settings& st = shell.settings();
      const std::string& c = step->control;
      if (c == "ADJ") {
        st.showAdjacent = true;
      } else if (c == "SHAPE") {
        st.geometryView = true;
        st.geometryFormed = 1.0f;
      } else if (c == "CAMERA") {
        st.cameraMode = "route";
      } else if (c == "2D" || c == "3D") {
        s->setFlatView(c == "2D");
        st.flatView = c == "2D";
      } else if (c == "AXES" || c == "INITIAL") {
        Action a;
        a.kind = ActionKind::SetScreenAxes;
        const DimSpec& d = s->variant().dims;
        a.text = c == "INITIAL" ? std::string("initial") : d.name(0) + "," + d.name(1);
        a.gridVertical = c == "AXES";
        (void)s->apply(a);
      }
      shell.applySettings();
      shell.advanceTutorial(0.0f);
      return tutorStatus(shell);
    }
    if (sub == "hint") {
      t.requestHint(*s);
      // A game's HINT is a search on a worker; the frame loop would poll it, a console
      // line (and a capture) waits for the answer so the board shows it (60 s at most: a
      // Debug level-3 search takes about 40 s on lavapipe machines).
      for (int i = 0; i < 30000 && s->hintSearching(); ++i) {
        shell.advanceTutorial(0.0f);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
      shell.advanceTutorial(0.0f);
      return tutorStatus(shell);
    }
    const io::TutorialStep* step = t.currentStep();
    if (step == nullptr) return "no lesson is running";
    if (sub == "solve" && step->goal == io::TutorGoal::Play) {
      // A game is "solved" by playing it: the player's moves are a level-1 search's
      // choices, the computer answers, until the lesson completes (or the game ends).
      const int level = s->hintLevel();
      s->setHintLevel(1);
      for (int i = 0; i < 80 && t.phase() == TutorPhase::Playing &&
                      s->game().result() == GameResult::InProgress;
           ++i) {
        s->startHintSearch(1);
        const std::optional<Move> pick = s->finishHintSearch();
        if (!pick) break;
        tutorClicks(shell, pick->from, pick->to);
        s->finishEngineMove();
        while (s->advanceAnimation(1.0f)) {
        }
        shell.advanceTutorial(0.0f);
      }
      s->setHintLevel(level);
      return tutorStatus(shell);
    }
    if (sub == "solve") {
      const auto goal = goalMoves(s->game(), *step);
      if (goal.empty()) return "this step is not a move: press its control";
      tutorClicks(shell, goal.front().from, goal.front().to, w.size() > 2 && w[2] == "live");
      return tutorStatus(shell);
    }
    const auto goal = goalMoves(s->game(), *step);
    for (const Move& m : s->game().legalMoves()) {
      const bool isGoal = std::any_of(goal.begin(), goal.end(), [&](const Move& g) {
        return g.from == m.from && g.to == m.to;
      });
      if (!isGoal) {
        tutorClicks(shell, m.from, m.to);
        return tutorStatus(shell);
      }
    }
    return "every legal move meets the goal";
  }
  return usage;
}

std::string execute(Shell& shell, const std::string& line, const io::LabDoc* lab) {
  const std::vector<std::string> w = words(line);
  if (w.empty()) return {};
  const std::string& cmd = w[0];
  Session* session = shell.session();
  const auto needGame = [&]() -> std::string {
    return session == nullptr ? "no game is running: use 'load <variant>'"
                              : std::string{};
  };

  if (cmd == "help" || cmd == "?") return DebugConsole::help();

  if (cmd == "tutorial") return tutorialCommand(shell, w);

  if (cmd == "dev" || cmd == "post" || cmd == "lab" || cmd == "projector" ||
      cmd == "glass" || cmd == "implant" || cmd == "heartbeat" || cmd == "living" ||
      cmd == "tremor" || cmd == "wander" || cmd == "figurines") {
    if (w.size() > 2 || (w.size() == 2 && w[1] != "on" && w[1] != "off"))
      return "usage: " + cmd + " [on|off]";
    bool& enabled = cmd == "living"      ? shell.settings().livingVision
                    : cmd == "tremor"    ? shell.settings().tremor
                    : cmd == "wander"    ? shell.settings().gazeWander
                    : cmd == "implant"   ? shell.settings().implantFx
                    : cmd == "heartbeat" ? shell.settings().heartbeat
                    : cmd == "projector" ? shell.settings().projector
                    : cmd == "glass"     ? shell.settings().labGlass
                    : cmd == "lab"       ? shell.settings().labScene
                    : cmd == "figurines" ? shell.settings().figurines
                    : cmd == "dev"       ? shell.settings().devOverlay
                                         : shell.settings().postProcess;
    enabled = w.size() == 1 ? !enabled : w[1] == "on";
    const std::string label =
        cmd == "living" || cmd == "tremor" || cmd == "wander" || cmd == "figurines"
            ? cmd + " "
        : cmd == "implant"   ? "implant "
        : cmd == "heartbeat" ? "heartbeat "
        : cmd == "projector" ? "projector "
        : cmd == "glass"     ? "lab glass "
        : cmd == "lab"       ? "lab "
        : cmd == "dev"       ? "dev overlay: "
                             : "post processing: ";
    return label + (enabled ? "on" : "off");
  }

  if (cmd == "adjacent") {
    // M22.2 the tiled view: on, off, or its status. M26.1 draws one ring, so there is no
    // ring count to ask for.
    auto& s = shell.settings();
    if (w.size() > 2) return "usage: adjacent [on|off|status]";
    const bool wasOn = s.showAdjacent;
    if (w.size() == 1) {
      s.showAdjacent = !s.showAdjacent;
    } else if (w[1] == "on" || w[1] == "off") {
      s.showAdjacent = w[1] == "on";
    } else if (w[1] != "status") {
      return "usage: adjacent [on|off|status]";
    }
    // M22.4: switched off, the copies leave rather than vanish (the front end eases
    // them).
    if (wasOn && !s.showAdjacent && s.adjacentFormed > 0.0f) s.adjacentLeaving = true;
    return std::string("adjacent ") + (s.showAdjacent ? "on" : "off");
  }

  if (cmd == "wake" || cmd == "handshake") {
    // M24.7: the frame loop watches these counters and replays the sequence.
    auto& s = shell.settings();
    ++(cmd == "wake" ? s.wakeReplay : s.handshakeReplay);
    return cmd + " replaying";
  }

  if (cmd == "warp" || cmd == "gaze") {
    auto& s = shell.settings();
    const auto number = [](const std::string& word) -> std::optional<float> {
      float value{};
      const auto [end, ec] =
          std::from_chars(word.data(), word.data() + word.size(), value);
      if (ec != std::errc{} || end != word.data() + word.size() || !std::isfinite(value))
        return {};
      return value;
    };
    if (cmd == "warp") {
      if (w.size() == 2 && w[1] == "default") {
        s.warpOverride.reset();
        return "warp default";
      }
      if (w.size() != 2 || !number(w[1])) return "usage: warp <k>|default";
      s.warpOverride = *number(w[1]);
      return "warp set";
    }
    if (w.size() == 1) {
      std::ostringstream out;
      out << "gaze " << s.gazeState.pointPx[0] << ' ' << s.gazeState.pointPx[1]
          << " uiFocus " << s.gazeState.uiFocus << " focus " << s.gazeState.focusDistance
          << " daydream " << s.gazeState.daydream << " target " << s.gazeTarget
          << " index " << s.gazeState.lastTarget;
      return out.str();
    }
    if (w.size() == 2 && w[1] == "off") {
      s.gazePin.reset();
      s.gazeUi = -1;
      s.gazeTarget.clear();
      return "gaze off";
    }
    if (w.size() == 2 && (w[1] == "ui" || w[1] == "room")) {
      s.gazeUi = w[1] == "ui" ? 1 : 0;
      return "gaze " + w[1];
    }
    if (w.size() == 3 && w[1] == "target") {
      if (!lab || std::none_of(lab->gaze.begin(), lab->gaze.end(),
                               [&](const auto& g) { return g.key == w[2]; }))
        return "unknown gaze target";
      s.gazeTarget = w[2];
      s.gazePin.reset();
      s.gazeUi = -1;
      return "gaze target " + w[2];
    }
    if (w.size() == 3) {
      const auto x = number(w[1]), y = number(w[2]);
      if (x && y && *x >= 0 && *x <= 1 && *y >= 0 && *y <= 1) {
        s.gazePin = view::Vec2f{*x, *y};
        s.gazeTarget.clear();
        return "gaze pinned";
      }
    }
    return "usage: gaze [<x> <y>|off|ui|room|target <key>]";
  }

  if (cmd == "lights") {
    if (w.size() != 1) return "usage: lights";
    if (!lab) return "lab is off";
    std::ostringstream out;
    for (const auto& l : lab->lights) {
      if (out.tellp() > 0) out << '\n';
      out << l.name << (l.kind == io::LabLight::Kind::Spot ? " spot (" : " point (")
          << std::fixed << std::setprecision(2) << l.pos[0] << ", " << l.pos[1] << ", "
          << l.pos[2] << ") r " << std::setprecision(1) << l.radius << " m  i "
          << std::setprecision(2) << l.intensity << "  " << l.group;
    }
    return out.str();
  }
  if (cmd == "load") {
    if (w.size() < 2) return "usage: load <variant>";
    const auto ok = shell.startGame(w[1]);
    return ok.has_value() ? "started " + w[1] : ok.error().format();
  }
  if (cmd == "transition") {
    // Preview a screen move (M23.11 section 6), as `goto` but played from `<from>`.
    static const std::pair<const char*, Screen> kMoves[]{
        {"menu", Screen::MainMenu},    {"game", Screen::Game},
        {"paused", Screen::Paused},    {"newgame", Screen::NewGame},
        {"watch", Screen::Watch},      {"settings", Screen::Settings},
        {"quit", Screen::QuitConfirm}, {"welcome", Screen::Welcome},
        {"info", Screen::GameInfo},    {"pieces", Screen::PieceMoves}};
    const auto find = [&](const std::string& name) -> std::optional<Screen> {
      for (const auto& [n, screen] : kMoves)
        if (name == n) return screen;
      return std::nullopt;
    };
    const auto from = w.size() > 2 ? find(w[1]) : std::nullopt;
    const auto to = w.size() > 2 ? find(w[2]) : std::nullopt;
    if (!from || !to)
      return "usage: transition "
             "menu|newgame|watch|settings|quit|welcome|info|pieces|game|paused <to>";
    if ((*from == Screen::Game || *from == Screen::Paused || *to == Screen::Game ||
         *to == Screen::Paused) &&
        !shell.hasGame())
      return "no game loaded";
    shell.previewTransition(*from, *to);
    return "transition " + w[1] + " -> " + w[2];
  }
  if (cmd == "goto") {
    if (w.size() < 2) return "usage: goto menu|game|paused|settings|editor|newgame";
    static const std::pair<const char*, Screen> kScreens[]{
        {"menu", Screen::MainMenu},  {"game", Screen::Game},
        {"paused", Screen::Paused},  {"settings", Screen::Settings},
        {"editor", Screen::Editor},  {"newgame", Screen::NewGame},
        {"welcome", Screen::Welcome}};
    for (const auto& [name, screen] : kScreens) {
      if (w[1] == name) {
        shell.go(screen);
        return std::string("now on ") + name;
      }
    }
    return "no such screen: " + w[1];
  }
  if (cmd == "get" || cmd == "set") {
    const std::string text = settingsText(shell.settings());
    std::string key = w.size() > 1 ? w[1] : std::string{};
    if (key == "guiScaleAuto") key = "gui_scale_auto";
    if (key == "livingVision") key = "living_vision";
    if (key == "implantFx") key = "implant_fx";
    if (key == "wakeOnLaunch") key = "wake_on_launch";
    if (key == "labScene") key = "lab_scene";
    if (key == "labGlass") key = "lab_glass";
    if (key == "hudFraming") key = "hud_framing";
    if (key == "guiScale") key = "gui_scale";
    if (key == "devOverlay") key = "dev_overlay";
    if (key == "postProcess") key = "post_process";
    if (key == "bloomScale") key = "bloom_scale";
    if (key == "roomLight") key = "room_light";
    if (key == "presentationIntensity") key = "presentation_intensity";
    if (cmd == "get") {
      if (w.size() < 2) return text;
      std::istringstream in(text);
      std::string l;
      while (std::getline(in, l)) {
        if (l.rfind(key + " =", 0) == 0) return l;
      }
      return "no setting called " + w[1];
    }
    if (w.size() < 3) return "usage: set <setting> <value>";
    // Change it the way the file would: the old text, the new line after it (later lines
    // win), read back through the settings loader.
    const auto path = std::filesystem::temp_directory_path() / "chessbox-debug-set.conf";
    {
      std::ofstream out(path, std::ios::trunc);
      out << text << '\n' << key << " = " << rest(rest(line)) << '\n';
    }
    shell.settings() = Settings::load(path);
    return w[1] + " is now " + rest(rest(line));
  }

  if (const std::string none = needGame(); !none.empty()) return none;
  const VariantSpec& v = session->variant();
  const Game& game = session->game();
  const Position& pos = game.position();

  if (cmd == "seamhover") {
    if (w.size() != 2) return "usage: seamhover <axis>|off";
    if (w[1] == "off") {
      session->setSeamHoverPin(std::nullopt);
      return "seam highlight off";
    }
    const auto legend = view::seamLegend(session->seams(), session->viewConfig(), v.dims);
    std::string axes;
    for (const auto& entry : legend) {
      if (entry.axis == w[1]) {
        session->setSeamHoverPin(entry.screenAxis);
        return "highlighting " + entry.axis + " edges";
      }
      if (!axes.empty()) axes += ", ";
      axes += entry.axis;
    }
    return "no glued axis named " + w[1] + "; this board has: " + axes;
  }

  if (cmd == "info") {
    std::ostringstream out;
    out << v.name << ": " << static_cast<int>(v.dims.dims()) << " axes, "
        << v.dims.cellCount() << " cells, " << v.pieces.size() - 1 << " pieces, id "
        << v.variantId() << "\n";
    out << "mark tags:";
    for (const auto& t : v.markTags) out << ' ' << t.name << (t.blocks ? "(blocks)" : "");
    out << "\ncompound moves: " << v.compounds.size()
        << ", castle templates: " << v.castles.size()
        << ", directions: " << v.dirTable.size() << "\n";
    for (std::size_t i = 1; i < v.pieces.size(); ++i) {
      const PieceTypeDef& p = v.pieces[i];
      out << "  " << p.symbol << ' ' << p.name << (p.royal ? " (royal)" : "")
          << (p.tracksMoved ? " [tracks moved]" : "") << ": " << p.atoms.size()
          << " moves\n";
      for (const MoveAtom& a : p.atoms) out << "      " << a.toString() << '\n';
    }
    return out.str();
  }
  if (cmd == "result") {
    if (w.size() != 1) return "usage: result";
    return session->showResult() ? "result panel opened" : "the game is not decided";
  }
  if (cmd == "review") {
    if (w.size() > 2) return "usage: review [<ply>|off]";
    Action a;
    a.kind = w.size() == 1   ? ActionKind::ReviewStart
             : w[1] == "off" ? ActionKind::ReviewEnd
                             : ActionKind::ReviewJump;
    if (w.size() == 2 && w[1] != "off") a.text = w[1];
    if (auto ok = session->apply(a); !ok.has_value()) return ok.error().message;
    if (const auto ply = session->reviewPly())
      return "reviewing ply " + std::to_string(*ply) + " of " +
             std::to_string(game.plyCount());
    return "review off";
  }
  if (cmd == "fen") return toFen(pos);
  if (cmd == "hash") {
    std::ostringstream out;
    out << "hash " << pos.hash() << " (recomputed " << pos.computeHash() << ")"
        << (pos.hash() == pos.computeHash() ? " ok" : " MISMATCH");
    return out.str();
  }
  if (cmd == "setfen") {
    const std::string fen = rest(line);
    if (fen.empty()) return "usage: setfen <fen>";
    const auto ok = session->loadFen(fen);
    return ok.has_value() ? "position set" : ok.error().format();
  }
  if (cmd == "moves") {
    std::ostringstream out;
    const auto& legal = game.legalMoves();
    out << legal.size() << " legal moves\n";
    for (const Move& m : legal) {
      out << "  " << moveText(v, m);
      if (m.isCapture()) out << " x" << cellText(v, m.captureCell);
      if (m.isCastle()) out << " castle";
      out << '\n';
    }
    return out.str();
  }
  if (cmd == "play") {
    if (w.size() < 2) return "usage: play <move>";
    const auto ok = session->playMoveText(w[1]);
    return ok.has_value() ? "played " + w[1] : ok.error().format();
  }
  if (cmd == "boot") {
    session->requestBoot();  // the front end stamps it on its next frame
    return "booting the board";
  }
  if (cmd == "ripple") {
    // The check ripple from a cell (default: the side to move's royal), game untouched.
    CellId from = pos.findRoyal(pos.sideToMove());
    if (w.size() > 1) {
      const auto cell = parseCell(v.dims, w[1]);
      if (!cell.has_value()) return cell.error().format();
      from = *cell;
    }
    if (from == kInvalidCell) return "no royal piece to ripple from; give a cell";
    session->requestRipple(from);
    return "rippling from " + cellText(v, from);
  }
  if (cmd == "hudfx") {
    // Preview the live HUD feedback (M23.11 section 4); the game is not touched.
    const std::string what = w.size() > 1 ? w[1] : "all";
    if (what == "think" || what == "thinking") {
      session->setThinkingPreview(!session->thinkingShown());
      return session->thinkingShown() ? "thinking shown" : "thinking hidden";
    }
    if (what != "turn" && what != "move" && what != "all")
      return "usage: hudfx [turn|move|think|all]";
    if (what != "move") session->requestTurnFlip();
    if (what != "turn") session->requestMoveFx();
    return "hud feedback: " + what;
  }
  if (cmd == "endfx") {
    // Preview the game-end power-down (or clear it) without changing the game.
    if (w.size() < 2) return "usage: endfx win|draw|off [white|black]";
    if (w[1] == "off") {
      session->requestEndFx(std::nullopt);
      return "end effect cleared";
    }
    if (w[1] != "win" && w[1] != "draw") return "usage: endfx win|draw|off [white|black]";
    view::EndFx fx;
    fx.kind = w[1] == "draw" ? view::EndKind::Draw : view::EndKind::Decisive;
    fx.loser =
        w.size() > 2 && (w[2] == "black" || w[2] == "b") ? Color::Black : Color::White;
    fx.origin = pos.findRoyal(fx.loser);
    if (fx.origin == kInvalidCell) fx.origin = 0;
    fx.mated =
        fx.kind == view::EndKind::Decisive && pos.findRoyal(fx.loser) != kInvalidCell;
    session->requestEndFx(fx);
    return std::string("previewing ") + (w[1] == "draw" ? "a draw" : "a win over ") +
           (w[1] == "draw" ? "" : (fx.loser == Color::White ? "white" : "black"));
  }
  if (cmd == "undo" || cmd == "reset") {
    Action a;
    a.kind = cmd == "undo" ? ActionKind::Undo : ActionKind::Reset;
    const auto ok = session->apply(a);
    return ok.has_value() ? "ok" : ok.error().format();
  }
  if (cmd == "script") {
    const auto ok = session->applyScript(rest(line));
    return ok.has_value() ? "ok" : ok.error().format();
  }
  if (cmd == "perft" || cmd == "divide") {
    const auto depth = w.size() > 1 ? asInt(w[1]) : std::nullopt;
    if (!depth || *depth < 1 || *depth > 8) return "usage: " + cmd + " <depth 1..8>";
    return perftLines(v, pos, *depth, cmd == "divide");
  }
  if (cmd == "marks") {
    std::ostringstream out;
    if (pos.marks().empty()) return "no marks";
    for (const Mark& m : pos.marks()) {
      out << v.markTags[m.tag].name << " at " << cellText(v, m.cell) << ", "
          << (m.ttl == 0 ? std::string("forever") : std::to_string(m.ttl) + " plies left")
          << ", left by " << (m.owner == 0 ? "white" : "black");
      if (m.victim != kInvalidCell) out << ", exposes " << cellText(v, m.victim);
      out << '\n';
    }
    return out.str();
  }
  if (cmd == "unmoved") {
    std::ostringstream out;
    int n = 0;
    for (CellId c = 0; c < v.dims.cellCount(); ++c) {
      const Piece p = pos.at(c);
      if (p.empty() || !v.pieces[p.type].tracksMoved) continue;
      out << cellText(v, c) << ' ' << v.pieces[p.type].name
          << (p.hasMoved() ? " moved" : " unmoved") << '\n';
      ++n;
    }
    return n == 0 ? std::string("no piece type here tracks whether it has moved")
                  : out.str();
  }
  if (cmd == "attacked") {
    if (w.size() < 2) return "usage: attacked <cell>";
    const auto cell = parseCell(v.dims, w[1]);
    if (!cell.has_value()) return cell.error().format();
    const MoveGen gen(v);
    const Color other = opponent(pos.sideToMove());
    return std::string(w[1]) +
           (gen.isAttacked(pos, *cell, other) ? " is attacked by "
                                              : " is not attacked by ") +
           (other == Color::White ? "white" : "black");
  }
  if (cmd == "place" || cmd == "remove" || cmd == "side") {
    Position p = pos;
    if (cmd == "side") {
      if (w.size() < 2 || (w[1] != "w" && w[1] != "b")) return "usage: side w|b";
      p.setSideToMove(w[1] == "w" ? Color::White : Color::Black);
    } else {
      if (w.size() < (cmd == "place" ? 3u : 2u))
        return "usage: place <cell> <symbol> | remove <cell>";
      const auto cell = parseCell(v.dims, w[1]);
      if (!cell.has_value()) return cell.error().format();
      if (cmd == "remove") {
        p.removeAt(*cell);
      } else {
        const char sym = w[2][0];
        const PieceTypeId type =
            v.findPieceBySymbol(static_cast<char>(std::toupper(sym)));
        if (type == kNoPiece) return "no piece has the symbol " + w[2];
        p.place(*cell, type,
                std::isupper(static_cast<unsigned char>(sym)) != 0 ? Color::White
                                                                   : Color::Black);
      }
    }
    const auto ok = session->loadFen(toFen(p));
    return ok.has_value() ? toFen(p) : ok.error().format();
  }
  if (cmd == "moveset") {
    const std::string text = rest(line);
    if (text.empty())
      return "usage: moveset <text>, e.g. moveset U r in 1..D : [1 x r]^k";
    std::vector<std::string> axes;
    for (std::size_t i = 0; i < v.dims.dims(); ++i) axes.push_back(v.dims.name(i));
    MovesetContext ctx;
    ctx.dims = v.dims.dims();
    ctx.axisNames = axes;
    ctx.orientAxis = v.orientationAxis;
    for (std::size_t i = 1; i < v.markTags.size(); ++i)
      ctx.markTags.push_back(v.markTags[i].name);
    ctx.lookup = [](std::string_view n) { return libraryMoveset(n); };
    const auto atoms = evalMoveset(text, ctx);
    if (!atoms.has_value()) return atoms.error().format();
    std::ostringstream out;
    std::size_t dirs = 0;
    for (const MoveAtom& a : *atoms) {
      const auto d = expandAtomFor(a, v.dims.dims(), v.orientationAxis, Color::White);
      dirs += d.size();
      out << "  " << a.toString() << " -> " << d.size() << " directions\n";
    }
    out << atoms->size() << " moves, " << dirs << " directions on this board";
    return out.str();
  }
  if (cmd == "expr") {
    const std::string text = rest(line);
    if (text.empty()) return "usage: expr <rule expression>, e.g. expr (is_empty e4)";
    const auto parsed = parseRuleExpr(v, text);
    if (!parsed.has_value()) return parsed.error().format();
    Position copy = pos;
    const MoveGen gen(v);
    rules::RuleEnv env;
    env.pos = &copy;
    env.mover = pos.sideToMove();
    env.isAttacked = [&](CellId c, Color by) { return gen.isAttacked(copy, c, by); };
    const rules::RuleEngine engine{rules::RuleSet{}};
    std::size_t steps = 0;
    return std::to_string(engine.eval(*parsed, env, steps));
  }
  return "unknown command '" + cmd + "' - try help";
}

}  // namespace

std::string DebugConsole::help() {
  return "load <variant>            start a variant\n"
         "goto <screen>            menu game paused settings editor newgame welcome\n"
         "transition <from> <to>   preview a screen move: "
         "menu|newgame|watch|settings|quit|welcome|info|pieces|game|paused\n"
         "get [<setting>]          show settings; set <setting> <value> changes one\n"
         "dev [on|off]             developer overlay; no argument toggles it\n"
         "post [on|off]            post processing; toggles if omitted; floor dither "
         "stays on in both paths\n"
         "set guiScaleAuto true|false  automatic interface scale; guiScale is its "
         "multiplier\n"
         "set roomLight 0..2       practical room-light gain (machine lights unchanged)\n"
         "station <name>|off  pin the lab camera to a station\n"
         "salience <focus>|off  pin a lab object salience glow\n"
         "lights       list the active lab lights (no game needed)\n"
         "projector [on|off] toggle the bench/wall hologram (also get/set projector)\n"
         "glass [on|off] lab glass see-through or opaque (also get/set lab_glass)\n"
         "implant [on|off] toggle neural perception on all lab screens (also get/set "
         "implantFx)\n"
         "heartbeat [on|off] toggle the glow-only implant double pulse (60-110 BPM, game "
         "tension)\n"
         "living [on|off] living vision: lens warp, gaze, focus (M24.4c)\n"
         "tremor [on|off], wander [on|off] micro-tremor and the 10 s idle daydream "
         "(M24.4d)\n"
         "gaze [<x> <y>|off|ui|room|target <key>] show or pin the gaze\n"
         "warp <k>|default override the lens warp strength\n"
         "wake        replay the launch waking-up sequence: eyelids, blinks, handshake "
         "(M24.7)\n"
         "handshake    replay only the implant handshake (set wakeOnLaunch false to skip "
         "it)\n"
         "lab [on|off]  toggle the lab room (also get/set labScene); default on, "
         "captures "
         "off; off brings back the flat menu backdrop (field, decoration, overture)\n"
         "figurines [on|off]  the generated piece bodies of assets/pieces (M28); off "
         "draws the old primitive archetypes (also get/set figurines)\n"
         "lod [auto|software|gpu|full|status]  pin the piece level-of-detail profile "
         "(M28b; run-only): software is lavapipe's thresholds, gpu a GPU's, full every "
         "piece as authored; auto lets the device decide; status reports\n"
         "deploy | stow  replay the current game's slab deploy / stow in the lab\n"
         "focus <0..1>|auto  pin the room-light focus level during a lab game\n"
         "rig          lab scale, carriage groups and racks, slab poses, light bridges\n"
         "relayout     replay the lab game's last layout change (the carriages move)\n"
         "bridges on|off  light bridges between glued slabs that cannot touch "
         "(default on)\n"
         "wallfade on|off  fade walls between the eye and the board (default on)\n"
         "skin on|off  the lab game's flexible skin: squares bend into the shape "
         "(default "
         "on)\n"
         "stretch      min/max cell stretch (u, v), pass-through count and skin blend\n"
         "latch <axis>  flash the seam latch on axis 0 (files) or 1 (ranks)\n"
         "vr on|off|auto|status  the neural VR: more slabs than the rack's 8 bays go "
         "into the implant's space; on/off pin it, auto counts again\n"
         "set hudFraming true|false  frame inside the HUD (false restores the full "
         "camera frame)\n"
         "boot                     replay the board's power-on sequence\n"
         "ripple [<cell>]          play the check ripple from a cell (default: the "
         "royal)\n"
         "seamhover <axis>|off     pin the seam-legend highlight on one axis\n"
         "adjacent [on|off|status]  the tiled view: neighbours through glued edges, "
         "arriving from far out\n"
         "script hover <cell> copy <u> <v>  mark a cell and the tiled copy under the "
         "pointer; set adjacent_pick false ignores copies\n"
         "result                     show the decided game result now\n"
         "review [<ply>|off]       browse the game's history (no ply: the end); off "
         "leaves\n"
         "hudfx [turn|move|think|all]  preview the HUD turn flip, new ledger row, or "
         "toggle the thinking indicator\n"
         "tutorial [start <n|id>|card <n|id>|row <variant>|hint|solve [live]|wrong|press|skip|"
         "next|progress reset|off]\n"
         "                           the lessons: status; start one; raise the hint; "
         "play the first\n"
         "                           goal move or the first wrong move by clicks; skip; "
         "next; forget\n"
         "                           progress; leave the course\n"
         "endfx win|draw|off [<side>]  preview power-down: LEDs hold by ~9 s, pieces "
         "shut down\n"
         "                           one by one, winner's king last; standby alone by "
         "~12-14 s\n"
         "                           (more for big armies); off clears it\n"
         "info                     variant summary: pieces, moves, marks, compounds\n"
         "fen | setfen <fen>       show or replace the position\n"
         "place <cell> <symbol>    put a piece (Q white, q black); remove <cell>; side "
         "w|b\n"
         "moves | play <move>      list legal moves; play one (e2e4)\n"
         "undo | reset | script <t>  take back, restart, or run click scripts\n"
         "script orbit <dx> <dy>   orbit in radians (also --script for floor-glow "
         "captures)\n"
         "script axes <a,b>|default|initial  re-aim the view; initial is the start view "
         "(INITIAL button)\n"
         "perft <n> | divide <n>   count nodes\n"
         "hash                     position hash and its recomputation\n"
         "marks | unmoved          marks on the board; which pieces have moved\n"
         "attacked <cell>          is the cell attacked by the side not to move\n"
         "moveset <text>           evaluate moveset text on this board\n"
         "expr <s-expression>      evaluate a rule expression on the position\n"
         "clear                    empty the scrollback";
}

std::string DebugConsole::run(Shell& shell, std::string_view line) {
  const std::string text(line);
  if (words(text).empty()) return {};
  const auto args = words(text);
  if (args[0] == "deploy" || args[0] == "stow" || args[0] == "focus" ||
      args[0] == "rig" || args[0] == "wallfade" || args[0] == "skin" ||
      args[0] == "stretch" || args[0] == "latch" || args[0] == "relayout" ||
      args[0] == "bridges" || args[0] == "vr" || args[0] == "lod") {
    std::string result;
    const auto& cmd = args[0];
    if (cmd == "deploy" || cmd == "stow") {
      // Replay the lab's game move for the current game (M24.5).
      if (args.size() != 1)
        result = "usage: " + cmd;
      else if (!labDoc_)
        result = "lab is off";
      else if (!shell.hasGame())
        result = "no game loaded";
      else {
        if (cmd == "deploy")
          shell.previewTransition(Screen::MainMenu, Screen::Game);
        else
          shell.previewTransition(Screen::Game, Screen::MainMenu);
        result = cmd;
      }
    } else if (cmd == "focus") {
      float level = -1;
      if (args.size() == 2 && args[1] == "auto") {
        focusPin_.reset();
        result = "focus auto";
      } else if (args.size() == 2 && std::sscanf(args[1].c_str(), "%f", &level) == 1 &&
                 level >= 0 && level <= 1) {
        focusPin_ = level;
        char buf[32];
        std::snprintf(buf, sizeof(buf), "focus %.2f", static_cast<double>(level));
        result = buf;
      } else {
        result = "usage: focus <0..1>|auto";
      }
    } else if (cmd == "skin") {
      if (args.size() != 2 || (args[1] != "on" && args[1] != "off"))
        result = "usage: skin on|off";
      else {
        skin_ = args[1] == "on";
        result = "skin " + args[1];
      }
    } else if (cmd == "latch") {
      if (args.size() != 2 || (args[1] != "0" && args[1] != "1"))
        result = "usage: latch <axis>  (0 files, 1 ranks)";
      else {
        latch_ = args[1] == "1" ? 1 : 0;
        result = "latch " + args[1];
      }
    } else if (cmd == "stretch") {
      const std::string report = skinReport_ ? skinReport_() : std::string{};
      result = args.size() != 1 ? "usage: stretch"
               : report.empty() ? "no skinned shape in the lab"
                                : report;
    } else if (cmd == "bridges") {
      if (args.size() != 2 || (args[1] != "on" && args[1] != "off"))
        result = "usage: bridges on|off";
      else {
        bridges_ = args[1] == "on";
        result = "bridges " + args[1];
      }
    } else if (cmd == "relayout") {
      if (args.size() != 1)
        result = "usage: relayout";
      else if (!rigReport_ || rigReport_().empty())
        result = "no game in the lab";
      else {
        relayout_ = true;
        result = "relayout";
      }
    } else if (cmd == "vr") {
      if (args.size() == 1 || (args.size() == 2 && args[1] == "status")) {
        const std::string report = vrReport_ ? vrReport_() : std::string{};
        result = report.empty() ? "no game in the lab" : report;
      } else if (args.size() == 2 && (args[1] == "on" || args[1] == "off")) {
        vrPin_ = args[1] == "on";
        result = "vr " + args[1];
      } else if (args.size() == 2 && args[1] == "auto") {
        vrPin_.reset();
        result = "vr auto";
      } else {
        result = "usage: vr on|off|auto|status";
      }
    } else if (cmd == "lod") {
      // M28b: the piece level-of-detail profile, run-only like `vr`.
      if (args.size() == 1 || (args.size() == 2 && args[1] == "status")) {
        const std::string report = lodReport_ ? lodReport_() : std::string{};
        result = report.empty() ? "no renderer" : report;
      } else if (args.size() == 2 && args[1] == "auto") {
        lodPin_.clear();
        result = "lod auto";
      } else if (args.size() == 2 &&
                 (args[1] == "software" || args[1] == "gpu" || args[1] == "full")) {
        lodPin_ = args[1];
        result = "lod " + args[1];
      } else {
        result = "usage: lod [auto|software|gpu|full|status]";
      }
    } else if (cmd == "wallfade") {
      if (args.size() != 2 || (args[1] != "on" && args[1] != "off"))
        result = "usage: wallfade on|off";
      else {
        wallFade_ = args[1] == "on";
        result = "wallfade " + args[1];
      }
    } else {
      const std::string report = rigReport_ ? rigReport_() : std::string{};
      result = args.size() != 1 ? "usage: rig"
               : report.empty() ? "no game in the lab"
                                : report;
    }
    history_.push_back(text);
    log_.push_back("> " + text);
    log_.push_back(result);
    return result;
  }
  if (args[0] == "station" || args[0] == "salience") {
    const bool station = args[0] == "station";
    auto& pin = station ? stationPin_ : saliencePin_;
    std::string result;
    if (args.size() != 2)
      result = "usage: " + args[0] + " <name>|off";
    else if (args[1] == "off") {
      pin.clear();
      result = args[0] + " off";
    } else if (!labDoc_)
      result = "lab is off";
    else if (station && !labDoc_->station(args[1]))
      result = "unknown lab station: " + args[1];
    else {
      pin = args[1];
      result = args[0] + " " + pin;
    }
    history_.push_back(text);
    log_.push_back("> " + text);
    log_.push_back(result);
    return result;
  }
  history_.push_back(text);
  log_.push_back("> " + text);
  std::string out =
      words(text)[0] == "clear" ? std::string{} : execute(shell, text, labDoc_);
  if (words(text)[0] == "clear") log_.clear();
  std::istringstream lines(out);
  std::string l;
  while (std::getline(lines, l)) log_.push_back(l);
  return out;
}

}  // namespace cb::app
