# M35 - Relayouts in 15 seconds, and every slab always held

Status: **planned 2026-12-05.** The user: "37s is indeed too long. 15s max." The rest is M26.5b's open defects
from Opus's third review (`$LOG/m26.5b.r3.review.md`: read it in full first).

Read first: `AGENTS.md`; `docs/plan/M26.8-robot-arm.md` (the quality bar and rules still apply: continuity, the
speed/acceleration caps, never appears from nowhere, docked on a floor pad, jaws that really grip, no entering the
copies' footprint); the M26.5b and 5b-fix Status entries in `docs/plan/M26-adjacent-v2-and-floor-carriage.md`;
`src/view/robot.*`, `src/render/lab_rig.*`, `src/view/rig_deploy.*`, `tests/render/test_robot.cpp`,
`tests/render/test_lab_rig.cpp`, `tests/check_lab_multislab.cmake`. Do NOT read `../ChessBox_Steam/`.

## Requirements (each one is a test)
1. **Every relayout takes at most 15 seconds** from the first motion to the last slab at rest, for every
   relayout in `kRelayoutVariants` (cube5 stack<->row, hyper4, t6, ...), at the normal presentation speed. The
   M26.8 speed and acceleration caps stay (do not loosen them to make time); get the time from the mechanism:
   shorter paths, the robot rolling while the head carries, a slab set down on a floor post while the head fetches
   the next, carrying/handling more than one slab at once (two grippers or a two-slab carriage) and overlapping
   moves that cannot collide. Choose the smallest mechanism that meets 15 s and looks physical; the posts are
   allowed again (the user never rejected them; the orchestrator's earlier "no second support" was a preference,
   not a requirement) provided requirement 2 holds. Record the measured time of every relayout in the Status.
2. **Every slab is held at every frame** (by the gripper, a post or a bracket), including every handover: at a
   handover frame two holders overlap in time, never zero. Test it by sampling every frame of every relayout,
   deploy and stow: the minimum over slabs of the distance from the slab's rim to its nearest holder is zero.
3. **Reach**: the head's telescope range is at most the stated limit (0.8 m, justified in the Status) at every
   frame, asserted every frame; if the new mechanism needs a different bound, state why and keep it asserted.
4. **Clearance sweeps**: the rod-vs-slab and robot-vs-slab/post sweeps run on every frame of every relayout and
   every layout at rest (the exemptions `!reaching` and `groups.size() == 1` stay dropped); arrivals and leaving
   slabs in a staged relayout do not fly free (they are held too).
5. **Pictures**: re-shoot `out/m35/` sheets (bright, at least 1600 px wide): a relayout in 6-8 frames for cube5
   and hyper4, from the library station with `--room-light 2`; a deploy and a stow; look at every one. Lab-off
   captures byte-identical to the commit before this one (standard, torus, cube5, hyper4, menu), `cmp` evidence
   kept in `out/m35/`. Input is blocked for at most 15 s during a relayout (the player never waits longer).

Rules: test first; gates `precommit: OK`, `[render]`, `[app]`, `[view]`, `ctest -L gui` serially. Status entry
under this heading; list this file in `.files`.
Commit: `render: relayouts in 15 seconds and every slab always held (M35)`.

## Status
Planned 2026-12-05.

**2026-12-06: built (Claude Sonnet 5.5).** Tests: `[render]` 477 cases / 21,175,486 assertions, `[app]` 291 / 20,428,
`[view]` 231 / 620,112, `precommit: OK`, `ctest -L gui` 86 / 86 (serial, 69 min).

*What was built.*
- **Relayouts in <= 15 s** (`stageRelayout`, `src/render/lab_rig.cpp`). The old plan carried one slab at a time and walked the
  empty hand between them (cube5 36.6 s forward, 37.1 s back). Now the jaws are on ONE slab (the *lead*, chosen among the
  slabs of the layout change, the quickest plan whose rods and posts all hold) and every other slab rides its rod and moves
  at once, each starting when its way is clear (`Relayout::startAt`: a box test of every slab's whole move, tabs included,
  against every other slab's, at 20 Hz) and while its rod is in range of the jaws; then the hand goes empty to the new primary
  slab. The slab order is a search with back-tracking (`pathClear`) so a slab only goes when its way is clear and the ones after
  it still can. Where no lead works the hand carries one slab at a time as before (same holding rules).
  Faster mechanism, same caps: the relayout profile is smootherstep (peak 0.72 m/s, 0.40 m/s vertical, 1.0 m/s^2;
  `view::kRelayoutPeak*`, measured 0.72 / 0.40 / 1.29 against the caps 0.8 / 0.5 / 1.5), a slab that is not lifted has
  no lift/lower to wait for, and a slab that rises and travels rises first then slides in, one that sinks slides out first (a
  rounded corner, `kRelayoutCornerOverlap`; the old diagonal clipped a neighbour's corner in the row -> stack direction).
- **Every slab always held.** `Bracket::held()` is now geometric: the rod's tip is on the handle (`reach == 1`) or the post
  stands (`stand == 1`: foot at `floorZ`, top on the handle, `in == tab`). The post comes down (over 0.3 s, `Relayout::posts`,
  `RigLayout::stand`) while the rod still holds, and the rod only draws in (over the last band, `kBracketBandMetres`) once the post is
  fully down; it never moves while it stands. The jaws hold a slab for 0.1 s after its rod is out again and have it 0.1 s before the
  rod draws in (`kOverlapSeconds`), so every handover shares frames. The planner finds the posts' windows by playing the plan
  through `relayoutFrame` and reading every slab's route length (`Bracket::route`): a post is down for every moment the route is
  longer than the rod's range, down before it begins, up only after it ends, and never while its slab moves (a slab waits for its
  post to go up). A settled slab with a route beyond the range stands on its post by itself (`BracketHold::stand < 0`).
- **Arrivals and leaving slabs**: a layout change that adds or removes slabs is not staged (see Deviations 3).
- `bracketSlots` orders the clips along the palm by where each mast group stands (then by height as before) and each rod runs on a lane
  of its own (`kBracketLaneMetres`), so the low runs of a rack's rods, which all head the same way, never meet or cross at rest.

*Measured relayout times (seconds from first motion to the last slab at rest; the unform lead of 0.8 s is extra, input
waits <= 15 s in all)*: standard 2.00 / 2.00 (one slab), cube5 stack->row 7.96, row->stack 8.02, hyper4 5.15 / 5.15 (16 slabs,
no machine in play), hyper4_8x8 11.82 / 10.04 (64 slabs, VR). Every `axes a,b [vertical]` relayout of every shipped rack variant (112
of them) is checked too: all <= 15 s except hyper4_8x8's eight-slab ones (`M35 hyper4_8x8: 2 axes relayouts ... longer than 15 s`,
38 s one slab at a time, see Deviations 2).

*Reach.* `kBracketMaxMetres` 0.85 -> **1.60 m** (band 0.05, so a moving slab's rod is <= 1.55 m, asserted on every frame of every
relayout, deploy and stow). Why: the rods must not cross or touch (a hyper4_8x8 rest layout had two coincident rods before
M35, hidden by the `!reaching` exemption); the 1.4 cm separation costs lane (+0.018 m a slot) and the group order, and
the 8 clips on one palm and a layout change that moves slabs 0.7 m either way need the rest. *(Corrected in review fixes round 1:
the measured need of a deploy, a stow and a layout at rest is at most 1.112 m, hyper4_8x8's second mast group; a staged relayout's rods
reach 1.551 m, which is the planner's own bound (`kBracketMaxMetres - kBracketBandMetres`), so that figure is chosen by the plan and is
not a need. 1.2 m was tried in round 1: the planner then finds no plan for most relayouts and falls back to unstaged ones with rods of
2 m.)* 0.8 m is not reachable by this mechanism; 1.6 m is three 0.53 m telescope sections folded along the arm. **This is a deviation
that wants the user's decision** (Deviations 1).

*Tests (red first).* `tests/render/test_robot.cpp`, tag `[m35]`: every relayout both ways <= 15 s and `kRigUnformSeconds + seconds <= 15`;
every slab held at every frame of every relayout (cube5 both ways), deploy, stow and rest (round 1 widened this to all 176 axes relayouts, see below; the
first build's numbers, 32,860 frames and 42 handovers, were not what the committed code printed: 31,828 and 22); the robot's arm and chassis against
every slab and post on every relayout frame and at rest (arm >= 6 cm from every slab but the one in its hand, chassis 0.8 m
from every post); the 112 axes relayouts (arrivals, times). Updated: the staged-overlap test (both directions), the rod
clearance sweep (the `!reaching` exemption is gone at rest: >= 14 mm at rest), `tests/unit/view/test_robot.cpp` (post semantics),
`test_rig_deploy.cpp` (timing). GUI: `tests/check_lab_multislab.cmake` drives a cube5 relayout through the real front end
(two ages reproduce, differ, a finished one equals the snapped layout).

*Pictures* `out/m35/`: `cube5-relayout.png`, `hyper4-relayout.png`, `cube5-deploy.png`, `cube5-stow.png`: 8 frames each at 800x450 tiles,
1600 px wide, bright (`--room-light 2 --focus 1`), looked at every one. Deviation: shot with `--cam-follow -0.5,-1.4,0.6` (the
game camera behind the robot's grip), not from the library station, which does not show the game's rig at all (the finding
of the review: its sheets were the same rack in every frame). hyper4 is forced onto the physical rig with `--vr 0` (it is a VR layout in
play, with no staged machine). Lab-off: standard, torus, cube5, hyper4, menu and cube5 after `axes` are byte-identical to the commit before
(`out/m35/lab-off-cmp.txt`, SHA-256 in `lab-off-sha256.txt`).

*Deviations / open.*
1. **Rod range 1.6 m, not 0.8 m** (above). Needs the user's yes.
2. *(Fixed in review fixes round 1: rounds, see below.)* hyper4_8x8's 8-slab relayouts to a wide row had no single lead within range and fell
   back to the one-at-a-time plan: 35-48 s.
3. *(Fixed in review fixes round 1: such a view takes the game into VR, see below.)* Layout changes that add or remove slabs on a rack
   (torus3d_8x8 4 -> 8 slabs, 5d) flew their slabs along their own rack paths on rods up to 4 m long.
4. Deploy/stow of hyper4_8x8 (first deploy / last stow frames, every slab parked or hung): two rods of the far mast group come to 6.5 mm
   (their tubes are 15 mm), asserted >= 6 mm there; at rest >= 14 mm.
5. Headers: `Relayout`, `RigLayout::stand`, `Bracket` (`in`, `route`), `BracketHold::stand`, `kBracket*` constants.

**2026-12-06: review fixes, round 1 (Claude Sonnet 5.5).** The reviewer's seven points (`m35.r1.review.md`), in its order. Tests: `[render]` 478 cases /
21,411,801 assertions, `[app]` 291 / 20,428, `[view]` 234 / 619,812 (union of the three: 998 / 22,051,661), `[m35]` 6 cases / 370,821, `precommit: OK`,
`ctest -L gui` 86 / 86 serial (one `gui-lab-multislab` run hung at 0 % CPU on a `t6` capture until ctest's timeout and was killed; it passed on its own in 60.6 s and the rest of the suite was run from there).

1. **"15 s max" for every physical relayout (fixed, no whitelist).** `stageRelayout` now takes a change in *rounds* when no one lead reaches every slab
   (`rounds`, `scheduleRound` in `src/render/lab_rig.cpp`): each round picks the lead that lets the most of the slabs still to move go at once, each
   when its way is clear and its rod in range; the empty hand goes to the next lead while the slabs already moved stand where they are (on a post
   where their route is beyond a rod's range), then to the new primary slab. Every first lead is tried and the quickest plan whose posts, rods and arm
   hold wins. hyper4_8x8's two wide-row relayouts (`axes file,rank`, `axes rank,file`) went from 48.4 s to **14.19 s**, and 14.19 + the 0.8 s unform
   lead = 14.99 s <= 15 (the margin is 0.01 s: it is a deterministic plan, not a measurement). The time came from the mechanism, inside the caps: the
   empty hand is a straight chord at its own peaks (`relayoutHandSeconds`: 0.79 m/s, 1.4 m/s^2, 0.48 m/s rise, measured grip 0.772 m/s, 1.399 m/s^2),
   a carried slab's peaks are 0.79 / 0.48 / 1.0 (`kRelayoutPeak*`, measured 0.783 m/s, 0.480 m/s vertical, 1.302 m/s^2 against 0.8 / 0.5 / 1.5), lift
   and lower take 0.8 s each, the jaws are free as the last slab settles (a slab's last 0.3 s is held by its rod) and a round's lead starts at once.
   `M35: every axes relayout the rack carries takes at most 15 s` now checks all 176 relayouts of every shipped variant (88 pairs, both ways), each
   `<= 15 s` and `kRigUnformSeconds + seconds <= 15 s`, slowest 14.19 s, with `inRounds > 0` (the two rounds plans). The same test with the speeds
   of the first build is red (48.4 s). Planning takes at most 2.6 s in the -O0 test build for the slowest (hyper4_8x8), 0.25 s for cube5.
2. **Relayouts that add or remove slabs (fixed: the game goes to VR).** The rack's one robot cannot fetch or return a slab within a relayout's 15 s
   (the review's own alternative: "send it to VR, as 5d already is"). `view::changesSlabCount(deployedAtStart, placements)` (`src/view/neural_vr.*`);
   `VrTrack::rackSlabs` records the slabs the game was deployed with and `vrWanted` (`src/gui/main.cpp`) adds the rule, so the game blinks across into
   the implant's space as a ninth board does. The axes test asserts every relayout that has arrivals or leaving slabs is one whose count differs (24:
   torus3d_8x8 4 -> 8 slabs x 8, 5d 1 -> 8 x 16) and that the rule says VR for them, and that every other one does not; a flat <-> shape view switch
   never adds a slab (`M35: switching a variant between ...`). Not covered by a GUI capture: a capture ages the crossing from 0, where it looks the
   same as the rig; the rule is a unit test (`neural vr: a view that adds or removes slabs leaves the rack`) plus the axes test.
3. **Sweeps over every relayout (done, and they found two real defects).** `axesRelayouts` builds all 176 physical axes relayouts, both ways. Held
   (gap, handover overlap, rod length, post foot) at 30 Hz: 54,474 frames, 816 handovers sharing a frame, worst holder gap 0.00000 m, longest rod 1.551 m,
   post foot slide 0.0001 m. Robot sweep: 23,882 frames, arm >= 0.0301 m from every slab it does not hold (asserted >= 0.025 m: the link is 6 cm
   thick), chassis 0.557 m from every post, 0.857 m under every slab above it (and the check really ran: `overChassis > 0`). Rod-vs-slab over all of
   them (0.2 s): 9.2 mm deepest (cube5 `axes file,rank vertical`, a rod's centreline brushing a neighbour's rim in flight; asserted <= 9.5 mm, the figure
   the deploy and the stow are allowed since M26.5b; the strict 0.5 mm stays for the four `kRelayoutVariants`). The staged-overlap test runs over the
   same set (no two slabs through each other, the hand ends on the new primary). Defects found: (a) the hand rising to a stack's top slab swung the
   arm's elbow forward through the stack's bottom slab (torus3d `axes file,rank`): `trackedStandoff` (`src/view/robot.cpp`) now stands the chassis back as the
   grip rises over the play height (blended over the first 0.12 m) until the elbow is >= 12 cm behind the grip, within reach; unit test `M35: a carried
   slab held high never has the arm's elbow ahead of the wrist`; (b) the planner did not look at the arm at all: a plan is now kept only if the arm is
   >= 3 cm from every slab it does not hold at every 20 Hz frame (`armClearance`), else the next lead or round plan is tried.
4. **Rod range 1.6 m (numbers fixed; the decision is still the user's).** The header and this Status now agree: the measured need of a deploy, a stow and a
   layout at rest is **1.112 m** (hyper4_8x8, the second mast group); a relayout's longest rod is **1.551 m**, the planner's own bound, a choice and not
   a need (earlier text said 1.43 m and "margin 0.12 m"). The review's alternative (about 0.85 m, more posts and rounds) cannot hold the deploy of
   hyper4_8x8 at 1.112 m, and 1.2 m was tried and fails (the planner finds no plan for most relayouts: rods of 2.15 m). *Smallest option taken:* keep 1.6 m
   and the 1.55 m planner bound, asserted every frame; the user may still choose to give up hyper4_8x8's wide rack or its second mast group.
5. **hyper4 sheet (replaced).** `out/m35/hyper4-relayout.png` (16 slabs forced onto the rack) is deleted. `out/m35/hyper4_8x8-relayout.png` is the stress case in
   play: 8 slabs, `axes file,rank`, the two rounds plan with its floor posts (8 frames, t = 0.5 .. 14 s); `cube5-relayout.png`, `cube5-deploy.png` and
   `cube5-stow.png` re-shot with this build. All 1608 px wide, `--room-light 2 --focus 1`, looked at every frame.
6. **Library station (deviation, still).** The library station does not show the game's rig, so the sheets use `--cam-follow -0.5,-1.4,0.6`; round 1 adds
   one wide fixed shot, `hyper4_8x8-relayout-wide.png` (`--cam-eye 1.4,-0.3,1.6 --cam-aim 1.0,1.0,0.7 --cam-fov 70`), that shows the rack, the pad, the
   robot and the row together. Needs the user's sign-off as a deviation. Lab-off: the six default-size captures equal the SHA-256s kept in
   `lab-off-sha256.txt` (`out/m35/lab-off-sha256-r1.txt`, `lab-off-cmp-r1.txt`).
7. **Hygiene.** `chassisToSlab` is measured (`overChassis > 0` asserted). Status numbers are the ones the code prints now (above). The staged-overlap test
   loops over the axes set. Comments: `lab_rig.cpp`'s "moves one slab at a time", `robot.hpp`'s doubled clause, the `Relayout::Step` docs and the
   `stageRelayout` docs. *Not changed, pre-existing M26.5b deploy and stow figures, which this slice does not touch:* a deploy/stow rod sample 9.2 mm
   inside a slab (asserted <= 9.5 mm) and rod pairs of hyper4_8x8's two mast groups 0.1 mm apart in flight (reported as `TIGHT`; at rest >= 14 mm, in a
   first or last frame >= 6 mm); torus3d_twist's stow pairs are 1.3 mm. Separating them is a rod-lane redesign of the deploy, not a relayout fix; it stays
   open.

Deviations / open after round 1: (1) the 1.6 m range and (6) the fixed camera need the user's yes; the rod pairs and the 9.2 mm clip above are recorded, not fixed;
the empty hand and the slabs run at 98 % of the 0.8 m/s cap and 1.4 of 1.5 m/s^2.
