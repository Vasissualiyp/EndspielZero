# SPDX-License-Identifier: GPL-3.0-or-later
# M27 audit: the Library's "Computer level" slider grab is faint, so the words of its value
# stay readable. Before, the grab was solid orange (mean red 239 over this strip of the
# 1600x900 console capture); now it is a faint wash (about 109).
include("${CMAKE_CURRENT_LIST_DIR}/ppm_region.cmake")
file(MAKE_DIRECTORY "${OUT_DIR}/m27-slider")
execute_process(COMMAND "${GUI}" standard --theme console --screen newgame --width 1600
  --height 900 --shot "${OUT_DIR}/m27-slider/newgame.ppm"
  WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "capture failed: ${err}")
endif()
ppm_load(s "${OUT_DIR}/m27-slider/newgame.ppm")
ppm_rgb(s 934 734 968 742 1 grab)
list(GET grab 0 red)
message(STATUS "slider grab strip mean red (thousandths): ${red}")
if(red GREATER 160000)
  message(FATAL_ERROR "the slider grab is solid over the value text (${red})")
endif()
