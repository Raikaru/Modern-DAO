# Campaign interactions on ARM

The `dao_campaign_world` target combines the original game VM, converted
area placements and installation-specific script resources. Its first
supported route is a player using a placeable that the game configured
with an area destination. The scripts decide whether to travel, signal the
campaign module or do nothing. A destination string alone never moves a
character.

## Actor statistics and teams

Create a `PropertyState` from the campaign worksheets once per session.
Bind its address to `AreaContext::statistics`, bind the saved actors with
`bindParty` and provide `immortal` where the current health floor is known.
The state uses the ordinary, heroic and shared party tables and recomputes
linked totals from current inputs. On a successful dispatch, call
`statistics.apply(effects.propertyChanges)`. The ordered changes retain
the actor, storage owner, previous values and new values for the host's
notifications. Damage, death reactions, regeneration and ability effects
remain separate simulation work.

For each area, build a `Teams` in registration order with
`add(id, scriptType, team)`. Include inactive placements and objects with
no initial team (−1). Bind `AreaContext::teams` to this area index and
apply `effects.teamChanges` on success. A team assignment removes and
re-inserts the member even when its team ID is unchanged. Group reactions
remain independent.

`dao_property_tests` checks staged script writes, active team ordering,
limits, health and attribute formulas, and shared party state. Pass the
private DVG and DVI4 (or newer) files in that order to also compare
unlinked values against the collector for every saved party member.

## Trigger replay

Use `--triggers` immediately before the optional area resource when
running with `--module` and `--plots`. This replaces the placeable
probe with independent enter and exit events for the first saved hero
on each initially active scripted trigger polygon. This checks event
dispatch and reports every unsupported branch. It does not establish
whether a player can reach the polygon or commit effects between
events. Use the live Session for movement, occupancy and persistence.

## Private inputs

Keep the installation, saved games, generated worlds, compiled scripts and
all generated packs outside the checkout and the application package. Use
a trusted local installation. Set `WORK` to a writable private directory,
`GAME` to the installation and `SAVE` to a copy of a saved game. The
converter dependencies are described in [the conversion guide](../convert/README.md).

```sh
cmake -S native/vita/convert -B "$WORK/converter" -DCMAKE_BUILD_TYPE=Release
cmake --build "$WORK/converter" --target dao_world_collect --parallel 2
"$WORK/converter/dao_world_collect" "$GAME" "$WORK/worlds"

cmake -S native/vita/campaign -B "$WORK/scripts" -DCMAKE_BUILD_TYPE=Release
cmake --build "$WORK/scripts" --parallel 2
"$WORK/scripts/dao_item_collect" "$GAME" "$WORK/actors.dvi" "$SAVE"
"$WORK/scripts/dao_interaction_collect" "$GAME" "$WORK/worlds/areas" "$WORK/actions.dva"
"$WORK/scripts/dao_interaction_replay" "$WORK/actions.dva" "$WORK/worlds/areas" "$WORK/actors.dvi"
```

The DVA pack contains appearance metadata, state tables, loading-hint row
IDs and original NCS programs. The collector resolves appearance worksheet
0x5d and the table named in each row. As in
[PlaceableStateTable](../../../source/src/Game/PlaceableStateTable.cpp),
the action columns follow the animation columns. Each of the two action
slots selects one action and two possible subsequent states. The actors
come from a separate DVI pack. Regenerate it to include the level property
and active modal abilities. Older item-only DVI packs remain readable.

The replay accepts an optional final area resource name for a narrower test.
CTest can run the private files on a host or via the ARM cross-compiling
emulator. Pass `DAO_ITEM_REPLAY`, `DAO_INTERACTION_REPLAY` and
`DAO_INTERACTION_AREAS` to CMake as absolute paths.

Use the optional [campaign module pack](MODULE.md) to deliver queued
world-map events and test campaign startup. That path also supplies
module locals, default settings and a live tag directory.

