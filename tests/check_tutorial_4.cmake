# SPDX-License-Identifier: GPL-3.0-or-later
# M31.4 (lessons 3-6): the seam pin brightens lesson 3's rails (each rail's own box), the copy's
# g5 cell is lit on lesson 4 (rung 3 against rung 2, both pinned, so no rail can contribute) while
# a non-target copy cell is not, the shape differs from the flat board on lesson 5 and the pin
# brightens the rank band drawn on it, lesson 6 shows the check vignette, and the lab deploy of
# lesson 3 differs from its settled board and repeats byte for byte.
include("${CMAKE_CURRENT_LIST_DIR}/tutorial_common.cmake")

# M31.4: lessons 3-6.
shot(l3r0 --tutorial 3 --hud-framing 0)
shot(l3r2 --tutorial 3 --tutorial-hint 2 --hud-framing 0)
shot(l4r0 --tutorial 4 --tutorial-step 1 --hud-framing 0)
shot(l4r2 --tutorial 4 --tutorial-step 1 --tutorial-hint 2 --hud-framing 0)
shot(l4r3 --tutorial 4 --tutorial-step 1 --tutorial-hint 3 --hud-framing 0)
shot(l5flat --tutorial 5)
shot(l5shape --tutorial 5 --tutorial-step 1)
shot(l5s0 --tutorial 5 --tutorial-step 1 --hud-framing 0)
shot(l5s2 --tutorial 5 --tutorial-step 1 --tutorial-hint 2 --hud-framing 0)
shot(l6 --tutorial 6)
# The solved card of a lesson that opens with a press step (the flag needs --tutorial-step 1, and
# a capture that did not solve exits nonzero), and it is not the unsolved step's picture.
shot(l4solved --tutorial 4 --tutorial-step 1 --tutorial-solved --hud-framing 0)
shot(l5solved --tutorial 5 --tutorial-step 1 --tutorial-solved --hud-framing 0)
if(hash_l4solved STREQUAL hash_l4r0 OR hash_l5solved STREQUAL hash_l5s0)
  message(FATAL_ERROR "a solved capture equals its unsolved step")
endif()
shot(l3settled --tutorial 3 --theme manifold --lab 1 --deploy-t 30)
shot(l3deploy --tutorial 3 --theme manifold --lab 1 --deploy-t 1.0)


# Lesson 3, rung 2: the file seam is pinned, so each rail (the diagonals either side of the
# board, measured in a box on the rail itself) is brighter than at rung 0; the board's middle
# and the far left column are untouched.
ppm_luma(l3r0 480 540 560 650 2 railL0)
ppm_luma(l3r2 480 540 560 650 2 railL2)
ppm_luma(l3r0 1240 640 1300 740 2 railR0)
ppm_luma(l3r2 1240 640 1300 740 2 railR2)
ppm_diff(l3r0 l3r2 1000 650 1100 750 4 l3mid)
ppm_diff(l3r0 l3r2 0 300 300 900 12 l3far)
message(STATUS "lesson 3 rail luma: left ${railL0} -> ${railL2}, right ${railR0} -> ${railR2}; mid ${l3mid}, far ${l3far}")
# (ppm_luma reports thousandths of a code value: the pin must add at least 5 levels.)
math(EXPR railLneed "${railL0} + 5000")
math(EXPR railRneed "${railR0} + 5000")
if(railL2 LESS railLneed OR railR2 LESS railRneed)
  message(FATAL_ERROR "the seam pin does not brighten lesson 3's rails (${railL0} -> ${railL2}, ${railR0} -> ${railR2})")
endif()
if(NOT l3mid EQUAL 0 OR NOT l3far EQUAL 0)
  message(FATAL_ERROR "the seam pin changed pixels away from the rails (${l3mid}, ${l3far})")
endif()

# Lesson 4, after the ADJ step: rung 3 lights g5 on the left copy (the box is the copy's g5
# cell, under the copied knight, found in the 1920x1080 capture), which is red there, and a
# cell of the copy that is not a target does not change. Rung 2 already carries the seam pin,
# so the comparison is against it and the rails cannot pass it.
ppm_diff(l4r2 l4r3 640 372 690 402 2 copycell)
ppm_diff(l4r2 l4r3 400 430 480 480 2 copyother)
ppm_rgb(l4r2 640 372 690 402 2 g5rgb2)
ppm_rgb(l4r3 640 372 690 402 2 g5rgb3)
list(GET g5rgb2 0 g5r2)
list(GET g5rgb3 0 g5r3)
message(STATUS "lesson 4 rung 3 vs 2: the copy's g5 ${copycell} (red ${g5r2} -> ${g5r3}), another copy cell ${copyother}")
if(copycell LESS 5000)
  message(FATAL_ERROR "the target is not lit on the ADJ copy (${copycell})")
endif()
if(NOT g5r3 GREATER g5r2)
  message(FATAL_ERROR "the copy's g5 does not turn red at rung 3 (${g5r2} -> ${g5r3})")
endif()
if(NOT copyother EQUAL 0)
  message(FATAL_ERROR "a non-target cell of the copy changed at rung 3 (${copyother})")
endif()

# Lesson 5: the shape is not the flat board.
ppm_diff(l5flat l5shape 700 250 1250 800 9 shapevsflat)
message(STATUS "lesson 5 shape vs flat: ${shapevsflat}")
if(shapevsflat LESS 10000)
  message(FATAL_ERROR "lesson 5 after SHAPE looks like the flat board (${shapevsflat})")
endif()

# Lesson 5 on the shape: the pinned rank seam reads (the band drawn across the torus is brighter
# at rung 2 than at rung 0 by a stated margin) and nothing far from the shape moves.
ppm_luma(l5s0 1040 540 1190 690 3 band0)
ppm_luma(l5s2 1040 540 1190 690 3 band2)
ppm_diff(l5s0 l5s2 0 300 400 900 12 l5far)
message(STATUS "lesson 5 shape rank band luma: rung 0 ${band0}, rung 2 ${band2}; far ${l5far}")
math(EXPR bandNeed "${band0} + 3000")
if(band2 LESS bandNeed)
  message(FATAL_ERROR "the seam pin does not read on the shape (${band0} -> ${band2})")
endif()
if(NOT l5far EQUAL 0)
  message(FATAL_ERROR "the seam pin changed pixels far from the shape (${l5far})")
endif()

# Lesson 6 starts in check: the red vignette is on the screen's edge; lesson 3 has none.
ppm_rgb(l6 0 300 24 800 6 edge6)
ppm_rgb(l3r0 0 300 24 800 6 edge3)
list(GET edge6 0 r6)
list(GET edge3 0 r3)
message(STATUS "left edge red: lesson 6 ${r6}, lesson 3 ${r3}")
if(NOT r6 GREATER r3)
  message(FATAL_ERROR "lesson 6 shows no check vignette (${r6} vs ${r3})")
endif()

# Lab on: the deploy of lesson 3's board differs from the settled board.
if(hash_l3settled STREQUAL hash_l3deploy)
  message(FATAL_ERROR "the lab deploy of lesson 3 is the same picture as its settled board")
endif()
