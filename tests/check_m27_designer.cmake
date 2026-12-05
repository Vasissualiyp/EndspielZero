# SPDX-License-Identifier: GPL-3.0-or-later
# M27 review fix 3: the piece designer's REACH column ("1 dirs") sits where the lab's lamp
# arm stands behind the panel. In faint ink the words were lost behind the arm (brightest
# pixel 108 of 255 in the first row); in the ordinary text colour they read (about 211).
include("${CMAKE_CURRENT_LIST_DIR}/ppm_region.cmake")
file(MAKE_DIRECTORY "${OUT_DIR}/m27-designer")
execute_process(COMMAND "${GUI}" standard --screen designer --theme manifold --lab 1
  --width 1600 --height 900 --shot "${OUT_DIR}/m27-designer/designer.ppm"
  WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "capture failed: ${err}")
endif()
ppm_load(s "${OUT_DIR}/m27-designer/designer.ppm")
foreach(y 438 491 544 597)
  math(EXPR y1 "${y} + 14")
  ppm_max_luma(s 1349 ${y} 1378 ${y1} peak)
  message(STATUS "REACH text row at ${y}: brightest pixel ${peak}")
  if(peak LESS 160)
    message(FATAL_ERROR "the REACH words are faint over the lamp (${peak} at row ${y})")
  endif()
endforeach()
