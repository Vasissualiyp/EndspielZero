# SPDX-License-Identifier: GPL-3.0-or-later
# M27 item 2: the lab's glass is see-through. Looking straight down at the bench projector's
# lens: with the glass drawn clear a box of pixels over the lens differs a little from the
# same capture with the glass not drawn (the tint and the rim), much less than the opaque lens
# (the old look, `--glass 0`) does, and is not the opaque lens's colour. Lab off is
# byte-identical whatever the switch says.
include("${CMAKE_CURRENT_LIST_DIR}/ppm_region.cmake")
file(MAKE_DIRECTORY "${OUT_DIR}/m27-glass")
function(shot name)
  execute_process(COMMAND "${GUI}" standard --theme manifold --lab 1 --screen menu
    --room-light 2 --cam-eye "-0.6,2.25,1.75" --cam-aim "-0.6,2.62,0.94" --cam-fov 40
    --width 800 --height 450 ${ARGN} --shot "${OUT_DIR}/m27-glass/${name}.ppm"
    WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name} capture failed: ${err}")
  endif()
  ppm_load(${name} "${OUT_DIR}/m27-glass/${name}.ppm")
  set(HEX_${name} "${HEX_${name}}" PARENT_SCOPE)
  set(W_${name} ${W_${name}} PARENT_SCOPE)
endfunction()
shot(clear --glass 1)
shot(opaque --glass 0)
shot(hidden --glass hide)
# Thousandths of a code value over the lens.
ppm_diff(clear hidden 360 175 440 225 2 clear_hidden)
ppm_diff(opaque hidden 360 175 440 225 2 opaque_hidden)
ppm_diff(clear opaque 360 175 440 225 2 clear_opaque)
message(STATUS "lens: clear-vs-hidden ${clear_hidden}, opaque-vs-hidden ${opaque_hidden}, "
               "clear-vs-opaque ${clear_opaque}")
if(clear_hidden LESS 1500)
  message(FATAL_ERROR "the glass has no tint at all: it is not drawn (${clear_hidden})")
endif()
if(NOT clear_hidden LESS opaque_hidden)
  message(FATAL_ERROR "the glass hides what is behind it as much as the opaque lens")
endif()
if(clear_hidden GREATER 14000)
  message(FATAL_ERROR "the glass is not see-through (${clear_hidden})")
endif()
if(clear_opaque LESS 4000)
  message(FATAL_ERROR "the glass is the opaque lens's colour (${clear_opaque})")
endif()
# Lab off: nothing to draw, nothing changes.
foreach(mode 0 1 hide)
  execute_process(COMMAND "${GUI}" standard --width 400 --height 225 --glass ${mode}
    --shot "${OUT_DIR}/m27-glass/off-${mode}.ppm"
    WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "lab-off capture failed: ${err}")
  endif()
  file(SHA256 "${OUT_DIR}/m27-glass/off-${mode}.ppm" off_${mode})
endforeach()
if(NOT off_0 STREQUAL off_1 OR NOT off_1 STREQUAL off_hide)
  message(FATAL_ERROR "the glass switch changed a lab-off frame")
endif()
