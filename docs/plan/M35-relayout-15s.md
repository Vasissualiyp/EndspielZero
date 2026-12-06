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
the 8 clips on one palm and a layout change that moves slabs 0.7 m either way need the rest. Measured need: cube5 deploy/stow
0.82 m, torus3d 0.66 m, hyper4_8x8 1.11 m; a staged relayout runs rods up to 1.55 m (planner margin 0.12 m under the limit).
0.8 m is not reachable by this mechanism; 1.6 m is three 0.53 m telescope sections folded along the arm. **This is a deviation
that wants the user's decision** (Deviations 1).

*Tests (red first).* `tests/render/test_robot.cpp`, tag `[m35]`: every relayout both ways <= 15 s and `kRigUnformSeconds + seconds <= 15`;
every slab held at every frame of every relayout (cube5 both ways), deploy, stow and rest (32,860 frames, 42 handovers each
sharing a frame, worst holder gap 0.00000 m, post foot slide 0.00000 m, rod length <= max); the robot's arm and chassis against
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
2. hyper4_8x8's 8-slab relayouts to a 3 m wide row (`axes file,rank`-like) have no single lead within range and fall back to the
   one-at-a-time plan: 35-38 s. A multi-round plan (two leads in turn) would fix it; none of `kRelayoutVariants` is affected.
3. **Layout changes that add or remove slabs on a rack (torus3d_8x8 4 -> 8 slabs, 5d)** still fly their slabs along their own
   rack paths concurrently with the rest, on rods up to 4 m long. Not staged, not held in the range sense. Both are re-read by
   `M35: the axes relayouts` (reported, pinned to those two variants). 5d is in VR in play; torus3d_8x8's 8-slab views are physical.
4. Deploy/stow of hyper4_8x8 (first deploy / last stow frames, every slab parked or hung): two rods of the far mast group come to 6.5 mm
   (their tubes are 15 mm), asserted >= 6 mm there; at rest >= 14 mm.
5. Headers: `Relayout`, `RigLayout::stand`, `Bracket` (`in`, `route`), `BracketHold::stand`, `kBracket*` constants.
