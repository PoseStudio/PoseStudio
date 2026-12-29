# The IK harness

`PoseStudioIkHarness` tests the full-body IK without the application around it. It has two parts:

- **unit phases** for the IK math and the solver (Euler round trips, the body graph, the support
  polygon, the joint-space solver, the report's own verdict on a gate), for the rig standard's
  roles and name rules on stick figures built in code, and for the soft body's acceleration
  reader — which need nothing but the executable, and
- a **drag-loop simulator** that runs the application's own posing loop — `Armature::beginIkDrag`,
  one `dragIkTo` per 60 Hz tick through the shared `IkCursorFilter`, `settleIkTick` until it is
  still, `endIkDrag` — on a skeleton **dumped from an imported figure**, and gates what it measures:
  where the grabbed joint ended, what the feet did, how far anything jumped in one tick.

It links `posestudio_ik`, the library the application links (no Qt, no Vulkan), so what it drives
is the application's own object code. The gates are **regression guards set from measured
behaviour**, not specifications: each records what a gesture did when it was last looked at and
found right, with the reason beside it in the source.

It complements the in-app scripted tests of `tools/ikscripts` and never replaces them: numbers
here, pictures there. A posing change is run here on every rig, and then looked at there.

## The files

| File | What is in it |
| --- | --- |
| `ikharness.cpp` | the command line, `--list`, the `--custom` ad-hoc scenario, `main` |
| `report.{h,cpp}` | `Gate`, `Report`: one phase = a name and its rows; the verdict; `--only` |
| `simulator.{h,cpp}` | `Scenario`, `RunResult`, `runScenario`, the idle-joint pass `runIdleMetrics`, bone names (`resolveBone`), the body mesh |
| `scenariorun.{h,cpp}` | `ScenarioRun`: ONE scenario run and measured, a method per step of the run |
| `simulator_detail.h` | what `simulator.cpp` and `scenariorun.cpp` share (the scripted cursor, its noise) |
| `unitphases.{h,cpp}` | the unit phases |
| `realphases.h` | `realPhases(report, bones)`: the entry point of the real-figure phases |
| `realphases_detail.h` | the `RealPhases` class and the measures the phases share |
| `realphases.cpp` | the class's helpers, the rest pre-pose, the floor scenarios' sizing, `runAll` |
| `realphases_basic.cpp` | the rig's roles, hand gestures, pose utilities and dials, user pins, grabs, the soft body's fields, the tail |
| `realphases_arm.cpp` | the arms, lifting her off the floor |
| `realphases_floor.cpp` | crouches, live contacts, the kneel family, sitting |
| `realphases_legs.cpp` | self-collision, the feet, knee and elbow drags, pelvis drags |
| `realphases_matrix.cpp` | the touch matrix: every part brought to every other, read by one skin-gap measure |
| `realphases_skin.cpp` | the skin shell: parts dragged, pinned or joined against each other |
| `realphases_tied.cpp` | wrists and ankles joined at once (seven gestures, with the solver's work a tick), and held drags that must come to rest |
| `realphases_touch.cpp` | the arm laid on the trunk's own skin (the back, the belly, the upper chest), and — the only phases run with the soft body's breasts on — a limb pressing on a breast |
| `realphases_trunk.cpp` | the trunk |
| `sweep/` | the character sweep: `dump.sh`, `run.sh`, `summarize.py` (below) |

## Getting a skeleton dump

Run the application with a figure on its command line and `POSESTUDIO_DUMP_SKELETON=<path>` set.
It writes two files:

- `<path>` — one bone a line: `name parent order tx ty tz ox oy oz min×3 max×3 limited×3`, with an
  optional trailing `role=<name>` (`Armature::dump` / `Armature::loadDump`): the name, the parent's
  index, the rotation order, the local bind translation, the orientation in degrees, the limits
  and which channels are limited.
- `<path>.mesh` — the figure's body mesh sample. The rig fits its self-collision volumes and floor
  clearances to it, as the application does at import. Without the sidecar the harness says so
  (`[info] no body mesh sidecar`) and runs on skeleton-sized volumes. Since 2026-12-06 each point
  carries the render mesh's normal (`x y z bone nx ny nz`, version 2): the skin shell orients its
  fields by it where the bone's own way out cannot tell (skinshell.cpp). A first-version sidecar
  (`x y z bone`) is still read, with no normals: the shell is then as it was before — re-dump to
  test what the normals change.

Dump the **base figure**, unmorphed: the gates are calibrated on base figures. A morphed character
is a subject of the sweep (below), not a regression signal. Re-dump after any change to the dump's
format or to what the import does to a skeleton.

A dump is a vendor's rig data. **Keep dumps outside the repository**, and never name one in a file
that is committed.

## Running it

```
PoseStudioIkHarness                         the unit phases alone
PoseStudioIkHarness <dump>                  everything
PoseStudioIkHarness <dump> --verbose        ... with the information rows and motion profiles
PoseStudioIkHarness <dump> --only kneel     the phases whose key contains "kneel"
PoseStudioIkHarness <dump> --only =kneel    the phases of exactly that key
PoseStudioIkHarness --list                  the keys, by family, in running order
PoseStudioIkHarness <dump> --skin-slices <folder>   the skin shell's fields as pictures, and nothing else
```

`--skin-slices` writes one `.ppm` per bone that has a skin field (the folder is made if it is not
there): three middle slices of the field side by side — inside the skin red, outside grey with a
ring every centimetre, the surface black, a node that is not this bone's own skin tinted blue —
and prints the shell's size, its build time and its self-check. It is how to LOOK at what the
solve is asked to keep parts out of.

The dump may also be named in `POSESTUDIO_IK_SKELETON`; an argument wins. The exit code is 0 when
no phase failed, 1 when one did, 2 for a command line the tool does not understand (it prints its
usage; `--help` prints it too).

`ctest` runs two tests: `ik-harness` (everything; shown as **Skipped** when no dump is named in
`POSESTUDIO_IK_SKELETON`, by the line `[SKIP] [real] figure phases (no skeleton dump ...` — do not
reword that line) and `ik-harness-unit` (`--only "[unit]"`, which always runs).

The engine's own `IK_...` probes are read from the environment, so a rejected variant is one
variable away: `IK_JS_NO_AKIMBO=1 PoseStudioIkHarness <dump> --only hand-lay`.

### The keys

`--only <text>` selects phase BLOCKS by the key each asks for, not by the names they print, and by
substring: `--only kneel` runs `kneel`, `kneel-allfours`, `kneel-heels`, `kneel-limb`,
`kneel-stand` and `kneel-foot-up`; `--only =kneel` runs `kneel` alone. One key often covers several phases (a block of
related gestures). `--list` prints them from the code itself:

| Family | Keys |
| --- | --- |
| unit phases | `[unit] euler`, `[unit] graph`, `[unit] balance`, `[unit] zero-euler`, `[unit] solver`, `[unit] gates`, `[unit] roles`, `[unit] names`, `[unit] accel-reader` |
| the rig standard's roles | `rig-roles` |
| hand gestures | `bench`, `gentle`, `depth` |
| pose utilities, the dials | `utilities`, `transform-dials` |
| the arms | `arm-raise`, `tiptoe`, `arm-swing`, `group`, `group-release`, `scoped`, `hand-lay`, `girdle` |
| lifting her off the floor | `suspension`, `suspend-lower`, `walk-lift-land`, `hips-liftoff`, `head-liftoff`, `hang-feet`, `lift-after-steps` |
| crouches | `crouch-push`, `stand-up`, `hip-crouch` |
| live contacts, the kneel | `hands-plant`, `hands-rise`, `kneel` |
| from a kneel | `kneel-allfours`, `allfours-up`, `prone`, `kneel-heels`, `kneel-limb`, `repeat`, `lunge`, `kneel-stand`, `kneel-foot-up`, `sit-stand` |
| self-collision | `arm-across`, `leg-across`, `arm-vs-arm`, `shin-across`, `legs-cross`, `fk-collide` |
| the skin shell | `skin-collide` (six phases: a hand pushed into a thigh and across the lap; the wrists joined and pulled into the lap, and a crouch with them there; a foot dragged through the other foot; the ankles joined; a hand joined to its thigh through a crouch; leg against leg — a knee dragged into the other knee, with the knees of a sit on the floor reported beside it — each gated on how deep one part's skin stands inside another's) |
| wrists and ankles joined; a held drag at rest | `tied-both` (seven phases, one a gesture, each from the same scene — the wrists joined in front of her, the ankles joined: the hands pulled into the lap, the hips taken down, the hands raised, the chest bowed, a knee drawn out, a foot taken forward, a hand taken to the side — gated on the joined pins, the skin, the jumps, the hold coming to rest and, where the solver as it was and as it is are far apart on every rig, its work a tick), `hold-rest` (three phases: a hand held with the cursor inside the belly, a hand held in front of the hip, and a held drag that rests and follows again when the cursor moves) |
| the arm on the body; a limb on a breast | `arm-touch` (three phases: the hand laid on the small of the back, on the lower belly and on the upper chest — each three legs, out, across, in, AIMED AT THE BODY'S OWN SKIN: the place is found by marching to the trunk's skin on a probe of the figure, `Armature::trunkSkinAt`, and the cursor ends four centimetres under it — gated on how far the palm's skin stands from the trunk's skin at the end, `RunResult::trunkGapEnd`, and on how far the head was pushed AWAY from the hand: the body is not pushed over by its own arm; a body that bows TOWARD a place its arm cannot reach is the reach's own and is reported), `breast-press` (two phases, `Scenario::softBreasts`: a hand pressed onto the far breast moves it and leaves no limb standing in it as shown; a hand raised under its own side's breast lifts it — sized by the breast's own underside and by how far it gives, `Armature::breastGiveUpOf`, and gated from two thirds of the base figure's fullness — skipped on a figure with no breast on the side asked about) |
| every part brought to every other | `touch-matrix` (sixteen phases, `realphases_matrix.cpp`: THE TOUCH MATRIX — the hand to the cheek, the forehead, the chin, the side of the neck and the top of the head; to the other shoulder and upper arm; to the buttock; across the belly to the other side of the waist; the elbow drawn in against the waist, behind the back and across the chest; arms crossed; the knee raised to the chest; the heel to the buttock; a crouch into the hanging arms. Each gesture is AIMED AT THE TARGET PART'S OWN SKIN (`Armature::limbSkinAt` on a probe of the figure) with the cursor ending three centimetres under it, and reads ONE measure whatever rule holds the pair — the least distance between the two parts' skins as built, `Scenario::gapPairs` -> `RunResult::gapPairsEnd` (`Armature::skinGapOfParts`) — beside how far the body holds the target from the cursor: a gap with the target held back is a collision BEFORE touch, a gap well below zero a part THROUGH the other, a gap with the target reached says nothing. Gated where the skin shell holds the pair (6 mm either way; 12 where an idle arm's capsule or a forearm's lever is the rule, with the reason at the site), REPORTED for the pairs nothing holds (a thigh against the belly, an arm that hangs idle). The upper arm against the trunk — reported until 2026-12-08, 2-5 cm in, when the torso's capsules held it — is the skin's since, by the half-centimetre give it is allowed (`IK_SKIN_NO_UPPER_ARM_TRUNK=1` puts the capsules back and the elbow's three gestures read 18-47 mm in again). A SHORT gap is reported, not gated, where the moved arm rests against ANOTHER part — its forearm on the breast it crosses, its thumb on the collar: `the moved arm's nearest other contact`, read with the fingers counted (`Scenario::GapPair::fingers`) — since a hand that rests on something has not been stopped in the air. And EVERY gesture's hold must COME TO REST: `after the mouse-up: worst single-tick step` at most 1 mm. With `IK_SKIN_NO_ARM_HEAD=1` the cheek, forehead and top-of-the-head phases fail; with `IK_JS_HAND_LAY_SHARE_FREE=1 IK_JS_HAND_LAY_NORMAL_FREE=1` the rest row fails at the chin on two of the reference rigs; with `IK_SKIN_ARMS_NO_UPPER=1` the arms-crossed phase fails on four. `IK_HARNESS_MATRIX_ONLY=<text>` runs only the gestures whose name contains the text (`=<name>` for the one of that name): one gesture's traces) |
| sitting on the floor | `sit`, `floor-seat` |
| the feet | `deep-crouch`, `hover-heal`, `strained-release`, `foot-lift`, `foot-place` |
| knee and elbow drags | `knee-drag`, `elbow-drag` |
| pelvis drags | `hip-sway`, `hip-hinge`, `girdle-grab`, `hip-back-walk`, `walk`, `chest-step` |
| the trunk | `reach-down`, `lifted-foot`, `limb-grab`, `crouch-lean`, `posed-start`, `seated`, `trunk-bow`, `trunk-bow-up`, `head-right`, `trunk-follow` |
| user pins, tremble | `pin-hand-drag`, `pin-hand-crouch`, `pin-foot-chest`, `pin-hands-trunk` (three phases: pinned hands under chest and head drags, no lift-off against a pin, a pinned toe or fingertip under its own foot's or hand's drag), `joined-pins` (four phases: the wrists pinned to each other and an elbow, a hand, the hips and a Ctrl-drag pulled; one wrist pinned to the world as well; the PIN POINTS moved off their joints — wrist points up the forearms, a link between the palms; the pairs' bookkeeping, their pin points and the snapshot's rows), `tremble-slow`, `tremble-med` |
| what a grab lands on | `eye-grab`, `pectoral-grab`, `digit` |
| the soft body's fields | `fold-weights`, `thigh-field` |
| the tail | `head-straighten`, `child`, `landing`, `hold-still` |

### One ad-hoc drag: `--custom`

For looking at a behaviour before it becomes a gated phase:

```
PoseStudioIkHarness <dump> --custom <bone> <dx> <dy> <dz> <moveTicks> <holdTicks> [<pin> ...]
        [--pose <bone> <x> <y> <z>]...     an FK pre-pose (degrees), before anything else
        [--before <bone> <dx> <dy> <dz>]... a drag made and RELEASED before the measured one
        [--share <0..1>]                    grab the bone's body that share of the way along its segment
        [--pin-after]                       set the pins after the --before drags, not before them
        [--ctrl]                            make the drag with Ctrl held (the grabbed chain alone; the hips: the figure move)
        [--join <bone> <bone>]...           pin the two joints TO EACH OTHER (a joined pin), where the pins are set
        [--join-at <bone> <share> <bone> <share>]   the PIN POINTS of the --join before it: each moved onto that bone's limb
                                            segment, that share of the way along it ("-" for a bone: that end stays at its joint)
        [--to-rest]                         take the joint back to where it sat before the --before drags
        [--return <ticks>]                  bring the cursor back to the start, then hold
        [--hover <m>] [--scale <s>]         a hovering figure; a scaled skeleton
```

Offsets are metres in world axes (x her left, y up, z the way she faces), from the grabbed point.
For example, a kneel made and let go of, then the chest taken forward and down with a hand pinned:

```
PoseStudioIkHarness <dump> --custom chest 0 -0.25 0.30 100 60 lHand --before hip 0 -0.45 0.20
```

The run is reported in full, as under `--verbose`. Name a bone by its canonical name (the
reference generation's, e.g. `lHand`, `chest`, `hip`) or by the rig's own id.

## Reading the output

```
[PASS] [real] gentle side pull (lHand +10cm x)
       feet drift (mm)                        0.0179  <= 10.0000
       hip displacement (mm)                  9.9734  <= 12.0000
       steps                                  0.0000
[FAIL] [real] ...
       hand-to-cursor at rest (mm)           31.2000  <= 5.0000   <-- FAIL
[SKIP] [real] ... (the reason)
221 phase(s): 0 failed, 0 skipped
```

- A phase is one line — `[PASS]`, `[FAIL]` or `[SKIP] name (why)` — and its rows under it.
- A **gated row** is `label  value  <= limit` or `>= limit`; a row that misses is marked
  `<-- FAIL` and fails its phase. A value that is not a number (a solve that blew up) fails.
- An **information row** is `label  value` with no limit. It is printed only under `--verbose`
  and never fails anything. Every real-figure phase ends with the leg diagnostics (knee twist,
  knee inward, knee tremble, the planted feet's rotation), the head's gaze and the left/right
  asymmetry the pose gained — gated where the phase says so, information elsewhere.
- `run failed: <why>` or `bone not found: <name>` as a phase's one row means its scenario could
  not run on this rig, or a measure's bone is missing: the phase fails rather than gate on zeros.
- Under `--verbose` each run prints, BEFORE its phase's line, one line per segment of its cursor
  path (ticks, mean and worst lag of the grabbed joint behind the cursor, its oscillation, the
  worst single-tick move of any joint, its speed changes) and a `settle` line (ticks, worst step,
  worst pin error, steps taken, whether she was lifted off).
- `[info]` lines say what the run was made with: the skeleton, the body mesh, a T-pose rig's arms
  being lowered before every phase, a rig lopsided at rest (its symmetry gate is off).
- The last line is the verdict: `N phase(s): F failed, S skipped`.

A phase that cannot run on a rig (a bone the rig lacks, a floor scenario that cannot be sized)
says so with a `[SKIP]` row; it never just disappears.

## The trace probes

Environment variables that make a run print more. None changes a measurement.

| Variable | Prints |
| --- | --- |
| `IK_HARNESS_POSE_TRACE=1` | the pose at the first six ticks in which a joint moves over 30 mm, and at mouse-up the joints the drag rotated most; `=<n>` (over 6) that many ticks instead |
| `IK_HARNESS_POSE_TRACE_MM=<mm>` | lowers that 30 mm threshold |
| `IK_HARNESS_EULER_TRACE="lFoot,lToe"` | those bones' channels at the drag's start and end, with their limits and place |
| `IK_HARNESS_LEG_TRACE=1` | the leg diagnostics every tick |
| `IK_HARNESS_EULER_TICKS="lThigh,lShin"` | with the leg trace: those bones' channels every tick |
| `IK_HARNESS_ARM_TRACE=1` | the left arm's channels and the hand's place, every tick |
| `IK_HARNESS_TRUNK_TRACE=1` | the cursor, the grab, the hip, a knee, the pins and the spine, every tick |
| `IK_HARNESS_SOFT_BREASTS=1` | lever: EVERY scenario runs with the soft body's breasts on, as the application ships (the harness's default is the engine as it was: off, but for the phases that ask). What a full bust does to a gesture when it gives, beside what it does rigid |
| `IK_HARNESS_TICK_TIME=1` | with `--verbose`: after each scenario, the engine's own time per tick of the measured drag (mean and worst, in ms). The application's budget is 16 ms a tick. Timings differ from run to run, so a report made with it is not one to compare byte for byte. `=2` also prints every tick's own time on stderr (`[tick] <n> took <ms>`): whatever the engine's traces printed for a tick lies between two of those lines, so a slow tick can be read (with `IK_JS_LM_TRACE=1`: how many descents, dampings and trials it took) |
| `IK_JS_TIME_TRACE=1` | prints, when the run ends, where the solver's time went — the plane source at a linearization and at a trial, the linearization, the step's passes (and of them the factorization), a trial's kinematics and cost — and how often each ran: descents, iterations, dampings, passes, trials, how many trials were refused and how many of those unread. Read it before a solver change is made for speed |
| `IK_HARNESS_VOLUME_TRACE=1` | the deepest joint inside a body volume, every tick |
| `IK_HARNESS_PENETRATION_TRACE=1` | every joint that goes over 1 cm through the floor, as it does |
| `IK_HARNESS_ASYMMETRY_TRACE=1` | the left/right pairs over 2 cm apart at a run's start; `=2` also the worst pair per tick once it passes 5 mm |

THE SKIN SHELL has probes of its own, read by the engine (so they work in the application too):

| Variable | Does |
| --- | --- |
| `IK_SKIN_TRACE=1` | prints the shell as it is built (a line per field), the pairs of parts a rig asks about, and each tick the drag target is held off the cursor by skin (and whose) |
| `IK_SKIN_WALK_TRACE=1` | prints every step of the drag target's walk toward the cursor: how far it has to go, what the skin pushed it back by, whose skin against whose — what to read when a dragged joint will not go where it is asked |
| `IK_JS_NO_SKIN_ROWS=1` | A/B: the solve gets no row from the shell |
| `IK_JS_NO_SKIN_CLAMP=1` | A/B: the drag target is not kept out of skin |
| `IK_NO_SKIN_SHELL=1` | A/B: no shell is built at all (the skin measures then read 0) |
| `IK_SKIN_NO_REDISTANCE=1` | A/B: the fields as first written, not made true distances |
| `IK_SKIN_NO_MESH_NORMALS=1` | A/B: the fields' samples oriented by the bone's way out and the vote alone, the render mesh's normals unread (skinshell.cpp, 2026-12-06: under a full, hanging breast the chest bone's strip of the underside was oriented up into the breast, and its field called a block of air 5 cm deep "inside the chest"). `IK_SKIN_TRACE` prints how many samples each field turned |
| `IK_SKIN_CLAMP_WHOLE_PART=1` | A/B: a dragged elbow's or knee's whole segment is carried with the drag target |
| `IK_SKIN_NO_ARM_HEAD=1` | A/B: a forearm and a hand are kept out of the head and the neck by the one capsule that stood for them, the face rig's skin in no field, as before 2026-12-07 (implied by `IK_SKIN_NO_ARM_TRUNK`; the touch matrix's cheek, forehead and top-of-the-head phases fail: the hand sinks 2-4 cm in or stops short) |
| `IK_SKIN_CLAMP_HEAD_FINGERS=1` | A/B: against the head the dragged hand's target is placed for its fingers too, as against the trunk (a hand raised to the cheek then pushes the body 7 cm away) |
| `IK_JS_HAND_LAY_HEAD_POINT_NORMAL=1` | A/B: a hand laid on the head reads the skin's normal at one point, not over a palm's width |
| `IK_SKIN_HEAD_PACE_AS_TRUNK=1` / `IK_SKIN_HEAD_SHALLOW_PACE=<m>` | A/B and lever: the pace at which a target only just under the HEAD's skin goes on along it once the cursor stands (0.010 m a tick; the trunk's is 0.025) |
| `IK_JS_TARGET_RIDES_NOTHING=1` | A/B: the dragged joint's target is a place in the ROOM even where the walk's answer is a place on the head's own skin (`m_jsTargetRide`, `JointPositionTask::rideBone`): her own hand then pushes her head away, as it did before 2026-12-07 — 38 rows of the matrix and the hand-lay phases fail on the reference rigs, and all twelve strokes of `tools/ikscripts/check_headtop.txt` fail with the head 69-171 mm from where it was. `IK_JS_RIDE_TRACE=1` prints the share and the target each tick |
| `IK_JS_HAND_LAY_RIDES_NOTHING=1` | A/B: the palm's lie on the head is held to a direction in the room, not one that turns with the head (`JointOrientationTask::rideBone`): 37 rows fail on the reference rigs, the head 31-72 mm away, and all twelve strokes fail (39-86 mm) |
| `IK_SKIN_WALK_STAYS_IN_ROOM=1` | A/B: the walk's last answer on the head is kept in the room from one tick to the next, not carried with the head (one reference rig's hand stops 22 mm short of the chin) |
| `IK_SKIN_HEAD_AHEAD_BY_NEED=1` | A/B: the head's rules of the drag target's walk hold wherever the head's or the neck's skin is what puts the hand out most, whichever part the CURSOR is under (a hand held on the upper chest by the neck then never comes to rest on three characters of the sweep — the target's ride on the head comes and goes tick by tick — a fourth's hand on the side of the neck loses the ride, pushes the head 12 cm away and springs 29 cm when the button is let go, one character lays the BACK of its hand on top of its head, and another's elbow jumps 70 mm in that hold) |
| `IK_SKIN_HEAD_DEEP_BY_NEED=1` | A/B: a cursor is deep in the head by how far the HAND must be put out of it, as in the trunk, not by its own depth under the skin (four of the twelve strokes failed when it was measured) |
| `IK_SKIN_HEAD_AIM_AT_CURSOR=1` / `IK_SKIN_HEAD_ROUND_FROM=<m>` | A/B and lever: stuck against the side of the head more than this far (0.06 m, figure-scaled) from the place on the skin over the cursor, the drag target's walk sets out ROUND the head to that place; with the A/B it heads for the cursor and nothing else, as round the trunk (a hand taken from the hip to the top of the head in one stroke stays against the side of the head: six of the twelve strokes fail, and two reference rigs' hand on the neck steps again when the button is let go) |
| `IK_SKIN_HEAD_ROUND_TO_DIRECT=1` / `IK_SKIN_HEAD_PLACE_BY_NEED=1` | A/Bs of WHERE that place is: the cursor put out of the skin the nearest way from where the hand stands (four of the twelve strokes fail) / the skin over the cursor put out by what the hand needs as it is turned, not the point of the skin itself |
| `IK_SKIN_HEAD_NO_SETTLE=1` | A/B: where the walk stops on the head the answer is not let down onto the skin (one reference rig's hand on the chin then pushes the head 54 mm, another's stops 16 mm off the chin) |
| `IK_SKIN_HEAD_WALK_NEVER_STALLS=1` / `IK_SKIN_HEAD_STALL_TICKS=<n>` | A/B and lever: on the head, under a cursor that stands, a walk that has come no nearer for this many ticks (12) takes no step IN until the cursor moves (without it three reference rigs' hand on the chin steps 1-4 mm when the button is let go) |
| `IK_SKIN_TRUNK_WALK_NEVER_STALLS=1` | A/B: the stall rule above on the head alone, as built (2026-12-08: the trunk's shallow walk stalls too — without it a hand laid on one character's upper chest, its forearm across a soft breast, went round 54-63 mm from its cursor for the whole hold and never came to rest) |
| `IK_JS_HAND_LAY_HEAD_NORMAL_AT_WRIST=1` | A/B: a hand laid on the head faces the skin under its WRIST's target, not the skin over the pointer that holds it (one reference rig's palm lies 88 degrees from flat on top of the head) |
| `IK_JS_HAND_LAY_HEAD_POINTER_PLAIN=1` | A/B: a hand whose wrist target stands out of the skin's reach (edge-on against the side of the head) reads the field's own way out at the pointer, not the skin over it (one stroke of twelve to the top of the head stays edge-on against the temple) |
| `IK_SKIN_OVER_FIRST_CROSSING=1` / `IK_SKIN_OVER_NORMAL_AT_SKIN=1` / `IK_JS_HAND_LAY_HEAD_PALM_AT_SKIN=1` | A/Bs of the palm's reading of the skin over the pointer (`IkRig::skinOverHeadPoint`, `forPalm`): the first skin the line from the middle of the head comes to and the field's slope there, as before — not the skin a finger's breadth clear of slits and of the bubble the head's field has behind the lips (a hand brought to the mouth swings its elbow up to 11 cm a tick for a quarter of a second after the pointer stops, and one character's elbow jumps 93 mm in the top-of-head hold) / the slope alone read at the skin / the palm's four other readings taken at the skin |
| `IK_JS_HAND_LAY_HEAD_LEVEL=1` / `IK_JS_HANDLAYHEADTIPCLEAR=<m>` | A/B and lever: on the head the palm is not tipped onto the skin by how far its middle would stand off it with the hand level (one reference rig's hand stops 8.5 mm off the chin, and the palm rests up to 9 mm off the crown) |
| `IK_SKIN_FOREARM_HEAD_GIVE=<m>` | lever: how far a forearm may sink into the head's skin (0; a centimetre of give was built to let a hand reach the crown and is not needed since the target rides the head: with it a wrist sank 5-8 mm into the forehead on four reference rigs) |
| `IK_SKIN_INNER_SKIN_STAYS=1` / `IK_SKIN_COVER_ANY_SKIN=1` | A/Bs: the head's skin field is made of every surface its bones carry — the eyeballs' backs, the teeth, the tongue, the inside of the mouth — as before 2026-12-07, not of the skin that shows alone (`SkinShellInput::outerOnly`): pockets of "outside" in the middle of the head (one reference rig's hand on the chin then pushes the head 59 mm, another's stroke to the top of the head jumps 126 mm in a tick) / the cover test without its facing rule |
| `IK_SKIN_LIMB_BY_SKIN=1` | A/B: a joint's limb is that of the nearest bone at or above it that carries skin, not its role's (a segment whose skin its twist helpers carry then reads as the trunk's: the newest generation's upper arm and thigh) |
| `IK_SKIN_ARMS_NO_UPPER=1` | A/B: an arm that is dragged or turned adds each forearm against the other FOREARM alone, not against the other upper arm, as before 2026-12-07 (crossed arms sink 7-10 mm into each other on four of the reference rigs, 13-32 on eight characters: the matrix's arms-crossed phase fails) |
| `IK_JS_HAND_LAY_SHARE_FREE=1` / `IK_JS_HAND_LAY_NORMAL_FREE=1` | A/B: under a cursor that stands still the hand lay's share / the way its surface faces are their readings at once, without the step that halves each time they turn back (a hand held on the chin or on the other upper arm never comes to rest: the matrix's rest row) |
| `IK_JS_CONTACT_BOOKKEEPING_OLD=1` | A/B: the contact descent's memory as before 2026-12-07 — a dropped kicked descent leaves its stood-at poses and its fresh-ladder / kink counters behind, the two sit-outs are not ended when the target moves, and the fold retry's give-up reads its cost curve by push order |
| `POSESTUDIO_SOFTBODY_JOLT_AT_JOINT=1` | A/B: the breasts' and the buttocks' jolt is read at the chest's and the hips' joint, one reading for both sides, as before 2026-12-07 |
| `POSESTUDIO_SOFTBODY_READER_COLD_START=1` | A/B: the first two samples of a tick sequence read no acceleration (the impulse a move begins with is thrown away) |
| `POSESTUDIO_SOFTBODY_DEAD_BAND_HARD=1` | A/B: the jolt's dead band is a hard threshold, without its knee |
| `POSESTUDIO_BREASTS_PASS=1` | A/B: each breast falls and is pushed across the chest as if the other were not there (`softbody/lying.txt` fails); `POSESTUDIO_BREAST_MEET_ROOM=<scale>` / `POSESTUDIO_BREAST_MEET_GIVE=<share>` are its levers |
| `POSESTUDIO_BREAST_THROUGH_FLOOR=1` | A/B: a breast hangs out of a chest that faces the floor however near the floor is (`softbody/lying.txt` fails) |
| `POSESTUDIO_BREAST_WAYS_UNMIRRORED=1` | A/B: the right breast tries the ways it may give in the left breast's order |
| `POSESTUDIO_FOLD_LINEAR_NORMALS_UNIT=1` | A/B: under linear skinning a fold contact's normal delta is taken from the unit normal, as before 2026-12-07 |
| `IK_SKIN_NO_ARM_TRUNK=1` | A/B: a forearm and a hand are kept out of the torso by the body volumes' hull alone, as before 2026-12-04 (the `arm-touch` phases then fail on their gap — all three on the base figure, one to three on every reference rig: the hand stands centimetres off the skin, or inside it at the buttocks) |
| `IK_SKIN_CLAMP_PALM_ONLY=1` | A/B: against the trunk the dragged hand's target is placed for its palm alone, not for its fingers and its forearm too (the trunk then leans away from its own arm) |
| `IK_SKIN_CLAMP_LEVER=<share>` | lever: against the trunk the hand's target answers for the forearm's skin from this share of the way from the elbow to the wrist on (0.3; nearer the elbow it is the rows'). Higher brings the palm nearer the chest and leans the trunk away from the arm |
| `IK_SKIN_WALK_TRUNK_AS_LIMB=1` | A/B: along the trunk's skin the drag target keeps creeping at the release pace while the cursor stands, as it does along a limb (a hand held inside the belly then never comes to rest) |
| `IK_SKIN_WALK_TRUNK_PACE=<m>` | lever: toward a cursor only just under the trunk's skin the target goes on this far a tick once the cursor stands (2.5 cm) |
| `IK_SKIN_NO_FINGER_ROWS_ON_TRUNK=1` | cost switch (not the default): the fingers make no rows against the trunk — an eighth of the skin walk's time with both hands at the body, and one knife-edge gesture moved (a hand taken from the hip to the top of the head in one stroke) |
| `IK_JS_HAND_LAY_NO_SKIN=1` | A/B: the hand lay reads the body volumes alone for the surface a hand lies on, not the trunk's skin |
| `IK_JS_HAND_LAY_SKIN_AT_TARGET=1` | A/B: ... and reads that skin at the wrist's own target alone, not also where the pointer has the grabbed point (a hand brought behind the back in one stroke then arrives edge-on, its wrist a hand's width off the skin and out of the skin's reach, and stays so) |
| `IK_SKIN_HULL_TRACE=1` | prints, at the rig's build, how far the torso volumes' hull stands off the trunk's skin for a hand brought straight at it, on a grid over the front and the back (the measurement the arm-on-skin rule came from) |
| `POSESTUDIO_BREAST_NO_CONTACT=1` | A/B: a limb does not move a breast, and the posing keeps limbs out of the breast as sculpted (the `breast-press` phases fail) |
| `POSESTUDIO_BREAST_NO_SQUASH=1` | A/B: THE SQUASH off, all of it — a pressed breast moves as one piece and gives no further than its jiggle goes, its firm core is the skin moved in by the give, a deep touch is answered along the skin's normal, and between ticks it is read from the pose's rest every time (the application as before 2026-12-05) |
| `POSESTUDIO_BREAST_CORE_BY_GIVE=1` | A/B: the breast's firm core as the skin moved in by its give along the way from the chest wall (now: where the breast still is once it has gone out of the way of a limb at that place — with a give deeper than the breast is thick the old core let a forearm through a full breast) |
| `POSESTUDIO_BREAST_CORE_ANY_MOVE=1` | A/B: the firm core as the round first had it — a limb let in wherever ANY move of the breast uncovers the place (a thumb in under a full breast and the palm of the same hand in over it, each by a move of its own: 4-9 mm left in the breast on five characters of the sweep) |
| `POSESTUDIO_BREAST_CORE_SLIGHT_AS_FULL=1` | A/B: a SLIGHT breast's firm core by the limb's own move too, as a full one's is (now: by its softness to a limb a breast's core goes from the any-move rule, in full up to a softness of 0.55, to the limb's own move from 0.8 on — a low dome is pressed wherever a limb lies on it, and read by the limb's own move a palm was let 5 mm into a slight breast where the round before let it 13: four slight busts moved half as far under a pressed hand as they had) |
| `POSESTUDIO_BREAST_DEEP_BY_NORMAL=1` | A/B: a touch deep in a breast answered along the skin's own normal there (now: along THE ONE WAY, below) |
| `POSESTUDIO_BREAST_CONTACT_EACH_FOR_ITSELF=1` | A/B: no ONE WAY — every deep touch searches its own way out and every press has its say (now: the way is settled once for everything that stands deep in the breast's body, and a limb whose own way out is against it takes no part: the points of one hand lying through a full breast had asked for five ways and cancelled, a wrist left 27-38 mm in a breast that had moved a quarter of what it could) |
| `POSESTUDIO_BREAST_GUARDS_IN_FULL=1`, `POSESTUDIO_BREAST_GUARDS_BY_UNDERSIDE=1` | A/Bs: a limb standing outside the sculpted breast objects in full to a move that enters it, whatever share of the move its skin takes / by the breast's firmness as a press does (now: by how far the skin there stands out of the chest wall — the skin of the fold under a full breast is the wall's and has no veto) |
| `POSESTUDIO_BREAST_NO_GUARDS=1` | DIAGNOSIS ONLY: nothing a breast is moved into objects (is a move being taken back by the guards, or do the presses disagree?) |
| `POSESTUDIO_BREAST_FINGERS_AS_LIMBS=1` | A/B: a finger's or a toe's skin moves a breast like any limb's and counts as a limb left standing in it (now: FINGERS GIVE, as in the posing — a finger nudges the breast by 8 mm at most and beyond that sinks in, has no vote on the one way, is no guard, and is not counted: a thumb standing up under a full breast had shoved it 58 mm, and most of what the sweep counted as left in a breast was a thumb's skin) |
| `POSESTUDIO_BREAST_OUTWARD_ANSWERS=1` | A/B: a touch may be answered by a move of the breast OUT of the chest, and a limb lying on skin that faces partly into the chest objects to a press into it (now: neither — a hand lying on top of a breast took back the whole press of the palm in front, and a breast under a hand laid flat on it did not flatten) |
| `POSESTUDIO_BREAST_BODY_BY_WEIGHT=1` | A/B: a pressed breast's body by its skin weight alone — no shear from its base sideways, no firm base (a full breast pushed toward the sternum then leaves a stretched sheet of skin at its outer side, and an upper arm against its base throws it to its limits) |
| `POSESTUDIO_BREAST_STATIC_FROM_SCRATCH=1` | A/B: between ticks (a dial, `B` / `S` / `T`, the end of a drag) a breast's contact read from the pose's rest every time (now: from where it was left, let back toward its rest a little at a time — a breast a hand had lifted was otherwise found under the hand one dial step later) |
| `POSESTUDIO_BREAST_PUSH_UNCAPPED=1` | A/B: a touch asks the breast for whatever takes ITS skin off the limb, however little that skin goes with the breast (as before 2026-12-05's second look: an upper arm a millimetre into a breast's outer base walked the whole breast to its limit). The default caps what a touch may ask in all at its own intrusion into the breast where no limb has moved it, by `POSESTUDIO_BREAST_PUSH_GAIN` (1.15) and the touch's say. |
| `POSESTUDIO_BREAST_PUSH_UNFILTERED=1` | A/B: a limb's push on a breast is put where the contact's reading says, tick by tick (the reading's every change is a jump). The default leads it there: a target held with slack, moving no faster than `POSESTUDIO_BREAST_PUSH_LEAD` (0.30 m/s; 0 = no limit), followed by a critically damped follower — `POSESTUDIO_BREAST_PUSH_OUT` (38 rad/s) as a limb presses in, `POSESTUDIO_BREAST_PUSH_BACK` (20) as it gives way. |
| `POSESTUDIO_BREAST_TARGET_STILL_FREE=1` | A/B (2026-12-08): under a STILL pose (no joint gone 0.1 mm since the last tick) the held push target steps as the reading says, however it cycles. The default halves what it may step at each step that goes back on the one before, so a cycle settles, and lets that go after 8 steps in a row that did not go back (a reading going somewhere): without it a joined forearm across the base figure's breast, the hand held to the side, led the push 15.5 → 23.2 → 18.2 mm up and down the chest every seven ticks with every joint still, and `gallery_tied.txt`'s hand to the side never rests. |
| `POSESTUDIO_BREAST_SWEEPS_IN_FULL=1` | A/B: each sweep of the breast contact's solve gives every touch all of what is still missing (between a palm and fingers that ask opposite things the last ask wins, and the breast flips from one end of its room to the other as they trade a millimetre). The default gives less each time round, so it comes to rest between them. |
| `POSESTUDIO_BREAST_ANSWER_POWER=2` | A/B (a lever: 1 is the default): a touch on a breast answered toward where the breast has room by its room SQUARED — a full breast, with twice the room across the chest that it has into it, then answers a palm pressed into its front mostly sideways (four centimetres across the chest where a centimetre and a half of flattening does). |
| `POSESTUDIO_BREAST_WAY_BY_ROOM=1` | A/B: the one way a breast goes for what stands deep in it chosen by the least SHARE of its room that way (now: the shortest way it has room for at all). |
| `POSESTUDIO_BREAST_CORE_SHARE=<share>` | lever: how much of its limits the breast is taken to for its firm core (0.7: a limb that touches a breast in two places asks for two moves at once, and at 0.8 a wrist or a thumb stayed 4-9 mm in a breast at its limits on full-busted characters) |
| `POSESTUDIO_BREAST_SQUASH_UP` / `_SIDE` / `_DOWN` / `_IN=<share>` | levers: how far a squashing breast gives each way, as shares of its own height, width and depth at the base female's softness (0.34 / 0.30 / 0.23 / 0.41) |
| `POSESTUDIO_BREAST_SQUASH_SHARE` / `_MOST` / `_BULGE` | levers: how much of a push a breast of size 0 takes up by changing shape (0.55; +0.25 per unit of fullness), the most it is compressed (0.34 of its extent), and how much of the lost volume comes out as bulge (1) |
| `POSESTUDIO_BREAST_BODY_FROM` / `_FULL`, `POSESTUDIO_BREAST_UNDER_FROM` / `_FULL` / `_WIDE` / `_WIDE_GONE` | levers: where a breast shears from (shares of how far its apex stands out of the chest wall: 0 .. 0.45) and where its underside counts as under it (shares of its half-height below its middle 0 .. 0.45, within 0.80 .. 1.15 of its half-width) |
| `POSESTUDIO_BREAST_SHARE_BLEND=<m>`, `POSESTUDIO_BREAST_SHARE_TRACE=1` | lever: the distance over which a breast bone's skin weight is taken to fade across its patch's edge, at the base female's size (0.072) / prints, at import, that estimate against the vertices' real weights, by tenths |
| `POSESTUDIO_BREAST_NO_DENT=1` | A/B: THE DENT off (scene/breastdent.h, 2026-12-05) — a breast under a limb is moved and squashed by the whole press and never dented (the application as before it). The HARNESS never dents: it has no Model to draw the dent, so a breast's share of a press stays with the contact there (`Armature::setBreastDentDrawn`), and its output is what it was before the dent. |
| `POSESTUDIO_BREAST_DENT_SHARE_BASE` / `_SHARE_PER_FULL`, `POSESTUDIO_BREAST_DENT_MOST`, `POSESTUDIO_BREAST_DENT_ROOM` | levers: how much of a press a breast takes up by denting (0.20 + 0.15 a unit of fullness, 0.15 … 0.5, by Squish), its deepest dent as a share of its body's half-depth (1.0), and the most of a press the contact leaves for the dent, as a share of that deepest dent (0.5; a deep touch leaves nothing). |
| `POSESTUDIO_BREAST_DENT_RIM` / `_SMOOTH` / `_SWELL` / `_SWELL_SLOPE` / `_GAP`, `POSESTUDIO_BREAST_DENT_TRACE=1`, `POSESTUDIO_BREAST_DENT_DUMP=<prefix>` | levers of the dent's shape (the rim's slope 0.5 a unit of skin, three passes of smoothing, no swell ring, the dented skin 0.6 mm off the limb), its trace (per reading: points, near parts, the true gap, the deepest dent, what is left through, the time) and a dump of the last reading's points (written also when nothing is dented: where the drawn skin is, to read a limb against it). In the application only. |
| `POSESTUDIO_BREAST_DENT_UNDER_SHARE` / `_UNDER_ROOM` / `_UNDER_SETTLE` | levers: FROM BELOW on a large breast (fullness 0.9 → 1.6; the base female a tenth of it), how much of a touch's press the dent takes (0.3 since 2026-12-06, when it began to SET the share from below rather than only raise it, with the chest's skin shell mended; 0.5 before; 0.75 for a day), the most of it left for the dent as a share of the deepest dent (0.7; 0.9), and how much less the mass is lifted on top (0; 0.5 for a day — a cut of the lift, which left a large breast held up from below not lifted at all: the user's "a large breast held up from below will lift"). |
| `POSESTUDIO_BREAST_HELD_UP_FORGETS=1`, `POSESTUDIO_BREAST_PART_WAY_ALL_TOUCHES=1`, `POSESTUDIO_BREAST_UNDER_LIFTS=<0..1>`, `POSESTUDIO_BREAST_DEEP_DOWN_ALLOWED=1`, `POSESTUDIO_BREAST_FINGERS_HOLD_DOWN=1`, `POSESTUDIO_BREAST_SQUASH_UNDER=<share>` | A/Bs and levers of A LIMB THAT HOLDS A BREAST UP (armaturebreastcontact.cpp, 2026-12-06): which side of the breast a limb part is on is read off its SHALLOW touches' ways (a deep touch's normal says only which side is nearest; `_PART_WAY_ALL_TOUCHES` reads them all), as a weight, and a part that has SUNK in keeps at least what it was the reading before (`Breast::heldUp`; `_HELD_UP_FORGETS` reads it afresh every time — a hand come up under a full breast then turned into one "above" it half way through a lift, and the breast was shoved 35 mm across the chest and back); such a part never pushes the breast down (`_DEEP_DOWN_ALLOWED` for its deep touches), its deep touches and the one way are answered by a way that LIFTS (`_UNDER_LIFTS`: how much dearer a way that does not lift is, 0.9; 0 = the cheapest way, which was into the ribs), a finger does not hold a breast down (`_FINGERS_HOLD_DOWN`), and from below only `_SQUASH_UNDER` (0.35) of the usual share of the push is a change of shape (a full breast's whole push from below was shape, which pressed its underside flat and tipped the nipple up). |
| `POSESTUDIO_BREAST_NO_FLOW=1`, `POSESTUDIO_BREAST_FLOW_REACH` / `_HOLD` / `_ABOVE` / `_SMOOTH` / `_SEED` / `_PUSHED_FULL` / `_SPREAD` / `_SPREAD_HOLD` / `_FULL_FROM` / `_FULL` | A/B and levers of THE FLOW (breastdent.h): skin beside a limb that presses the breast from below is drawn onto it, within 1.5 of the deepest dent (wholly within 0.4 of that, none at its end), onto a limb below only (0 for one beside or above: a share let skin flow toward an upper arm and drew a line across the breast), smoothed by 3 passes. It SPREADS FROM THE CONTACT over the skin — from where a pressing part touches it (a pushed breast's part within 0.8 of the reach counts as touching, by the time the push is 12 mm, `_PUSHED_FULL`, in proportion before: on a ramp of a millimetre and a half the seed radius swept from 13 to 32 mm in two frames and skin 28 mm from the arm was drawn 11 mm onto it and let go the next) wholly within 0.5 of the reach along the skin, none from 1.6 — so skin that only comes near the limb elsewhere stays (read by its distance to the limb alone, a medium breast's underside was drawn down onto a forearm below it in a notch with a crease above); and by fullness, none under 0.9, wholly from 1.6 (the under rule's range). In the application only. |
| `POSESTUDIO_BREAST_FLOW_AT_A_DISTANCE=1`, `POSESTUDIO_BREAST_FLOW_ENGAGE=<m>` | THE FLOW COMES ONLY FROM A LIMB PRESSED INTO THE BREAST (breastdent.cpp, 2026-12-06: the user's "attracted to the object like a magnet"): a part presses the flow by how far its skin stands IN the breast's drawn skin, nothing before it touches, the whole from 5 mm of press (`_ENGAGE`). `_AT_A_DISTANCE` is the reach as it was (a seed gap, `_SEED` of the reach once anything has pushed, `_PUSHED_FULL`, and a ramp beyond it): an arm 21 mm under the drawn skin had it pulled 13 mm toward itself, the underside drawn into a point. |
| `POSESTUDIO_BREAST_FLOW_SEEDS_BY_PRESS=1`, `POSESTUDIO_BREAST_FLOW_SEED_ENGAGE=<m>`, `POSESTUDIO_BREAST_FLOW_SEED_RAMP=<share>` | A SEED IS A POINT THE LIMB TOUCHES (breastdent.cpp, 2026-12-06): a part that presses at all seeds the flow from the points it touches in full from 1 mm of press (`_SEED_ENGAGE`); its press gates the seeding and scales the pull. `_SEEDS_BY_PRESS` is the seed's strength as the part's press, as it was: a thumb 1-2 mm in the breast moved its deepest point a millimetre a frame, its seeds started 10-20 mm further or nearer along the skin, and the flow went 5 mm a frame in a slow lift. `_SEED_RAMP` the seeds' ramp beyond the lie-off as a share of the flow's band (0.25; it made no difference of its own). |
| `POSESTUDIO_BREAST_TRUNK_BULGE_TRUSTED=1`, `POSESTUDIO_BREAST_TRUNK_DEEP_TRUSTED=1`, `POSESTUDIO_BREAST_TRUNK_PUSHES_DOWN=1`, `POSESTUDIO_BREAST_TRUNK_AS_BUILT=1` | A/Bs of THE TRUNK'S OWN SKIN AT A BREAST'S EDGE in the contact (armaturebreastcontact.cpp, 2026-12-06). A touch there counts only where real skin is (`Breast::skinNear`, a grid of the nearest skin sample built with the share map): under a full hanging breast the chest's skin FIELD bulges out across the pocket below the breast, and a thumb 33-37 mm from the body's nearest skin read 4-5 mm "in" it — the breast lifted 15 mm by a hand touching nothing; the real depth takes its sign from the nearest skin's side (ahead along the way out: in the body; behind: in the air), and the touch is trusted as far as that matches the field's depth (`_BULGE_TRUSTED` trusts it all). Trusted the less the deeper it stands in that field, none from twice the deep-touch depth (`_DEEP_TRUSTED`: deep in the lower pole the field's closed-off rim answered every way at once, asks of +99 and -70 mm in one reading). Never answered by a way DOWN (`_PUSHES_DOWN`: the skin of a hanging breast's fold that faces up at its underside, pressed by a hand in the fold, pushed the breast 20 mm down onto the hand). And read where that skin has gone with the breast, as a whole move (`_AS_BUILT`: corrected along the touch's way alone). In the application and the harness alike. |
| `POSESTUDIO_BREAST_EDGE_EACH_READING=1` | The A/B of a COST, not of a behaviour (armaturebreastcontact.cpp, 2026-12-06): the trunk's skin at a breast's edge is read as built, so what touches it, each touch's trust and the first pass of its re-read are the same for every reading of one pose — found once a pose and kept on the breast (`Breast::edge`, keyed by the pose, the rig, the reach and the squash). The lever finds them afresh at every reading, as before; its output is bit for bit the same (the harness on two dumps, every tick's push target in two in-app gestures) and it costs twice the time a tick with a limb on a full breast. |
| `POSESTUDIO_BREAST_DENT_BOX_DISTANCE=1`, `POSESTUDIO_BREAST_DENT_SWITCHES=1`, `POSESTUDIO_BREAST_DENT_WALK_MOST=<share>` | A/Bs of the dent's reading: a point outside a limb's skin-field grid read by the grid box's distance — a LOWER BOUND (now: the field at the nearest place inside the grid plus the way there), which reported contacts at the grid's corners and distances flipping between 0 and 60 mm from frame to frame (the twitch of a breast lifted from below: 170 reversals in a slow lift, 1-4 with the true distance); the walk's and the flow's tests as switches, as first built (now each by degrees); and how far a point is walked in as a share of its depth (1.6). |
| `IK_SKIN_LEG_CAPSULES=1`, `IK_SKIN_LEGS_RIGID=1`, `IK_SKIN_LEG_GIVE=<share>` | A/Bs of THE THIGHS THAT COME TOGETHER (ikrigskin.cpp, 2026-12-06): where a leg is moved the leg capsules stand down between the two legs (`_LEG_CAPSULES`: kept), and the other leg reads a thigh's field at a firm core — its flesh gives by `IK_SKIN_LEG_GIVE` (0.25) of the thigh's thickness, at most 3 cm, nothing toward the knee (`_LEGS_RIGID`: rigid, two legs met high on the inner thighs and the knees stood 4-13cm apart). The two switches together are the behaviour as it was. |
| `IK_SKIN_ARMS_HAND_ONLY=1` | A/B of THE WRISTS THAT COME TOGETHER (ikrigskin.cpp, 2026-12-06): where an arm is dragged or turned each forearm is asked about against the other forearm by the skin, and the forearm capsules stand down for the other arm's wrist, hand and forearm middle (`kSkinCoversMovedArms`) — not where the capsule rides an arm that HANGS, whose skin the solve's rows pass over. With the switch, the hand alone against the other arm, as it was: two wrists stopped 5-7mm apart. |
| `IK_VOLUME_SEGMENT_CLAMP_STAYS=1` | A/B of the drag target's clamp (ikrigvolumes.cpp `clampJointOutOfVolumes`, 2026-12-06): the SEGMENT into the dragged joint is no longer kept out of a capsule the skin answers for there (the solve's rows already skipped it). With the switch, kept: a hand dragged to the other wrist had its target held 9cm short by its own forearm against the other forearm's capsule. |
| `POSESTUDIO_BREAST_DEEP_NORMAL_DECIDES=1`, `POSESTUDIO_BREAST_HUNT_BALL_SNAPS=1`, `POSESTUDIO_BREAST_DENT_PART_NEAREST_ONLY=1` | A/Bs of the soft-body review of 2026-12-06 (armaturebreastcontact.cpp, breastdent.cpp). A DEEP touch's own normal says "from below" only as far as its part's shallow touches have not said which side it is on (`_DEEP_NORMAL_DECIDES`: in full, as it was — a hand pressed deep into a full breast from above, its touches near the underside facing down, was taken for one below it and the touch dropped). A hunting breast's widened slack narrows by halves once it is going somewhere (`_HUNT_BALL_SNAPS`: back to the plain slack in one step, as it was — up to 1.75 mm in that step, which between ticks, with no follower, is what the skin did). And the dent counts EVERY part within its lie-off of a point as pressing there, not only the nearest (`_PART_NEAREST_ONLY`: the palm under its fingers, the wrist beside the forearm pressed nothing, and as "nearest" changed hands from one reading to the next their flow came and went). |
| `POSESTUDIO_BREAST_DENT_MOTION=1`, `POSESTUDIO_BREAST_DENT_WATCH=<point>[,<side>]` | traces of the drawn breast's MOTION: per reading how far its skin moved, drawn and posed (in the chest's frame) and by the dent, and how many points went back on the reading before (a twitch is many points reversing), with the worst point and why; and one point's walk, seeds and pull, and the field profile of the part nearest it. `tools/ikscripts`' scratch `motion.py` summarizes the first by a script's `report MARK_*` sections. |
| `POSESTUDIO_BREAST_CONTACT_ROUNDS` / `_SWEEPS` | levers: how many times a contact reading re-reads the touches (3) and sweeps them (4) |
| `POSESTUDIO_BREAST_CONTACT_TRACE=1` | prints each breast's contact as it changes: how far it was pushed and which way, how many points of the limbs' skin press on it, how deep one still stands in it and whose (`=2`: also each reading's one way, every round's move with what the presses and the guards each added to it, and every ask that added over 4 mm or is left standing at the end) `=3`: also every press however little it added, with where its probe stands and the skin field it was read in (the breast's own or the trunk's at its edge), and each limb part's way, depth and "under" verdict. |
| `POSESTUDIO_BREAST_CONTACT_DOWN=<share>` | lever: how far a limb may push a breast DOWN the chest, as a share of its sideways and upward give (0.4) |
| `IK_SKIN_LEGS_FEET_ONLY=1` | A/B: a leg that is dragged or turned is asked about by its foot alone, as two legs that stand are (its knee, shin and thigh meet the other leg at the body volumes' capsules) |
| `IK_SKIN_WALK_NO_LEAD_CAP=1` | A/B: along the skin the drag target no longer waits for its joint (it may creep centimetres ahead of a part that something else holds back, and snap) |
| `IK_SKIN_TIME_TRACE=1` | prints, when the run ends, how often the shell was asked (for the solve's rows, for the drag target, for a depth), how long that took, and how many probes it reached, put to a field, read in full and found within the margin; and a line of the running totals at every drag's start, so one drag's share is the difference of two |
| `IK_SKIN_WALK_SERIAL=1` / `IK_SKIN_WALK_PARALLEL_LEAST=<n>` | A/B of cost alone, and its lever: the skin walk's (probe bone, field bone) units are walked one after another on the calling thread, as before 2026-12-08, where they run on the worker pool and their finds are told in the units' order (fewer than `n` units, 4, always run on the calling thread). The answers are the same to the bit — the eight rigs' verbose reports compared equal with it, byte for byte — and the joined chest bow's tick takes 7.1 ms with it where it takes 4.6 without |
| `IK_SKIN_NO_UPPER_ARM_TRUNK=1` | A/B: the UPPER ARM is kept out of the trunk by the torso's capsules alone, its elbow with it, as before 2026-12-08 (THE UPPER ARM AGAINST THE TRUNK, ikrigskin.cpp: an elbow drawn in to the waist stopped on the hull with the upper arm 18-47 mm inside the chest; the matrix's three elbow gestures read so again) |
| `IK_SKIN_ARMPIT_SHARE=<share>` / `IK_SKIN_UPPER_ARM_GIVE=<m>` | levers: of the upper arm's probes, those nearer the shoulder joint than this share of the way to the elbow are not asked against the trunk (0.4: the armpit, where the two skins run into each other) / how far the upper arm may sink into the trunk's skin (0.006: an arm pressed to the body) |
| `IK_SKIN_UPPER_ARM_TRUNK_ANY_DRAG=1` | A/B of the upper arm's rule's SCOPE: the upper arm against the trunk in every drag, as in the first build of 2026-12-08, where it holds only a drag that has hold of that arm's elbow or upper arm (the dials' stop reads it always). Under a HAND's drag its rows on the chest carry the cursor's pull into the body: on the 23 characters a hand laid on the hip moved the head 97 mm where it moved 3, a hand to the side of the neck 76 where 0, and the joined phases' set-ups (hand drags) ended elsewhere on two generations — seven gated rows failed on three reference rigs and five real rows in the sweep |
| `IK_SKIN_UPPER_ARM_TRUNK_JOINED=1` | A/B: an arm with a JOINED pin in it (joined wrists, wrist points, a hand joined to a knee) keeps the upper arm's rule too where its elbow is dragged — its pair with the trunk asked, its capsules standing down; with `IK_SKIN_UPPER_ARM_TRUNK_ANY_DRAG=1` beside it, the first build's state, the third generation's joined and joined phases fail (pulling one joined elbow brings the other hand 15 mm where it brought 207, a joined chest bow's hold slides on for 40 ticks) |
| `POSESTUDIO_SOFTBODY_TAIL_IN_DRAG=1` | A/B: the soft body is ticked to rest by the drag's settle and snapped there at its end, as before 2026-12-08 (THE SOFT BODY RUNS ON: the window ticks it on by itself) — a press during a bounce stops it dead, and the dials never set it moving; `check_softtail.txt` fails its marked lines |
| `IK_SKIN_NO_CLUSTER_CULL=1` | A/B of cost alone: every probe within a field's reach is read in full, one after another, as before the walk passed over whole clusters, asked the field's floor first and read each cluster's deepest probe alone. The answers are the same to the bit — a report made with it must compare equal |
| `IK_JS_DENSE_PASSES=1` | A/B of cost alone: every pass of a step builds its matrix afresh, row pair by row pair, and factors it entry by entry, as before the passes' arithmetic was made to run wide. Same to the bit |
| `IK_JS_SKIN_END_ANY_READ=1` | A/B of a RULE, not of cost: a hand or a foot counts as touching — and its own joint joins the solve for the rest of the drag — from any reading of the plane source, a refused trial's included, as until 2026-12-03 (now: from the poses the descent stood at). Every trial is then read in full. With it the reports are, byte for byte, those of the engine before the efficiency round: the proof that nothing else in that round changed an answer |
| `IK_JS_FULL_TRIAL_PLANES=1` | A/B of cost alone: every trial reads the plane source in full, as before a trial was refused unread where its cost already said so and judged by its cost rows otherwise. Same to the bit |
| `IK_JS_SKIN_ROW_SHARE=<share>` | lever: a skin row's weight as a share of a floor row's (0.03) |

With the first two A/Bs set together the `skin-collide` phases fail on every rig: the gestures
as they were, parts through parts. With `IK_SKIN_LEGS_FEET_ONLY=1` the leg-against-leg phase
fails on every rig (a knee stands 15-50 mm inside the other knee).

THE SOLVE BESIDE A SKIN CONTACT, A HELD DRAG AT REST AND THE WALKED VOLUME CLAMP (2026-12-04) each
have an A/B, read by the engine. These change what a tick ends in, so a report made with one is
not the default's; with ALL of the A/Bs below set, the phases that existed before that day
print what they printed then.

| Variable | Does |
| --- | --- |
| `IK_JS_CONTACT_DAMPING_FRESH=1` | A/B: every descent starts its damping from nothing and lowers it after every step, as before the damping beside a contact was remembered from one descent to the next (with it no descent counts as a contact descent: the crawl's cut and the fresh ladder are off too) |
| `IK_JS_CONTACT_DAMPING_CARRIES_LAST=1` | A/B: the damping carried to the next descent is the last step's, not the one the descent would have tried next |
| `IK_JS_CONTACT_NO_FRESH_LADDER=1` | A/B: a remembered damping that finds no step ends the descent (now: one more iteration from a fresh damping, the rungs the memory skipped) |
| `IK_JS_CONTACT_KINK_ROWS=1` | opt-in, NOT the default: a descent that ends kinked at the skin's cost — every step it proposes refused, or taken far up its ladder — gets one iteration whose model also holds the skin rows of the step it refused. Built for a stall of the joined gallery that turned out to have other causes; on the reference rigs it helps one joined gesture and hurts another, and on the custom characters it makes four worse in the joined and wrist-joined phases |
| `IK_JS_CONTACT_KINK_MOST=<n>` | lever: ... no more than `n` such iterations a descent (3) |
| `IK_JS_CONTACT_CRAWL=<share>` | lever: two steps running that each take less than this share off the cost end a descent beside a contact (0.001; `0` = never) |
| `IK_JS_CONTACT_CRAWL_STILL=<share>` | lever: ... the share it comes down to under a target that stands still (0.00003; `0` = a held descent is never cut) |
| `IK_JS_CONTACT_CRAWL_STAYS_DOWN=1` | A/B: ... and stays at for as long as the target stands (now: back up once the body has had its time to arrive) |
| `IK_JS_CONTACT_CRAWL_BUDGET=<n>` | lever: a descent is not cut for crawling before `n` / (its one-sided rows) iterations, between two and sixteen (800; `0` = whatever its size) |
| `IK_JS_CONTACT_RETRY_EVERY_CALL=1` | A/B: the fold retry never sits a call out under a still target |
| `IK_JS_CONTACT_RETRY_RUNS_OUT=1` | A/B: ... and its kicked descent is never given up early |
| `IK_JS_SEGMENT_ROW_NEAREST=1` | A/B: a limb segment's row against a body volume stands at the segment's point nearest the capsule's axis, as it did, not where the segment is deepest |
| `IK_JS_SEGMENT_ROW_NO_ALLOWANCE=1` | A/B: a segment's row found inside its volume when a drag begins asks to be out at once (now: it forgives what the press found and takes that back at half a millimetre a tick, so the segment comes out over a few ticks) |
| `IK_JS_SEGMENT_ALLOW_TRACE=1` | prints, at a drag's first tick, each limb segment found inside a body volume and how much its row forgives |
| `IK_NO_DRAG_REST=1` | A/B: a held drag is solved at every tick for as long as the button is down |
| `IK_REST_BY_JOINTS_ONLY=1` | A/B: a held tick is quiet only when no joint moved (`kRestJointMove`), not also when the pose slid under 3 mm for under 3e-5 of the solve's cost (`kRestCostShare`) |
| `IK_JS_VOLUME_CLAMP_NEAREST=1` | A/B: a drag target inside a body volume is pushed out by the nearest way, as it was (now: walked to from the last tick's answer, so it stays on the side it came from) |
| `IK_JS_VOLUME_WALK_SLIDE=<gain>` | lever: along a volume the walked target slides this many times what the cursor moved (2; `0` = it stands still there) |
| `IK_JS_VOLUME_WALK_SHALLOW=<m>` | lever: a cursor less than this far inside a body volume (8 cm, figure-scaled), with the body going on well beyond it, is walked to along the surface whether or not it moves (`0` = never: the target slides only as the cursor moves) |
| `IK_JS_VOLUME_WALK_SHALLOW_PACE=<m>` | lever: what that walk makes up a tick once the cursor stands (2.5 cm; while the cursor moves the target slides with it) |
| `IK_JS_VOLUME_WALK_LEAD_UNSERVED=1` | A/B: the walked target's lead over a hand or a foot is measured to the walk's own place, not to where the joint is asked to stand once its fingers or toes are kept out |
| `IK_JS_HAND_LAY_TARGET_SPEED=1` | A/B: the hand lay's speed gate reads the followed target's speed alone, not the lesser of it and the cursor's own |
| `IK_JS_AKIMBO_PULLS_IN=1` | A/B: the hand lay's elbow reference may pull an elbow IN as well as take it out |
| `IK_REST_TRACE=1` | prints, tick by tick, what keeps a held drag from resting: whether the cursor stood still, what was still under way (a bit each: 1 a pin or a share easing, 2 the follower, 4 a post-step, 8 the soft body, 16 a step, 32 a lift), how far the fastest joint went, the solve's cost and its change over the last tick, whether the tick counts as a slide for nothing, the quiet ticks so far |
| `IK_VOLUME_WALK_TRACE=1` | prints every step of the drag target's walk out of the body volumes |
| `IK_JS_RETRY_TRACE=1` | (as before) and, for each kicked descent, its cost iteration by iteration with the bar it had to get under — what the give-up rule was measured on |
| `IK_JS_ROW_TRACE_AT=<n>` | with `IK_JS_ROW_TRACE=1` or `IK_JS_TRIAL_PLANE_TRACE=1`: the trace at the n-th damping of a refused ladder (a step of that size), not its first or last |

The work rows of the `tied-both` phases count the solver's passes and trials a tick
(`Armature::ikTickWork`): a measure of cost that is the same on every machine and at every load,
where milliseconds are not. With the three damping, crawl and retry A/Bs set those phases fail
on their work gates; with `IK_NO_DRAG_REST=1` every phase with an idle row fails; with
`IK_JS_VOLUME_CLAMP_NEAREST=1` the hand held inside the belly fails.

Two more are levers, not traces: `IK_HARNESS_PRONE_SHARE=<share>` scales the prone phase's travel
(in thigh lengths; 1.25), and `IK_HARNESS_NO_PROBE_RIG=1` builds the phases' rest probe without a
rig, as it was before 2026-11-03.

Standard output is unbuffered, so these rows and the rig's own events on standard error (the
engine's `IK_STEP_TRACE`, `IK_CONTACT_TRACE` and the like) interleave in order when both go to
one file.

## Adding a phase

A phase is a block in the family it belongs with (`realphases_<group>.cpp`):

```cpp
// --- What the gesture is, and what it used to do wrong.
if (wants("my-key")) {
    Scenario sc;
    sc.grab = "lHand";
    sc.path = pullPath(glm::vec3(0.10f, 0.0f, 0.0f), 30, 60); // 10 cm to her left in 30 ticks, held 60
    const RunResult r = run(sc);
    phaseLegs("[real] what the phase is called (lHand +10cm x)",
              {gateMax("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0, 5.0),
               gateMax("steps", r.stepsTaken, 0.0),
               info("hip displacement (mm)", r.hipDisp * 1000.0)},
              r, kHandLegs);
}
```

- **The key** goes into `wants("...")`, into the family's line in `realphases_detail.h` (the
  comment beside its declaration), and into the table above. `wantsSized(key, size, why)` is
  `wants` for a block that needs one of the floor sizing values and skips, with a row, where the
  rig has none.
- **Bones by their canonical names** — the reference generation's (`lHand`, `chest_2`, `hip`):
  `scene/ik/bonealiases.h` maps them onto the other generations' names and, failing that, onto the
  rig standard's roles. `indexOf("lShin")` is the bone's index on this rig or -1; `need("lShin")`
  is `indexOf` for a bone the measure cannot do without (a miss fails the phase).
- **Sizes as shares of the body**, not centimetres, wherever the gesture depends on a limb's
  length or a joint's height: read them off `restPosed` (the figure as every scenario starts) or
  `probe` (the rig at rest). A drag sized for the reference figure lands off a shorter body.
- **`run(sc)`** runs the scenario (the rest pre-pose prepended) and returns a `RunResult`;
  `runIdle(sc)` is the idle-joint tremble pass of the same plain drag. A run that fails is
  recorded, and the next phase reported fails with its error.
- **Reporting**: `phaseLegs(name, gates, r, legGates)` appends the leg diagnostics (gated by the
  `LegGates` given: `kCrouchLegs`, `kLeanLegs`, `kHandLegs`, or none); `reportPhase(name, gates)`
  reports without them; `skipPhase(name, why)` says why the phase cannot run here.
- **Gates**: `gateMax(label, value, limit)`, `gateMin(label, value, limit)`, `info(label, value)`.
  Set a limit from what the gesture measures on EVERY reference rig, with room for the spread, and
  say in a comment what it read before and why it is what it is. A gate that cannot fire on some
  rig says nothing there: make it information on that rig explicitly (`limitBoundEnd` is the usual
  test: a limb that ended on its limits cannot have served the gesture).
- **The left/right asymmetry row is gated for free** (5 mm, `Scenario::asymmetryGateMm`) on every
  symmetric gesture that takes no step: a centre bone grabbed, no sideways part in the path, the
  pins and the pose it starts from symmetric, no noise, on a rig that is itself symmetric at rest.

What a `Scenario` can say:

| Field | Meaning |
| --- | --- |
| `grab` | the joint under the cursor |
| `grabShare` | 0..1: grab the bone's BODY that share of the way along its rigid segment |
| `grabOffset` | grab a point this far (m, world axes) from the joint: a fingertip, a toe's tip |
| `alsoGrab` | the group: joints dragged with the grab (Shift+click's secondaries) |
| `scoped` | the drag is the Ctrl+drag |
| `path` | the cursor's waypoints from the grab point (`pullPath(offset, moveTicks, holdTicks)`, or a list of `{tick, offset, label}` starting with `{0, 0, "start"}`); each segment is measured apart (`r.phases[i]`) |
| `before` | drags made and released before the measured one (`{grab, offset, moveTicks, holdTicks}`) |
| `toRest` | the measured drag takes the joint back to where it sat before the `before` drags |
| `userPins` | joints pinned before the drag; `pinsAfterBefore` sets them after the `before` drags |
| `joined` | pairs of joints pinned TO EACH OTHER (joined pins), set where the user pins are; `RunResult::joinedDevMax` is the worst change of a pair's distance over the drag and its settle. `joinedPoints[k]` moves the PIN POINTS of `joined[k]` (a bone and a share of the way along its limb segment for each end, `""` = at its joint: `Armature::setJoinedPinPointOnSegment`), and the distance measured is then the two points' |
| `resetAfterBefore` | Reset Pose after the `before` drags (the determinism phase) |
| `prePose` | an FK pre-pose, `{bone, euler degrees}` |
| `fkAfterBefore` | FK rotations set after the `before` drags: a dial turned between two drags |
| `hover` | the figure lifted this far (m) before the drag |
| `scale` | the skeleton scaled (0.54: a child) |
| `cursorNoise` | ± this much (m) of noise on the cursor every tick |
| `release` | false: the run ends at mouse-up, with no settle |
| `idleJoints` | the joints whose tremble `runIdle` measures |
| `asymmetryGateMm` | the symmetry gate's limit; negative = information only (say why) |

`simulator.h` documents every field of `RunResult` — read "Metric semantics worth knowing before
gating on them" at its top before gating on the contact heights or on `suspended`.

**A new family** is a member function of `RealPhases`: declare it in `realphases_detail.h` with
its keys, define it in the file of its group (or a new `realphases_<group>.cpp`, added to the
harness's source list in `cmake/Tools.cmake`), and call it from `RealPhases::runAll` in order,
after a `report.group("...")` line that names it for `--list`.

**A new measurement** of the run itself goes into `ScenarioRun` (`scenariorun.cpp`): a field of
`RunResult`, and the step method that fills it. The run's steps are listed, in order, in
`ScenarioRun::run`.

## Changing the harness itself

A change that is meant to change nothing — a rename, a split, a helper — is **neutral** only if
the harness's output is **byte-identical** on every dump, plain and under `--verbose`:

```
for each dump:  PoseStudioIkHarness <dump> > before/<rig>.plain.txt
                PoseStudioIkHarness <dump> --verbose > before/<rig>.txt
... change, rebuild, the same into after/ ...
diff -rq before after
```

The reports carry no timings, so two runs of one build are identical, and any difference is the
change's. Things that look neutral and are not:

- **A printed label.** A word-level rename that reaches a gate's label or a phase's name changes
  the output (and the sweep's and other tools' reading of it). Rename the definition and the
  calls, never a string.
- **The order of floating-point operations.** A sum taken in another order, a value computed in
  double where it was float, differs in the last digit, and the last digit is printed.
- **The order of calls on the armature.** A bone resolved earlier, a probe posed once more: the
  alias layer and the rig build have state.
- **The cursor's noise** (`addCursorNoise`, `simulator_detail.h`): the three draws are taken in a
  stated order, z then y then x. Keep it.

A change that is meant to move numbers is run on all the reference rigs, and every row that moved
is read and accounted for before a gate is touched.

## The reference rigs and the character sweep

The gates are calibrated on **the reference rigs**: base-figure dumps of every figure generation
the application imports, kept outside the repository. Run the harness on all of them before
calling an IK change done; a change that is right on one generation is often wrong on another
(different rest poses, toe layouts, twist bones, limits).

The reference rigs are base figures, and a custom character differs in exactly what the rig's
thresholds were tuned on — proportions, joint centres, scale. **The sweep** runs the whole harness
on many character dumps and sorts what fails:

```
find <content folder> -name "*.duf" | tools/ikharness/sweep/dump.sh <dump folder>
tools/ikharness/sweep/run.sh <dump folder> <results folder> [NAME=value ...]
```

- `dump.sh` imports each preset listed on its standard input with the real application (so a dump
  is the rig the application would pose) and writes `skeleton_<name>.txt` with its `.mesh` into
  the folder. `POSESTUDIO_EXE` names the application. Nothing is clicked.
- `run.sh` runs the harness on every `skeleton_*.txt` of the folder, four at a time
  (`SWEEP_JOBS`), each into `<results folder>/<name>.txt`, then summarizes. `POSESTUDIO_HARNESS`
  names the harness; extra `NAME=value` arguments reach it as environment, for an A/B sweep of an
  engine probe.
- `summarize.py <results folder> [share]` counts, per rig, the **near-misses** — a gate exceeded
  by no more than a quarter (the share) of its limit: a number calibrated on the reference rigs, a
  little over on another body — and the **real** failures, which it lists: a gate missed by more,
  a value that is not a number, a scenario that could not run, a failed row it cannot read, and a
  rig whose run did not finish. Rows of the left/right asymmetry gate are listed apart and not
  counted (on a character a lopsided result is the body's own as often as a symmetry break). Its
  exit code, and `run.sh`'s, is the number of real failures.

Run the sweep after any change to contacts, the floor, or anything sized from the rig. The dumps
and the results are vendor rig data and stay outside the repository.
