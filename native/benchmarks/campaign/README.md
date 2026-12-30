# Benchmark the Linux campaign

[T4 traces and campaign physics](../../../evidence/phase6/denerim-t4-trace.md) · [Denerim and combat on a T4](../../../evidence/phase6/denerim-t4.md) · [300 FPS tests on a Colab T4](../../../evidence/phase6/vulkan-throughput.md) · [Earlier resolution tests](../../../evidence/phase6/campaign-t4.md) · [Build both game backends](../../ENGINE.md) · [Synthetic viewer test](../RENDER.md)

Use this harness to compare two release builds of `dao_game` under the same Linux game loop. Compare direct Vulkan with DXVK Native or an earlier direct Vulkan revision. The main experiment loads a private campaign save, renders the party and HUD, opens the inventory, closes it and holds A to turn. A separate experiment moves the player character. An offscreen Vulkan layer replaces desktop presentation for both builds. No frame limiter or display refresh rate applies.

The Linux campaign also supports same-binary comparisons of
[game-object reads and archive sweeps](CAMPAIGN_LOOKUPS.md),
[camera plane tests](VIEW_PLANES.md),
[material requests in pass order](ORDERED_BINDINGS.md),
[material ordering and camera flag clearing](SUBMISSION_ORDER.md)
and [repeated shader and texture bindings](QUEUE_BINDINGS.md).
Keep all other options fixed when comparing a pair.
See the [Linux splash worker and pipeline state measurements](PIPELINE_STATE.md)
for isolated startup and per-draw costs. The [camera matrix checks](CAMERA_PRODUCTS.md)
cover reuse across meshes in the same view.

## Prerequisites

* Follow [the engine instructions](../../ENGINE.md) to create separate builds. Use the same revision, compiler, release flags, SDKs and game data except for the variable under test. Keep the generated provider markers and any PhysX profiles in place.
* Use a 64-bit Linux machine with Vulkan, Xvfb, `xvfb-run`, `xauth`, XTest, Python 3.10+ and Pillow. The layer uses a single graphics queue with timestamp queries. Point the Vulkan loader at the intended driver before running. The layer reports its device in each private game log.
* Prepare two offline **copies** of a `Characters` folder, each containing one character with exactly one valid save slot. Keep the character metadata. The English menu must offer Resume. Use a quiet room in Elven Ruins and a forest trail in Forest Clearing, with the normal red portrait ring, default controls and a stationary party. The game must accept I for the inventory and A for turning. The visual checks are specific to these conditions.
* Use the same installation and converted tree cache for both builds. Choose a new output path outside your builds, saves, game installation and checkout. The runner creates a private working profile per launch. Its result folders can contain saves, links to local assets, screenshots, command logs and device details. Keep them private.

## Build the optional layer

Set `BENCH` to a separate CMake build directory. The benchmark uses an ordinary Vulkan layer manifest in the build tree. No system installation is needed. The following configuration also builds the optional API counters, which need Vulkan 1.4 headers. Omit `-DDAO_CAMPAIGN_COUNTERS=ON` if you only want timings.

```sh
cmake -S native -B "$BENCH" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DDAO_CAMPAIGN_BENCHMARK=ON -DDAO_CAMPAIGN_COUNTERS=ON \
    -DDAO_TEST_PRESENT=ON
cmake --build "$BENCH"
xvfb-run -a ctest --test-dir "$BENCH" --output-on-failure
LAYER="$BENCH/benchmarks/campaign"
```

The window test checks a known center pixel and 75 timestamped frames across three sizes. It also checks one indexed draw per frame for the counter build. The statistics tests need no game installation.

## Run a comparison

Set `DIRECT` and `DXVK_BUILD` to your two game build directories, `GAME` to the install, `TREES` to the cache, `OUT` to a new private results path, and `INDOOR` and `FOREST` to the two private `Characters` copies. The runner starts a new Xvfb display for each game process. Leave other applications off the benchmark GPU and avoid concurrent game instances.

