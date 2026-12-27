# What it takes to run Dragon Age Origins on Windows x64

> **Baseline inventory.** See [the current provider results](PROVIDERS.md) for the subsequent PhysX and SpeedTree work. That build resolves 71 of the 197 symbols below. The remaining groups are FMOD, Umbra and Bink.

**All 764 game files compile. The game cannot link yet.** Two runs of the Microsoft x64 linker produced identical results. Each reported 197 distinct unresolved functions in five middleware families and no other link errors. The local installation has eight corresponding x86 DLLs. A 64-bit process needs a compatible native implementation for each interface it uses.

The best first investment is to establish whether **PhysX 2.8.1 and SpeedTree** have viable licensed x64 SDKs for this data. Run a test of **FMOD Ex plus Event** against a real project and bank alongside that work. Those three choices determine how much legacy data needs conversion. Keep Direct3D 9 and DirectInput 8 during this step.

## Findings from the actual link

| Middleware | x86 providers and imported functions | Missing x64 functions | First practical test |
| --- | --- | ---: | --- |
| FMOD Ex and Event | `fmodex.dll` 35, `fmod_event.dll` 32 | 67 | Load a legacy project and its banks, start and stop a 3D event, change a parameter and test localized dialogue. |
| SpeedTree RT | `speedtreert.dll` 61 | 61 | Load a native tree, inspect vertex and index data, and compare branches, leaves, wind and LOD transitions. |
| Umbra | `umbra.dll` 44 | 44 | Compare the visible objects at a doorway and across an exterior sight line against the x86 build. |
| Bink | `binkw32.dll` 15 | 15 | Play and seek a local movie, test skip and return to gameplay, and check video timing and sound selection. |
| PhysX 2.x | `PhysXLoader.dll` 3, `NxCooking.dll` 5, `NxCharacter.dll` 2 | 10 | Create an SDK and scene, cook a triangle mesh, create a character controller, step the scene and test collision. |
| **Total** | **8 DLLs** | **197** | |

The [link summary](evidence/link-summary.json), [Microsoft linker log](evidence/link64.log) and [symbol map](evidence/amd64-api.csv) are from the integrated source through PR 101. The build used VS 2022 MSVC 19.44.35230, C++17 and Windows SDK 10.0.22621.0. It checked the machine type of all 764 game objects, 25 precompiled-header objects and 84 object members in five static libraries. The diagnostic link used Windows SDK libraries and the x64 November 2007 D3DX9 library. No unresolved imports were forced through the linker.

The [x86 import audit](evidence/imports.csv) found identical middleware and graphics imports in the supplied second executable and the integrated VS 2022 x86 build. Some Windows imports differ. Each unresolved x64 symbol has one corresponding original import after comparing function names and C++ scopes. This comparison identifies the likely provider. Calling conventions, class sizes, virtual function tables, allocation rules and file compatibility still need testing. The counts omit indirect calls through returned objects and libraries loaded at runtime.

## Where a replacement is likely to be needed

### 1. PhysX needs the engine behind the loader

The project builds NxuStream2 from source. That supplies serialization helpers. It still calls into the SDK and uses virtual methods on SDK objects throughout the simulation. The local loader is 2.8.4.10 and the core is 2.8.1.57. The installed x86 core also imports `cudart32_65.dll`. Check the entire runtime chain of any candidate. The only AMD64 component found in the [local runtime inventory](evidence/runtime.json) was `PhysXDevice64.dll`, a helper. It provides none of the three required SDK roles.

Start with the original 2.8.1-compatible API, including the core, character controllers and cooking. A newer PhysX major version requires a port. Without a compatible SDK, isolate simulation behind an interface, convert or recook legacy triangle, convex and cloth data, and compare contact events, movement, doors, ragdolls and saved state. A CPU implementation is an option. Test `src/Physics/PhysicsManager.cpp` and `src/Physics/PhysicsScene.cpp` first.

### 2. SpeedTree needs a compatible model reader

Twelve of the imports belong to `CSpeedWind`. The game derives `SpeedTreeModel` directly from `CSpeedTreeRT`. The reconstructed base class has no verified instance storage beyond its virtual table, and the current wind declaration is a single 32-bit field. Compare both against the actual x64 SDK before calling its constructors. A matching export name cannot establish safe storage.

Use a compatible SDK if available. The fallback is an importer or a local conversion step for the original `.spt` data, plus runtime rendering of branches, fronds, leaves, billboards, LODs, materials and wind. Verify collision shapes as well. Start in `src/Rendering/SpeedTreeForest.cpp` and `include/GraphicsStructures/SpeedTreeModel.h`. The loose-file inventory does not inspect packed resources.

