# Denerim campaign performance with profile-guided optimization

The same Colab Tesla T4 ran all 44 launches. The guest exposed two
logical CPUs on a single reported core. There were 42 scored launches
with 190,941 GPU presentation intervals and two separate traced launches.
The private logs, screenshots, profiles, game files and saves remain
outside the repository.

* [Per-launch frame and activity measurements](denerim-pgo-runs.csv)
* [Update CPU and wall times from separate traces](denerim-pgo-updates.csv)
* [Build and training recipe](../../native/benchmarks/campaign/BOX3D_PGO.md)
* [Earlier comparison of individual source changes](denerim-material.md)

## Market District

All six possible orders of the three builds ran once, with a fresh
launch of the real Linux campaign for every cell. Each 60-second scoring
window used the same controls after loading. Median living actor count
was 92 in all groups. Movement ranged from 327.09 to 346.57 game units,
so the simulation reached slightly different positions.

| Build | Mean FPS | 1% low | 0.1% low | p99 ms | CPU cores used | GPU busy |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| stock | 112.32 | 43.15 | 34.00 | 20.57 | 1.46 | 33.56% |
| final | 117.90 | 46.81 | 37.54 | 18.78 | 1.45 | 33.66% |
| tuned | 151.66 | 56.80 | 44.98 | 15.49 | 1.49 | 34.11% |

The table gives the median launch for each metric. The baseline
`stock` used `a9c3a6d`. The guarded material, kinematic and draw code
in `final` used `9b5a21e`. Both used Clang 19 at `-O2`. The `tuned`
build used the same guarded code with `-O3`, profile-guided optimization
and ThinLTO together. The test does not isolate these compiler changes.

The tuned build beat the guarded control in all six blocks on each FPS
measure. Median mean FPS rose 28.6%, the 1% low rose 21.3% and the 0.1%
low rose 19.8%. Tuned mean FPS ranged from 145.29 to 155.77. Its 1% low
ranged from 55.93 to 61.77. Its single longest interval lasted 45.01 ms,
compared with 41.29 ms in the guarded control. Stutters remain.

## Battles

Each cell reports the median of independent launches in alternating
order. The 5-second runs use ordinary combat. The 24-second stress runs
protect two actors so the fight can stay active. All runs required active
combat and changes to health.

| Scene | Runs per build | Final mean / 1% / 0.1% | Tuned mean / 1% / 0.1% |
| --- | ---: | ---: | ---: |
| City Gates, 5 s | 2 | 133.99 / 58.08 / 45.51 | 189.58 / 90.93 / 76.86 |
| Palace, 5 s | 2 | 104.61 / 45.97 / 30.44 | 99.93 / 40.48 / 30.79 |
| City Gates, 24 s | 4 | 139.25 / 57.99 / 45.31 | 166.02 / 72.97 / 57.21 |
| Palace, 24 s | 4 | 89.78 / 40.47 / 31.97 | 112.00 / 49.01 / 34.49 |

Both longer scenarios improved average FPS and 1% lows in all four
pairs. The 0.1% low improved in just one Palace stress pair. Combat
intensity varied, especially in City Gates. The median number of
fighters there rose from 14.5 to 18 in the long runs. The short Palace
runs split in direction. Their sample size and scheduler variation do
not establish a reliable speedup or slowdown.

## Remaining stalls

A separately instrumented Market pair recorded 7,492 control updates and
9,732 tuned updates. Mean CPU time fell from 7.04 to 5.39 ms per update.
Visibility remained the largest stage at 3.08 and 2.33 ms respectively.
Game logic took 1.27 and 0.97 ms. Animation and transforms together took
1.36 and 1.08 ms. Physics took 0.47 and 0.31 ms.

The game thread spent an average of 8.62 and 6.78 ms runnable but waiting
to execute during the slowest 1% of updates. In 74 of the 75 slowest
control presentation intervals and all 98 slowest tuned intervals the
game thread accumulated over 1 ms of runnable wait. This association
identifies CPU scheduling as a candidate contributor. It does not assign
the entire delay to scheduling. Testing on several physical cores remains
important before generalizing these tails to a desktop PC.

## Validation

The Linux executable used native Vulkan and Box3D at 1920×1080, high
detail, post-processing on, MSAA and vertical sync off, and sound off.
The [campaign benchmark](../../native/benchmarks/campaign/README.md)
uses offscreen GPU completion timestamps, including gaps waiting for CPU
work. FPS is the reciprocal of the mean interval. Lows use the reciprocal
of the mean of the slowest 1% and 0.1% of intervals, rounding sample
counts up. All 44 launches exited successfully. Validation checked that
each variant retained one distinct binary identity, both image records
were present on each launch, and frame and activity records reproduced
the published measurements. The comparison predates the command queue
and new pose changes.
