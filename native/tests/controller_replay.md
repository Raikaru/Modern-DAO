# Replay campaign character movement

Use the same recorded call to measure how each controller moves through an area's static collision geometry. Every call starts at its recorded center. Results describe individual sweeps. A continuously simulated party can follow a different route.

## Build and test

Run from the repository root. Set `BOX3D` to the checkout described in [the physics guide](../PHYSICS.md) and `HOST` to an absolute, private build path.

```sh
cmake -S native -B "$HOST" -DCMAKE_BUILD_TYPE=Release \
    -DDAO_PHYSICS_ONLY=ON -DBUILD_TESTING=ON -DDAO_BOX3D_ROOT="$BOX3D"
cmake --build "$HOST" --target dao_controller_replay
python3 -B native/tests/controller_replay_test.py "$HOST/dao_controller_replay"
```

The test generates a single floor and a short recording. It checks box and capsule endpoints, collision flags, filters, step offsets, test-only movement, time boundaries, replay in reverse order and rejection of invalid rows. It needs no game data.

To add the optional Linux x86-64 PhysX comparison, set `PX` to your local Linux SDK root and run the following commands. Only the comparison executable uses the SDK.

```sh
cmake -S native -B "$HOST" -DDAO_PHYSX_ROOT="$PX"
cmake --build "$HOST" --target dao_controller_reference
HOME="$HOST/physics/profile" python3 -B native/tests/controller_replay_test.py \
    "$HOST/dao_controller_reference"
```

## Record a campaign session

Use an existing [Linux game build](../ENGINE.md) with either provider. Choose a new absolute path in a private directory for `MOVES`. The recorder opens that file for writing and replaces existing contents. Leave capture disabled for timing runs.

```sh
cmake -S native -B "$BUILD" -DDAO_CONTROLLER_RECORD=ON
cmake --build "$BUILD" --target dao_game
DAO_CONTROLLER_RECORD="$MOVES" python3 -B native/tools/play_linux.py \
    --build "$BUILD" --game "$GAME" --trees "$TREES" --profile "$PROFILE"
```

The build option defaults to off and omits the hooks entirely. In a diagnostic build, leaving the environment variable empty disables file output. A recording includes every submitted move, including a second call with zero step if the caller retries under a ceiling. Calls skipped because movement is disabled produce no row.

## Select and compare

Set `AREA` to the exact `EnvStatPhysData` envelope from the matching PC area. The `areaNNNN.bin` files produced by [game_data.py](../../probes/game_data.py) contain this envelope. For a separate local `.arl` file, set `ARL` to its path and use the same reader to extract the envelope.

```sh
python3 -B - "$ARL" "$AREA" <<'PY'
from pathlib import Path
from probes.game_data import Gff
import sys

record = Gff(Path(sys.argv[1]).read_bytes()).area()
if not record or not record[1]:
    raise SystemExit("Missing static area")
with Path(sys.argv[2]).open("xb") as output:
    output.write(record[1])
PY
```

Check the area ID against the `area` column in the recording. The ID is the decimal FNV-1a-64 fingerprint of the original envelope. An entry with no loaded area has ID zero. A recording may span multiple areas. Each replay counts and skips all other area IDs.

```sh
"$HOST/dao_controller_replay" --area-id "$AREA"
"$HOST/dao_controller_replay" "$AREA" "$MOVES"
HOME="$HOST/physics/profile" "$HOST/dao_controller_reference" "$AREA" "$MOVES" "$DETAILS" \
    --from-ns "$START" --until-ns "$END"
```

Both commands accept an optional details CSV after the inputs and optional filters `--scene N`, `--controller N`, `--from-ns N` and `--until-ns N`. Scene and controller IDs are local to the process. The interval includes the start and excludes the end, using the move's monotonic start timestamp in nanoseconds. Set `START` and `END` from the same run. Use a separate path for `DETAILS`. It retains the original input columns and appends each replay's endpoint, flags and Euclidean error in game units.

## Reading the result

* `box3d_vs_live` compares Box3D replay with the original game call. The reference tool also prints `reference_vs_live` and `box3d_vs_reference`. The last comparison gives both controllers the same static area and inputs. It creates a fresh reference controller for each row.
* The recording preserves double-precision coordinates, round-trippable float inputs, capsule radius and cylinder height or box half-extents, up axis, clearance, step, slope cosine, displacement, active groups, mask presence and value, minimum movement and sharpness. Box3D converts the start to single precision. Negative sharpness requests a collision test without committing a new center.
* `p50`, `p95` and `p99` use nearest-rank endpoint distances. `flags_equal` counts exact matches of all three bits. Side contact is 1, overhead contact is 2 and ground is 4. Lost and gained ground describe the first result relative to the second.
* `no_reported_moving_hit` excludes calls reporting a dynamic or kinematic actor or another controller. Live gameplay can still include extra scenery, changed actors or cached contacts absent from the replay. The subset alone cannot establish the cause of a difference.
* Mismatches are diagnostic. A completed comparison returns zero even when endpoints differ. Invalid input, nonfinite results and selections with no matching moves fail.

Keep recordings, area files and detailed outputs private. Reports can be shared as aggregate counts and distances.
