# Party snapshots and shared character stage

The item collector now writes DVI3. Use the commands in the
[script guide](README.md) with a new private output path. DVI1 and
DVI2 still decode. Those older files lack inactive followers, the saved
leader and controlled IDs, and group relationships.

## Binding a live context

```cpp
#include "campaign/party.h"
#include "campaign/stage.h"

// Initialize once when restoring this snapshot.
auto groups = snapshot.hostility;

// Before each dispatch, borrow the current state.
ctx.hostility = &groups;
bindParty(ctx, snapshot, lookupNpcGroup);
```

Keep the snapshot alive across all these calls. The optional fallback
lookup supplies `GroupMember` for NPCs outside the pool. The caller
retains ownership of live group changes and should call
`groups.apply(effects.groupChanges)` when committing an event. The
snapshot's group state is the fallback when no live state is bound.
`bindParty` sets the active object list, pool, leader, hero, controlled
actor, selected actor, simple property queries and modal abilities.
Selection starts with the controlled actor. The host must update
selection and any live actor state as play proceeds.

[CCParty](../../../source/src/Game/CCParty.cpp) stores the main
character separately from the rest of the pool. On restore,
[CCCreature](../../../source/src/Game/CCCreature.cpp) enables actors
in active or locked-active follower states even when the saved active
bit is clear. This affected one of the five private fixtures. The
adapter reads the actor's group ID, follower state and summon link
from the saved records. Template reaction overrides and dynamic effect
updates require a live host.

## Stage placement

```cpp
auto stage = world::Area::read(directory, startup.stage.area);
auto layout = stageParty(stage, tables, startup.stage.picker, *snapshot.pool, snapshot.leader);
auto camera = layout.camera(960.f / 544.f);
```

Use a DVI3 snapshot for a saved party or supply a live pool. Do not
use a saved party to select a new player's origin. The private replay
uses the shared stage as an independent placement test.

The placement code follows
[GameModePartyPicker](../../../source/src/GameModes/GameModePartyPicker.cpp).
It omits summons, records chosen slots in pool order, sorts by worksheet
row and assigns named marks before size-specific marks. The camera
targets the leader with the original wide or narrow distance and field
of view. Missing marks leave the entry flagged as unplaced. A missing
leader mark prevents camera setup.

## Results and limits

The 22,105-byte DVI3 fixture contains ten active actor samples across
five saves. Linux x86-64 and ARM Linux under QEMU matched 430 individual
rule decisions and 1,400 template gates with 66 separate expectations.
The cumulative startup test loaded a stage containing twelve named
waypoints. Five leader samples matched named marks. Five companion
samples lacked a corresponding named or size-specific mark. None of
these ten records supplied an animation name in the picker table.
No substitute placement or animation is generated.

The code records placement data for a renderer. It does not create
visual clones, play the animations or implement the party selection UI.
Follower-state edits, save writes and combat perception remain separate
gameplay work.
