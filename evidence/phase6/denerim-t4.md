# Denerim frame times on a Tesla T4

The [follow-up investigation](denerim-stutter.md) covers model changes, persistent spikes and a tracer that links game updates to presented frames. The results below describe the earlier builds.

On the market route, the median 1% low moved from **51.9 to 71.4 FPS** and p99 frame time moved from **17.70 to 12.81 ms**. The optimized build had a higher 1% low in all four market pairs.

Typical market frames took 11.54 ms before and 6.84 ms after. The gap between a typical frame and p99 went from 6.17 to 5.63 ms. This spread measures how far the slower frames lag behind the usual pace.

[Launch-level CSV](denerim-high.csv) · [Optimization trials](denerim-screening.csv) · [Box3D comparisons](denerim-box3d.csv) · [Downloadable interactive report](denerim-t4.html)

| Workload | Average FPS | 1% low FPS | p99 frame ms | Worst frame ms | Paired 1% low change | Paired p99 change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Market (60 s) | 84.7 → 139.8 | 51.9 → 71.4 | 17.70 → 12.81 | 71.58 → 25.47 | +38.2% | -28.2% |
| City Gates (5 s) | 116.1 → 191.8 | 75.9 → 112.9 | 12.67 → 8.43 | 42.53 → 11.36 | +49.6% | -30.3% |
| Palace District (5 s) | 72.9 → 116.7 | 45.8 → 64.2 | 20.17 → 13.28 | 43.51 → 27.36 | +37.6% | -31.9% |
| Gates stress (24 s) | 118.0 → 165.4 | 66.7 → 93.7 | 12.46 → 9.74 | 75.44 → 21.98 | +36.9% | -21.5% |
| Palace stress (24 s) | 76.9 → 117.2 | 45.1 → 65.0 | 19.22 → 13.40 | 44.60 → 31.33 | +42.0% | -29.1% |

Each arrow shows baseline → optimized on the same VM. Values are medians of four launches per build except for the worst frame, which is the single largest gap. The last two columns use the median of four percentage changes, one for each adjacent pair. That can differ from the percentage change between two medians. The test covered 111,762 intervals. The cases are kept separate.

The 1% low is 1,000 divided by the average in milliseconds of the longest 1% of completed-frame intervals in a launch, rounding the sample count up. The p99 time is a cutoff. Higher lows and lower p99 times indicate smoother delivery. A few long frames can still occur. Short battles are especially sensitive to them.

### Individual 1% lows by round

| Scene | Round 1 | Round 2 | Round 3 | Round 4 |
| --- | ---: | ---: | ---: | ---: |
| Market | 49.0 → 66.4 | 49.5 → 62.1 | 54.3 → 76.5 | 58.4 → 91.3 |
| City Gates | 50.1 → 97.9 | 77.5 → 123.3 | 74.3 → 104.2 | 90.1 → 121.7 |
| Palace District | 43.0 → 64.8 | 33.2 → 63.6 | 48.6 → 52.9 | 58.1 → 72.3 |
| Gates stress | 62.3 → 92.1 | 79.8 → 95.4 | 63.8 → 86.8 | 69.6 → 95.9 |
| Palace stress | 42.1 → 65.1 | 44.7 → 62.7 | 45.5 → 65.3 | 47.2 → 65.0 |

Across the four optimized market runs the median GPU utilization was 33.7% and the busiest game thread spent 98.3% of elapsed time on a CPU. That thread spent a median of 0.010% waiting to be scheduled. The market contained a median of 92 living actors, with 50 within 35 game units. Those counts also include actors outside the camera view.

The game used approximately 22.6 → 11.6 CPU milliseconds per market frame across all its threads. This estimate divides process CPU time per second by host FPS. The T4 adjusted its own clock. Median launch averages were 471 → 1024 MHz and 36.2 → 41.4 W. These are whole-device samples. The measured speedup includes the device’s response to the workload.

Each optimized market launch traversed between 331.5 and 345.1 game units. The baseline range was 332.1 to 347.0. Each round has a fresh game process. Observations from these runs do not predict an arbitrary desktop, the original retail executable or DXVK.

