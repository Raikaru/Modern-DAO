# Investigating the remaining Denerim stalls

In four local market comparisons, the median p99 game update fell from **16.95 to 14.66 ms elapsed** and from **16.19 to 13.87 ms on CPU**. Three pairs improved and one regressed. The detail stage on updates that changed models was faster in every pair. Long stalls also occurred without movement or model changes. Some coincided with the host withholding time from the virtual CPUs.

These CPU diagnostics do not measure displayed frame rate. The [subsequent T4 measurements](denerim-t4-trace.md) link updates to GPU completions and compare Box3D and PhysX. The earlier nine-frame burst did not recur in the four traced market passes. Its precise cause remains open.

[Market CPU measurements](denerim-stutter-cpu.csv) · [How to capture a slow frame](../../native/benchmarks/campaign/README.md#trace-a-slow-denerim-update) · [Earlier T4 comparison](denerim-t4.md)

## What triggered the investigation

In the [earlier T4 market runs](denerim-t4.md#how-often-long-gaps-recurred), one of four launches had nine consecutive frames over twice its own median. In that launch, 39 of the 65 long gaps started between seconds 10 and 12. The counts for that section in the other three launches were 0, 3 and 2. A separate 20-second profile recorded 2,567 updates. Of the longest 26 updates, 25 spent more than 0.22 ms in the physics submit stage, 11 spent over 0.4 ms rebuilding or classifying detail bands, and ten met both criteria. Those updates averaged 0.15 ms off CPU on the game thread.

In the original round-two capture, all 39 long intervals in that two-second section exceeded twice the respective launch medians on both the host and GPU clocks. The nine-frame streak started 10.95 seconds into the run and lasted 155.8 ms. The absolute difference between corresponding intervals averaged 0.030 ms and never exceeded 0.079 ms. The delay was already visible when the host reached presentation. Backpressure from earlier GPU work can still affect the host.

I compared other passes in the same launch with the midpoint of that streak. Using interpolated quarter-second player samples, I selected movement within 1.1 game units and a direction cosine of at least 0.8 relative to the midpoint. In the 28 other passes outside seconds 10–12, none of 1,399 intervals exceeded 14.262 ms. The median was 6.55 ms. Repeating this check with radii from 0.75 to 2.0 also found no such gaps. This makes a repeatable cost at that location alone unlikely. Player direction only approximates camera direction.

The profile locates recurring work during slow updates. The nine-frame burst happened in a different process without those timing probes, so its precise cause is still unknown.

## Engine changes

- [Scene traversal](../../source/include/Port/SceneObjects.h) keeps the existing linked list for callbacks that hold a cursor. An ordered array stores the object pointers and stable list positions. Model replacement checks the array and unlinks all matching entries. Clearing visibility traverses the same object order.
- [Mesh and blueprint searches](../../source/include/Port/AssetNames.h) check compact name keys before visiting weak handles. The original full name comparison and first live match decide the result. The manager still takes the same lock and promotes the selected handle in that lock.
- [Archive lookup](../../source/include/Port/ArchiveIndex.h) stores row numbers in an open-addressed table. It runs only for complete directories with one map entry per row. Edited, partial and duplicate directories use the original search. The source list, override order, file reads, reference counts and resource load requests are unchanged.
- [Pose submission](../../source/src/Physics/PhysicsScene.cpp) uses a local command for immediately applied moves. Pending commands still use the pool and the same deferred queue. PhysX receives the original poses under the same scene lock. AI, physics stepping, animation and detail selection retain their existing cadence.

A separate [tile unload fix](../../source/src/World/ChunkTile.cpp) handles a completed model that the next update has yet to collect. The old 32-bit layout proxy read a task integer at byte 32 of the 64-bit object. The constructed model pointer is at byte 40. Cleanup now waits for completion and releases the typed result, just as the normal update reads it. A first detail request also avoids indexing the previous model at −1.

## Market update costs in the CPU diagnostic

Four adjacent pairs used the same starting save, the market transition, seven seconds of movement before measurement, and a measured minute of W and A in each launch. The order reversed between pairs. All eight passed the activity and exit checks. The median population in each run was 92. The [launch table](denerim-stutter-cpu.csv) retains all four pairs, including the regression in round two.

The Linux KVM host reported an AMD EPYC 9V74, five visible cores and a four-CPU quota. Both builds used the same Clang version, CPU target, compiler profile, ThinLTO settings and diagnostic timers. The control used the previous game code at `a3f178a`. The candidate used `bf31c97`. At 1024 × 768, a private diagnostic Vulkan layer on the local software driver skipped drawing, graphics state commands and selected image operations during the measurement. It resumed rendering for the final capture. Simulation, scene updates and game-thread render preparation continued. These results measure **CPU cost per game update**. They cannot establish a change in displayed frame rate, GPU throughput or 1% lows.

| Market pair | Elapsed p99 ms | CPU p99 ms | Mean CPU ms of slowest 1% | Detail change median ms | Travel in game units |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1 | 16.99 → 13.47 | 16.06 → 12.15 | 38.33 → 16.27 | 2.24 → 1.28 | 332.9 → 345.3 |
| 2 | 12.58 → 14.77 | 11.95 → 13.84 | 14.68 → 19.48 | 1.79 → 1.33 | 260.8 → 342.9 |
| 3 | 19.04 → 14.83 | 17.35 → 14.31 | 24.95 → 16.87 | 2.25 → 1.25 | 345.3 → 324.6 |
| 4 | 16.91 → 14.56 | 16.32 → 13.91 | 21.82 → 17.41 | 2.34 → 1.34 | 303.4 → 301.5 |
| Median | 16.95 → 14.66 | 16.19 → 13.87 | 23.38 → 17.14 | 2.25 → 1.31 | 318.2 → 333.7 |

The arrows show control → candidate regardless of launch order. Percentiles use linear interpolation. The first column measures elapsed time including waits. The next two measure CPU time on the game thread. For the mean of the slowest 1%, each run uses its most CPU-intensive updates, rounding the count up. The detail column covers only CPU time in the detail stage on updates when at least one object reported a detail change. The median CPU cost per update fell from 6.12 to 5.61 ms. Across 36,016 control and 38,987 candidate updates, **62 → 25** exceeded 25 ms of game-thread CPU time and **16 → 4** exceeded 50 ms. The worst individual updates took 241.18 and 145.28 ms. These rare events make the average of the slowest 1% more variable than p99.

Across four minutes per build, **83 → 37** updates exceeded 25 ms elapsed and **17 → 5** exceeded 50 ms. The second pair again regressed, from 12.58 to 14.77 ms at p99. The longest streak of updates slower than twice their own launch median was 14 before and six after. These are consecutive game updates, which need not coincide with consecutive displayed frames.

Across the candidate launches, 109 of the slowest 392 updates by elapsed time spent more than 1 ms off CPU. Only 23 showed more than 1 ms of runnable wait. The scheduler samples can include work adjacent to the update. The difference also includes blocking and other delays that this test cannot identify.

Within each pair, applying the control CPU p99 to both runs counted 89 → 30, 104 → 193, 84 → 24 and 85 → 38 updates above that cutoff. The second pair also had the largest difference in distance. An exploratory comparison restricted to places visited by both builds kept the same three improvements and one regression in mean CPU time. It used interpolated quarter-second position samples rounded to one game unit, at least ten updates per build per cell, and the smaller visit count as the weight. View direction, encounter state, scheduling and work per update can still differ.

### What changed inside slow updates

- Replacing a character model used to search the scene list for its old entry. The median elapsed time for the scene removal and insertion section fell from 164.3 to 14.2 microseconds. This measurement includes only transfers where the full transfer took over 30 microseconds. The stage that includes clearing visibility before the camera update fell from 0.273 to 0.052 ms of game-thread CPU time.
- On updates with a detail change, the median across launches of the per-launch p95 detail cost fell from 5.10 to 2.59 ms. The median cost of a full update with both a physics step and a detail change went from 12.33 to 10.96 ms.
- Physics steps occurred on 18.5% of candidate updates and **301 of 392** in their slowest 1%. Detail changes occurred on 1.8% and **40 of 392** in the tail, including 30 that also stepped physics. Within each run, median whole-update cost with a step exceeded that without a step by 2.5–3.0 ms. Preserving physics behavior leaves a recurring difference between these two types of updates.
- Twelve of those 392 updates accumulated over 1 ms of runnable wait at adjacent scheduler samples. Only one overlapped graphics pipeline creation. The tail here was selected by CPU time. A wait that increases elapsed time without increasing CPU time can be absent from this group.
- In 17 of the 25 candidate updates above 25 ms, at least three of five other sections also exceeded twice their own launch medians. These sections were drawing, animation and transforms, logic, UI and remaining work. The largest delay moved between stages and times along the route. The samples do not isolate a single cause for these severe bursts.

The candidate completed 7,196 physics steps in four minutes. No measured update completed more than one. Among the updates with a step, median game-thread physics cost was 1.90 ms and p99 was 5.05 ms. Submission accounted for 1.68 ms at the median. The number of collision pairs alone was a poor predictor. The lowest and highest fifths by pair count had median physics costs of 1.94 and 1.91 ms. Updates with more awake actors cost somewhat more. These observations give no reason to reduce collision checks, skip pose updates or change the simulation rate.

### Same-input checks

A separate market run compared both search implementations on the same 72,271 requests under the original locks, alternating which implementation ran first. Results matched on every request. Times cover the lookup alone, before promoting a weak handle. They include multiple threads.

| Search | Requests | Median microseconds | p95 microseconds |
| --- | ---: | ---: | ---: |
| Blueprint | 3,813 | 4.797 → 0.581 | 29.739 → 1.812 |
| Mesh | 1,109 | 14.372 → 1.041 | 56.401 → 2.580 |
| Archive | 67,349 | 2.043 → 0.280 | 10.106 → 0.781 |

Index construction allocated about 3.06 MiB cumulatively across 282 directory builds including startup. This sum does not measure peak residency. The existing directory maps remain available for iteration and fallback.

Another run alternated the pooled and local pose implementations in four-update blocks, pooled / local / local / pooled. It recorded 3,298,467 immediate pose calls and no deferred calls over 8,445 updates. The median total time inside the measured pose calls per update fell from 186.5 to 173.3 microseconds. The median per-call change across 2,111 complete blocks was −8.2%. The timer started after the scene lock was acquired.

### Spikes while moving and standing still

Four more one-minute CPU diagnostics ran the candidate on the same local VM. Two used the market movement keys. Two left the character stationary, with zero measured displacement and 92 living actors. The latter are separate controls and do not qualify as movement benchmarks. The largest elapsed game updates while stationary took 147.3 and 165.1 ms. Neither included a recorded character model transfer. Changing models is one source of extra work, and long delays can also occur without moving.

A low-priority process sampled Linux per-CPU steal counters about every 15–18 ms. This counter tracks time the hypervisor withheld from a virtual CPU. Each launch used one of two builds, with the detailed stage probes or the linked present tracer. Both routes were tested once per build. The [aggregate samples](denerim-stutter-host.csv) group updates by their midpoints in 100 ms windows. The slowest 1% is ranked by elapsed time within each launch. The two groups below are an exploratory split by the share of total virtual CPU time lost in the window.

| Route | CPU time lost to host | Windows | Updates | In slowest 1% | Share of group | Updates over 25 ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Moving | Under 5% | 1,046 | 22,377 | 112 | 0.50% | 2 |
| Moving | At least 5% | 154 | 2,408 | 137 | 5.69% | 12 |
| Stationary | Under 5% | 973 | 16,608 | 77 | 0.46% | 7 |
| Stationary | At least 5% | 227 | 3,314 | 123 | 3.71% | 9 |

In the moving runs, 137 of the 249 slowest updates fell in 12.8% of measured time. The association persisted with 250 ms windows. Splitting the 100 ms observations by physics work also gave the same direction. Among moving updates without a physics step, 0.26% fell in the slowest 1% during the lower contention windows (50 of 19,241), compared with 2.93% during the higher contention windows (57 of 1,946). For updates that stepped physics those shares were 1.98% (62 of 3,136) and 17.32% (80 of 462).

The CPU quota counter showed zero throttling events in all four runs. A separate fixed-work arithmetic and memory test also varied in speed but did not slow down consistently during every long game update. Two earlier runs had stale system counter samples and were discarded for this comparison.

The guest counters have 10 ms granularity and were interpolated at the bin edges. They cover all five virtual CPUs. They cannot attribute lost time to a particular thread, and CPU time charged inside the guest is not a direct measure of instructions executed. The T4 launch had no simultaneous steal measurements. These results support checking host contention separately before changing game scheduling.

## Checks on the campaign

A separate diagnostic compared the previous and current paths on the same inputs, from area loading through play and shutdown. It used the same drawing suppression as the CPU runs. The counts below include work outside the timed windows. All five launches passed the activity checks.

| Scenario | Immediate poses | Archive lookups | Blueprint lookups | Mesh lookups | Scene visits |
| --- | ---: | ---: | ---: | ---: | ---: |
| Market | 4,155,032 | 686,120 | 9,009 | 2,882 | 16,851,255 |
| City Gates | 546,302 | 338,698 | 4,344 | 950 | 1,685,718 |
| Palace District | 536,505 | 455,531 | 5,694 | 887 | 1,305,431 |
| City Gates stress | 2,058,228 | 430,034 | 4,734 | 990 | 5,679,987 |
| Palace District stress | 2,114,666 | 547,198 | 5,948 | 906 | 5,574,989 |
| Total | 9,410,733 | 2,457,581 | 29,729 | 6,615 | 31,097,380 |

For each immediate physics move the test constructed both commands, compared the actor, matrix bits, movement flag and error handling flag, and applied the move only once. Every comparison matched. The runs did not exercise the deferred queue, which still uses pooled commands.

The archive test compared the exact resource pointers against the original map, including 225,171 hits. The blueprint and mesh tests checked the first matching index against a linear search under the same lock. No result differed. The scene tests verified traversal order, all 8,995 removals and that clearing visibility preserved every other flag. These checks cover the operations that changed. They do not guarantee identical combat outcomes across independent real-time runs or cover every area and mod.

One diagnostic build held completed terrain jobs for the last ten seconds of a 45-second market route. All 22 pending models were released on unload. AddressSanitizer found no invalid memory accesses in that run. Leak detection was disabled.

### Rendered play and saves

The local software Vulkan path was used for functional checks at 1024 × 768. The market remained populated and the player traveled 98 game units in the minute. Both 24-second fights met the activity checks, with the benchmark-only health floor on two party members. The five-second Palace District run had one health or death change with normal damage.

Two five-second City Gates runs on the candidate failed the activity gate. The party was fighting, but the samples contained no health or death change inside those short windows of 15 and 16 frames. The first run registered damage before the window. The second registered changes before it and 0.62 seconds after it ended. A control run recorded one. The cause of the two misses is unresolved.

Six separate 15-second City Gates runs with normal damage included three launches per build. The last four used control, candidate, candidate, control order. Each of the six runs had one sampled change within the first five seconds, at least 15 nearby combatants throughout, and two or three changes by 15 seconds. The totals in launch order for each build were 3, 2 and 3. These results confirm that combat remained active. The two failed short checks still count.

With drawing suppressed during the timed interval, both builds passed the five-second normal and 24-second stress activity gates at both locations. In the five-second tests the number of sampled health or death changes was 5 → 2 at City Gates and 10 → 9 in the Palace District. The stress tests recorded 45 → 47 and 19 → 16 respectively. Only the stress scenarios protected two party members. All eight processes exited cleanly.

The offline release omitted the benchmark, scene transition, party health floor, Box3D observer and timing probes. It passed movement, inventory and camera checks at 1280 × 800. Two separate save tests each loaded a copy of the Dalish forest save, wrote a quicksave and launched a fresh game process with only that newly written slot. The comparison after each save matched both party members, 52 base statistics, five slots and one backpack stack, with zero position or quaternion drift. The original slot was unchanged. This does not test a late-game Denerim save.

### Diagnosing a future long frame

The [unscored tracer](../../native/benchmarks/campaign/README.md#trace-a-slow-denerim-update) is a separate build option. It matches the game's present command to the render worker by command number, then checks the host timestamp from Vulkan falls inside that call. The GPU clock has its own origin. Compare intervals on each clock separately. The fully rendered market check had 168 host presents in the timed window. After dropping the update that straddled a boundary, 167 whole game updates yielded 166 consecutive matched intervals. A second run assigned all 170 full updates to 594 host sampling windows and matched 169 intervals. In software rendering the game mostly waited for the renderer. That observation only describes the local software driver.

The normal Linux binaries were byte-identical before and after adding the optional probes with tracing disabled. The verification suite passed 27 native tests and 48 campaign checks. MSVC 2022 also compiled all 764 game translation units and linked the Windows x64 executable without unresolved symbols. Windows gameplay was not tested.
