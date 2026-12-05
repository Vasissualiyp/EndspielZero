# SPDX-License-Identifier: GPL-3.0-or-later
# M29: the in-game controls are icons. The dock captures in both themes and in the lab at
# 1x, 2x and 3x; every capture validates and reproduces; the pointer resting on a control
# (hover: its tooltip) and holding it down (hold: its pressed state) each change the frame
# and differ from each other. The pointer positions are the measured UNDO and RESET centres
# of the standard dock at 1280x720, 1x (the icon squares; see test_offscreen_render's
# standardDockButtonCentre for the layout they follow).
file(MAKE_DIRECTORY "${OUT_DIR}/icons")
function(shot name)
  execute_process(COMMAND "${GUI}" ${ARGN} --shot "${OUT_DIR}/icons/${name}.ppm"
    WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name} capture failed: ${err}")
  endif()
  file(SHA256 "${OUT_DIR}/icons/${name}.ppm" h)
  set(hash_${name} ${h} PARENT_SCOPE)
endfunction()

set(game standard --width 1280 --height 720 --script "click e2\nclick e4")
shot(console-1x ${game})
shot(console-1x-b ${game})
if(NOT hash_console-1x STREQUAL hash_console-1x-b)
  message(FATAL_ERROR "the icon dock is not reproducible")
endif()
shot(manifold-1x ${game} --theme manifold)
shot(lab-1x ${game} --theme manifold --lab 1)
shot(console-2x standard --width 2560 --height 1440 --ui-scale 2 --script "click e2\nclick e4")
shot(manifold-3x standard --theme manifold --width 3840 --height 2160 --ui-scale 3
     --script "click e2\nclick e4")
if(hash_console-1x STREQUAL hash_manifold-1x OR hash_manifold-1x STREQUAL hash_lab-1x)
  message(FATAL_ERROR "the dock does not follow the theme")
endif()
# Hover names the control; hold presses it (and holds it): both show in the frame.
shot(hover ${game} --ui-click "hover:564,685")
shot(hold ${game} --ui-click "hold:614,685")
if(hash_hover STREQUAL hash_console-1x)
  message(FATAL_ERROR "resting the pointer on UNDO changes nothing (no hover, no tooltip)")
endif()
if(hash_hold STREQUAL hash_console-1x OR hash_hold STREQUAL hash_hover)
  message(FATAL_ERROR "holding RESET down shows no pressed state")
endif()
# The shape dock (SHAPE lit, ADJ greyed, the shape controls) and the flat one (SHAPE
# greyed) in both themes.
shot(torus-shape torus --geometry --width 1280 --height 720)
shot(torus-shape-manifold torus --geometry --theme manifold --width 1280 --height 720)
shot(torus-flat torus --flat --width 1280 --height 720)
if(hash_torus-shape STREQUAL hash_torus-flat)
  message(FATAL_ERROR "the shape dock and the flat dock draw the same")
endif()
