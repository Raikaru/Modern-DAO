# Run the offline game on x86-64 Linux

`dao_game` is a Linux executable built from the port's game sources. It runs the campaign code, menus, conversations, scripts, animation, combat, party AI and save system. [Box3D playtests](../evidence/phase6/box3d-campaign.md) cover saved areas and stationary quicksaves. [Staged Denerim tests](../evidence/phase6/denerim-t4-trace.md) cover movement and combat. Keep independent backups of your saves.

| Executable | Rendering | Physics | Purpose |
| --- | --- | --- | --- |
| `dao_game` | Game driver → `dao_game_vulkan` → Vulkan | Box3D | Play the offline game |
| `dao_game` (physics reference) | Same Vulkan renderer | Linux PhysX 2.8.3.3 | Compare physics providers |
| `dao_game` (graphics comparison) | DXVK Native → Vulkan | Either provider | Compare graphics backends |
| [`dao_scene`](SCENE.md) | Direct Vulkan | Box3D | Inspect saved areas, test the renderer and walk static collision |
| `DAOrigins64.exe` | Game D3D9 driver | Windows PhysX | Windows reference and save compatibility checks |

The Linux game creates its SDL2 window and uses the same Vulkan device, frame management and presentation code as the viewer. The [campaign backend](engine/vulkan) implements the subset of the engine’s D3D9 interface used for gameplay. It handles GPU resources, render passes, state, pipelines, draw commands and readback itself. The standalone `vkd3d-shader` compiler translates the installation’s precompiled Shader Model 2 and 3 programs to SPIR-V. The direct build has no DXVK or Wine runtime dependency. One-time vegetation conversion still needs a Windows environment or Wine.

## Local prerequisites

Use an x86-64 Linux host with Vulkan 1.3 headers and a Vulkan 1.3 driver with dynamic rendering, independent blending and BC compression, an SDL2 desktop session, CMake 3.18+, Ninja, Clang, Python 3.10+ and development files for Vulkan, SDL2 2.0.18+, GLM, zlib, Expat, JPEG, stb and FFmpeg. Install glslang for the direct renderer. The tested configuration used Clang 19, lld 19, libstdc++, libavformat 61, libavcodec 61 and libavutil 59. The stb package needs `stb_image_resize.h` and a compiled `libstb`.

Provide these inputs outside the checkout. The repository contains no game distribution, extracted data, SDK bundles or save files.

