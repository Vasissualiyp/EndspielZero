# SPDX-License-Identifier: GPL-3.0-or-later
# M31.7 (acceptance), the three items the reviews of M31.4-M31.6 handed over, measured on real
# captures at 1920x1080 with the coach drawn as a player sees it:
#   - lesson 5's doughnut and lesson 7's Mobius band fill more of the screen: the shape's drawn
#     extent (bright pixels in the board's region, the wireframe decoration is far dimmer) is at
#     least 450 x 400 and 500 x 350 pixels (it was about 330 x 280 and 345 x 250);
#   - lesson 9 at rung 3 lights the whole board the knight stands on, so the piece can be found
#     anywhere in the stack: the tint (blue over green) is measured on tiles of the fourth board;
#   - the hub with progress (the Continue row) and the main menu at 3x are captured twice
#     byte-identically and exit 0.
include("${CMAKE_CURRENT_LIST_DIR}/tutorial_common.cmake")

shot(l5shape --tutorial 5 --tutorial-step 1 --tutorial-hint 3)
shot(l7shape --tutorial 7 --tutorial-step 2 --tutorial-hint 3)
# Both with the coach off: at rung 3 the coach grows a hint line, which would reframe the stack
# and move every tile, and the rook and the knight's cell light up as well; with the same
# framing the only thing the board's other tiles gain is the tint.
shot(l9r0 --tutorial 9 --tutorial-step 2 --coach 0)
shot(l9r3 --tutorial 9 --tutorial-step 2 --tutorial-hint 3 --coach 0)
shot(card1 --tutorial-card 1)
shot(card5 --tutorial-card 5)
shot(hub3 --screen welcome --ui-scale 3 --tutorial-done pick-up,mate)
shot(menu3 --screen menu --ui-scale 3)

ppm_extent(l5shape 300 200 1620 1000 6 70 w5 h5)
message(STATUS "lesson 5 shape: ${w5} x ${h5} px")
if(w5 LESS 520 OR h5 LESS 430)
  message(FATAL_ERROR "lesson 5: the doughnut is drawn too small (${w5} x ${h5})")
endif()
ppm_extent(l7shape 300 200 1620 1000 6 70 w7 h7)
message(STATUS "lesson 7 shape: ${w7} x ${h7} px")
if(w7 LESS 700 OR h7 LESS 480)
  message(FATAL_ERROR "lesson 7: the Mobius band is drawn too small (${w7} x ${h7})")
endif()

# Lesson 9: the fourth board's visible tiles turn purple (blue rises over green) at rung 3. Two
# boxes of that board's tiles, away from the knight's red cell and the rook's orange one, are
# measured for the tint itself; a plain pixel count would also pass for the cells' own marks.
function(blue_rise a b x0 y0 x1 y1 minrise label)
  ppm_rgb(${a} ${x0} ${y0} ${x1} ${y1} 4 rgbA)
  ppm_rgb(${b} ${x0} ${y0} ${x1} ${y1} 4 rgbB)
  list(GET rgbA 1 gA)
  list(GET rgbA 2 bA)
  list(GET rgbB 1 gB)
  list(GET rgbB 2 bB)
  math(EXPR riseA "${bA} - ${gA}")
  math(EXPR riseB "${bB} - ${gB}")
  math(EXPR delta "${riseB} - ${riseA}")
  message(STATUS "${label}: blue minus green ${riseA} -> ${riseB} (thousandths)")
  math(EXPR need "${minrise} * 1000")
  if(delta LESS need)
    message(FATAL_ERROR "${label}: the tile is not tinted at rung 3 (${riseA} -> ${riseB})")
  endif()
endfunction()
blue_rise(l9r0 l9r3 1000 540 1060 600 30 "lesson 9 board 4, lower right")
blue_rise(l9r0 l9r3 1060 460 1120 500 30 "lesson 9 board 4, upper right")
# A tile of another board (the top one) does not gain the tint.
ppm_diff(l9r0 l9r3 960 300 1040 340 4 l9top)
if(NOT l9top EQUAL 0)
  message(FATAL_ERROR "lesson 9 rung 3 changed a tile of another board (${l9top})")
endif()
# And nothing at the far left of the screen moved.
ppm_diff(l9r0 l9r3 0 300 300 900 12 l9far)
if(NOT l9far EQUAL 0)
  message(FATAL_ERROR "lesson 9 rung 3 changed pixels far from the board (${l9far})")
endif()

# The card previews its lesson's shape (M30 2.6): the torus card's picture differs from the
# standard card's where the overture is drawn (the left half), though both are captured pinned.
ppm_diff(card1 card5 100 200 800 850 8 cardshape)
message(STATUS "card 5 vs card 1, the overture's region: ${cardshape}")
if(cardshape LESS 10000)
  message(FATAL_ERROR "card 5 does not show the torus (${cardshape})")
endif()

# The hub differs from the main menu (two different screens), 3x: nothing crashed, both settled.
ppm_diff(hub3 menu3 1000 100 1900 1000 8 hubmenu)
if(hubmenu LESS 5000)
  message(FATAL_ERROR "the 3x hub looks like the main menu (${hubmenu})")
endif()
