# Run the offline game on x86-64 Linux

`dao_game` is a Linux executable built from the port's game sources. It runs the campaign code, menus, conversations, scripts, animation, combat, party AI and save system. The first playtest covers part of one origin. Keep independent backups of your saves.

| Executable | Rendering | Physics | Purpose |
| --- | --- | --- | --- |
| `dao_game` | Game D3D9 driver → DXVK Native → Vulkan | Linux PhysX 2.8.3.3 | Play the offline game |
| [`dao_scene`](SCENE.md) | Direct Vulkan | Box3D | Inspect saved areas, test the renderer and walk static collision |
| `DAOrigins64.exe` | Game D3D9 driver | Windows PhysX | Windows reference and save compatibility checks |

The Linux game links `libdxvk_d3d9.so.0` and creates its own SDL2 window. DXVK Native translates the engine's existing D3D9 commands, shaders and render states to Vulkan. This keeps the UI, lighting, shadows and character paths usable while the direct renderer develops independently. The game process runs without Wine. The one-time vegetation conversion still needs a Windows environment or Wine.

## Local prerequisites

Use an x86-64 Linux host with a Vulkan driver supported by DXVK, an SDL2 desktop session, CMake 3.18+, Ninja, Clang, Python 3.10+ and development files for Vulkan, SDL2 2.0.18+, GLM, zlib, Expat, JPEG, stb and FFmpeg. Install glslang for the direct renderer. The tested configuration used Clang 19, lld 19, libstdc++, libavformat 61, libavcodec 61 and libavutil 59. The stb package needs `stb_image_resize.h` and a compiled `libstb`.

Provide these inputs outside the checkout. The repository contains no game distribution, extracted data, SDK bundles or save files.

