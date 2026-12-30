# Packing characters for a new campaign

Use the [new Dalish game instructions](README.md#new-dalish-game) to build
the PC tools and choose a private output directory. The converter reads the
installed game. Keep the generated previews, tables and scenes outside the
VPK and repository.

## Choose which actors to include

The area file stores a base roster with up to 12 rigs. Several people can
share a rig while retaining independent positions, movement, animation and
script identity. A placed preview supplies a missing local actor. A traveler
preview can accompany the party between areas. Both options take the
original creature record in the area's ARE file. A save ID, live object ID
or index in the sorted list of scene residents will select the wrong actor.

| `prepare.py` option | Use |
| --- | --- |
| `--actor-preview AREA:RECORD` | Create a traveler model with its original gear and motion tracks. |
| `--placed-preview AREA:RECORD` | Create a local model for a particular placement, including actors with duplicate tags. |
| `--actor-motion AREA:RECORD:ROW` | Request an extra original animation row for the selected actor's rig. |
| `--resident-motion-fps 10` | Sample local poses at 10 Hz. The original clip duration and event times remain in seconds. |
| `--placed-lod AREA:3` | Select model LOD 3 for the area's local previews. |
| `--placed-max-texture AREA:128` | Limit local preview textures to 128 pixels on their longest side. |
| `--avatar-placeholder` | Omit the temporary hero's action tracks from base scenes. Keep the avatar previews and resident tracks. |

Use a bare number with either `--placed-` quality option for a global
default. An area override wins over the global default. Each override
requires a corresponding local preview. The regular `--lod` and
`--max-texture` values still apply to the chosen hero and travelers.
Use only one preview type per record. Recheck record numbers after changing
modules or installing mods.

The following Bash arrays extend a private route with selected story and
combat actors. Pass `"${actors[@]}"` to the existing `prepare.py --new-game`
command, alongside your earlier Forest, Ruins and Dalish Camp selections.
Include these additional areas in the route file when testing onward travel.

```text
pre100ar_kings_camp prelude_start
pre200ar_korcari_wilds pre200wp_from_camp
pre210ar_flemeths_hut_ext pre210wp_outside_hut
pre211ar_flemeths_hut_int pre211wp_inside_hut
pre100ar_kings_camp_night pre100wp_from_wilds
```

Keep one entry per area. If the route already contains Ostagar, keep its
existing entry. These records describe the base installation used for the
host tests. Adding an area supplies resources for travel. The campaign
scripts still determine when travel is permitted.

```bash
camp=pre100ar_kings_camp
wilds=pre200ar_korcari_wilds
night=pre100ar_kings_camp_night
actors=(--alternate-weapons --avatar-placeholder --resident-motion-fps 10
        --actor-preview "$camp:68" --actor-preview "$camp:137"
        --actor-preview "$camp:231" --actor-preview "$camp:266"
        --actor-preview "$camp:300" --actor-preview "$wilds:80"
        --actor-motion "$camp:68:147" --actor-motion "$camp:137:146"
        --actor-motion "$camp:266:2043" --actor-motion "$camp:266:2065")
for area in "$camp" "$wilds" "$night"
do
    actors+=(--placed-lod "$area:3" --placed-max-texture "$area:128")
done
for id in 49 50 58 70 81 103 105 109 112 115 119 120 138 147 151 184 228 256 274 278 280 282 284 288 289 290
do
    actors+=(--placed-preview "$camp:$id")
done
for row in 640 641 642 643 644 3023
do
    actors+=(--actor-motion "$camp:184:$row")
done
for id in 33 40 41 48 50 52 65 71 171 172 174 176 182 273 285 286 291 293 316
do
    actors+=(--placed-preview "$wilds:$id" --actor-motion "$wilds:$id:144")
done
for pair in 171:147 172:147 182:147 33:2043 33:2065 285:2043 285:2065 \
            48:145 48:146 48:2005 48:246 48:247 286:145 286:146 316:145 316:146
do
    actors+=(--actor-motion "$wilds:$pair")
done
for id in 75 209
do
    for row in 147 149 622 640 641 2018 2020
    do
        actors+=(--actor-motion "$wilds:$id:$row")
    done
done
for id in 48 61 64 100 108 114 139 181 547 587
do
    actors+=(--placed-preview "$night:$id")
done
```

## Check a large area independently

The level has a 4 MiB DPL limit shared by navigation data, placement
records and action clips. A player chosen in the creator replaces the
temporary hero and every action track on that hero. For new games the
placeholder option keeps the model, skeleton and basic poses so the base
scene can still load and walk independently. Omit the option when testing
the temporary hero's own attacks. Saved-player builds reject the option.

To reproduce the Wilds base scene by itself, use the following Bash
command with a fresh private directory. The separate actor previews come
from the packaging step above.

```bash
motions=()
for row in 56 70 100 101 108 109 110 111 177 178 250 3 2021
do
    motions+=(--motion "$row")
done
for id in 75 209
do
    for row in 147 149 622 640 641 2018 2020
    do
        motions+=(--actor-motion "$id:$row")
    done
done
"$CONVERTER/dao_vita_convert" --game "$GAME" --out "$SCENE_DIR" \
    --resource pre200ar_korcari_wilds --waypoint pre200wp_from_camp \
    --bc --packed-collision --max-texture 128 --simplify --placeables \
    --area-actors 12 --actor-instances 52 --inactive-actors \
    --player-lod 2 --resident-lod 3 --resident-motion-fps 10 \
    --alternate-weapons --combat-motions --avatar-placeholder "${motions[@]}"
```

The tested base scene had 41 placements, 12 rigs and 61 action tracks.
The DPL occupied 4,186,004 bytes, leaving 8,300 bytes. The four-member
host test loaded 20 additional placements and 3 travelers, filling all
64 resident slots. Further actors need room in that budget. The test
also loaded each of the 36 class and appearance selections, compared the
full action samples and events with the preview, and started attacks with
both weapon sets. These are host loading and animation checks. They do
not measure Vita frame rate or establish complete encounter coverage.
