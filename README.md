# Dragon Age Origins for Windows x64

Phase 4 starts from the [integrated VS 2022 x86 source](BUILD-X86.md). This private kit targets AMD64 with MSVC 19.44.35230, Windows SDK 10.0.22621.0 and C++17. The legacy target still uses C++14. The source license is in [source/LICENSE](source/LICENSE).

**The x64 game still cannot link.** All 764 game translation units, 25 precompiled headers and five static libraries compile for AMD64. [PhysX 2.8.4 and the SpeedTree bridge](PROVIDERS.md) reduce the unresolved symbols from 197 to 126 across FMOD, Umbra and Bink. The new tests run headlessly against local game data. The [original middleware inventory](MIDDLEWARE.md) and the reports directly under `evidence/` describe the baseline. The [new results](evidence/providers/measurements.json) are under `evidence/providers/`. Use the x86 build for the base campaign.

For the current build and runnable tests, start with [the provider guide](PROVIDERS.md). It explains how to use the x64 NVIDIA SDK, build the Win32 SpeedTree helper and compare it with direct calls to the original DLL.

## Reproduce the original middleware baseline

Use an x64 Native Tools prompt for Visual Studio 2022 with the Desktop development with C++ workload and a Windows SDK. Use Python 3.11 or newer. Keep paths short and ASCII, with the output directory outside the source. Supply the SDK source trees and headers in the [SDK layout](BUILD-X86.md#sdk-layout). The x64 compile does not consume any x86 import libraries or the original game executable. The PhysX 2.8.1 and NXU headers are adjusted only in the output directory.

    python -m pip install -r requirements.txt
    python build64.py --sdk ../sdk --build ../out64 --jobs 4

To reproduce the diagnostic link, supply the **x64** November 2007 DirectX SDK import library. This command intentionally exits with failure until the external symbols are provided.

    python build64.py --sdk ../sdk --build ../out64 --part link --d3dx9 ../amd64/d3dx9.lib

Look in `../out64/out/` for `link-summary.json`, `unresolved.csv` and `link64.log`. The driver checks the machine type on object files and archives. Pass additional licensed, compatible x64 import libraries or actual replacement implementations with repeated `--lib PATH` arguments. There is no use of forced linking, placeholder DLLs or generated x86 exports in this path. A successful link will still need verified data layouts, Windows resources, a runtime folder, and end-to-end game testing. Keep all supplied DLLs and SDKs private.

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

## Changes in this kit

* The build selects the x64 compiler and real AMD64 libraries. It rejects pointer truncation diagnostics C4302, C4311, C4312 and C4313 in game code. It preserves the per-file flag and precompiled header assignments inherited from the matching project.
* The math helpers use portable sine and cosine plus the SSE truncating conversion on x64. Win32 window callbacks, allocator sizes, typed LCD handles, interlocked pointer exchange and render-resource identity use native widths.
* PhysX, FaceFX, Scaleform and Expat callbacks use the matching size types. The engine retains 32-bit pool bookkeeping with a conservative maximum individual request of 2,147,483,647 bytes in the new guarded paths. The port does not promise arbitrary allocations over 4 GiB.
* GFF4 player IDs remain 32-bit values in VM slots. The x64 path loads the x64 name for optional NVAPI. The vendor DLL requirements are unchanged on x86.
* The private build supports base-game content. Encrypted add-ins remain locked. No proprietary game data, vendor DLLs, import libraries, installation media or compiler packages are in this source kit.
