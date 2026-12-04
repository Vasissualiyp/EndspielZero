# SPDX-License-Identifier: GPL-3.0-or-later
# M34: the figurines must never fail silently. With the pieces directory missing the game
# draws the primitive pieces (exactly the --figurines 0 frame) and says so on stderr, one
# line; with the real directory it says nothing and draws the figurines.
set(common standard --lab 0 --cinema --hud-framing 0 --width 480 --height 480)
file(MAKE_DIRECTORY "${OUT_DIR}/m34")
function(shot name)
  execute_process(COMMAND "${GUI}" ${common} ${ARGN} --shot "${OUT_DIR}/m34/${name}.ppm"
                  WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc
                  OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name} capture failed: ${err}")
  endif()
  file(MD5 "${OUT_DIR}/m34/${name}.ppm" md5)
  set(MD5_${name} "${md5}" PARENT_SCOPE)
  set(ERR_${name} "${err}" PARENT_SCOPE)
endfunction()
shot(missing --pieces-dir "${OUT_DIR}/m34/no-such-pieces")
shot(primitive --figurines 0)
shot(shipped)
if(NOT ERR_missing MATCHES "figurines: no pieces found in .*no-such-pieces")
  message(FATAL_ERROR "a missing pieces directory is silent; stderr: '${ERR_missing}'")
endif()
if(NOT MD5_missing STREQUAL MD5_primitive)
  message(FATAL_ERROR "without the pieces directory the frame is not the primitive one")
endif()
if(ERR_shipped MATCHES "figurines")
  message(FATAL_ERROR "the shipped pieces are found yet the game complains: ${ERR_shipped}")
endif()
if(MD5_shipped STREQUAL MD5_primitive)
  message(FATAL_ERROR "the shipped figurines are not drawn at the default camera")
endif()