Of 44 launches, 40 form the 20 complete pairs above. Round four of the normal Palace fight (pair `d4p5`) took three attempts. The first baseline launch lost the party HUD at the final capture. In the second the player reached zero health during the measurement. Both builds repeated together each time. The report uses the first complete valid pair, keeps every interval within it and excludes both incomplete attempts. These short battles measure performance while the party survives. They cannot establish equivalent combat outcomes.

### How often long gaps recurred

How often did the market have an unusually long frame by the same standard? For each pair, count intervals longer than the baseline p99 on both builds. The four cutoffs ranged from 16.06 to 18.64 ms. Over four minutes per build, the baseline had **206** such frames and the optimized build had **13**. This additional comparison uses the full precision timestamps. The interactive report shows the counts in each round.

Subtract the median frame time from p99 in each launch, then take the median of those four spreads. For a second view of uneven pacing, count frames that took more than twice their own launch median. A faster run has a lower cutoff and more frames. The gap column gives totals across four launches with counts per 1,000 intervals in parentheses. Streaks are the longest consecutive sequence in a single launch.

| Scene | p99 − median ms | 0.1% low FPS | Gaps above twice median (per 1,000) | Longest streak | CPU present 1% low FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Market | 6.17 → 5.63 | 45.5 → 61.8 | 5 (0.24) → 191 (5.46) | 1 → 9 | 52.0 → 71.5 |
| City Gates | 4.09 → 3.29 | 72.0 → 101.6 | 2 (0.86) → 1 (0.27) | 1 → 1 | 76.2 → 113.4 |
| Palace District | 5.84 → 4.95 | 39.7 → 41.3 | 3 (2.03) → 5 (2.18) | 2 → 2 | 45.9 → 64.4 |
| Gates stress | 4.19 → 3.90 | 38.9 → 68.8 | 10 (0.86) → 22 (1.39) | 1 → 2 | 66.9 → 93.9 |
| Palace stress | 6.47 → 5.08 | 32.4 → 46.9 | 9 (1.20) → 23 (2.05) | 1 → 6 | 45.1 → 65.1 |

The increase in relative gaps is visible in round two of the market. At 10.94 seconds, nine consecutive optimized frames exceeded twice the launch median of 7.13 ms. The nine frames took 155.8 ms in total on both clocks. The longest of those frames took 21.23 ms. This was a sustained slowdown with the game still producing frames. Select **Show market slowdown** in the interactive report to inspect the surrounding peaks.

The CPU present clock provides an independent check on delivery. It can run ahead of GPU completion. The shortest windows can have only one frame in the slowest 0.1%, so they give a limited view of rare stalls.

## Test setup

[Reproduce the Denerim workloads](../../native/benchmarks/campaign/README.md) · [Build the Linux game](../../native/ENGINE.md)

All comparisons here used one high-memory T4 VM. Linux reported a 2 GHz Intel Xeon, four cores, two hardware threads per core and no visible CPU quota. The host could still share underlying resources. The GPU was a 15 GiB Tesla T4 with driver 580.82.07. The native Linux x64 campaign rendered directly through Vulkan at 1920 × 1080, graphics detail 3, texture pack 1. Sound, anti-aliasing and VSync were disabled. Xvfb handled input. Offscreen GPU completion timestamps include delays between submissions. They cannot measure latency through a display.

The baseline at `801e1287c6` is the direct Vulkan engine from `3498ee6` with opt-in campaign transitions. It used the forest and indoor compiler profile. The optimized game code is at `a0380829cb`. Both executables used Clang 19.1.7 and profile feedback. The optimized build also used x86-64-v3, disabled floating-point contraction, disabled semantic interposition, ThinLTO and a new compiler profile trained in three separate launches. This comparison includes both engine and compiler changes. The diagnostics and training launches are excluded.

Four rounds rotated the scene order. Each scene had four pairs of adjacent launches, with each build first twice. The [40 accepted launches](denerim-high.csv) used 944 seconds of gameplay. The harness checked the game and renderer identities, hardware allocation, frame sequence, warm-up, movement, combat, party HUD, health floor and exit status. All 80 before and after captures were reviewed. An independent calculation checked the frame counts, FPS, 1% lows, p99, worst frames, relative gap counts and streaks from the original timestamps. Combat, paths and clocks can still differ between launches.

