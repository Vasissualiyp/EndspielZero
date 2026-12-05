// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/icon_set.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <set>
#include <sstream>
#include <toml++/toml.hpp>

namespace cb::io {

const IconDoc* IconSetDoc::find(std::string_view name) const noexcept {
  for (const auto& icon : icons)
    if (icon.name == name) return &icon;
  return nullptr;
}

namespace {

int lineOf(const toml::node& n) {
  return static_cast<int>(n.source().begin.line);
}

struct Reader {
  std::string context;
  [[noreturn]] void bad(const toml::node& n, const std::string& message) const {
    throw Error{ErrorCode::ValidationError, context + ": " + message, lineOf(n)};
  }
  const toml::node& need(const toml::table& t, std::string_view key) const {
    if (const auto* n = t.get(key)) return *n;
    bad(t, "missing '" + std::string(key) + "'");
  }
  std::string string(const toml::node& n) const {
    auto s = n.value<std::string>();
    if (!s) bad(n, "expected string");
    return *s;
  }
  float number(const toml::node& n) const {
    auto x = n.value<double>();
    if (!x || !std::isfinite(*x) || !std::isfinite(static_cast<float>(*x)))
      bad(n, "expected finite number");
    return static_cast<float>(*x);
  }
  void keys(const toml::table& t, std::initializer_list<std::string_view> allowed) const {
    for (const auto& [k, v] : t)
      if (std::find(allowed.begin(), allowed.end(), k.str()) == allowed.end())
        bad(v, "unknown key '" + std::string(k.str()) + "'");
  }
};

/// How many numbers each command takes. `Z` takes none.
int arity(char op) {
  switch (op) {
    case 'M':
    case 'L':
      return 2;
    case 'D':
      return 3;
    case 'Q':
      return 4;
    case 'C':
    case 'A':
      return 6;
    case 'Z':
      return 0;
    default:
      return -1;
  }
}

std::vector<IconCommand> parsePath(const Reader& r, const toml::node& node,
                                   const std::string& icon, const std::string& text) {
  std::vector<IconCommand> out;
  std::istringstream in(text);
  std::string tok;
  bool open = false;
  while (in >> tok) {
    if (tok.size() != 1 || arity(tok[0]) < 0)
      r.bad(node, "icon '" + icon + "': unknown path command '" + tok + "'");
    IconCommand c;
    c.op = tok[0];
    const int n = arity(c.op);
    for (int i = 0; i < n; ++i) {
      std::string num;
      if (!(in >> num))
        r.bad(node, "icon '" + icon + "': '" + std::string(1, c.op) + "' needs " +
                        std::to_string(n) + " numbers");
      float v = 0;
      const auto [end, ec] = std::from_chars(num.data(), num.data() + num.size(), v);
      if (ec != std::errc{} || end != num.data() + num.size() || !std::isfinite(v))
        r.bad(node, "icon '" + icon + "': '" + num + "' is not a number");
      c.v[static_cast<std::size_t>(i)] = v;
    }
    c.count = static_cast<std::uint8_t>(n);
    // A segment or a curve continues a sub-path; only a move, an arc or a dot can begin
    // one. Starting with `L 4 7` has no point to draw from, so it is refused here rather
    // than drawn from the origin.
    if ((c.op == 'L' || c.op == 'Q' || c.op == 'C') && !open)
      r.bad(node, "icon '" + icon + "': '" + std::string(1, c.op) +
                      "' before any 'M' or 'A' in \"" + text + "\"");
    if (c.op == 'M' || c.op == 'A') open = true;
    if (c.op == 'Z') open = false;
    out.push_back(c);
  }
  if (out.empty()) r.bad(node, "icon '" + icon + "': empty path");
  return out;
}

}  // namespace

Result<IconSetDoc> parseIconSet(std::string_view text, std::string_view sourceName) {
  try {
    auto root = toml::parse(text, sourceName);
    Reader r{std::string(sourceName)};
    r.keys(root, {"version", "grid", "safe", "stroke", "detail", "radius", "icon"});
    if (r.need(root, "version").value<int>() != 1)
      r.bad(r.need(root, "version"), "version must be 1");
    IconSetDoc doc;
    if (const auto* n = root.get("grid")) {
      const auto g = n->value<int>();
      if (!g || *g < 8 || *g > 256) r.bad(*n, "grid must be 8..256");
      doc.grid = *g;
    }
    if (const auto* n = root.get("safe")) doc.safe = r.number(*n);
    if (const auto* n = root.get("stroke")) doc.stroke = r.number(*n);
    if (const auto* n = root.get("detail")) doc.detail = r.number(*n);
    if (const auto* n = root.get("radius")) doc.radius = r.number(*n);
    if (doc.safe < 0 || doc.stroke <= 0 || doc.detail <= 0)
      r.bad(root, "safe must be >= 0, stroke and detail > 0");

    std::set<std::string> names;
    if (const auto* icons = root.get("icon")) {
      const auto* arr = icons->as_array();
      if (!arr) r.bad(*icons, "'icon' must be an array of tables");
      for (const auto& item : *arr) {
        const auto* t = item.as_table();
        if (!t) r.bad(item, "each icon must be a table");
        // The name first, so a misspelt `name` key reads as the missing name it is.
        IconDoc icon;
        icon.name = r.string(r.need(*t, "name"));
        if (icon.name.empty()) r.bad(r.need(*t, "name"), "an icon needs a name");
        r.keys(*t, {"name", "title", "nudge", "paths"});
        if (!names.insert(icon.name).second)
          r.bad(r.need(*t, "name"), "icon '" + icon.name + "' is defined twice");
        if (const auto* title = t->get("title")) icon.title = r.string(*title);
        if (const auto* nudge = t->get("nudge")) {
          const auto* a = nudge->as_array();
          if (!a || a->size() != 2) r.bad(*nudge, "nudge needs two numbers");
          icon.nudge = {r.number(*a->get(0)), r.number(*a->get(1))};
        }
        const auto& pathsNode = r.need(*t, "paths");
        const auto* paths = pathsNode.as_array();
        if (!paths || paths->empty())
          r.bad(pathsNode, "icon '" + icon.name + "' needs at least one path");
        for (const auto& pn : *paths) {
          const auto* pt = pn.as_table();
          if (!pt) r.bad(pn, "icon '" + icon.name + "': each path is a table");
          r.keys(*pt, {"d", "w", "fill", "when", "a"});
          IconPathDoc p;
          p.commands =
              parsePath(r, r.need(*pt, "d"), icon.name, r.string(r.need(*pt, "d")));
          if (const auto* w = pt->get("w")) {
            const auto s = r.string(*w);
            if (s == "stroke")
              p.weight = IconWeight::Stroke;
            else if (s == "detail")
              p.weight = IconWeight::Detail;
            else
              r.bad(*w, "icon '" + icon.name + "': unknown weight '" + s + "'");
          }
          if (const auto* f = pt->get("fill")) {
            const auto b = f->value<bool>();
            if (!b) r.bad(*f, "icon '" + icon.name + "': fill must be true or false");
            p.fill = *b;
          }
          if (const auto* w = pt->get("when")) {
            const auto s = r.string(*w);
            if (s == "always")
              p.when = IconWhen::Always;
            else if (s == "lit")
              p.when = IconWhen::Lit;
            else if (s == "idle")
              p.when = IconWhen::Idle;
            else
              r.bad(*w, "icon '" + icon.name + "': unknown state '" + s + "'");
          }
          if (const auto* a = pt->get("a")) {
            p.alpha = r.number(*a);
            if (p.alpha < 0 || p.alpha > 1)
              r.bad(*a, "icon '" + icon.name + "': alpha outside 0..1");
          }
          icon.paths.push_back(std::move(p));
        }
        doc.icons.push_back(std::move(icon));
      }
    }
    return doc;
  } catch (const toml::parse_error& e) {
    return fail(ErrorCode::ParseError, std::string(e.description()),
                static_cast<int>(e.source().begin.line));
  } catch (const Error& e) {
    return std::unexpected(e);
  }
}

Result<IconSetDoc> loadIconSet(const std::filesystem::path& file) {
  std::ifstream input(file);
  if (!input)
    return fail(ErrorCode::ParseError, "cannot open icon set '" + file.string() + "'");
  std::ostringstream text;
  text << input.rdbuf();
  return parseIconSet(text.str(), file.string());
}

}  // namespace cb::io
