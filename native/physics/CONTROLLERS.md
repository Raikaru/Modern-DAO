# Campaign scene queries and character movement

The game and standalone viewer use the same Box3D world and controller
solver. [queries.h](queries.h) exposes the portable interface. The game
bindings in [scene_queries.cpp](../engine/box/scene_queries.cpp) and
[controllers.cpp](../engine/box/controllers.cpp) translate scene ownership,
layer masks, object IDs, collision flags and hit reports.

## Reproduce the checks

Use the [native prerequisites](../PHYSICS.md#build-without-physx) and a
single-precision Box3D checkout. From the repository root run

```sh
cmake -S native -B ../box-build -DCMAKE_BUILD_TYPE=Release \
  -DDAO_BOX3D_ROOT="$PWD/../box3d" -DDAO_WINDOW=OFF -DBUILD_TESTING=ON
cmake --build ../box-build --target dao_campaign_queries dao_world_test dao_collision_check dao_motion_check
ctest --test-dir ../box-build -R '^(collision|campaign_queries)$' --output-on-failure
```

The synthetic tests cover finite rays, bounds, filter changes, enabled
state, mesh seams, convex hulls, moving bodies, controller interactions,
grounding, wall slides, step heights, ceilings and initial overlap. They
require no installed game, graphics device or vendor physics SDK. The
campaign query tests also passed under ARMv7 QEMU with both Clang and
GCC, using scalar VFP and NEON builds.

For a private area and matching controls from the
[reference probe](../PHYSICS.md#compare-with-physx), run

```sh
../box-build/dao_campaign_queries "$area.bin" "$control.csv"
../box-build/dao_collision_check "$area.bin" "$control.csv"
../box-build/dao_motion_check "$area.bin" "$control.csv.motion"
```

Here `area` and `control` are paths without file extensions. The two ray
commands check the campaign and viewer entry points respectively. The
first compares both closest and all-hit results. The movement command
reports initial clearance, end overlaps, and ground losses in addition to
the original regression totals. All input rows count toward the existing
thresholds. To run the continuous walks, supply `DAO_WALK_INPUTS` to the
optional reference build as described in the comparison instructions.

To check interactions with live actors, enable
`-DDAO_PHYSICS_BINDING_TEST=ON` in separate [game builds](../ENGINE.md)
for PHYSX and BOX3D. Set `REF` and `BOX` to those absolute build paths,
respectively. The headless check creates synthetic scenes through the
campaign interfaces. Run both checks from the repository root and
capture stderr along with stdout.

```sh
cmake --build "$REF" --target dao_game
cmake --build "$BOX" --target dao_game
HOME="$REF/physics/profile" "$REF/engine/dao_game" --physics-binding-check > "$REF/binding.log" 2>&1
"$BOX/engine/dao_game" --physics-binding-check > "$BOX/binding.log" 2>&1
python3 -B native/tests/controller_binding.py "$REF/binding.log" "$BOX/binding.log"
```

## Query behavior

- Rays and sweeps take world-space displacement vectors. A finite ray
  includes its endpoint. The game wrappers preserve open endpoints where
  required. Unlimited rays reach past the world's current bounds.
- Each query returns the first contact per shape sorted by distance, body,
  shape and triangle. The hit identifies the body, local shape index,
  material, gameplay mask and actor metadata. Geometry callbacks run
  against live filters. A rejected near hit leaves farther hits eligible.
- Active group bits, included layers, excluded layers, body type,
  triggers, self exclusion and the optional predicate are separate tests.
  An omitted layer mask allows untagged geometry. An explicit zero
  includes no layers.
- Campaign rays skip a box containing their origin. A rounded shape can
  report a zero-distance hit. Vertical rays use each static shape's
  original frame to avoid roundoff from compound transforms. For nearly
  axial capsule casts, projection and quadratic roots use double precision.
  The world and public results remain single precision.
- Sphere, capsule and oriented-box probes use Box3D's broad phase and mesh
  acceleration. Rounded casts use conservative advancement with Box3D
  distance queries. Separating axes give contact times between polyhedra
  and escape normals for intersecting cores. Mesh casts respect face
  winding. An overlap can detect either side of a triangle.

## Controller behavior

`moveController` takes a center and a full three-dimensional displacement.
It returns the new center, side, ceiling and ground flags, a support normal
and per-contact reports. The game registers a kinematic proxy, ignores it
during its own move, and checks the other controller's interaction mode.
The binding dispatches controller and shape callbacks after traversal,
when a callback can safely queue a release.

Clearance is measured along travel. A step raises the controller, slides
it laterally and descends by the step plus requested downward travel.
Each slide redirects only the remaining movement. For a shared mesh edge,
the more opposing face supplies the slope at the earliest contact. A
steep mesh or a supporting point above the bottom of the raised capsule
causes a constrained retry at the original height. An isolated wall test
with two capsule radii identified a 0.01-unit directional offset in the
original capsule slide normal. This correction applies to game capsule
slides on boxes and meshes.

For a box, the height test uses the point closest to the lower capsule
center at the start of descent. On an incline the eventual sweep contact
lies farther downhill. Using it for the height test let characters climb
steep boxes in short steps. The nearest point is clamped to the box in
its local frame, including for a moving or rotated child shape.

The caller supplies gravity. `CCCreature::UpdateController` and
`World::move` both retry from the original position with no step if the
first attempt hits a ceiling. The portable default permits bounded
overlap recovery. `ControllerSettings::campaign()` lets the creature leave
existing penetrations because its placement and incremental growth checks
handle fit separately. On lateral and downward moves, a capsule shell
already intersecting one triangle of a box face can still meet the other
at the shared diagonal. The controller checks this remaining contact
before discarding the whole box.

## Measurements

These Linux x86-64 checks used Clang 19 with floating-point contraction
disabled. The reference character library ran in a separate comparator.
The two grids share some areas but sample different origins. Their totals
should be read independently.

| Check | Saved grid, 13 areas | Fresh grid, 25 areas |
| --- | ---: | ---: |
| Rays and hits | 13,312 / 7,644 | 25,600 / 16,396 |
| Hit-status or shape-type disagreements | 0 | 0 |
| Distances differing by more than 0.001 | 0 | 3 |
| Distances outside 0.001 plus one part per million | 0 | 2 |
| Largest ray distance error | 0.000996 | 0.001938 |
| Independent moves | 38,220 | 81,980 |
| Endpoints within 0.001 | 37,567 | 80,328 |
| Endpoints within 0.01 | 37,806 | 80,902 |
| Endpoints farther than 0.1 | 217 | 496 |
| Endpoints farther than 1 | 25 | 26 |
| Ground flags agreeing | 38,204 | 81,964 |
| Side flags agreeing | 37,976 | 81,281 |
| Ceiling retries agreeing | 38,196 | 81,879 |
| Initially clear moves | 34,690 | 72,890 |
| Ground lost where reference had support, initially clear | 0 | 0 |
| Largest error from an initially clear position | 0.258541 | 0.258539 |
| Largest error over all positions | 10.463821 | 10.463199 |

All movement files passed the original per-area limits. The saved Windows
x86 and x64 ray controls also matched every hit decision and shape type.
Maximum distance errors were 0.000862 and 0.000996 respectively.

Before the inclined-box and overlapping-face corrections, 37,794 saved
and 80,804 fresh endpoints were within 0.01. The corrections improved
aggregate agreement. Error increased by more than 0.001 on one saved
move and six fresh moves, and three fresh moves lost side-flag agreement.
Neither grid gained any new ground-flag disagreements or errors over one
unit. The ceiling retry counts and ray results were unchanged.

**Two fresh ray comparisons fail.** Both are capsule end-sphere hits.
In `oth000d`, ray 169 returned 63.798180 against 63.796593. In
`oth001d`, ray 605 returned 37.197376 against 37.195438. An independent
double-precision calculation using the original actor and shape matrices
agreed with both Box3D distances within 0.00001. The recorded answers
and comparison thresholds remain unchanged.

For these two rays, intersecting the serialized capsule end spheres at
higher precision gives 63.798181 and 37.197375. The reference hit points
are outside the surfaces by 0.001056 and 0.000361 respectively. In the
first case, increasing the origin height by 0.00000763 between saved and
fresh grids decreased the reference distance by 0.000584. The portable
distance increased by the height change. Keep the two recorded failures
visible when assessing compatibility.

**Game binding checks.** All 29 paired moves agreed on inputs, final
flags, ceiling retries and callback categories. The largest endpoint
distance was 0.00000204 on a glancing contact with another character.
The cases include stationary and approaching controllers, interaction
filters, a moving crate, a raised and displaced platform, stairs, a low
ceiling and both directions on inclined boxes. At a rise of two units
per horizontal unit, moves of 0.04, 0.1 and 0.3 uphill stopped with
ground and side contact. A 0.1 move downhill descended 0.2.

**Recorded moves.** Ten Denerim capture windows supplied 76,973
[independent replay inputs](../tests/controller_replay.md), including
31,843 from PHYSX and 45,130 from BOX3D. On each matching static area
the two replays agreed on all 76,973 flag sets. Endpoint distance was
at most 0.001 for 75,989 calls and at most 0.01 for 76,970. The median
was 0.000000313, the 99th percentile 0.001729 and the maximum 0.027845.
The box corrections left all recorded replay rows unchanged.

The static replays omit other characters and moving objects. Live
callbacks reported 1,333 calls with another controller and none with a
dynamic or kinematic obstacle. Among the other 75,640 calls, the Box3D
static replay matched the live flags on 75,630. Unreported interactions,
other scene geometry and cached contacts can still affect a live call.

**Continuous walks.** Starting from two saved Forest Clearing positions,
both controllers integrated their own positions through 16 routes of 240
frames each. All 3,840 frames agreed on ground, sides and ceiling retries
and stayed within 0.01. Peak position error was 0.008935 and the largest
endpoint error was 0.000983. The earlier viewer solver had 3,705 frames
within 0.01, a peak of 0.03178 and two side-flag differences. This test
covers static traversal with identical inputs. It excludes gameplay AI,
animation, the ground cache, moving platforms and other characters.

## Interpreting large movement differences

The stress grid places a full party capsule 0.25 units above each ray
hit and asks for five independent moves. This includes non-walkable
scenery. The overlap diagnostic checks the capsule core plus radius with
the movement layers and counts penetration deeper than 0.00001. **Every
error over one unit** began inside a steep obstruction and also failed
the game's growth mask `0x11024`. For the initially clear starts, five
saved and nine fresh endpoints overlapped a surface. The corresponding
reference endpoints also overlapped geometry in every one of those cases.

The largest differences on the saved and fresh grids now occur at
nearby positions in `area0010` and `oth000d` respectively. The start
penetrated a nearly vertical capsule by about 0.175 units. Box3D descended
10.31 units and the reference rose about 0.15. The previous fresh maximum
in `den400d` began about 0.072 units inside a tilted box. Both solvers
now descend 10.31 units there and agree on the unsupported endpoint.

A separate **earlier growth diagnostic** used the 25 saved and 41 fresh
rows over one unit before the box corrections. Fifteen of those fresh
rows now fall within one unit at full size, leaving the 26 in the table.
The earlier diagnostic repeated the original rows using the sizes allowed
by `CCCreature::UpdateControllerExtents`. Starting at the game's epsilon
dimensions, it grew radius and height in 0.1-unit increments until the
next size overlapped geometry. It then sent the same displacement from
the same coordinates to the live reference and Box3D with those dimensions.
On the saved grid all 25 flag sets agreed and the peak error was 0.000803.
On the fresh grid all 41 ground and retry flags agreed, 36 side flags
agreed and the peak error was 0.386058. No difference exceeded one unit.

In the game, `CCCreature::SyncPositionFromController` keeps the previous
elevation on an unsupported move and calls `SnapToGround(false)`. A large
downward sweep alone therefore does not establish a visible fall. These
comparisons cannot rule out sticking or placement failures after a
teleport, a moving obstacle or a failed search for clear ground.
