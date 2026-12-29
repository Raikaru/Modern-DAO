# Physics dependency map

The Linux campaign selects one provider at configure time. A build can
contain both sets of tests. Check the dependencies of the executable you
plan to ship and the dependencies of the entire build separately.
See the [replacement tracker](REPLACEMENT.md) for gameplay coverage.

## Linux target selection

| Goal | Settings in addition to the normal prerequisites | Physics dependencies |
| --- | --- | --- |
| Campaign on Box3D | `DAO_ENGINE=ON`, `DAO_CAMPAIGN_PHYSICS=BOX3D`, `DAO_BOX3D_ROOT` set, `DAO_PHYSX_ROOT` empty | `dao_game` → `dao_collision` → single-precision `box3d::box3d` |
| Campaign reference | `DAO_ENGINE=ON`, `DAO_CAMPAIGN_PHYSICS=PHYSX`, `DAO_PHYSX_ROOT` set | `dao_game` → `dao_nxu` → `dao_physx` |
| Compare selected static rays during a reference run | PHYSX campaign with `DAO_CAMPAIGN_BOX3D_AUDIT=ON` and both roots | Both libraries. PhysX drives gameplay and Box3D observes rays |
| Standalone collision tests, save or scene viewer | `DAO_BOX3D_ROOT`, optional `DAO_SCENE=ON` | Box3D. Use `BUILD_TESTING=ON` for tests |
| CPU-only development and replay | `DAO_PHYSICS_ONLY=ON`, `DAO_BOX3D_ROOT`, optional `DAO_PHYSICS_INPUTS` and `DAO_PHYSICS_CONTROL` | No Vulkan, SDL, GPU or PhysX needed for Box3D. Set both provider roots in a separate build to generate new controls |
| Renderer or resources alone | Leave the engine, scene and both physics roots off | Neither physics provider |

Box3D is the default for new builds with a Box3D checkout. A reference-only
configuration or the live ray observer selects PhysX by default. Explicit
provider settings and existing cache selections take precedence.
Use a fresh build directory to separate providers. Merely setting
`DAO_PHYSX_ROOT` makes [collision.cmake](../collision.cmake) evaluate
[physics.cmake](../physics.cmake), validate the Linux x86-64 kit, create
symlinks and write a private loader profile even when the campaign uses
Box3D. Leave the root empty for a machine without the kit. Keep the
non-physics dependencies in [ENGINE.md](../ENGINE.md), including the
TinyXML sources, EASTL and FMOD headers from `DAO_ENGINE_SDK`, graphics,
audio/video adapters, the installed game and the local vegetation cache.

[The launcher](../tools/play_linux.py) reads `engine/campaign-physics.txt`
beside `engine/dao_game`. Keep them together when copying a build. BOX3D
uses the game profile for the child process's home. PHYSX and older builds
without the marker require `physics/profile/.PhysX.conf`. The reference
loader uses that file to find plug-ins dynamically, so checking the ELF
dependency table alone misses part of its runtime.

## What changes in the campaign

[The engine build](../engine/CMakeLists.txt) defines `DAO_ENGINE_BOX3D`,
puts [box/api](../engine/box/api/Physics) first on the private include
path and compiles [box](../engine/box). The game keeps its physics
interfaces, object and world updates, model and PHY readers, animation,
trigger consumers and render nodes. The shared PCH, streams, world, joint
prototypes and object code guard their provider-specific parts.

| Legacy dependency | Box3D path and remaining scope |
| --- | --- |
| SDK loader, allocator, scene, materials, filtering, debug geometry and stepping | The campaign manager and scene own a portable world. Actor and shape identifiers connect state and callbacks to game objects. |
| NxCharacter, casts, overlap and controller callbacks | The campaign controller and scene query bindings use the portable query and controller code. Test movement, steps, slopes and filtering with the same capsule and scene data. |
| Rigid actors, particle actors, motors, joints, trigger and contact reports | Body and joint solvers feed game callbacks. Keep actor groups, shape masks, trigger phases and normal orientation distinct when comparing providers. |
| NxuStream2 static scenes | [StaticPhysicsStream.h](../../source/include/Physics/StaticPhysicsStream.h) validates the PC envelope, records and metadata. [area.cpp](area.cpp) reads binary NXU v103. [opf.cpp](../engine/box/opf.cpp) handles the observed PC static XML fallback (SDK 272, NXU 103, up to 16 MiB). A static save preserves the source bytes. Reload XML with the XML flag. Generating a new SDK collection still needs a separate exporter. |
| NxCooking and SDK mesh objects | [mesh.cpp](mesh.cpp) reads PC MESH v1 and CVXM v3 geometry and rebuilds collision data. Runtime geometry uses DMC1. Existing applications expecting SDK-cooked output need an explicit exporter. |
| Cloth cooking and simulation | [ClothGeometry.h](../../source/include/Physics/ClothGeometry.h) reads the unweighted CLTH v3 geometry prefix. [cloth.cpp](cloth.cpp) builds constraints and writes the interleaved render mesh. The campaign binds shape pins and wind. Pressurized, tearable and per-vertex weighted fabrics need additional support. See [cloth tests](../tests/portable_cloth.md). |

