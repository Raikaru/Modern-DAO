# Benchmark the Linux campaign

[300 FPS tests on a Colab T4](../../../evidence/phase6/vulkan-throughput.md) · [Earlier resolution tests](../../../evidence/phase6/campaign-t4.md) · [Build both game backends](../../ENGINE.md) · [Synthetic viewer test](../RENDER.md)

Use this harness to compare two release builds of `dao_game` under the same Linux game loop. Compare direct Vulkan with DXVK Native or an earlier direct Vulkan revision. The main experiment loads a private campaign save, renders the party and HUD, opens the inventory, closes it and holds A to turn. A separate experiment moves the player character. An offscreen Vulkan layer replaces desktop presentation for both builds. No frame limiter or display refresh rate applies.

## Prerequisites

* Follow [the engine instructions](../../ENGINE.md) to create separate direct and DXVK Native builds. Use the same revision, compiler, release flags, SDKs and game data. Keep the generated PhysX profiles in place.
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
