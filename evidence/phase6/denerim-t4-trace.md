# Denerim frame timing and campaign physics on a T4

The Denerim Market runs with the filtered Box3D provider reached **219.39 FPS
and a 120.59 FPS 1% low**. The paired Linux PhysX reference reached 190.11
and 104.73 FPS. All 98,416 market intervals in this comparison finished
within 16.67 ms. Combat still produced longer gaps. The Palace opening
regressed at the 0.1% low.

These measurements cover the **Linux x86-64 campaign** on a Colab T4.
[Physical Vita runs](../vita/trail-101.md) use a separate area explorer,
graphics API and timing method. The [campaign correctness record](box3d-campaign.md)
covers later controller and compatibility work separately.

## Where the time went

Four instrumented market traversals linked 57,431 GPU completion intervals
through the render command to the update issuing it. Of the 576 slowest
intervals, 537 coincided with a physics step. Of 231 intervals longer than
twice their launch median, 220 coincided with one. The longest streak was
three. The [earlier nine-frame burst](denerim-stutter.md) did not recur
in these traces, so its specific cause remains unknown.

All 576 updates had runnable-wait readings. None had more than 1 ms
of runnable wait on the game thread. Three spent more than 1 ms off CPU.
This differs from the earlier software-rendered VM experiment. A physics
step adds recurring work. The correspondence does not isolate every
source of delay or rule out contention on other threads.

Combat can stall elsewhere. In a separate City Gates stress trace the
longest GPU gap was 57.60 ms. The host gap was 57.42 ms, the render
thread used 47.02 ms of CPU between present commands and the current
command waited 45.33 ms before playback. The game thread submitted the
two commands 12.95 ms apart. The interval included a physics step and
four model swaps. In a Palace stress trace, a 21.09 ms gap coincided
with 18.02 ms of render-thread CPU and no physics step. These clocks
overlap. Adding them would double count the delay.

