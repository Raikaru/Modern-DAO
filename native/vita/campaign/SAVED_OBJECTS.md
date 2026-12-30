# Restoring the current area from a PC save

The DVI5 party, DVO1 object and DVE1 effect packs take **the same ordered list of
saves**. A slot is the zero-based position in that list. It is independent
of the save name, time, game slot or character. DVI1–4 remain usable for
the older replay modes. Run all collectors on private copies and keep
the packs outside the repository and the distributed application.

```sh
set -- "$SAVE_A" "$SAVE_B" "$SAVE_C"
"$BIN/dao_item_collect" "$GAME" "$WORK/party.dvi" "$@"
"$BIN/dao_objects_collect" "$GAME" "$WORK/rules.dvg" "$WORK/world.dvo" "$@"
"$BIN/dao_effect_collect" "$WORK/effects.dve" "$@"
"$BIN/dao_objects_tests" "$WORK/world.dvo" "$WORK/party.dvi" "$WORK/module.dvm" \
    "$WORK/area.dva" "$WORK/areas"
```

Use [worksheet](WORKSHEETS.md), [module](MODULE.md) and
[world](INTERACTIONS.md) packs from the same installation. All collectors
require a new output file. The object reader checks offsets and lengths,
loads only the requested slot, and checks IDs, row keys and field ranges.
Matching module ID, area ID and area tag are necessary but cannot prove the
two packs came from the same save. Do not mix snapshots from different runs.

## Host API

1. Select the same slot in `Replay::saves` and `SavedObjects::read`.
   Reserve the original module, party, area, map, pin, actor and object
   IDs, including IDs of dynamic objects without an authored placement.
2. Load a private copy of the active `world::Area`. `match(area)` returns
   one DVO row index per placement. The sentinel `~0u` marks the root,
   missing and ambiguous entries. Type, tag and template constrain the
   candidates. Exact coordinates disambiguate repeated placements.
   Moved objects match only when the remaining link is unique in both
   directions. `partyPlacements` returns actor IDs for otherwise unmatched
   placements that have since joined the party. Bind those actors once.
3. Call `applyPlacements` before obtaining string views. It updates
   positions and heading, activity and interaction state, explicit event
   script overrides, group, team, stealth and plot metadata when available.
   It does not spawn or remove the unmatched rows. The host decides
   whether those objects exist and how to rebuild dynamic effects.
4. Use `overlayLocals` on each object's authored local variables.
   Read party and reserve actors from DVI first, then area NPC stats
   through `findActor`. The original engine omits stats on many
   noncombatants. Missing health cannot establish death.
5. Call `restoreTravel(module, names)` to resolve map and pin identities,
   current and last states, activation flags, player position and GUI state.
   It builds the tag index transactionally. The saved path before and after
   an encounter, last clicked pin and pin name IDs remain available in DVO.

Pass `-DDAO_OBJECT_REPLAY="$WORK/world.dvo"` to the replay CMake build
beside the other pack paths. The [dialogue](DIALOG.md) replay accepts
`--objects "$WORK/world.dvo" 0` in place of the area resource.
The [interaction](INTERACTIONS.md) replay accepts
`--dialogs "$WORK/lines.dvc" --triggers --objects "$WORK/world.dvo" 0`
after its table and talk arguments. This invokes enter and exit events
independently on active trigger placements. Neither probe moves the
player, modifies a source save or models a continuous playthrough.

## Script-visible effects

Append `--effects "$WORK/effects.dve"` after the slot in either replay.
The indexed DVE1 reader retains the original effect order per holder and
the engine's next effect ID. Use `-DDAO_EFFECT_REPLAY="$WORK/effects.dve"`
alongside `DAO_ITEM_REPLAY` to check counts with the interpreter. Bind
`AreaContext::effects` to a stable `ActiveEffects` instance and seed
`nextEffectId` from `nextId`. Inspect `AreaEffects::nextEffectId` when
committing a successful dispatch.

