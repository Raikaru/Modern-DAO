# Denerim CPU checks for material binding and kinematic motion

The Linux material path caches the **location** of a parameter in an instance
or default map. It still asks providers for their current values on each draw.
Removing or inserting an override invalidates the name. Replacing a material
or clearing its defaults invalidates all cached locations. A hash collision
repeats the map search. The cache allocates 32 slots on the first relevant
draw of each instance.

For the newer [request order cache](ORDERED_BINDINGS.md), each resolved
pass with up to 32 requests can use these slots without hash collisions.
The comparison below records the earlier name cache.

## Live CPU comparison

These are Linux VM diagnostics of the actual campaign at 1024 × 768, using
Clang 19, `-O2 -ffp-contract=off`, Box3D and the same direct Vulkan library.
The control was `a9c3a6d`. The only change under test here was the material
cache. The shared physics change was evaluated separately below.

The private profiling layer suppressed GPU draws during measurement and
resumed drawing for the HUD checks. This preserved live movement, gameplay,
visibility and draw preparation. These timings measure **game updates** and
cannot establish rendered FPS, GPU performance, or physical Vita performance.

The sequence was control, cache, cache, control. Each launch resumed a copy of
the same forest save and entered Denerim Market. W and A were held over a 12 s
warm-up and a 60 s sample. All four launches kept 92 actors alive and passed
the activity checks. Distance ranged from 308 to 333 game units. Input was
held for equal time, so the simulation and draw workloads can vary by launch.

| Pooled across two launches per build | Control | Cache |
| --- | ---: | ---: |
| Updates | 12,677 | 13,093 |
| Physics steps | 3,600 | 3,599 |
| Visibility and draw preparation CPU, mean ms | 3.524 | 3.291 |
| Total game-thread CPU, mean ms | 9.116 | 8.801 |
| Elapsed time, median ms | 8.556 | 8.218 |
| Elapsed time, mean ms | 9.411 | 9.110 |
| Elapsed time, p99 ms | 21.870 | 21.164 |
| Mean elapsed time of slowest 1% of updates, ms | 42.248 | 47.180 |
| Largest sampled process RSS, MiB | 1,495 | 1,539 |

Mean visibility CPU fell in both cache launches (3.304 and 3.279 ms versus
3.458 and 3.594 ms). The slowest 1% took longer in aggregate. The process
used more resident memory. Zero CPU quota periods were throttled in the four
windows. The busiest thread spent 0.46–0.87% of each window runnable and
waiting. Guest CPU steal averaged about 5.0% and 6.5% on the last two runs.
The cause of the large spikes remains unresolved. A separate instrumented run
counted peaks of 2,009 live tables and 2,875 instances, about 1.05 MiB of table
payload plus cache handles combined. This excludes allocator overhead and
other game data. It does not explain the process RSS difference.

## Checking the selected parameters

A temporary diagnostic evaluated both lookup paths on every request,
alternating which ran first. It compared source address, byte count and
number of writes, then applied the result once. All 26,241,997 requests
across five launches agreed. This checks the inputs to shader writes.
Pixel equality requires a separate rendering test.

| Scene | Requests across launch | Median change in lookup time |
| --- | ---: | ---: |
| Market | 11,339,562 | −31.3% |
| City Gates | 1,523,330 | −27.7% |
| Palace | 1,053,621 | −15.6% |
| City Gates stress | 6,861,221 | −32.5% |
| Palace stress | 5,464,263 | −16.1% |

The timing column compares paired monotonic durations for groups of 4,096
requests ending inside the active window. It excludes the actual shader
write. The windows were 25 s in Market, 5 s in each ordinary battle and
24 s in each stress run. Only stress scenarios used the existing party
health floor. All battles had health or death changes. A first City Gates
launch entered CPU profiling late and failed the gameplay sampling check.
The table uses its replacement with a 5 s warm-up.

## Kinematic steps

The shared solver only needs bounce inputs for dynamic bodies. Box3D
requires at least one dynamic body in a pair to generate a physical solver
contact. With none present, the adapter can omit those contact queries and
their centre snapshots. It still advances Box3D and processes sensors,
response-free overlaps, exits, kinematic targets and joints on every step.

In a separate 50 s Market diagnostic, all 1,497 solver steps starting in the
window had no dynamic bodies, with a median of 1,476 moving bodies. A probe
executed the redundant snapshot and contact reads as a check. No omitted
physical contacts were found. The redundant reads took a median 0.293 ms
per step under the probe. This estimates the cost of the removed work.
End-to-end gains require a separate timed comparison. Across the launch, 932,108 target
positions and rotations matched the Box3D transform read back immediately
after assignment.

## Repeatable checks

Use the [campaign build and replay instructions](README.md#denerim-and-large-encounters)
with separate build directories. Keep `DAO_CAMPAIGN_PHYSICS=BOX3D`, the Box3D
revision and Vulkan library fixed. A Linux build with tests enabled can run
the following checks.

```sh
cmake --build "$BUILD" --target engine_material_bindings dao_campaign_bodies dao_campaign_queries
ctest --test-dir "$BUILD" --output-on-failure -R '^(engine_material_bindings|campaign_bodies|campaign_queries)$'
```

The body suite checks transitions through zero dynamic bodies, contact
termination, kinematic motion and trigger phases. The binding suite exercises
replacement, invalidation, collisions, reallocated arrays and borrowed
values. The wider fixture suite passed on Linux with SIMD and again with
`BOX3D_DISABLE_SIMD=ON`, including ray and motion comparisons in 13 areas.
VitaSDK cross-compiled the scalar Box3D and collision libraries for ARMv7.
No physical Vita timing is included here.

For a fresh rendered comparison run the normal full-resolution campaign
schedule without diagnostic flags. Use separate traced launches for CPU
stage attribution. The temporary lookup and extra-read probes described
above are intentionally absent from the shipping paths.
