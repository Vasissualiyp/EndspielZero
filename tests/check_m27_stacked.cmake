# SPDX-License-Identifier: GPL-3.0-or-later
# M27 item 3: the stacked shape hologram (torus3d on its shape, in the lab) reads, and its
# beam from the projector is a visible column. Before M27 the shape's mean luma over this box
# was 24.7 and the beam box 2 above the background; now they must clear 45 and 15.
include("${CMAKE_CURRENT_LIST_DIR}/ppm_region.cmake")
file(MAKE_DIRECTORY "${OUT_DIR}/m27-stacked")
execute_process(COMMAND "${GUI}" torus3d --theme manifold --lab 1 --geometry --formed 1
  --deploy-t 12 --room-light 2 --width 1200 --height 675
  --shot "${OUT_DIR}/m27-stacked/stack.ppm"
  WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "capture failed: ${err}")
endif()
ppm_load(s "${OUT_DIR}/m27-stacked/stack.ppm")
# Odd steps: the hologram's raster aliases with an even one.
ppm_luma(s 400 250 800 520 5 shape)
ppm_luma(s 690 40 730 130 3 beam)
ppm_luma(s 600 40 640 130 3 ground)
message(STATUS "stacked hologram luma ${shape}, beam ${beam}, ground ${ground}")
if(shape LESS 45000)
  message(FATAL_ERROR "the stacked hologram is dim (${shape})")
endif()
math(EXPR lift "${beam} - ${ground}")
if(lift LESS 15000)
  message(FATAL_ERROR "the beam is not visible above the room (${lift})")
endif()
if(beam GREATER 120000)
  message(FATAL_ERROR "the beam is a glare (${beam})")
endif()