`GetEffects` and `GetHasEffect` filter on type, ability, creator, duration
type and ID. Both exclude invalid effects. A supplied ability of −1 is
also a wildcard for these two commands. `GetEffectsByCreator` keeps the
ability value as given. Its `effectOwners(creator)` callback returns
the area's object IDs in current X order and then the area ID. The replay
uses ID order for X ties where the original insertion history is unknown.
An invalid creator or one outside an area produces an empty result.

The VM exposes an immutable value for each match. A script can then
index, copy, compare and update the value without changing its source.
DVE1 stores engine integers, byte flags and floats separately from
script data when bit 1 of the effect status word is set. Older records
remain readable. An absent engine record represents unknown state.
The current collector rejects unsupported nonempty engine arrays.

Set `AreaContext::scriptEffects` on a host with a live effect list.
Supported immediate scripted effects run the receiver's APPLY_EFFECT
handler before insertion. The receiver can inspect and cancel the
current effect. Later queries in the same dispatch see the result.
Before committing any writes, call
`ActiveEffects::validateChanges(applications,removals)`. After preflight,
apply them with `applyChanges`. At each simulation step call
`ActiveEffects::advance(elapsedMs, active)` with the actor clock filter.
It retires new instantaneous effects, preserves the saved prefix and
returns the temporary script effects whose duration just elapsed.
Pass those records to `Scripts::expire(context, due)` before applying
other changes to the list. Commit the returned edits together. Each
removal handler sees its own record as invalid and can still query
other active effects. Failed callbacks leave their records due.
`discardFinished()` is sufficient for hosts that only need to retire
instant effects and native visuals without advancing script timers.

Sustained property effects use the same actor callbacks on application
and removal as equipment modifiers. The displayed upkeep cost is
`abilityUpkeepCost(actor)`, summed from the active effects. A timed
reaction with a looping animation queues ExecuteEffect once. It follows
the action's priority selection and the actor's animation fallback chain.
Unsupported native handlers and unresolved animation timing stop the
dispatch. Hosts with script effects disabled receive requests for
inspection, with same-handler queries blocked until resolution.

## Training and progression

Keep one `Progression` per campaign. Bind it to `AreaContext::progression`
and call `Progression::apply` after a complete, successful event. Commands
can read earlier group, reaction override and level changes in the same
dispatch. A failed dispatch leaves the host state intact. `SetCanLevelUp`
recalculates the flag from the three unspent point properties, following
`CCCreature::UpdateCanLevelUp`. Only active party members receive the
notification. The saved auto-level field is a signed byte.

The PC stores tutorial visibility and completion in client options outside
the saved game. For a fresh profile `TrainingState` uses the original
`CClientOptions` defaults of tutorials enabled and no completed modes.
Override `showTutorials` and the `completed` bit mask from a local profile
before the first event when those settings are available. Mode 1 uses
the least significant bit. Completion is recorded on leaving a mode.
Entering one runs the installed `genev_tutorial` script immediately, with
the controlled actor as target. The current step and wait event are
transient. Use `training.accepts` to check an input before forwarding it.

The host handles `trainingUpdates` in order, including pause changes,
highlight clears and GUI requests. It also owns command queue clearing,
camera zoom, level notification display and saving the client options.
Applying progression state alone does not perform those actions.

## Items and equipment

Pass `--inventory` immediately before the first save path to include
personal equipment, the shared party inventory, local creatures' bags,
placeable contents and stores in the object pack. The collector looks
up each saved item's template in the installation. Stack limits come
from the base item worksheet. Keep the active area's original saves and
templates together. A missing template fails collection.

```sh
"$BIN/dao_objects_collect" "$GAME" "$WORK/rules.dvg" "$WORK/gear.dvo" --inventory "$@"
```