The PC data still contains names such as `NXUSTREAM` and `NXS`. These
identify serialized records. Comments describing folded functions, layout
notes and historical DLL inventories are also expected in this repository.
To verify the selected provider, inspect real compiler dependencies, linked
objects, dynamic libraries and a launched process with its runtime profile.

## Where the SDK remains useful

* **Linux reference.** `native/physics.cmake` uses the 2.8.3.3 x86-64 headers
  under `usr/include/PhysX/v2.8.3`, the supplied NxuStream2 sources,
  `libPhysXLoader`, `libNxCharacter`, `libNxCooking` and `libPhysXCore`.
  The CMake setup creates links in the build tree. It does not install a
  system package. `dao_streams` compiles the original NxStream adapters.
* **Reference game source.** Keep `source/src/ThirdParty_PhysX` and the
  original actor, controller, scene, manager, joint, particle, cloth,
  report, stream and `PhysicsNx*` implementations out of a Box3D build.
  Their original headers remain under `source/include/Physics`.
  `Port/SimulationProvider.h` selects `Providers/PhysXSimulation.h` by
  default for users of that interface. `LegacyCloth.h` uses the SDK to
  recook older geometry. The Windows `PHYToXMLBuilder.cpp` authoring tool
  reads SDK mesh descriptors and uses MSXML. Porting it requires a geometry
  exporter and an XML writer. Both Linux campaign configurations exclude it.
* **Measurements.** The original `dao_areas`, `dao_meshes`,
  `dao_game_meshes` and `dao_cloth` probes require the reference. With both
  roots, `dao_dynamics`, `dao_physics_bench` and the motion-control extension
  compare providers in one process. Keep these in a separate build to avoid
  distributing the runtime. The campaign scenario and frame timing layer
  are independent of the static-ray observer.
* **Offline fixtures.** `probes/game_data.py` reads a local game installation.
  `DAO_PHYSICS_INPUTS` points to its output. The portable mesh, cloth and
  collision checks can read local binary inputs and previously captured
  controls without an SDK. `DAO_PHYSICS_CONTROL` selects existing area
  CSVs. The cloth attachment test can read MMH and PHY archives directly
  with `DAO_GAME_ROOT`. Capturing new SDK controls still requires the
  corresponding reference runtime.

## Windows builds and deployment

The Linux switch does not change the Windows build or deployment contract.
Moving these workflows to Box3D would require all of the following changes.

1. Update `build.py`, `build64.py` and the scripts under `scripts/` to
   select the provider's source list and private include order. Replace
   the Nx headers, `NX64` selection, patched NxuStream2 sources and import
   libraries in the build and link plans. The x86 reference targets 2.8.1.
   The x64 build also supports a separately staged 2.8.4 SDK through
   `scripts/physx284.py`. The older `source/tools` PCH, link and
   `third_party/build_nxustream.py` workflows have their own SDK paths.
2. Update `stage64.py`, the dependency manifest and the checks used by
   `package64.py` together. Current x64 staging reads the 2.8.4 win64
   runtime locally, including the loader, core, cooking, character, device
   and CUDA runtime DLLs. The package stages those dependencies separately
   from its compiled payload. Preserve unrelated media and tree workers.
3. Keep the ABI and DLL baselines for the original targets. Introduce
   separate expected imports, layouts and runtime inventories for a new
   target in `scripts/verify.py`, `tests/run_checks.py`, `tests/check_linked.py`
   and the middleware, phase 5 and runtime audits. The files in `evidence/`
   describe earlier builds.
4. Keep `providers.py` and the SDK-based area, mesh, cloth, motion and
   worker probes as controls or supply new portable measurement programs.
   The full Windows tests load the selected SDK and game stream objects.
   The separate tree-only path skips the physics probes.

## ARM and NEON

The [portable library](.) uses C++17 and ordinary vectors. The tested
Box3D revision `804557eb957ae77454c33f09b34a23bd4ffb0708` builds C17.
Its `src/core.h` selects `B3_SIMD_NEON` on AArch64 and scalar code on
ARMv7. `BOX3D_DISABLE_SIMD=ON` selects the scalar baseline on either.
Clang 19 preprocessing confirmed all three selections. This checks the
compiler dispatch only. [Linux ARMv7 tests](ARM.md) exercised the library
under QEMU, and the [Vita benchmark](../vita/README.md) runs a separate
subset. Neither builds the full campaign on ARM.

For a little-endian AArch64 port, first run the standalone collision,
query, body, mesh and cloth suites with SIMD both enabled and disabled.
Keep 32-bit floats, the current FP contraction setting and single-precision
Box3D. Validate unaligned PC records, index widths, masks, contacts, motion
and support drift against the same fixtures. Some readers copy little-endian
words and floats directly, so a big-endian host needs byte conversion.

The full Linux game still assumes x86-64. Its CMake target defines
`_M_X64` and `_WIN64`, and the shared math types, pose code and compatibility
headers use SSE, `__m128`, `xmmintrin.h` and `immintrin.h`. Separate pointer
width from CPU feature selection, port those operations with matching
alignment, lane order and rounding, and validate the platform adapters,
graphics and multimedia dependencies on ARM. Then replay game scenarios
on the target. Changing the Box3D SIMD option alone cannot port the game.
