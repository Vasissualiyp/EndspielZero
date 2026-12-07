// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
#include "base/result.hpp"
#include "view/theme.hpp"
namespace cb::io {
/// The kit's shapes in `render::LabShape`'s order (the slab batch follows them). M32 added
/// the round three: sphere, taper (a frustum) and torus.
enum class LabMesh : std::uint8_t { Box, Bevel, Cylinder, Sphere, Taper, Torus, Slab, File };
enum class LabMaterial : std::uint8_t { Matte, Metal, Glass, Glow, Hologram, Led, Sky };
struct LabPart {
  std::string name;
  LabMesh mesh{LabMesh::Box};
  std::filesystem::path file;
  std::optional<LabMesh> fallback;
  std::array<float, 3> pos{}, size{}, rot{};
  LabMaterial material{LabMaterial::Matte};
  view::Rgba color{view::Rgba::hex(0x808080)};
  float ao{0};
  std::string focus;
  std::string group{"room"};
};
struct LabLight {
  std::string name;
  enum class Kind : std::uint8_t { Point, Spot } kind{Kind::Point};
  std::array<float, 3> pos{}, dir{0, 0, -1};
  float cone{30}, soft{10};
  view::Rgba color{};
  float intensity{1}, radius{1};
  std::string group{"room"};
};
struct LabStation {
  std::string name;
  std::array<float, 3> target{};
  float distance{1}, yaw{0}, pitch{0}, fov{50};
};
struct LabGaze {
  std::string key;
  std::array<float, 3> at{};
  float weight{0};
};
/// The gantry's deployment volume (M24.5), in metres: where slabs can hang.
struct LabDeploy {
  std::array<float, 3> min{}, max{};
  float railZ{0};        ///< top of the carrying envelope: where the lift peaks
  float mastEdgeGap{0};  ///< slab's far bezel edge to the carriage's column axis
  float yokeDrop{0};     ///< the yoke's centre below the slab's back face
  float floorZ{0};       ///< the lab floor the carriage's wheels stand on (M26.5)
  std::string slabBay;   ///< prefix of the parked stand-ins, 0..7
  /// M26.8: where the robot docks (x, y metres on the floor) and which way it faces
  /// (degrees about +Z); the dock pad, charger and the robot's folded pose stand here.
  std::array<float, 2> robotDock{1.9f, 1.1f};
  float robotHeading{180};
};
struct LabDoc {
  std::vector<LabPart> parts;
  std::vector<LabGaze> gaze;
  std::optional<LabDeploy> deploy;
  std::vector<LabLight> lights;
  std::vector<LabStation> stations;
  std::vector<std::pair<std::string, std::array<float, 3>>> anchors;
  [[nodiscard]] const LabStation* station(std::string_view name) const noexcept;
  [[nodiscard]] std::optional<std::array<float, 3>> anchor(std::string_view name) const;
};
[[nodiscard]] Result<LabDoc> parseLabDoc(std::string_view text,
                                         std::string_view sourceName);
[[nodiscard]] Result<LabDoc> loadLabDoc(const std::filesystem::path& file);
}  // namespace cb::io
