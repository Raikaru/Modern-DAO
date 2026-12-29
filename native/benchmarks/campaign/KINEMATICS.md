# Kinematic bodies and trigger filtering in the Linux campaign

## What changed

The game used to convert every moving body's transform every step.
Box3D already publishes a list of simulated movements. A free kinematic
body can use its event or keep its last pose when no event arrives. Newly
created, manually positioned and retyped bodies need a direct read once
to preserve solver normalization, even if disabled.

Driven bodies still snap to their target and stop after contact solving.
Dynamic readback still happens after any bounce correction. That code only
distinguishes zero, one and multiple impacts. Storing those three cases in
one byte makes room for a pending readback flag without growing a body.
The internal record stayed at 376 bytes on x86-64 Linux and 312 bytes on
ARMv7 Linux and VitaSDK. It is independent of the save format.

A controller sensor also used to call the game filter for most of its own
character's shapes. Where same-owner triggers are disabled, a positive
owner ID now supplies a negative Box3D group index. Equal negative groups
reject the pair before the custom callback. Both sides must carry user data.
The group can contain a trigger or a non-dynamic solid. Two such solids
cannot generate a solver contact. Every other grouped pair must include a
trigger, so the existing same-owner rule would also reject it. Dynamic
solids and ordinary response-disabled overlaps stay outside the group.
Box3D queries use the category and mask bits independently of group indices.

## Live correctness checks

A private diagnostic in the x86-64 Linux campaign checked each moving
actor's published pose against a fresh Box3D transform read at the end
of every step. It compared all 12 floats bit for bit. All 1,571,534 poses
matched in the active intervals below. The last column counts poses that
needed neither a read nor another conversion.

| Route | Seconds | Solver steps | Total poses | Targets | Movement events | Direct reads | Reused |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Denerim Market | 24 | 721 | 1,030,915 | 305,950 | 179,668 | 0 | 545,297 |
| City Gates | 5 | 315 | 231,625 | 95,247 | 9,647 | 1 | 126,730 |
| Palace | 5 | 394 | 308,994 | 189,551 | 20,860 | 0 | 98,583 |

A separate diagnostic submitted pairs that would be newly rejected by
the native group test to the original custom filter. It aborted on any
disagreement. Counts include whole blocks of 1,024 pairs inside each
active interval. These are overlap candidates, before narrow-phase tests.

| Route | Seconds | Verified group rejections | Disagreements |
| --- | ---: | ---: | ---: |
| Denerim Market | 24 | 1,554,432 | 0 |
| City Gates | 5 | 215,040 | 0 |
| Palace | 5 | 84,992 | 0 |

All six launches passed the HUD and activity checks using private copies
of the same saves. The two fights ran without party protection. The pose
and filter tests used independent launches, so step counts differ.
The [portable tests](../../cpu/README.md) cover topology changes, owner
reassignment, signed IDs, missing metadata, response flags, query behavior,
sleep, target cancellation, free movement and slot reuse. All ten passed
on Linux x86-64 and emulated ARMv7. Ten VitaSDK tests linked for ARMv7.
This is compile coverage on Vita. These campaign measurements are desktop
results and do not measure the physical console.

## Isolating the two changes

Two diagnostic builds alternated the old and new paths in four-step blocks
during live gameplay. The order changed between ABBA and BAAB. This keeps
the camera and actor population close between samples. Steps still advance
the simulation, so the inputs to adjacent steps can differ. The CPU timer
used the calling thread's clock, independently of GPU submission.

| Phase and route | Complete blocks | Lower CPU with change | Median paired reduction |
| --- | ---: | ---: | ---: |
| Post-step per moving body, Market | 279 | 264 | 35.6% |
| Sensor traversal, Market | 136 | 120 | 32.7% |
| Sensor traversal, City Gates | 77 | 71 | 30.6% |
| Sensor traversal, Palace | 24 | 19 | 27.0% |

