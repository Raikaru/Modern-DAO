# Campaign module and world-map events

The private module pack extends [campaign interactions](INTERACTIONS.md).
Use the same installation, including the campaign's loose CIF file.
Generate these files outside the checkout and the VPK.

```sh
"$WORK/scripts/dao_module_collect" "$GAME" \
    "$GAME/modules/single player/singleplayer.cif" "$WORK/module.dvm"
"$WORK/scripts/dao_interaction_replay" "$WORK/actions.dva" \
    "$WORK/worlds/areas" "$WORK/actors.dvi" --module "$WORK/module.dvm"
```

Set `DAO_MODULE_REPLAY` to the full local path to enable the additional
CTest replay together with the three inputs in the interaction guide.
The collector creates a new file and checks its binary round trip.

## What runs

The collector reads the authored entry area, position, orientation,
event handlers and initial variable table. The 130 variable records in
the tested installation produce 124 distinct locals. Repeated assignments
take effect in file order. Unbound object references remain invalid.
The loader follows installed NCS resource constants from the entry
handler, including nested calls. The new pack indexes all installed CUT
names and records their completion callbacks. The runtime keeps the original game data separate from
application code. It does not bundle cutscenes, translations or map art.

[CCModule](../../../source/src/World/CCModule.cpp) runs character-stage
selection synchronously. It queues load, then start for new games.
The replay probes each in isolation. Its fresh portable profile has
default settings and no party at character-stage selection. An absent
settings key yields an empty string. There is no file access from
scripts. The later interaction probes use a saved party, authored area
placements and initial module defaults. State from one probe never leaks
into another. These checks do not simulate an entire saved session.

The original pack contained 16 installed scripts. Adding three distinct
completion scripts gives 19, covering 246 callbacks among 2,585 scenes.
The tested pack contains six maps with 97 pins
and 68 trails with 508 points. Map positions are authored pixels. The
loader retains area tags, waypoint overrides, state and localization IDs.
The original game VM decides which map state changes to request and
when to show the map or party picker.

## Integration

1. Decode `Module` once. For a fresh game, `instantiate(id)` creates a
   new live module with a distinct non-invalid ID and starting locals.
   A restore needs saved locals and restored object IDs.
2. Register live tag and object lookups in `AreaContext`. Use
   `NamedObjects` for the module index. First register maps and pins,
   then active area objects and party members in their spawn order.
   Include inactive named slots. Equal tags resolve newest first and
   tags are case sensitive with the original 64-character limit.
   Give `TravelState::add` the same map and pin IDs in authored order.
3. Supply a read-only snapshot of settings and the relevant property,
   ability, table and area resolvers. Call `Module::charStage` for the
   immediate event and `initialEvents` for normal scheduled startup.
   The caller owns event masks, delay, ordering and listener delivery.
4. When a signal is due, call `Module::receive` with the live context.
   The VM uses the receiving module as OBJECT_SELF and retains the
   sender's event payload. Check every effect is supported before
   committing any of them. `AreaEffects::applyLocals` applies integer
   and string updates for one object. `TravelState::apply` consumes map
   changes in script order and tracks the player's pin, activation
   history, GUI status and return from a random encounter. The host
   must service party picker, character creation preload and cutscene
   requests and enqueue later signals.
5. Treat a map opening as UI work. Only a separate successful travel
   decision can change the active campaign area. Unsupported scripts
   or missing bindings fail the dispatch without returning partial
   changes.

## Replay results

On the 238-area private conversion, desktop Linux and ARM Linux under
QEMU both completed 324 of the 422 configured primary interaction probes.
There were 187 direct requests with verified arrivals and 128 deferred
signals to the module. The 128 map handlers and the immediate stage
handler used 90,229 instructions and 5,966 engine commands. Applying
the handlers' effects opened the map 124 times, including 55 returns
from encounters. Four exits requested a party picker. The independent
probes marked six pins newly available in aggregate.

The startup load and start handlers both reached plot lookup. The VM
discarded partial effects in each case, including the start handler's
cutscene and preload requests. Neither is counted as a successful
startup. The [plot replay](PLOTS.md) adds that dependency and records
the additional results. With worksheets and group state available,
[the startup replay](STARTUP.md) executes the handlers in sequence.
The VitaSDK cross-build verifies compilation only.

## Limits

Map drawing, travel path selection, encounters, cutscene playback,
character generation, plot updates, restored world objects, listener
registration and save writes need further work. Runtime-computed script
dependencies may require more installed resources. The replay uses
temporary object IDs. Replay counts are CPU correctness checks and
cannot be interpreted as device frame rates.