### 3. FMOD needs the event model as well as playback

The local Ex and Event DLLs report version 0.4.24.24. The build headers identify 4.24.16. The Event DLL itself imports 123 functions from Ex. Check a version-compatible x64 pair together, including their memory and file callbacks. Current FMOD Studio uses another event and bank model.

The test installation has **689 loose FEV files and 689 FSB files**. Only 662 share a directory and filename stem. This is an inventory, and project references determine the real associations. A replacement needs event lookup, parameters, categories, looping, streaming, localization, mixing and spatial playback. A sample decoder alone does not implement this contract. Begin with `src/Audio/CContent_FMOD.cpp`.

### 4. Umbra is the first candidate for a source replacement

The DLL reports 1.2.1.0. The existing multi-GPU code skips selected occlusion operations but still depends on the scene, object and commander interfaces. Start with conservative visibility using scene traversal, camera frustum and portal rules. Keep uncertain objects visible. Measure any extra submissions on the same scenes before optimizing occlusion. Test doorway transitions, camera changes, dynamic objects and transparent geometry. Start in `src/World/EclipseUmbraScene.cpp` and `src/World/EclipseUmbraCommander.cpp`.

### 5. Bink can be isolated at the movie player

The supplied DLL reports 1.8.21.0. The game reads internal audio fields at fixed offsets `0xD0` and `0x250` in `include/BINK.h`. Replace that assumption with an adapter using supported APIs. A compatible licensed x64 Bink SDK or an alternative decoder such as FFmpeg's Bink decoder could sit behind this adapter. Test plane pitch, frame ownership, seeking, subtitle timing, track selection, volume and skipping on the installed clips. Seven loose BIK files were present in this test set. The x86 player delay-imports `mss32.dll` through Bink. The game executable has no direct Miles import. Start in `src/Video/MoviePlayerInternal.cpp`.

## Components that can stay for the first build

* **Direct3D 9, DirectInput 8 and D3DX9_36.** The genuine AMD64 helper DLL exposes all 11 required names. The [graphics test](evidence/verification.txt) created input and graphics devices, validated a D3DX view matrix, cleared and read back all 4,096 pixels of a surface and presented it under Wine. This is a small device test. Real hardware, shaders and the game renderer still need coverage.
* **Source dependencies.** Expat, IJG JPEG, NxuStream2, TinyXML and zlib compiled as AMD64 archives. Scaleform, FaceFX and DirtySDK source also compiled in the game. Their runtime behavior still needs validation. No additional link provider surfaced for them.
* **Optional integrations.** NVAPI now selects `nvapi64.dll` for x64. The Logitech LCD loader and hardware-specific paths need testing when the devices are present. Gate them on availability.
* **Utilities.** The configuration and updater executables, GDF resources, updater engine, SharpZipLib and UnRAR are outside the measured game link. The legacy MSVC 7.1 DLLs are also absent from the direct game imports. Leave those files intact for other programs. Check the dependencies of whichever native libraries are eventually chosen.

## Remaining engineering checks

The [measured layouts](evidence/layouts.csv) describe the declarations compiled here. They do not certify a vendor ABI. For example, `NxSceneDesc` grew from 164 to 224 bytes, SpeedTree `SGeometry` from 408 to 600, `BINKFRAMEBUFFERS` from 120 to 216 and `FMOD_CREATESOUNDEXINFO` from 108 to 176. Compare packing, offsets, enum widths, callback types and allocation ownership with SDK headers before enabling a provider.

The game and precompiled-header build emitted [53 warnings](evidence/warnings.csv), including a C4700 uninitialized-local warning in `Core/RandomGenerator.cpp` and three wide-to-narrow character conversions. Address them before a production build. Verify pointer-sized fields, 32-bit file offsets, assembly substitutions, threading and object lifetimes under load. The x64 link still needs runtime validation and Windows resources once providers are available.

The [standalone tests](evidence/save-tests.json) exercised the production property methods in isolation. Both architectures reconstructed all 106 simple, attribute and depletable stat records for the player and one companion in each of four related saves. This covers 652 payload bytes per save. The complete x64 engine has yet to load a campaign. The [gameplay log summary](evidence/playtests.json) refers exclusively to x86.

For each candidate, use the export check described in the Phase 4 source README, compile against its matching headers, then repeat the link with the corresponding import library and run its feature test. A first playable x64 milestone should reach the menu, load a copied save, walk, interact, enter combat, transfer areas, save and load back on x86. Compare behavior on Windows as well as Wine.
