# SPDX-License-Identifier: GPL-3.0-or-later
# M27 item 6: the heartbeat reads in the panels. Systole (visual time 0, a beat) against the
# same frame with the heartbeat off: the panel pixels differ visibly; the outer 4% of the frame
# (no vignette) does not differ at all; diastole (visual time 0.5) equals the heartbeat off.
include("${CMAKE_CURRENT_LIST_DIR}/ppm_region.cmake")
file(MAKE_DIRECTORY "${OUT_DIR}/m27-heartbeat")
function(shot name)
  execute_process(COMMAND "${GUI}" standard --theme manifold --lab 1 --screen pause
    --width 800 --height 450 ${ARGN} --shot "${OUT_DIR}/m27-heartbeat/${name}.ppm"
    WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name} capture failed: ${err}")
  endif()
  ppm_load(${name} "${OUT_DIR}/m27-heartbeat/${name}.ppm")
  set(HEX_${name} "${HEX_${name}}" PARENT_SCOPE)
  set(W_${name} ${W_${name}} PARENT_SCOPE)
endfunction()
shot(off0 --heartbeat 0 --visual-time 0)
shot(beat --heartbeat 1 --visual-time 0)
shot(off5 --heartbeat 0 --visual-time 0.5)
shot(rest --heartbeat 1 --visual-time 0.5)
# The pause panel (right of centre), in thousandths of a code value.
ppm_diff(beat off0 330 180 700 420 4 panel_beat)
ppm_diff(rest off5 330 180 700 420 4 panel_rest)
# The outer 4%: 32 px left and right, 18 px top and bottom.
ppm_diff(beat off0 0 0 800 18 2 top)
ppm_diff(beat off0 0 432 800 450 2 bottom)
ppm_diff(beat off0 0 0 32 450 3 left)
ppm_diff(beat off0 768 0 800 450 3 right)
message(STATUS "panel: beat ${panel_beat}, rest ${panel_rest}; border: ${top} ${bottom} ${left} ${right}")
if(panel_beat LESS 190)
  message(FATAL_ERROR "the heartbeat is not visible in the panel (${panel_beat})")
endif()
# M34: much weaker (about a quarter of the M27 light, 2188 then, 569 now; floor a third of that): still perceptible, never a flash.
if(panel_beat GREATER 800)
  message(FATAL_ERROR "the heartbeat is too strong (${panel_beat})")
endif()
if(panel_rest GREATER 20)
  message(FATAL_ERROR "the panel changes between beats (${panel_rest})")
endif()
foreach(edge top bottom left right)
  if(${edge} GREATER 20)
    message(FATAL_ERROR "the heartbeat reaches the screen edge (${edge}: ${${edge}})")
  endif()
endforeach()
