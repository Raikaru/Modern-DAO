# Denerim CPU profile training on Linux

The two Linux builds in this comparison use the same Box3D campaign,
material bindings, kinematic bookkeeping and Vulkan draw changes. Both use
portable x86-64 instructions and Clang 19. The control uses `-O2`. The
candidate combines `-O3`, profile-guided optimization and ThinLTO. This
experiment measures the combination.

## Rebuilding the candidate

Use a fresh private directory, matching Clang, LLD, compiler-rt and
`llvm-profdata` versions, and the [Linux engine dependencies](../../ENGINE.md#build-and-launch).
Run Bash from the repository root. Set `PRIVATE`, `BOX3D`, `SDK`,
`D3D_HEADERS`, `GAME`, `TREES` and `FOREST` to absolute paths. The
[benchmark guide](README.md) explains how to prepare the forest save,
tree cache and display. Keep game files, profiles and benchmark captures
outside the checkout.

```bash
set -euo pipefail
umask 077
tool=native/benchmarks/campaign
run=$(mktemp -d "$PRIVATE/box3d-pgo.XXXXXXXX")
common=(-S native -G Ninja -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_C_COMPILER=clang-19 -DCMAKE_CXX_COMPILER=clang++-19
    -DDAO_ENGINE=ON -DDAO_ENGINE_VULKAN=ON -DDAO_ENGINE_SDK="$SDK"
    -DDAO_D3D9_HEADERS="$D3D_HEADERS" -DDAO_GAME_ROOT="$GAME"
    -DDAO_CAMPAIGN_PHYSICS=BOX3D -DDAO_BOX3D_ROOT="$BOX3D"
    -DDAO_CAMPAIGN_BENCHMARK=ON -DDAO_CAMPAIGN_SCENARIOS=ON
    -DDAO_CAMPAIGN_COUNTERS=ON -DDAO_CAMPAIGN_TRACE=ON
    -DDAO_PHYSICS_BINDING_TEST=ON)
ld="-fuse-ld=lld-19 -Wl,--threads=1,--thinlto-jobs=1"
base="-DNDEBUG -ffp-contract=off -fno-semantic-interposition -fno-omit-frame-pointer"
build_campaign() {
    cmake "${common[@]}" -B "$run/$1" \
        -DCMAKE_C_FLAGS_RELEASE="$base $2" -DCMAKE_CXX_FLAGS_RELEASE="$base $2" \
        -DCMAKE_EXE_LINKER_FLAGS="$ld" -DCMAKE_SHARED_LINKER_FLAGS="$ld" \
        -DCMAKE_MODULE_LINKER_FLAGS="$ld"
    cmake --build "$run/$1" --parallel 2 --target dao_game
}
build_campaign control "-O2"
build_campaign trainer "-O3 -fprofile-generate -fprofile-update=atomic"
cmake --build "$run/control" --parallel 2 --target dao_campaign_layer
inputs=(--layer "$run/control/benchmarks/campaign" --game "$GAME" \
        --trees "$TREES" --saves "$FOREST")
python3 -B "$tool/denerim.py" --collect-profile --direct "$run/trainer" \
    "${inputs[@]}" --output "$run/captures"
llvm-profdata-19 merge -sparse -o "$run/city.profdata" \
    "$run"/captures/runs/*/profiles/*.profraw
llvm-profdata-19 show "$run/city.profdata"
build_campaign optimized "-O3 -fprofile-use=$run/city.profdata -flto=thin"
python3 -B "$tool/denerim.py" --baseline "$run/control" --direct "$run/optimized" \
    "${inputs[@]}" --output "$run/comparison"
```

The example uses the standard rendered harness, including its three
11-second training samples. Keep tracing off in scored runs. Review the
private captures and all compiler diagnostics. Recollect the profile when
source or configuration changes. Apply the campaign profile to the
campaign target. Separate viewer and test programs have unrelated `main`
functions. When built with the same global flags, Clang discarded counters
for those eight entry points. No campaign or Vulkan library function had
a profile mismatch.

## CPU-only diagnostic results

The local VM experiment used the same compiler options with a private
diagnostic layer. It suppressed GPU draws during the measured intervals,
leaving movement, game updates and draw preparation running. It resumed
drawing for HUD checks. These are complete **game updates**, excluding
partial updates at each boundary. They cannot measure displayed FPS or
GPU performance. The 1024 × 768 CPU comparison has a different workload
from the standard rendered harness above.

Training included startup, area loading and exit. Market ran for 35 s with
92 actors and 134.36 units of movement. City Gates and Palace used the
24 s stress scenarios. These applied the existing two-member party health
floor and reached 19 and 20 peak nearby combatants respectively. Training
runs supplied counters only.

Each measured launch resumed the same copied forest save and entered
Market with W and A held through a 12 s warm-up and a 60 s window. The
order was control, candidate, candidate, control. All four passed the
activity checks with 92 live actors. No CPU quota periods were throttled.
Sampled guest CPU steal ranged from 4.2% to 6.1%.

| Pooled over two launches | Control | Candidate |
| --- | ---: | ---: |
| Complete updates | 13,624 | 15,845 |
| Simulation steps | 3,600 | 3,607 |
| Model swaps | 1,693 | 1,578 |
| Mean game-thread CPU, ms | 8.434 | 7.195 |
| Mean visibility and draw preparation CPU, ms | 3.101 | 2.685 |
| Mean transform CPU, ms | 0.926 | 0.796 |
| Mean animation CPU, ms | 0.450 | 0.397 |
| Median CPU with no physics step, ms | 6.819 | 5.814 |
| Median CPU with one physics step, ms | 9.354 | 8.205 |
| Median elapsed, ms | 7.538 | 6.436 |
| p99 elapsed, ms | 22.164 | 20.343 |
| Mean elapsed of slowest 1%, ms | 80.151 | 77.200 |
| Mean elapsed of slowest 0.1%, ms | 289.577 | 269.385 |
| Worst elapsed, ms | 366.948 | 435.724 |
| Updates at least 100 ms | 33 | 39 |
| Peak sampled resident memory, MiB | 1,494.8 | 1,540.1 |

Mean game-thread CPU was 14.7% lower in aggregate. Each candidate launch
used less mean CPU than either control. Equal key holds did not produce
identical paths. Party travel was 298–301 units in the control runs and
242–288 in the candidate runs. The individual slowest-1% means were
74.7 and 84.7 ms in the controls, 98.6 and 57.2 ms in the candidate.
Timing spikes and the higher peak memory use need further investigation.
