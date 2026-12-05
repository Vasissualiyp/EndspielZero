# SPDX-License-Identifier: GPL-3.0-or-later
# M31.3: the tutorial's coach, hints, hub and card, on real captures (1920x1080). Every
# capture is made twice and must agree byte for byte and exit 0 (no validation message);
# the pixel claims are measured on the pictures:
#   - rung 3 lights the target cell (d4) and changes nothing far from the board;
#   - the coach is the only thing drawn by the lesson: with it off (`--coach 0`) the same
#     lesson differs only inside the top-centre band;
#   - after a wrong move UNDO is ringed (the dock band changes);
#   - captures default to lab off, so `--lab 0` is the default capture.
# M31.4 (lessons 3-6): the seam pin brightens lesson 3's rails (each rail's own box), the copy's
# g5 cell is lit on lesson 4 (rung 3 against rung 2, both pinned, so no rail can contribute) while
# a non-target copy cell is not, the shape differs from the flat board on lesson 5 and the pin
# brightens the rank band drawn on it, lesson 6 shows the check vignette, and the lab deploy of
# lesson 3 differs from its settled board and repeats byte for byte.
include("${CMAKE_CURRENT_LIST_DIR}/ppm_region.cmake")
set(DIR "${OUT_DIR}/tutorial")
file(MAKE_DIRECTORY "${DIR}")
function(shot name)
  foreach(take a b)
    execute_process(COMMAND "${GUI}" standard ${ARGN} --shot "${DIR}/${name}_${take}.ppm"
      WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
      message(FATAL_ERROR "${name} capture failed (${rc}): ${err}")
    endif()
  endforeach()
  file(SHA256 "${DIR}/${name}_a.ppm" ha)
  file(SHA256 "${DIR}/${name}_b.ppm" hb)
  if(NOT ha STREQUAL hb)
    message(FATAL_ERROR "${name}: two captures differ - not deterministic")
  endif()
  set(hash_${name} ${ha} PARENT_SCOPE)
  ppm_load(${name} "${DIR}/${name}_a.ppm")
  set(HEX_${name} "${HEX_${name}}" PARENT_SCOPE)
  set(W_${name} ${W_${name}} PARENT_SCOPE)
  set(H_${name} ${H_${name}} PARENT_SCOPE)
endfunction()

shot(r0 --tutorial 1)
shot(r3 --tutorial 1 --tutorial-hint 3)
shot(wrong --tutorial 1 --tutorial-wrong)
shot(solved --tutorial 2 --tutorial-solved)
shot(card --tutorial-card 1)
shot(hub --screen welcome)
shot(labless --tutorial 1 --lab 0)
shot(coach --tutorial 1 --hud-framing 0)
shot(nocoach --tutorial 1 --hud-framing 0 --coach 0)
shot(res --tutorial 2 --tutorial-solved --result --end-t 9)
shot(resless --tutorial 2 --tutorial-solved --end-t 9)
shot(x3 --tutorial 1 --ui-scale 3)
shot(x3r3 --tutorial 1 --tutorial-hint 3 --ui-scale 3)

# M31.4: lessons 3-6.
shot(l3r0 --tutorial 3 --hud-framing 0)
shot(l3r2 --tutorial 3 --tutorial-hint 2 --hud-framing 0)
shot(l4r0 --tutorial 4 --tutorial-step 1 --hud-framing 0)
shot(l4r2 --tutorial 4 --tutorial-step 1 --tutorial-hint 2 --hud-framing 0)
shot(l4r3 --tutorial 4 --tutorial-step 1 --tutorial-hint 3 --hud-framing 0)
shot(l5flat --tutorial 5)
shot(l5shape --tutorial 5 --tutorial-step 1)
shot(l5s0 --tutorial 5 --tutorial-step 1 --hud-framing 0)
shot(l5s2 --tutorial 5 --tutorial-step 1 --tutorial-hint 2 --hud-framing 0)
shot(l6 --tutorial 6)
# The solved card of a lesson that opens with a press step (the flag needs --tutorial-step 1, and
# a capture that did not solve exits nonzero), and it is not the unsolved step's picture.
shot(l4solved --tutorial 4 --tutorial-step 1 --tutorial-solved --hud-framing 0)
shot(l5solved --tutorial 5 --tutorial-step 1 --tutorial-solved --hud-framing 0)
if(hash_l4solved STREQUAL hash_l4r0 OR hash_l5solved STREQUAL hash_l5s0)
  message(FATAL_ERROR "a solved capture equals its unsolved step")
endif()
shot(l3settled --tutorial 3 --theme manifold --lab 1 --deploy-t 30)
shot(l3deploy --tutorial 3 --theme manifold --lab 1 --deploy-t 1.0)

if(NOT hash_r0 STREQUAL hash_labless)
  message(FATAL_ERROR "--lab 0 differs from the default capture")
endif()

# (Sampled sparsely: ppm_region.cmake is pure CMake and a full-frame diff takes minutes.)
# Rung 3: the d4 target is lit (box inside the cell), and the far left of the screen, off
# the board and the coach, is untouched.
ppm_diff(r0 r3 900 545 950 590 3 target)
ppm_diff(r0 r3 0 300 300 900 12 far)
message(STATUS "rung 3 vs 0: target cell ${target}, far ${far}")
# (ppm_diff reports thousandths of a code value.)
if(target LESS 5000)
  message(FATAL_ERROR "rung 3 did not light the d4 cell (mean diff ${target})")
endif()
if(NOT far EQUAL 0)
  message(FATAL_ERROR "rung 3 changed pixels far from the board (${far})")
endif()

# The coach is the only addition: nothing outside the top-centre band moved.
ppm_diff(coach nocoach 660 0 1250 190 6 band)
ppm_diff(coach nocoach 0 190 1920 1080 31 below)
ppm_diff(coach nocoach 0 0 650 190 9 left)
ppm_diff(coach nocoach 1260 0 1920 190 9 right)
message(STATUS "coach on vs off: band ${band}, below ${below}, left ${left}, right ${right}")
if(band LESS 3000)
  message(FATAL_ERROR "the coach panel is not drawn (band diff ${band})")
endif()
if(NOT below EQUAL 0 OR NOT left EQUAL 0 OR NOT right EQUAL 0)
  message(FATAL_ERROR "the coach changed pixels outside its band")
endif()

# A puzzle lesson has no result panel, even when one is asked for (M31.3 review 1): with
# `--result` the panel's region is the same as without it.
ppm_diff(res resless 1100 380 1700 820 8 resultpanel)
message(STATUS "--result vs not, on a solved puzzle lesson: ${resultpanel}")
if(NOT resultpanel EQUAL 0)
  message(FATAL_ERROR "a result panel is drawn over a puzzle lesson (${resultpanel})")
endif()

# At 3x the coach takes room from the board instead of covering it (review 2): the coach
# is a column right of x=1390, so the target is lit on the board to its left, and nothing moves
# in the far left column.
ppm_diff(x3 x3r3 800 530 970 700 4 board3x)
ppm_diff(x3 x3r3 0 300 470 900 20 far3x)
message(STATUS "3x rung 3 vs 0: board ${board3x}, far ${far3x}")
if(board3x LESS 2000)
  message(FATAL_ERROR "at 3x the lit target is not on the visible board (${board3x})")
endif()
if(NOT far3x EQUAL 0)
  message(FATAL_ERROR "3x rung 3 changed pixels far from the board (${far3x})")
endif()

# A wrong move rings UNDO: the dock band differs from the quiet lesson's.
ppm_diff(r0 wrong 760 1000 1160 1075 4 dock)
message(STATUS "wrong vs quiet: dock ${dock}")
if(dock LESS 100)
  message(FATAL_ERROR "no ring is drawn on UNDO after a wrong move")
endif()

# The screens differ from each other (hub, card, a lesson, the success card).
foreach(pair "hub card" "card r0" "r0 solved")
  separate_arguments(p UNIX_COMMAND "${pair}")
  list(GET p 0 a)
  list(GET p 1 b)
  if(hash_${a} STREQUAL hash_${b})
    message(FATAL_ERROR "${a} and ${b} are the same picture")
  endif()
endforeach()

# Lesson 3, rung 2: the file seam is pinned, so each rail (the diagonals either side of the
# board, measured in a box on the rail itself) is brighter than at rung 0; the board's middle
# and the far left column are untouched.
ppm_luma(l3r0 480 540 560 650 2 railL0)
ppm_luma(l3r2 480 540 560 650 2 railL2)
ppm_luma(l3r0 1240 640 1300 740 2 railR0)
ppm_luma(l3r2 1240 640 1300 740 2 railR2)
ppm_diff(l3r0 l3r2 1000 650 1100 750 4 l3mid)
ppm_diff(l3r0 l3r2 0 300 300 900 12 l3far)
message(STATUS "lesson 3 rail luma: left ${railL0} -> ${railL2}, right ${railR0} -> ${railR2}; mid ${l3mid}, far ${l3far}")
# (ppm_luma reports thousandths of a code value: the pin must add at least 5 levels.)
math(EXPR railLneed "${railL0} + 5000")
math(EXPR railRneed "${railR0} + 5000")
if(railL2 LESS railLneed OR railR2 LESS railRneed)
  message(FATAL_ERROR "the seam pin does not brighten lesson 3's rails (${railL0} -> ${railL2}, ${railR0} -> ${railR2})")
endif()
if(NOT l3mid EQUAL 0 OR NOT l3far EQUAL 0)
  message(FATAL_ERROR "the seam pin changed pixels away from the rails (${l3mid}, ${l3far})")
endif()

# Lesson 4, after the ADJ step: rung 3 lights g5 on the left copy (the box is the copy's g5
# cell, under the copied knight, found in the 1920x1080 capture), which is red there, and a
# cell of the copy that is not a target does not change. Rung 2 already carries the seam pin,
# so the comparison is against it and the rails cannot pass it.
ppm_diff(l4r2 l4r3 640 372 690 402 2 copycell)
ppm_diff(l4r2 l4r3 400 430 480 480 2 copyother)
ppm_rgb(l4r2 640 372 690 402 2 g5rgb2)
ppm_rgb(l4r3 640 372 690 402 2 g5rgb3)
list(GET g5rgb2 0 g5r2)
list(GET g5rgb3 0 g5r3)
message(STATUS "lesson 4 rung 3 vs 2: the copy's g5 ${copycell} (red ${g5r2} -> ${g5r3}), another copy cell ${copyother}")
if(copycell LESS 5000)
  message(FATAL_ERROR "the target is not lit on the ADJ copy (${copycell})")
endif()
if(NOT g5r3 GREATER g5r2)
  message(FATAL_ERROR "the copy's g5 does not turn red at rung 3 (${g5r2} -> ${g5r3})")
endif()
if(NOT copyother EQUAL 0)
  message(FATAL_ERROR "a non-target cell of the copy changed at rung 3 (${copyother})")
endif()

# Lesson 5: the shape is not the flat board.
ppm_diff(l5flat l5shape 700 250 1250 800 9 shapevsflat)
message(STATUS "lesson 5 shape vs flat: ${shapevsflat}")
if(shapevsflat LESS 10000)
  message(FATAL_ERROR "lesson 5 after SHAPE looks like the flat board (${shapevsflat})")
endif()

# Lesson 5 on the shape: the pinned rank seam reads (the band drawn across the torus is brighter
# at rung 2 than at rung 0 by a stated margin) and nothing far from the shape moves.
ppm_luma(l5s0 1040 540 1190 690 3 band0)
ppm_luma(l5s2 1040 540 1190 690 3 band2)
ppm_diff(l5s0 l5s2 0 300 400 900 12 l5far)
message(STATUS "lesson 5 shape rank band luma: rung 0 ${band0}, rung 2 ${band2}; far ${l5far}")
math(EXPR bandNeed "${band0} + 3000")
if(band2 LESS bandNeed)
  message(FATAL_ERROR "the seam pin does not read on the shape (${band0} -> ${band2})")
endif()
if(NOT l5far EQUAL 0)
  message(FATAL_ERROR "the seam pin changed pixels far from the shape (${l5far})")
endif()

# Lesson 6 starts in check: the red vignette is on the screen's edge; lesson 3 has none.
ppm_rgb(l6 0 300 24 800 6 edge6)
ppm_rgb(l3r0 0 300 24 800 6 edge3)
list(GET edge6 0 r6)
list(GET edge3 0 r3)
message(STATUS "left edge red: lesson 6 ${r6}, lesson 3 ${r3}")
if(NOT r6 GREATER r3)
  message(FATAL_ERROR "lesson 6 shows no check vignette (${r6} vs ${r3})")
endif()

# Lab on: the deploy of lesson 3's board differs from the settled board.
if(hash_l3settled STREQUAL hash_l3deploy)
  message(FATAL_ERROR "the lab deploy of lesson 3 is the same picture as its settled board")
endif()

# M31.5 (lessons 7-10), with its review fixes (round 1): every claim below is a measured box on a
# capture, not a hash comparison (a hash differs for any incidental reason: the coach's own
# text changes with the rung and the step, the theme changes with the lab).
#   - lesson 7: the camera rides the twist. The same mid-move capture with the follow camera
#     turned off (`--follow off`) differs over the shape, so the framing moved;
#   - lesson 8: rung 3 turns c2 red (red minus green rises in a box on the cell);
#   - lesson 9: AXES changes the board (both captures with the coach off, so only the board can
#     differ); at rung 3 the rook and the knight, both on the stack's front rank, are lit;
#   - lesson 10: the same two boxes; lab on is the neural VR (its floor is lit where the physical
#     rig and the lab-off board are dark) and it is a different picture from both.
function(red_rise a b x0 y0 x1 y1 step minrise label)
  ppm_rgb(${a} ${x0} ${y0} ${x1} ${y1} ${step} rgbA)
  ppm_rgb(${b} ${x0} ${y0} ${x1} ${y1} ${step} rgbB)
  list(GET rgbA 0 rA)
  list(GET rgbA 1 gA)
  list(GET rgbB 0 rB)
  list(GET rgbB 1 gB)
  math(EXPR riseA "${rA} - ${gA}")
  math(EXPR riseB "${rB} - ${gB}")
  math(EXPR delta "${riseB} - ${riseA}")
  ppm_diff(${a} ${b} ${x0} ${y0} ${x1} ${y1} ${step} changed)
  message(STATUS "${label}: red minus green ${riseA} -> ${riseB} (thousandths), box diff ${changed}")
  math(EXPR need "${minrise} * 1000")
  if(delta LESS need OR changed LESS 3000)
    message(FATAL_ERROR "${label}: the cell does not turn red (${riseA} -> ${riseB}, diff ${changed})")
  endif()
endfunction()

shot(l7settled --tutorial 7 --tutorial-step 2 --tutorial-solved --hud-framing 0)
shot(l7mid --tutorial 7 --tutorial-step 2 --tutorial-solved --move-t 0.5 --hud-framing 0)
shot(l7nocam --tutorial 7 --tutorial-step 2 --tutorial-solved --move-t 0.5 --follow off --hud-framing 0)
shot(l8r0 --tutorial 8 --hud-framing 0)
shot(l8r3 --tutorial 8 --tutorial-hint 3 --hud-framing 0)
shot(l9init --tutorial 9 --hud-framing 0 --coach 0)
shot(l9axes --tutorial 9 --tutorial-step 1 --hud-framing 0 --coach 0)
shot(l9r0 --tutorial 9 --tutorial-step 2 --hud-framing 0)
shot(l9r3 --tutorial 9 --tutorial-step 2 --tutorial-hint 3 --hud-framing 0)
shot(l10 --tutorial 10 --hud-framing 0)
shot(l10r3 --tutorial 10 --tutorial-hint 3 --hud-framing 0)
shot(l10flat --tutorial 10 --theme manifold --lab 0)
shot(l10rig --tutorial 10 --theme manifold --lab 1 --vr 0 --deploy-t 30)
shot(l10vr --tutorial 10 --theme manifold --lab 1 --vr-t 30)

# Lesson 7: with the follow camera the framing moves during the move, so the shape's whole box
# differs from the camera-off frame of the same instant, and from the settled board.
ppm_diff(l7mid l7nocam 300 200 1200 770 6 l7ride)
ppm_diff(l7mid l7settled 300 200 1200 770 6 l7move)
message(STATUS "lesson 7 mid-move, camera on vs off: ${l7ride}; vs settled: ${l7move}")
if(l7ride LESS 5000)
  message(FATAL_ERROR "lesson 7: the camera does not ride the twist (${l7ride})")
endif()
if(l7move LESS 5000)
  message(FATAL_ERROR "lesson 7: the mid-move frame equals the settled board (${l7move})")
endif()

# Lesson 8: c2 (a light square, the bishop's goal) turns red at rung 3; nothing far from the board moves.
red_rise(l8r0 l8r3 655 752 705 770 2 12 "lesson 8 c2")
ppm_diff(l8r0 l8r3 0 300 300 900 12 l8far)
if(NOT l8far EQUAL 0)
  message(FATAL_ERROR "lesson 8 rung 3 changed pixels far from the board (${l8far})")
endif()

# Lesson 9: AXES lays the boards out (both frames have no coach, so the board is all that moved).
ppm_diff(l9init l9axes 300 150 1300 1050 6 l9layout)
message(STATUS "lesson 9 after AXES vs initial, board region: ${l9layout}")
if(l9layout LESS 10000)
  message(FATAL_ERROR "lesson 9 after AXES looks like the initial layout (${l9layout})")
endif()
# The capture step in the stacked view: the rook (front rank of the bottom board) turns orange
# and the knight (front rank of the fourth board) turns red - both can be found and clicked.
red_rise(l9r0 l9r3 865 815 925 850 2 12 "lesson 9 rook")
red_rise(l9r0 l9r3 820 570 900 596 2 12 "lesson 9 knight cell")

# Lesson 10: the rook and the knight on the fronts of the first and last stacks.
red_rise(l10 l10r3 618 515 655 535 2 12 "lesson 10 rook")
red_rise(l10 l10r3 1222 880 1275 912 2 12 "lesson 10 knight cell")
# Lab on is the VR: its lucid floor lights the lower left corner (no board, no panel there),
# which the physical rig and the lab-off board leave dark; and the three pictures differ.
ppm_luma(l10vr 20 700 220 950 4 floorvr)
ppm_luma(l10rig 20 700 220 950 4 floorrig)
ppm_luma(l10flat 20 700 220 950 4 floorflat)
ppm_diff(l10vr l10rig 0 100 1920 1000 12 vrvsrig)
ppm_diff(l10vr l10flat 0 100 1920 1000 12 vrvsflat)
message(STATUS "lesson 10 corner luma: VR ${floorvr}, rig ${floorrig}, lab off ${floorflat}; VR vs rig ${vrvsrig}, vs flat ${vrvsflat}")
math(EXPR vrneed "${floorrig} + 8000")
math(EXPR vrneed2 "${floorflat} + 8000")
if(floorvr LESS vrneed OR floorvr LESS vrneed2)
  message(FATAL_ERROR "lesson 10 with the lab on is not the VR (floor ${floorvr}, rig ${floorrig}, flat ${floorflat})")
endif()
if(vrvsrig LESS 10000 OR vrvsflat LESS 10000)
  message(FATAL_ERROR "lesson 10 in the VR equals the rig or the lab-off grid")
endif()

# M31.6: the time lesson, the first game and the front door.
#   - lesson 11: rung 3 lights the knight's cell (its box changes, nothing far moves); solving it
#     draws a second row of boards (the lower left of the board region changes); the lab is the
#     VR (the lit lucid floor in a corner the lab-off board leaves dark);
#   - lesson 12: a game at ply 2 is not the opening (the board region and the ledger change), HINT
#     lights the computer's choice (the board changes, nothing far from it does);
#   - the hub with progress differs from the fresh hub in its lesson rows, and the main menu's
#     first-run caption makes its pane differ from the menu once a lesson is done.
shot(l11r0 --tutorial 11 --hud-framing 0)
shot(l11r3 --tutorial 11 --tutorial-hint 3 --hud-framing 0)
shot(l11solved --tutorial 11 --tutorial-solved --hud-framing 0)
shot(l11flat --tutorial 11 --theme manifold --lab 0)
shot(l11vr --tutorial 11 --theme manifold --lab 1 --vr-t 30)
shot(l12r0 --tutorial 12 --hud-framing 0)
shot(l12ply2 --tutorial 12 --hud-framing 0 --script "click e2\nclick e4\nengine")
shot(l12hint --tutorial 12 --tutorial-hint 1 --hud-framing 0)
shot(hubfresh --screen welcome)
shot(hubdone --screen welcome --tutorial-done pick-up,mate,door)
shot(menufirst --screen menu)
shot(menudone --screen menu --tutorial-done pick-up)

ppm_diff(l11r0 l11r3 1115 755 1170 825 3 l11cell)
ppm_diff(l11r0 l11r3 0 300 300 900 12 l11far)
message(STATUS "lesson 11 rung 3 vs 0: cell ${l11cell}, far ${l11far}")
if(l11cell LESS 5000)
  message(FATAL_ERROR "lesson 11 rung 3 did not light the knight's cell (${l11cell})")
endif()
if(NOT l11far EQUAL 0)
  message(FATAL_ERROR "lesson 11 rung 3 changed pixels far from the board (${l11far})")
endif()
ppm_diff(l11r0 l11solved 700 480 1100 780 4 l11row)
message(STATUS "lesson 11 solved vs start, where the second row appears: ${l11row}")
if(l11row LESS 10000)
  message(FATAL_ERROR "lesson 11 solved shows no new timeline (${l11row})")
endif()
ppm_luma(l11vr 20 700 220 950 4 l11floorvr)
ppm_luma(l11flat 20 700 220 950 4 l11floorflat)
message(STATUS "lesson 11 corner luma: VR ${l11floorvr}, lab off ${l11floorflat}")
math(EXPR l11need "${l11floorflat} + 8000")
if(l11floorvr LESS l11need)
  message(FATAL_ERROR "lesson 11 with the lab on is not the VR (${l11floorvr} vs ${l11floorflat})")
endif()

ppm_diff(l12r0 l12ply2 780 360 1020 480 2 l12moved)
ppm_diff(l12r0 l12ply2 1790 60 1900 200 2 l12ledger)
message(STATUS "lesson 12 at ply 2 vs ply 0: board ${l12moved}, ledger ${l12ledger}")
if(l12moved LESS 1000 OR l12ledger LESS 3000)
  message(FATAL_ERROR "lesson 12 at ply 2 looks like the opening (${l12moved}, ${l12ledger})")
endif()
ppm_diff(l12r0 l12hint 700 520 960 780 2 l12lit)
ppm_diff(l12r0 l12hint 0 300 300 900 12 l12far)
message(STATUS "lesson 12 HINT vs none: board ${l12lit}, far ${l12far}")
if(l12lit LESS 1500)
  message(FATAL_ERROR "lesson 12 HINT lit nothing on the board (${l12lit})")
endif()
if(NOT l12far EQUAL 0)
  message(FATAL_ERROR "lesson 12 HINT changed pixels far from the board (${l12far})")
endif()

ppm_diff(hubfresh hubdone 1000 160 1500 240 2 hubmarks)
message(STATUS "hub with progress vs fresh: ${hubmarks}")
if(hubmarks LESS 2000)
  message(FATAL_ERROR "the hub shows no progress marks (${hubmarks})")
endif()
ppm_diff(menufirst menudone 1000 280 1300 360 2 menuoffer)
message(STATUS "main menu, first run vs a lesson done: ${menuoffer}")
if(menuoffer LESS 10000)
  message(FATAL_ERROR "the main menu draws no first-run offer (${menuoffer})")
endif()
