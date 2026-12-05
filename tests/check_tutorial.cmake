# SPDX-License-Identifier: GPL-3.0-or-later
# M31.3: the tutorial's coach, hints, hub and card, on real captures (1920x1080). Every
# capture is made twice and must agree byte for byte and exit 0 (no validation message);
# the pixel claims are measured on the pictures:
#   - rung 3 lights the target cell (d4) and changes nothing far from the board;
#   - the coach is the only thing drawn by the lesson: with it off (`--coach 0`) the same
#     lesson differs only inside the top-centre band;
#   - after a wrong move UNDO is ringed (the dock band changes);
#   - captures default to lab off, so `--lab 0` is the default capture.
# M31.4 (lessons 3-6): the seam pin brightens lesson 3's rails, the copy's g5 is lit on lesson
# 4, the shape differs from the flat board on lesson 5, lesson 6 shows the check vignette, and
# the lab deploy of lesson 3 differs from its settled board and repeats byte for byte.
include("${CMAKE_CURRENT_LIST_DIR}/ppm_region.cmake")
set(DIR "${OUT_DIR}/tutorial")
file(MAKE_DIRECTORY "${DIR}")
function(shot name)
  foreach(take a b)
    execute_process(COMMAND "${GUI}" standard ${ARGN} --shot "${DIR}/${name}_${take}.ppm"
      WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
      message(FATAL_ERROR "${name} capture failed (${rc}): ${err}")
    endif()
  endforeach()
  file(SHA256 "${DIR}/${name}_a.ppm" ha)
  file(SHA256 "${DIR}/${name}_b.ppm" hb)
  if(NOT ha STREQUAL hb)
    message(FATAL_ERROR "${name}: two captures differ - not deterministic")
  endif()
  set(hash_${name} ${ha} PARENT_SCOPE)
  ppm_load(${name} "${DIR}/${name}_a.ppm")
  set(HEX_${name} "${HEX_${name}}" PARENT_SCOPE)
  set(W_${name} ${W_${name}} PARENT_SCOPE)
  set(H_${name} ${H_${name}} PARENT_SCOPE)
endfunction()

shot(r0 --tutorial 1)
shot(r3 --tutorial 1 --tutorial-hint 3)
shot(wrong --tutorial 1 --tutorial-wrong)
shot(solved --tutorial 2 --tutorial-solved)
shot(card --tutorial-card 1)
shot(hub --screen welcome)
shot(labless --tutorial 1 --lab 0)
shot(coach --tutorial 1 --hud-framing 0)
shot(nocoach --tutorial 1 --hud-framing 0 --coach 0)
shot(res --tutorial 2 --tutorial-solved --result --end-t 9)
shot(resless --tutorial 2 --tutorial-solved --end-t 9)
shot(x3 --tutorial 1 --ui-scale 3)
shot(x3r3 --tutorial 1 --tutorial-hint 3 --ui-scale 3)

# M31.4: lessons 3-6.
shot(l3r0 --tutorial 3 --hud-framing 0)
shot(l3r2 --tutorial 3 --tutorial-hint 2 --hud-framing 0)
shot(l4r0 --tutorial 4 --tutorial-step 1 --hud-framing 0)
shot(l4r3 --tutorial 4 --tutorial-step 1 --tutorial-hint 3 --hud-framing 0)
shot(l5flat --tutorial 5)
shot(l5shape --tutorial 5 --tutorial-step 1)
shot(l6 --tutorial 6)
shot(l3settled --tutorial 3 --theme manifold --lab 1 --deploy-t 30)
shot(l3deploy --tutorial 3 --theme manifold --lab 1 --deploy-t 1.0)

if(NOT hash_r0 STREQUAL hash_labless)
  message(FATAL_ERROR "--lab 0 differs from the default capture")
endif()

# (Sampled sparsely: ppm_region.cmake is pure CMake and a full-frame diff takes minutes.)
# Rung 3: the d4 target is lit (box inside the cell), and the far left of the screen, off
# the board and the coach, is untouched.
ppm_diff(r0 r3 900 545 950 590 3 target)
ppm_diff(r0 r3 0 300 300 900 12 far)
message(STATUS "rung 3 vs 0: target cell ${target}, far ${far}")
# (ppm_diff reports thousandths of a code value.)
if(target LESS 5000)
  message(FATAL_ERROR "rung 3 did not light the d4 cell (mean diff ${target})")
endif()
if(NOT far EQUAL 0)
  message(FATAL_ERROR "rung 3 changed pixels far from the board (${far})")
endif()

# The coach is the only addition: nothing outside the top-centre band moved.
ppm_diff(coach nocoach 660 0 1250 190 6 band)
ppm_diff(coach nocoach 0 190 1920 1080 31 below)
ppm_diff(coach nocoach 0 0 650 190 9 left)
ppm_diff(coach nocoach 1260 0 1920 190 9 right)
message(STATUS "coach on vs off: band ${band}, below ${below}, left ${left}, right ${right}")
if(band LESS 3000)
  message(FATAL_ERROR "the coach panel is not drawn (band diff ${band})")
endif()
if(NOT below EQUAL 0 OR NOT left EQUAL 0 OR NOT right EQUAL 0)
  message(FATAL_ERROR "the coach changed pixels outside its band")
endif()

# A puzzle lesson has no result panel, even when one is asked for (M31.3 review 1): with
# `--result` the panel's region is the same as without it.
ppm_diff(res resless 1100 380 1700 820 8 resultpanel)
message(STATUS "--result vs not, on a solved puzzle lesson: ${resultpanel}")
if(NOT resultpanel EQUAL 0)
  message(FATAL_ERROR "a result panel is drawn over a puzzle lesson (${resultpanel})")
endif()

# At 3x the coach takes room from the board instead of covering it (review 2): the coach
# is a column right of x=1390, so the target is lit on the board to its left, and nothing moves
# in the far left column.
ppm_diff(x3 x3r3 800 530 970 700 4 board3x)
ppm_diff(x3 x3r3 0 300 470 900 20 far3x)
message(STATUS "3x rung 3 vs 0: board ${board3x}, far ${far3x}")
if(board3x LESS 2000)
  message(FATAL_ERROR "at 3x the lit target is not on the visible board (${board3x})")
endif()
if(NOT far3x EQUAL 0)
  message(FATAL_ERROR "3x rung 3 changed pixels far from the board (${far3x})")
endif()

# A wrong move rings UNDO: the dock band differs from the quiet lesson's.
ppm_diff(r0 wrong 760 1000 1160 1075 4 dock)
message(STATUS "wrong vs quiet: dock ${dock}")
if(dock LESS 100)
  message(FATAL_ERROR "no ring is drawn on UNDO after a wrong move")
endif()

# The screens differ from each other (hub, card, a lesson, the success card).
foreach(pair "hub card" "card r0" "r0 solved")
  separate_arguments(p UNIX_COMMAND "${pair}")
  list(GET p 0 a)
  list(GET p 1 b)
  if(hash_${a} STREQUAL hash_${b})
    message(FATAL_ERROR "${a} and ${b} are the same picture")
  endif()
endforeach()

# Lesson 3, rung 2: the file seam is pinned, so the rails (the diagonals either side of the
# board) are brighter than at rung 0; the far left column is untouched.
ppm_luma(l3r0 600 330 1350 950 6 rails0)
ppm_luma(l3r2 600 330 1350 950 6 rails2)
ppm_diff(l3r0 l3r2 0 300 300 900 12 l3far)
message(STATUS "lesson 3 rails luma: rung 0 ${rails0}, rung 2 ${rails2}; far ${l3far}")
if(NOT rails2 GREATER rails0)
  message(FATAL_ERROR "the seam pin does not brighten lesson 3's rails (${rails0} -> ${rails2})")
endif()
if(NOT l3far EQUAL 0)
  message(FATAL_ERROR "the seam pin changed pixels far from the board (${l3far})")
endif()

# Lesson 4, after the ADJ step, rung 3: g5 is lit on the copy as well as on the board.
ppm_diff(l4r0 l4r3 1120 780 1220 880 4 copycell)
message(STATUS "lesson 4 rung 3 vs 0: the copy's g5 ${copycell}")
if(copycell LESS 5000)
  message(FATAL_ERROR "the target is not lit on the ADJ copy (${copycell})")
endif()

# Lesson 5: the shape is not the flat board.
ppm_diff(l5flat l5shape 700 250 1250 800 9 shapevsflat)
message(STATUS "lesson 5 shape vs flat: ${shapevsflat}")
if(shapevsflat LESS 10000)
  message(FATAL_ERROR "lesson 5 after SHAPE looks like the flat board (${shapevsflat})")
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
