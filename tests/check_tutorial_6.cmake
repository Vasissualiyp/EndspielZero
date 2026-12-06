# SPDX-License-Identifier: GPL-3.0-or-later
include("${CMAKE_CURRENT_LIST_DIR}/tutorial_common.cmake")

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


# M31.6 review fixes (round 1).
#   - lesson 11 rung 3 in the VR: the knight's three jump targets (one on each board of the
#     row) are lit on the hologram boards, and nothing far from the boards moves (the lab
#     floor breathes by a hair under the lit cells' glow, so "far" has a stated tolerance);
#   - a curated row's last success card (PLAY A GAME in place of NEXT, the "Next: a game on"
#     line, the torus's second-pawn-row sentence) differs from a plain solved lesson's card in
#     the coach's text and button band, and the torus card from the standard card;
#   - at 3x (round 2) a finished game's card keeps the board on the screen: the coach docks
#     instead of taking the top, so a box on the centre of the board is wood, not background;
#   - the row's game starts clean: no coach, the top-centre band is the plain standard board's.
shot(l11vr3 --tutorial 11 --tutorial-hint 3 --theme manifold --lab 1 --vr-t 30)
shot(l2solved --tutorial 2 --tutorial-solved --hud-framing 0)
shot(rowstd --tutorial-row standard --hud-framing 0)
shot(rowtorus --tutorial-row torus --hud-framing 0)
shot(rowgame --tutorial-row standard --tutorial-row-game --hud-framing 0)
shot(plainstd --hud-framing 0)

ppm_diff(l11vr l11vr3 715 440 755 470 3 vr3a)
ppm_diff(l11vr l11vr3 1025 510 1065 540 3 vr3b)
ppm_diff(l11vr l11vr3 1037 665 1077 697 3 vr3c)
ppm_diff(l11vr l11vr3 0 300 300 900 12 vr3far)
message(STATUS "lesson 11 VR rung 3 vs 0: targets ${vr3a} ${vr3b} ${vr3c}, far ${vr3far}")
if(vr3a LESS 5000 OR vr3b LESS 5000 OR vr3c LESS 5000)
  message(FATAL_ERROR "lesson 11 rung 3 does not light the targets in the VR (${vr3a} ${vr3b} ${vr3c})")
endif()
if(vr3far GREATER 1500)
  message(FATAL_ERROR "lesson 11 rung 3 changed the VR far from the boards (${vr3far})")
endif()

ppm_diff(l2solved rowstd 700 120 900 190 2 rowcard)
ppm_diff(rowstd rowtorus 680 100 1260 190 2 rowtorusgloss)
message(STATUS "row's last card vs a plain solved card: ${rowcard}; torus vs standard: ${rowtorusgloss}")
if(rowcard LESS 5000)
  message(FATAL_ERROR "a row's last card looks like a plain solved lesson's (${rowcard})")
endif()
if(rowtorusgloss LESS 3000)
  message(FATAL_ERROR "the torus row's card shows no second-pawn-row sentence (${rowtorusgloss})")
endif()
ppm_diff(rowgame plainstd 660 0 1250 190 6 rowgameband)
message(STATUS "row game vs plain standard, the coach band: ${rowgameband}")
if(NOT rowgameband EQUAL 0)
  message(FATAL_ERROR "the row's game still draws a coach (${rowgameband})")
endif()
# Everything below the status panel (which names the computer as the opponent), not only the
# coach band: the opening array, nothing played, no panel moved.
ppm_diff(rowgame plainstd 0 100 1920 1080 6 rowgameframe)
message(STATUS "row game vs plain standard, below the status panel: ${rowgameframe}")
if(NOT rowgameframe EQUAL 0)
  message(FATAL_ERROR "the row's game is not the plain opening array (${rowgameframe})")
endif()

# M31.6 round 2: the success card at 3x. The status panel shrank to "WHITE WINS", the gap
# passed the old test and the 580 px coach went on top, leaving no board to centre.
shot(l2solved3 --tutorial 2 --tutorial-solved --hud-framing 0 --ui-scale 3)
shot(rowstd3 --tutorial-row standard --hud-framing 0 --ui-scale 3)
foreach(name l2solved3 rowstd3)
  ppm_luma(${name} 700 420 900 620 4 boardLuma_${name})
  message(STATUS "${name}: luma of a box on the board, in thousandths: ${boardLuma_${name}}")
  if(boardLuma_${name} LESS 55000)
    message(FATAL_ERROR "${name}: no board in the middle of the screen (luma ${boardLuma_${name}})")
  endif()
endforeach()
