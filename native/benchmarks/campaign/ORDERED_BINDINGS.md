# Request order in the Linux campaign material cache

A material pass requests texture handles, vectors, arrays, floats and
matrices from an instance and its defaults. The original Linux cache
[remembers the map entries by name](MATERIAL_BINDINGS.md). Different
names can occupy the same slot, so the renderer sometimes repeats the
same map searches between draws.

An initial diagnostic counted draws that requested material values.
The pass pointer matched the previous observed pass on the **same
instance** 97.42% of the time in Market, 97.50% at City Gates and 98.02%
in Palace. Fewer than 5% of bone transforms in those windows
produced unchanged world matrices.

## Implementation

Each shader resolution receives a fresh layout ID. The cache can then
use its existing 32 slots in request order, remembering the parameter
type and map location. A layout change clears these slots before reuse.
A larger or unversioned pass falls back to lookup by name. Override
changes invalidate all occurrences of the affected name. Replacing the
material or clearing its defaults invalidates the entire cache. Each
draw still reads the current provider, including borrowed pointers,
resized arrays and newly assigned textures.

The Linux campaign enables request order by default. To compare the
previous cache in the same binary, set `DAO_MATERIAL_PLAN=0` in the
game process environment. Keep other renderer settings fixed.

## Correctness

A diagnostic build ran the original map searches and the ordered cache
on each live draw with requests. It saved and restored the initial
register block between the two implementations, compared every byte
of the finished block and checked the texture writes in order. Texture
checks included the parameter identity, underlying texture pointer and
write width. Every comparison matched. The table counts complete groups
of 4,096 draws between reports during the active windows.

| Linux campaign scene | Draws | Requests | Register bytes compared | Texture writes |
| --- | ---: | ---: | ---: | ---: |
| Denerim Market, 34 s | 1,732,608 | 17,086,189 | 628,491,504 | 7,719,629 |
| City Gates, 5 s | 147,456 | 1,163,135 | 43,659,520 | 541,583 |
| Palace, 5 s | 196,608 | 1,639,811 | 61,160,736 | 768,707 |

All measured requests fit the ordered path. The separate
`engine_material_bindings` test exercises colliding names, repeated
requests, override insertion and removal, layout changes, borrowed
values, replaced defaults and the 33-entry fallback. The portable test
passed on x86-64 and ARMv7 under QEMU. It linked with VitaSDK.

## Campaign CPU measurements

All runs used the native Linux campaign on one shared VM with Clang 19,
`-O2 -ffp-contract=off`, Box3D, the direct Vulkan path at 1024 × 768
and update tracing. A private diagnostic layer suppressed GPU draws
inside the measured window and resumed rendering for the HUD checks.
These timings cover CPU work in active gameplay. They cannot establish
rendered FPS or Vita performance.

To compare the two paths within one process, a diagnostic build switched
modes in blocks of 16 consecutive visibility queries. A was the cache by
name and B was the cache in request order. Each complete ABBA or BAAB
cycle supplied one pair of samples. Timings used the game thread CPU
clock around the full visibility and draw preparation stage. A query
ran once in nearly every update. The change per draw divides the CPU time
for each mode by the number of calls to `ApplyPassParameters`, including
draws with no requests. This helps account for changing scene complexity as
the party moves. The two combat stress tests used the existing party health floor.

| Run | Order | Pairs | CPU per query, A → B, ms | Median paired change per query | Median paired change per draw | B faster per draw |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Market, 50 s | ABBA | 100 | 2.820 → 2.783 | −1.72% | −4.31% | 64 / 100 |
| City Gates, 24 s | BAAB | 47 | 2.004 → 1.920 | −4.30% | −3.37% | 31 / 47 |
| Palace, 24 s | ABBA | 42 | 2.887 → 2.765 | −3.28% | −3.16% | 27 / 42 |

Each scene had both wins and losses. Dropping the first two queries
of every 16-query block to reduce the influence of cache transitions
left the median changes per draw at −3.94%, −5.01% and −4.09%.
No CPU quota periods were throttled in these three windows.

## Full launches

Four further 60 s Market launches held W and A for a 7 s warm-up and
the measured route. Each used the same release binary and a single cache
mode for the full launch, in ABBA order. All four had 92 actors alive,
1,800 physics steps and zero CPU quota throttling. Distance ranged from
273 to 319 game units. The table pools all complete updates by setting.

| Linux campaign CPU diagnostic | By name | By request |
| --- | ---: | ---: |
| Updates | 15,596 | 17,356 |
| Visibility CPU, mean ms | 2.739 | 2.452 |
| Whole game thread CPU, mean ms | 7.371 | 6.655 |
| Update elapsed, median ms | 6.998 | 6.322 |
| Update elapsed, p99 ms | 18.456 | 17.267 |
| Slowest 1% of updates, mean elapsed ms | 44.110 | 34.257 |
| Slowest 0.1% of updates, mean elapsed ms | 195.916 | 139.922 |
| Largest sampled RSS, MiB | 1,539.5 | 1,503.3 |

Host speed and workload varied substantially. Mean visibility CPU by
launch was 2.711, 2.241, 2.700 and 2.766 ms. Other stages sped up in
the second launch as well, and the slowest 1% took longer in **each
successive launch**. The interleaved measurements are a better estimate
of the effect on draw preparation. These results cannot attribute the
pooled differences in total CPU, tail latency or memory to this change.
