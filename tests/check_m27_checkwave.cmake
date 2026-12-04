# SPDX-License-Identifier: GPL-3.0-or-later
# M27 item 8: with the tiled view on, the check wave runs on outward across the copies: a
# king on a1 of the central board (the fixture `torus8_corner`), the wave 0.15 s and 0.35 s
# in is on the central board and has not reached the copy beyond its far edge; 0.6 s in it
# has. The sample boxes are fixed pixel boxes of an 800x450 capture, compared against the
# same frame once the ripple has died (age 5 s).
include("${CMAKE_CURRENT_LIST_DIR}/ppm_region.cmake")
file(MAKE_DIRECTORY "${OUT_DIR}/m27-checkwave")
function(shot name age)
  execute_process(COMMAND "${GUI}" torus8_corner --variants-dir tests/data/variants
    --theme manifold --adjacent --cinema --width 800 --height 450 --check-t ${age}
    --shot "${OUT_DIR}/m27-checkwave/${name}.ppm"
    WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name} capture failed: ${err}")
  endif()
  ppm_load(${name} "${OUT_DIR}/m27-checkwave/${name}.ppm")
  set(W_${name} ${W_${name}} PARENT_SCOPE)
  set(HEX_${name} "${HEX_${name}}" PARENT_SCOPE)
endfunction()
shot(rest 5)
shot(early 0.15)
shot(middle 0.35)
shot(late 0.6)
# Thousandths of a code value.
ppm_diff(early rest 260 140 560 420 4 central_early)
ppm_diff(early rest 580 200 680 330 4 copy_early)
ppm_diff(middle rest 580 200 680 330 4 copy_middle)
ppm_diff(late rest 580 200 680 330 4 copy_late)
message(STATUS "central at 0.15 s: ${central_early}; far copy at 0.15 s: ${copy_early}, "
               "0.35 s: ${copy_middle}, 0.6 s: ${copy_late} (thousandths of a code value)")
if(central_early LESS 1500)
  message(FATAL_ERROR "the wave is not on the central board at 0.15 s (${central_early})")
endif()
if(copy_early GREATER 100 OR copy_middle GREATER 100)
  message(FATAL_ERROR "the wave reached the far copy before it left the central board "
                      "(${copy_early}, ${copy_middle})")
endif()
if(copy_late LESS 1000)
  message(FATAL_ERROR "the wave never arrives on the far copy (${copy_late})")
endif()
