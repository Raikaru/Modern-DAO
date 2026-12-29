# Campaign rigid bodies and joints

The campaign adapter uses one single-precision Box3D world for a scene's
rigid bodies, controllers, rays, sweeps and overlaps. The portable API lives in
[world.h](world.h) and [bodies.h](bodies.h). Distances are in game units,
times in seconds and angular values in radians. Z points up.

## Run the standalone checks

Use the [native prerequisites and Box3D revision](../PHYSICS.md#build-without-physx).
From the repository root, with Box3D in the adjoining directory, run

```sh
cmake -S native -B ../box-build -DCMAKE_BUILD_TYPE=Release \
    -DDAO_BOX3D_ROOT="$PWD/../box3d" -DDAO_WINDOW=OFF -DBUILD_TESTING=ON
cmake --build ../box-build --target dao_world_test dao_campaign_bodies dao_campaign_queries
ctest --test-dir ../box-build -R '^(collision|campaign_bodies|campaign_queries)$' --output-on-failure
```

[campaign_bodies.cpp](../tests/campaign_bodies.cpp) builds its own geometry
and requires no game installation, graphics device or PhysX SDK. It checks
compound mass and rotation, 64 area reloads, rollback of invalid collections,
translated mesh instances, convex solids, attached triggers, live filters,
sleep, forces, momentum transfer and kinematic pushes. Joint checks include
world attachment, a two-body chain, hinge and cone limits, a slider, a
distance constraint, a six-axis joint with radial travel and shortest-arc
rotation drives, pulley travel, break thresholds
and endpoint deletion. These tests exercise the portable solver API.
Validating a particular character's joint frames, animation handoff and
ragdoll motion also requires the campaign and its authored assets.

## Body lifetime and contact reports

- `addArea` copies static actor descriptors and rebases their triangle mesh
  references. It returns one body ID per actor in collection order. Runtime
  shapes use `addMesh` for triangle surfaces or `addHull` for a solid convex
  envelope. Explicit registrations stay valid for the scene geometry cache.
  Area mesh storage is released when the last referencing shape goes away.
  Dynamic bodies require solid geometry. Triangle surfaces support fixed and
  kinematic bodies.
- Each actor has one body. Children use local poses in actor space. A
  capsule's cylinder follows local Y. Basic mass and inertia use the original
  shapes and density. An explicit mass scales inertia proportionally.
  `setTriggers` replaces only the appended massless sensors.
- `setPose` teleports a body. `setKinematicTarget` moves it over the next
  simulated step so contacts see its velocity. A fixed-step submission that
  accumulates less than one step leaves the target queued. Free kinematic
  actors publish their pose from Box3D's movement events. A new body,
  manual teleport or body type change forces a direct read if no event
  arrives. Target corrections and dynamic bounce handling still take
  precedence over movement events.
- Shape groups select physical collision pairs using the 32-group table
  in [PhysicsSettings.h](../../source/include/Port/PhysicsSettings.h).
  `setPairCollision` can exclude a specific pair. Shape masks and actor
  groups also travel with query results and contact reports. The scene uses
  these for gameplay filtering and notifications.
- `events()` and `brokenJoints()` cover all steps of the last `submit`.
  Each contact reports one logical shape pair, even when the solver changes
  between its exterior and inset surfaces. Normals point from the lower body
  ID to the higher. An overlap with response disabled has zero impulse.
  Trigger reports always put the sensor first. Flag bits 1, 2 and 4 request
  enter, leave and stay respectively. Reports contain snapshots, so a leave
  or end report can describe a removed body. Box3D sensors support convex
  visitors, including boxes, capsules, spheres and solid hulls.
- Shape flag bit 5 requests feature indices, while bit 12 disables
  response. Both surfaces remain queryable. General trigger listeners
  receive same-object overlaps. The campaign trap and door listener
  requires a creature and a distinct placeable, so its scene omits
  same-owner trigger pairs before narrow-phase checks. Unassigned IDs,
  actors without shape user data, physical contacts and queries retain
  their usual behavior. Box3D rejects a subset of these pairs using
  negative group indices on triggers and fixed or kinematic solids with
  positive owner IDs. Response-disabled overlaps still follow the game
  filter. See the [campaign checks](../benchmarks/campaign/KINEMATICS.md).
- Body and joint IDs remain unique for the world's lifetime. Removing either
  endpoint releases its constraints. Recycled body and area mesh slots
  carry a new generation so stale handles fail lookup. The creating game actor owns the
  [joint wrapper](../engine/box/api/Physics/Joint.h). It checks the solver ID
  and resolves current scene owners before returning actor pointers.

## Joint translation

[constraints.cpp](../engine/box/constraints.cpp) constructs orthonormal frames
from the authored anchor, axis and normal. An unnamed endpoint anchors to
the world. A missing named actor cannot silently anchor a limb to the world.
[joints.cpp](joints.cpp) applies the following constraints.

| Game prototype | Solver behavior |
| --- | --- |
| Fixed | Box3D weld |
| Revolute | Hinge with optional angle stops, spring, motor and free spin |
| Prismatic | Slider along the principal axis |
| Distance | Range or fixed length, with optional spring |
| Spherical | Coincident anchors, twist limits, swing cone and optional springs |
| Point in plane | Lock displacement along the plane normal |
| Point on line | Lock both transverse translations |
| Cylindrical | Lock transverse translations and both swing axes |
| D6 | Six free, locked or limited axes with position and velocity drives, optional gear ratio |
| Pulley | Two world guides sharing a weighted rope length, with optional tension motor |

Box3D handles welds, native joint limits and linear motion locks. Additional
limits and drives use projected impulses at the two anchors before each
Box3D step. Their effective mass includes rotational inertia and the offset
to each center of mass. The D6 principal axis is frame Z. Its two transverse
axes are frame X and Y. Coupled travel and swing stops use a tangent plane
at the predicted radial or elliptical boundary. Spherical interpolation
drives apply the shortest relative quaternion error about the frame axes.
One impulse pass can leave residual error under strong forces or at long
time steps. Spring-to-frequency conversion for native joints assumes unit
effective mass. The adapter does not replicate the original projection modes.

Dense input hulls may need fewer vertices to fit Box3D's edge budget.
Contact skins on irregular hulls use uniform scaling about the centroid.
The exterior remains available to queries. The discrete time step can miss
fast crossings of thin surfaces and small trigger volumes.
