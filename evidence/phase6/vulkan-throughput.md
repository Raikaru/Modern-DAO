# Linux campaign performance after the Vulkan changes

[Denerim crowds and battles](denerim-t4.md) · [Run the tests](../../native/benchmarks/campaign/README.md) · [Previous T4 experiments](campaign-t4.md) · [Build the Linux game](../../native/ENGINE.md)

**The final Linux build averaged 419.1 FPS while running at 1080p on a Tesla T4.** With Clang profile-guided optimization (PGO), it averaged over 300 FPS in all 16 test windows, including inventory. The 1% low reached 144 FPS in 14 of 16. During movement, 212 of 240 complete seconds reached 300 FPS. The slowest second delivered 211 frames and the longest single interval was 67.76 ms.

**One-minute runs** · Each row has its own control. Compare results across a row. The last row measures compiler feedback on the final game revision.

| Comparison | Reference FPS | Direct FPS | Direct 1% low | Seconds at 300+ |
| --- | ---: | ---: | ---: | ---: |
| Earlier Vulkan → optimized with PGO | 230.8 | 435.4 | 163.7 | 221/240 |
| DXVK Native → direct, both ordinary Release | 341.9 | 403.2 | 157.8 | 209/240 |
| Final direct Release → final direct with PGO | 387.2 | 419.1 | 160.5 | 212/240 |

