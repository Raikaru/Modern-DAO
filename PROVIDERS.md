# Running the PhysX and SpeedTree tests

Phase 5 adds a second wind pass to the tree tests. It runs the game provider in a fresh process with the same six profiles as the direct API. The program compares all seven matrix slots, both twenty-value leaf angle arrays and the final strength in each frame. The extra diagnostic files belong to the local test output only. Build both sets of tools from this revision before running the comparisons.

This report describes the interim physics and vegetation tests. For the current build, see [the complete AMD64 link and runtime checks](LINKED.md).

| Link configuration | Unresolved symbols | Evidence |
| --- | ---: | --- |
| Original x64 compile with the DirectX library | 197 | [Baseline](evidence/link-summary.json) |
| NVIDIA PhysX 2.8.4 x64, including its NxuStream2 | 187 | [Physics only](evidence/providers/physics-link.json) |
| Same build plus the x64 SpeedTree bridge | 126 | [Combined link](evidence/providers/link-summary.json) · [Remaining imports](evidence/providers/unresolved.csv) |
| Including the media and visibility adapters | 0 | [Verified game link](evidence/linked/audit.json) |

The intermediate linker report contained 67 FMOD, 44 Umbra and 15 Bink symbols. All 10 PhysX and 61 SpeedTree symbols were resolved. The new [media and visibility adapters](LINKED.md) resolve the other 126 and allow the game to run.

## Quick tree check

Use the Windows test kit on a 64-bit PC with Python 3.11 or newer, WoW64, the Microsoft VC++ 2005 SP1 x86 runtime and your local PC game installation. From the directory containing `tree_check.py`, run the following in a terminal. Replace the game path with the folder that contains `bin_ship` and `packages`.

    python tree_check.py --game "D:\Games\Dragon Age Origins" --out ..\dao-tree-check

