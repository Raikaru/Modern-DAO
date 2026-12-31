# Building and testing the AMD64 game

The first [link experiment](evidence/link-summary.json) had 197 unresolved symbols. Adding NVIDIA PhysX and the SpeedTree bridge left [126](evidence/providers/link-summary.json). The two new AMD64 DLLs cover the remaining names, and MSVC links `DAOrigins64.exe` normally. For the prebuilt ZIP, read [the setup instructions](PLAY64.md). See [the Phase 5 results](evidence/phase5/README.md) for the current checks and [the dependency inventory](PHASE5.md) for the abstraction work. The Phase 4 records include [the PE and link audit](evidence/linked/audit.json), [middleware comparisons](evidence/linked/comparison.json) and [playtest](evidence/linked/playtest.json).

## Process layout

| Runs in the 64-bit game | Runs in a Win32 child | Purpose |
| --- | --- | --- |
| `DAOrigins64.exe`, D3D9, DirectInput, PhysX 2.8.4.6 | — | Game logic, asset loading, simulation, GPU resources and input |
| `dao-media64.dll` | `dao-media-x86.exe` with `fmodex.dll` and `fmod_event.dll` | 67 linked FMOD entry points plus 76 forwarded virtual methods |
| The same media DLL | The same media child with `binkw32.dll` | 15 Bink imports including the sound-system selector |
| `dao-visibility64.dll` | `dao-visibility-x86.exe` with `umbra.dll` | 44 Umbra imports, visibility and occlusion queries |
| `SpeedTreeBridge.lib` linked into the game | `dao-speedtree-x86.exe` with `speedtreert.dll` | 61 SpeedTree interfaces including batched LOD selection |

The game is a large-address-aware PE32+ image. The 32-bit DLLs stay in separate processes with their own address spaces and limits. The helpers run locally and use the original PC data. IPC adds latency. No native Windows frame-rate or long-session stability claim follows from this result.

## Reproduce the build

Use Visual Studio 2022 with Desktop development with C++, Windows SDK 10.0.22621.0 and Python 3.11 or newer. The tested compiler was MSVC 19.44.35230. Start each command group in the source root. Keep sources and SDKs on one drive, paths short and ASCII, and output folders separate and initially empty. Use a Python environment with `python -m pip install -r requirements.txt`.