Each rate in this summary is a geometric mean over four launches. The first comparison includes a 211 ms hitch on a build from before the fade timing fix. [Final build consistency](#how-often-the-final-build-met-the-targets) lists the results for every activity.

These are offscreen results from the native Linux game with its own Vulkan backend and real game data. The two areas were quiet and the party was out of combat. Battles, crowded towns and desktop presentation need separate measurements. The targets here are a 300 FPS average and a 144 FPS 1% low. Track individual stalls above 33.33 ms separately. A locked 300 FPS would require every frame to fit within 3.33 ms.

## Earlier and optimized builds

[Movement data](vulkan-running.csv) · [Fixed view, inventory and turn data](vulkan-views.csv)

The primary 16-second experiment compared the earlier Vulkan release with the optimized build before the VSync and fade fixes. Running while turning went from 222.4 to 431.7 FPS and the 1% low rose from 82.3 to 170.1 FPS across both areas. All eight optimized movement runs averaged more than 300 FPS. Of the 126 complete seconds, 112 reached 300 FPS.

Each cell in the two build columns gives **median FPS / median 1% low FPS** over four launches. Change is the geometric mean of four paired FPS ratios, so it may differ from the ratio of the displayed medians. Wins count paired runs in which the optimized build was faster. The final column counts full seconds at 300 FPS or above on that build.

| Area | Activity | Earlier | Optimized + PGO | FPS change | Wins | Seconds at 300+ |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Forest Clearing | Running | 176.0 / 70.3 | 402.2 / 160.9 | +127.7% | 4/4 | 52/63 |
| Elven Ruins | Running | 281.3 / 99.5 | 465.2 / 182.6 | +65.5% | 4/4 | 60/63 |
| Forest Clearing | Fixed view | 152.0 / 63.3 | 388.7 / 166.9 | +156.1% | 4/4 | 53/64 |
| Elven Ruins | Fixed view | 194.4 / 75.8 | 360.3 / 153.0 | +83.9% | 4/4 | 49/64 |
| Forest Clearing | Camera turn | 178.0 / 66.5 | 427.9 / 161.8 | +136.6% | 4/4 | 58/64 |
| Elven Ruins | Camera turn | 292.8 / 93.6 | 504.7 / 192.0 | +75.6% | 4/4 | 63/64 |
| Forest Clearing | Inventory | 152.6 / 63.1 | 314.5 / 147.1 | +103.1% | 4/4 | 45/62 |
| Elven Ruins | Inventory | 153.4 / 65.8 | 312.5 / 150.5 | +105.5% | 4/4 | 48/63 |

All 32 paired windows improved in both FPS and 1% lows. Of the 32 optimized windows, 31 averaged over 300 FPS. One forest inventory run averaged 284.3 FPS. The table includes it.

### Consistency

The first two numeric columns combine both areas by geometric mean and show earlier → optimized. The range, frame budgets and slowest second describe the optimized build. The budget percentages weight each individual interval equally.

| Activity | FPS | 1% low FPS | Run averages | ≤3.33 ms | ≤4.17 ms | ≤6.94 ms | Slowest second |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Running | 222.4 → 431.7 | 82.3 → 170.1 | 392.4–469.8 | 92.5% | 96.7% | 99.87% | 257 |
| Fixed view | 171.7 → 372.6 | 68.9 → 158.5 | 340.5–407.6 | 82.6% | 94.3% | 99.80% | 228 |
| Camera turn | 228.1 → 465.0 | 79.2 → 176.0 | 408.4–527.8 | 93.9% | 97.7% | 99.88% | 222 |
| Inventory | 152.1 → 310.7 | 64.4 → 147.3 | 284.3–324.4 | 79.6% | 83.7% | 99.69% | 200 |

During movement, 4,162 of 55,432 optimized intervals exceeded the 300 Hz budget. Only 73 exceeded the 144 Hz budget and one exceeded the 60 Hz budget. The longest was 21.48 ms. The earlier build missed those budgets 18,641, 2,310 and 18 times in 29,260 intervals.

Mean process CPU time per frame fell from 7.78 to 3.33 ms during movement. Summed CPU time across threads can exceed elapsed frame time. Mean sampled GPU utilization rose from 34.0% to 67.7%. Changes on the CPU side made it possible to submit more GPU work.

## Separating the changes

1. The [previous release](https://github.com/Raikaru/Modern-DAO/commit/37cef929880cc6c60ced30c9347c79b257573c6a) is the direct Vulkan baseline. Each experiment reran its own reference on the same VM.
2. The [first pass](https://github.com/Raikaru/Modern-DAO/commit/646840efbf4343359e9f0401223f888e428d37ea) used ordinary Clang Release builds on both sides. Movement improved from 221.8 to 385.3 FPS (+73.7%), with 1% lows up from 75.1 to 150.5 FPS. All eight runs passed 300 FPS without compiler profile feedback. See the [first-pass data](vulkan-first-pass.csv).
3. The [next pass](https://github.com/Raikaru/Modern-DAO/commit/7a0434eddbb21349433dfdbff7b5f467380025d7) added command batching, UI and sampler changes, and a link fix. The primary tables above compare this build with Clang profile-guided optimization (PGO) against the previous release. Separate, unscored launches exercised the same areas for eight seconds each of fixed view, inventory and turning. The training excluded the running input. Profile feedback affects the game and its Vulkan library.
4. The [window change](https://github.com/Raikaru/Modern-DAO/commit/ff34c438c3d36610b76ff99a7301ad409fe9d31a) carries the game's VSync request through device creation and reset. Before that change the direct renderer always requested FIFO. The benchmark layer accepts both modes without waiting for refresh, so the primary measurements exclude the effect of this fix on desktop presentation.

## One minute of movement

[Minute runs](vulkan-minute.csv) · [Same engine with DXVK Native](vulkan-dxvk-minute.csv)

These trials use two pairs per area. The first compares the previous release to the optimized Vulkan build at the window change, with a freshly collected compiler profile. The second holds compiler settings and game code constant and changes the backend. Each pair of numbers in the tables shows median FPS and median 1% low.

The party followed continuous player inputs. In the ruins, nearby scenery partially obscured the view in several end captures on both backends. The runs cover the same area and actions with some variation in the visible objects. This limits conclusions about small differences.

### Full update including compiler feedback

| Area | Activity | Earlier | Optimized + PGO | FPS change | Wins | Seconds at 300+ |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Forest Clearing | Running | 185.5 / 68.6 | 406.1 / 157.2 | +119.1% | 2/2 | 104/120 |
| Elven Ruins | Running | 287.3 / 97.7 | 466.9 / 170.8 | +62.5% | 2/2 | 117/120 |

Across the two areas, the geometric mean went from 230.8 to 435.4 FPS (+88.7%). The 1% low went from 81.8 to 163.7 FPS (+100.0%). The optimized build met 300 FPS in 221 of 240 complete seconds. Its slowest second delivered 240 frames. Of 104,765 intervals, 91.9% fit the 300 Hz budget, 96.8% fit the 240 Hz budget and 99.87% fit the 144 Hz budget. The longest took 210.94 ms.

**One significant hitch remains in the results.** During the 39th second of the ruins run `s1p2b`, the host interval between presents was 212.55 ms and the corresponding GPU completion interval was 210.94 ms. That second still contained 382 completed intervals. This shows why a one-second FPS count can miss a visible hitch. The test took no captures in that interval. The timestamps alone cannot distinguish a stall in the game, a driver wait or a delay on the VM. The longest interval on the earlier build was 65.21 ms. Both builds had one interval over 33.33 ms across their four minutes.

### Renderer comparison with ordinary Release flags

Both builds used the same game optimizations, including the queue and memory pool changes. Neither build used profile feedback. DXVK Native 3.1.1 translates the Linux game's Direct3D 9 calls to Vulkan.

| Area | Activity | DXVK Native | Direct Vulkan | FPS change | Wins | Seconds at 300+ |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Forest Clearing | Running | 308.9 / 103.8 | 376.0 / 145.7 | +21.8% | 2/2 | 96/120 |
| Elven Ruins | Running | 378.7 / 126.0 | 432.3 / 171.2 | +14.2% | 2/2 | 113/120 |

Across the two areas, the geometric mean went from 341.9 to 403.2 FPS (+17.9%). The 1% low went from 114.3 to 157.8 FPS (+38.1%). The direct build met 300 FPS in 209 of 240 complete seconds. Its slowest second delivered 211 frames. Of 97,008 intervals, 89.4% fit the 300 Hz budget, 94.8% fit the 240 Hz budget and 99.82% fit the 144 Hz budget. The longest took 30.72 ms.

The renderer won all four pairs on average FPS and on 1% lows. DXVK Native completed at least 300 frames in 180 of 240 seconds, with a low of 168. Its longest interval was shorter at 24.03 ms. Direct Vulkan had seven intervals over 16.67 ms and DXVK Native had six. A higher average and better 1% lows still leave occasional stalls.

## Final build and high frame rates

At 400 FPS, a frame lasts 2.5 ms. The old [object fade](../../source/src/Game/CCObject.cpp) update truncated that to 2 ms and stretched a half-second transition to 625 ms. The [Linux timing fix](https://github.com/Raikaru/Modern-DAO/commit/46e1aef84b514c1b6dee15b685f3139fc3fc053c) keeps fractional milliseconds. In an isolated check, the game timer and fade method ran against a controlled clock with stand-ins for the scene and game services. Both fade directions reached the endpoint within 0.00005 opacity at 500 ms for 11 rates from 30 to 2,000 FPS. With irregular inputs, the first sampled endpoint was at 501.6 ms. The change leaves the world clock untouched.

The following three comparisons use that revision on both sides. Both PGO comparisons used the same executable and Vulkan library with a new profile collected on this revision. The original baseline, first pass, main 16-second comparison and the two one-minute comparisons above predate the fade adjustment.

### One minute of movement with and without compiler feedback

[Compiler feedback during movement](vulkan-pgo-minute.csv) on direct Vulkan. The profiling runs excluded the running input. This tests whether the benefits extend to movement on familiar saves.

| Area | Activity | Release | Release + PGO | FPS change | Wins | Seconds at 300+ |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Forest Clearing | Running | 362.9 / 143.6 | 390.8 / 147.6 | +7.6% | 2/2 | 99/120 |
| Elven Ruins | Running | 413.2 / 158.0 | 449.9 / 175.1 | +8.9% | 2/2 | 113/120 |

Across the two areas, the geometric mean went from 387.2 to 419.1 FPS (+8.2%). The 1% low went from 150.6 to 160.5 FPS (+6.5%). The PGO build met 300 FPS in 212 of 240 complete seconds. Its slowest second delivered 211 frames. Of 100,897 intervals, 90.6% fit the 300 Hz budget, 96.0% fit the 240 Hz budget and 99.85% fit the 144 Hz budget. The longest took 67.76 ms.

The PGO build improved average FPS in all four pairs and 1% lows in three. In the first forest pair, the average rose from 362.0 to 374.0 FPS, while the 1% low fell from 145.2 to 135.2 FPS. All six PGO intervals over 16.67 ms occurred in that run. The longest was in second 56, with 67.75 ms between host presents and 67.76 ms between GPU completions. The ordinary Release build's longest interval across all four runs was 14.81 ms. The sample is too small to attribute the hitch to profile feedback.

### Inventory and camera tests

The two comparisons below use the same three 16-second activities. Both have two pairs per area. The figures are geometric means across both areas. After timing, each launch opened and closed inventory five more times. The two schedules exercised a total of 96 open and close cycles including the ordinary timed visits.

#### DXVK Native → direct Vulkan

[Renderer comparison](vulkan-dxvk-views.csv) with identical Release flags and no compiler profiles.

| Activity | FPS | Change | 1% low FPS | Change | Wins |
| --- | ---: | ---: | ---: | ---: | ---: |
| Fixed view | 273.9 → 339.9 | +24.1% | 99.7 → 149.1 | +49.5% | 4/4 |
| Turning | 367.6 → 422.6 | +15.0% | 122.4 → 165.9 | +35.6% | 4/4 |
| Inventory | 239.3 → 275.5 | +15.1% | 93.0 → 128.9 | +38.6% | 4/4 |

#### Direct Vulkan → direct Vulkan with compiler feedback

[Profile feedback comparison](vulkan-pgo-views.csv) with the same source, differing only in the use of the Clang profile. Training covered these activities on the same saves. Improvements here may be smaller on unfamiliar workloads.

| Activity | FPS | Change | 1% low FPS | Change | Wins |
| --- | ---: | ---: | ---: | ---: | ---: |
| Fixed view | 337.8 → 381.8 | +13.0% | 144.6 → 172.5 | +19.3% | 4/4 |
| Turning | 436.9 → 472.5 | +8.2% | 169.3 → 183.0 | +8.1% | 4/4 |
| Inventory | 281.1 → 317.2 | +12.8% | 133.9 → 153.5 | +14.7% | 4/4 |

Profile feedback improved average FPS and 1% lows in all 12 view pairs. The 12 optimized windows ranged from 307.4 to 533.5 FPS. All of their 75,210 intervals finished within 16.67 ms. Inventory remained the most demanding view. Only 49 of 64 complete inventory seconds reached 300 FPS, and one forest inventory window had a 141.7 FPS 1% low.

### How often the final build met the targets

These counts cover the profile-guided build on the last revision. Each row contains four windows. The first two numeric columns count windows. The next two count individual frame intervals. An interval longer than 33.33 ms counts in both columns.

| Workload | 300+ average | 144+ 1% low | >16.67 ms | >33.33 ms | Longest interval |
| --- | ---: | ---: | ---: | ---: | ---: |
| Running, 60 s | 4/4 | 3/4 | 6 | 1 | 67.76 ms |
| Fixed view, 16 s | 4/4 | 4/4 | 0 | 0 | 14.11 ms |
| Turning, 16 s | 4/4 | 4/4 | 0 | 0 | 12.64 ms |
| Inventory, 16 s | 4/4 | 3/4 | 0 | 0 | 13.42 ms |

### Launch order

Each minute-long comparison has two pairs in each launch order, one per area. The percentages are the geometric mean changes in FPS when the build on the right ran first or second. The small sample limits precision, especially for compiler feedback.

| Reference → candidate | Candidate first | Candidate second | Smallest paired change |
| --- | ---: | ---: | ---: |
| Earlier → optimized + PGO | +88.0% | +89.3% | +59.1% |
| DXVK Native → direct | +19.9% | +15.9% | +13.2% |
| Direct → direct + PGO | +6.9% | +9.6% | +3.3% |

## What happened in the slower seconds

Two separate instrumented minute runs sampled CPU time, Linux CPU pressure and GPU utilization. These were diagnostic runs outside the scored comparisons. In the forest, 15 of 58 roughly one-second samples fell below 300 FPS. They clustered in groups of three about 13 seconds apart.

| Forest sample | Average FPS | Game CPU cores | CPU pressure | GPU busy | Mean draws per frame |
| --- | ---: | ---: | ---: | ---: | ---: |
| Below 300 FPS | 259 | 1.05 | 54.7% | 40.4% | 541 |
| At least 300 FPS | 406 | 1.64 | 11.0% | 72.6% | 535 |

CPU pressure measures the fraction of time at least one runnable task was waiting for CPU time on the VM. The game got less CPU time as pressure rose, and GPU utilization fell with it. The sampled cgroup reported no throttling time. This is consistent with CPU contention. The measurements cannot identify a specific competing task. In the ruins three samples fell below 300 FPS. Those samples also had higher draw counts, so scene complexity may play a part.

## Where the time went

* The [memory pool](../../source/src/Core/Pool.cpp) now groups small blocks by aligned size on Linux. This avoids walking long lists of blocks too small to hold an allocation and its metadata.
* The [render queue](../../source/include/Renderer/GraphicsCommandRing.h) uses separate producer and consumer counters and bounded waits. The render thread reads commands in groups. On a two-CPU host, the waiting update thread executes the animation and emitter groups itself.
* The [Vulkan backend](../../native/engine/vulkan) reuses descriptor sets after each frame slot's fence, remembers recent pipelines and sampler states, binds vertex streams together and copies just the register range needed by the shader. Relative indexing keeps the full palette available. Texture and geometry lifetimes still extend through submission.
* [Material constants](../../source/src/Rendering/ThreadedGraphicsDriver.cpp) travel as a group. The UI reuses blend factors between changes and restores the effective blend mode on a pop. The material manager skips unchanged sampler override lists.
* In separate traces of the fixed forest view, both builds recorded medians of 709 draws, 369,232 triangles, 44 skinned draws, 111 alpha overlays and 17 passes. Median uploaded data fell from 5,365,642 to 2,336,058 bytes per frame with the upload changes. No skipped draws were recorded in those samples. This measures data copied through the renderer. Total GPU bandwidth also includes device-side reads and writes.
* In a separate instrumented forest inventory run, the renderer uploaded an average of 2,459,534 bytes per sampled frame. Vertex shader constants accounted for 2,135,456 bytes. Reusing the last unchanged dynamic mesh range could save just 21,400 bytes, less than 1%. Of 209 vertex programs in the installation, 57 read float registers using runtime indices. The full bank remains available for these shaders so animated objects can access their entire palette.

## Test conditions and verification

* A single Colab Linux VM ran Ubuntu 24.04.5, two Intel Xeon vCPUs reporting 2.00 GHz, one 15 GiB Tesla T4 and NVIDIA driver 580.82.07. Clang 19.1.7 built the x86-64 game with `-O3 -DNDEBUG`. Both paths used native Linux PhysX. Neither path ran the Windows game under Wine.
* Every launch used a fresh copy of the same Forest Clearing or Elven Ruins save, graphics detail 3, texture pack 1 and framebuffer effects. VSync, sound, networking, tutorials, trilinear filtering and antialiasing were disabled. The VM used sparse copies of the original archives for these two saves, containing 471,914,292 bytes from 1,147 files, plus the separate saves and converted tree cache. In the two minute-long diagnostic runs, all 4,580 logged reads from tracked files in the forest and 5,009 in the ruins stayed within the staged ranges.
* Xvfb handled input. The [offscreen layer](../../native/benchmarks/campaign/offscreen.cpp) provided three device-local images. Each timestamp followed the game's presentation semaphores and the final image work. Frame intervals include waits for CPU work. The test excludes display scanout, the compositor, loading and input-to-display latency.
* The game resumed, showed the party and HUD, opened and closed inventory, and turned using A. Independent launches held W and A together to run while turning. Warm-up was at least five seconds in the fixed view and inventory, seven while turning or running. Captures bracketed each timed window. Paths and camera angles varied between runs. The screenshots check the activity and visible content only.
* Launches were paired by area and activity. Each build went first equally often per condition. FPS counts completed intervals divided by elapsed GPU timestamp time. The 1% low is 1,000 divided by the mean of the slowest 1% of intervals in milliseconds, rounding the count up. The 0.1% low follows the same rule. The p99 time is the nearest-rank percentile. One-second bins start at the first in-window GPU timestamp and exclude the final partial second. Budget counts use the exact reciprocal of each rate.
* The eight schedules covered 88 launches, 152 measured windows and 1,183,728 frame intervals. Every window had a host and GPU rate within 0.009% of each other. The raw-log checks covered contiguous frame numbers, increasing timestamps, settings, launch order, input duration, warm-up, image captures outside timing, the renderer in use and recalculation of the aggregates. The comparison scripts reject incomplete pairs.
* Local checks passed in the 15-test native build, eight-test window and benchmark build, 13-test platform suite and 24 Python benchmark tests. Test counts overlap between builds. The queue, allocator and Vulkan regression tests each passed 30 consecutive runs. Checks included Vulkan synchronization validation, ThreadSanitizer on the queue, and address and undefined-behavior sanitizers on the pool and Vulkan tests. SPIR-V Tools validated 879 shader variants from 209 vertex and 335 pixel programs.
* A window test requested immediate, default, immediate and interval one on the same surface and checked all 20 presentations across three resets. The layer recorded immediate, FIFO, immediate and FIFO as expected. That checks mode selection. The T4 throughput tests all used the offscreen layer.
* For Windows x64 compatibility, MSVC under Wine recompiled the 11 modified game translation units and linked them with the existing reference objects. The PE executable had the same 19 DLL imports as the previous build. This was a link check only. Windows gameplay and performance remain untested for this update.

### Frame gaps and visual checks

Across 1,183,728 intervals, including all earlier builds, 9 GPU completion gaps exceeded 33.33 ms. The host gap exceeded the same threshold for 9 of those 9 intervals. A gap on both clocks does not identify the cause.

For fixed views and inventory, each entry below compares the 1920 × 1080 JPEGs taken immediately before warm-up and after timing. The metric is the median of the mean absolute differences across RGB channels, on a 0–255 scale. Matching captures use the same save, activity and capture point. The first number compares paired builds. The second compares repeated launches of the same build, including both builds in the comparison.

| Comparison | Fixed view | Inventory |
| --- | ---: | ---: |
| Earlier vs optimized + PGO | 1.29 / 1.31 | 0.41 / 0.42 |
| DXVK Native vs direct | 1.30 / 1.22 | 0.43 / 0.39 |
| Direct vs direct + PGO | 1.17 / 1.16 | 0.56 / 0.60 |

The animation phase and JPEG encoding can vary. A small whole-frame difference can hide a localized rendering problem. The checks also included manual review of the party, interface and inventory preview. Moving views were reviewed for content and action only.

Three additional Linux window tests used the final profile-guided executable and library with Mesa software Vulkan, Xvfb and a normal swapchain. Two tests resumed in the ruins at 1280 × 800. The third resumed in the forest at 1920 × 1080 and included running while turning. The game drew the party and HUD, opened inventory, returned to gameplay and exited cleanly each time. One early capture caught the inventory before the model appeared. The next two tests held it open and confirmed the character preview on the initial opening and a repeat visit. The renderer reported zero skipped draws in 718 frames. The T4 scores exclude these software tests.

### Scope and exclusions

No scored launch was dropped or replaced. The tables include the slower inventory run and the 211 ms interval. The older [T4 study](campaign-t4.md) used different builds and a different allocation. Its numbers are historical context.

Compiler training, execution sampling, file-range checks, upload counters, shader validation and exploratory builds are outside the timed schedules. An exploratory ThinLTO launch could not identify the party HUD after resuming. That launch had no scored window and the measured builds use ordinary linking. These results cover two saves and one VM. They cannot establish a minimum across the game or predict performance in battles.

The game archives, saves, SDKs, compiler counters, per-frame traces and captures remain private.

## Recheck the published rows

The [benchmark instructions](../../native/benchmarks/campaign/README.md) cover private save preparation, profile collection and raw-log validation. These commands only use the aggregate CSVs in this repository.

```sh
REPORT=native/benchmarks/campaign/report.py
DATA=evidence/phase6
python3 -B "$REPORT" --baseline --movement --csv "$DATA/vulkan-first-pass.csv"
python3 -B "$REPORT" --baseline --movement --csv "$DATA/vulkan-running.csv"
python3 -B "$REPORT" --baseline --csv "$DATA/vulkan-views.csv"
python3 -B "$REPORT" --baseline --sustained --csv "$DATA/vulkan-minute.csv"
python3 -B "$REPORT" --sustained --csv "$DATA/vulkan-dxvk-minute.csv"
python3 -B "$REPORT" --inventory-check --csv "$DATA/vulkan-dxvk-views.csv"
python3 -B "$REPORT" --baseline --inventory-check --csv "$DATA/vulkan-pgo-views.csv"
python3 -B "$REPORT" --baseline --sustained --csv "$DATA/vulkan-pgo-minute.csv"
```
