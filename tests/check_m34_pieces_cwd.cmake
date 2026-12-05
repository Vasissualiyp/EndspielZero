# SPDX-License-Identifier: GPL-3.0-or-later
# M34 review fix: the game finds its data (variants, assets/pieces) relative to the
# executable when the working directory is not the repo root (a build tree or an install
# run from anywhere). The figurines must be drawn and nothing may be reported.
set(common standard --lab 0 --cinema --hud-framing 0 --width 480 --height 480)
file(MAKE_DIRECTORY "${OUT_DIR}/m34" "${ELSEWHERE}")
function(shot name wd)
  execute_process(COMMAND "${GUI}" ${common} ${ARGN} --shot "${OUT_DIR}/m34/${name}.ppm"
                  WORKING_DIRECTORY "${wd}" RESULT_VARIABLE rc
                  OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name} capture failed from '${wd}': ${err}")
  endif()
  file(MD5 "${OUT_DIR}/m34/${name}.ppm" md5)
  set(MD5_${name} "${md5}" PARENT_SCOPE)
  set(ERR_${name} "${err}" PARENT_SCOPE)
endfunction()
shot(cwd-primitive "${ELSEWHERE}" --figurines 0)
shot(cwd-shipped "${ELSEWHERE}")
shot(root-shipped "${WORKDIR}")
if(ERR_cwd-shipped MATCHES "figurines")
  message(FATAL_ERROR "run from '${ELSEWHERE}' the pieces are not found: ${ERR_cwd-shipped}")
endif()
if(MD5_cwd-shipped STREQUAL MD5_cwd-primitive)
  message(FATAL_ERROR "run from '${ELSEWHERE}' the figurines are not drawn")
endif()
if(NOT MD5_cwd-shipped STREQUAL MD5_root-shipped)
  message(FATAL_ERROR "the frame depends on the working directory")
endif()
