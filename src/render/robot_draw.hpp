// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <vector>

#include "render/lab_rig.hpp"

namespace cb::render {

/// M26.8: the robot's pieces for one pose, appended to the lab batches as copies of the
/// `rig.robot.*` templates. Board space; `labScale` is board units per lab unit. The
/// pieces are the same in every frame - only their poses move - so the robot is never
/// added or removed, only moved (`group` tags them for tests). M32: `seconds` is the
/// presentation clock the idle micro-motion reads (the eye's breath and the head's scan
/// while the machine sleeps; nothing else moves with it).
std::vector<RigPiece> appendRobot(InstanceSet& set, const LabScene& lab,
                                  const view::RobotPose& pose, float labScale, int group,
                                  float seconds = 0);
/// The dock's light, which the robot's own LED answers: amber while the robot sleeps on it,
/// cyan while it works. `power` is the robot's.
std::vector<RigPiece> appendDockLight(InstanceSet& set, const LabScene& lab,
                                      const view::Vec3& dock, float heading, float labScale,
                                      float power, int group);
/// A dock pad, charger post and all, for a group beyond the lab's own dock.
std::vector<RigPiece> appendDockPad(InstanceSet& set, const LabScene& lab,
                                    const view::Vec3& dock, float heading, float labScale,
                                    int group);

/// Rotation turning local +Z onto `dir`.
[[nodiscard]] std::array<float, 4> quatZTo(const view::Vec3& dir) noexcept;

}  // namespace cb::render
