// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/figurines.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

#include <toml++/toml.hpp>

#include "io/model_toml.hpp"

namespace cb::io {

Result<Figurine> parseFigurine(std::string_view text, std::string_view fallbackName) {
  toml::table table;
  try {
    table = toml::parse(text);
  } catch (const toml::parse_error& e) {
    return fail(ErrorCode::ParseError,
                "figurine " + std::string(fallbackName) + ": " + std::string(e.what()));
  }
  Figurine f;
  f.name = table["name"].value_or(std::string(fallbackName));
  const auto body = bodyFromToml(table);
  if (!body.has_value()) {
    return fail(ErrorCode::ParseError, "figurine " + f.name + ": no body");
  }
  f.body = *body;
  if (auto ok = assets::validate(f.body); !ok.has_value()) {
    return fail(ErrorCode::ValidationError,
                "figurine " + f.name + ": " + ok.error().message);
  }
  return f;
}

Result<std::vector<Figurine>> loadFigurines(const std::filesystem::path& dir) {
  std::vector<Figurine> out;
  std::error_code ec;
  if (!std::filesystem::is_directory(dir, ec)) return out;
  std::vector<std::filesystem::path> files;
  for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (entry.is_regular_file() && entry.path().extension() == ".toml") {
      files.push_back(entry.path());
    }
  }
  std::sort(files.begin(), files.end());
  for (const auto& path : files) {
    std::ifstream in(path);
    if (!in) {
      return fail(ErrorCode::ParseError, "figurine: cannot read " + path.string());
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    auto f = parseFigurine(buffer.str(), path.stem().string());
    if (!f.has_value()) return fail(f.error().code, f.error().message);
    out.push_back(std::move(*f));
  }
  return out;
}

}  // namespace cb::io
