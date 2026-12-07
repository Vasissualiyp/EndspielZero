# M32 - The robot arm, polished

Status: **planned 2026-12-03.** The user: "improve the robotic arm's model and animations - right now it is MUCH
better than before, but still could be improved". Implementer: Claude Fable; reviewed by Opus. Runs after M29.

Read first: `AGENTS.md`; `docs/plan/M26.8-robot-arm.md` (the quality bar and rules still apply: continuity,
speed caps, never appears from nowhere, docked on a floor pad, no entering the copies' footprint) and its Status
and the M26.5b Status; `src/view/robot.{hpp,cpp}`, `src/render/lab_rig.*`, `src/view/rig_deploy.*`,
`assets/lab/lab.toml`, `tests/render/test_robot.cpp`. Do NOT read anything under `../ChessBox_Steam/`.

## Work
1. **Look first.** Capture the robot in every phase with the game's capture tool (docked at the menu and library
   stations, rolling out, reaching, gripping, carrying a slab, setting it down, relayout, stowing, returning to the
   pad), bright and lit, crops at 4x, from a fixed camera. List what looks cheap, stiff, blocky, floaty or wrong.
2. **Model.** Raise the quality: more refined links (tapered, filleted, cable runs and hoses, actuator housings,
   bolt heads, panel seams), a better chassis and wheels (suspension, mudguards, bumpers), a gripper with
   convincing fingers and pads, readable status lights, wear and material variation. Closed, watertight meshes,
   enough polygons (smooth, no stripes, no gaps), same footprint and pad. Procedural data in the engine's own formats.
3. **Animation.** Natural motion: ease in/out on every joint (no linear or sudden starts), anticipation and
   settle (a small overshoot damped out), the body leaning with acceleration, wheels rolling without slip
   (wheel angle matches distance), the head looking where it reaches, coordinated joints (shoulder, elbow, wrist
   finish together), a gentle damped carry sway, a grip close that visibly seats the slab, idle micro-motion at
   the dock (status light pulse, a small servo twitch). All speed and acceleration caps of M26.8 hold.
4. **Tests first**: tests for every new rule (watertight meshes, continuity, caps, wheel no-slip, no jerk spikes
   above a recorded bound). A render-pixel test that the robot is drawn.

Iterate at least three times: look at the sheets, judge honestly, fix, re-render; record each iteration in the
Status. Sheets in `out/m32/`: bright, at least 1600 px wide, before and after. Performance within 5% of before
(lavapipe, dev build), recorded. Lab-off captures byte-identical. Gates: `precommit: OK`, `[render]`, `[app]`,
`[view]`, `ctest -L gui` serially. Status entry under M32 here; list this file in `.files`.
Commit: `render: the robot arm, polished - a finer model and natural motion (M32)`.

## Status
Planned 2026-12-03.

### 2026-12-06 - built (Claude Fable)

**1. Look first** (`out/m32/before/`, all taken with the fixed cameras of `m32sheet.sh`, 1920-2400 px
wide, lit `--room-light 2 --focus 1`; `b-dock-crops`, `c-grip-crops`, `d-wheel-crops`, `e-play-crops`
are 4x crops). What was cheap: the arm was two plain uniform tubes with gold cans glued on at the
joints and a cube for a shoulder block, a bare cylinder for a pedestal; the chassis a single chamfered
box with a flat painted strip and a hard dark contact plate; the wheels coin-thin discs with a white
bar; the gripper two gold blocks on a plate, no fingers or pads; nothing on the machine moved but the
joints themselves (no suspension, no head, no cables, no state light on the gripper, nothing idling at
the dock). Motion: the hand's quintic and the roll's smootherstep were already eased, but the body was
rigid under acceleration, the jaws closed and nothing else acknowledged the grip, and the docked robot
was a statue.

