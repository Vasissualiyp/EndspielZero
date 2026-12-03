# SPDX-License-Identifier: GPL-3.0-or-later
# M26.2b: "Watch a game" deploys flat like every other start. The showcase used to force the
# shape, fully formed, so the physical board left the rack already in SHAPE. A watch capture
# must therefore differ from the same capture with `--geometry` stated (which is the shape),
# on the glued showcase game, flat (lab off) and settled in the lab - and `--geometry` must
# still be able to state the shape on top of a watch.
file(MAKE_DIRECTORY "${OUT_DIR}/watch-flat")
function(shot name)
  execute_process(COMMAND "${GUI}" --watch torus-wrap --width 480 --height 270 ${ARGN}
    --shot "${OUT_DIR}/watch-flat/${name}.ppm"
    WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name} capture failed: ${err}")
  endif()
  file(SHA256 "${OUT_DIR}/watch-flat/${name}.ppm" h)
  set(hash_${name} ${h} PARENT_SCOPE)
endfunction()

shot(plain)
shot(plain-again)
shot(shape --geometry)
if(NOT hash_plain STREQUAL hash_plain-again)
  message(FATAL_ERROR "a watch capture is not reproducible")
endif()
if(hash_plain STREQUAL hash_shape)
  message(FATAL_ERROR "the watch forces the shape: it should arrive flat")
endif()

shot(lab-plain --theme manifold --lab 1 --deploy-t 20)
shot(lab-shape --theme manifold --lab 1 --deploy-t 20 --geometry)
if(hash_lab-plain STREQUAL hash_lab-shape)
  message(FATAL_ERROR "the watch deploys already in SHAPE in the lab")
endif()
# Through the deploy the unit test (test_shell.cpp) pins formed == 0 at the start itself.