Each launch resumed a private copy of the same early Dalish save. A benchmark-only hook sent the party through the normal area transition to a staged encounter. This tests campaign code and real area data, but a late-game party and world state may produce different results.

* The market circuit held W and A for seven seconds of warm-up and one measured minute. The harness required continuous movement input, actual travel and a crowd.
* The City Gates and Palace District fights used stationary input and live AI. Five seconds after a one-second warm-up measured ordinary combat with normal damage.
* Longer stress runs had three seconds of warm-up and 24 timed seconds. A test-only health floor kept the two underleveled party members alive. The play build omits the scenario and health hooks.

## Where the slow frames came from

The first question was whether the main thread was waiting for CPU time. In separate instrumented launches, the game sampled its own scheduler counters at update boundaries. The table averages the slowest 1% of those update intervals. The same interval can include work on several subsystems. The GPU completion gaps in the first table use different boundaries.

| Scene | Configuration | Updates | Tail count | Elapsed ms | On CPU ms | Ready but waiting ms | Other ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Market | Screening control | 2,244 | 23 | 15.480 | 15.456 | 0.004 | 0.020 |
| Market | Combined pilot | 2,567 | 26 | 14.358 | 14.205 | 0.002 | 0.151 |
| Palace stress | Screening control | 1,835 | 19 | 17.647 | 17.582 | 0.016 | 0.049 |
| Palace stress | Combined pilot | 2,037 | 21 | 16.494 | 16.251 | 0.000 | 0.243 |

Ready-queue delays were tiny in these samples. The remaining unscheduled time includes blocked waits and counter error. Compared with a typical pilot update, the largest increase in the slow market updates was physics simulation and results processing (+2.70 ms). In Palace stress, game logic grew most (+3.07 ms). Those categories identify where to investigate, without proving that a single subsystem caused a given frame spike.

| Main-thread section | Market mean ms | Palace stress mean ms |
| --- | ---: | ---: |
| Visibility | 0.33 → 0.09 | 0.32 → 0.09 |
| Depth pass | 0.98 → 0.39 | 0.96 → 0.41 |
| Transform processing | 0.92 → 0.90 | 1.48 → 1.40 |
| Render queue submission and execution | 1.63 → 1.62 | 1.65 → 1.65 |

The depth pass moved work to the rendering thread. Lower time in its main-thread section does not imply the same reduction in total CPU cost. The broader render queue section barely changed. The worker pool completed 348,183 of 500,558 animation and emitter tasks on helper threads in the market and 982,161 of 1,213,030 in Palace stress. The main thread helped finish each batch before dependent work began.

## Correctness checks and scope

* The Linux port drains the final frame before shutdown and synchronizes task removal. The campaign keeps the original update and event order where gameplay depends on it.
* Visibility cells keep bounds contiguous and track active slots in order. Side-by-side checks against the original traversal found no missing or reordered slots in the sampled scenes.
* Scheduled animation nodes retain the final playhead update. In the market trace a full walk would have inspected 93.58 million slots. The scheduled walk inspected 7.03 million. The comparison found no missed clip updates.
* SIMD composes poses and a dirty flag delays the three palette rows until a mesh actually reads them. A parallel check against the eager calculation found no differences in 21 million row-set reads across the market and two battles. Distant actors still use current poses. Skipping poses by distance can produce visible stepping.
* The Vulkan backend batches state publication, reuses compatible pipeline caches and uses push descriptors when supported. The render worker takes a copy of the required pose rows. Matching pass patterns in the market and Palace and zero skipped draws in the instrumented samples provide useful checks. They do not guarantee pixel identity across independent fights.
* The play build retains the existing AI cadence, camera, movement rules, saves and PhysX simulation. The two longer combat stress cases are diagnostic only.

## Separating the changes

Two sets of [screening trials](denerim-screening.csv) used separate controls. Each row below represents two market circuits and two Palace stress launches. Each block reversed the variant order on its second visit. Each cell gives the two individual 1% lows in FPS, with the median p99 frame time in parentheses. The trial counts are small and order effects remain visible. Treat these as diagnostics. The changes can interact, so adding the gains together would overstate the result.