[Matched presentations](denerim-tails.csv) include these eight PhysX
traces under `updates` and the four provider comparison traces under
`first` and `filtered`. The slowest 1% are selected within each launch.
The [trace guide](../../native/benchmarks/campaign/README.md#trace-a-slow-denerim-update)
describes the clocks and missing observations.

Five [additional pipeline traces](denerim-pipelines.csv) tested for
pipeline creation during the render-thread interval by wall-clock
overlap. None of 42 long market intervals overlapped creation. Five
of 20 long City Gates stress intervals overlapped it, three by more
than 1 ms of pipeline work. Two of 16 long Palace stress intervals
overlapped it, both below 1 ms. These are different launches. The
overlaps cannot explain a specific frame in another trace.

## Scored campaign comparisons

Each series used four adjacent pairs in each of five scenarios, with
each build first twice per scenario. Only compare builds within a series.
The first series used profile-guided builds. The two physics comparisons
used separate Clang release builds with `-O2`, floating point contraction
off, frame pointers retained and no profile feedback. Each physics pair
used the same Vulkan library. The public tables contain aggregate values.
Source saves, captured images, game assets, command lines, machine IDs
and raw logs remain private.

| Series | Accepted launches | GPU intervals | Activity samples | Compared builds |
| --- | ---: | ---: | ---: | --- |
| [Update costs](denerim-t4-pacing.csv) | 40 | 220,108 | 3,743 | Previous and revised scene, lookup and pose handling, both PhysX |
| [First provider comparison](denerim-unfiltered-runs.csv) | 40 | 178,594 | 3,733 | PhysX and Box3D with all self-overlaps |
| [After trigger filtering](denerim-physics-runs.csv) | 40 | 184,828 | 3,738 | PhysX and Box3D with the campaign trigger policy |

**Update costs.** The [scene and lookup changes](denerim-stutter.md#engine-changes)
raised median market FPS from 236.89 to 247.37, the 1% low from 124.42
to 131.06 and the 0.1% low from 102.14 to 109.06. The maximum market gap
fell from 11.95 to 11.65 ms. These are historical results for that
configuration. Development has moved to the portable backend.

**First provider comparison.** The [initial Box3D series](denerim-unfiltered.csv)
improved market FPS from 190.66 to 201.98 but lowered the 1% low from
103.58 to 96.07. Its 0.1% low was 86.30 against 86.64. Box3D logged
1,351 gaps over twice its median across 48,681 market intervals. This
led to a check of overlap work on the physics step.

**Trigger filtering.** A character controller can overlap many shapes
on its own animated model. The [campaign listener](../../source/include/CPhysicsTriggerReport.h)
only consumes events involving distinct owners. With that listener,
the [Box3D filter](../../native/physics/bodies.cpp) skips sensor pairs
that have the same known, valid object ID before testing detailed overlap.
Other observers retain self-overlaps by default. This leaves physical
contacts, unknown or sentinel IDs, query results and simulation cadence
alone. [Body tests](../../native/tests/campaign_bodies.cpp) exercise the
policy. The filtered series had 157 such long market intervals in 52,598.
The relative threshold changes when median frame time changes. Separate
series can also differ in host load and the path characters follow.

### Filtered comparison

Each cell lists **PhysX → Box3D**. FPS, lows and p99 are medians of four
launches per provider. Worst time is the largest single gap in all four.
[Full results, including counts and memory](denerim-physics.csv).

| Scene | FPS | 1% low | 0.1% low | p99 ms | Worst ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Market walk | 190.11 → 219.39 | 104.73 → 120.59 | 88.68 → 106.77 | 8.72 → 7.70 | 14.60 → 10.74 |
| City Gates opening | 215.37 → 232.95 | 131.61 → 154.17 | 114.56 → 139.66 | 7.12 → 6.10 | 9.78 → 9.00 |
| Palace opening | 141.44 → 158.34 | 79.80 → 79.90 | 49.59 → 44.19 | 10.71 → 9.67 | 25.02 → 23.83 |
| City Gates stress | 210.75 → 225.07 | 124.51 → 132.01 | 93.01 → 100.28 | 7.37 → 6.75 | 19.41 → 18.33 |
| Palace stress | 146.27 → 160.98 | 83.11 → 94.91 | 59.22 → 62.11 | 10.65 → 9.26 | 23.26 → 21.02 |

The market median process RSS was 973.28 → 990.76 MiB. The highest
observed process peak was 983.91 → 1,021.99 MiB. Average process CPU
use in the median launch was 1.73 → 1.81 cores. These numbers include
the game, renderer and loaded content. Across the four Box3D combat cases,
14 of 45,026 intervals exceeded the 60 Hz budget. Six occurred in the
Palace opening. A single frame can determine the 0.1% low of a short
combat run. Preserve the individual launches alongside the medians.

## Physics time on the game thread

Separate diagnostic runs measured one launch per provider per scene.
Amortized milliseconds per step divide CPU time in the physics stage of
**all complete updates** by completed steps. The one-step columns describe
only the updates that completed exactly one step. Neither metric includes
other threads' CPU time. Each cell again lists PhysX → Box3D.

| Scene | Amortized ms/step | One-step median ms | One-step p99 ms |
| --- | ---: | ---: | ---: |
| Market walk | 2.149 → 1.877 | 1.539 → 1.832 | 3.532 → 2.495 |
| City Gates opening | 1.319 → 1.026 | 0.900 → 0.986 | 1.200 → 1.316 |
| Palace opening | 1.872 → 1.514 | 1.450 → 1.479 | 1.906 → 1.882 |
| City Gates stress | 1.396 → 1.103 | 0.935 → 1.051 | 1.439 → 1.568 |
| Palace stress | 1.648 → 1.505 | 1.205 → 1.476 | 1.970 → 1.931 |

In the market each provider completed 1,800 steps. The Box3D one-step
median remained higher, while its p99 and amortized cost were lower.
The [earlier Box3D trace](denerim-unfiltered-cost.csv) measured 3.436 ms
amortized and 4.409 ms at the one-step p99. The [filtered trace](denerim-physics-cost.csv)
had 52 gaps over twice its median in 12,804 matched intervals. All 52
coincided with a step. The earlier trace had 295 in 12,038. No rate
change or skipped step was used to improve frame pacing.

## Method and limitations

* The [Denerim harness](../../native/benchmarks/campaign/README.md#compare-campaign-physics-providers)
  ran direct Vulkan at 1920 × 1080, detail 3, texture pack 1 and VSync off.
  Linux reported eight logical CPUs on four cores with no visible cgroup
  quota. A VM does not guarantee dedicated physical cores.
* Each launch used a fresh copy of the same save and an opt-in scenario
  transition. The market held W and A for seven seconds of warm-up and
  60 seconds of measurement. The two stationary battle openings used one
  second of warm-up and five seconds of measurement. The two stress tests
  used three seconds then 24 seconds with a test-only 1 HP party floor.
  Input schedules match. Party paths and AI outcomes can vary.
  [Independent controller replays](box3d-campaign.md#recorded-movement)
  provide a separate check with identical recorded moves.
* The offscreen layer timestamps GPU completions and host presentations.
  GPU intervals include starvation while waiting for CPU submissions.
  They exclude desktop presentation and scanout. The low rates are the
  reciprocal of the mean of the longest 1% or 0.1% of intervals, rounded
  up to a whole number of frames per launch. The p99 uses nearest rank.
* Failed HUD checks, interruptions and changes in CPU allocation required
  repeats. Both members of each affected pair were replaced together.
  The tables describe accepted runs only. The raw audit reproduced all
  three launch tables and both provider summaries, and rechecked the
  twelve traces against the matched clocks. Diagnostic runs stay outside
  the scored schedule. No measurement establishes full gameplay parity.