* `GAME` is your PC installation with `modules/single player` and `packages/core`. Keep the original files and use trusted data only.
* `SDK` points to the [port SDK layout](../BUILD-X86.md#sdk-layout). This target uses `eastl/EABase`, `eastl/EASTL`, the TinyXML sources under `tinyxml` and headers under `fmod`. The build generates the silent audio functions from local signatures.
* `PX` points to the [unpacked Linux x86-64 PhysX kit](README.md#optional-linux-physics) containing `usr/include/PhysX/v2.8.3` and `usr/lib/PhysX/v2.8.3`, including NxuStream2 sources and `usr/lib/libPhysXLoader.so.1`.
* `DXVK` points to the prefix containing `include/dxvk/d3d9.h` and `lib/libdxvk_d3d9.so`. For a current Vulkan 1.4 driver, use the `usr` directory from [dxvk-native-3.1.1-steamrt-sniper.tar.gz](https://github.com/doitsujin/dxvk/releases/tag/v3.1.1). This package includes SDL2 support. The Windows DXVK DLLs cannot be linked into the Linux game. Earlier playtests used [2.6.2](https://github.com/doitsujin/dxvk/releases/tag/v2.6.2) and showed Vulkan depth comparison errors on the test machine.
* `TREES` is a [local cache of converted tree models](SCENE.md#optional-tree-cache). The helper uses your original 32-bit runtime once. The game reads the resulting files directly. Retain the cache for subsequent launches.

Check the applicable licenses before using any SDK or distributing a build.

Use matching development and runtime packages for FFmpeg. If you unpack packages by hand, check that the unversioned `.so` links for libavformat, libavcodec and libavutil resolve. CMake can otherwise pick static archives that require additional libraries.

## Build and launch

Start at the repository root. Set the five paths above and choose a private profile outside the game, source and build directories. The commands use absolute paths for all inputs.

```sh
BUILD="$PWD/../dao-linux"
PROFILE="$HOME/.local/share/modern-dao/test"

cmake -G Ninja -S native -B "$BUILD" \
    -DCMAKE_CXX_COMPILER=clang++-19 -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld-19 \
    -DDAO_ENGINE=ON -DDAO_ENGINE_SDK="$SDK" \
    -DDAO_PHYSX_ROOT="$PX" -DDAO_DXVK_ROOT="$DXVK" \
    -DDAO_GAME_ROOT="$GAME"
cmake --build "$BUILD" --parallel 4
ctest --test-dir "$BUILD" --output-on-failure
```

On the first launch, point `--import-saves` at a **copy** of the original `Characters` folder. Omit the option to start with no saves. Add `--prepare-only` to inspect the profile before the first launch.

```sh
python3 -B native/tools/play_linux.py --build "$BUILD" --game "$GAME" \
    --trees "$TREES" --profile "$PROFILE" \
    --import-saves "$HOME/dao-backup/Characters"
```

Choose **Load Game** and select a slot. On subsequent launches, leave off `--import-saves`.

```sh
python3 -B native/tools/play_linux.py --build "$BUILD" --game "$GAME" \
    --trees "$TREES" --profile "$PROFILE"
```

The launcher creates links to game content and puts its settings and saves under `$PROFILE/UserData/BioWare/Dragon Age`. It preserves existing settings, refuses to merge characters and rejects redirected imports. The initial configuration is offline, windowed at 1280×800 and silent. The launcher sets `HOME` only for the child game process because the Linux PhysX loader looks for `.PhysX.conf` there. It leaves the invoking shell and the original installation's `bin_ship` alone.

New profiles show dialogue and ambient subtitles. For an older profile, set `SubtitlesLevel=2` under `[GameOptions]` in `Settings/DragonAge.ini` while the game is closed.

The default controls include W to move, A and D to turn, mouse wheel to switch views, F1 and F2 to select party members, Space to pause, I for inventory, M for the map, Tab to highlight objects, F5 to quicksave and F9 to quickload. F5 can replace the profile's previous quicksave. Use manual slots to preserve checkpoints.

## Check a save round trip

1. Stop the party away from combat, let it settle, and save. Make a copy of the slot.
2. Load that copy in the other build. Save again before moving. Copy the resulting slot elsewhere.
3. Run the read-only comparison below. The files must be distinct.

```sh
"$BUILD/dao_compare_saves" "$BEFORE/savegame.das" "$AFTER/savegame.das"
```

The checker matches area, player, selection, active party IDs, base stat bits, quickbar entries, backpack templates and stack sizes. It accepts position deltas up to `0.0001` world units and quaternion differences up to `0.00001`, accounting for equivalent signs. A party member on follow can move immediately after loading. The checker excludes world time, changing effects, corpses, screenshots and unrelated serialized data. Configure `DAO_SAVE_BEFORE` and `DAO_SAVE_AFTER` with two files to add the comparison to CTest.

## Coverage and limits

* The engine target compiles 736 game translation units. Its platform layer supplies SDL2 input and presentation, filesystem and threading adapters, UTF-16 resource conversion, texture handling and bounded shader constant-table reads. Precompiled shader assets are required. Runtime effect compilation and .X mesh import remain unavailable.
* The offline configuration disables FMOD and the original network services. FFmpeg decodes local Bink video. Movie and game audio are silent. The introductory logos were tested. The longer campaign introduction and end-to-end new game flow remain unverified.
* Cached tree geometry and conservative CPU frustum tests replace proprietary vegetation and visibility calls at runtime. Hardware occlusion queries, full vegetation animation and visual parity across areas remain open. Foreground geometry sometimes obscured the tactical camera near a cliff. DXVK Native 2.6.2 logged an unhandled multisample-antialias state. With 3.1.1, Vulkan validation warned about an unused second shader output.
* The game tests used Mesa software Vulkan on an isolated display. They establish functional behavior only. The [T4 measurements](benchmarks/RENDER.md) cover a synthetic workload in a different executable.
* The Windows x64 reference sometimes exited in Elven Ruins under Wine with DXVK and software Vulkan. WineD3D completed a control run. See the [aggregate test record](../evidence/phase6/linux-game.md) for details and the comparison with the original PC game.
