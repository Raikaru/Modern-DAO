# Campaign exploration on Vita

This optional mode connects the [area renderer](../area/README.md),
Box3D movement, [world records](../world/area.h) and the
[portable script VM](../campaign/INTERACTIONS.md). It supports a live
walk to a scripted placeable and entry at an authored waypoint. The
regular three-area explorer still works without a campaign folder.
The separate USB QA program retains its fixed commands.

## Build and inputs

Use a fresh build directory and the normal
[VitaSDK flags](../area/README.md#build-the-vpk). Add
`-DDAO_AREA_CAMPAIGN=ON`. Keep the VPK and the private data separate.
For desktop validation configure the same CMake project without the Vita
toolchain and set `-DDAO_AREA_ROUTE=/path/to/private/campaign`. The
`dao_route_test` executable only consumes local inputs. The optional
private tests expect a reciprocal pair of walkable doors.

Use the [PC converters](../convert/README.md) and
[script collectors](../campaign/INTERACTIONS.md) on a trusted installation.
The root on the handheld is `ux0:data/dao-area/campaign`.

| Relative name | Contents |
| --- | --- |
| `areas/<resource>.daw` | Authored placements and variables from the world collector |
| `scenes/<resource>.dav` and `.bin` | Mesh, animation, texture and Box3D data for each enabled scene |
| `rules.dvi` | Party snapshots and item rules |
| `rules.dva` | Placeable action tables and area event scripts |
| `start.txt` | Explicit start selection and the replay's initial RNG state |

A replay of the two Dalish entrances can use these converter arguments.

```sh
"$CONVERTER" --game "$GAME" --out "$ROUTE/scenes" --resource bed100ar_forest_clearing \
    --waypoint bed100wp_from_ruins --bc --simplify --player-lod 2 --max-texture 128 --packed-collision
"$CONVERTER" --game "$GAME" --out "$ROUTE/scenes" --resource bed110ar_elven_ruins \
    --waypoint bed110wp_from_forest --bc --simplify --player-lod 2 --max-texture 128 --packed-collision
```

The following start record chooses the first party snapshot. The final
four decimal words are deterministic replay inputs to the original random
generator. They do not recover the RNG state from a retail save.

```text
DAO-START-1 bed100ar_forest_clearing bed100wp_from_ruins 0 391500077 613566701 858993401 943651322
```

A dash in the waypoint field selects the scene's own initial placement.
The scene for a later transition must contain the requested waypoint.
An absent start file leaves the app in its normal area mode. Keep copies
of personal saves outside this folder. The session does not write saves.

## Controls and scope

Walk, look and zoom with the existing controls. Use Cross within reach
of a visible interactive object. The runtime submits the primary action
through the original interaction table, checks it on arrival and runs
the installed NCS script. A named link alone cannot authorize travel.
Select leaves campaign mode for the regular explorer and cycles back
after Market. Start resets the local movement demonstration.

The loader keeps the current world until the destination data has been
validated, including its Box3D spawn. The GPU upload then replaces the
old scene and commits script effects, including consumed random words.
An unreadable destination or blocked spawn preserves the previous state.
Failure inside the actual GPU allocation can still require a reload.

The initial desktop route test reached both entrances using movement and
camera-relative steering. It traversed 11.02 and 3.32 world units, ran
732 VM instructions, consumed two random words and returned to the start
area. The observer checked 84 prepared views and three scene uploads. A
separate negative test removed a target, truncated it, put the arrival
outside the collision area, then restored it in a disposable test copy.
Only the final attempt committed. These are CPU correctness checks.
A cross-linked VPK does not establish physical campaign performance.

The route currently uses converted actor art and a sampled party.
Recreating all equipped items and restoring NPCs, party state, AI,
dialogue and combat require more game systems. The gameplay clock and
the benchmark clock remain independent. Do not treat the explorer's
display results as a frame rate for a running campaign.
