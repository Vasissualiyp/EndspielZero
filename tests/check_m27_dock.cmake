# SPDX-License-Identifier: GPL-3.0-or-later
# M27 review fix 1: a 2-D board's dock reserves no slot it does not draw. A `--flat` capture
# starts in the flat view, which is the view INITIAL returns to, so its dock is the 3-D
# capture's dock with "2D" for "3D": the UNDO/RESET half and the MENU half (everything but
# the toggle's own label) are the same pixels. Before, `--flat` started "off the initial
# view": a 96 px slot was reserved for an INITIAL button that 2-D boards did not draw, and
# the panel was wider and the buttons moved.
include("${CMAKE_CURRENT_LIST_DIR}/ppm_region.cmake")
file(MAKE_DIRECTORY "${OUT_DIR}/m27-dock")
function(shot name)
  execute_process(COMMAND "${GUI}" standard ${ARGN} --width 1600 --height 900
    --shot "${OUT_DIR}/m27-dock/${name}.ppm"
    WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name} capture failed: ${err}")
  endif()
  ppm_load(${name} "${OUT_DIR}/m27-dock/${name}.ppm")
  set(HEX_${name} "${HEX_${name}}" PARENT_SCOPE)
  set(W_${name} ${W_${name}} PARENT_SCOPE)
endfunction()
shot(solid)
shot(flat --flat)
# The icon dock (M29: four squares, UNDO RESET 2D/3D MENU, and the opening hint under them)
# sits at the bottom centre, panel x 688..910, buttons y 810..860 at 1600x900. UNDO/RESET fill
# x 694..796, the toggle x 802..848, MENU x 853..906.
ppm_diff(solid flat 694 810 796 860 2 left)
ppm_diff(solid flat 853 810 906 860 2 right)
message(STATUS "dock halves differ: left ${left}, right ${right}")
if(left GREATER 1000 OR right GREATER 1000)
  message(FATAL_ERROR "the flat dock differs from the 3-D dock (left ${left}, right ${right})")
endif()
# Review round 2, 2, re-framed for icons (M29 merge review): the INITIAL button is drawn on a
# 2-D board that is off its initial view (the two captures above are both *at* it). After an
# AXES change the dock gains a 50 px icon slot and the panel grows by it, so its left edge
# moves from x 688 to x 666. The edge box is dark in the capture at the initial view (the
# negative control: peak ~9) and holds the panel's border in the other (peak ~55). The
# icon's own layout is pinned without pixels in "INITIAL is an icon square ..."
# (test_offscreen_render.cpp), which fails if the button is dropped.
shot(axes --script "axes rank,file")
ppm_max_luma(solid 662 826 674 846 edgeBefore)
ppm_max_luma(axes 662 826 674 846 edgeAfter)
message(STATUS "panel edge box: at the initial view ${edgeBefore}, after axes ${edgeAfter}")
if(edgeBefore GREATER 30)
  message(FATAL_ERROR "the negative control is not dark (${edgeBefore})")
endif()
if(edgeAfter LESS 40)
  message(FATAL_ERROR "the INITIAL slot is missing on a 2-D board off its initial view (${edgeAfter})")
endif()
