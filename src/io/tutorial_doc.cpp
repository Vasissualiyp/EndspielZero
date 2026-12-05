// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/tutorial_doc.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>
#include <toml++/toml.hpp>
namespace cb::io {
bool isMoveGoal(TutorGoal g) noexcept {
  return g != TutorGoal::Press && g != TutorGoal::Play;
}
std::string_view toString(TutorGoal g) noexcept {
  switch (g) {
    case TutorGoal::Move:
      return "move";
    case TutorGoal::Capture:
      return "capture";
    case TutorGoal::Reach:
      return "reach";
    case TutorGoal::Mate:
      return "mate";
    case TutorGoal::TimeTravel:
      return "timetravel";
    case TutorGoal::Press:
      return "press";
    case TutorGoal::Play:
      return "play";
  }
  return "move";
}
namespace {
struct Reader {
  std::string context;
  [[noreturn]] void bad(const toml::node& n, const std::string& message) const {
    throw Error{ErrorCode::ValidationError, context + ": " + message,
                static_cast<int>(n.source().begin.line)};
  }
  const toml::node& need(const toml::table& t, std::string_view key) const {
    if (const auto* n = t.get(key)) return *n;
    bad(t, "missing '" + std::string(key) + "'");
  }
  void keys(const toml::table& t, std::initializer_list<std::string_view> allowed) const {
    for (const auto& [k, v] : t)
      if (std::find(allowed.begin(), allowed.end(), k.str()) == allowed.end())
        bad(v, "unknown key '" + std::string(k.str()) + "'");
  }
  std::string string(const toml::node& n, std::string_view key) const {
    auto s = n.value<std::string>();
    if (!s) bad(n, "'" + std::string(key) + "' must be a string");
    return *s;
  }
  int integer(const toml::node& n, std::string_view key) const {
    auto s = n.value<std::int64_t>();
    if (!s || *s < -1000000 || *s > 1000000)
      bad(n, "'" + std::string(key) + "' must be an integer");
    return static_cast<int>(*s);
  }
  bool boolean(const toml::node& n, std::string_view key) const {
    auto s = n.value<bool>();
    if (!s) bad(n, "'" + std::string(key) + "' must be true or false");
    return *s;
  }
  std::vector<std::string> strings(const toml::node& n, std::string_view key) const {
    const auto* a = n.as_array();
    if (!a) bad(n, "'" + std::string(key) + "' must be an array of strings");
    std::vector<std::string> out;
    for (const auto& e : *a) out.push_back(string(e, key));
    return out;
  }
  /// Characters, not bytes: a lesson text may carry a typographic dash.
  static std::size_t length(const std::string& s) {
    return static_cast<std::size_t>(std::count_if(s.begin(), s.end(), [](char c) {
      return (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    }));
  }
  static int sentences(const std::string& s) {
    int n = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
      if (s[i] != '.' && s[i] != '!' && s[i] != '?') continue;
      if (i + 1 == s.size() || s[i + 1] == ' ') ++n;
    }
    return n;
  }
  /// A prose field: required length cap and at most `maxSentences` sentences.
  std::string prose(const toml::node& n, std::string_view key, std::size_t maxLen,
                    int maxSentences) const {
    auto s = string(n, key);
    if (s.empty()) bad(n, "'" + std::string(key) + "' is empty");
    if (length(s) > maxLen)
      bad(n, "'" + std::string(key) + "' is longer than " + std::to_string(maxLen) +
                 " characters");
    if (sentences(s) > maxSentences)
      bad(n, "'" + std::string(key) + "' has more than " + std::to_string(maxSentences) +
                 " sentences");
    return s;
  }
};
const std::set<std::string_view> kControls{"ADJ",     "SHAPE", "CAMERA", "AXES",
                                           "INITIAL", "2D",    "3D"};
TutorGoal goalOf(const Reader& r, const toml::node& n) {
  const auto s = r.string(n, "goal");
  for (TutorGoal g :
       {TutorGoal::Move, TutorGoal::Capture, TutorGoal::Reach, TutorGoal::Mate,
        TutorGoal::TimeTravel, TutorGoal::Press, TutorGoal::Play})
    if (toString(g) == s) return g;
  r.bad(n, "'goal' must be move, capture, reach, mate, timetravel, press or play");
}
TutorialStep readStep(Reader& r, const toml::table& t) {
  r.keys(t, {"text", "goal", "cell", "piece", "moves", "control", "plies", "opponent",
             "hint", "seam"});
  TutorialStep s;
  s.text = r.prose(r.need(t, "text"), "text", 160, 2);
  s.goal = goalOf(r, r.need(t, "goal"));
  if (const auto* n = t.get("cell")) s.cell = r.string(*n, "cell");
  if (const auto* n = t.get("piece")) s.piece = r.string(*n, "piece");
  if (const auto* n = t.get("moves")) s.moves = r.strings(*n, "moves");
  if (const auto* n = t.get("control")) s.control = r.string(*n, "control");
  if (const auto* n = t.get("plies")) s.plies = r.integer(*n, "plies");
  if (const auto* n = t.get("opponent")) s.opponent = r.string(*n, "opponent");
  if (const auto* n = t.get("hint")) s.hint = r.prose(*n, "hint", 120, 2);
  if (const auto* n = t.get("seam")) s.seam = r.string(*n, "seam");
  switch (s.goal) {
    case TutorGoal::Capture:
    case TutorGoal::Reach:
      if (s.cell.empty())
        r.bad(t, "'cell' is needed by goal '" + std::string(toString(s.goal)) + "'");
      break;
    case TutorGoal::Move:
      if (s.moves.empty()) r.bad(t, "'moves' is needed by goal 'move'");
      break;
    case TutorGoal::Press:
      if (!kControls.contains(s.control))
        r.bad(t, "'control' must be one of ADJ, SHAPE, CAMERA, AXES, INITIAL, 2D, 3D");
      break;
    case TutorGoal::Play: {
      if (s.plies < 1 || s.plies > 400)
        r.bad(t, "'plies' must be 1..400 for goal 'play'");
      const bool ok = s.opponent.size() == 8 && s.opponent.starts_with("engine:") &&
                      s.opponent[7] >= '1' && s.opponent[7] <= '5';
      if (!ok) r.bad(t, "'opponent' must be \"engine:1\" .. \"engine:5\"");
      break;
    }
    case TutorGoal::Mate:
    case TutorGoal::TimeTravel:
      break;
  }
  return s;
}
}  // namespace
Result<TutorialLevelDoc> parseTutorialLevel(std::string_view text,
                                            std::string_view fileStem) {
  Reader r{std::string(fileStem)};
  try {
    auto root = toml::parse(text, fileStem);
    r.keys(root, {"schema", "id", "title", "idea", "variant", "start", "prelude", "terms",
                  "solved", "target_seconds", "hint_after", "view", "step"});
    if (r.need(root, "schema").value<std::int64_t>() != 1)
      r.bad(r.need(root, "schema"), "'schema' must be 1");
    TutorialLevelDoc d;
    d.id = r.string(r.need(root, "id"), "id");
    const bool idChars = !d.id.empty() && d.id.find_first_not_of(
                                              "abcdefghijklmnopqrstuvwxyz0123456789-") ==
                                              std::string::npos;
    if (!idChars) r.bad(r.need(root, "id"), "'id' must match [a-z0-9-]+");
    const std::string stem(fileStem);
    const bool prefixed = stem.size() > 3 && stem[2] == '-' &&
                          std::isdigit(static_cast<unsigned char>(stem[0])) &&
                          std::isdigit(static_cast<unsigned char>(stem[1]));
    if (!prefixed || stem.substr(3) != d.id)
      r.bad(r.need(root, "id"),
            "'id' \"" + d.id + "\" does not match the file name (NN-<id>)");
    d.title = r.string(r.need(root, "title"), "title");
    if (d.title.empty() || Reader::length(d.title) > 32)
      r.bad(r.need(root, "title"), "'title' must be 1..32 characters");
    d.idea = r.prose(r.need(root, "idea"), "idea", 90, 1);
    d.variant = r.string(r.need(root, "variant"), "variant");
    d.start = r.string(r.need(root, "start"), "start");
    if (const auto* n = root.get("prelude")) d.prelude = r.strings(*n, "prelude");
    if (const auto* n = root.get("terms")) d.terms = r.strings(*n, "terms");
    d.solved = r.prose(r.need(root, "solved"), "solved", 120, 2);
    const auto& ts = r.need(root, "target_seconds");
    d.targetSeconds = r.integer(ts, "target_seconds");
    if (d.targetSeconds < 10 || d.targetSeconds > 180)
      r.bad(ts, "'target_seconds' must be 10..180");
    if (const auto* n = root.get("hint_after")) {
      const auto* a = n->as_array();
      if (!a || a->size() != 3) r.bad(*n, "'hint_after' must be three integers");
      for (std::size_t i = 0; i < 3; ++i)
        d.hintAfter[i] = r.integer(*a->get(i), "hint_after");
      if (d.hintAfter[0] < 1 || d.hintAfter[0] >= d.hintAfter[1] ||
          d.hintAfter[1] >= d.hintAfter[2])
        r.bad(*n, "'hint_after' must be strictly increasing and positive");
    }
    if (const auto* n = root.get("view")) {
      const auto* t = n->as_table();
      if (!t) r.bad(*n, "'view' must be a table");
      r.keys(*t, {"flat", "shape", "adjacent", "camera", "axes"});
      if (const auto* v = t->get("flat")) d.view.flat = r.boolean(*v, "flat");
      if (const auto* v = t->get("shape")) d.view.shape = r.boolean(*v, "shape");
      if (const auto* v = t->get("adjacent")) d.view.adjacent = r.boolean(*v, "adjacent");
      if (const auto* v = t->get("camera")) {
        d.view.camera = r.string(*v, "camera");
        if (d.view.camera != "off" && d.view.camera != "route")
          r.bad(*v, "'camera' must be \"off\" or \"route\"");
      }
      if (const auto* v = t->get("axes")) d.view.axes = r.string(*v, "axes");
    }
    const auto* steps = root.get("step") ? root.get("step")->as_array() : nullptr;
    if (!steps || steps->empty() || steps->size() > 4)
      r.bad(steps ? static_cast<const toml::node&>(*steps)
                  : static_cast<const toml::node&>(root),
            "a lesson needs 1..4 [[step]] tables");
    for (const auto& item : *steps) {
      const auto* t = item.as_table();
      if (!t) r.bad(item, "'step' must be a table");
      d.steps.push_back(readStep(r, *t));
    }
    for (std::size_t i = 0; i < d.steps.size(); ++i) {
      const auto g = d.steps[i].goal;
      if (g == TutorGoal::Play && d.steps.size() != 1)
        r.bad(*steps, "a 'play' step must be the only step");
      if (isMoveGoal(g) && i + 1 != d.steps.size())
        r.bad(*steps,
              "step " + std::to_string(i + 1) +
                  ": only the last step may have a move goal, and only one step may");
    }
    return d;
  } catch (const Error& e) {
    return std::unexpected(e);
  } catch (const toml::parse_error& e) {
    return fail(ErrorCode::ParseError,
                std::string(fileStem) + ": " + std::string(e.description()),
                static_cast<int>(e.source().begin.line));
  }
}
std::vector<LoadedLevel> loadTutorialLevels(const std::filesystem::path& dir) {
  std::vector<std::filesystem::path> files;
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator(dir, ec))
    if (e.is_regular_file() && e.path().extension() == ".toml") files.push_back(e.path());
  std::sort(files.begin(), files.end());
  std::vector<LoadedLevel> out;
  for (const auto& f : files) {
    LoadedLevel l;
    l.file = f;
    std::ifstream in(f);
    std::ostringstream text;
    text << in.rdbuf();
    if (!in && !in.eof()) {
      l.error = f.filename().string() + ": cannot read";
    } else if (auto d = parseTutorialLevel(text.str(), f.stem().string()); d) {
      l.doc = std::move(*d);
    } else {
      l.error = d.error().format();
    }
    out.push_back(std::move(l));
  }
  return out;
}
}  // namespace cb::io
