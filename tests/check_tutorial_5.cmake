# SPDX-License-Identifier: GPL-3.0-or-later
# M31.5 (lessons 7-10), with its review fixes (round 1): every claim below is a measured box on a
# capture, not a hash comparison (a hash differs for any incidental reason: the coach's own
# text changes with the rung and the step, the theme changes with the lab).
#   - lesson 7: the camera rides the twist. The same mid-move capture with the follow camera
#     turned off (`--follow off`) differs over the shape, so the framing moved;
#   - lesson 8: rung 3 turns c2 red (red minus green rises in a box on the cell);
#   - lesson 9: AXES changes the board (both captures with the coach off, so only the board can
#     differ); at rung 3 the rook and the knight, both on the stack's front rank, are lit;
#   - lesson 10: the same two boxes; lab on is the neural VR (its floor is lit where the physical
#     rig and the lab-off board are dark) and it is a different picture from both.
include("${CMAKE_CURRENT_LIST_DIR}/tutorial_common.cmake")

shot(l7settled --tutorial 7 --tutorial-step 2 --tutorial-solved --hud-framing 0)
shot(l7mid --tutorial 7 --tutorial-step 2 --tutorial-solved --move-t 0.5 --hud-framing 0)
shot(l7nocam --tutorial 7 --tutorial-step 2 --tutorial-solved --move-t 0.5 --follow off --hud-framing 0)
shot(l8r0 --tutorial 8 --hud-framing 0)
shot(l8r3 --tutorial 8 --tutorial-hint 3 --hud-framing 0)
shot(l9init --tutorial 9 --hud-framing 0 --coach 0)
shot(l9axes --tutorial 9 --tutorial-step 1 --hud-framing 0 --coach 0)
shot(l9r0 --tutorial 9 --tutorial-step 2 --hud-framing 0)
shot(l9r3 --tutorial 9 --tutorial-step 2 --tutorial-hint 3 --hud-framing 0)
shot(l10 --tutorial 10 --hud-framing 0)
shot(l10r3 --tutorial 10 --tutorial-hint 3 --hud-framing 0)
shot(l10flat --tutorial 10 --theme manifold --lab 0)
shot(l10rig --tutorial 10 --theme manifold --lab 1 --vr 0 --deploy-t 30)
shot(l10vr --tutorial 10 --theme manifold --lab 1 --vr-t 30)

# Lesson 7: with the follow camera the framing moves during the move, so the shape's whole box
# differs from the camera-off frame of the same instant, and from the settled board.
ppm_diff(l7mid l7nocam 300 200 1200 770 6 l7ride)
ppm_diff(l7mid l7settled 300 200 1200 770 6 l7move)
message(STATUS "lesson 7 mid-move, camera on vs off: ${l7ride}; vs settled: ${l7move}")
if(l7ride LESS 5000)
  message(FATAL_ERROR "lesson 7: the camera does not ride the twist (${l7ride})")
endif()
if(l7move LESS 5000)
  message(FATAL_ERROR "lesson 7: the mid-move frame equals the settled board (${l7move})")
endif()

# Lesson 8: c2 (a light square, the bishop's goal) turns red at rung 3; nothing far from the board moves.
red_rise(l8r0 l8r3 655 752 705 770 2 12 "lesson 8 c2")
ppm_diff(l8r0 l8r3 0 300 300 900 12 l8far)
if(NOT l8far EQUAL 0)
  message(FATAL_ERROR "lesson 8 rung 3 changed pixels far from the board (${l8far})")
endif()

# Lesson 9: AXES lays the boards out (both frames have no coach, so the board is all that moved).
ppm_diff(l9init l9axes 300 150 1300 1050 6 l9layout)
message(STATUS "lesson 9 after AXES vs initial, board region: ${l9layout}")
if(l9layout LESS 10000)
  message(FATAL_ERROR "lesson 9 after AXES looks like the initial layout (${l9layout})")
endif()
# The capture step in the stacked view: the rook (front rank of the bottom board) turns orange
# and the knight (front rank of the fourth board) turns red - both can be found and clicked.
red_rise(l9r0 l9r3 865 815 925 850 2 12 "lesson 9 rook")
red_rise(l9r0 l9r3 820 570 900 596 2 12 "lesson 9 knight cell")

# Lesson 10: the rook and the knight on the fronts of the first and last stacks.
red_rise(l10 l10r3 618 515 655 535 2 12 "lesson 10 rook")
red_rise(l10 l10r3 1222 880 1275 912 2 12 "lesson 10 knight cell")
# Lab on is the VR: its lucid floor lights the lower left corner (no board, no panel there),
# which the physical rig and the lab-off board leave dark; and the three pictures differ.
ppm_luma(l10vr 20 700 220 950 4 floorvr)
ppm_luma(l10rig 20 700 220 950 4 floorrig)
ppm_luma(l10flat 20 700 220 950 4 floorflat)
ppm_diff(l10vr l10rig 0 100 1920 1000 12 vrvsrig)
ppm_diff(l10vr l10flat 0 100 1920 1000 12 vrvsflat)
message(STATUS "lesson 10 corner luma: VR ${floorvr}, rig ${floorrig}, lab off ${floorflat}; VR vs rig ${vrvsrig}, vs flat ${vrvsflat}")
math(EXPR vrneed "${floorrig} + 8000")
math(EXPR vrneed2 "${floorflat} + 8000")
if(floorvr LESS vrneed OR floorvr LESS vrneed2)
  message(FATAL_ERROR "lesson 10 with the lab on is not the VR (floor ${floorvr}, rig ${floorrig}, flat ${floorflat})")
endif()
if(vrvsrig LESS 10000 OR vrvsflat LESS 10000)
  message(FATAL_ERROR "lesson 10 in the VR equals the rig or the lab-off grid")
endif()
