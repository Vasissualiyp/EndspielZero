# SPDX-License-Identifier: GPL-3.0-or-later
# M31.3: the tutorial's coach, hints, hub and card, on real captures (1920x1080). Every
# capture is made twice and must agree byte for byte and exit 0 (no validation message);
# the pixel claims are measured on the pictures:
#   - rung 3 lights the target cell (d4) and changes nothing far from the board;
#   - the coach is the only thing drawn by the lesson: with it off (`--coach 0`) the same
#     lesson differs only inside the top-centre band;
#   - after a wrong move UNDO is ringed (the dock band changes);
#   - captures default to lab off, so `--lab 0` is the default capture.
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