* `GAME` is your PC installation with `modules/single player` and `packages/core`. Keep the original files and use trusted data only.
* `SDK` points to the [port SDK layout](../BUILD-X86.md#sdk-layout). This target uses `eastl/EABase`, `eastl/EASTL`, the TinyXML sources under `tinyxml` and headers under `fmod`. The build generates the silent audio functions from local signatures.
* `BOX3D` points to the [tested Box3D source checkout](PHYSICS.md#build-without-physx). Use CMake 3.22+ and a C17 compiler with this backend. Only the optional reference needs `PX`, the [unpacked Linux x86-64 PhysX kit](README.md#optional-linux-physics).
* `D3D_HEADERS` points to the `include` directory of a Wine source tree (tested with [Wine 11.0](https://gitlab.winehq.org/wine/wine/-/tree/wine-11.0/include)). CMake copies just the public D3D9 and D3DX9 declarations into the build directory. The rest of the platform headers stay out of the engine.
* Install `libvkd3d-shader` and its development files with shader API 1.18 (tested with standalone [vkd3d 2.1](https://gitlab.winehq.org/wine/vkd3d)). For a private installation, add `-DVKD3D_SHADER_INCLUDE=/path/to/include/vkd3d -DVKD3D_SHADER_LIBRARY=/path/to/lib/libvkd3d-shader.so` to CMake. Use matching headers and library. SPIRV-Tools adds independent bytecode validation to the tests.
* `TREES` is a [local cache of converted tree models](SCENE.md#optional-tree-cache). The helper uses your original 32-bit runtime once. The game reads the resulting files directly. Retain the cache for subsequent launches.

Check the applicable licenses before using any SDK or distributing a build.

Use matching development and runtime packages for FFmpeg. If you unpack packages by hand, check that the unversioned `.so` links for libavformat, libavcodec and libavutil resolve. CMake can otherwise pick static archives that require additional libraries.

## Build and launch

Start at the repository root. Set `GAME`, `SDK`, `BOX3D`, `D3D_HEADERS` and `TREES` and choose a private profile outside the game, source and build directories. The commands use absolute paths for all inputs.

```sh
BUILD="$PWD/../dao-linux"
PROFILE="$HOME/.local/share/modern-dao/test"

cmake -G Ninja -S native -B "$BUILD" \
    -DCMAKE_CXX_COMPILER=clang++-19 -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld-19 \
    -DDAO_ENGINE=ON -DDAO_ENGINE_SDK="$SDK" \
    -DDAO_BOX3D_ROOT="$BOX3D" -DDAO_ENGINE_VULKAN=ON \
    -DDAO_D3D9_HEADERS="$D3D_HEADERS" \
    -DDAO_GAME_ROOT="$GAME"
cmake --build "$BUILD" --parallel 4
ctest --test-dir "$BUILD" --output-on-failure
python3 -B native/tools/physics_audit.py --build "$BUILD" --standalone
```

Encrypted add-ins (DLC) are unlocked with passwords read from the original 32-bit `daorigins.exe`. Pass `-DDAO_ORIGINAL_EXE=/path/to/daorigins.exe` to CMake, or leave it empty to auto-detect `bin_ship/DAOrigins.original.exe` or `bin_ship/daorigins.exe` under `DAO_GAME_ROOT` or the path in the `DAO_ORIGINAL_EXE` environment variable. The build writes the arrays to `dlc_keys.cpp` in the build directory; no key bytes are stored in the repository. Without an executable the build still links with zero placeholders and encrypted add-ins stay locked. Set `DAO_DLC_TRACE=1` when launching to report each archive's unlock result.

Box3D is the new-build default when its checkout is supplied. Leave
`DAO_PHYSX_ROOT` empty in a standalone build. To run the reference use a
fresh build directory and substitute `-DDAO_CAMPAIGN_PHYSICS=PHYSX
-DDAO_PHYSX_ROOT="$PX"` for the Box3D option. Omit the standalone audit
flag for that build. Existing CMake caches keep their provider. With both
roots configured, specify the provider explicitly for reproducibility.
Keep `engine/campaign-physics.txt` beside `engine/dao_game` when staging.
See the [replacement tracker](physics/REPLACEMENT.md) for remaining limits.

On the first launch, point `--import-saves` at a **copy** of the original `Characters` folder. Omit the option to start with no saves. Add `--prepare-only` to inspect the profile before the first launch.

```sh
python3 -B native/tools/play_linux.py --build "$BUILD" --game "$GAME" \
    --trees "$TREES" --profile "$PROFILE" \
    --import-saves "$HOME/dao-backup/Characters"
```

Choose **New Game** or **Load Game** and select a slot. On subsequent launches, leave off `--import-saves`.

The Linux campaign honors the game's VSync setting at device creation and reset. With VSync enabled, presentation waits for refresh using Vulkan FIFO mode. With VSync disabled, the game requests immediate presentation, which can tear. On a surface without that mode the game prefers mailbox, then FIFO. A compositor may still limit the visible rate. The standalone scene viewer keeps FIFO. To test the campaign window and its VSync switches, configure with `-DDAO_TEST_PRESENT=ON -DDAO_CAMPAIGN_BENCHMARK=ON` and run CTest under Xvfb or a desktop session.

The Linux campaign saves a device-specific Vulkan pipeline cache under `$XDG_CACHE_HOME/modern-dao`, falling back to `$HOME/.cache/modern-dao`. Cache data is local to the driver and can be discarded. A corrupt, incompatible or oversized entry causes a cold start. Set `DAO_VK_PIPELINE_CACHE=0` to disable reads and writes. The driver can also keep a separate cache.

The renderer uses `VK_KHR_push_descriptor` when the driver advertises it and has enough capacity for the complete layout. Set `DAO_VK_PUSH_DESCRIPTORS=0` to force the descriptor pool path. With `DAO_VK_TRACE=1`, startup reports the chosen path and any cache hit. Turn tracing off before collecting timings.

The native Vulkan backend can test depth before running a fragment shader. It uses the current depth buffer, so camera movement never hides a mesh based on a previous frame. Passes with stencil, custom depth or an unrecognized shader layout keep the ordinary depth path. A shader that can discard fragments gets early tests only if depth writes are off. Set `DAO_VK_EARLY_DEPTH=0` to disable this change for comparison.

The Linux campaign keeps visibility, clip updates and event callbacks in their original order. It indexes enabled objects by cell and skips dormant animation nodes. Pose composition uses SSE on x86-64 and the matrix product can process two rows at once when compiled with AVX. The render worker consumes a copy of the three rows each bone contributes to the palette. The game thread can submit independent animation and emitter tasks to the existing pool and completes any remaining work before returning from a batch. On two logical CPUs or fewer, these batches run inline.

The [Denerim campaign measurements](../evidence/phase6/denerim-t4.md) cover crowded scenes and battles. The [follow-up investigation](../evidence/phase6/denerim-stutter.md) tracks costs during character model changes. You can [trace a slow frame](benchmarks/campaign/README.md#trace-a-slow-denerim-update) in a diagnostic build.

An ordinary Release build requires no recorded game sessions. See [optional Clang profile training](benchmarks/campaign/README.md#optional-clang-profile-training) for a two-stage build using your own saves.

```sh
python3 -B native/tools/play_linux.py --build "$BUILD" --game "$GAME" \
    --trees "$TREES" --profile "$PROFILE"
```

The launcher creates links to game content and puts its settings and saves under `$PROFILE/UserData/BioWare/Dragon Age`. It preserves existing settings, refuses to merge characters and rejects redirected imports. The initial configuration is offline, windowed at 1280×800 and silent. The child game uses this profile as `HOME` with Box3D. Only the reference uses a separate home containing `.PhysX.conf`. The invoking shell and the original installation's `bin_ship` stay unchanged.

New profiles show dialogue and ambient subtitles. For an older profile, set `SubtitlesLevel=2` under `[GameOptions]` in `Settings/DragonAge.ini` while the game is closed.

The default controls include W to move, A and D to turn, mouse wheel to switch views, F1 and F2 to select party members, Space to pause, I for inventory, M for the map, Tab to highlight objects, F5 to quicksave and F9 to quickload. F5 can replace the profile's previous quicksave. Use manual slots to preserve checkpoints.

## Test the campaign renderer

Run the same device and readback test without game data, proprietary SDKs, SDL or a display. This requires Vulkan, glslang, the public declarations and shader compiler above.

```sh
cmake -G Ninja -S native -B ../dao-campaign-test \
    -DDAO_WINDOW=OFF -DDAO_ENGINE=OFF -DDAO_ENGINE_VULKAN=ON \
    -DDAO_D3D9_HEADERS="$D3D_HEADERS" -DCMAKE_BUILD_TYPE=Release
cmake --build ../dao-campaign-test --target dao_campaign_test
ctest --test-dir ../dao-campaign-test -R campaign_vulkan --output-on-failure
```

With `DAO_GAME_ROOT` configured, the full build also runs `campaign_shaders` over the installation’s compiled effects in memory. For synchronization checks, set `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation` and `VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT` when the validation layers are installed.

Set `DAO_VK_TRACE=1` before launching to record the adapter, sampled frame counts and a final summary. The skin counter counts draws with blend indices. The overlay counter counts alpha-blended draws with depth testing off, which may include effects. Neither is a count of characters or interface elements.

### Optional DXVK comparison

In a separate build directory use `-DDAO_ENGINE_VULKAN=OFF -DDAO_DXVK_ROOT="$DXVK"` in place of the direct renderer flags. The prefix should contain `include/dxvk/d3d9.h` and `lib/libdxvk_d3d9.so`. The [DXVK Native 3.1.1](https://github.com/doitsujin/dxvk/releases/tag/v3.1.1) Steam Runtime archive provides SDL2 support in its `usr` directory. The launcher is the same. A new engine build defaults to direct Vulkan unless a DXVK prefix is given. Specify the option explicitly when changing an existing CMake cache.

The [1080p T4 results](../evidence/phase6/vulkan-throughput.md) compare the two backends, show the effect of compiler feedback and count how often the game reaches 300 FPS. See also the [earlier resolution tests](../evidence/phase6/campaign-t4.md). To repeat the tests on Linux, build the optional [offscreen layer and trial runner](benchmarks/campaign/README.md). The benchmark leaves normal windowed presentation unchanged.

## Check a save round trip

1. Stop the party away from combat, let it settle, and save. Make a copy of the slot.
2. Load that copy in the other build. Save again before moving. Copy the resulting slot elsewhere.
3. Run the read-only comparison below. The files must be distinct.

```sh
"$BUILD/dao_compare_saves" "$BEFORE/savegame.das" "$AFTER/savegame.das"
```

The checker matches area, player, selection, active party IDs, base stat bits, quickbar entries, backpack templates and stack sizes. It accepts position deltas up to `0.0001` world units and quaternion differences up to `0.00001`, accounting for equivalent signs. A party member on follow can move immediately after loading. The checker excludes world time, changing effects, corpses, screenshots and unrelated serialized data. Configure `DAO_SAVE_BEFORE` and `DAO_SAVE_AFTER` with two files to add the comparison to CTest.

## Coverage and limits

* The engine target compiles 720 original game translation units with Box3D and 736 with the reference. Its platform layer supplies SDL2 input and presentation, filesystem and threading adapters, UTF-16 resource conversion, texture handling and bounded shader constant-table reads. Precompiled shader assets are required. Runtime effect compilation and .X mesh import remain unavailable.
* The offline configuration disables FMOD and the original network services. FFmpeg decodes local Bink video and audio, and SDL plays the movie's sound. Game audio is silent on Linux. The startup logos, initial film, character editor and Dalish origin movie played. A longer campaign introduction was unavailable in the test installation. The Linux player advances past films it cannot open.
* Cached tree geometry and conservative CPU frustum tests replace proprietary vegetation and visibility calls at runtime. Hardware occlusion queries, full vegetation animation and visual parity across areas remain open. Foreground geometry sometimes obscured the tactical camera near a cliff. The direct backend currently uses single-sample render targets. The game’s precompiled shaders, bone palettes and UI masks are supported. The device implements only the interfaces needed by this engine.
* See the [campaign test record](../evidence/phase6/campaign-vulkan.md) for Linux playtests on Mesa software Vulkan and synthetic GPU tests. The [campaign timings](../evidence/phase6/vulkan-throughput.md) measure uncapped offscreen game frames. The [viewer benchmarks](benchmarks/RENDER.md) measure a separate synthetic workload.
* The Windows x64 reference sometimes exited in Elven Ruins under Wine with DXVK and software Vulkan. WineD3D completed a control run. See the [aggregate test record](../evidence/phase6/linux-game.md) for details and the comparison with the original PC game.
