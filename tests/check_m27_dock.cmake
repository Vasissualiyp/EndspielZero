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
# The dock sits at the bottom centre: x 625..975, y 810..880 at 1600x900.
ppm_diff(solid flat 625 810 800 880 2 left)
ppm_diff(solid flat 890 810 975 880 2 right)
message(STATUS "dock halves differ: left ${left}, right ${right}")
if(left GREATER 1000 OR right GREATER 1000)
  message(FATAL_ERROR "the flat dock differs from the 3-D dock (left ${left}, right ${right})")
endif()
# Review round 2, 2: the INITIAL button is drawn on a 2-D board that is off its initial view
# (the two captures above are both *at* it, so they pass without the drawing). After an AXES
# change the dock gains an INITIAL slot (x 773..823 at 1600x900); its label has to be there, not
# an empty plate. Without the button the same box holds only the tail of RESET (peak 76).
shot(axes --script "axes rank,file")
ppm_max_luma(axes 775 825 822 842 initialLabel)
message(STATUS "INITIAL label peak ${initialLabel}")
if(initialLabel LESS 150)
  message(FATAL_ERROR "the INITIAL slot is empty on a 2-D board off its initial view (${initialLabel})")
endif()
