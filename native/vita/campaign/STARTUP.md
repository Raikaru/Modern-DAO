# Staged new-game startup

Use [the worksheet replay](WORKSHEETS.md) with the complete set of
private packs and converted area records. It runs the isolated handlers
and also replays a fresh game as one transaction.

```cpp
#include "campaign/startup.h"

// ctx supplies the unique module ID, map and pin lookups, settings,
// plots, bank, worksheets, and any recorded time or random inputs.
auto startup = dao::vita::campaign::startNewGame(definition, ctx);
auto travel = existingTravel;
for (auto &event : startup.events)
    travel.apply(event.effects.map, {});
```

The host must validate all requests before committing the resulting
state. Keep the new module, hostility, linked minimaps and shared
character stage from `startup`. Advance the host RNG only by
`startup.randomConsumed`. Local writes, group changes and minimap links
in the event records have already been applied to that result. The host
still owns user interface, cutscene and preload requests, additional
signals, the travel state shown above, and the rendering of the area.
When a dispatch fails no result is returned. Lookup callbacks must be
read-only.

## Ordering

[CCModule::Load](../../../source/src/World/CCModule.cpp) queues load
and start before executing character-stage selection immediately.
The portable adapter instantiates a new module ID with its authored
locals. It runs the three handlers in delivery order with writes and
consumed random words visible to later handlers. The active world must
be empty. Do not call the new-game helper for a saved session.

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

The private base-game replay used default settings and no actor or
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
