# DAO Trail

DAO Trail is a native VitaSDK exploration and measurement app. It opens
three areas converted from a local PC installation. It uses Box3D for
movement and [sceGxm](gxm/README.md) for graphics. It is independent of
the desktop campaign executable. The [Vita progress tracker](../PROGRESS.md)
separates hardware observations, emulation, desktop checks and estimates.
The [1.00 report](../../../evidence/vita/trail-100.md) includes three runs
per area on a physical console. Its content and timing definitions are
specific to that revision. Version 1.01 adds a second animated character,
optional streaming textures, movement captures and a one-minute test of
the actual display cadence. The [1.01 report](../../../evidence/vita/trail-101.md)
records all nine timed walks, including uneven presentation at a
29.97 FPS average. The [USB QA station](../../../evidence/vita/trail-lab.md#physical-usb-results)
has since tested the recorded walk and display pacing on a physical Vita.
The [1.03 measurements](../../../evidence/vita/trail-103.md) cover 60 Hz
presentation with fixed-step movement and include intermediate builds.
The larger resident packs still need a hardware test.

The optional [campaign exploration mode](../adventure/README.md)
connects movement to original interaction scripts and authored door
destinations. It requires additional private data files.

## Try the area

Use [the handoff guide](../bridge/Trail-Start.txt) for the Windows helper.
The app installs as `DAOA60001`. [DAO Physics](../README.md) keeps its own
title, directory, pairing and protocol. Either app can run offline.

1. [Convert the areas](../convert/README.md) on your PC. Keep saves,
   caches, converted files and captures private. Use the same game build
   for meshes and collision.
2. Put `forest.dav`, `forest.bin`, `ruins.dav`, `ruins.bin`,
   `denerim.dav` and `denerim.bin` directly under `ux0:data/dao-area/`.
   Alternatively keep the six files in `data` beside the PC helper and
   let it upload and verify them over local VitaShell FTP.
3. Install `dao-area.vpk` in VitaShell. No game assets are in the VPK.
   First launch opens Forest Clearing. A missing pair shows an error
   screen with retry, change area and link options.

| Input | Action |
| --- | --- |
| Left stick | Walk relative to the camera |
| Right stick | Orbit and change pitch |
| L / R | Zoom out / in |
| Cross | Probe the collision surface, material, room or a resident ahead |
| L + Cross | Ask a companion to wait here or follow |
| Square | Toggle controls, timings, hidden HUD and minimal HUD |
| Left / right | Change world resolution. UI stays at 960×544 |
| Up / down | Run the local physics / rendering suite |
| L + down | Run the one-minute paced walk at native resolution |
| L + Square | Toggle 60 and 30 Hz presentation and show the timing HUD |
| Start / Select | Reset this scene / load the next one |
| Triangle | Enter linked mode. Also works while opening the app |
| Circle | Cancel a test or return from link. Hold during play to quit |

Movement uses the same static collection and character sweep as the
portable viewer. A local support check rejects unsupported steps and
large drops. The orbit shortens against obstacles and switches to a
first-person view in tight spaces. Area entry tries nearby yaw angles
if the default view is blocked. A conventional 30 Hz fixed update loop
limits catch-up after interruptions. The camera has neither tactical
selection nor campaign scripting.

The player uses the game's armor meshes, motion tracks and bone weights.
The converter removes unused bones and bakes the final poses. The CPU
interpolates these palettes and applies up to four influences per vertex.
Travel distance drives the walk phase. The standing pose uses frame zero.
The viewer uses one fixed set of player equipment.

The [optional companion](../convert/README.md#optional-party-member) uses
their own starting point, equipment, face, skeleton and animation phase.
The companion follows a bounded trail of accepted player positions, with
a lateral offset where the terrain and available space allow. Each step
uses a second capsule against the same world. The leader can pass a
waiting companion.
A companion between the camera and the player can disappear temporarily
to keep the player visible. There is no long-range pathfinding, combat,
campaign script execution or writing back to saves. Resetting or changing
areas also resets the follow order.

An [optional resident pack](../convert/README.md#optional-saved-residents)
starts at the player position from a save and includes up to twelve
nearby non-party characters. They stand on the terrain with kinematic
capsules, use their own idle animations and can be identified with Cross.
Unsupported or obstructed placements are skipped. Their animation clock
advances at the clip's authored rate. One visible resident at most gets
a new idle pose per tick, with 4, 8 or 15 ticks between updates according to
distance and additional delay when others are overdue. The collision
shapes stay active while characters are off screen or between poses.

[Campaign area packs](../convert/README.md) can combine party members
and residents. For each active standing actor, staging first verifies
the authored capsule on the terrain. If a static shape obstructs it,
the optional NAV1 pathfinding grid supports a safe location search in
half-cell rings out to 10 metres. Candidate positions must pass the
original path circle and diagonal ray checks and have Box3D support
and full capsule clearance on that level. The renderer and collision
body use the corrected position. Script bindings still use the original
placement identity. Unsupported starts, dormant actors and moving party
members never trigger the search. Campaign staging refuses an unresolved
active placement.

## Moving campaign residents

Use `scene.stepResidentFrom(index, feet, dx, dy)` to preview a move and
`scene.canStandResident(index, target)` to check a destination. The
resident's own body is excluded. Other active residents, doors, party
members and the static world still obstruct travel. The preview leaves
the actor in place. Commit with `scene.moveResident(index, dx, dy, run)`
before `scene.tick`. Supply metres of XY displacement for one fixed tick.
The command updates the collider, supported feet, room and facing. Later
commands in that tick use the new position. Prone and inactive residents
cannot move.

The optional `run` argument defaults to false and selects a visual gait.
The campaign supplies movement speed. If present, the corresponding
[converted gait](../convert/README.md#actor-actions) loops at its original
rate on moving ticks. A missing gait uses the other one if available.
Scripted actions take precedence. Without either clip a resident keeps
its idle pose while moving. There is no stride matching or turn blending.

Use `scene.faceResident(index, target)` to turn a resident or
`scene.faceParty(slot, target)` to request a turn for a stationary
follower. The leader uses `Input::face`. After the tick, query
`scene.moving(actor)` and `scene.animationActive(actor, row)` for the
committed state. A resident's line of sight can pass its own index as
the last argument of `scene.interactionVisible(start, delta, record,
targetSlot, sourceSlot)`. Leave a missing slot at `~0u`.

## Saved party slots

Use [full-party conversion](../convert/README.md#saved-party-roster)
to include up to three followers. `scene.partySize()` includes the hero
at slot 0. `scene.partyFeet(slot)` and `scene.partyYaw(slot)` read the
last simulation tick. Rendering interpolates independently for each
visible actor. A zero actor limit keeps the solo benchmark, while a
positive limit applies only to resident rigs.

The first two followers aim for opposite sides of the trail. A third
takes the center. At a waypoint, the loader resolves occupied slots
against already placed followers. Each walking follower checks the
others' capsules after its world sweep and can make one additional
tangential sweep per step. Wait and follow apply to the whole group.
Narrow passages can still separate the party. There is no long-range
path search for these companions.

`scene.pack().partyIdentity(slot)` returns a pointer for DAV v6 and v7,
or null for earlier formats and missing slots. Its `matches` method checks
the actor ID, active weapon set and every equipped item ID by slot and
set. It ignores inventory order. A changed outfit needs another
conversion to change the visuals. Check the identity before attaching a
campaign actor to a rendered slot.

## Playing actor actions

With [actor actions](../convert/README.md#actor-actions) in the area pack,
use `MotionActor::party(slot)` or `MotionActor::resident(index)`.
`MotionActor::hero()` and `MotionActor::companion()` still select slots
0 and 1. Resident indices identify individual placements even if several
share a rig. `scene.setResidentYaw(index, radians)` turns one active
placement around its supported position. A campaign event can call
`scene.playMotion(actor, Motion::attack)` or
`scene.playMotion(actor, Motion::hit, 0.5f)`. The same interface accepts
an unsigned animation row or a case-insensitive ANB node or ANI filename.
`scene.hasMotion(actor, key)` checks the loaded rig and
`scene.motionDuration(actor, key)` returns the authored length in seconds
or zero for an unavailable clip.

For packs converted with `--alternate-weapons`, apply the equipped
inventory set with `scene.setWeaponSet(actor, set)` on entry and when
the actor changes weapons. Set 0 selects the first set and set 1 the
second. An unavailable set returns false and keeps the current choice.
An actor retains that choice across promotion to the party. Other actors
sharing its rig keep independent choices. Read `scene.weaponSet(actor)`
to check the active set. The selected tree supplies new attacks and
weapon-specific clips. Body reactions and locomotion stay available in
both sets. A switch leaves an already playing clip's timeline intact.

For [paired actions](../convert/README.md#paired-actions), pass the other
actor's appearance row to `scene.motionDuration(actor, row, partner)`,
`scene.hasMotion(actor, row, partner)`, `scene.motionEvents(actor, row, partner)`
and `scene.playMotion(actor, row, seconds, loop, partner)`. Use the same
partner for timing, cues and playback. A missing override falls back to
the actor's ordinary clip for the selected weapon or body. The current
animation keeps its original numeric row, including during a paired
reaction. The scene leaves effect timing and attack resolution to gameplay.

`scene.motionEvents(actor, key)` returns an immutable range valid while
the scene is alive. Iterate it for the event's `type`, `target`, original
`seconds` and `value()` string view. The range is empty for absent clips
or missing EVT files. Playback speed changes leave these source times
unchanged. A caller that schedules combat events scales time by the
requested playback duration divided by the original duration.

A duration of zero on play uses the original length. An invalid request
or inactive resident returns false and leaves any current action alone.
Starting a new action replaces the previous one. `scene.stopMotion(actor)`
or the end of the action returns to the underlying idle or movement pose.
Each participant retains a reusable vertex stream allocated on first play.
Only visible participants require action skinning. The fixed simulation
clock controls playback time and repeated views do not advance the clock.
These one-shots never apply root movement, decide hits or trigger scripts.
The caller supplies events. The current path has no additive layers,
automatic weapon transitions or crossfades.

## Build and test on a PC

Use CMake 3.22 or newer, C17, C++17, Ninja and the single-precision
[Box3D checkout](../../PHYSICS.md#build-without-physx) at
`804557eb957ae77454c33f09b34a23bd4ffb0708`. From the repository root,
set `BOX3D` and `PACKS` to absolute paths outside the checkout. Omit
`DAO_AREA_PACKS` to run the generated tests only.

```sh
cmake -G Ninja -S native/vita/area -B build/trail-host \
  -DCMAKE_BUILD_TYPE=Release -DDAO_BOX3D_ROOT="$BOX3D" \
  -DDAO_AREA_TEXTURE_MIB=8 \
  -DDAO_AREA_SIMD_TESTS=ON -DDAO_AREA_PACKS="$PACKS"
cmake --build build/trail-host
ctest --test-dir build/trail-host --output-on-failure
mkdir -p build/trail-host/results
build/trail-host/dao_area_host "$PACKS" --write-physics build/trail-host/results
python3 -B native/vita/area/report.py --source desktop --packs "$PACKS" \
  build/trail-host/results/*-physics.csv
```

The optional `-DDAO_AREA_PREVIEW=ON` uses GLM, Vulkan, glslangValidator
and stb_image_write.h. Run `dao_area_preview "$PACKS" "$OUTPUT" all walk`
with an existing private output directory. It renders an arrival,
walking and reverse camera view in each area. It shares pack loading,
movement, pose interpolation, culling and HUD commands. Its shaders,
lighting, texture sampling and alpha cutoff are the desktop renderer's.
It cannot validate GXM pixels or measure Vita throughput.

To preflight a [1.02 photo request](../bridge/README.md#optional-tours-and-photos-in-102)
locally, pass only its numeric fields after `--photo`. The preview shares
the stick replay and pose updates, renders the requested world size and
composites the HUD at native resolution. The output filename ends in
the decimal plan CRC. Texture memory and pacing options apply only in
the device test. This operation reads local files and never contacts
the handheld.

```sh
build/trail-host/dao_area_preview "$PACKS" "$OUTPUT" denerim --photo \
  "960 8 1 1 12 25,0,600,0,0,0 38,0,0,1000,0,0"
```

On ARMv7 Linux, pass `-DDAO_AREA_ARM_NEON=ON` to exercise the same optional
kernels as the handheld. For cross-compiling, provide a hard-float
toolchain and use `qemu-arm -cpu cortex-a9 -L "$ARM_RUNTIME"` before each
test executable, or set `CMAKE_CROSSCOMPILING_EMULATOR` for CTest. Use
`--source arm-qemu` to verify the paired reports. QEMU user mode runs
Linux ELF files and does not execute the VPK.

## Build the VPK

Set `VITASDK` to a VitaSDK installation on the build machine. Python
generates original indexed LiveArea artwork. The [shader notices and
digests](gxm/shaders/SOURCES.md) cover the included GXM programs.

```sh
export PATH="$VITASDK/bin:$PATH"
cmake -G Ninja -S native/vita/area -B build/trail-vita \
  -DCMAKE_BUILD_TYPE=Release -DDAO_BOX3D_ROOT="$BOX3D" \
  -DDAO_AREA_TEXTURE_MIB=8 \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake"
cmake --build build/trail-vita
```

Use `build/trail-vita/dao-area.vpk` with a matching
[Windows companion](../bridge/README.md#dao-trail). The VPK contains the
SELF, LiveArea metadata, generated icons and notices. No installed game
DLL, PhysX SDK, Vulkan loader or Windows runtime is required on the Vita.

## Offline QA title

In a **separate build directory**, add `-DDAO_AREA_QA_BUILD="$BUILD_ID"`
to the VitaSDK configuration above or to the Linux host configuration.
The ID must contain 32 lowercase hexadecimal digits with at least one
nonzero digit. The public marker `DAOQA1-BUILD-<build>` appears once
in the uncompressed SELF. The QA package is `dao-qa.vpk`, title
`DAO Trail QA` (`DAOQA0001`, version 01.00). It omits the link transport,
pairing and interactive play. Without that build option the ordinary
title and its link workflow remain in place.

The QA title reads its six area files from `ux0:data/dao-area` and uses
**only** `ux0:data/dao-trail-qa` for jobs, stage information and replies.
On Linux, run `dao_area_host PACKS --qa QAFOLDER` with two distinct
directories. The Linux renderer exercises the protocol using a mock
readback. Its `host` timing rows cannot measure Vita display performance.

Create the mailbox directory before launch. Supply a single ASCII line
of at most 1,535 bytes including the final LF, published by renaming a
closed temporary file to `request.txt`. Each job gets a fresh nonzero
32-digit lowercase hexadecimal ID. Use the compiled build ID and a
single normal area preset or bounded input recording.

```text
DAOQA1 <job> <build> <command>
```

The command is `status` or one of `forest`, `ruins`, `denerim` followed
by `-physics`, `-render`, `-shot`, `-walk`, `-pace`, `-tour <plan>` or
`-photo <plan>`. The [recording limits](../bridge/README.md#optional-tours-and-photos-in-102)
are identical to the normal title. Each launch claims one request and
exits. A malformed request or a build mismatch produces no receipt.
An interrupted job is never resumed. A launch without a new request
leaves the last completed reply available. Collect that reply before
submitting another request. The title reserves `qa-*.tmp` for its own use.

With `-DDAO_AREA_QA_SCRIPTS=ON`, a status response also requires the
[campaign VM](../campaign/README.md) to complete both branches of a small
original test program and dispatch a separate area interaction. This uses
the same interpreter as item restrictions.
No save, private script or inventory data is packaged. The check runs
outside measured work. Match the signed build to its build options
before interpreting the normal status response as VM evidence.

Read `result.bin` only after validating `done.txt` against the job,
build, platform and exact byte count. The receipt has a single final LF.

```text
DAOQA1 <job> <build> <vita|host> <bytes>
```

The result is the ordinary DAOV1 status or failure line, a complete
CSV, or a capture header followed by 960 × 544 × 4 RGBA bytes. Check
for `failed 7`, `failed 8`, `failed 9` and CSV rows ending in `FAIL`.
Delivery and test success are distinct. The QA `stage.bin` checkpoint
records failures and interruptions for a subsequent status request.
Circle (Ctrl+C on Linux) stops the test and publishes `PAUSED` plus LF
in `paused.txt`. Launches remain paused while this file exists. Clear any
pending request before removing the marker to resume. On external power
the title refreshes the idle timer every ten seconds during a job.

The Linux QA build adds the `area_qa_mailbox` CTest. Configure
`DAO_AREA_PACKS` to include a local stop, captures and benchmark results.
For both full-length paced runs, use the same inputs with
`python3 native/vita/tests/area_qa.py --host "$HOST" --build "$BUILD_ID" --packs "$PACKS" --paced`.

## Version 1.01 options

* The loader accepts the converter's optional `--packed-collision`
  output and the earlier raw collections. Use raw data with a 1.00 VPK.
  Packing removes duplicates without rounding vertices or changing shape
  order. The three initial collision files shrink from 2,286,779 bytes to
  1,203,187 bytes. This saves storage. The forest took longer to decode
  in a desktop test.
* The 1.01 handheld test kit uses `-DDAO_AREA_TEXTURE_MIB=8` for the
  [asynchronous mip cache](texture_cache/README.md). Zero, the CMake
  default when the option is omitted, keeps all textures
  resident. A nonzero value from 2 to 48 controls one pool. The existing
  area settings may require a larger pool to avoid visible texture changes.
  The timings overlay shows full-detail versus visible materials and
  pending reads. The pool applies to GXM, while the optional desktop
  Vulkan preview always uses complete texture chains.
* The ARMv7 builds can apply NEON to character skinning. The choice is
  shared with the Box3D kernel selector. The `neon_calls` column still
  counts Box3D calls only. The host `area_skinning_packs` test compares
  actual and interpolated frames with the reference scalar loop.
* The GXM [presentation queue](gxm/README.md#timing-and-storage) exposes
  completion latency and successive vblank counts without blocking the
  graphics thread. This differs from an on-GPU timestamp.

## Presentation in 1.03

Interactive play initially targets one display refresh. The fixed simulation
clock advances from elapsed time even if rendering misses a refresh. Each
intermediate view interpolates camera angles, character positions, facing
and floor contact positions. The camera tests its line of sight at the
interpolated position. Adjacent rooms remain eligible while crossing
between them. Collision, input actions and skeletal poses still advance
at 30 Hz. Reset discards the previous view.

For hardware profiling use a [recorded tour](../bridge/README.md#optional-tours-and-photos-in-102)
with cadence 0. In this build each simulation tick produces two views.
The run has 60 warm-up presentations and 1,800 measured presentations,
so the scored segment covers exactly 900 simulation ticks. A slow run
takes longer to replay the same movements. This is a fixed-input
renderer benchmark. The interactive loop catches up on elapsed time.
Cadence 1 and the fixed `-pace` preset still target two refreshes and
advance 1,800 simulation ticks. A 60 Hz comparison must use the same
format, route, presentation policy and packs in both builds.

The Windows panel accepts the existing 102 recording schema. Use the
signed executable identity to distinguish builds. `lost_vblanks` counts
excess refreshes over the selected policy. `over_33333` retains its
literal 33.333 ms threshold for both policies.

## Development build 1.02

* The [GXM renderer](gxm/README.md) reuses unchanged pose and lighting
  streams across two fenced frame slots. Dynamic lighting runs a four-wide
  NEON kernel on Vita. A single depth-tested draw places soft contact
  shadows at accepted floor hits. The scalar setting in an input recording
  controls Box3D and skinning. It leaves GXM lighting unchanged.
* A display callback can hold a frame for one refresh before requesting
  the next flip. It waits for the submitted buffer in paced mode. Compare
  this against CPU pacing with the same recorded inputs. Refresh deltas
  use the low 16 bits of adjacent counter values. This avoids a rollover
  seen on hardware in 1.01.
* [Recorded tours and photos](../bridge/README.md#optional-tours-and-photos-in-102)
  accept bounded analog input, area, world resolution, texture budget,
  actor limit, solver selection and pacing policy. No VPK or game data
  is transferred by a request. Version 1.01 can repeat any of its fixed
  presets during a link. It cannot run custom recordings.

## Benchmark definitions

**Physics.** Each case uses a fresh world. Spawning and allocating the
scene are outside the measured ticks. Each group of 1, 4, 16, 32 or 64
controllers walks a phase-shifted square over 96 ticks at 30 Hz. Position
proposals see the previous tick's other controllers. Every agent has a
terrain ray. The mixed variant also runs eight dynamic spheres, a sensor
with enter, stay and leave events, and a pinned 8×8 cloth. Those test
props are generated and operate on real terrain. The scene is a controlled
load, without the campaign AI or encounter scripts.

The scalar variant uses Box3D's portable four-wide code. The NEON variant
selects the ARMv7 implementations of contact solving and separating-axis
tests. These labels apply to those kernels only. Both builds can use the
processor's normal floating-point instructions. A zero `neon_calls` count
means no alternate kernel ran. The checksum covers quantized controller
and ray results. Counts of contacts and triggers are compared separately.
It cannot establish bit-identical rigid trajectories. The standalone
`dao_area_simd_test` also compares trajectories on generated geometry.

**Rendering.** The scripted route uses the same 180 input samples at
960×544, 720×408 and 480×272, after 12 warm-up submissions per size. Each
sample advances one fixed tick. It walks forward, backtracks and pans
both ways. The interactive rate limit is absent here. The display queue
still presents at vblank. Repeated runs can expose thermal or clock
changes. Capture requests run separately from the frame measurements.

**Display pacing.** The separate `-pace` test draws a native 960×544
scene. There are 60 warm-up frames at rest, then ten blocks of 180
frames each. Each block walks ahead for 72 ticks, reverses for 72 and
pans for 18 ticks each way. It requests a frame every two display
refreshes and advances one simulation tick per frame for reproducibility.
Interactive play can catch up by up to four ticks after a stall. The
test scores every measured callback interval, including the one from
the last warm-up frame. The first warm-up callback has no predecessor.
When a companion is loaded both characters must move and the companion
must have been submitted for drawing. A passing row confirms the
workload and recording were complete. Check frame times separately.

Run the two scorers on separate file lists in the private results folder.

```sh
python3 -B "$TRAIL/report.py" --source vita --packs "$PACKS" --export short.csv \
  area-result-*-physics.csv area-result-*-render.csv
python3 -B "$TRAIL/pace/report.py" --source vita --packs "$PACKS" --export paced.csv \
  area-result-*-pace.csv
```

Set `TRAIL` to the absolute path of `native/vita/area`. The pace export
contains the warm-up, ten blocks and a total per request. Select only
`block=total` to compare runs. For offline CSVs the run ID is zero.
Score repeat offline runs of the same area separately. The companion
stores each linked run with a distinct ID.

For 1.02 recorded tours use a separate invocation. The original request
files are required. The scorer binds each run to its recorded controls
and settings and accepts stationary camera tests. Run the following in
the results directory with `REQUESTS` pointing to the retained inputs.

```sh
python3 -B "$TRAIL/pace/report.py" --source vita --packs "$PACKS" \
  --requests "$REQUESTS" --export tours.csv area-result-*-tour.csv
```

Only to reproduce a confirmed 1.01 counter rollover, supply
`--legacy-vcount-wrap` to the fixed walk command. The scorer checks
the independent timing, flags the affected block and total, and
sets their excess counts to -1. It rejects inconsistent reports.

| Additional paced fields | Interpretation |
| --- | --- |
| `presentations`, `intervals`, `missing`, `dropped` | Require 1,800 presentations and intervals in each total, with zero missing or dropped callbacks |
| `display_us`, `vblanks`, `lost_vblanks` | Mean callback interval, total display refreshes and sum of refreshes over two per frame. A three-refresh frame followed by one refresh counts as one excess even if the mean is unchanged |
| `ready_us`, `presented_us` | Time from ticket submission to display callback entry and to return from its vblank wait, including driver queues and scheduling |
| `process_us`, `work_us`, `pace_us` | Main loop wall interval, timed work through render return including explicit graphics waits, and voluntary pacing wait. Instrumentation runs outside the work segment |
| `full_pct`, `loads`, `evictions` | Full mip chains as a percentage of unique visible textures per frame summed across frames, plus completed read promotions and evictions. Every texture gets equal weight. The final worker transfer can still be pending |
| `pool_bytes`, `worker_bytes` | Already included in `texture_bytes` and `staging_bytes` respectively. A zero worker allocation can mean the whole area fits |

At 59.94 Hz two refreshes take about 33.37 ms. Use excess vblanks,
1% lows and worst interval alongside the mean. A strict 33,333 μs
threshold will flag normal two-refresh intervals. The callbacks are
the app's view of presentation and include thread wake-up latency.

**Read the short results.** Use `report.py --source vita --packs "$PACKS"`
with the private hardware CSVs, and optionally `--export SUMMARY.csv`.
Use `--source vita-emulator` for a Vita emulator. Use only one device,
build, input and clock configuration per group. The validator requires
complete workloads, checks request IDs, validates paired results and
avoids mixing file revisions. It omits run IDs and host performance
numbers from exported summaries. Save raw reports privately, including
failed attempts. Multiple launches are summarized as medians of their
per-run metrics. Worst time and sampled heap peak use maxima.

| Fields | Interpretation |
| --- | --- |
| `mean_us`, `median_us`, `p95_us`, `p99_us`, `worst_us` | Tick duration or wall time between returned render submissions. Percentiles use nearest rank. Median averages the middle pair for even sample counts |
| `fps`, `low1_fps`, `over_33333` | Reciprocal of mean frame time, reciprocal of mean of the slowest rounded-up 1%, and count over 33,333 µs. FPS fields are unavailable for isolated physics |
| `movement_us`, `rays_us`, `rigid_us`, `cloth_us` | Mean phase wall times. In render runs, movement includes camera collision probes and support checks inside `simulation_us` |
| `simulation_us`, `prepare_us`, `submit_us`, `wait_us` | Tick including animation, CPU draw preparation, remaining render-call wall time and explicit fence or queue waits. These exclude asset loading |
| `thread_ticks`, `elapsed_us` | Raw kernel run clock delta and wall duration of the measured loop, including between-tick instrumentation. The 1.00 kernel counter sometimes returns zero or spans earlier work. Never interpret it as CPU time. Physics includes temporary workload setup and teardown in these two fields only |
| `gpu_us` | Unavailable on retail GXM. A fence wait includes queue and scheduling delays. Submission intervals are independent of a hardware GPU timer |
| `arm_mhz`, `gpu_mhz`, `bus_mhz`, `xbar_mhz` | CPU, GPU, bus and crossbar reads before each row and again at its end. There is no independent DRAM frequency query here. `dram_mhz` stays −1 |
| `battery_centi_c`, `battery_pct` | Battery sensor in hundredths of °C and remaining charge. No SoC temperature is inferred |
| `peak_heap`, `heap_used`, `heap_free` | Sampled newlib heap usage in bytes. Samples include load staging for graphics, start and finish, every 12 physics ticks or 60 render submissions. Shorter spikes may be missed |
| `free_blocks`, `largest_free`, `fragmentation_pct` | Free chunks and largest provable contiguous span, including the unused fixed heap tail. Percentage is 100 × (1 − largest/free) when known |
| `allocations`, `requested_bytes` | Successful public allocation calls and bytes requested during the loop, including temporary setup. Excludes private libc allocations and direct kernel blocks |
| `user_free`, `cdram_free`, `phycont_free` | Kernel-reported free memory after the case, separate from the reserved application heap |
| `geometry_bytes`, `texture_bytes`, `target_bytes`, `staging_bytes`, `instance_bytes` | Page-rounded graphics storage. See the [GXM breakdown](gxm/README.md#timing-and-storage) for the parameter buffer and exclusions |

Negative one means unavailable. The application has no clock setters.
Measure the stock configuration before considering any other profile.
A 180-frame run is a short diagnostic. At that length only two intervals
determine the 1% low. Use repeated runs and sustained interactive testing
before drawing conclusions about 30 FPS gameplay.
