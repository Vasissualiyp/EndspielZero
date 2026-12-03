# SPDX-License-Identifier: GPL-3.0-or-later
#
# Presentation, not engine: this is the first layer allowed to use floating point,
# because world-space positions are inherently continuous. The arch test's no-float
# rule covers the core layers only, and that boundary is the point.
cb_layer(endspielzero_view LEVEL 60
  SOURCES layout.cpp snapshot.cpp camera.cpp rig_move.cpp rig_deploy.cpp robot.cpp light_bridge.cpp seams.cpp adjacent.cpp move_anim.cpp move_camera.cpp
  implant_fx.cpp living_vision.cpp board_boot.cpp cell_distances.cpp check_ripple.cpp game_end_fx.cpp hud_fx.cpp wake.cpp neural_vr.cpp
  DEPS endspielzero_position)