The DVO1 slot ends with an optional, length-prefixed DVB1 section.
Old packs without it still load. New packs with it require a reader
supporting this section. Keep the transport's 16 MiB size limit in mind
when selecting a batch of saves. The inventory reader checks ownership,
repeated slots, weapon sets and collisions with restored world IDs.

* Call `inventory->validateParty(snapshot)` before registering objects.
  Reserve the IDs in `inventory->items` and register their tags.
* Bind `AreaContext::inventory` to the current inventory. Before a
  transition, call `inventory->validateChanges(effects.indestructible,
  effects.capacities, effects.inventoryChanges)`. Call `inventory->apply`
  with those same arguments only when committing a successful dispatch.
* For display, prefer an item's UTF-8 `nameOverride` when present.
  Otherwise resolve `nameId` in the campaign and core talk tables.
  An untranslated item still has a resource name.
* The same fields on creature holders preserve `SavegameObjectName`,
  falling back to the template's `LocName` for missing or empty plain
  string fields. A saved TlkString replaces the entire name. A missing
  text child still permits a valid talk-table reference. Keep literal
  character names private along with the source save.
* Active and reserve companions share the party backpack and plot items.
  Each creature has its own equipment. The original engine looks up
  backpack items before equipped ones by tag. Inventory enumeration
  with both enabled returns equipped items first.

