# Denerim on Linux with native Vulkan and Box3D

The [follow-up compiler comparison](denerim-pgo.md) uses the guarded
code and a newly trained build on the same hardware within each block.

The first T4 material and draw comparison completed 35 campaign launches.
[32 timed launches](denerim-material-runs.csv) contain 147,582 presentation
intervals. The [three update traces](denerim-material-updates.csv) ran
separately. Game files, saves, screenshots and individual event logs stay
private. These runs used the campaign executable, including its UI,
controls, party, AI, physics, scripted events and renderer.

## Market District

Median of four 60-second launches per build. Each block ran all four builds
and each occupied each position exactly once. The same movement keys were
held after the area loaded. All runs recorded a median of 92 living actors.
Travel varied between 330 and 346 game units. Frame-dependent movement
and scheduling prevent a claim of identical simulation state.

| Cumulative build | Mean FPS | 1% low | 0.1% low | p99 ms | GPU busy |
| --- | ---: | ---: | ---: | ---: | ---: |
| stock | 123.71 | 46.63 | 35.71 | 18.75 | 33.71% |
| slots | 123.10 | 48.12 | 39.24 | 18.55 | 33.82% |
| kine | 123.45 | 48.31 | 38.67 | 18.45 | 33.75% |
| draw | 130.97 | 51.41 | 40.27 | 17.13 | 33.81% |

The draw build beat the stock build on average FPS and 1% lows in each
matched block. The medians rose by 5.9% and 10.3%. The standalone slot
and kinematic changes did not demonstrate a clear mean FPS benefit. The
worst individual interval in the stock group was 88.35 ms. The CSV
retains all spikes, including those associated with scheduler delays.

* **stock** was the project's `a9c3a6d` native campaign baseline.
* **slots** cached [material slot addresses](../../native/benchmarks/campaign/MATERIAL_BINDINGS.md)
  while resolving dynamic values at draw time.
* **kine** added the Box3D kinematic step changes from `e8234e8`.
* **draw** added [constant layouts and Vulkan binding reuse](../../native/benchmarks/campaign/DRAW_BINDINGS.md).
  This test preceded the final index alignment guard and material reload
  and split-register safeguards in `9b5a21e`. The builds shared Clang 19,
  x86-64, `-O2` and disabled floating point contraction.

## Combat

Two launches per build and scene, in reverse order on the second pass.
The ordinary five-second windows do not protect any actor. The longer
24-second stress scenarios explicitly protect two actors to keep the
fight active. The harness checked actual combat, activity samples and
changes in health. Only the stock and kine builds ran these tests.

| Scene | Stock mean / 1% low | Kine mean / 1% low |
| --- | ---: | ---: |
| City Gates, 5 s | 158.15 / 81.62 | 127.48 / 58.35 |
| Palace District, 5 s | 82.38 / 33.98 | 105.27 / 45.12 |
| City Gates, 24 s | 135.31 / 58.52 | 135.17 / 57.54 |
| Palace District, 24 s | 95.49 / 41.32 | 97.55 / 39.27 |

The short trials changed direction between areas. The busiest thread's
time waiting to run was 1.8% for stock at Gates and 15.4% for kine.
In the Palace the same numbers were 15.5% and 1.6%. The longer samples
had closer scheduler pressure and similar frame rates. No general combat
speedup follows from these results.

## Timing and limits

The Colab Tesla T4 guest exposed two logical CPUs on one reported core.
Use the [Denerim workload](../../native/benchmarks/campaign/README.md)
at 1920×1080 high detail with post-processing enabled, no MSAA, no
vertical sync and no sound. The Vulkan benchmark layer measures the
offscreen campaign. Consecutive GPU completion timestamps include gaps
waiting for the CPU. FPS is the reciprocal of the mean interval. Lows
use the reciprocal of the mean of the slowest 1% or 0.1%, rounded up to
whole intervals. The scorer recomputed all timed frame and activity
metrics from private frame records and event samples.

A separate instrumented Market run for each of stock, kine and draw
matched submitted commands to consecutive presentations. In draw, 79 of
the 80 slowest presentation intervals matched updates with more than
1 ms of runnable wait. Of those 80 intervals, 65 had a physics step.
In the slowest 1% of **updates**, wall time averaged 19.04 ms, CPU time
10.35 ms and runnable wait 8.63 ms. The game thread's visibility and
queue preparation accounted for 2.91 ms of the average 6.59 ms of CPU
time. Rendering and scheduler work remain. A time correlation alone
cannot establish which individual operation caused a spike.

The [separate local profile-guided comparison](../../native/benchmarks/campaign/BOX3D_PGO.md)
uses a CPU-only workload. Its results are kept separate from rendered
hardware results.