The screening control includes the earlier object lookup, light, animation name, SIMD row product, command batching and descriptor changes. Variants within each series are alternatives built on that control. The combined pilot puts the shared workers, queued depth pass, visibility cells, clip scheduling, SIMD poses, palette caching and early depth tests together before the final compiler profile.

| Scheduling | Market 1% lows (p99 ms) | Palace stress 1% lows (p99 ms) |
| --- | ---: | ---: |
| Screening control | 67.8 / 61.6 (14.44) | 54.8 / 54.3 (15.90) |
| Parallel tasks and completion wake | 63.5 / 64.3 (14.52) | 58.3 / 62.3 (14.78) |
| Queued depth pass | 68.8 / 68.9 (13.28) | 61.3 / 67.2 (13.78) |
| Split frustum checks | 64.8 / 67.5 (13.98) | 57.5 / 55.5 (15.40) |
| Helpers and queued depth | 71.4 / 68.9 (13.19) | 59.5 / 56.7 (15.27) |

| Scene processing | Market 1% lows (p99 ms) | Palace stress 1% lows (p99 ms) |
| --- | ---: | ---: |
| Screening control | 68.3 / 73.7 (13.11) | 60.6 / 67.6 (14.01) |
| Contiguous visibility cells | 68.3 / 76.9 (12.71) | 58.5 / 57.9 (14.94) |
| Scheduled clips | 69.6 / 74.4 (12.85) | 48.7 / 65.2 (15.79) |
| SIMD transform composition | 69.4 / 66.1 (13.67) | 59.0 / 65.6 (14.16) |
| On-demand palette rows | 67.0 / 60.5 (14.45) | 61.3 / 65.5 (14.19) |
| Guarded early depth tests | 68.9 / 70.2 (13.32) | 58.6 / 65.1 (14.16) |
| Shared workers and queued depth | 72.3 / 64.5 (13.58) | 57.0 / 70.3 (14.01) |
| Combined pilot | 75.4 / 68.1 (12.88) | 63.3 / 70.5 (13.46) |

The worker study repeated one full five-build Palace block after an experimental run failed to exit cleanly. The scene study repeated one eight-build Palace block twice after dark effects obscured the final scene check in different runs. Only complete blocks are shown. These attempts were separate from the final timing comparison.

The queued depth pass alone was promising in the scheduling study. The separate SIMD pose, on-demand palette and early depth experiments did not consistently improve 1% lows in isolation. The combined pilot improved average throughput in both workloads. The two market lows still varied widely. No individual optimization gets credit for the full measured change.

## AI timing and visibility

The [AI scheduler](../../source/src/AI/AIMaster.cpp) already rotates through five lists under separate time budgets. Three 18-second instrumented runs measured the cost of each tier without changing its order. An offline replay shifted the cost of one low-priority tier to the following tick, alternating the tier each tick. Both possible starting orders preserved the total recorded CPU work. This model does not recreate the gameplay consequences of delaying a callback.

| Main-thread trace | Updates | Mean of slowest 1% in ms | Staggered, order A in ms | Staggered, order B in ms | Updates deferred in model A / B |
| --- | ---: | ---: | ---: | ---: | ---: |
| Market | 2,380 | 14.479 | 14.508 | 14.455 | 144,747 / 145,119 |
| City Gates stress | 2,594 | 12.076 | 12.069 | 12.112 | 21,807 / 22,333 |
| Palace stress | 1,524 | 19.661 | 19.712 | 19.675 | 26,891 / 26,918 |

The modeled change was at most 0.052 ms in either direction. Even a model that entirely removed the two lowest tiers lowered the market tail by just 0.215 ms. Retain the current cadence so scripts, cooldowns and AI decisions keep their timing.

Two other 19-second diagnostics sampled every thirteenth Vulkan frame using per-draw occlusion queries. They recorded 163 market frames and 119 Palace stress frames. In the market, 51.1% of draws produced zero passing samples. In Palace stress it was 48.7%. The full-resolution opaque depth-writing subsets were 54.7% and 65.9%, respectively. This includes clipping, backfaces, alpha discard and depth or stencil rejection. A zero-sample result cannot establish that the whole object will be hidden in the next frame.

