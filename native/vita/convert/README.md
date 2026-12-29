# Converting a local PC installation for the Vita area viewer

Run the converter on a 64-bit host. It reads your installed base campaign and creates private area files. Keep the game, saves, cache and generated data outside the source checkout. Use only local game data you are authorized to process. The converter leaves the installation and profiles unchanged.

## Prepare the tree cache on Windows

Forest Clearing uses SpeedTree vegetation. The optional cache is the only step that runs the game's 32-bit tree library. If you already prepared a compatible cache for the [native scene viewer](../../SCENE.md#optional-tree-cache), set `DAO_TREE_CACHE` to that directory and skip generation. With no cache, the converter skips tree placements and reports a lower `trees` count.

Use a Visual Studio 2022 **x86 Native Tools Command Prompt** in the repository root with Python 3.11 or newer. Install the C++ desktop tools, Windows SDK, and the Microsoft Visual C++ 2005 SP1 x86 runtime for the PC 4.1 DLL. See the [provider guide](../../../PROVIDERS.md#build-the-tools-from-source) for details. Replace `D:\Games\Dragon Age Origins` with the directory containing `bin_ship`, `packages\core` and `modules\single player`. Use a fresh output directory for the worker and another for the cache.

    set "GAME=D:\Games\Dragon Age Origins"
    python providers.py build --arch x86 --out D:\DAO-private\providers
    copy "%GAME%\bin_ship\speedtreert.dll" "D:\DAO-private\providers\x86\speedtreert.dll"
    python -B native\tools\cache_trees.py --game "%GAME%" --worker D:\DAO-private\providers\x86\dao-speedtree-x86.exe --out D:\DAO-private\trees

The cache script checks the supported DLL before starting the helper. The converter checks cached models against the exact input bytes. The DLL, helper and cache stay on the PC.

## Build and convert

Use a little-endian 64-bit C++17 toolchain, CMake 3.18 or newer, GLM, Expat and zlib. This host build does not require VitaSDK, Vulkan, the game SDK or a physics provider. Run the commands from the repository root.

### Native Windows

In a VS 2022 **x64 Native Tools Command Prompt**, with `VCPKG_ROOT` pointing to your vcpkg installation, run the following. These commands assume a classic vcpkg installation.

    set "GAME=D:\Games\Dragon Age Origins"
    set "DAO_TREE_CACHE=D:\DAO-private\trees"
    "%VCPKG_ROOT%\vcpkg.exe" install glm:x64-windows expat:x64-windows zlib:x64-windows
    cmake -S native\vita\convert -B D:\DAO-private\build -A x64 "-DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake"
    cmake --build D:\DAO-private\build --config Release
    ctest --test-dir D:\DAO-private\build -C Release --output-on-failure
    D:\DAO-private\build\Release\dao_vita_convert.exe --game "%GAME%" --out D:\DAO-private\kit\data --bc --simplify --max-texture 512 --player-lod 2

### Linux or WSL with an existing Windows install

The Linux host build was tested using Clang 19. For Debian or Ubuntu, use the development packages `libglm-dev`, `libexpat1-dev` and `zlib1g-dev`. WSL mounts Windows drive D at `/mnt/d`. On Linux, substitute the appropriate mounted paths. For a cache made using Wine instead, follow the [tree cache instructions](../../SCENE.md#optional-tree-cache).

    export GAME="/mnt/d/Games/Dragon Age Origins"
    export DAO_TREE_CACHE="/mnt/d/DAO-private/trees"
    export OUT="/mnt/d/DAO-private/kit/data"
    cmake -S native/vita/convert -B "$HOME/dao-converter-build" -DCMAKE_BUILD_TYPE=Release
    cmake --build "$HOME/dao-converter-build" --parallel
    ctest --test-dir "$HOME/dao-converter-build" --output-on-failure
    "$HOME/dao-converter-build/dao_vita_convert" --game "$GAME" --out "$OUT" --bc --simplify --max-texture 512 --player-lod 2

The tests use synthetic meshes and textures. They cover 64,000-vertex draw splits with skin weights, BC1 and BC3 decoding down to 1×1, static batching, billboard changes and distant triangle reduction. They do not require an installed game.

## Select areas and start positions

The default command builds all three pairs at campaign waypoints. Each `.dav` contains the scene, player animation and starting pose. Its `.bin` contains the original PC static collision data. The loader checks the size and CRC-32 of the pair. Keep matching files together.

| Option | Scene | Default start | Files |
| --- | --- | --- | --- |
| `--area forest` | Dalish Forest Clearing | Starting waypoint | `forest.dav`, `forest.bin` |
| `--area ruins` | Elven Ruins | Entrance from Forest Clearing | `ruins.dav`, `ruins.bin` |
| `--area denerim` | Denerim Market | Market center | `denerim.dav`, `denerim.bin` |

Add `--area` and `--save` to one conversion to start at the selected party member's saved position and facing. Use a copy of a matching `savegame.das`. This overrides only the selected pair in an existing output directory. The saved appearance, party, inventory, active quests and combat state are outside this viewer. For example, after building all three pairs, update the forest start with this command.

    D:\DAO-private\build\Release\dao_vita_convert.exe --game "%GAME%" --out D:\DAO-private\kit\data --bc --simplify --max-texture 512 --player-lod 2 --area forest --save "D:\DAO-private\forest\savegame.das"

The companion expects a `data` subdirectory next to `Vita-Link.exe` and `dao-area.vpk`. Put the six files directly inside `data`. For manual transfer, put those same six files directly in `ux0:data/dao-area/` on the handheld. Avoid an additional nested `data` directory on the Vita.

## Detail and compatibility

- `--bc` selects BC1 for opaque textures and BC3 for cutouts. By default the converter writes RGBA8. Each mip chain is tightly packed in linear block or row order. The handheld performs the GPU layout conversion.
- `--max-texture` accepts powers of two from 64 through 2048. It controls the longest texture side and the resolution of each combined terrain tile. The automatic setting adjusts to scene size. If the 56 MiB texture budget is exceeded, use `--bc` or choose a smaller limit.
- `--player-lod` selects an authored elf equipment model. Detail 0, the default, has 11,630 skinned vertices in the tested installation. Detail 2 uses 4,397 vertices and detail 3 uses 1,631. `--static` omits the player. The converter uses the game's MMH hierarchy, MSH skin weights, and animation tracks from `mov.pausewalkf.ani` and `mov.walkf.ani`. Frame zero stores the standing pose. The remaining frames loop a forward walk.
- `--simplify` batches small static parts by material and spatial cell, moves authored tree billboard transitions closer, and builds a lower-detail version of suitable dense surfaces for distant views. Near and distant draws share a switching distance. Texture seams retain distinct attributes and open boundaries stay fixed. These changes trade some extra storage for fewer visible draws and triangles. They can change foliage blending, shading and distant silhouettes. Collision stays identical.
- Indoor rooms use the campaign's visibility lists, including each room itself. The collision room ID selects the visibility mask at runtime. Outdoor chunks use distance and view culling.

The converter uses the current portable scene reader. It processes base campaign archives and official patches. DLC, user overrides, scripts, NPCs, dynamic placeables, full material effects, particles, wind animation, ambient audio and cinematics are outside this conversion. Terrain layers share one repeat rate and a baked texture. Other supported light maps contribute an average per-placement tint. The player uses a fixed elf armor set with a full helmet. This avoids requiring player-specific head morph data.

On the tested installation, the reader loaded 43 rooms and 1,212 vegetation placements in Forest Clearing, 7 rooms in Elven Ruins and 111 rooms in Denerim Market. It skipped 8, 160 and 523 entries respectively with missing or unsupported drawable parts. The summary's mesh and triangle counts describe stored geometry, including any alternative detail levels. Visible frame counts depend on the camera and room.
