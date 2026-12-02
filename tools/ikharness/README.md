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
  (`[info] no body mesh sidecar`) and runs on skeleton-sized volumes.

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
```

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
| sitting on the floor | `sit`, `floor-seat` |
| the feet | `deep-crouch`, `hover-heal`, `strained-release`, `foot-lift`, `foot-place` |
| knee and elbow drags | `knee-drag`, `elbow-drag` |
| pelvis drags | `hip-sway`, `hip-hinge`, `girdle-grab`, `hip-back-walk`, `walk`, `chest-step` |
| the trunk | `reach-down`, `lifted-foot`, `limb-grab`, `crouch-lean`, `posed-start`, `seated`, `trunk-bow`, `trunk-bow-up`, `head-right`, `trunk-follow` |
| user pins, tremble | `pin-hand-drag`, `pin-hand-crouch`, `pin-foot-chest`, `tremble-slow`, `tremble-med` |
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
175 phase(s): 0 failed, 0 skipped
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
| `IK_HARNESS_VOLUME_TRACE=1` | the deepest joint inside a body volume, every tick |
| `IK_HARNESS_PENETRATION_TRACE=1` | every joint that goes over 1 cm through the floor, as it does |
| `IK_HARNESS_ASYMMETRY_TRACE=1` | the left/right pairs over 2 cm apart at a run's start; `=2` also the worst pair per tick once it passes 5 mm |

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
