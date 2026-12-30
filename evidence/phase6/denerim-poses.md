# Denerim campaign on T4 with shared poses and Box3D changes

The optimized pose build improved Market throughput and 1% lows in all
eight pairs against the previous tuned build. The next candidate reduced
time in physics, but the typical paired change in Market FPS was negative.
Keep the pose build as a whole-game control while measuring new changes.

- [93 accepted gameplay windows](denerim-poses-runs.csv)
- [10 separate update traces](denerim-poses-updates.csv)
- [6 of those traces with physics and memory summaries](denerim-poses-physics.csv)
- [Previous T4 comparison](denerim-pgo.md) and [training recipe](../../native/benchmarks/campaign/BOX3D_PGO.md)

## Conditions

Both series used the native x86-64 Linux executable with Vulkan and
Box3D at 1920×1080, high detail and frame-buffer effects enabled.
MSAA, vertical sync and audio were off. Each Colab session reported a
Tesla T4 and two logical CPUs on one physical core. The same pose binary
ran in both sessions. The sessions had different host performance.

Each launch loaded a real campaign save. Market held W and A for a
60-second window after warm-up. The 5-second battles used ordinary
damage. In 24-second stress tests the harness protected two actors to
keep the encounter active. A fixed control schedule still allowed the
player positions and combat activity to vary.

The tables use offscreen GPU completion intervals, including time for
the CPU to feed the queue. FPS is the reciprocal of the mean interval.
Lows use the mean of the slowest 1% or 0.1% of intervals, rounded up
to a whole number of samples before averaging. Pre- and post-run images
are outside the window. Every published score was recomputed from the
private frames and activity logs with the [campaign checks](../../native/benchmarks/campaign/denerim.py).
A missing or incapacitated player, missing party HUD or incomplete
activity fails a gameplay window.

Within one series, scene and numbered block, the last letter of each
tag gives launch order. Keep complete pairs for the two builds being
compared. The FPS columns give medians of launch scores. Percentage
columns give the median of the individual pairs' percentage changes,
so they can differ from the ratio of the FPS columns. The run CSV
retains accepted singletons for auditing. Do not compare scores across
sessions as if they were paired.

## Series 17

The `tuned` build used the earlier guarded material and drawing
changes. The `tpose` build also includes
[queue binding reuse](../../native/benchmarks/campaign/QUEUE_BINDINGS.md),
[shared animated node transforms](../../native/cpu/README.md) and a
fresh optimization profile. Both used Clang 19, `-O3`, PGO and ThinLTO.
These measurements compare whole builds. Training and code layout can
contribute to the differences.

| Scene | Pairs | Tuned mean / 1% / 0.1% | Pose mean / 1% / 0.1% | Paired change in mean / 1% / 0.1% |
| --- | ---: | ---: | ---: | ---: |
| Market | 8 | 171.08 / 70.21 / 54.73 | 182.83 / 75.04 / 57.41 | +6.73% / +5.24% / +3.41% |
| City Gates, 5 s | 2 | 197.93 / 95.33 / 75.25 | 203.46 / 95.28 / 77.93 | +3.19% / +0.56% / +6.69% |
| Palace, 5 s | 1 | 126.15 / 53.75 / 38.03 | 147.99 / 54.85 / 17.75 | +17.32% / +2.06% / −53.32% |
| City Gates, 24 s | 4 | 184.92 / 86.95 / 66.56 | 202.15 / 89.83 / 66.51 | +7.66% / +3.31% / +0.35% |
| Palace, 24 s | 4 | 130.62 / 58.66 / 45.29 | 140.73 / 63.13 / 41.71 | +9.46% / +5.46% / −7.70% |

The two additional Market variants, `queue` and `pose`, compare the
unprofiled queue and subsequent transform code. Four pairs gave median
mean rates of 141.12 and 141.69 FPS, with 1% lows of 59.05 and 58.81.
The individual transform change shows very little movement here.

The 47 accepted gameplay launches yielded 307,207 intervals. Palace
`p2b` failed the post-run HUD check. Two extra diagnostics (`d1a` and
`d1b`) lacked CPU sampler output and were excluded. The remaining four
traces compare queue reuse disabled (`a`) and enabled (`b`) in each
binary. Their average main-thread CPU times differed by less than
0.04 ms in either pair. This single switch test provides no strong
evidence of a whole-frame improvement from binding reuse alone.

## Series 18

The `tphys` build adds [Box3D motion events and sensor filtering](../../native/benchmarks/campaign/KINEMATICS.md)
and retrains the optimized build. The alternating order within each
block reduces the effect of time drift.

| Scene | Pairs | Pose mean / 1% / 0.1% | Physics mean / 1% / 0.1% | Paired change in mean / 1% / 0.1% |
| --- | ---: | ---: | ---: | ---: |
| Market | 8 | 163.66 / 64.28 / 48.93 | 145.89 / 56.79 / 46.83 | −1.66% / −1.27% / +2.74% |
| City Gates, 5 s | 4 | 176.73 / 74.26 / 54.13 | 166.05 / 75.07 / 59.42 | −2.90% / −1.88% / −3.18% |
| Palace, 5 s | 3 | 102.16 / 42.84 / 37.82 | 102.19 / 51.02 / 45.75 | +0.03% / +19.10% / +24.17% |
| City Gates, 24 s | 4 | 186.38 / 82.74 / 60.71 | 171.39 / 76.29 / 59.56 | −3.95% / −7.53% / −2.35% |
| Palace, 24 s | 3 | 128.62 / 51.70 / 36.32 | 133.09 / 60.66 / 43.99 | +3.47% / +10.66% / +22.14% |

The 46 accepted gameplay launches yielded 212,992 intervals. Palace
`p1b` failed the player check and `ps4a` failed the post-run HUD check.
The sample is too small for dependable Palace tail comparisons.

Both builds were near 121–134 FPS in the first three Market blocks and
168–177 in blocks five through seven. Block four straddled the change.
All Market launches retained 92 median living actors. The game thread
spent over 1 ms runnable in 101 of the 103 slowest presentation intervals
in the pose trace, and 103 of 103 for the physics candidate. The data
does not identify the cause of the shared performance shift.

### Separate instrumented windows

| Scene | Median single-step physics CPU, ms | Mean update CPU, ms | Peak resident MiB |
| --- | ---: | ---: | ---: |
| Market | 1.619 → 1.452 | 5.056 → 5.011 | 961 → 1,009 |
| City Gates, 24 s | 0.896 → 0.869 | 4.861 → 4.890 | 866 → 839 |
| Palace, 24 s | 1.047 → 1.053 | 6.906 → 6.690 | 889 → 872 |

Each value comes from one launch per build and scene, pose first in
the table. The physics median covers complete updates containing exactly
one step. Updates with no step are included in the whole-update mean.
Peak resident memory is for the process. The Market visibility stage
alone averaged 2.11 and 2.09 ms of main-thread CPU. Comparing visibility
changes with a runtime switch in a single trained binary can separate
their contribution from compiler and profile differences.