The optimized path uses current-frame early depth tests only when safe for the shader, depth writes and stencil state. It preserves the original object list. Object-level occlusion culling still needs conservative bounds and camera-motion tests. Likewise, the port skips inactive animation work and computes palette rows on demand. It does not throttle visible skeletons by distance.

## Box3D in the campaign

The [campaign observer](../../native/PHYSICS.md#live-linux-campaign-comparison) decodes the same static collections as PhysX. It compares static ray results inside the running Linux campaign and returns only the PhysX result to gameplay. This lets the observer test a change without moving actors or altering combat. Five diagnostic launches supplied 463 complete time slices. The short Palace encounter needed a fresh launch after the party was defeated. These measurements are separate from all frame-time results.

The [per-scene counts](denerim-box3d.csv) cover 297,739 rays. Each ray is compared before and after the change, with and without the caller's layer filters. These four views of one sample must not be added together. Both engines used the same 2,048-unit limit, which shortened 208,991 originally longer probes. The observer excludes incomplete slices, bounds-only requests and shapes outside the loaded static collection.

| Test | Hit or miss differs | Distance differs | Shape type differs | Metadata differs | Maximum distance error |
| --- | ---: | ---: | ---: | ---: | ---: |
| Gameplay filters, before | 0 | 79 | 55 | 55 | 2.414 |
| Gameplay filters, after | 0 | 23 | 3 | 3 | 2.217 |
| All eligible shapes, before | 0 | 114 | 78 | 1,610 | 2.460 |
| All eligible shapes, after | 0 | 35 | 19 | 1,535 | 2.273 |

A downward probe can pass a few millionths of a unit outside the local face of a rotated static box while still being inside its exact world bounds. The new candidate checks those bounds and adjusts the local start on a parallel face within 0.00001 units. It keeps world position, ray length and the nearest accepted surface. Separate tests cover the mask, group, far endpoint and aligned-box boundaries. Viewer rays are unchanged.

For the 271,386 filtered rays where both engines hit, the distance tolerance is 0.001 units plus one part per million of the PhysX hit distance. Twenty-two of the remaining 23 distance errors came from the market. The other occurred in City Gates stress. Metadata includes the object, room, sound material and mask. Categories can overlap. An earlier development capture also had one filtered hit/miss difference in the market. Agreement on hit presence in the five accepted runs does not establish parity.

**Keep PhysX authoritative.** A wrong surface can still be more than two world units away. The overlap query for vertical probes also has a cost that these tests do not isolate. The next checks are alternate surfaces at mesh edges, equal-distance metadata selection, character sweeps, dynamic blockers, callbacks and full hit ordering. Any simulation replacement needs separate motion and event tests.

## Build and play checks

* The Linux test suites passed 26 tests in the Vulkan build and 24 tests in the build with the Box3D observer. Both push descriptors and descriptor sets passed the Vulkan synchronization validation run on software Vulkan. The T4 renderer smoke test completed 1,042 draws with no skipped draws.
* The offline Linux player completed two separate 1280 × 800 software Vulkan launches. The checks covered resuming a save, inventory, camera input, movement, stopping and normal shutdown. The two launches together submitted 118,499 draws without any skipped draws. The benchmark's area transition and party protection were absent. Sound was disabled.
* Two additional [save round trips](../../native/ENGINE.md#check-a-save-round-trip) used isolated profiles. In each test the player resumed a copy of the forest save and made a quicksave. A fresh process loaded only that new slot and saved again. Both comparisons in both tests preserved area, player, selection, two party members, 52 base stats, five quickbar entries and one backpack stack. Position and orientation deltas were zero. This checks selected fields in one save. It does not establish compatibility with all campaign states.
* The Windows x64 build linked all 764 game units and 25 precompiled header objects with MSVC 2022. This was a compilation and link check.
* An earlier unscored local diagnostic exited unexpectedly once. Eight repeats under a debugger exited normally. Two independent issues were corrected in area-name lifetime and keyboard event handling. The original crash has no confirmed cause. These checks do not establish full campaign stability.
