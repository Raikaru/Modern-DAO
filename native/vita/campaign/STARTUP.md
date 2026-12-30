# Staged new-game startup

Build a fresh catalog and plots directly from the installation. The
empty DVI5 and DVP1 contain only installed rules. They have no save
slots, character records, or saved plot overrides.

```sh
"$BIN/dao_item_collect" "$GAME" "$WORK/rules.dvi" --new-game
"$BIN/dao_plot_collect" "$GAME" "$WORK/rules.dvp"
"$BIN/dao_module_collect" "$GAME" "$GAME/modules/single player/singleplayer.cif" "$WORK/rules.dvm"
```

Use [the worksheet replay](WORKSHEETS.md) to check the three module
handlers in isolation without creating a character. The interactive
path also needs a callback to bind the new hero.

```cpp
#include "campaign/startup.h"

// ctx supplies the unique module ID, map and pin lookups, settings,
// plots, bank, worksheets, and any recorded time or random inputs.
auto startup = dao::vita::campaign::startNewGame(definition, ctx, playerId, bindHero);
auto travel = existingTravel;
for (auto &event : startup.events)
    travel.apply(event.effects.map, {});
```

The host must validate all requests before committing the resulting
state. Keep the new module, hostility, plots, linked minimaps and shared
character stage from `startup`. Advance the host RNG only by
`startup.randomConsumed`. Locals, plot writes, group changes and minimap links
in the event records have already been applied to that result. The host
still owns user interface, cutscene and preload requests, additional
signals, the travel state shown above, and the rendering of the area.
When a dispatch fails no result is returned. Lookup callbacks must be
read-only.

## Ordering

[CCModule::Load](../../../source/src/World/CCModule.cpp) queues load
and start before executing character-stage selection immediately.
The portable adapter instantiates a new module ID with its authored
locals. Start with an empty world. After event 63 the loading controller
creates a party and loads `default_player.utc`. The `bindHero(AreaContext &)`
callback supplies this fresh player before the regular event queue runs.
Supply actor, inventory, property and lookup services with a lifetime
covering the full transaction. Keep `area.id` invalid during this step.
The event order is 63, 20, 19 and 8. The last event uses the player ID as
source, the module as recipient and the hero as creator. The separate
two-argument diagnostic overload only runs 63, 20 and 19.

For normal playback call `definition.finishCutscene(ctx, resource)` at
the end of a requested scene and commit the returned effects. To use the
engine's headless path set `ctx.skipCutscenes = true` instead. In that
mode `LOADCUTSCENE` runs the CUT completion script synchronously with
an invalid self object and records the skipped resource. Module events
bind the lookup automatically. For other handlers call
`definition.bindCutscenes(ctx)`. Legacy DVMs remain readable but lack
the completion metadata.

The creation request contains the target actor, mode and import flag.
Send character-generation events with `creationEvent`. This helper
places the hero in object slot zero and uses the module as both sender
and recipient, following `GUICharGen` and `GUICharGenBase`.

Bind a `CreationState` holding the initial actor and inventory and set
its `package` from the initial UTC. This field differs from PackageAI.
Set `ctx.creationTemplate` and `ctx.creationItem` to materialize the
requested UTC or UTI using a transaction-local ID cursor. Resource
arguments exclude their file extension. Call `state.bind(ctx)` once
the state is at a stable address. A dispatch copies the state on first
write. Later commands in that dispatch already see the changed actor,
equipment, quickslots and tactics. Apply `state.apply(effects)` once
on successful completion. This consumes the creation state, inventory
changes and level flags. The host separately commits property, plot,
local, event and other effects and advances its ID cursor. Discard the
transaction if any step fails.

For a complete manual selection, deliver 44, 54, 46, 47, 55, 48, 49,
then 50 for each attribute adjustment and 51 for every purchased skill
and talent. Event 59 takes `{0,2}` for a manually allocated new hero.
The second argument of 1 spends the preset attribute points again.
Deliver the resulting queued module event through the usual scheduler.
The script chooses the area and waypoint. Keep the returned transition
and all script writes, including changes to plot flags.

The shared stage uses the command-supplied area and party worksheet
or the original defaults in
[SharedCharacterStage](../../../source/src/GUI/SharedCharacterStage.cpp).
The caller can load its area record with
`world::Area::read(directory, startup.stage.area)`. A separate
[party placement adapter](PARTY.md) reads the stage's waypoint records.

[GroupHostility](../../../source/src/AI/GroupHostility.cpp) stores
symmetric relationships for distinct groups. Multiple assignments
within a dispatch see each other. Only changes request a perception
refresh. Later gameplay commits can use `Hostility::apply` with
`effects.groupChanges`. The AI host must still refresh perception
for each affected pair in order. Object hostility queries also
need the live actors' group and override flags. An absent binding
fails the query.

`exploredMap` follows [CCArea](../../../source/src/World/CCArea.cpp)
and [ExploredAreaMap](../../../source/src/GUI/ExploredAreaMap.cpp).
It combines the stored exploration bitset with directly linked areas,
in either direction, skipping missing or different-sized entries.

## Measured checks

The initial base-game diagnostic used default settings and no actor or
loaded gameplay area. The same module instance processed each event.

| Event | VM instructions | Engine commands | Local writes | Other results |
| --- | ---: | ---: | ---: | --- |
| 63, character stage | 341 | 8 | 0 | Selected stage with 14 world records and 12 party worksheet rows |
| 20, module load | 1,192 | 137 | 10 | Two hostile pairs and 21 minimap links |
| 19, module start | 793 | 82 | 5 | Primary map selected, one cutscene and one character creation preload |

