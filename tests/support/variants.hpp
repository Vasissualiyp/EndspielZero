// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <filesystem>
#include <string>

#include "io/variant_toml.hpp"
#include "variant/variant.hpp"

namespace cb::test {

inline std::filesystem::path repoRoot() {
  return std::filesystem::path{CB_SOURCE_DIR};
}
inline std::filesystem::path variantPath(std::string_view name) {
  return repoRoot() / "variants" / (std::string(name) + ".toml");
}

/// A variant that is a test fixture, not a shipped one: tests/data/variants/<name>.toml.
inline std::filesystem::path fixturePath(std::string_view name) {
  return repoRoot() / "tests" / "data" / "variants" / (std::string(name) + ".toml");
}

inline VariantSpec loadFixture(std::string_view name) {
  auto v = loadVariantFile(fixturePath(name));
  if (!v.has_value()) throw std::runtime_error(v.error().format());
  return std::move(*v);
}

inline VariantSpec loadVariant(std::string_view name) {
  auto v = loadVariantFile(variantPath(name));
  if (!v.has_value()) throw std::runtime_error(v.error().format());
  return std::move(*v);
}

/// A fixture when one has that name (torus8, klein8, ...), else the shipped variant.
inline VariantSpec loadAny(std::string_view name) {
  return std::filesystem::exists(fixturePath(name)) ? loadFixture(name) : loadVariant(name);
}

}  // namespace cb::test
