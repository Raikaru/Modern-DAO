# Box3D on Linux

The game decompilation contains the integration code in [Physics](../source/src/Physics) and [CCCreature](../source/src/Game/CCCreature.cpp). The short [ThirdParty_PhysX unit](../source/src/ThirdParty_PhysX/PhysX_unit_01.cpp) handles global cleanup. The CPU solver, character library and cooking library come from the external PhysX SDK.

The optional Box3D implementation reads DAO's static area records in memory. It requires neither a preconverted SDK scene nor the PhysX libraries. The Windows game still uses its existing provider. Keep the original provider for gameplay comparisons and for features still under development.

## Build without PhysX

Use the [native build prerequisites](README.md), CMake 3.22 or later, Git and a C17 compiler. The external [Box3D](https://github.com/erincatto/box3d) dependency is MIT licensed. This test uses its single-precision API at the following revision.

    git clone https://github.com/erincatto/box3d.git ../box3d
    git -C ../box3d checkout --detach 804557eb957ae77454c33f09b34a23bd4ffb0708
    cmake -S native -B ../box-build -DCMAKE_BUILD_TYPE=Release \
      -DDAO_BOX3D_ROOT="$PWD/../box3d" -DDAO_WINDOW=OFF
    cmake --build ../box-build --parallel
    ctest --test-dir ../box-build -R '^collision$' -V

The standalone test builds small synthetic scenes. It checks filters, object metadata, a finite ray, all four shape types, triangle winding, an incline, a wall, a step, a low ceiling, a ledge, a disabled contact pair, a drop and the step accumulator. No retail data is needed.

## Compare with PhysX

Add the Box3D option above to the [Linux PhysX build](README.md) and supply DAO_PHYSICS_INPUTS. To use separately recorded Windows ray controls, also set DAO_PHYSICS_CONTROL to their directory. Without the Linux SDK, the Windows CSVs alone suffice for the area ray test. Keep controls, extracted inputs, saves and SDKs in private directories outside Git.

    cmake --build ../box-build --parallel
    ctest --test-dir ../box-build -V

Each area test generates a 32 by 32 grid of downward rays. The candidate uses the exact recorded origins. The output reports the number beyond 0.001 game units. The distance acceptance limit is 0.001 plus one part per million of ray length. Hit presence and shape type must agree on every ray.

With both SDKs enabled the original character library generates five independent moves for every hit. One stands still, four move 0.125 units in cardinal directions. Starts are 0.25 units above the sampled surfaces, including scenery, edges, slopes and places where the capsule already intersects geometry. Regression limits per area require at least 95% of endpoints within 0.01 units, at most 2.5% farther than 0.1 units and at least 99% ground-flag agreement. These thresholds detect regressions in the experiment. They do not establish gameplay equivalence.

For continuous walking, pass -DDAO_WALK_INPUTS=/path/to/private/routes. A file named areaNNNN.walk applies only to the corresponding areaNNNN.bin. Each line holds six whitespace-separated numbers in the order foot X, Y, Z, controller height, appearance radius and yaw in radians. The two controllers each carry their own position around eight 240-frame square routes per character, turning 90 degrees every 60 frames. The walk test expects complete ground agreement, maximum error at most 0.05 and 95% of frames within 0.01. It does not run AI, animation, dynamic actors or the game's ground-cache update.

## Live Linux campaign comparison

The [Denerim diagnostic](benchmarks/campaign/README.md#compare-box3d-with-live-campaign-queries) needs both SDKs. Enabling `DAO_CAMPAIGN_BOX3D_AUDIT` builds [an observer](engine/box3d_audit.cpp) into the game. It is inactive unless `DAO_BOX3D_AUDIT=1`. The standard build omits the observer and its Box3D dependency.

After PhysX loads a binary static collection, the observer decodes the same bytes into a separate Box3D world for that scene. The reference raycast considers only the static actors from that collection. Removing any of them invalidates the mirror. Unloading the scene releases it. All gameplay return values, event delivery, movement, save data and simulation remain under the original engine's control.

Seven ray and segment entry points provide the live geometry. Both engines get the same finite replay, capped at 2,048 game units. `truncated` counts those caps. Bounds-only queries are excluded. The first comparison considers every eligible static shape. The second applies the caller's inclusion, exclusion and group bits. These checks do not cover dynamic blockers, custom gameplay callbacks, all-hit ordering or character sweeps.

Vertical ground probes can graze a rotated box. The campaign query checks the box's exact world bounds first. For a static box with a face parallel to the ray, it can move the local start onto that face by at most 0.00001 world units. It keeps the original segment length, nearest-hit rule and layer filters. The scene viewer uses its regular raycast. This correction adds an overlap query for vertical rays. Its cost in a full replacement has yet to be measured.

Distance, shape type and metadata are compared when both sides hit. Metadata includes the object, room, sound material and mask. Distance tolerance is 0.001 plus 0.000001 times the reference hit distance. Mismatch categories can overlap. The [Denerim results](../evidence/phase6/denerim-t4.md) describe when this changes the hit itself.

## What the adapter does

- [PhysicsSettings.h](../source/include/Port/PhysicsSettings.h) shares scene gravity, fixed interval, material coefficients and the creature capsule calculation with the existing game code. The Z-up world accelerates at −9.8. Creature movement independently requests −9.81 units of vertical travel per update. The collision skin is 0.05 per shape. Controller clearance is 0.1 and the step offset is 0.5.
- [area.cpp](physics/area.cpp) consumes the validated NXU v103 subset from [StaticPhysicsStream.h](../source/include/Physics/StaticPhysicsStream.h). Names, row-major poses, indices, actor links and shape metadata are checked before building a world. The area buffers can then be released. Mesh storage lives until the world is destroyed.
- [controller.cpp](physics/controller.cpp) sweeps a capsule up, horizontally and down. It tests individual mesh triangles to keep other faces usable during initial overlap, retries without a step under low ceilings and constrains motion on slopes steeper than about 60 degrees. Ordinary contact groups, general rays and movement queries have distinct filters.
- [world.cpp](physics/world.cpp) implements the existing Simulation contract. The outer shape handles rays, mass and fast impacts. Inset contacts model the permitted penetration at rest. Thin shapes have a minimum thickness. Triangle contacts take both skins from the moving primitive. The measured SDK rebound threshold is 2 units per second. For isolated, nearly linear impacts against static scenery, the adapter applies gravity before restitution and uses the reflected velocity for the impact step. Other cases use the Box3D response. The discrete configuration may miss fast objects crossing thin obstacles.

## Measured results on the supplied installation

| Check | Result |
| --- | --- |
| Direct static load | 13 areas, 8,397 actors, 12,616 shapes, 638 meshes |
| Primitives | 7,524 boxes, 4,075 capsules, 379 spheres |
| Downward rays | 13,312 rays, 7,644 hits. All hit flags and types agree with x86 and x64 Windows and x64 Linux PhysX |
| Largest distance error | 0.000954 against Windows x86, 0.000996 against Windows x64, 0.001038 against Linux x64. One Linux case exceeds 0.001 |
| Independent moves | 36,551 of 38,220 within 0.001, 37,674 within 0.01. 312 more than 0.1 apart, 29 more than 1 apart |
| Independent contact flags | 38,201 ground, 37,943 side and 38,192 retry results agree. 29 of the 50 reference ceiling retries reproduced |
| Continuous walks from two Forest Clearing save positions | 16 routes, 3,840 frames, 3,705 frames within 0.01. All ground flags agree, two side flags differ. Maximum error 0.03178 and largest endpoint error 0.02631 |
| Rigid drops | 18 heights, two shapes, two time modes, 360 frames each. First rebound frame agreed in all 72 trials. Peak error at most 0.000247, final height error at most 0.00785 |
| Later bounce trajectories | Worst sampled height difference 0.29688 units |

Use these measurements to decide where to investigate next. The largest independent movement mismatch exceeds ten units near obstructed terrain. Movement sweeps, falling bodies and area loading cover only part of DAO's physics. Ragdolls, joint limits, cloth, arbitrary cooked meshes, trigger delivery, contact reports, complete game scene ownership and save-state integration still need work. The implementation is an experimental backend. It cannot yet replace PhysX throughout the game.
