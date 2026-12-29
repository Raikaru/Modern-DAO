# Restoring the current area from a PC save

The DVI5 party pack and DVO1 object pack take **the same ordered list of
saves**. A slot is the zero-based position in that list. It is independent
of the save name, time, game slot or character. DVI1–4 remain usable for
the older replay modes. Run both collectors on private copies and keep
the packs outside the repository and the distributed application.

```sh
set -- "$SAVE_A" "$SAVE_B" "$SAVE_C"
"$BIN/dao_item_collect" "$GAME" "$WORK/party.dvi" "$@"
"$BIN/dao_objects_collect" "$GAME" "$WORK/rules.dvg" "$WORK/world.dvo" "$@"
"$BIN/dao_objects_tests" "$WORK/world.dvo" "$WORK/party.dvi" "$WORK/module.dvm" \
    "$WORK/area.dva" "$WORK/areas"
```

Use [worksheet](WORKSHEETS.md), [module](MODULE.md) and
[world](INTERACTIONS.md) packs from the same installation. Both collectors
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

The object test also checks ambiguous tags, duplicate IDs, truncated
records, explicit zero values, sparse state and failed map registration.
These are functional loader checks. Other visited areas, full inventory,
effect simulation, script continuations, save writing and physical hardware
timings require separate validation.
