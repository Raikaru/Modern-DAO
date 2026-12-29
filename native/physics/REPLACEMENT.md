# Campaign physics replacement

**Box3D drives gameplay in the x86-64 Linux campaign.** A standalone
`dao_game` build needs no PhysX headers, libraries, loader profile or
offline PhysX conversion. The [other game dependencies](../ENGINE.md#local-prerequisites)
still apply. Playing requires a local PC installation. The Windows game
and the optional Linux reference retain PhysX. [DAO Trail](../vita/area/README.md) uses the
portable physics library for area exploration on Vita. The full campaign
still runs on desktop.

[Build and play](../ENGINE.md#build-and-launch) ·
[CPU tests and comparisons](../PHYSICS.md) ·
[Campaign results](../../evidence/phase6/box3d-campaign.md) ·
[T4 performance](../../evidence/phase6/denerim-t4-trace.md) ·
[Dependency map](DEPENDENCIES.md) · [Vita progress](../vita/PROGRESS.md)

## Choose and verify the provider

Use a fresh build directory for each provider. In the
[Linux game instructions](../ENGINE.md), set `DAO_BOX3D_ROOT` to the
[single-precision checkout](../PHYSICS.md#build-without-physx), select
`-DDAO_CAMPAIGN_PHYSICS=BOX3D` and leave `DAO_PHYSX_ROOT` empty. New
builds with a Box3D checkout default to this provider unless the live
reference observer is requested. Existing CMake caches keep their
selection. Keep `engine/campaign-physics.txt` beside `engine/dao_game`
for the launcher.

For a headless check of a configured Box3D Ninja game build, run from
the repository root with `BUILD` set to its absolute path.

```sh
cmake -S native -B "$BUILD" -DBUILD_TESTING=ON -DDAO_PHYSICS_BINDING_TEST=ON
cmake --build "$BUILD" --target dao_game dao_portable_opf
ctest --test-dir "$BUILD" -R '^(campaign_physics_(binding|dependencies)|portable_opf(_assets)?)$' --output-on-failure
python3 -B native/tools/physics_audit.py --build "$BUILD" --standalone
```

The [binding check](../tests/campaign_binding.cpp) runs synthetic scenes
through the game interfaces. Setting `DAO_GAME_ROOT` also enables the
OPF asset check. The [audit](../tools/physics_audit.py)
checks the selected headers, build commands, linked libraries and imported
symbols. `--standalone` also checks for an empty SDK path and no reference
loader profile. An SDK name in a serialized PC record alone says nothing
about the linked provider.

## Coverage and remaining work

The [campaign bindings](../engine/box) translate the game's existing
physics interfaces into [dao_collision](../collision.cmake). Each scene
has one shared world for static geometry, live actors, controllers and
queries. Game code still controls placement, animation, event consumers,
area changes and save slots.

| Path | Implemented and exercised | Remaining limits |
| --- | --- | --- |
| Area and model loading | [Binary NXU v103](area.cpp), the observed [static OPF XML subset](../engine/box/opf.cpp), PC MESH v1 and CVXM v3. `portable_mesh` and `portable_opf` cover the readers. | Static saves preserve the loaded collection. Runtime mesh cooking writes DMC1. Exporting edited SDK collections or arbitrary cooked formats needs separate tooling. |
| [Queries and characters](CONTROLLERS.md) | Layer and group filtering, object metadata, finite rays, sweeps, overlaps, capsule and box controllers, steps, slopes, ceilings and hit callbacks. `campaign_queries` and the binding check exercise moving obstacles and other characters. | Two fresh capsule ray distances exceed tolerance. Starting inside steep obstructions can produce large movement differences. Static replay omits other live actors. |
| [Bodies and events](BODIES.md) | Compound actors, kinematic targets, impulses, materials, sleeping, contacts and trigger phases. `campaign_bodies` and game bindings cover ownership, changing filters and release. | Discrete steps can miss thin obstacles or small triggers. Dynamic bodies need solid shapes. Dense hulls can exceed the edge budget. |
| [Joints and ragdolls](BODIES.md#joint-translation) | Joint limits, drives, breakage and endpoint deletion. The game test switches a two-body D6 ragdoll between animation and simulation. | Some constraints use a projected impulse pass. Projection modes and long, heavily loaded chains can differ. Authored skeletons still need per-character checks. |
| [Cloth](../tests/portable_cloth.md) | Unweighted PC CLTH v3, pins, wind, gravity, sleep, detachment and render-buffer output. The asset replay checks authored supports. | Weighted, pressurized and tearable cloth remain outside the supported subset. Free-vertex displacement can differ from the reference. |
| Campaign progression | [Five of six play checks](../../evidence/phase6/box3d-campaign.md#playing-and-saving) passed. Both providers recovered from the travel prompt that dimmed the party display in the sixth. Three stationary quicksaves across both providers matched on all [checked fields](../ENGINE.md#check-a-save-round-trip). | The replay declined travel. Keep independent saves while testing combat, area changes and later quests. |

## Portability

* The [CPU build](../PHYSICS.md#build-without-physx) uses C17 and C++17.
  PC data readers assume little-endian words and 32-bit floats. The
  [ARMv7 Linux checks](ARM.md) run through QEMU. Use them for correctness
  comparisons and measure performance separately on the target.
* [DAO Physics](../vita/README.md) runs generated workloads.
  [DAO Trail](../vita/area/README.md) adds locally converted PC areas.
  Its [optional ARMv7 dispatch](../vita/area/simd) selects scalar or NEON
  contact kernels. Upstream Box3D at the tested revision selects scalar
  kernels on ARMv7 even with NEON compiler flags.
* Porting the campaign itself requires replacing the x86-64 ABI and SSE
  assumptions and adapting the platform, renderer and media layers. See
  [remaining platform dependencies](DEPENDENCIES.md#arm-and-neon) and
  [Windows build and deployment changes](DEPENDENCIES.md#windows-builds-and-deployment).