## Runtime contract

1. Decode `Interactions` once and use `world::Area::read` for the current
   area. Assign live, distinct object IDs. Area record indices identify
   source records and cannot serve as globally unique actor IDs.
2. Use `Interactions::order` for an active interactive object. A plot object
   suppresses its destroy action. An available destroy order goes to the
   actor's attack queue. Other orders carry the actor
   click event and the selected action. This follows
   [Orders::UseObject](../../../source/src/Game/Orders.cpp).
3. Navigation, trap detection, disabled events and availability checks
   belong to the calling game system. At the use point pass the current
   object, actor, action slot and the sign of the actor-to-object side test
   to `Interactions::arrive` along with the order. The original action
   must still appear in either slot at the time of arrival. A changed
   target or no longer available action returns no event.
   `Interactions::use` also accepts direct events for engine replays.
   The placeable receives a USE event as in
   [CSSubActionHandler](../../../source/src/Game/CSSubActionHandler.cpp).
   `crossing` is the corresponding entry point for trigger enter/exit.
4. The caller supplies `AreaContext` with live owner, area and module IDs,
   party selection and properties, game mode and the next random words.
   Local names use lower-case ASCII. Live values override instance values
   and instance values override template defaults. Keep `canEnter` a pure
   query. The desktop module checks whether an area is registered. A
   portable loader can also require a resolvable arrival before acceptance.
5. Commit only after the complete dispatch returns successfully. Apply
   returned local writes, state and interactivity changes, advance the RNG by
   `randomConsumed`, schedule returned events, display the selected hint
   and hand any direct request to the loader. Validate a unique arrival
   against the destination world and prepare its assets before unloading
   the current scene. A queued event is work for the target game object.
   An empty transition field grants no permission to move.

Lock level, required-key flag, automatic key removal and key name come
from the private UTP/ARE lock record. The current action comes from the
state table. A state change is visible to commands later in the same
script. A state with no actions disables interaction. Character inventory
and plot checks can still block a locked interaction.

The optional `PLN1` section in `DVA1` carries signed current and maximum
health per area and original placeable record. Each field starts at
zero, inherits its UTP value, then takes any ARE override. A live
health value from a save takes precedence. `GETHEALTH`, `GETMAXHEALTH`,
`ISDEAD` and `BEGINCONVERSATION` use this data. Rebuild older packs
when a script needs placeable health. Keep preview-only DAWs outside
the input directory when collecting areas.

`SETHEALTH` and `SETMAXHEALTH` stage independent signed 16-bit writes to
placeables. Subsequent commands in the same event see those values.
The session stores committed changes by area record so that they survive
a return trip. An empty container stops accepting interaction at zero
health. Where the appearance requests removal on death, Box3D clears
its blocker independently of visibility. Animated destruction and delayed
object removal still require the animation callback. This change does
not dispatch new placeable spawn events.

For creatures, the original `SetMaxHealth` method writes to the current
depletable property without the usual health notification. The campaign
test exercises this difference and checks that the total stays unchanged.

The optional arrival image appends a `PHL1` section only after a placeable
health edit. Sessions with no edits preserve the existing image and state
digest. As with other optional image data, a rejected trailer leaves the
controller journal available for complete replay.

The desktop collector round-tripped 5,581 placeable records across
227 of the 238 installed campaign areas, including 28 in the Dalish
Camp. This section added 51,300 bytes. Comparison against the previous
private pack found the same bytes in every other section.

The optional `PTR1` section carries nonzero treasure rank or category by
area and original record. `GETPLACEABLETREASURECATEGORY` reads the saved
holder when present. `GETPLACEABLETREASURERANK` reads a saved rank,
including an explicit zero, before consulting the placement. Older packs
without these values use zero. Rebuild the interaction pack when testing
loot or traps that calculate damage from rank.

