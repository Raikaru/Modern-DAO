# Converting a local PC installation for the Vita area viewer

Run the converter on a 64-bit host. It reads your installed base campaign and creates private area files. Keep the game, saves, cache and generated data outside the source checkout. Use only local game data you are authorized to process. The converter leaves the installation and profiles unchanged.

## Windows owner quick start

Use 64-bit Windows 10 or 11 with a working installation of the PC base game. Extract the tools into a writable folder alongside `Vita-Link.exe` and `dao-area.vpk`. Keep `Build-Areas.cmd`, `dao_vita_convert.exe`, `dao_tree_cache.exe`, `dao-speedtree-x86.exe` and the accompanying notices together. No compiler, Python or separate download is required to run the tools.

1. Back up any existing `data` directory. Double-click `Build-Areas.cmd` and paste the path to the game folder containing `bin_ship`, `packages` and `modules`.
2. Kit 1.02 asks for optional Forest Clearing, Elven Ruins and Denerim Market saves. Press Enter at all three prompts for the original solo areas, or supply matching `savegame.das` paths to add [an active companion](#optional-party-member) in the forest or ruins and [up to four residents](#optional-saved-residents) in Denerim. Dragging only the game folder onto the command file skips the prompts and uses solo defaults.
3. Wait for the three area summaries and the completion message. The command prepares all six private files before replacing the set under `data` beside the tools. The tested settings are `--bc --simplify --max-texture 512 --player-lod 2`. A rejected save leaves the previous set in place.
4. Follow Vita-Link's installation instructions. For manual transfer, copy the six generated files directly into `ux0:data/dao-area/`.

The helper verifies the installed PC 4.1 `bin_ship\speedtreert.dll` by SHA-256, copies it to fresh temporary staging and uses a 32-bit worker there. It removes the staging and generated cache on normal exit. No DLL is installed. The game's Microsoft Visual C++ 2005 SP1 x86 runtime must be available for this library. See [the Windows kit guide](windows/Windows-Converter.txt) for troubleshooting and a treeless fallback.

For a reusable private cache, run these commands in the kit folder. Use a new directory for the cache. Keep the command window open to use the environment setting for subsequent manual conversions.

    set "GAME=D:\Games\Dragon Age Origins"
    set "DAO_TREE_CACHE=D:\DAO-private\trees"
    dao_tree_cache.exe --game "%GAME%" --out "%DAO_TREE_CACHE%"
    dao_vita_convert.exe --game "%GAME%" --out data --bc --simplify --max-texture 512 --player-lod 2

## Rebuild the Windows kit from source

The [MSVC build script](windows/build.py) uses the project sources, Microsoft C++ tools and SDK, Python 3.11 for the build, and the header-only GLM library. The tested versions are MSVC 19.44.35230, Windows SDK 10.0.22621.0 and GLM 0.9.9.8. The 64-bit converter links the C++ runtime statically and uses Windows XmlLite plus a local CRC-32 implementation. Only the 32-bit worker imports the game DLL. The build generates its import library from the project's SpeedTree import list and needs no game installation.

In a Visual Studio 2022 **x86 Native Tools Command Prompt**, from the checkout root, run the following.

    python -B native\vita\convert\windows\build.py --arch x86 --build D:\DAO-private\obj --out D:\DAO-private\kit

In an **x64 Native Tools Command Prompt**, run the following with `--glm` pointing at the parent of `glm\glm.hpp`. The x64 step runs the synthetic converter and adapter tests. Use separate output and intermediate paths outside the checkout.

    python -B native\vita\convert\windows\build.py --arch x64 --build D:\DAO-private\obj --out D:\DAO-private\kit --glm D:\deps\glm-0.9.9.8

Create an owner-only ZIP at a new output path with the following command. The [packager](windows/package.py) selects only three executables, the command file, instructions, notices and GPL text. It checks the target architectures and reads the archive back. The companion, VPK, game DLL, tree cache and area data are excluded.

    python -B native\vita\convert\windows\package.py D:\DAO-private\kit D:\DAO-private\DAO-Vita-Windows-Converter-102.zip

On Linux, the same script can use an existing Wine environment and matching MSVC installation. For each invocation, set `INCLUDE` and `LIB` to the Windows paths for the selected target and pass `--compiler` with the local directory containing that architecture's `cl.exe` and `link.exe`. The Windows executables and command file were exercised under Wine 11.0. Native Windows hardware was not tested.

## Alternative Python tree cache preparation

Forest Clearing and Denerim Market use SpeedTree vegetation. The optional cache is the only step that runs the game's 32-bit tree library. If you already prepared a compatible cache for the [native scene viewer](../../SCENE.md#optional-tree-cache), set `DAO_TREE_CACHE` to that directory and skip generation. With no cache, the converter skips tree placements and reports a lower `trees` count.

Use a Visual Studio 2022 **x86 Native Tools Command Prompt** in the repository root with Python 3.11 or newer. Install the C++ desktop tools, Windows SDK, and the Microsoft Visual C++ 2005 SP1 x86 runtime for the PC 4.1 DLL. See the [provider guide](../../../PROVIDERS.md#build-the-tools-from-source) for details. Replace `D:\Games\Dragon Age Origins` with the directory containing `bin_ship`, `packages\core` and `modules\single player`. Use a fresh output directory for the worker and another for the cache.

    set "GAME=D:\Games\Dragon Age Origins"
    python providers.py build --arch x86 --out D:\DAO-private\providers
    copy "%GAME%\bin_ship\speedtreert.dll" "D:\DAO-private\providers\x86\speedtreert.dll"
    python -B native\tools\cache_trees.py --game "%GAME%" --worker D:\DAO-private\providers\x86\dao-speedtree-x86.exe --out D:\DAO-private\trees

The cache script checks the supported DLL before starting the helper. The converter checks cached models against the exact input bytes. The DLL, helper and cache stay on the PC.

## Build the standalone CMake converter

Use a little-endian 64-bit C++17 toolchain, CMake 3.18 or newer, GLM, Expat and zlib. This host build does not require VitaSDK, Vulkan, the game SDK or a physics provider. Run the commands from the repository root.

### Windows with external library dependencies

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

The tests use synthetic meshes and textures. They cover 64,000-vertex draw splits with skin weights, BC1 and BC3 decoding down to 1×1, static batching, billboard changes, distant triangle reduction and two-character composition. Party tests check per-frame bone ordering, local indices, weight remapping through bone 255 and rejection of malformed inputs. They do not require an installed game.

## Select areas and start positions

The default command builds all three pairs at campaign waypoints. Each `.dav` contains the scene, player animation and starting pose. Its `.bin` contains the original PC static collision data by default. The optional `--packed-collision` flag writes the portable DCPK format for a viewer explicitly supporting it. The owner quick start uses the original format. The loader checks the size and CRC-32 of the pair. Keep matching files together.

| Option | Scene | Default start | Files |
| --- | --- | --- | --- |
| `--area forest` | Dalish Forest Clearing | Starting waypoint | `forest.dav`, `forest.bin` |
| `--area ruins` | Elven Ruins | Entrance from Forest Clearing | `ruins.dav`, `ruins.bin` |
| `--area denerim` | Denerim Market | Market center | `denerim.dav`, `denerim.bin` |

Add `--area` and `--save` to one conversion to start at the selected party member's saved position and facing. Use a copy of a matching `savegame.das`. This overrides only the selected pair in an existing output directory. By default the player keeps the viewer's fixed model and the party is omitted. For the Windows kit use the reusable cache command above and replace the executable path below with `dao_vita_convert.exe`. For example, after building all three pairs, update the forest start with this command.

    D:\DAO-private\build\Release\dao_vita_convert.exe --game "%GAME%" --out D:\DAO-private\kit\data --bc --simplify --max-texture 512 --player-lod 2 --area forest --save "D:\DAO-private\forest\savegame.das"

Vita-Link expects a `data` subdirectory next to `Vita-Link.exe` and `dao-area.vpk`. Put the six files directly inside `data`. For manual transfer, put those same six files directly in `ux0:data/dao-area/` on the handheld. Avoid an additional nested `data` directory on the Vita.

## Saved player appearance

Add `--saved-player` to use the hero's compiled head, equipped armor and
sheathed weapon set. The converter reads the creator's embedded face morph
from the save when available and otherwise resolves the installed character
template. It uses the profile in `--party-save` if supplied, or the local
`--save`. Without a waypoint the local hero's own saved position is used
even when another portrait was selected. Waypoints retain their existing
movement and collision settings.

    dao_vita_convert --game "$GAME" --out "$OUT" --area forest \
        --save "$FOREST_SAVE" --saved-player --player-lod 2 --max-texture 256 --bc

This option changes appearance without importing inventory mechanics or
scripts. It has the humanoid and equipment requirements described below.
An unsupported hero fails conversion even with `--allow-missing-actors`.
Omit `--saved-player` to keep the default armored elf. The viewer uses the
same DAV format for either player.

## Optional party member

Use converter and viewer 1.01 or newer for **DAV v3**. The original 1.00 Windows kit produces single-player DAV v2 areas. Keep your working six files together as a backup. On Windows the quick start accepts both saves. For unattended use, specify the game folder followed by the forest and ruins saves in order. Use `""` in place of either file to skip that area and use the solo waypoint.

    Build-Areas.cmd "D:\Games\Dragon Age Origins" "D:\Forest\savegame.das" "D:\Ruins\savegame.das"

Save in the intended area with an active companion. A combined area always starts the player and companion at their own saved positions, independent of which character was selected. To update a single area manually, prepare a separate output folder with a copy of all six files. In a Windows command prompt with the game and reusable cache paths set as above, run the updated converter as follows.

    dao_vita_convert.exe --game "%GAME%" --out D:\DAO-private\party\data --bc --simplify --max-texture 512 --player-lod 2 --area forest --save "D:\DAO-private\forest\savegame.das" --with-companion

Repeat for `--area ruins` using a save from inside the ruins. Each command replaces one area pair. Check the results before transferring the six files with a compatible installer or by manual transfer. The v3 area contains both meshes and animation palettes plus a 32-byte record giving the second actor's mesh and bone offsets, saved position, heading, height and radius. The matching collision file is unchanged. Omit `--with-companion` to regenerate the original v2 pair. A combined area requires an explicit area, a matching save and a player model. It cannot be combined with `--static`.

The converter reads the first active party member after the player. It follows the creature template to the compiled face morph when the save has no override. It uses the original face, eye and eyelash position streams, authored hair, equipped armor, gloves, boots and the selected weapon set in its sheathed position. It bakes diffuse tint and tattoo masks into BC1 textures, with BC3 cutouts for hair and lashes. These layers approximate the full PC material effects. The companion shares the player's standing and walk clip timings. Only the body equipment LOD changes with `--player-lod`. The head stays at the detail required by the morph. Companion textures in combined areas are capped at 256 pixels or the requested smaller limit.

This path was tested on two early campaign saves with the same companion. It requires a compiled humanoid head, separate equipment or a one-piece outfit. Armor that includes footwear uses its own boot geometry. The current source build also reads equipped helmets from templates and saves. Open helmets hide the hair. Full-face variants use the alternate eye model selected by the original appearance system. Unsupported equipment, missing models or incompatible rigs can prevent conversion. It does not reproduce gameplay inventory, quest state, combat or additional party members. Small intersections where the sheathed weapon meets the back armor can occur at the original attachment point.

For a character-only inspection, use a separate directory and run the following command.

    dao_vita_convert.exe --game "%GAME%" --out D:\DAO-private\actor --companion --save "D:\DAO-private\forest\savegame.das"

This writes only `companion.dav`, a v2 character asset with no scene, collision file or room table. It defaults to LOD 2 and 256-pixel BC textures. It needs no tree cache. Keep it off the handheld. The combined command above reads the PC save directly and needs no intermediate files.

## Optional saved residents

Converter and viewer 1.02 support **DAV v4** areas with up to 12 active non-party characters. The 1.01 kit and viewer support the earlier solo and party formats. Keep a separate test directory for v4.

The Windows helper adds up to four residents when you supply a Market save as the fourth argument. It accepts all three saves together, or you can leave the forest and ruins paths empty for solo areas.

    Build-Areas.cmd "D:\Games\Dragon Age Origins" "D:\Forest\savegame.das" "D:\Ruins\savegame.das" "D:\Market\savegame.das"
    Build-Areas.cmd "D:\Games\Dragon Age Origins" "" "" "D:\Market\savegame.das"

To stress-test twelve residents on Windows, prepare a reusable private cache as shown in the quick start and run this command. It writes only the Denerim pair to a separate test directory. Keep both files together when replacing that pair in a copy of your working data set.

    dao_vita_convert.exe --game "%GAME%" --out D:\DAO-private\market-12 --bc --simplify --max-texture 512 --player-lod 2 --area denerim --save "D:\Market\savegame.das" --residents 12

For Denerim Market, use a copy of a save made inside the market. Prepare the same tree cache as for the solo area. On Linux, with the game and cache paths set as above, run the following command.

    "$HOME/dao-converter-build/dao_vita_convert" --game "$GAME" --out "$HOME/dao-market-test" --bc --simplify --max-texture 512 --player-lod 2 --area denerim --save "$HOME/market/savegame.das" --residents 4

`--residents` takes a limit from 1 through 12 and reads an area-matched `--save`. It accepts `--area` or `--resource` and requires an animated player. The converter takes residents from the active area's creature list in order of distance to the player. It skips inactive, hidden, pooled, dead and unsupported entries. The summary reports the number converted. By default, if no supported residents are present, conversion stops before replacing either output file.

Residents retain the positions and headings in the save. The converter resolves each creature's template, compiled head, clothing or separate armor set, and the pause loop identified by the animation table and tree. It samples 35 loop poses plus a resting pose and stores the clip's original duration. Skin indices start at zero for each actor. The full frame can contain up to 2,048 bones. Resident materials are capped at 128 pixels in BC1 or BC3. The viewer derives a stationary collision capsule from the saved dimensions for each valid placement. Their animations are ambient only. This feature omits conversation, combat, pathfinding and scripts. A character selected by proximity may be outside the opening camera view.

On the tested Market save, 55 of 90 active non-party records resolved to supported humanoids. Four added 25 draws and 1,935,608 bytes of stored data at LOD 2. Twelve added 71 draws and 5,351,148 bytes. These are stored mesh counts before view culling. The tested forest and ruins saves contained no supported living, idle humanoids in their area creature lists.

## Moving party and residents

The current source build supports **DAV v5** for a moving companion and a local roster in one area. Keep these files separate from data for older viewers. Version 5 writes both existing descriptors after the room table, starting with the companion. The leader and companion share one palette of at most 256 bones. Residents use actor-local indices into the remaining palette ranges. The total limit remains 2,048 bones across at most 64 samples per populated area. A scene containing only a companion still writes v3. A populated area without a companion still writes v4.

Use this example with local copies of a saved party and a save from the Market. The two paths may refer to the same file.

    dao_vita_convert --game "$GAME" --out "$OUT" --resource den200ar_market \
        --waypoint den200wp_from_wonders --save "$MARKET_SAVE" \
        --party-save "$PARTY_SAVE" --residents 4 --resident-lod 3 \
        --player-lod 2 --max-texture 256 --bc --simplify --packed-collision

* `--save` supplies the area's own residents and must match both the campaign area and its layout. Using a waypoint with this option selects residents near the new arrival. Their world coordinates and heading remain as saved.
* `--party-save` implies `--with-companion` and can supply a traveling companion from a different area. Add `--saved-player` for the hero's appearance from that same file. The converter carries the saved relative bearing to the new arrival, bounds separation to the follower's normal range and uses the target ground elevation. The runtime verifies support against world collision. Use `--with-companion` with a local save and no waypoint to preserve both actors' original starting positions.
* `--resident-lod` accepts 0, 2 or 3 for resident equipment. It defaults to the player detail setting. Compiled face geometry stays at its authored detail.
* `--allow-missing-actors` explicitly permits an absent roster or unsupported actors. It reports omissions and writes the appropriate solo, party or resident format for the actors actually added. An unreadable supplied save, a mismatched local area, missing waypoint or invalid combined geometry still fails conversion.

## Saved party roster

Add `--full-party` to a single-area conversion to capture the saved
hero and up to three active followers in save order. This requires the
current source builds of both the converter and the loader. Existing
1.00–1.04 viewer kits expect earlier formats. Keep these new files in a
separate private directory.

    dao_vita_convert --game "$GAME" --out "$OUT" --resource den200ar_market \
        --waypoint den200wp_from_wonders --full-party --party-save "$PARTY_SAVE" \
        --area-actors 12 --player-lod 2 --resident-lod 3 --max-texture 256 \
        --combat-motions --bc --simplify --packed-collision

Use `--save` instead of `--party-save` for a local save. Without a
waypoint the loader keeps each actor's saved starting point where
possible. Slot 0 is always the hero regardless of the selected portrait.
An unsupported party member, duplicate identity or incompatible walk
cycle fails conversion. With `--full-party`, `--allow-missing-actors`
applies to optional residents only. The same appearance and equipment
restrictions apply as for a single companion.

**DAV v6** holds the roster alone. **DAV v7** also holds residents.
Both retain the first companion descriptor after the room table and
add a 740-byte roster immediately after it. The roster records the
party size, two extra follower descriptors and four equipment
identities. These include both weapon sets and the original object IDs,
so keep the files private. The hero and first follower share a palette
of up to 256 bones. Each subsequent follower and resident uses local
byte indices into its own range of up to 256 bones. The optional
resident table and texture payload follow as before. The loader still
accepts DAV v2 through v5. Omitting `--full-party` keeps the existing
output formats.

## Actors from original area placements

Use `--area-actors 1..12` instead of `--residents` to build the local
roster directly from the campaign ARE and UTC resources. No local save is
needed. For example, this command takes a saved hero and companion into
the Market and chooses four locally placed actors.

    dao_vita_convert --game "$GAME" --out "$OUT" --resource den200ar_market \
        --waypoint den200wp_from_wonders --saved-player --party-save "$PARTY_SAVE" \
        --area-actors 4 --resident-lod 3 --player-lod 2 --max-texture 256 \
        --bc --simplify --packed-collision

The converter orders active placements by conversation availability,
then by distance from the selected arrival. It reads the original feet,
heading, compiled morph, equipment slots, initial weapon set, UTI material
and named idle animation. The per-actor summary gives the source ARE
record and resident index. If one active local creature has the traveling
companion's tag, only the mobile party version appears. A duplicate tag
does not establish identity.

The converter reads fixed bodies and modular heads from the original
appearance and part tables as well as humanoid face morphs. This includes
wolves, skeletons and darkspawn. Humanoids without a morph use their
template's part variations and helmet coverage. An omitted bone on a
reduced rig uses the local palette root, matching
`ObjectNodeMesh::UpdateBonePalette`. The animation reader accepts the
packed 32-, 48- and 64-bit orientation tracks.

A desktop conversion check exercised all 179 distinct area/template
pairs across the forest, ruins, Market, Chantry, City Gates, City Gates
Defend and Palace at detail levels 0, 2 and 3. All 537 generated a mesh,
texture and sampled palette. This checks one placement per template and
area. Scene population, terrain support and rendering are separate tests.

A placement flagged to start dead or
lying down holds the first pose of its own `dieloop` clip. Pass the matching
`world::Area` to the `Scene` constructor to align that pose to supported
ground and omit the upright collision capsule. A viewer without the
placement data still shows the baked pose with upright collision.
Changes to this state, including scripted wake-up, need live animation
and collision updates.

Add `--inactive-actors` to fill unused actor slots with initially inactive
placements. This option requires `--area-actors`. The active roster takes
priority and the same limit of twelve applies to the combined set. Both
sets occupy space in the DAV, the texture cache, animation palettes, mesh
buffers and physics world. Only active characters draw and animate.
Use these files with a campaign scene and the matching area data. An
older viewer without placement data cannot tell which actors to hide.

For one private Forest Clearing conversion at `bed100wp_from_ruins`,
adding the six initially inactive actors to five active residents raised
the DAV from 10,108,192 to 11,319,476 bytes. Both used a saved player
and companion, player LOD 2, resident LOD 3, 256-pixel textures, BC,
mesh simplification and packed collision. A desktop replay with an
8 MiB texture budget measured roughly 1.0 MB more live host heap and
1.2 MB more reserved graphics buffers in the GXM allocator model. These
measurements exclude display buffers, the campaign and Vita runtime.

In campaign scenes `placedResidentFor` matches the original coordinates and
heading before any terrain correction. A saved inactive actor can still
be identified. Ambiguous placement coordinates and headings are excluded.
`Scene::residentFeet` returns a position only for an active, supported
resident. A party member can instead use the follower's current position.
Saved rosters can have moved since placement, so use these matches only
for explicitly converted area rosters.

When staging a transition, an unsupported active placement prevents the
replacement scene from loading. An inactive placement without ground
cannot be activated. For scripted changes, pass resident indices and
active flags in script order to `Scene::canSetResidentsActive` and
`Scene::setResidentsActive`. The final value for each resident wins.
Conflicts with the party or another actor in the resulting set reject
the batch before rendering or collision state changes.

This initial snapshot does not infer script-driven spawning, changes to
equipment or materials after loading, combat activity, speech animation
or the script state of a saved area. Unsupported actor templates are
reported and skipped. With `--allow-missing-actors`, an area with no
supported actors still loads the existing player and party. The viewer
uses the same v4 or v5 limit of twelve independently animated local rigs.

## Repeated campaign actors

For areas containing several copies of the same soldiers, add
`--actor-instances 1..52` to a `--resource` and `--area-actors` command.
The extra limit applies to additional placements of existing rigs.
Each area retains the DAV v4 or v5 limit of twelve resident rigs.

    dao_vita_convert --game "$GAME" --out "$OUT" --resource cli410ar_city_gates_defend \
        --waypoint cli410wp_start --area-actors 12 --actor-instances 52 \
        --inactive-actors --resident-lod 3 --player-lod 2 --max-texture 256 \
        --bc --packed-collision --simplify

Sharing requires identical creature templates, the same initial pose and
no appearance or equipment override in either placement. Repeated actors
share an idle animation clock, mesh, textures and posed vertices. They
have individual headings, lighting, collision bodies, activity and script
identities. [Actor actions](#actor-actions) give each participating
placement its own posed vertices until its action ends.

The converter records the additional placements in the optional ACT1
section of a same-name DPL1 file. Keep this file with the DAV and BIN
even when the area has no doors. The loader checks the original roster
and instance checksums, verifies source and destination records against
the active world and refuses mismatched pairs.

When the ARL supplies a pathfinding grid, `--area-actors` also writes
NAV1 inside DPL1. Keep the DPL file even in an area with a single actor
and no doors. The first resident mesh identifies the required grid. Use
a viewer built with NAV1 support for newly converted areas. Older packs
remain readable and require their original placement data.

NAV1 stores the cell kind and signed ground height from the ARL, with
one four-byte record per horizontal run. The reader indexes the runs
by row without expanding the map. The current limit is 4096 rows by
4096 columns and 4 MiB for all DPL sections combined. This initial
grid supports stationary placement. It omits runtime occupancy counters
and path search graphs.

The tour's actor limit and its residents counter still refer to rigs.
Draw counts include every visible placement. The renderer keeps contact
shadows for the party and nearest visible residents up to the existing
combined limit of 16.

## New Dalish characters

To prepare all the elf heads in the installed `chargenmorphcfg.xml`,
select a private campaign root. The converter writes preview worlds to
`areas` and their three matching scene files to `scenes`.

    dao_vita_convert --game "$GAME" --out "$WORLD" --dalish-avatars \
        --player-lod 2 --max-texture 256 --motion 56 --motion 70

For a smaller selection, replace `--dalish-avatars` with one or more
`--dalish-avatar` options, for example `--dalish-avatar av0em_cps_p01
--dalish-avatar av0ef_cps_p01`. Each key starts with `av0` and ends in
the lower-case preset resource without its `.mop` suffix. Both classes
use the same initial shortbow and armor. Conversion compares the
visible items in both UTCs before sharing their first weapon set.

Add `--alternate-weapons` to convert both equipped sets. This emits
`av1` for warrior presets and `av3` for rogue presets. For example,
`--dalish-avatar av3em_cps_p01 --alternate-weapons` includes the
rogue's starting shortbow and both melee weapons. Newer campaign builds
prefer the class-specific preview when present and still open shared
`av0` scenes. A campaign save retains the original preset name.

Use the same option with `adventure/prepare.py --new-game` to include
both sets for placed creatures and traveling actor previews. The default
resident pose sampling rate in that mode is 10 Hz so that additional
tracks fit the 4 MiB limit for each area. Use `--resident-motion-fps`
to override the rate. Clip lengths and event times retain their authored
precision. Heroes and separately stored travelers are sampled at 30 Hz.

Each preview includes a flat collision platform and a `preview`
waypoint. The campaign can load the avatar from that scene into any
solo waypoint start including areas with placed residents. The preview
platform stays in the preview scene. The campaign retains its own
collision, actor placements, navigation and waypoint. Loading a saved
party together with a new avatar is unsupported.

Conversion uses the original preset's signed mesh deltas, hair, eyes,
skin tints, brow and the Dalish default tattoo. It includes the normal
idle, a gender-selected walk cycle, and combat motions. The existing
BC texture and diffuse lighting path approximates PC facial shading.
This path supports the equipped template sets. Individual face sliders,
facial performance, and equipping items absent from those sets remain
unsupported. Keep all converted scenes and worlds outside the VPK and
source repository.

## Traveling characters

For a recruit who may move between maps, select the creature by its
original ARE record number. The converter finds its template, active
equipment, idle, gait and combat actions without a saved party.

    dao_vita_convert --game "$GAME" --out "$WORLD" \
        --resource "$SOURCE_AREA" --actor-preview "$ARE_RECORD" \
        --player-lod 2 --max-texture 256 --motion 56 --motion 70

The equivalent option on `adventure/prepare.py --new-game` is
`--actor-preview AREA:RECORD`. Each supported actor needs a unique,
portable tag of up to 29 characters. The private scene key is `ta_`
followed by its lower-case tag. Include one source per tag.

An active recruit reuses its existing resident rig on its home map.
Where there is no matching resident, the loader can attach a separate
rig from the selected preview before the shared actor instances.
These operations only affect the scene in memory. Party membership,
object identity, inventory and story progression belong to the
campaign, so adding a preview alone does not recruit that character.

To include a placed speaker outside the normal rig budget, prepare the
same kind of preview for that speaker and supply it as a local encounter.
`placedEncounter` checks the tag and placement for ambiguity and keeps
initially hidden characters under script control. The loader reuses
existing residents and never adds a second copy of a traveling companion.
For an actor with a reused tag or an authored prone pose, choose an
area-local record instead.

    dao_vita_convert --game INSTALL --out WORLD --resource AREA \
        --placed-preview RECORD --player-lod 3 --max-texture 128 \
        --motion 250 --motion 3

Repeat `--placed-preview` in the same command to include other records.
The loader resolves each `ea_<area>_<record>` key in its source area
only. The complete key must fit 32 characters. These actors use the
original placement and activation state. A record with unresolved
stealth or ambiguous coordinates cannot be staged. Two local records
can share one rig when they have the same UTC, initial stance and
byte-identical converted mesh, materials, poses and motion data.
Each instance keeps its own activation state, position and action clock.
Prone rigs carry the original death reaction and final loop.
Supplemental characters share the scene's total budget of 64 actor placements, 2,048
bones, 512 motion tracks, 16 MiB of motion data and the configured texture pool.
Each individual DPL still has a limit of 256 tracks and 4 MiB.

## Actor actions

For large casts, `--resident-motion-fps 15` with `--area-actors` or `--placed-preview` samples
placed actors' action poses at 15 Hz. The default is 30 and the supported
range is 10 through 30. This can keep the action tracks within the
4 MiB DPL file limit. Playback interpolates the sparser poses over the
original duration. Event timestamps, player motion, resident idle loops,
movement commands and simulation ticks are unchanged. Fast actions can
lose visual detail at lower rates. The campaign packer applies this rate
to local previews as well as the base area. Travellers from `--actor-preview`
stay at their own rate so recruiting one does not reduce party motion quality.

Add `--combat-motions` to a `--resource` conversion to include a full-body
attack and heavy hit reaction where the actor's animation trees provide
them. Weapon class and equipped hand slots select the weapon tree. The
appearance's combat and normal trees provide further clips. The converter
uses `attk_v1` for a melee attack and `hvydam` for the hit. On a launcher
tree with both `fire` and `aim`, it also resolves `aimloop` and
`withdraw`. The load and release markers stay on their respective clips.
Staff trees keep the melee strike and a separate `fire` row with both
projectile markers. They recover with `withdraw` and have no bow aim loop.
A weapon on a sheath socket moves to its equipped hand socket during
combat. Motion-enabled conversions carry the selected body detail level
on the first mesh, including when the model falls back to full detail.

    dao_vita_convert --game "$GAME" --out "$OUT" --resource bed100ar_forest_clearing \
        --waypoint bed100wp_from_ruins --saved-player --party-save "$PARTY_SAVE" \
        --area-actors 12 --actor-instances 52 --inactive-actors --resident-lod 3 \
        --player-lod 2 --max-texture 256 --bc --packed-collision --simplify \
        --combat-motions --motion 606

Repeat `--motion` up to 16 times to select additional full-body actions
by `anim_base` or `anim_combat` row, ANB node name or ANI resource name.
For example, row 606 requests `ambgreetingwave`. Each rig resolves its own
file. Check availability with [Scene](../area/README.md#playing-actor-actions)
before relying on a particular clip. A missing tree entry, prone starting
pose or partial overlay without root translation and rotation omits that
action. If no requested clip can be packed, conversion fails.

Use `--actor-motion RECORD:ROW` for actions specific to a placed creature.
The campaign preparation script accepts `--actor-motion AREA:RECORD:ROW`
and applies each request to both the area's resident models and its
additional actor previews. Repeat for the entry, loop and exit rows that
an action needs. For example, `--actor-motion bed200ar_dalish_camp:120:624`
selects the first relaxation clip on the halla model. Placements of the
same template share the union of selected rows. Permanently dead poses
stay unchanged. This avoids adding an extra clip to every character in
the scene. Each area accepts up to 64 records and 32 extra rows per record.

### Paired actions

`--paired-motions` requests the creature deathblow attacks and responses,
Overwhelm entry, loop and exit tracks, and the recovery animation on the
selected hero or preview. `--paired-actor RECORD` selects a placed actor
for the same treatment. A shared rig covers all its placements. These
options look up each model's own nodes in the installed animation tables.
Some creatures have only a subset of these clips.

Use `--sync-appearance APR` for each partner whose appearance can supply
a different clip. APR is the partner's `apr_base` row. The converter
reads its sync tree and adds only the overrides that replace an existing
paired node on the receiving rig. For example, the same elf can react
differently to a wolf and a large bear.

Add these options to a new Dalish campaign prepared with `prepare.py` and
the relevant traveling previews. In this example Tamlen's placement and
the common wolf rig in the forest receive the extra tracks alongside the
heroes and traveling actors.

    --paired-motions --sync-appearance 49 --sync-appearance 68 \
    --paired-actor bed100ar_forest_clearing:27 \
    --paired-actor bed100ar_forest_clearing:62

The campaign script accepts `AREA:RECORD` and forwards each record to its
own area. Include the source of each traveling actor in `--actor-preview`.
Area placements and their traveling previews have separate pose data.
Their converters enforce a 4 MiB DPL limit per file. The scene combines
up to 512 motion tracks and 16 MiB of motion data. New campaigns cap paired
poses at 15 Hz to accommodate multiple party members. Use
`--paired-motion-fps 10..30` to change this cap. Lower resident rates
still apply. The converter retains the original clip duration and event
times at every pose rate.

Add `--motion 56 --motion 70` to include forward walk and run cycles for
[moving residents](../area/README.md#moving-campaign-residents).
With `--combat-motions` the appearance's combat movement tree takes
precedence over its exploration movement tree. Without that flag the
exploration tree takes precedence. The request also adds available
cycles to party rigs for explicit playback. Normal party walking uses
the existing distance-based cycle. No changes to the file format are
required, and packs without the extra cycles remain usable.

The optional MOT1 section in DPL1 stores up to 256 tracks. Each track
has an original duration, identifiers and a sequence of rig-local skin
matrices at about 30 Hz, including the end pose. Separate per-track
scales quantize linear and translation terms to signed 16-bit values.
Each bone sample occupies 24 bytes. If a matching EVT exists, its records
retain the original double-precision times, numeric types and targets,
and text values in source order. The 4 MiB DPL limit includes NAV1,
ACT1 and any doors. Keep the new DPL with its matching DAV. The reader
checks the palette checksum, rig bindings, names, event and sample ranges.

## Doors from original area placements

Add `--placeables` to a `--resource` conversion to include supported doors.
Keep the matching collision, scene and placement files in the same private
directory. The viewer loads the placement data for marked meshes only.
Use an empty target directory when preparing a replacement set.

    dao_vita_convert --game "$GAME" --out "$OUT" --resource bed110ar_elven_ruins \
        --waypoint bed110wp_from_forest --placeables --max-texture 256 \
        --bc --packed-collision --simplify

The original appearance table selects the mesh hierarchy, animation
tree and state transitions. Each rendered record retains its original
position, heading, activity, state and local interaction points. The DAV
contains the meshes and instances. A matching DPL1 file under the same
basename holds the original record numbers, shared poses, rigid animation
samples, use points and collision boxes. A checksum over the instance
table prevents pairing it with another scene. This file is limited to
4 MiB and is omitted when an area has no supported doors.

The converter reports skipped models, which can include invisible
transition markers. The runtime projects use points onto supported
terrain. Closed doors can block both rays and movement. Opening removes
the blocker at the simulation boundary and plays the visual transition
at its original duration. A proposed closure overlapping a standing
actor rejects that batch of placement changes. A doorway against a solid
wall still needs its campaign area transition. The viewer alone cannot
run that script. Other placeable types and non-box door shapes are
outside this option.

## Confirming the original material winding

Add `--material-culling` to check static scenery against the installed
game's material settings. The converter follows the model's MAO material
and default semantic to the matching MAT XML passes, then reads each
pass's STA XML device state. The mesh stays single sided only when all
applicable passes agree on a discarded winding, use opaque depth writes
with less-or-equal testing, disable alpha testing and blending, and
agree with the geometry's winding. An unavailable or ambiguous pass
chain leaves both sides visible. Missing geometry normals and mixed
windings still disable culling.

The check runs after the existing scenery sort so it preserves draw
order. It uses the existing DAV `twoSided` bit, including on v5. It adds
no runtime XML reads or material tables. Pair this option with
[`DAO_GXM_CULL_STATIC`](../area/gxm/README.md#optional-single-sided-scenery)
on the Vita. Without that renderer option the device continues drawing
both sides. A correctly culled open roof or decoration can look different
from a two-sided reference even with the same textures and camera.

## Detail and compatibility

- `--bc` selects BC1 for opaque textures and BC3 for cutouts. By default the converter writes RGBA8. Each mip chain is tightly packed in linear block or row order. The handheld performs the GPU layout conversion.
- `--max-texture` accepts powers of two from 64 through 2048. It controls the longest texture side and the resolution of each combined terrain tile. The automatic setting adjusts to scene size. If the 56 MiB texture budget is exceeded, use `--bc` or choose a smaller limit.
- `--player-lod` selects an authored elf equipment model. Detail 0, the default, has 11,630 skinned vertices in the tested installation. Detail 2 uses 4,397 vertices and detail 3 uses 1,631. `--static` omits the player. The converter uses the game's MMH hierarchy, MSH skin weights, and animation tracks from `mov.pausewalkf.ani` and `mov.walkf.ani`. Frame zero stores the standing pose. The remaining frames loop a forward walk.
- `--simplify` batches small static parts by material and spatial cell, moves authored tree billboard transitions closer, and builds a lower-detail version of suitable dense surfaces for distant views. Near and distant draws share a switching distance. Texture seams retain distinct attributes and open boundaries stay fixed. These changes trade some extra storage for fewer visible draws and triangles. They can change foliage blending, shading and distant silhouettes. Collision stays identical.
- Indoor rooms use the campaign's visibility lists, including each room itself. The collision room ID selects the visibility mask at runtime. Outdoor chunks use distance and view culling.

The converter uses the current portable scene reader. It processes base campaign archives and official patches. DLC, user overrides, scripts, full material effects, particles, wind animation, ambient audio and cinematics are outside this conversion. The default build omits non-party characters and dynamic placeables. Terrain layers share one repeat rate and a baked texture. Other supported light maps contribute an average per-placement tint. The default player uses a fixed elf armor set with a full helmet so a character save is optional.

On the tested installation, the reader loaded 43 rooms and 1,212 vegetation placements in Forest Clearing, 7 rooms in Elven Ruins and 111 rooms with 468 vegetation placements in Denerim Market. It skipped 8, 160 and 55 entries respectively with missing or unsupported drawable parts. A partial tree cache can raise the skipped count. For example, the earlier 47-model cache omitted all 468 Denerim vegetation placements. The full cache from the tested installation contains 70 models. The summary's mesh and triangle counts describe stored geometry, including any alternative detail levels. Visible frame counts depend on the camera and room.