The kit includes `tree-tools`. A source checkout requires [building the tools](#build-the-tools-from-source) and adding `--providers ..\providers` to the command. The script opens local uncompressed archives, copies the user's DLL to private test folders, runs both builds, and compares geometry, maps, camera, lighting, wind, LOD and forest reports. See `..\dao-tree-check\summary` for the results. Use a fresh output directory for each run. The tests leave the installation untouched.

The supported file is `bin_ship\speedtreert.dll` from the supplied 4.1 PC build, SHA-256 `c3a26d2f68ff00424877b68e624aa03b57f06ca1d7f096a5021b9e6aa8d83018`. The tests reject another binary before loading it because the Win32 class storage and entry points depend on this ABI. The local tool executables are unsigned. Rebuild from source if preferred.

## Build the tools from source

Use the appropriate VS 2022 Native Tools command prompts on Windows. Install Desktop development with C++ and Windows SDK 10.0.22621.0. Keep all sources, tools and outputs on one drive, with short ASCII paths. Use dedicated output folders outside the checkout, game and SDK directories. These commands assume the current directory is this source kit and `..\game` is the installed game.

In an **x86** prompt, build the helper and direct controls. The import library is generated from the [61 Win32 import names](evidence/amd64-api.csv).

    python providers.py build --arch x86 --out ..\providers

In an **x64** prompt, build the bridge library and probes.

    python providers.py build --arch x64 --out ..\providers
    python tree_check.py --game ..\game --providers ..\providers --out ..\trees

`SpeedTreeBridge.lib` implements the project's x64 tree calls. At runtime, keep `dao-speedtree-x86.exe` and the supported `speedtreert.dll` beside the x64 application. The DLL loads only into the worker. Nothing is installed system-wide. Tests copy these files into their output folders automatically.

## Build and exercise both physics targets

Supply the private [original SDK layout](BUILD-X86.md#sdk-layout) as `..\sdk`. The Win32 control uses the game's `NxCharacter.dll` and `NxCooking.dll` plus a local NVIDIA legacy system runtime with its v2.8.1 engine. It uses an application-local `PhysXLoader.dll` if available, otherwise the installed x86 loader. Both configurations passed. The x64 path uses the 2.8.4 SDK. Point `--physx284` at the directory containing `SDKs`, `Tools\NxuStream2` and `Bin\win64`. The optional 2.8.4 Win32 control also requires `Bin\win32` and `SDKs\lib\win32`.

From an **x86** prompt, build the game as in [BUILD-X86.md](BUILD-X86.md), or reuse a verified build with its objects and build plan still in place. Use the second supplied executable for the Win32 build. The x64 build has no executable input.

    python -m pip install -r requirements.txt
    python build.py --sdk ..\sdk --reference ..\game\bin_ship\DAOrigins.exe --build ..\engine32 --jobs 4
    python providers.py prepare --game ..\game --out ..\inputs
    python providers.py test --arch x86 --providers ..\providers --game ..\game --fixtures ..\inputs --out ..\run32 --engine ..\engine32 --sdk ..\sdk --physx284 ..\v2.8.4_win

From an **x64** prompt, compile the engine, run the headless tests and compare them. The engine build supplies the three game memory stream objects, their PCH object, the staged SDK headers and NxuStream2 library. The tests are independent of the final game link.

    python build64.py --sdk ..\sdk --build ..\engine64 --jobs 4 --compact-pch --physx284 ..\v2.8.4_win --speedtree-bridge ..\providers\x64\SpeedTreeBridge.lib
    python providers.py test --arch x64 --providers ..\providers --game ..\game --fixtures ..\inputs --out ..\run64 --engine ..\engine64 --physx284 ..\v2.8.4_win --reference ..\run32
    python probes\compare.py --fixtures ..\inputs --x86 ..\run32 --x64 ..\run64 --out ..\measurements

For optional CPU measurements, add `--workers --two-cpus` to **both** `providers.py test` commands. Each new run needs a fresh output folder. Run them sequentially and allow several minutes on a lightly loaded system. The second pass restricts only the benchmark process to two available logical processors. The [timing report](PHYSX-CPU.md) explains the comparisons.

To reproduce the diagnostic link, supply the AMD64 import library from the November 2007 DirectX SDK. This historical command deliberately omits the media and visibility libraries and should report 126 missing symbols.

    python build64.py --sdk ..\sdk --build ..\engine64 --part link --d3dx9 ..\amd64\d3dx9.lib --physx284 ..\v2.8.4_win --speedtree-bridge ..\providers\x64\SpeedTreeBridge.lib

Use fresh build folders after switching SDKs or enabling the bridge. The build retains a source fingerprint, PhysX version, SDK digest and tree grouping mode. `--compact-pch` keeps the PCH objects while discarding temporary precompiled headers after each group. On Linux with Wine, give each build or full test command `--compiler` and the appropriate MSVC compiler folder. Set Windows-style `INCLUDE` and `LIB` for that architecture. The runner uses Wine's standard Z drive for POSIX paths.

Keep SDKs, game files, extracted inputs and raw test directories private. The comparison command exports aggregate reports without game assets, ray coordinates or DLLs.


## Provider choices

**PhysX** uses NVIDIA 2.8.4.6 for PC, including the x64 loader, core, cooking and character libraries. The SDK installer used for this private test was [the archived NVIDIA MSI](https://github.com/q4a/physx-sdk2.8.4-win/blob/ccd730fd80c75ae43710ec13192a7111c6c2f347/_Installer/PhysX_2.8.4.6_for_PC_Core.msi) with SHA-256 `ab304015ede91bceef141e372bac0d12865e2ba171579c9412ff9f0fd6e93dbe`. Its embedded NVIDIA signature passed an offline check using a historical trust root and the claimed 2011-07-06 signing time. The legacy countersignature and current revocation status remain unverified. No trust settings were changed. Use an authorized SDK copy. [The build adapter](scripts/physx284.py) reads the installation and stages headers and NxuStream2 sources in the private build tree. See [tested runtime versions and checksums](evidence/providers/runtimes.json).

**SpeedTree** uses an AMD64 C++ adapter and a small Win32 worker. The [4.1 source lead](https://github.com/RetiredSDK/speedtree/tree/a8072c435a6444f8657d25181727e55dd985642f) is the relevant generation. The [VS 2022 branch inspected](https://github.com/RetiredSDK/speedtree/tree/7a54accfdb0b968273ec90e4f959f12e35350909) has Win32 projects. No compatible native x64 4.1 SDK was verified. The IDV license question remains open. This kit incorporates no SDK source or prebuilt library from those repositories. The wrapper uses the project's existing reconstructed declarations. The [DAOLib tree notes](https://github.com/Whocares66-Dev/DAOLib/blob/49ba74991e82ce3ca90e27525f6e0055fdd44ebc/dev/TREES.md) helped check the generation parameters.

The worker runs the existing Win32 model, lighting, LOD, wind and collision calculations. The x64 side converts arrays into native views owned by the destination geometry or map bank. It captures the active allocator for each view and releases that view through the same allocator. The protocol passes object IDs and length-bounded data over private anonymous pipes. It has no network service. Camera and wind state are global to the worker. The bridge serializes requests and reuses results within a frame. Tree detail queries preserve instance order and use batches of up to 4,096. Pure billboards skip the query. This is specific to the 61 project symbols and the texture channels consumed by this game.

The worker is still a runtime dependency. The protocol is synchronous and does not recover a forest after a worker crash or guarantee a response time for a stuck DLL. Run it on trusted local game content. A later native implementation would need to pass the same model and forest comparisons, then be validated inside the renderer.

## What was tested

[Measurements](evidence/providers/measurements.json) · [Area results](evidence/providers/areas.csv) · [LOD timings](evidence/providers/lod.csv) · [CPU worker study](PHYSX-CPU.md) · [Build log](evidence/providers/build.log)

The comparison ran with VS 2022 MSVC 19.44.35230, Windows SDK 10.0.22621.0 and Wine 11.0. It covers the supplied subset of `packages/core` and `modules/single player`. The collector reads uncompressed ERF V2.0 resources and PC GFF V4.0 fields, including loose `.arl` files under `packages/core/env`. It does not claim DLC, every level or every asset variant. No music or video is required for these tests.

* **Geometry.** The 1,195 triangle mesh records and 50 cloth records contained 852 and 20 distinct payloads respectively. The counts and vertex and index fingerprints matched across the two SDKs, covering 425,674 vertices and 735,677 triangles. A second pass with the engine's compiled memory stream objects reproduced both reports. No cooked convex record occurred in this sample. A synthetic convex body was cooked for the motion test.
* **Cloth.** [LegacyCloth.h](source/include/Physics/LegacyCloth.h) handles the observed little-endian, unflagged CLTH v3 geometry. It checks counts, finite coordinates and indices, then asks the current SDK to rebuild the solver data. In the 60-step, pinned-corner test, every cloth moved and remained finite, with zero anchor drift and zero difference between the SDK's positions and the game's output buffer. The full solver output is **not identical** to 2.8.1. Mean absolute change in peak displacement was 0.02776 game units and the maximum was 0.24962. Recooking on 2.8.1 did not change the measured peaks. Changing only the x86 SDK altered the peaks by up to 0.25318. Changing architecture on 2.8.4 altered them by up to 0.00535. These controls point mainly to the solver version. This test does not reproduce character attachment, clothing animation or custom material coefficients.
* **Static areas.** Twelve scenes used 2.7.2 records and one used 2.8.1. Loading an old collection directly could give a successful call with an empty scene. [StaticPhysicsStream.h](source/include/Physics/StaticPhysicsStream.h) handles only the verified static subset of NXU v103, including nested lengths and the fixed 16-byte actor and 12-byte shape metadata records. Both tests use that converter, so agreement is a cross-SDK check after translation. Both instantiated 8,397 actors, 12,616 shapes and 638 meshes with all tested metadata bindings. The SDK issued legacy static-compound performance warnings. There were no NXU warnings or failed instances. SDK serialization was checked by rereading its output. Each scene took a simulation step and 1,024 downward rays. At identical origins all 13,312 hit decisions and shape types matched. There were 7,644 hits. Distances differed for 1,280 rays, by up to 0.000988 game units.
* **Trees and wind.** All 47 SPTs matched the direct x86 fingerprints for the exposed geometry, parameters and maps. Six wind presets ran for 120 frames each with six wind matrices, eight leaf angles and four camera orientations. The native test allocator released all 3,153 view allocations. The original DLL returned 2,310 unused non-finite positions for one bramble model with no branch strips. These values were preserved and no referenced position failed the finite check. Actual GPU rendering remains untested.
* **Forest updates.** Across 24,396 synthetic LOD requests, grouped results matched scalar calls. A group of 1,024 measured 245.28 ms with individual calls and 0.54 ms grouped under Wine. The separate forest test extracts the game methods for visibility, active status, detail selection and drawing order. It supplies lightweight containers and synthetic positions for 611 instances across 59 groups, including empty groups. The direct x86, individual x64 and grouped x64 paths produced identical fingerprints over ten camera states and 4,399 active updates. These are headless checks.
* **Both providers together.** A 180-step test exercised a falling body, cooked floor and capsule character. Both targets settled at the same reported coordinates with 141 grounded steps. All 23 tree colliders were capsules and all were hit. Aggregate contact distance was 59.9118930 on x86 and 59.9118892 on x64.
* **Input checks.** The Win32 and AMD64 SDK tests accepted a synthetic cloth and rejected 119 invalid inputs. The independent metadata and NXU tests passed with both compilers and GCC with address and undefined behavior sanitizers. Run `g++ -std=c++17 -fsanitize=address,undefined -Isource/include tests/provider_formats.cpp -o formats` and then `./formats` on a Linux host.
* **x86 fallback.** The five changed game units and their affected PCH group were rebuilt, totaling 23 units and one PCH. The incremental [verified x86 relink](evidence/providers/x86-check.json) matched the earlier VS 2022 executable's code, data, resources and relocations byte for byte. Differences within `.rdata` were confined to debug metadata. This was a link and binary comparison. The game itself was not replayed for this change.

See the [subsequent gameplay checks](evidence/phase5/README.md#gameplay-and-save-compatibility) for movement, combat, dialogue, saving and reloading. Further work includes native Windows testing of outdoor vegetation, clothing, streaming and transitions between levels.