The snapshot excludes generated ammunition, dynamic loot, equipment
swaps and inventories for newly streamed areas. Load the separate
[placement packs](#creatures-in-new-areas) for new areas. A script
that needs a known creature's unbound inventory stops before committing.
The optional item traits preserve uniqueness, material progression and
stealability. Reads of those fields require an updated inventory pack.
For material changes and removals by tag, the staged view copies
only affected items and ID lists. Material changes respect occupied
rune slots, update the price and reinsert unequipped goods using their
grouping and stack limits. A merchant request is returned in
`effects.openStores` for the UI. Changing worn gear, inventory splits
that require a new event object, infinite-stock transfers and removing
an item-granted party ability require additional host services.

The optional creature fields include the UTC combatant type, event
handler, disabled event IDs, saved rank, class ranks and facing. The
collector reads the save's event script first and falls back to the
template when it is empty. The equipment set remains in bit zero of the
holder descriptor. Higher bits signal additional fields. An absent
saved order list means unknown, distinct from an explicitly empty list.

The collector also retains the UTC weapon posture, the saved appearance
level and the current party tactics table. Tactics are one-based. A
disabled table reports zero available tactics but preserves its entries
for direct queries. The item tag is separate from the target and
condition object IDs. Older packs with no such fields remain readable.

For command queries, `ItemHolder::orders` separates the current action
from commands waiting in the queue. These records preserve type, player
and static flags, integers, byte flags, floats, object IDs and strings.
The original loader assigns fresh sequence numbers. The collector
rejects unsupported saved command transform arrays. The optional
`SavedOrders::subactions` list preserves the active stage type, interrupt
flags, elapsed and previous time, length, start delay and typed arguments.
The save has no signal-complete bit. The original command constructor
defaults that flag to true. A stage record alone cannot restore a path.

## ExecuteEffect

Use `beginEffect(command)` for a new command 32, or resume the saved
subaction 51 directly. After advancing the actor timer, call
`resolveEffect(owner,step,active,playback)` and preflight its requests
before `plan.commit(step,active)`. The original engine checks the
highest-priority animation effect every tick. Integer slot 0 stores its
type. A positive priority in slot 2 can select a one-shot command clip
when the top effect has lower priority. The clip callback supplies
actual lengths and loop flags, along with any deathblow partner length.
The resolver uses the animation worksheet for transitions. Its death
notification is gated by the action timer and the engine's saved flag 3.
The host owns playback, health writes, command completion and death
consequences. Paired alignment requires additional actor state.

## Playing and inspecting attack events

* Resolve the actor's handler with `eventHandler` for each event. Table
  114 overrides the program on the event and the owner. Disabled events
  have no handler.
* Send `AttackOrder::added()` for a player order before insertion. Apply
  the clear mode from table 94, then deliver `received()`. Preserve the
  order of script-generated inserts and clears with
  `AreaEffects::commandEdits`. Current actions are excluded from
  `AreaContext::pendingCommandCount`. Bind `previewPendingCount` to
  preflight the staged edits when a script reads its own pending count.
* Use `AttackSetup` for weapon style and approach distance. Start the
  action with `CombatState::begin`. Dispatch `pending()` only at the
  attack phase, committing `AreaEffects::combat` after preflight.
  `AttackState::impact` supplies a self-signal for each populated hand
  at its animation marker or projectile contact. Retrieve each damage
  effect once. Delayed impacts can outlive `CombatState::finish`.
  Event location slots store position vectors. The event creator
  supplies the area when the script reads them.
* Bind `AreaContext::combatPose` for draw and sheathe transitions. Pass
  the live hand, controller, queue and animation state, plus the UTC
  weapon posture. Commit `nextCombatRandom` independently of the script
  RNG. A script-only replay with no pose binding reports the transition
  and leaves the choice of animations to the host. Honor the
  command's `signalComplete` flag when dispatching completion events.
* For a new type 39 command, `beginWeaponAction` creates a wait and a
  protected draw or sheathe step. After the wait, `resolveWeaponAction`
  checks current equipment, combat state and live overlay weights.
  A primary clip uses equip events 3–6 to change the two hands and
  removes temporary animation trees on completion. If the clip is
  missing, both hands change immediately. A secondary clip is only
  available for the normal draw and sheathe pair.
* Call `CombatState::tickCooldowns` with unpaused game seconds. Cooldowns
  are live timers. Item abilities are keyed by ability and item tag.
  `AreaEffects::facings` carries desired directions to the movement
  controller. A staged change in appearance level requires the host
  renderer to update the corresponding materials.
* Apply `requestedGameMode` at the next controller update, retaining
  nonbase requests in the order in `queuedGameModes`. The script still
  sees the current mode during the turn in which it requests another.
  `pause` is an optional requested boolean. Combat auto-pause defaults
  to off, matching the PC client option.
* In the private trigger replay command, replace `--triggers` with
  `--attacks` to probe active, living party members against active,
  living hostile creatures. Use `--enemy-attacks` to reverse the parties
  and issue an AI order without the player-added and receipt signals.
  Supply matching object, effect and worksheet
  packs. Each manual order starts with no follow-up queued. The probe
  isolates script dispatch and counts unsupported calls separately.
  `--rounds N` repeats each pair with advancing deterministic RNG
  streams and fresh saved positions, effects, statistics and variables.
  The probe follows immediate creature signals and records actual health
  writes separately from other properties. Movement, clip timing,
  projectile flight and delayed signals require a gameplay host.

Bind `AreaContext::worldSeconds` to elapsed timer seconds since startup.
This timer is independent of the saved calendar. Bind `packages` to the
converted module list and `roomsVisible` to room membership and visibility
masks. Outdoor chunk layouts use the original all-visible room masks.
For an actor in combat, advance its threat table with the actor timer
delta in seconds multiplied by property 40 and current creature positions.

Apply all local writes including object IDs with `AreaEffects::applyLocals`. Sound sets
and animated activations are requests for the audio and animation hosts.
An enabling clip uses a static wait with 20% blend. A disabling clip
immediately disables interaction but deactivates the object on completion.
The damage indicator request goes to the UI for hostility and screen
checks. It has no direct effect on health. Visual teardown and reversal
of persistent modifiers remain host work.

## Script locations and sound requests

Bind `AreaContext::location` to a lookup of live object coordinates in
game units. Return an empty optional for a missing object. Attach facing
with `ScriptLocation::placed` for world yaw in radians or
`ScriptLocation::rotated` for a saved XYZW quaternion. Script angles use
degrees and the location constructor negates the Y axis of the script
angle vector. For a position-only party snapshot, set `orientationKnown`
to false. A command requiring that orientation will then stop the event.

Location setters create immutable copies. The reader supports typed
location arrays and distinguishes an invalid object location from an
uninitialized script handle. Area sound toggles and music volume trigger
states are recorded in `AreaEffects::audio` for the host to deliver by
area ID and tag. The replay does not play audio.

## Checks on private data

The Linux replay collected five saves into 42,476 bytes of DVI5 and
207,354 bytes of DVO1. It matched 664 of 669 loaded area objects to
authored placements. The remainder were dynamic areas of effect.
All 198 NPC rows matched, including 89 inactive rows. Of those 198, 84
had saved stats and health. Three additional recruited placements matched
party actors. Across the five slots the replay restored 30 maps, 485 pins
and 288 sets of local variables. Repeated saves can contain the same NPCs.
Linux x86-64 and ARM Linux Cortex-A9 under QEMU produced identical
counts and the same placement and map digest (`d3af0527`). The separate
VitaSDK build linked successfully.

The corresponding 18,346-byte DVE1 contains 216 effects across 321
holders, including holders with empty lists. A separate direct GFF4
extraction and both interpreter builds agreed on digest `f5caa2ee`.
It includes owner IDs, next IDs, script query fields and the saved
integer, float, object and string arrays. Restoring these effects cleared
the outstanding `GetEffects` trigger in all three Forest snapshots.

Including the inventories expanded the DVO1 file to 287,922 bytes across
five slots. The reader counted 325 holders, 695 items and 515 equipped
slots. The saved item fields agreed with a separate GFF4 scan
(`94d75c9f`). The two talk tables resolved 676 of 695 name references.
The other 19 entries retained their template resource names.

For the inventory replay, x86-64 and ARM Linux under QEMU agreed on
the five trigger and dialogue reports apart from worksheet cache sizes.
All three Forest slots completed 14 of 14 trigger probes and both dialogue
walks. Market completed 54 of 54 trigger probes and 43 of 48 dialogue
walks. With location and sound commands bound, the remaining walks
needed movement commands, item removal and material changes.
The original Elven Ruins pass completed 16 of 20 trigger probes.

The order-enabled DVO1 conversion held 208 creature records, 21 current
commands and 25 queued commands. In the updated x86-64 host replay, Elven Ruins
completed all 20 trigger probes with eight animation requests and two
effect removals. It had no eligible dialogue owners. Market completed 44
of 48 walks. Completing an individual script here does not apply its
output to a running game.

The version with actor names occupied 302,268 bytes across all five
slots. The reader resolved 203 of 203 creature references in the two
talk tables and preserved five literal names. Both previous inventory
layouts still loaded with the same item digest and no holder names.

The five-slot inventory with saved subactions, spell-area trigger IDs,
appearance and tactics occupied 308,820 bytes. The order was three
Forest slots, Market, then Elven Ruins. Of 208 creatures, 10 had party
AI enabled and held 20 tactics entries. All 208 UTC templates started
with weapons sheathed. The effect loader matched all 13 ExecuteEffect
subactions to their highest-priority animations. Four had already
signaled death. The x86-64 host completed 116 of 116 trigger probes
and 51 of 54 dialogue walks. The three remaining Market walks reached
item material changes and removal by tag.

With stock, grouping and price data, the pack occupied 319,624 bytes.
Passing `--tables "$WORK/rules.dvg"` after the effects argument to
`dao_objects_tests` recalculated all 695 rune-free item prices. All
matched their saved values. The updated x86-64 Market script replay
completed all 48 walks, using 26 deterministic random words across two
merchant turns. It produced two store requests. Neither request opens
a shop in the command-line replay.

Four isolated rounds per hostile pair in each Forest slot gave these
x86-64 host results. The same deterministic streams were used in each
slot. Market and Elven Ruins had no eligible hostile pairs in these saves.

| Orders per Forest slot | Impacts | Immediate script events completed | Health decreases | HP lost | Deferred signals |
| --- | ---: | ---: | ---: | ---: | ---: |
| Player ranged | 16 | 122 / 122 | 10 | 122.762482 | 16 |
| Enemy melee | 16 | 85 / 85 | 5 | 19.679695 | 32 |

These figures cover script dispatch with original save data. They provide
no frame-rate measurement or evidence of continuous combat on hardware.
The probe records follow-up commands without running their locomotion.

The object test also checks ambiguous tags, duplicate IDs, truncated
records, explicit zero values, sparse state and failed map registration.

## Creatures in new areas

Create a private DVT1 file beside the matching DAW from the same game
installation. Keep the DVT files out of the application and repository.
Older packs remain readable without any DVTs.

```sh
area=bed100ar_forest_clearing
path="$WORK/areas/$area.dvt"
"$BIN/dao_actor_collect" "$GAME" "$WORK/rules.dvg" "$WORK/areas" "$path" "$area"
"$BIN/dao_actor_tests" "$path" "$WORK/areas" "$WORK/rules.dvg" "$area"
```

The collector reads creature templates, GFF area placement overrides,
and their referenced item templates. Equipment uses the structure type
as its slot. Both weapon sets, personal inventory, item properties,
event handlers, appearance, posture, traits and authored spell, talent
and skill entries are available on first entry. The template's obsolete
property list is ignored by the PC loader. Use
`PropertyState::useTemplate(id)` to request the engine defaults before
scripts change the creature's attributes. When a template actor joins
the follower pool, heroic counters begin at zero. Party counters use
the hero's values. Saved inputs and live overrides take precedence.

Call `templateInventory(bytes, area, module, areaId, partyId, objectId,
allocate)` once per area. The reader checks area name, object count,
placement indices, records, template resources and ownership before
requesting IDs. Return a live actor ID from `objectId(index)` or
`~0u` for a placement replaced by a save. All actors are resolved before
`allocate()` is called for each retained item. Use the session allocator
so IDs remain unique across all areas and saves. Keep the resulting
inventory with the area state across visits.

Bind `AreaContext::templateInventory` alongside the saved inventory.
`inventoryOf`, `holder` and `actorData` prefer saved records.
`actorMetadata` supplies additional holder data when neither inventory
has the requested record. Hosts providing ability or trait callbacks
should consult the live inventory's `templateActors` after the snapshot.
Preflight changes to both inventories before applying either. Pass
`templateIndestructible`, `templateCapacities` and
`templateInventoryChanges` to the placement inventory's
`validateChanges` and `apply` in that order.

The x86-64 host and ARM Linux under QEMU agreed on all rows below.
The tests rebound all items into a new ID range,
resolved each creature's attack setup and recalculated item prices.
They test equipment and initial combat state. Spawn scripts, level
scaling, generated equipment, item equip effects, dynamic spawns and
AI behavior need separate campaign tests.

| Area | Creatures | Items | Authored abilities | Main hand equipped | Ranged | Weapons drawn |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Dalish Forest | 12 | 34 | 16 | 7 | 4 | 0 |
| Elven Ruins | 48 | 129 | 64 | 39 | 19 | 0 |
| Denerim Market | 117 | 198 | 49 | 27 | 7 | 4 |
| City Gates | 103 | 557 | 50 | 103 | 6 | 99 |
| City Gates defense | 19 | 110 | 90 | 18 | 6 | 14 |
| Palace District | 71 | 296 | 101 | 68 | 32 | 53 |
| Chantry | 17 | 23 | 0 | 3 | 2 | 0 |
These are functional loader checks. Other visited areas, equipment changes,
effect simulation, script continuations, save writing and physical hardware
timings require separate validation.