```sh
TOOL=native/benchmarks/campaign
python3 -B "$TOOL/run.py" --direct "$DIRECT" --dxvk "$DXVK_BUILD" \
    --layer "$LAYER" --game "$GAME" --trees "$TREES" \
    --indoor "$INDOOR" --forest "$FOREST" --output "$OUT"
python3 -B "$TOOL/report.py" --csv "$OUT/timings.csv"
```

Pass `--smoke` to the runner first with a different output path for two short, unscored forest checks. On a machine with a single NVIDIA GPU, `--nvml` samples device 0 twice a second. It reads utilization, memory activity, graphics clock and board power. These are device-wide estimates. The runner separately measures game-process CPU seconds using Linux process statistics.

For two direct Vulkan revisions, substitute `--baseline "$OLD_DIRECT"` for `--dxvk "$DXVK_BUILD"` in the runner and add `--baseline` to the report command. Use separate build trees with the same dependencies and compiler flags. Keep each build’s `engine/vulkan/libdao_game_vulkan.so` in place. The runner checks the live executable and library against the selected build tree through Linux procfs, records both SHA-256 digests privately, and rejects identical or changing builds. The default revision comparison measures 1080p across two saves in 16 launches. Each build goes first twice per area. Use `--movement` for another 16 launches. The report shows the current build relative to the baseline.

The default DXVK experiment uses 32 launches. It covers two saves and two resolutions, 1280 × 800 and 1920 × 1080. Four rounds put each condition in each time slot once. Each renderer goes first twice per condition. Use `--uhd` on both commands with a new output directory for the separate 3840 × 2160 experiment. It uses 16 launches.

Use `--movement` on both commands with a new output directory to measure running at 1920 × 1080. This takes four pairs per area, 16 launches in total. The runner holds W and A together to move forward while turning left. Each 16-second measurement follows a seven-second warm-up. The runner captures the party at rest, in motion before and after the timed window, and after releasing the keys. It checks the input timestamps and HUD. Inspect these images before accepting a run. Choose open ground with enough room to turn, clear of enemies, dialogue triggers and area exits. The game controls collision and animation, so an input trace cannot guarantee the same path on two runs.

To check the character preview fix, use `--inventory-check` on both commands with a new output directory. This smaller comparison has two 1080p pairs per area, with the backend order reversed on the second visit. It uses the same timing windows as the main test. After the final camera capture, it opens and closes inventory five more times per launch. Each transition requires the expected view and a new readback outside the timed windows. Across eight launches this tests 48 openings and 48 closings, counting the ordinary timed visit. Keep this retest separate from the four-round results.

For a longer movement check, pass `--sustained` to both commands in place of `--movement`. This uses eight launches with two pairs per area and reverses the build order on the second visit. Each run measures 60 seconds after the same seven-second warm-up. Check the route, party and HUD in both captures. Keep these timings separate from the 16-second test, particularly when investigating periodic slowdowns.

For API counts, use the same runner arguments with `--counts --layer "$LAYER/calls"` in place of the normal layer and choose a new output path. Run `python3 -B "$TOOL/counts.py" "$OUT/runs" --write "$OUT/call-counts.csv"`. This collects four short 1080p trials. Counts describe calls recorded per present over a window. DXVK can record commands on other threads, so work can cross a frame boundary. A descriptor write is one `VkWriteDescriptorSet` entry. Descriptor buffer offsets, update calls, writes and set binds measure different operations. Never add them together as a cost estimate.

The counter mode also enables the direct device's sampled draw trace. The `engine_samples` column counts the frames that the engine logged within the interval, normally one in 60. The `median_*` columns use only those samples. Blank cells mean there were no engine samples, including on DXVK. The skin count uses the blend-index declaration. The overlay count includes every draw with alpha blending on and depth testing off. Uploaded bytes count data copied through the renderer's upload path. These figures describe the application workload and do not measure hardware bandwidth.