Supply the [SDK layout](BUILD-X86.md#sdk-layout) as `..\sdk`, including FMOD Ex 4.24.16 headers. The x64 path below uses the [2.8.4.6 PhysX SDK](PROVIDERS.md#provider-choices) instead of the old `nxh` and `nxu` trees. Use the November 2007 DirectX SDK's x64 `d3dx9.lib` for linking and its legacy x64 runtime DLL for staging. Use authorized copies. The original PC game directory is `..\game` in these examples.

### x86 Native Tools prompt

    python providers.py build --arch x86 --out ..\providers
    python media_build.py build --arch x86 --sdk ..\sdk --out ..\media

### x64 Native Tools prompt

    python providers.py build --arch x64 --out ..\providers
    python media_build.py build --arch x64 --sdk ..\sdk --out ..\media
    python build64.py --sdk ..\sdk --build ..\engine64 --jobs 4 --compact-pch --physx284 ..\v2.8.4_win --speedtree-bridge ..\providers\x64\SpeedTreeBridge.lib --d3dx9 ..\amd64\d3dx9.lib --lib ..\media\x64\visibility.lib --lib ..\media\x64\media.lib --link

Keep `--speedtree-bridge` on both compilation and link invocations. It selects the batched LOD code. To repeat only the link with an unchanged engine manifest, replace `--link` with `--part link`. On Linux, use Wine with WoW64, set the Microsoft toolchain's `LIB` and `INCLUDE` and pass the corresponding `--compiler` directory. Use separate prompts for the two architectures.

The output is `..\engine64\out\DAOrigins64.exe`. There are 764 game compilation units, 25 PCH objects and 84 members in five static libraries. The linker records a response file, map, log, JSON summary and an unresolved-symbol CSV. On success that CSV contains only the header. An import library alone would not prove the presence of working providers. The next two checks exercise the DLLs and audit the staged images.

### Box3D instead of PhysX

Replace `--physx284 ..\v2.8.4_win` with `--box3d ..\box3d`, in a fresh build directory. Check out [Box3D](https://github.com/erincatto/box3d) at `804557eb957ae77454c33f09b34a23bd4ffb0708`, the revision the Linux build is tested with. The build then needs no PhysX SDK, `nxh` or `nxu`, and staging with `--engine` needs no `--physx284`.

This path has not been built with Microsoft's compiler or run on Windows. The unit and library counts below describe the PhysX build.

### Alternative host profile

To exercise the C++ providers together, repeat the x64 game build in a separate output directory with `--standard-host`. The x86 control and middleware builds stay the same. For example, use this command in the x64 prompt.

    python build64.py --sdk ..\sdk --build ..\engine64-standard --jobs 4 --compact-pch --standard-host --physx284 ..\v2.8.4_win --speedtree-bridge ..\providers\x64\SpeedTreeBridge.lib --d3dx9 ..\amd64\d3dx9.lib --lib ..\media\x64\visibility.lib --lib ..\media\x64\media.lib --link

Keep `--standard-host` when linking this configuration again. Its build marker includes the selected profile. Mixing synchronization objects, thread handles or heap ownership between profiles can corrupt process state. The compiler includes [the profile header](source/include/Port/Providers/StandardHost.h) for all game translation units and PCH creators.

Use the staging command below with `--engine ..\engine64-standard --folder DAOPhase5Standard` and use the new folder's `Play64.cmd`. Give this build its own save copies. Its machine provider uses fallback settings for unavailable Windows registry information. The updater is disabled. Direct3D, DirectInput and the middleware DLLs are still required.

### Test the two adapters

    python media_build.py test --game ..\game --tools ..\media --out ..\checks --speech --video-cycles 30

This runs the same C++ tests against the original DLLs under Win32 and through the AMD64 adapters. It compares CSV files byte for byte. Keep this test directory private as it contains copies of your local DLLs. Omit `--speech` for a game without the English voice files. Omit `--video-cycles 30` for the short movie test. See [PROVIDERS.md](PROVIDERS.md) for the separate physics and tree tests.

| Test | Recorded result on each architecture |
| --- | --- |
| [FMOD](backends/test_audio.cpp) | Runtime 4.24.24. Twenty categories, 87 interface events, three listed banks, active GUI playback and a movie sharing the FMOD device. Seven dialogue events, a line-list property, a sound selection callback and a moving 3D event. The reported distance changed to 3. |
| [Bink](backends/test_video.cpp) | Seven installed movies, 12 samples each. The repeated test covers 210 opens and 2,520 decoded samples per side, including keyframe seeks, restart, pause and resume. Hashes cover decoded planes. The test covers sampled frames. Playback timing remains unmeasured. |
| [Umbra](backends/test_visibility.cpp) | Two cells, 52 instances, 12 camera frames, 237 instance notifications, 55 query results and 21 query resources created and destroyed. Visible masks, matrices, geometry counts and callbacks agree. The harness supplies simulated GPU results. |

### Stage and audit

    python stage64.py --game ..\game --physx284 ..\v2.8.4_win --d3dx9 ..\amd64\d3dx9_36.dll --engine ..\engine64 --providers ..\providers --media ..\media --check-only

Run the same command without `--check-only` to create `..\game\DAOPhase5`, then run the PE audit.

    python tests\check_linked.py --engine ..\engine64 --stage ..\game\DAOPhase5
    ..\game\DAOPhase5\Play64.cmd

The audit checks machine types, PE32+, large address awareness, NX, dynamic base, high-entropy VA, linker status, the absence of `/FORCE`, the exact names of the imports and the exports of the local providers. It compares the game with the linker output and checks the hashes of 12 supplied files. The audit does not prove ABI semantics or check every dynamic load. The x86 CRT is resolved by Windows side-by-side activation. See [the runtime hashes](evidence/linked/dependencies.json).


### Build the private Windows ZIP

After checking the linked game and its dependencies, run the packager from the same source revision. The output ZIP must be new. If you know the source commit, append `--revision` and its full hash. Use a clean source checkout for a release.

    python package64.py --engine ..\engine64 --providers ..\providers --media ..\media --out ..\DAO-Phase5-Windows.zip

Only the game executable, both AMD64 adapter DLLs, the three Win32 workers and setup files go into the ZIP. Extract the kit and follow [the staging instructions](PLAY64.md) on another writable game copy. Audit the extracted deployment and use a new profile. The vendor files remain local.

## Implementation notes and limits

* [The transport](backends/wire.h) uses inherited anonymous pipes and restricts which handles reach a child. The media child has a second stream for callbacks and a 32 MiB frame area. Game pointers, vtables, DirectSound interfaces, render resources and allocators stay in their owning process. Middleware object IDs and fixed-size data cross the boundary.
* [FMOD's generator](backends/fmod_plan.py) reads the matching local headers, checks the known import list and lets MSVC construct the event vtables. The Win32 worker uses its own allocator. The game receives a token for the DirectSound device. FMOD file callbacks and the programmer-selected sound index travel back to the game. Calling FMOD again inside those callbacks is unsupported. Methods outside this game's observed usage, including certain optional virtual methods and memory-backed projects, can return `FMOD_ERR_UNSUPPORTED`. In-game memory totals may exclude child-process memory.
* [The video adapter](backends/video64.cpp) captures the caller's current movie path and copies decoded planes respecting the registered pitch. In this game `BinkOpenDirectSound` serves as a selector passed to `BinkSetSoundSystem`. The real factory runs under Win32. A raw device factory call from a third-party caller is unsupported. The supplied Bink 1.8.21 library occasionally faults calculating read speed after a cached seek. [The worker and comparator](backends/video.h) handle that specific divide fault only after the decoder populated its frame counters. Dimensions come from the open movie. Some unused throughput statistics can remain zero.
* [The visibility adapter](backends/visibility64.cpp) batches scene changes. The x64 render thread replays commands and returns query decisions to the original Win32 culler. The projection convention is the one used by DAO's D3D9 path. Recursive visibility resolution is unsupported. The game must keep all the worker binaries and their local dependencies together.
* In the engine, the AMD64 build now uses native sizes for FaceFX archive stores and three render node types. It also fixes the online failure callback's object adjustment, puts the INI under `-writedir` and preserves `ECString::size_type` through `npos` comparisons. A truncated failed search suppressed the `.mor` extension and made the companion's head disappear. Both the world portrait and inventory model were checked after the fix.
* The tests cover the supplied base campaign and specific DLL versions. They do not establish full playability, compatibility with mods, online services or encrypted add-ins. Keep test saves separate. A supported native replacement for each Win32 dependency would remove the associated WoW64 and IPC requirements.

## Historical Phase 4 package tests

Both launches used `Play64.cmd` from an extracted ZIP. The first created its own profile, played the intro movies and reached the offline menu. The second loaded a copy of the Elven Ruins slot, switched party members, displayed the inventory, moved, saved, moved again and quickloaded to the earlier position. The party then defeated two spiders, entered a conversation, advanced through response choices, returned to exploration and saved again. Both launches exited with status 0. The machine's prior Documents profile compared byte for byte with the backup.

The [playtest record](evidence/linked/playtest.json) includes all three save digests. The post-combat save was 340,084 bytes. Both the original Win32 executable and a fresh build of the Win32 fallback opened the same copy in the same chamber with the same companion selected. The online service failed to connect, as it did in the control. No game content, decoded audio, player profiles or save files are included in the source.

The [Win32 regression check](evidence/linked/x86-regression.json) compared a full rebuild to the Win32 Phase 4 fallback at `02c7ac0`. One byte changed in `.text`. The cloth node size now matches the Win32 compiler's 1,440-byte object and the existing scene cursor increment, replacing a 1,472-byte constant. The remaining section differences were anonymous namespace type names and debug records. The original VC8 matching branch is separate from this port.
