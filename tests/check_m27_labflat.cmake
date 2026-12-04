# SPDX-License-Identifier: GPL-3.0-or-later
# M27 review fix (round 2) 1: a 2-D game in the lab keeps its board clear of the dock. The lab
# framed a flat board on 1.35x the HUD's stage (`labStageArea`) and the flat picture camera
# ignored the stage altogether (85% of the window's height), so rank 1 ran under the dock: mid-deploy the dock's opaque implant plate cut the c1-f1 tokens
# off, and settled the dock's labels sat on them. Two checks at 1600x900 (the dock's panel is
# x 615..985, y 783..853 there; rank 1 is now at y 677..745):
#   * no board under the dock: the box over the dock's rows is dark (labels are thin), and the c1-f1
#     tokens are whole and bright at both ages;
#   * the implant layer touches none of the board: the lab capture and the same capture with
#     --implant 0 agree over the board's middle ranks (the pieces' own shimmer differs between any two runs), at 4 s (the dock is still an opaque plate)
#     and settled at 15 s.
include("${CMAKE_CURRENT_LIST_DIR}/ppm_region.cmake")
file(MAKE_DIRECTORY "${OUT_DIR}/m27-labflat")
function(shot name)
  execute_process(COMMAND "${GUI}" standard --theme manifold --lab 1 --flat ${ARGN}
    --width 1600 --height 900 --shot "${OUT_DIR}/m27-labflat/${name}.ppm"
    WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name} capture failed: ${err}")
  endif()
  ppm_load(${name} "${OUT_DIR}/m27-labflat/${name}.ppm")
  set(HEX_${name} "${HEX_${name}}" PARENT_SCOPE)
  set(W_${name} ${W_${name}} PARENT_SCOPE)
endfunction()
foreach(t 4 15)
  shot(on${t} --deploy-t ${t})
  shot(off${t} --deploy-t ${t} --implant 0)
  ppm_diff(on${t} off${t} 480 300 1120 600 3 plate)
  message(STATUS "deploy ${t} s: implant on vs off over the board ${plate}")
  if(plate GREATER 1000)
    message(FATAL_ERROR "the implant layer changes the board area at ${t} s (${plate}/1000)")
  endif()
endforeach()
ppm_luma(on15 630 800 970 835 2 underDock)
message(STATUS "mean luma under the dock ${underDock} (thousandths)")
if(underDock GREATER 25000)
  message(FATAL_ERROR "board cells sit under the dock (luma ${underDock}/1000)")
endif()
foreach(t 4 15)
  foreach(x 687 762 836 911)
    math(EXPR x0 "${x} - 8")
    math(EXPR x1 "${x} + 8")
    ppm_luma(on${t} ${x0} 700 ${x1} 720 1 token)
    message(STATUS "c1-f1 token at x=${x}, ${t} s: luma ${token}")
    if(token LESS 120000)
      message(FATAL_ERROR "the rank-1 token at x=${x} is dim or cut at ${t} s (luma ${token}/1000)")
    endif()
  endforeach()
endforeach()
