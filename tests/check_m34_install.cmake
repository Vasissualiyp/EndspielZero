# SPDX-License-Identifier: GPL-3.0-or-later
# M34 review fix (round 2): an installed copy must run the standard game and draw the
# figurines. Install into a scratch prefix, start the installed binary from an unrelated
# directory, and require the same frame as the build tree run from the repo root.
# Outside the repo, or the executable walk would find the source tree's movesets/.
set(prefix "/tmp/endspielzero-m34-install")
set(ELSEWHERE "/tmp/endspielzero-m34-elsewhere")
file(REMOVE_RECURSE "${prefix}" "${ELSEWHERE}")
file(MAKE_DIRECTORY "${prefix}" "${ELSEWHERE}" "${OUT_DIR}/m34")
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${BUILD_DIR}" --prefix "${prefix}"
                RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "cmake --install failed: ${err}")
endif()
set(common standard --lab 0 --cinema --hud-framing 0 --width 480 --height 480)
function(shot name exe wd)
  execute_process(COMMAND "${exe}" ${common} --shot "${OUT_DIR}/m34/${name}.ppm"
                  WORKING_DIRECTORY "${wd}" RESULT_VARIABLE rc
                  OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name} capture failed from '${wd}': ${err}")
  endif()
  file(MD5 "${OUT_DIR}/m34/${name}.ppm" md5)
  set(MD5_${name} "${md5}" PARENT_SCOPE)
  set(ERR_${name} "${err}" PARENT_SCOPE)
endfunction()
shot(inst-elsewhere "${prefix}/bin/endspielzero_gui" "${ELSEWHERE}")
shot(inst-prefix "${prefix}/bin/endspielzero_gui" "${prefix}")
shot(inst-root "${GUI}" "${WORKDIR}")
foreach(n inst-elsewhere inst-prefix)
  if(ERR_${n} MATCHES "figurines")
    message(FATAL_ERROR "${n}: the installed pieces are not found: ${ERR_${n}}")
  endif()
  if(NOT MD5_${n} STREQUAL MD5_inst-root)
    message(FATAL_ERROR "${n}: the installed frame differs from the repo-root frame")
  endif()
endforeach()
file(REMOVE_RECURSE "${prefix}" "${ELSEWHERE}")