The four-scene origin pack used a rules file covering 238 areas. Adding
treasure metadata changed only the new section, which contains 1,330
records in 147 areas and occupies 20,392 bytes. An isolated desktop test
of Elven Ruins trap record 159 dispatched impact event 29 to the installed
`placeable_core` script. The test exercised rank 1 and recorded a health
change of −20 on its test actor. Full-route checks are in the
[Dalish handoff test](DALISH_ROUTE.md#continuous-handoff-test).

## Movement and effects in the live host

- `GETCREATURESINMELEERING` projects perceived actors onto 40 sectors,
  keeps the nearest body per sector, then filters by hostility. Live
  melee orders stand in for the desktop claimant list. Failed or
  lingering claims, blocked neighbouring sectors and additional
  rings centred on skeleton attachments still need separate checks.
- `COMMANDMOVEAWAYFROMOBJECT` chooses a fixed point around the target.
  Its angular search uses a dedicated random stream. Direct travel
  checks use NAV1 cell types and height steps, and the live scene
  supplies dynamic occupancy. Movement proceeds through the normal
  collision controller. The original engine stores occupancy as
  counters on the grid, so crowded cells can select different points.
- `COMMANDJUMPTOLOCATION` queues the destination, facing and area. The
  current scene resolves a safe landing for a resident when the order
  runs. A blocked search leaves the original position and yaw intact.
  Cross-area jumps and actors without resident slots still defer.
- Duration 5 visuals persist through ordinary effect removal. If death
  owns the top animation when one is applied, the record persists without
  starting the visual.
- Held conjuration visuals start by effect ID and release the hold on
  their first animation tick. Interrupts remove matching ability and
  visual rows together. `ActiveEffects::alpha` returns the product of
  the active private alpha multipliers. The campaign tests cover
  effect lifetimes and state changes. They do not verify particle
  rendering or alpha blending.

## Validation and limits

The replay runs active primary actions using the first supplied hero and
one deterministic random word. The module and area use transient IDs.
It also tests inactive objects, rejected destinations and the opposite
approach side. It reports executed script bodies separately from attempted
placements. Direct arrivals require an unambiguous waypoint. The checks
compare against independently indexed destinations and original state
table semantics. They do not establish end-to-end parity with a retail
playthrough.

On 238 converted worlds, desktop Linux x86-64 and Cortex-A9 under ARM
Linux QEMU agreed on 422 configured interactions. The test ran 323
handlers to completion, invoking 327 script bodies. They returned 186
direct requests with unique arrivals, 128 deferred module events and
nine inactive outcomes. A further 54 objects were unusable or lacked
an available primary action. These include 30 plot-protected objects
whose state tables would otherwise permit destruction. The remaining
45 handlers stopped at unsupported commands. The successful script
paths used 124,467 VM instructions and 12,534 commands. There were 310
additional inactive checks and 182 tests each for rejected destinations
and opposite approach sides.

The Dalish forest exit resolved to the Elven Ruins and both return
placements resolved to the forest. Denerim Market had 13 configured
placements, including seven resolved direct requests. These are CPU-side
replay results. The standalone VitaSDK SELF cross-compiled with both
smoke tests. No physical Vita measurement of this private replay is implied.

The area-only replay stops at queued module events. The module replay
executes the campaign handlers and applies map state changes. Actual
UI presentation and choosing a destination remain tasks for the host.
The [campaign host](../adventure/README.md) runs queued attacks and
connects dialogue, inventory, script delivery and checkpoint storage.
The standalone replays do not run those host systems. Coverage of
campaign scripts and GUI behavior remains incomplete. The VM rejects
unknown executed commands and invalid operands. A failed handler produces
no committable effects.

`interactionSmokeTest()` runs two original in-memory handlers and checks
nested event dispatch, string-local resolution, opposite hero decisions
and exact instruction/command counts. It needs no game files. Timing it
cannot establish the frame rate or compatibility of private game content.