If a game process fails, preserve the failed trial and record the failure alongside the timings. Repeat the whole adjacent pair using fresh profiles. For example, add `--pair r4p3` and use a new output path to repeat `r4p3a` and `r4p3b` in their scheduled order. This mode produces raw trials only. Run any remaining pairs the same way. Build a separate review directory with one complete, adjacent pair per scheduled slot and run `report.py --trials` on it. Do not substitute part of a run or pair two different repetitions. The runner refuses to reuse an existing output directory.

## Optional Clang profile training

The game and Vulkan library can use Clang's profile-guided optimization (PGO). Keep a normal Release build for comparison. Install the matching compiler-rt profiling runtime and LLVM tools, such as Clang 19, `libclang-rt-19-dev` and `llvm-19`. Use a single source checkout and the same compiler, dependencies and options for all builds. Store the instrumentation build, raw counters, merged profile and final build in private directories outside the checkout. Recollect the profile when the code or build configuration changes.

Run these commands in Bash from the repository root with the variables from [the engine instructions](../../ENGINE.md#build-and-launch) and the save, layer and cache paths above. Set `PRIVATE` to an absolute, writable directory without spaces. The two runs use copied saves and the ordinary timing layer. Each runs the fixed view, inventory and camera turn for eight seconds each after warm-up. Movement is reserved for evaluation. Neither run contributes benchmark results.

```bash
umask 077
TOOL=native/benchmarks/campaign
TRAIN="$PRIVATE/training"
INSTRUMENTED="$PRIVATE/instrumented"
PGO="$PRIVATE/optimized"
common=(-S native -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++-19
        -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld-19 -DCMAKE_SHARED_LINKER_FLAGS=-fuse-ld=lld-19
        -DDAO_ENGINE=ON -DDAO_ENGINE_VULKAN=ON -DDAO_ENGINE_SDK="$SDK"
        -DDAO_D3D9_HEADERS="$D3D_HEADERS" -DDAO_PHYSX_ROOT="$PX" -DDAO_GAME_ROOT="$GAME")
cmake "${common[@]}" -B "$INSTRUMENTED" \
    -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -fprofile-generate -fprofile-update=atomic"
cmake --build "$INSTRUMENTED" --target dao_game --parallel 4
python3 -B "$TOOL/run.py" --direct "$INSTRUMENTED" --collect-profile \
    --layer "$LAYER" --game "$GAME" --trees "$TREES" \
    --indoor "$INDOOR" --forest "$FOREST" --output "$TRAIN"
llvm-profdata-19 merge -o "$TRAIN/game.profdata" "$TRAIN"/runs/t*/profiles/*.profraw
llvm-profdata-19 show "$TRAIN/game.profdata"
cmake "${common[@]}" -B "$PGO" \
    -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -fprofile-use=$TRAIN/game.profdata"
cmake --build "$PGO" --target dao_game --parallel 4
```

Inspect the training captures and check the compiler output for mismatched profiles. The profile files contain local execution counts and symbol names. Keep them private. Use `--direct "$PGO" --baseline "$DIRECT"` to compare the two builds from the same source with fresh result directories. Check both the three-view schedule and `--movement`. Testing on other areas and saves helps identify regressions from workload-specific tuning.

## Denerim and large encounters

`denerim.py` compares two direct Vulkan builds using real campaign area transitions. This is a staged workload. Use one private copy of a `Characters` directory with an early Dalish forest save, in exploration with no dialogue, tutorial or pending transition. Scene files must include the Denerim market, City Gates and Palace District. Both builds must include the same opt-in [scenario hook](scenario.cpp). The [T4 comparison](../../../evidence/phase6/denerim-t4.md) uses the game at `801e1287c6` as its control. This commit contains the scenario hook, Linux entry point, CMake option and test harness before the performance work.

| Area | Input | Warm-up | Measured | Party |
| --- | --- | ---: | ---: | --- |
| Denerim market | Hold W and A and circle the market | 7 s | 60 s | Normal |
| City Gates and Palace District | Stationary, AI combat | 1 s | 5 s each | Normal |
| City Gates and Palace District stress | Stationary, AI combat | 3 s | 24 s each | Test-only 1 HP minimum |

The normal battles sample the opening seconds of combat before the early party is overwhelmed. The two longer runs call the game's immortality setter once on living party members at entry. They keep enemy and ally AI, effects and health updates running and change who can die. Evaluate the two workloads separately. The executable contains no scene hook unless built with `DAO_CAMPAIGN_SCENARIOS=ON`. Use a separate ordinary build for play.

From the repo root, use the `common` Bash array and private directories from the Clang example. The optional x86-64-v3 flags require AVX2 and the rest of the v3 instruction set on the **target** CPU. Drop `-march=x86-64-v3` on older machines. Use the same Clang major version for the profiling runtime, compilation and `llvm-profdata`.

To recreate the control, use the forest and indoor training procedure above from the control checkout. Set `TRAIN` to that output directory and use absolute paths for the game and dependencies. If you already have two scenario-enabled builds, supply their paths to the final command.

```bash
umask 077
CONTROL="$PRIVATE/denerim-control"
OLD_DIRECT="$PRIVATE/control-build"
git worktree add --detach "$CONTROL" 801e1287c6
# Run the forest and indoor training commands above in this checkout if needed.
(
    cd "$CONTROL"
    cmake "${common[@]}" -B "$OLD_DIRECT" -DDAO_CAMPAIGN_SCENARIOS=ON \
        -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -fprofile-use=$TRAIN/game.profdata"
    cmake --build "$OLD_DIRECT" --target dao_game --parallel 4
)
```

Train the optimized build from the current checkout and run both versions on one machine.

```bash
umask 077
SCOUT="$PRIVATE/city-training-build"
CAPTURES="$PRIVATE/city-training"
CITY="$PRIVATE/city-bench"
OUT="$PRIVATE/city-runs"
scenario=(-DDAO_CAMPAIGN_SCENARIOS=ON)
cpu="-march=x86-64-v3 -ffp-contract=off -fno-semantic-interposition"
cmake "${common[@]}" "${scenario[@]}" -B "$SCOUT" \
    -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -fprofile-generate -fprofile-update=atomic $cpu"
cmake --build "$SCOUT" --target dao_game --parallel 4
inputs=(--layer "$LAYER" --game "$GAME" --trees "$TREES" --saves "$FOREST")
python3 -B "$TOOL/denerim.py" --collect-profile --direct "$SCOUT" \
    "${inputs[@]}" --output "$CAPTURES"
llvm-profdata-19 merge -o "$CAPTURES/city.profdata" "$CAPTURES"/runs/*/profiles/*.profraw
flags="-O3 -DNDEBUG -fprofile-use=$CAPTURES/city.profdata $cpu -flto=thin"
cmake "${common[@]}" "${scenario[@]}" -B "$CITY" -DCMAKE_CXX_FLAGS_RELEASE="$flags"
cmake --build "$CITY" --target dao_game --parallel 4
python3 -B "$TOOL/denerim.py" --baseline "$OLD_DIRECT" --direct "$CITY" \
    "${inputs[@]}" --output "$OUT" --nvml
```

Use `--nvml` only with a single NVIDIA GPU. For an unscored check, pass `--smoke` with a fresh output path. The training pass has three 11-second samples. Timings come exclusively from the paired release builds. The order of the five cases rotates and the first build alternates for each case. Keep the cache between launches. Timed windows have no image readback. After each run review the private before and after images, and after an invalid attempt repeat the entire pair using `--pair d1p1` (substitute the failed pair ID) in a new directory. Preserve the failed data.

The aggregate CSV reports one row per timed launch. It includes measured distance in the market, party protection counts and nearby combat activity. The 1% low uses 1000 divided by the mean of the slowest 1% of GPU completion intervals in milliseconds, rounding the number of frames up. This includes idle time between frames. `host_low1_fps` measures the same tail at CPU presentation. `p99_ms` is the percentile cutoff.

The launcher prints CPU allocation and saves it as `cpu_layout` in each private `trial.json`. The city CSV carries `logical_cpus`, `reported_cores` and `quota_cpus` so the report can reject mixed allocations even after export. Compare the number of logical CPUs allowed by affinity, the number of distinct cores reported by Linux and the most restrictive visible cgroup v2 CPU quota. A quota of 1.5 permits an average of 1.5 CPU seconds per second across all threads. `max` means no visible limit and a null value means unknown. A VM can report four cores without guaranteeing exclusive access to four physical cores. Keep the host and CPU allocation fixed within each comparison.

Compare each build with the other launch in its pair on the same machine. The summary reports the median of the per-pair percentage changes. Higher 1% lows and lower p99 frame times indicate smoother pacing. `gaps_over_double_median` counts intervals longer than twice that launch's median. `longest_double_median_streak` counts the longest consecutive sequence of those intervals. A faster run can have more such gaps as its median falls, so check the actual times too. Keep logs, captures, raw profiles, saves and shader caches private.

`python3 -B "$TOOL/city_report.py" --csv "$OUT/timings.csv"` checks the schedule and summarizes the exported values. To recompute them from private data, first assemble a directory with one complete pair per scheduled ID. Replace both folders of every failed pair with the corresponding repeat. Then run `python3 -B "$TOOL/city_report.py" --runs "$SELECTED" --export "$OUT/audited.csv"`. The raw audit also checks the build identities, device, settings, warm-up and gameplay evidence.

Linux CPU pressure gives the percentage of the interval during which at least one runnable task on the host was waiting for CPU time. The busiest game thread is the one with the largest increase in CPU time across the interval. Its runnable wait percentage uses the scheduler's queue counter. When the kernel omits those counters the corresponding fields can be empty or zero. These diagnostic counters are sampled outside the timed window.

### Compare switch settings in one build

To isolate [game-object reads and archive sweeps](CAMPAIGN_LOOKUPS.md), use
the current scenario-enabled `CITY` build for every launch. The same executable
and Vulkan library must run throughout the comparison.

```bash
OUT="$PRIVATE/city-lookups"
python3 -B "$TOOL/denerim.py" --lookup-test both --direct "$CITY" \
    "${inputs[@]}" --output "$OUT"
python3 -B "$TOOL/city_report.py" --lookup-test both --runs "$OUT/runs"
```

The `direct` side enables all three optimizations. Choose the baseline with
`--lookup-test` and supply the same choice when auditing runs or reading the
exported CSV. The `both` baseline disables the game-object and archive changes
together. Use `objects`, `archives` or `materials` for a separate comparison
that disables only game-object reads through the index, the open-archive
shortcut or the ordered material plan, respectively. A raw audit checks
that each launch reported the requested settings exactly once. The CSV
records the choice and settings but has no raw logs or binary identities.
Ordinary `--baseline` comparisons continue to require two different builds.

### Trace a slow Denerim update

Use a separate build for diagnosis. With the variables from the Denerim example above, run one full market route as follows.

```bash
TRACE="$PRIVATE/city-trace-build"
TRACE_OUT="$PRIVATE/city-trace-market"
cmake "${common[@]}" "${scenario[@]}" -B "$TRACE" -DDAO_CAMPAIGN_TRACE=ON \
    -DCMAKE_CXX_FLAGS_RELEASE="$flags"
cmake --build "$TRACE" --target dao_game --parallel 4
python3 -B "$TOOL/denerim.py" --trace-updates market --direct "$TRACE" \
    "${inputs[@]}" --output "$TRACE_OUT"
```

The other workloads are `gates`, `palace`, `gates_stress` and `palace_stress`. Use a fresh output directory for each run. The stress cases have the same party health floor as the paired tests. Keep the captures and logs private. The trace adds timing and logging overhead. The runner marks the launch as a diagnostic and excludes it from the score table.

Traces default to 1920×1080. On a machine using software Vulkan, `--trace-resolution 1024x768` or `--trace-resolution 1280x720` can make the diagnostic easier to run. Lower resolutions can change camera coverage and visible work. Scored trials always use 1920×1080.

`updates.csv` contains whole game updates inside the measurement window, with start times relative to that window. Sort by `wall_ms` to locate spikes. Compare `cpu_ms` with elapsed time to distinguish work on the game thread from time off CPU. Where Linux exposes the counter, `runnable_wait_ms` estimates how long that thread was ready to run but waiting for a processor. A blank cell means the counter was unavailable. Blocking, scheduling and clock sampling can all contribute to `off_cpu_ms`.

`stages.csv` compares each stage's mean against its mean on the same slowest 1% of updates, ranked by elapsed time. Stages are exclusive. For example, `game` excludes nested `detail` work, and `render` excludes `visibility`, which includes drawing visible objects. `render_wait` includes deferred cleanup after waiting for the render thread. `physics_steps` counts completed substeps of the selected physics provider and `model_swaps` counts transfers from one animated model to its replacement. A game update can overlap rendering on another thread. Use the ordinary paired runs for GPU completion intervals and FPS.

`presents.csv` links consecutive presentations to `updates.csv` via the command ring's sequence number. Start with a long `gpu_gap_ms` and follow the same command back through the render thread to the update that queued it.

* `submit_gap_ms` is the time between the game thread queuing two presents. `queued_to_render_ms` measures the current command's delay until playback.
* `render_gap_ms` measures the time between the render thread starting those commands. `render_thread_cpu_ms` measures its CPU use between the same two points. This cell is blank if the worker changed.
* `present_ms` and `present_cpu_ms` cover the current present command. The Vulkan layer records its host timestamp inside that call. `host_gap_ms` and `gpu_gap_ms` use consecutive timestamps on their respective clocks.

These intervals overlap. Adding them would double count work. The trace excludes partial updates at the window boundaries and omits intervals that would bridge a missing frame. The reader checks that each matched call contains exactly one host timestamp. An unusually long gap can originate in previous work still in flight.

`present-tail.csv` ranks the matched presentations by `gpu_gap_ms` and selects the slowest 1%, rounding up and keeping later frames on a tie. It counts physics steps and game-thread delays on the update that submitted each selected command. `tail_runnable_samples` counts available scheduler readings. `double_median` counts all intervals strictly longer than twice the matched median. A missing frame breaks a streak. The `same_*` fields describe the command at the end of the largest gap. Blank values indicate unavailable measurements.

On Linux, `host.csv` records how much time the hypervisor withheld from the available virtual CPUs. The runner samples the kernel's steal counters about every 100 ms and groups updates by their midpoint. `steal_pct` is the percentage of available CPU time lost across the whole allowed CPU set. This is a coarse measure of VM contention. It cannot identify which thread lost time. Some machines always report zero. If the counters are unavailable the file is omitted.

### Compare campaign physics providers

Use two [direct Vulkan builds](../../ENGINE.md#build-and-launch) from one checkout, both with `DAO_CAMPAIGN_SCENARIOS=ON` and matching compiler options. Set `REF` to the PhysX build and `BOX` to the standalone Box3D build. Leave the static ray observer and recording options off. The reporter checks for identical Vulkan libraries and verifies the selected physics provider against the process's loaded libraries. Use the Bash variables and array `inputs` from the Denerim instructions.

```bash
OUT="$PRIVATE/physics-pairs"
python3 -B "$TOOL/denerim.py" --check-physics --baseline "$REF" --direct "$BOX" \
    "${inputs[@]}" --output "$OUT"
# Review both captures per trial. Replace failed pairs together as described above.
SELECTED="$OUT/runs"
python3 -B "$TOOL/physics_report.py" --runs "$SELECTED" --export "$OUT/physics.csv"
```

Add `--nvml` to the first command only for a single NVIDIA GPU. The aggregate records process RSS, peak memory, CPU use and GPU completion intervals. For physics CPU time use a **separate unscored launch**. Set `TRACE` to a build with `DAO_CAMPAIGN_TRACE=ON` and either provider.

```bash
TRACE_OUT="$PRIVATE/physics-trace-box-market"
python3 -B "$TOOL/denerim.py" --check-physics --trace-updates market --direct "$TRACE" \
    "${inputs[@]}" --output "$TRACE_OUT"
python3 -B "$TOOL/physics_report.py" --trace "$TRACE_OUT/runs/trace" \
    --export "$TRACE_OUT/cost.csv"
```

Repeat `--trace` with more trial directories for additional rows. The runner enables `DAO_TRACE_BOX3D` for a Box3D trace. The amortized CPU time includes updates with zero steps. The one-step distribution includes only updates with one completed step. For exact controller inputs, enable `-DDAO_CONTROLLER_RECORD=ON` in a separate build and add `--record-moves` to an unscored trace. Keep `runs/trace/moves.csv` private and follow the [replay instructions](../../tests/controller_replay.md). Timing comparisons alone cannot establish movement equivalence.

### Measure the integration and post-step CPU cost in Box3D

For an unscored standalone Box3D launch, add `--solver-cpu` to
`--trace-updates`. The flag enables provider verification and the two
Box3D probes. Use a new result directory for every trial.

```bash
TRACE_OUT="$PRIVATE/solver-cpu-market"
python3 -B "$TOOL/denerim.py" --trace-updates market --solver-cpu --direct "$TRACE" \
    "${inputs[@]}" --output "$TRACE_OUT"
python3 -B "$TOOL/physics_report.py" --trace "$TRACE_OUT/runs/trace" \
    --export "$TRACE_OUT/cost.csv"
```

* Integration measures CPU on the thread that calls `b3World_Step`.
  Post-step work includes pose and velocity corrections, conversion of
  movement events, remaining direct readbacks and joint checks. It excludes
  preparation and gameplay contact collection.
* The reporter includes steps wholly inside the measurement window.
  The game update and solver clocks can span different boundaries. Their
  sample counts can differ. Do not add the two costs to game update CPU.
* The per-body metric divides each post-step duration by that step's
  moving body count before taking the median and p99. A step with zero
  moving bodies contributes only to whole-step timings.
* The raw diagnostic writes `scene solver_cpu`, monotonic start and end in
  nanoseconds, integration and post-step thread CPU in nanoseconds and
  the moving body count. Older traces and PhysX runs leave the duration
  columns blank. The existing `scene solver` timing fields are unchanged.

The solver time includes the cost of reading the clocks. It cannot reveal
work on other threads or predict rendered FPS. In a manually launched
diagnostic game, both `DAO_TRACE_BOX3D=1` and `DAO_TRACE_BOX3D_CPU=1` must
be set to read thread CPU clocks. These probes are compiled only for a
Box3D campaign with `DAO_CAMPAIGN_TRACE=ON`.

The [kinematic and trigger checks](KINEMATICS.md) used separate probes
at these stages. A Linux City Gates trial with software Vulkan verified
the CLI and CSV export with 13 full solver intervals and 12 steps in
whole updates. An earlier attempt failed the one-second activity sample
limit during concurrent builds. Keep this check enabled when replaying
locally. The difference in interval counts comes from the independent
window boundaries.

### Compare Box3D with live campaign queries

Use the same private inputs, compiler and Linux PhysX installation as the Denerim run. Set `BOX_SOURCE` to the [pinned Box3D checkout](../../PHYSICS.md). Build a separate diagnostic executable.

```bash
BOX="$PRIVATE/city-box3d-build"
cmake "${common[@]}" "${scenario[@]}" -B "$BOX" \
    -DDAO_CAMPAIGN_PHYSICS=PHYSX -DDAO_BOX3D_ROOT="$BOX_SOURCE" -DDAO_CAMPAIGN_BOX3D_AUDIT=ON
cmake --build "$BOX" --target dao_game --parallel 4
python3 -B "$TOOL/denerim.py" --box3d-audit --direct "$BOX" \
    "${inputs[@]}" --output "$PRIVATE/city-box3d"
```

The runner enables `DAO_BOX3D_AUDIT=1` for one traversal and each of the four combat cases. Check the same before and after images as for the timing runs. The output `static-rays.csv` contains four rows per workload. The observer records the Box3D result before and after the vertical box-edge correction, with and without the caller's collision filters. All four rows use identical inputs. Count those rays once. Only complete slices inside the measurement window contribute. The extra physics work makes these runs unsuitable for frame-time comparisons.

## How to interpret the data

* The game uses the offline launch settings with sound, introductory movies, tutorials and VSync disabled. The test requests graphics detail 3 and texture pack 1. Timed windows last 16 seconds by default and 60 seconds in `--sustained` mode. Warm-up lasts at least 5 seconds for the fixed camera and inventory and at least 7 seconds for turning and running. Captures bracket every window and are excluded from scoring. Loading, first use of a shader and visible display latency need separate measurements.
* The layer uses three real device-local color images. It signals acquire, waits on the game's presentation semaphores and records a bottom-of-pipe timestamp. Fences protect reuse. The layer samples a host monotonic clock when the game calls present. Both paths include the game's final image generation and the common layer overhead. Desktop compositing, display scanout and production FIFO pacing are outside the measurement.
* Each window selects the same sequence of presents on both clocks. FPS is the number of completed intervals divided by elapsed GPU timestamp time. A completion interval includes gaps when the CPU has no work queued. It does **not** isolate GPU execution time. The host rate is a cross-check. The reporter rejects missing frame numbers, clock reversals, unverified or short runs, unexpected settings, in-window readbacks and incomplete pairs.
* The 1% and 0.1% lows use 1000 divided by the mean of the slowest corresponding fraction of intervals in milliseconds, rounded up to a whole number of intervals. A 0.1% low may have only a few observations. The p99 uses the nearest-rank frame time. Read the medians alongside the underlying rows.
* The `over_300hz_budget`, `over_240hz_budget`, `over_144hz_budget`, `over_120hz_budget`, `over_60hz_budget` and `over_30hz_budget` columns count intervals longer than the corresponding frame budget. Divide each count by `intervals` to find the miss rate. A 300 FPS average can include many frames taking longer than 3.33 ms.
* The first GPU stamp in the window starts a series of non-overlapping one-second intervals. `whole_seconds` excludes a partial last second. `seconds_at_300` counts how many complete seconds reached at least 300 completions, and `min_1s_fps` gives the slowest complete second. Completions on a boundary count toward the preceding second.
* For runs with those columns, `report.py` shows three ways to check the 300 FPS target for each build, resolution and activity. It counts runs that averaged at least 300 FPS, counts full seconds that reached 300, and shows the percentage of all measured intervals within 1/300 of a second. This last figure includes intervals from the final partial second. Older CSVs without second counts still support the paired comparison.
* Check the 1% lows and longer intervals separately. The report counts windows with a 1% low of at least 144 FPS and intervals exceeding 1/60 and 1/30 of a second. An interval over 33.33 ms counts in both columns. The time limits in the headings are rounded for display. A long hitch can occur even in a second with more than 300 frames.
* The tables show median FPS for each build across the repeated runs. Relative changes use the geometric mean of paired ratios of the current build to the reference. The overall comparison weights workloads equally. A ratio of the two displayed medians can differ from the paired result.

Review the private menu, gameplay and inventory captures for each pair before trusting the totals. A spinning camera follows wall-clock input, so individual frames can show different angles. The script checks basic HUD and inventory features. It cannot establish pixel or gameplay equivalence. The runner and raw log importer check that the driver path matches the requested build and that the reported device, timestamp properties and image format stay consistent. Use a machine with one visible GPU because two identical models can report the same name.

To rebuild an aggregate CSV after review, run `python3 -B "$TOOL/report.py" --trials "$OUT/runs" --write "$OUT/reviewed.csv"`. Only publish the aggregate rows after checking them. The scripts never upload files.
