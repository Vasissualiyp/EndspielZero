# SPDX-License-Identifier: GPL-3.0-or-later
# M31.7 (acceptance), the three items the reviews of M31.4-M31.6 handed over, measured on real
# captures at 1920x1080 with the coach drawn as a player sees it:
#   - lesson 5's doughnut and lesson 7's Mobius band fill more of the screen: the shape's drawn
#     extent (bright pixels in the board's region, the wireframe decoration is far dimmer) is at
#     least 450 x 400 and 500 x 350 pixels (it was about 330 x 280 and 345 x 250);
#   - lesson 9 at rung 3 lights the whole board the knight stands on, so the piece can be found
#     anywhere in the stack: the purple board appears where the fourth board is drawn;
#   - the hub with progress (the Continue row) and the main menu at 3x are captured twice
#     byte-identically and exit 0.
include("${CMAKE_CURRENT_LIST_DIR}/tutorial_common.cmake")

shot(l5shape --tutorial 5 --tutorial-step 1 --tutorial-hint 3)
shot(l7shape --tutorial 7 --tutorial-step 2 --tutorial-hint 3)
shot(l9r0 --tutorial 9 --tutorial-step 2)
shot(l9r3 --tutorial 9 --tutorial-step 2 --tutorial-hint 3)
shot(hub3 --screen welcome --ui-scale 3 --tutorial-done pick-up,mate)
shot(menu3 --screen menu --ui-scale 3)

ppm_extent(l5shape 300 200 1620 1000 6 70 w5 h5)
message(STATUS "lesson 5 shape: ${w5} x ${h5} px")
if(w5 LESS 450 OR h5 LESS 400)
  message(FATAL_ERROR "lesson 5: the doughnut is drawn too small (${w5} x ${h5})")
endif()
ppm_extent(l7shape 300 200 1620 1000 6 70 w7 h7)
message(STATUS "lesson 7 shape: ${w7} x ${h7} px")
if(w7 LESS 500 OR h7 LESS 350)
  message(FATAL_ERROR "lesson 7: the Mobius band is drawn too small (${w7} x ${h7})")
endif()

# Lesson 9: the fourth board's visible cells turn purple (blue rises over green) at rung 3.
ppm_diff(l9r0 l9r3 800 440 1140 620 4 l9board)
message(STATUS "lesson 9 rung 3 vs rung 0, the knight's board: ${l9board}")
if(l9board LESS 12000)
  message(FATAL_ERROR "lesson 9: the knight's board is not lit at rung 3 (${l9board})")
endif()
# And nothing at the far left of the screen moved.
ppm_diff(l9r0 l9r3 0 300 300 900 12 l9far)
if(NOT l9far EQUAL 0)
  message(FATAL_ERROR "lesson 9 rung 3 changed pixels far from the board (${l9far})")
endif()

# The hub differs from the main menu (two different screens), 3x: nothing crashed, both settled.
ppm_diff(hub3 menu3 1000 100 1900 1000 8 hubmenu)
if(hubmenu LESS 5000)
  message(FATAL_ERROR "the 3x hub looks like the main menu (${hubmenu})")
endif()
