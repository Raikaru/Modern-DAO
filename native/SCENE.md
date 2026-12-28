# Explore a saved area on Linux

The native x86-64 executable reads the PC base campaign, selects the active party member from a copy of savegame.das and opens a first-person view in that area. Its Vulkan renderer and Box3D controller run without Wine, DXVK or a PhysX SDK. The optional vegetation conversion uses the Windows helper once to prepare a private cache.

This is a read-only environment viewer. It does not run the game's quests, scripts, party AI, combat, character animation, UI, audio or cinematics. For the playable Windows x64 build, see [Play64](../PLAY64.md).

## Build

Use a local game installation with packages/core and modules/single player. Keep game content, saves, the cache, screenshots and build artifacts outside the repository. The example assumes the paths are absolute. A complete game installation can have different additions, patches and overrides than the base data used here.

Install the [Vulkan build dependencies](README.md) plus a C compiler, GLM, Expat and zlib headers. On Debian the additional packages include libglm-dev, libexpat1-dev and zlib1g-dev. Use the [tested Box3D revision](benchmarks/README.md).

    git clone https://github.com/erincatto/box3d.git ../box3d
    git -C ../box3d checkout 804557eb957ae77454c33f09b34a23bd4ffb0708
    export GAME="/path/to/installation"
    export SAVE="/path/to/copy/savegame.das"
    cmake -S native -B ../dao-linux -DCMAKE_BUILD_TYPE=Release \
      -DDAO_BOX3D_ROOT="$PWD/../box3d" -DDAO_SCENE=ON \
      -DDAO_GAME_ROOT="$GAME" -DDAO_GAME_SAVE="$SAVE"
    cmake --build ../dao-linux --parallel
    ../dao-linux/dao_save "$GAME" "$SAVE"
    ../dao-linux/dao_scene "$GAME" "$SAVE"

With no cache the viewer skips vegetation. In the window, use WASD to walk, Shift to move faster and the arrow keys or right mouse drag to look around. Tab cycles party members, F1 to F4 select slots, R restores the original poses and Esc exits. The first-person camera is at approximately eye height. Looking around and moving never write the game profile.

## Optional tree cache

Build the x86 helper as described in [the provider guide](../PROVIDERS.md#build-the-tools-from-source). Place a copy of the supported SpeedTreeRT.dll beside dao-speedtree-x86.exe in a private directory. Prepare the cache on Windows or with an existing Wine installation that can run the helper and its required x86 runtime. Only process your own trusted local game data. Check the applicable license before using the helper or any converted material.

    python3 -B native/tools/cache_trees.py --game "$GAME" \
      --worker /path/to/dao-speedtree-x86.exe --out ../private-trees
    export DAO_TREE_CACHE="$PWD/../private-trees"
    ../dao-linux/dao_scene "$GAME" "$SAVE"

The output directory must be new. The converter reads models in the local archives and records geometry, map names, parameters, collision primitives and 257 samples of the detail function. It compares the DLL digest against the supported build before starting the worker. The runtime compares each candidate cache entry with the exact source model. Treat the cache as private game content. A given model is converted with seed 1 and the default sizes used by the area loader. The renderer currently uses high-detail geometry and a single billboard facing at distance. It keeps foliage still. It does not reproduce animated wind or the complete SpeedTree detail algorithm.

## Checks and counters

For a display-free build add -DDAO_WINDOW=OFF. To enable window tests under a desktop or Xvfb, use -DDAO_TEST_PRESENT=ON. The loader test and walkthrough require the two private paths configured above. Set DAO_TREE_FOLDER in CMake to the absolute cache directory for the CTest integration. Set DAO_PHYSICS_INPUTS to the output from probes/game_data.py to also exercise all individual tree files.

    cmake -S native -B ../dao-linux -DDAO_TREE_FOLDER="$DAO_TREE_CACHE"
    cmake --build ../dao-linux --parallel
    ctest --test-dir ../dao-linux --output-on-failure
    ../dao-linux/dao_scene "$GAME" "$SAVE" --headless --check --size 800 500
    ../dao-linux/dao_scene "$GAME" "$SAVE" --headless --capture ../private-frame.ppm

The walkthrough checks that moving changes the image, switches the active party member if available and requires an exact image match after reset. The capture path must be new. For path-fidelity tests, dao_save accepts --walk to write the party's starting coordinates to standard output. Redirect that output into a private fixture. The default summary omits coordinates and names.

Use --rgba to compare expanded textures and --no-batch to draw one object per command. With --frames N the program exits after N frames. The window title reports draw count and GPU time if supported. The terminal reports resource sizes, frame time percentiles and the reciprocal of the mean duration of the slowest 1% and 0.1% of loop iterations for sample counts of at least 100 and 1,000 respectively. These include uploads on the first iteration if still outstanding, event handling, readbacks and any resize waits. They do not measure displayed frame pacing.

## Measured scope

- Three local saves in Forest Clearing loaded, with two active characters and the correct selected slot. The maximum difference between saved and stationary controller height was below 0.000001 world units.
- A save made after the transition to Elven Ruins retained both area records. The reader selected the campaign's arrival tag, loaded 7 rooms, 595 models and 27 textures, and found ground support for both party members among 495 actors and 934 shapes. The 12-frame headless walk passed. The viewer skipped 160 model entries without supported geometry.
- The scene loaded 43 rooms, 89 static models and 1,212 vegetation placements. Eight model entries had no supported drawable parts. The Linux window test presented 473 frames across three sizes, exercised movement, party selection and reset, then quit normally. The three save files retained their hashes.
- The scene used 79,609 vertices and 150 textures. Vulkan reported 41,850,688 bytes in texture allocations with 65 textures in native BC format, versus 123,503,360 bytes when all were expanded. The fallback builds mip levels in software. The two paths can differ in filtering and mip coverage.
- The original x86 helper and Linux cache returned identical comparison rows for 47 models, including 36,393 indexed vertices, 129,632 strip indices, 852 leaves, 85 billboards and 23 collision primitives. The Linux consumer recorded 3,153 allocations and the same number of releases. The game scene uses the separate static area collision data.
- Local validation used Mesa llvmpipe. The [T4 runs](benchmarks/RENDER.md) used synthetic geometry and contained no installation assets or saves.

The archive index supports PC ERF V2.0 and the save and layout readers support the tested GFF4 structures and GFF3 area records. Only the core and single-player directories are searched. DLC, loose overrides and other archive formats can give incomplete scenes. The renderer approximates lighting and terrain shading, uses one tiling rate for the terrain palette, skips packed multi-part lightmap atlases and omits effects and unsupported materials. It currently loads an entire area's resources up front.
