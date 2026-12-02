# SPDX-License-Identifier: GPL-3.0-or-later
# M26.2: a board that is going home folds its views first. Every shot here is a lab game
# left to the menu with --stow-t pinned, so the fold phase is reviewable on its own: the
# shape's sheet unforms over the first 0.8 s and the tiled view's copies leave over the
# first 0.5 s, and only then does the board shut down and the gantry move.
file(MAKE_DIRECTORY "${OUT_DIR}/view-fold")
set(common torus --theme manifold --lab 1 --width 480 --height 270)
function(shot name)
  execute_process(COMMAND "${GUI}" ${common} ${ARGN}
    --shot "${OUT_DIR}/view-fold/${name}.ppm"
    WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name} capture failed: ${err}")
  endif()
  file(SHA256 "${OUT_DIR}/view-fold/${name}.ppm" h)
  set(hash_${name} ${h} PARENT_SCOPE)
endfunction()

# SHAPE on: the sheet is half-way flat at 0.4 s, flat at 0.8 s, and the board starts its
# shutdown only after that.
shot(shape-0.4 --geometry --stow-t 0.4)
shot(shape-0.8 --geometry --stow-t 0.8)
shot(shape-0.9 --geometry --stow-t 0.9)
shot(shape-0.9-again --geometry --stow-t 0.9)
if(hash_shape-0.4 STREQUAL hash_shape-0.8)
  message(FATAL_ERROR "the shape does not fold on its way home")
endif()
if(hash_shape-0.8 STREQUAL hash_shape-0.9)
  message(FATAL_ERROR "the board does not shut down once the shape has folded")
endif()
if(NOT hash_shape-0.9 STREQUAL hash_shape-0.9-again)
  message(FATAL_ERROR "a pinned fold frame is not reproducible")
endif()
# The fold delays the shutdown: at the same age a flat board is already darkening while
# a shaped one has only just finished folding.
shot(flat-0.9 --stow-t 0.9)
if(hash_shape-0.9 STREQUAL hash_flat-0.9)
  message(FATAL_ERROR "the shape's fold does not delay the shutdown")
endif()

# ADJ on: the copies are drawn through their own fold, and that fold (0.5 s) delays the
# shutdown in exactly the same way.
shot(adj-0.9 --adjacent --stow-t 0.9)
if(hash_adj-0.9 STREQUAL hash_flat-0.9)
  message(FATAL_ERROR "the tiled view's fold does not delay the shutdown")
endif()

# Both leave timing families settle to the one settled menu (past the whole stow: the
# travel alone is kSlabLockSeconds plus the fold).
shot(shape-end --geometry --stow-t 20)
shot(adj-end --adjacent --stow-t 20)
if(NOT hash_shape-end STREQUAL hash_adj-end)
  message(FATAL_ERROR "the folded leaves do not settle to the same menu")
endif()