The first measurement includes pose readback, target and velocity
corrections, hit handling and joint checks. For the sensor measurements,
a private Box3D build either used the assigned group or cleared that field
in the local sensor query. It timed all contiguous ranges for one solver
step. An earlier instrument expected a single range and aborted. Its run
was excluded before the corrected check. In Market, the median count of
custom filter calls per step dropped from 1,375 to 150. The candidate still
ran the game predicate for every pair that reached the callback.

The host throttled the sensor probe throughout both Market and Palace.
No quota throttles occurred in City Gates. These are diagnostics for
individual stages. They cannot establish frame-rate improvements.

## Fresh process comparison

The two builds shared the same compiler options, Vulkan backend, Box3D
library and step probes. Only the two changes above differed. Each launch
loaded a fresh copy of the same Market save, warmed up for 12 seconds,
then held W and A for 60 seconds. We checked for a rendered HUD before
and after the walk. A diagnostic Vulkan layer suppressed draw calls in
the measured interval. The campaign still ran AI, animation, transforms,
visibility, physics, render preparation and presentation.

The order was control, candidate, candidate, control. We required
a lower median post-step cost per moving body in each adjacent pair,
at least 5% lower in the pooled samples and no repeatable regression
over 3% in median game-thread CPU per update. The probes also tracked
the scheduler, body counts, working set and movement.

All four trials completed their 1,800 steps with 92 actors. Median
post-step CPU per moving body fell in both pairs, from 237.3 to 148.2 ns
and from 251.7 to 154.8 ns. The median mover count was 1,460 in the
control and 1,459 in the candidate. The party covered 345, 280, 336 and
290 game units, respectively. Identical held keys and fresh saves do
not guarantee identical paths through the crowd.

The table pools steps and updates by build. It uses linearly interpolated
percentiles. Stage timings use thread CPU unless marked elapsed. Each
post-step value includes the full work described above. The two solver
stages are part of the physics work, which in turn is part of the update.

| Work | Control median | Candidate median | Control p95 | Candidate p95 | Control p99 | Candidate p99 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Post-step per moving body, ns | 243.8 | 151.8 | 461.7 | 307.0 | 1,116.8 | 668.3 |
| Post-step, ms | 0.357 | 0.221 | 0.671 | 0.444 | 1.574 | 0.963 |
| Integration, ms | 1.023 | 0.861 | 1.630 | 1.500 | 3.080 | 3.133 |
| Integration plus post-step, ms | 1.393 | 1.095 | 2.299 | 1.959 | 4.080 | 3.844 |
| Physics in a one-step update, ms | 2.063 | 1.763 | 3.381 | 3.173 | 5.754 | 6.470 |
| All game updates, ms | 7.029 | 6.889 | 11.510 | 11.663 | 15.688 | 17.880 |
| All game updates, elapsed ms | 7.204 | 7.037 | 11.970 | 12.355 | 17.428 | 19.742 |

Median game-thread CPU changed by +1.2% and −4.7% in the two pairs.
The median cost per moving body fell 37.7% across 3,600 steps per build.
The peak resident set was 1,548 MiB for the control and 1,517 MiB for
the candidate. The largest within-run growth was 35 and 47 MiB,
respectively. Starting RSS varied by 47 MiB between launches. These
figures cannot establish a memory saving.

The candidate did **not** improve the overall slow tail in this batch.
Across 15,218 control and 15,135 candidate updates, mean elapsed time in
the slowest 1% rose from 34.33 to 47.05 ms. Updates over 100 ms numbered
0, 11, 6 and 8 in launch order. Both builds had spikes about 2.1 seconds
apart across multiple stages, including updates with no physics step.
None of the four measurement windows hit the CPU quota.

Average VM steal time was 3.75%, 4.91%, 3.36% and 3.79% in launch order.
In intervals with less than 5% reported steal, p99 update CPU was
13.516 and 13.406 ms. Delay attribution remains open. The results support
reducing typical physics CPU cost. Testing rendered frame delivery
requires a separate uninstrumented comparison.