**2. Model** (`render::appendRobot` in `src/render/robot_draw.cpp`; templates in `assets/lab/lab.toml`).
The lab kit gained three closed unit shapes - `LabShape::Sphere`, `Taper` (a frustum, top radius
`kLabTaperTop` 0.36) and `Torus` (tube `kLabTorusTube` 0.2) in `buildLab` (`piece_mesh.cpp`), parsed as
`mesh = "sphere" | "taper" | "torus"` (`io::LabMesh`, same order, the slab batch still after them).
The robot: chassis body with a rubber bumper skirt round its foot, end bumpers, three panel seams on the
deck, a fender over each wheel; wheels as a torus tyre over a tread cylinder, a hub with a domed cap,
four hex bolt heads and a sidewall marker turning with the roll and the axle fork (the suspension is the
body's lean); a turntable with a bearing ring and four bolts, a tapered pedestal; the shoulder block with a
sensor head on a neck behind it (lens and a cyan eye); each joint an orange housing with an actuator can on
one side of the hinge and a cap on the other; a tapered upper arm and a round forearm, each with a drive sleeve; two hose runs
(bent tubes with a ferrule at each end) on the hinge side; a wrist ball on trunnions; the gripper with a flange, post,
palm, two fingers (metal finger, orange jaw block, rubber pad), the two mount plates and a state lamp.
Same footprint (chassis template 0.60 x 0.34, wheels, dock pad unchanged). Machine pieces: ~95 (was ~35).

**3. Animation** (`view::robotPose`, pure). `RobotPose::leanPitch/leanRoll`: the body rides a damped spring
(`kRobotLeanOmega` 10 rad/s, damping 0.28, 1 deg per m/s^2, capped at 2.5 deg) driven by the chassis'
own ground acceleration, integrated at a fixed 60 Hz grid along the track in `Track::ride` (the same
pass that gives the wheels' distance), faded to level over the last 0.3 s before the lock so the calm
pose is level; drawn on the body, turret and pedestal only - the wheels stay on the floor and the
shoulder (the IK) never moves. `headAt`/`look`: the head looks at its folded hand asleep, turns to the
slab's handle within `kRobotLookLead` 0.8 s of the approach (ahead of the hand: anticipation) and then
watches the grip; the turn is eased in angle. `squeeze`: the pads press 1.5 mm home over
`kRobotSqueezeSeconds` 0.25 after the jaws close, and the gripper's lamp goes white (open) -> green (held).
`view::robotIdle(seconds)`: at the dock the eye breathes (3.2 s) and the head makes a slow 3 deg / 1.7 deg
scan (9.6 s period); the presentation clock reaches it through `appendRig`/`appendDockedRobot`
(`gRigNow` in `main.cpp`). The hoses sag and lag the chassis' acceleration (the carry sway). Every joint
already finished together (one quintic through IK) - now tested. Caps: unchanged and still tested.

**4. Tests** (test first; red, then green): `tests/render/test_lab_mesh.cpp` (every kit shape closed -
each geometric edge in exactly two triangles, no degenerate triangle; the sphere/taper/torus unit
facts); `tests/unit/io/test_lab_doc.cpp` (the three shapes parse and serve as fallbacks, the shipped
templates and their materials, the footprint and pad unchanged; the "unknown mesh" probe is now
`blob`, since `sphere` is a shape); `tests/unit/view/test_robot.cpp` (`[m32]`: ease in/out of every
joint, the chassis and the jaws at the start and end of each motion, the three joints finishing
together; the lean bounded, continuous, inertial and settling, level when tracked; the head's gaze
asleep / leading / watching, continuous; the squeeze and the idle motion's bounds and period);
`tests/render/test_robot.cpp` (`[m32]`: jerk at 60 Hz under a recorded bound - chassis 9.9 m/s^3 pinned
at 15, loaded grip 30.6 pinned at 40, the head's turn <= 6 deg/frame and the lean's step <= 0.25
deg/frame over every physical variant's deploy and stow; the lean is the body's alone - twelve wheel
pieces centred on the axle every frame, the shoulder where the kinematics put it; >= 90 machine pieces
with the per-kind minimums, body and wheels inside the pad, idle moves only the head); the pixel test
`gui-lab-robot` gained a second pair: the reaching arm at 2.5 s against the seated robot at 12 s from
the fixed wide camera must differ in >= 250 sampled pixels of the arm's band.

**Iterations** (sheets `out/m32/after1/`, `after2/`, `after3/`, same cameras as `before/`):
- after1: a real machine at last - the skirt, seams and fenders read on the body, the fat torus tyres
  with caps and bolts replace the coins, the tapered pedestal and bearing ring, hoses along the arm,
  pads between the gold jaws, the green lamp under the seated slab. Honest faults: the sensor head was a
  near-black cube floating beside the shoulder housing (not on anything); the shoulder hose began a
  centimetre outside the motor cap, in the air; the bolts were too small and dark to read at 4x.
- after2: the head sits on a neck from the block's back, in the body's grey with a dark lens; the hoses
  start inside the motor cans; bolts 12 mm and light. What I see: the head with its cyan eye now reads as
  a sensor on the shoulder, looking down the arm at the gripper in the play pose; the hoses run from can
  to can. Still wrong: no bolts and no sidewall marker visible on the wheels at 4x, and the hoses, at
  16 mm with a knot at every joint, read as wires.
- after3: a true wheel close-up camera for sheet d; hoses 22/19 mm; the marker laid on the tyre's shoulder.
  What I see: the torus tyre with its rounded shoulder, hub ring and dome cap, hoses as tubes - but
  *still* no bolts: the wheel's local +z is the body's -y (a quarter turn about x), so the bolts and the
  marker were on the inner face, hidden between wheel and body. Fixed by sign.
- after4 (final): bolts and marker on the outer face, hex heads 12 mm, hoses with a ferrule at each end and
  no knots between. What I see: `d-wheel-crops` four bolt heads round the dome and the sidewall tab, turned
  between the 0.3 s and 0.7 s frames (the roll is readable); `b-dock-crops` the tapered pedestal, bearing
  ring and deck seams, the head on its neck behind the orange shoulder housing, the folded arm with its
  hose; `e-play-crops` the upper arm's taper and sleeve, the elbow can, the hoses as smooth tubes, the
  head watching the grip, the green lamp under the seated slab; `c-grip-crops` the rubber pad between the
  gold jaw and the light tab, closing from frame 1 to 2; `a-deploy-wide`/`a-stow-wide` the whole move with
  the machine recognisable at room scale and back on its pad at the end; `f-relayout` cube5's row carried
  by the same machine. Honest weak points: the hub cap is a bare dome; the sidewall tab sits 2 mm proud
  of the curved tyre face; the body's lean (<= 1.3 deg) is not perceptible in a still; the head is a
  plain box; nothing of the "wear" asked for beyond material variation (rubber skirt and pads, matte
  hoses, light caps and bolts, dark cans).

**Performance** (lavapipe, Debug dev build, 1280x720, `--bench-frame 30`, renderer ms; before: three runs,
after: five): lab menu (docked robot) 82 / 104 / 82 -> 80 / 84 / 86 / 87 / 81 (median +2.6 %); lab game at
rest (`--deploy-t 12`) 94.8 / 95.3 / 94.6 -> 106.7 / 103.1 / 101.0 / 97.3 / 98.8 (median +6.5 %, best run
+2.8 %); the reach (`--deploy-t 3`) 79.0 / 72.6 / 71.8 -> 79.3 / 80.7 / 83.9 / 87.5 / 87.2 (median +15 %).
**Over the 5 % budget in the game scenes - a deviation, recorded.** Measured cause: lavapipe pays per
triangle of lab geometry in a lab game whatever its screen size (fifty 1 mm spheres under the floor cost
+40 ms at the default LOD and +3 ms at `--lod full`, where the pieces' rasterisation hides the serial
vertex/setup work); the finer robot is ~10k triangles against the old ~3.5k. Trimmed to get here: hex
bolts as 50-triangle bevels instead of 128-triangle cylinders, four per wheel, the hidden tread disc
dropped, the strut dropped (the lean is the suspension), one cap per joint, hoses of 5 + 4 segments with
ferrules (short cylinders) instead of a sphere at every joint, the sphere 20 x 10 and the torus 20 x 12.
Getting inside 5 % would need the old part count; a GPU does not pay this.

**Lab-off**: eight captures (standard, torus, klein, cube5, hyper4 manifold; torus shape view; standard
console; the menu at 3 s, all `--lab 0`) byte-identical before and after (`out/m32/laboff-before.sha256`
vs `laboff-after.sha256`, `cmp` of the hashes).

**Gates** (through `g.sh`): `tools/precommit.sh` -> `precommit: OK`; `[render],[app],[view]` -> **1010
cases, 22,733,897 assertions, all passed**; `ctest -L gui` serially -> **86/86 passed** (4076 s);
`gui-lab-robot`: 1383 docked pixels differ from the empty pad, orange 35 / 0, and 459 differ between the
reaching arm and the seated robot (floor 250). Docked height 0.653 m (was 0.678).

**Deviations.** (1) A stow plays the slab path backwards, so its body lean is time-reversed (the body
leans into the acceleration instead of against it); a relayout's tracked robot has no ground track and
stays level. (2) The slab itself does not sway - it is held to 0.5 mm (M26.8) and its own path already
carries M25.3's latch drop, swing and settle - the carry sway is in the hoses and the body. (3) The lean
is faded out over the last 0.3 s before the lock so the calm pose is exactly level (a pinned pose keeps
whatever lean it is given). (4) Wheel no-slip holds on the deploy/stow track; a tracked (relayout) robot
still rolls by its distance from the play point, as before. (5) The pads' squeeze moves the pads and
fingers, not the slab (the grip stays exact). (6) `view/robot.*` and `render/robot_draw.*` have .cpp
files: no header-only deviation. (7) `tests/unit/io/test_lab_doc.cpp`'s unknown-mesh probe string was
renamed from `sphere` to `blob` (the assertion is unchanged).
