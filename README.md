# Modern DAO

## Game source

`source/src` and `source/include` are not stored here. They are built from the [upstream decompilation](https://github.com/Whocares66-Dev/DAODecomp), a submodule at `external/DAODecomp`, plus the port's changes in `patches/` (one patch per changed file). Before building:

```
git submodule update --init
python scripts/prepare_source.py
```

Edit the files in `source/` as usual, then run `python scripts/prepare_source.py save` and commit `patches/`. To move to a newer upstream, check out the wanted commit in `external/DAODecomp` and run the script again. It lists any patches that no longer apply.

## PlayStation Vita

* **[DAO Trail progress](native/vita/PROGRESS.md)** covers native GXM rendering, animated exploration and Box3D collision in three areas. [Physical results](evidence/vita/trail-101.md) include frame pacing and memory. This is an area explorer. The full campaign still requires a desktop.
* The [VitaSDK build](native/vita/area/README.md), [PC converter](native/vita/convert/README.md) and [Windows companion](native/vita/bridge/README.md) use separately supplied game data. The installed build can repeat its tests during a linked session. Updating the native app and reconnecting still require the owner.

## Linux x86-64

* **[Play the offline game](native/ENGINE.md)** with a private installation, build dependencies and a separate save profile. The Linux campaign defaults to Box3D with direct Vulkan and SDL2. No PhysX SDK or runtime is required. PhysX remains selectable for comparison. Audio and online services are disabled.
* **[Track physics replacement](native/physics/REPLACEMENT.md)** across the campaign, CPU tests, [ARMv7 builds](native/physics/ARM.md) and [Vita hardware benchmark](native/vita/README.md). See the [Vulkan playtests](evidence/phase6/campaign-vulkan.md) and [earlier Windows comparisons](evidence/phase6/linux-game.md) for previous configurations.
* **[Compare Box3D and PhysX in Denerim](evidence/phase6/denerim-t4-trace.md)** using the Linux campaign on a T4. Includes controller checks, frame-time spikes, physics CPU costs and memory use.
* **[Check the 300 FPS target](evidence/phase6/vulkan-throughput.md)** on a Colab T4. The [campaign benchmark](native/benchmarks/campaign) measures frame times in actual gameplay, including movement and inventory. The tests compare earlier and optimized builds, direct Vulkan and DXVK Native, and the effect of Clang profile feedback. See also the [earlier resolution tests](evidence/phase6/campaign-t4.md).
* **[Explore a saved area](native/SCENE.md)** with the direct Vulkan renderer and Box3D. This independent viewer draws static environments and moves a party member's collision capsule. See [renderer tests](native/README.md), [GPU measurements](native/benchmarks/RENDER.md) and [physics comparisons](native/PHYSICS.md).

## Windows x64 game

This repository tracks the playable port. The [matching fork](https://github.com/Raikaru/DAODecomp) tracks the original executable. [The integration notes](BUILD-X86.md#integrated-snapshot) and [the PR snapshot](PR-snapshot.json) record the starting point for the port.

For port changes, start a short-lived branch from `main` and describe the affected subsystem and the checks you ran in the pull request. Keep local game files, SDKs, compiled packages, saves and credentials outside this repository. The [portable tests](tests/phase5/README.md) work without a game installation.

[Phase 5](PHASE5.md) moves host services and game-facing middleware calls behind interfaces. Start with the [Windows setup guide](PLAY64.md) to playtest, the [full build instructions](LINKED.md) to compile the engine, or the [component tests](tests/phase5/README.md) to work without SDKs. The original [Win32 integration](BUILD-X86.md) remains available. This private kit targets AMD64 with MSVC 19.44.35230, Windows SDK 10.0.22621.0 and C++17. The legacy target still uses C++14. The source license is in [source/LICENSE](source/LICENSE).

**The AMD64 game links and reaches gameplay.** [Build and verify the port](LINKED.md) or [set up the prebuilt package](PLAY64.md). MSVC resolves all 197 previously missing middleware symbols. This is an experimental base-campaign build tested under Wine. Keep backups and use copies of saves.

The game and renderer run as x64, using native PhysX 2.8.4.6. Three Win32 helpers run the original SpeedTree, FMOD, Bink and Umbra libraries. See [the Phase 5 results](evidence/phase5/README.md), [the earlier physics and vegetation work](PROVIDERS.md) and [the original middleware inventory](MIDDLEWARE.md). The commands below reproduce the original baseline and standalone tests.

The `evidence/phase5` directory records this pass. Earlier evidence under `evidence/linked`, `evidence/providers` and the top level describes the Phase 4 and Win32 baselines. The port and its test packages are private.

## Reproduce the original middleware baseline

Use an x64 Native Tools prompt for Visual Studio 2022 with the Desktop development with C++ workload and a Windows SDK. Use Python 3.11 or newer. Keep paths short and ASCII, with the output directory outside the source. Supply the SDK source trees and headers in the [SDK layout](BUILD-X86.md#sdk-layout). The x64 compile does not consume any x86 import libraries or the original game executable. The PhysX 2.8.1 and NXU headers are adjusted only in the output directory.

    python -m pip install -r requirements.txt
    python build64.py --sdk ../sdk --build ../out64 --jobs 4

To reproduce the diagnostic link, supply the **x64** November 2007 DirectX SDK import library. This command intentionally exits with failure until the external symbols are provided.

    python build64.py --sdk ../sdk --build ../out64 --part link --d3dx9 ../amd64/d3dx9.lib

Look in `../out64/out/` for `link-summary.json`, `unresolved.csv` and `link64.log`. The driver checks the machine type on object files and archives. See [the working link command](LINKED.md#x64-native-tools-prompt) for the full provider list. Keep all supplied DLLs and SDKs private.

Use `--resume` to recompile into the same output after a change. The compile groups must both match the current source manifest before `--part link` is accepted. Use a fresh build folder after SDK, compiler, target or configuration changes. For a Wine host, pass the target compiler directory to `--compiler` and configure INCLUDE and LIB as Windows paths in the intended prefix.

## Run the tests

The property check needs only MSVC, its Windows SDK and Python. Use the corresponding developer prompt for each architecture. Choose fresh output directories.

    python tests/run_checks.py --arch x86 --out ../test32
    python tests/run_checks.py --arch x64 --out ../test64

The test collects the production property class and its dependencies from the game sources into one standalone compilation unit. It exercises health clamping, modifiers, cloning, modified-state tracking and GFF4 reads and writes against a hand-laid-out record with known bytes. Regeneration with an owner, full game serialization and real-time play are outside this test. The x64 run checks alignment above 4 GiB and rejects unrepresentable pool requests. Each run prints the 20-byte GFF4 payload for comparison.

The generated `gameplay.exe` can also check a copy of a real PC GFF V4.0 SAVE V1.1 file, up to 512 MiB. It opens the file read-only, uses the reconstructed image and template views, follows the player and party pool records, and round-trips simple, attribute and depletable properties. It inverts the property payload in scratch memory before rewriting it. The result must match every byte, including the untouched index, padding and guard bytes. Unsupported schemas fail the check. See the [tested files and results](evidence/save-tests.json). No saves are bundled.

    ../test64/gameplay.exe "D:/test/savegame.das"
    python tests/run_checks.py --arch x64 --out ../save-tests --save "D:/test/savegame.das"

Repeat `--save` for multiple files. The Python runner verifies each input hash before and after execution.

Use these extended tests to compare native declarations and verify basic graphics and input. Keep the DLL local to the test. The graphics test needs an interactive display.

    python tests/run_checks.py --arch x86 --out ../layout32 --sdk ../sdk
    python tests/run_checks.py --arch x64 --out ../layout64 --sdk ../sdk --build64 ../out64 --dx-lib ../amd64/d3dx9.lib --dx-runtime ../amd64/d3dx9_36.dll

From the kit directory, compare the original game with the integrated x86 build and prepare a per-symbol report. Use the supplied second executable as the reference.

    python tests/audit_middleware.py --retail ../original/daorigins.exe --built ../modern-result/out/DAOrigins.exe --bin-dir ../game/bin_ship --d3dx64 ../amd64/d3dx9_36.dll --out ../audit
    python tests/map_api.py --api ../audit/x86-api.csv --link ../out64/out/unresolved.csv --out ../audit/amd64-api.csv

For a candidate runtime, add `--check fmodex.dll ../amd64/fmodex64.dll` to the mapping command, replacing the two names as appropriate. Use the original DLL name followed by the candidate file path. Use the first link with all vendor libraries absent to generate the map. The mapping script requires a unique function or scoped method name across both targets. A DLL can pass a name check with an incompatible ABI.

To count loose resources and identify likely local provider DLLs without loading them, use the following command. Add other SDK or runtime directories with repeated `--extra` options. The scanner recognizes common DLL names. Check differently named files with `map_api.py --check`.

    python tests/runtime_inventory.py --map ../audit/amd64-api.csv --game ../game --extra ../PhysX --out ../audit/runtime.json

## Changes inherited from the AMD64 port

* The build selects the x64 compiler and real AMD64 libraries. It rejects pointer truncation diagnostics C4302, C4311, C4312 and C4313 in game code. It preserves the per-file flag and precompiled header assignments inherited from the matching project.
* The math helpers use portable sine and cosine plus the SSE truncating conversion on x64. Win32 window callbacks, allocator sizes, typed LCD handles, interlocked pointer exchange and render-resource identity use native widths.
* PhysX, FaceFX, Scaleform and Expat callbacks use the matching size types. The engine retains 32-bit pool bookkeeping with a conservative maximum individual request of 2,147,483,647 bytes in the new guarded paths. The port does not promise arbitrary allocations over 4 GiB.
* GFF4 player IDs remain 32-bit values in VM slots. The x64 path loads the x64 name for optional NVAPI. The vendor DLL requirements are unchanged on x86.
* The private MSVC build supports base-game content; encrypted add-ins remain locked there. The CMake port unlocks them with passwords read from your own original 32-bit executable at build time (`DAO_ORIGINAL_EXE`); no key bytes are stored in this kit. No proprietary game data, vendor DLLs, import libraries, installation media or compiler packages are in this source kit.
