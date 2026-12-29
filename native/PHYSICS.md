# Box3D physics and comparison tests

The [Linux game](ENGINE.md), [scene viewer](SCENE.md) and
[Vita area explorer](vita/area/README.md) share the
[`dao_collision` library](collision.cmake). The game adds
[scene ownership, callbacks and physics interfaces](engine/box).
See the [replacement tracker](physics/REPLACEMENT.md) for campaign
coverage and the [dependency map](physics/DEPENDENCIES.md) for the
optional PhysX reference and Windows builds.

## Build without PhysX

The standalone tests require CMake 3.22+, C17 and C++17 compilers and
a single-precision [Box3D](https://github.com/erincatto/box3d) checkout
(MIT). They run without Vulkan, SDL, a GPU or game data. From the
repository root, use Git to obtain the tested revision or point `BOX3D`
at an existing checkout of it.

```sh
BOX3D="$PWD/../box3d"
git clone https://github.com/erincatto/box3d.git "$BOX3D"
git -C "$BOX3D" checkout --detach 804557eb957ae77454c33f09b34a23bd4ffb0708
CPU="$PWD/../box-cpu"
cmake -S native -B "$CPU" -DCMAKE_BUILD_TYPE=Release \
    -DDAO_PHYSICS_ONLY=ON -DBUILD_TESTING=ON -DDAO_BOX3D_ROOT="$BOX3D"
cmake --build "$CPU" --parallel
ctest --test-dir "$CPU" --output-on-failure
```

| CTest | What it checks |
| --- | --- |
| [`collision`](tests/world.cpp) | Static shapes, filters, metadata, slope, step, ceiling, ledge, rigid drop and step accumulator |
| [`campaign_queries`](tests/campaign_queries.cpp) | Closest and ordered rays, terrain ties, overlaps, sweeps, controller motion and live filtering |
| [`campaign_bodies`](tests/campaign_bodies.cpp) | Actor lifetime, forces, joints, contacts, trigger phases and metadata changes |
| [`portable_mesh`](tests/portable_mesh.cpp) | Mesh packing, vertex and index strides, malformed records |
| [`portable_cloth`](tests/portable_cloth.md) | Geometry, pins, wind, gravity, sleeping and render output |

A native build with Python 3.9+ also registers a generated
[controller replay test](tests/controller_replay.md). Use separate
build directories for the [game](ENGINE.md#build-and-launch) and
[viewer](SCENE.md). `DAO_PHYSICS_ONLY` stops before graphics configuration.

## Compare with PhysX

Keep inputs, controls, builds and SDKs outside the repository. Set
`GAME` to a local PC installation and `INPUTS` to a new private directory.
The [extractor](../probes/game_data.py) reads PC records directly.

```sh
python3 -B probes/game_data.py --game "$GAME" --out "$INPUTS"
```

**Replay existing controls without the SDK.** Set `CONTROLS` to the
directory with matching `areaNNNN.csv` files. CTest adds viewer and
campaign rays for each `areaNNNN.bin`, plus movement for each available
`areaNNNN.csv.motion`. The optional `DAO_GAME_ROOT` enables the cloth
attachment replay. For mesh and cloth assets alone, leave
`DAO_PHYSICS_CONTROL` empty.

```sh
cmake -S native -B "$CPU" -DDAO_PHYSICS_INPUTS="$INPUTS" \
    -DDAO_PHYSICS_CONTROL="$CONTROLS" -DDAO_GAME_ROOT="$GAME"
cmake --build "$CPU" --parallel
ctest --test-dir "$CPU" --output-on-failure
```

When `meshes.csv` and `cloth.csv` are available, compare fingerprints
and report peak displacement differences explicitly.

```sh
"$CPU/dao_portable_mesh" "$INPUTS/meshes.bin" "$CONTROLS/meshes.csv"
"$CPU/dao_portable_cloth" "$INPUTS/meshes.bin" "$CONTROLS/cloth.csv"
```

**Generate new controls on x86-64 Linux.** Set `PX` to the
[unpacked PhysX 2.8.3.3 kit](README.md#optional-linux-physics).
Use a fresh build with both providers. CTest creates control files under
`$REF/physics` using its private loader profile.

```sh
REF="$PWD/../physics-reference"
cmake -S native -B "$REF" -DCMAKE_BUILD_TYPE=Release \
    -DDAO_PHYSICS_ONLY=ON -DBUILD_TESTING=ON -DDAO_BOX3D_ROOT="$BOX3D" \
    -DDAO_PHYSX_ROOT="$PX" -DDAO_PHYSICS_INPUTS="$INPUTS"
cmake --build "$REF" --parallel
ctest --test-dir "$REF" --output-on-failure
```

The [dynamics check](tests/dynamics.cpp) compares timing, free flight,
first rebound and resting height across 72 sphere and cube drop trials.
It logs later trajectory differences separately. The
[CPU benchmark](benchmarks/README.md) measures individual workloads.

## Interpret the comparisons

The [shared settings](../source/include/Port/PhysicsSettings.h) distinguish
world gravity (−9.8 units/s² along Z) from the controller's downward sweep
(−9.81 units per move). Shape skin defaults to 0.05 units, controller
clearance to 0.1 and step height to 0.5. The [viewer controller](physics/controller.cpp)
uses the campaign's capsule dimensions and low-ceiling retry.

* **Rays.** The reference samples a 32 × 32 grid per area. Both Box3D
  paths use the recorded origins and require the same hit decisions and
  shape types. Distance tolerance is `0.001 + 0.000001 × reference distance`
  in game units. The saved 13-area set passed. A fresh set included
  those 13 areas and 12 more. Two capsule distances exceeded tolerance.
  Hit decisions and types agreed across all [38,912 samples](../evidence/phase6/box3d-campaign.md#area-measurements).
* **Independent moves.** Each hit places the capsule 0.25 units above the
  surface. From that position the test tries standing still and moving
  0.125 units in each cardinal direction. Each area needs at least 95% of
  endpoints within 0.01, at most 2.5% farther than 0.1 and at least 99%
  ground agreement. Both grids passed these movement limits. Every error
  over one unit began inside a steep obstruction.
  The [controller report](physics/CONTROLLERS.md#measurements) includes
  initial clearance, failed ray cases and recorded gameplay inputs.
* **Continuous walks.** Add `-DDAO_WALK_INPUTS="$ROUTES"` to the reference
  configuration. Each `areaNNNN.walk` line holds whitespace-separated foot
  X, Y, Z, controller height, appearance radius and yaw in radians. Each
  start gives eight 240-frame square routes. Both solvers carry their own
  positions. The test requires full ground agreement, maximum error at
  most 0.05 and 95% of frames within 0.01. The two Forest Clearing starts
  stayed within 0.01 on all 3,840 frames. These routes exclude other
  characters, dynamic actors, AI and the game's ground cache.

## Live Linux campaign comparison

For gameplay, build each provider separately and follow the
[paired binding checks](physics/CONTROLLERS.md#reproduce-the-checks)
or [record and replay movement](tests/controller_replay.md). See the
[campaign results](../evidence/phase6/box3d-campaign.md) for playtests.

The optional [Denerim observer](benchmarks/campaign/README.md#compare-box3d-with-live-campaign-queries)
requires both roots, `DAO_CAMPAIGN_PHYSICS=PHYSX`,
`DAO_CAMPAIGN_BOX3D_AUDIT=ON` and the runtime variable `DAO_BOX3D_AUDIT=1`.
PhysX supplies all gameplay results. [The observer](engine/box3d_audit.cpp)
mirrors a binary static collection and compares ray distances, types and
metadata with and without caller filters. It caps segments at 2,048 units
and excludes bounds-only queries, moving blockers and custom callbacks.
The [observer results](../evidence/phase6/denerim-t4.md) include the
vertical box-edge correction. Keep this extra work out of timing runs.