All three handlers finished without additional queued signals in
this replay. The primary map was selected with its UI initially closed.
The test confirmed the cutscene resource exists. It did not render a
cutscene, create a character, simulate combat or enter a playable area.
The numbers are interpreter work counts, independent of GPU speed.

A separate fresh x86-64 host probe used the zero-snapshot catalog
and plots, the original default player and no gameplay area. Both
the inline skip and the deferred completion of `game_intro.cut`
ran `gen00cs_cutscene_end`. The inline module start took 1,625
instructions and 178 commands. The deferred start used 793 instructions
and 82 commands, followed by 832 instructions and 96 commands in the
completion handler. Both routes wrote one plot and requested new
character creation for the hero with import disabled. The player entry
event completed in 157 instructions and eight commands. These checks
cover scripting, with no movie playback or device timing measurements.

An x86-64 host run with the installed character templates exercised
both Dalish classes and genders, including a second rogue pass using
deferred intro completion. All five runs reached the requested Forest
waypoint through the module's queued event 1027. The manual event 59
used 3,516 instructions and 302 commands for the warrior and 4,851
instructions and 430 commands for the rogue. Both produced nine learned
abilities, 16 item records, three quickslots, two tactic rows and a bag
capacity of 70 with the tested allocations. The actor properties,
abilities, item resources and counts agreed with the independent rules
calculation. The script VM supplied the actual quickslot placement.
These checks end at the transition request. The creation adapter handles
the initial party's single-item recipe grants, immediate inventory
destruction and character equipment swaps. Delayed object destruction,
general item generation, passive-effect simulation and GUI notifications
remain outside this adapter.

## Arrival and plot rewards

The world collector can include installed UTI item definitions in its
private DVA1. Pass the worksheet pack after the destination path.

```sh
"$BIN/dao_interaction_collect" "$GAME" "$WORLD/areas" "$WORK/rules.dva" "$WORLD/rules.dvg"
```

Run this against the area collector output before adding avatar and
traveler previews. Each input `.daw` must correspond to an installed
`.are`. A current conversion also carries optional `POP1` text for
placeables. The placement can override its template's `LocPopupText`.
The host resolves the stored string reference through the active talk
tables, yielding an empty prompt for a missing translation. Old DVA1
files remain readable and contain no such prompts.

Use `rules.bindItems(ctx)` and supply `ctx.allocateItem(ordinal)`.
This callback looks up free live IDs from a stable view of the current
world, starting at ordinal zero. No ID is reserved by the lookup. On
successful commit register the IDs in `effects.inventoryChanges.addedItems()`
and `effects.templateInventoryChanges.addedItems()` from the corresponding
updated inventories. The two lists exclude items consumed by merging or
removed by a later command in the same event. Older packs still load.
An unbound catalog stops the grant transaction, while a resource absent
from a bound complete catalog returns the invalid object ID. Script
grants respect the original capacity override, grouping, stack limits,
plot inventory and recipient event 6. Currency and party item abilities
need additional handlers.

Place the controlled actor at the resolved waypoint. Queue the
`areaArrival` entry event on placement, deliver the special event
synchronously, queue preExit and drain the pending signals. Update
objects and drain their events. Queue postExit after rooms and travel
are ready. The area uses the controlled actor as creator of all four
events. Exiting a trigger uses a separate trigger signal.

The x86-64 host test reached event 38 and the opening conversation.
It stopped at the first four-way choice without input. A repeat with
explicit test inputs selected the first offered option at five choice
points. The original plot script requested its quest item, which went
into the party plot inventory. The conversation finished and queued
events 39 and 6 completed. This verifies that particular input path.
Other replies can invoke scripted deaths. The start trigger tests
for exit before hiring a follower.

## Independent area and party tests

On the x86-64 host, new games with both Dalish classes and genders
reached the original follower recruitment signal after the opening
conversation and trigger exit. The hero and Tamlen each had a ranged
weapon selected in these runs. The ability condition checks used
their worn equipment, including the selected weapon set. The scripts
also granted their passive abilities and updated tactics and quickslots.

A separate host probe ran the installed creature spawn handlers for
12 Forest, 48 Ruins, 33 Camp and 96 Ostagar placements. The Camp and
Ostagar arrival probes loaded their respective areas independently.
The Ostagar probe completed the first Cailan and Duncan dialogues,
area post-entry event 39 and the posted object event 1058.

The Camp probe started a newly created warrior at `bed200wp_pc_camp`
with no saved plot state. It chose the first offered response on each
of 35 prompts during the Fenarel and Keeper conversations. The
following branches used zero-based response indices and excluded
automatic continuations.

| Conversations after the opening | Response indices | Active actors on departure |
| --- | --- | --- |
| Merrill | 4 | Hero and Merrill |
| Fenarel, Keeper, Merrill | 0 and 3, then 0, then 5 | Hero, Fenarel and Merrill |

Both branches ran the recruited actors' event 1028 and requested
`bed100ar_forest_clearing` at `bed100wp_after_camp`. Keeper flag 1
was set before recruiting Merrill in the second branch. Dialogue
options can change with earlier choices. The probe selected active
conversation partners directly. It did not walk to them or perform
the requested area transfer. These independent script tests leave
continuous campaign travel and hardware performance to the controller
replays.

The [Dalish return route](DALISH_ROUTE.md) lists the authored
triggers and dialogue branches to check in a continuous replay.
