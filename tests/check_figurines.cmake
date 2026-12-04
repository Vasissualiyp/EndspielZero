# SPDX-License-Identifier: GPL-3.0-or-later
# The figurines (M28) under the validation layers, and the contract that a frame which
# draws no piece is byte-identical with and without them.
#
# 1. The figurine fixture (every sculptural archetype standing apart) in both themes, with
#    the generated bodies and with the primitive ones, from a close-up board camera - the
#    same shots tools/figurine_sheet.py tiles into its sheets.
# 2. The main menu with the lab off draws no piece, so its pixels cannot depend on which
#    piece meshes the library holds.
set(fixture figurines --variants-dir tests/data/variants --lab 0 --cinema --hud-framing 0
            --width 480 --height 480 --board-eye 2,-0.7,1.2 --board-aim 2,2,0.45)
foreach(theme console manifold)
  foreach(fig 0 1)
    set(out "${OUT_DIR}/figurines-${theme}-${fig}.ppm")
    execute_process(COMMAND "${GUI}" ${fixture} --theme ${theme} --figurines ${fig}
                            --shot "${out}"
                    WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc
                    OUTPUT_QUIET ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
      message(FATAL_ERROR "figurines ${theme} ${fig} capture failed: ${err}")
    endif()
  endforeach()
  # The two bodies are different meshes, so the two frames must differ.
  file(MD5 "${OUT_DIR}/figurines-${theme}-0.ppm" old)
  file(MD5 "${OUT_DIR}/figurines-${theme}-1.ppm" new)
  if(old STREQUAL new)
    message(FATAL_ERROR "figurines ${theme}: --figurines 0 and 1 drew the same frame")
  endif()
endforeach()

foreach(fig 0 1)
  set(out "${OUT_DIR}/figurines-menu-${fig}.ppm")
  execute_process(COMMAND "${GUI}" standard --lab 0 --screen menu --width 640 --height 360
                          --figurines ${fig} --shot "${out}"
                  WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc
                  OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "menu capture with --figurines ${fig} failed: ${err}")
  endif()
endforeach()
file(MD5 "${OUT_DIR}/figurines-menu-0.ppm" menu0)
file(MD5 "${OUT_DIR}/figurines-menu-1.ppm" menu1)
if(NOT menu0 STREQUAL menu1)
  message(FATAL_ERROR "the lab-off menu draws no piece, yet it changed with --figurines")
endif()
