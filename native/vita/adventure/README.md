# Campaign gameplay on Vita

The campaign build shares the [area renderer](../area/README.md), Box3D,
[world records](../world/area.h) and [script VM](../campaign/INTERACTIONS.md).
It reads a private conversion of an installed game. Start a Dalish hero
from the creation screen or import a saved party during conversion.
The separate three-scene explorer still works without that conversion.

## Build and convert

Use a fresh build directory and the normal
[VitaSDK flags](../area/README.md#build-the-vpk). Add
`-DDAO_AREA_CAMPAIGN=ON`. DAO Trail is the name of the Vita program.
Campaign mode loads converted Dragon Age areas, scripts and character templates.
The interactive title and the USB QA target
are separate. Never put game data in either VPK.

On a little-endian desktop, build the
[converters](../convert/README.md) from `native/vita/convert`, the
collectors from `native/vita/campaign`, and the area project with
`-DDAO_AREA_CAMPAIGN=ON -DBUILD_TESTING=ON`. The desktop check below
uses the directory containing `dao_route_test`. The three build paths
must point to the directories containing the corresponding executables.
Use the same source revision for all tools and the handheld.

Create a plain text file outside the repository listing one area and
arrival waypoint per line. The first line sets the initial spawn.
The converter retains world descriptors for other areas so that scripts
can resolve their references. Only listed scenes have render data.

## New Dalish game

Build the [creation tools](../creation/README.md) on the same desktop.
Set `CREATION` to the directory containing `dao_creation_collect`.
See [packing characters](ACTOR_PACKS.md) for actor placement, placeholder
conversion and the extended route [through the Ostagar gate](../campaign/DALISH_ROUTE.md#through-the-ostagar-gate).

Use the following four lines for the private route file. The script
chooses the starting area and waypoint. Listing subsequent areas makes
their data available to the loader. It grants no travel or plot state.

```text
bed100ar_forest_clearing bed100wp_start
bed110ar_elven_ruins bed110wp_from_forest
bed200ar_dalish_camp bed200wp_from_forest
pre100ar_kings_camp prelude_start
```

```sh
python3 native/vita/adventure/prepare.py \
    --new-game --game "$GAME" --converter "$CONVERTER" --scripts "$SCRIPTS" \
    --creation "$CREATION" --route "$ROUTE_LIST" --output "$OUT" --host "$HOST" \
    --resident-motion-fps 14 --max-texture 256 \
    --actor-preview bed100ar_forest_clearing:27 \
    --actor-preview bed200ar_dalish_camp:5 --actor-preview bed200ar_dalish_camp:105 \
    --actor-preview pre100ar_kings_camp:68 --actor-preview pre100ar_kings_camp:231 \
    --actor-preview pre100ar_kings_camp:300
```

These record numbers select the actors to convert from the tested base
game installation. Check the records again after changing the installation
or loading mods. The conversion includes starting presets, item definitions,
placed equipment, movement and combat motions. The runtime still depends on
the original event handlers to decide when to show or recruit each actor.

Set `-DDAO_AREA_ORIGIN="$OUT"` in the desktop area build to exercise
male and female warriors and rogues. The acceptance path navigates
the menu, previews the model, chooses recommended attributes and abilities,
and submits the choices to the character scripts. It checks that no
automatic second allocation occurs. The first conversation holds the last
area event until the dialogue completes. See the [physical results](../../../evidence/vita/dalish-origin.md).

## Import a saved party

```text
bed100ar_forest_clearing bed100wp_from_ruins
bed110ar_elven_ruins bed110wp_from_forest
```

Run from the repository root with private input paths and a fresh output
directory. See `prepare.py --help` for the quality and population options.

```sh
python3 native/vita/adventure/prepare.py \
    --game "$GAME" --save "$SAVE" --converter "$CONVERTER" --scripts "$SCRIPTS" \
    --route "$ROUTE_LIST" --output "$OUT" --host "$HOST" --test-doors \
    --saved-player --with-companion --area-actors 12 --inactive-actors \
    --resident-lod 3 --placeables --effects --inventory
```

Use `--test-doors` only for a pair of walkable reciprocal entrances.
The forest and ruins above form the current test pair. When reporting
conversion failures, include the area and model identifiers. Use
`--allow-missing-actors` during development to keep processing a scene
when only some of the requested characters can be converted. Missing
models still count against scene coverage.

Use `--actor-instances` with `--area-actors` to place additional residents
who share a rig. These characters keep their own placement, collision
and activation state. Each scene still needs to pass collision checks.

Repeat `--save` to package multiple snapshots in a fixed order. Use
`--snapshot` to select a zero-based index. A conversion selects the
player appearance once. Rebuild the scenes to select different art.
The four `--state` words seed the gameplay random stream for a repeatable
test. They do not recover a save's original RNG state.

## Private data

The interactive root is `ux0:data/dao-area/campaign`. The
[USB QA program](../companion/Stock-USB.md) uses its own verified cache.
Both layouts open the same files. Keep all extracted data, saves and
rendered images private.

| Relative name | Contents |
| --- | --- |
| `start.txt` | Area, waypoint, snapshot, four random words and optional placed-actor flag |
| `areas/<resource>.daw` | Authored placements, variables and triggers |
| `scenes/<resource>.dav` and `.bin` | Meshes, poses, textures and Box3D data |
| `scenes/<resource>.dpl` | Optional animated placeables and collision states |
| `rules.dvi`, `rules.dvo`, `rules.dve` | Party catalog, either new-game templates or saved objects, optional saved effects |
| `rules.dva`, `rules.dvm`, `rules.dvp` | Action rules and item templates, module, maps and plots |
| `rules.dvs`, `rules.dvg`, `rules.dvc` | Script bank, worksheets and conversations |
| `core.tlk`, `campaign.tlk` | Localized strings |

An absent start file leaves the interactive app in explorer mode.

## Local campaign saves

Press Start and then R to highlight **Save game** on the second page.
For **Load game**, press Start, R, then Down. Press Cross to open the
slot list. Slot 0 holds script-requested autosaves. Slots 1 through 7
are manual. An overwrite requires confirmation and keeps one earlier
generation. Choose **Load previous save** to return to that generation
when it is compatible. Highlight a slot to see the first name and the
last area entered successfully. The picker shortens long names, displays
area resource names as words, and labels imports without a name as
**Imported**. A failed area transition keeps the earlier location.
If a save is interrupted, the picker shows the verified backup's details
when one is available.

With saves present, the startup list shows **Start campaign**, the
autosave and the manual slots. Use Down and Cross to choose a slot.
Confirming a new campaign warns about future autosaves. Circle backs
out of a confirmation and keeps the selected row. If a load fails,
dismiss the error to retry the same slot or choose another one.
The interactive title uses `ux0:data/dao-area/saves`. The QA title has
its own test directory.

Local saves preserve the character choices and external actions. After
travel a new campaign can also save an [area checkpoint](../checkpoint/README.md#optional-area-checkpoints).
Loading verifies the destination, replays later actions and checks the
final game state. If the image is missing or fails verification, loading
replays the entire journal instead. Each journal is limited to one
million ticks and a 4 MiB file. A stopped recording leaves the previous
saves in place. Keep the matching application and converted data with the
saves. This format does not write to or replace PC saves.

For a private QA run, configure `DAO_AREA_QA_ORIGIN_INPUT` with a local
controller recording. Each line holds two stick axes in thousandths and
a zero or one for Cross, a single menu button or `attack` for R + Cross.
See `encode_route.py`.
The recording is compiled into that QA title only. Clear this option
before building a normal application. Both extended checks require a new
game, a recruited party member, a story autosave and a successful reload
from each slot. The travel check (version 7) requires an area transition.
Including `attack` selects the encounter check (version 8). It can end
in the starting area and requires enemy attacks, a hostile death event,
XP gain and a living hero back in exploration. Check the area count and
expected enemy count separately for each route. Both render selected
frames and cannot measure gameplay frame rate.

For longer encounters use `DAO_AREA_QA_JOURNEY=save` (version 9) to
finish a recording and write slot 1. Two separate launches with
`DAO_AREA_QA_JOURNEY=manual` and `DAO_AREA_QA_JOURNEY=automatic`
read slot 1 and the most recent story autosave. A version 10 report
uses full replay. Version 12 also reports how many simulation ticks
were restored from a verified area checkpoint and how many ran again. Both
require the same private campaign pack and controller recording. Each
restore verifies its stored state before accepting input. Use a
separate private save directory for QA. Leave the option at `full` for
the single-launch test.

Update, 2026-12-31: the `manual` and `automatic` loads each passed once on
hardware with both the main stack size and progress-file fixes
in place, at the default optimisation. The cause of the earlier
freeze is not established and one pass each does not show it is reliable.

Earlier problem, seen on hardware on 2026-12-30: the `manual` and `automatic`
loads of the Dalish entrance save never finish, so neither passes. Replaying
from the arrival image stops while restoring or entering the second area,
and not always at the same step. Full replay (image skipped) stops after
progress 87, about 3584 of 3916 events. A single launch that plays and saves
the same route passes. No crash dump was found. Ruled out as the sole cause:
skipping the scene upload, progress-page drawing, the main stack size and the
progress-file race. A diagnostic second thread never reported, even in a
control run with a deliberate stall, so whether the process survives is unknown.

The same save and `manual` load pass on a desktop with the same release and
recording: x86-64 with AddressSanitizer and UBSan, x86-64 under Valgrind (no
errors), and 32-bit ARM under QEMU. Peak resident memory there is about 100 MB.
A Vita build at `-O1` also fails, stopping at progress 10.

Use `DAO_AREA_QA_JOURNEY=stage` for a long origin with a solo ending.
Version 11 requires evidence that a companion joined and subsequently
departed when the final party contains only the player. It also records
the destination checksum, saved area time and motion fallbacks. The
first launch takes the input file up to a selected save point. Subsequent
launches take a longer recording beginning with exactly those controls,
with `DAO_AREA_QA_PREFIX` set to the previous file. The build rejects a
different prefix. The app checks the manual slot against every previous
input, restores that state and executes the new controls. A mismatch
stops the run. Use `check.py --continuation` with the previous report
and request plans in the same way as a cold restore. Distance and
companion steps cover the new segment. Tick and button counts cover
the full recording. Clear both private input paths for a normal build.

After validating each signed result with `trail-results`, pair each read
with its writer. This also checks the release, controller checksum,
journal length and manual state digest across separate launches.

```sh
python3 native/vita/adventure/check.py --source vita \
    --saved "$WRITE_REPORT" --saved-requests "$WRITE_PLANS" \
    --requests "$READ_PLANS" "$READ_REPORT"
```

## Controls

| Input | Action |
| --- | --- |
| Left and right sticks | Move and look |
| L or R | Zoom, or change page in a panel |
| Cross | Use an object or talk to a visible character in reach, confirm a choice |
| L + Cross | Issue the explorer's companion order |
| R + Cross | Attack the current visible enemy, or the nearest visible enemy if the old target is gone |
| Start | Pause and inspect party, map, controls and inventory, attack, save or load |
| Up or Down | Navigate a panel. Outside panels these buttons do nothing in campaign play |
| Circle | Go back. Hold outside a panel to exit |
| Left or Right | Cycle internal resolution |
| Square or L + Square | Change telemetry, or switch display rate |
| Select | Confirm leaving for the explorer. Cycle past Market to start a new session |
| Triangle | Confirm leaving for linked mode |

Interaction first checks range and visibility. A placeable action is
validated again on arrival before running the original script. Travel
requires a script decision and a converted destination. The loader
retains the active world while it checks the destination and Box3D
spawn. Missing data or a blocked spawn leaves the previous area and
random stream intact. GPU allocation failure can still require a reload.

## Testing and limits

Configure the desktop area build with `-DDAO_AREA_ROUTE="$OUT"` to include
the private round-trip, menu and failed-transition tests in CTest.
The route observer checks scene and UI submissions on the CPU.
The physical USB tests separately exercise GXM, storage, application
memory and presentation. The simulation advances at 30 Hz while
presentation can target 60 Hz.

For [physical USB jobs](../companion/Stock-USB.md#campaign-data-on-an-existing-station),
verify the job with `trail-results` first and supply `-plans "$PLANS"`.
Run these checks from the repository root. Pass the matching private
conversion, plans and results for one batch. Use the individual check
file for each travel test and the tour files for a single starting area.

```sh
python3 native/vita/adventure/check.py --source vita --requests "$PLANS" "$CHECK_CSV"
python3 native/vita/area/pace/report.py --source vita --requests "$PLANS" \
    --packs "$OUT" --export "$PRIVATE_CSV" "$RESULTS"/*-campaign-tour.csv
```

The [physical campaign baseline](../../../evidence/vita/trail-104-campaign.md)
reports the first scripted round trips and paired walks. A dialogue
that pauses movement invalidates an uninterrupted walking trial. Check
its panel and script effects separately.

### Combat recording

The optional [party survival checks](SURVIVAL.md) replay private new-game
inputs on the host to verify incapacitation, paralysis and defeat recovery.

Include the original party equipment, effects, placed actors and motion
tracks in a private conversion. The Dalish bow test uses these extra
options alongside the regular scene options.

```sh
--saved-player --saved-position --with-companion --inventory --effects \
--area-actors 12 --combat-motions --motion 56 --motion 70 \
--motion 100 --motion 101 --motion 108 --motion 109 --motion 110 \
--motion 111 --motion 177 --motion 178
```

Run `"$HOST/dao_record_encounter" "$OUT" "$PRIVATE/encounter.input"`.
The host finds an approach with the scene's collision capsule, records
stick values and chooses a target through the pause menu. It requires
hostile movement, impacts on both sides, health loss and no deferred
orders. Its input file stays outside the source tree.

Set `DAO_AREA_QA_ENCOUNTER` to this recording when configuring a private
campaign QA build for the same content. A campaign check walks the
recording, issues one order, then observes 900 simulation ticks with
sparse draws. A photo starts at the same attack and advances by the
requested input sequence. A version 3 check measures combat correctness.
It cannot demonstrate uninterrupted FPS, encounter victory or completion
of the origin. Clear the CMake option for regular travel checks.

The scope includes selected trigger handlers, scheduled events, dialogue
turns and reply choices, map, party and inventory views, and travel through supported
scripted entrances. The picker can confirm the current group. It cannot
yet rebuild an arbitrary formation. Full combat, autonomous AI, tutorial
actions, cutscenes, equipment changes, audio and PC save export remain
incomplete. Unsupported commands are reported as limitations. A loaded
scene or a successful interaction alone does not establish campaign
playability or sustained frame rate.


## Quest journal

When the plot pack carries quest text, the pause menu ends with `Journal`.
It lists open quests and then completed ones, and Cross shows the current
text. Entries follow flag changes in the order they happen, as the original
`PlotManager` and `Journal` do, and are kept in area saves. A pack collected
before the quest section existed shows no journal. Quest alerts, the active
quest, map destinations, codex entries and quest group headings are not
implemented. Empty journal strings are ignored, as in the original. A desktop
save and load with stand-in text passed, and the Ruins route's flags replayed
against the installed English text give the expected entries. It has not run
in the game with real quest data, or on a Vita.
