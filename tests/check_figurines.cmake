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

# 3. M28b: the level-of-detail profile. From the game camera a 360-px-tall frame draws
#    the army at reduced levels under the software profile and as authored under `full`,
#    so the two frames differ; each renders clean under the validation layers.
foreach(lod software full gpu)
  set(out "${OUT_DIR}/figurines-lod-${lod}.ppm")
  execute_process(COMMAND "${GUI}" standard --lab 0 --cinema --width 640 --height 360
                          --figurines 1 --lod ${lod} --shot "${out}"
                  WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc
                  OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "figurines --lod ${lod} capture failed: ${err}")
  endif()
endforeach()
file(MD5 "${OUT_DIR}/figurines-lod-software.ppm" lodSoftware)
file(MD5 "${OUT_DIR}/figurines-lod-full.ppm" lodFull)
if(lodSoftware STREQUAL lodFull)
  message(FATAL_ERROR "--lod software and --lod full drew the same 360-px frame")
endif()

# 4. M28b: the designer's BODY tab with a figurine open (the fixture variant carries the
#    shipped knight's body inline), under the validation layers: the game-sized window,
#    and a tall one (review round 1) in which the element step - `rounded`, `smooth
#    shading`, the 880 box height - is in frame rather than below the pane's fold.
foreach(shape "720;" "2000;-tall")
  list(GET shape 0 height)
  list(GET shape 1 suffix)
  execute_process(COMMAND "${GUI}" figurine_body --variants-dir tests/data/variants --lab 0
                          --screen body --piece knight --width 1280 --height ${height}
                          --shot "${OUT_DIR}/figurines-designer${suffix}.ppm"
                  WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc
                  OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "designer capture (${height} px) with a figurine body failed: ${err}")
  endif()
endforeach()
