# DAO Trail 1.01 on a physical PlayStation Vita

**The handheld averaged 29.97 FPS on all nine minute-long walks at
960×544. The slowest 1% still averaged about 20 FPS.** The display
sometimes held one frame for three refreshes and another for one.
This is a working exploration slice. Consistent two-refresh presentation
and a campaign workload remain open targets.

## What ran

One physical Vita and the Windows link completed 32 requests in about
18 minutes. The session closed automatically at its request limit.
There was one status reply, four in-app captures and 27 CSVs. Three
passes through three areas each ran the short physics matrix, the
three-size graphics check and the long walk. Captures outside the
measured loops showed the player, a second animated character in the
forest and ruins, the textured environments and the native HUD. The
[short test table](trail-101-hardware.csv) and [walk records](trail-101-pace.csv)
exclude images, game data, identifiers and network information.

The app and link are from `2b1f200`, with the corresponding [converter](../../native/vita/convert/README.md)
in `35a2073`. VPK SHA-256 was
`66b1d5f94ea340455b3e2edb0af6108de62c414556082aac0bb196b8a0259fe6`.
The 8 MiB texture cache and the automatic ARM kernel were enabled.
Forest Clearing and Elven Ruins used saved starts, a player with a fixed
armor set and a companion from the party. These DAV v3 files occupy
14,359,044 and 8,726,884 bytes. Denerim used the solo waypoint, a DAV v2
file of 28,426,936 bytes and 468 additional vegetation placements from
the owner's converted tree cache. The 1.02 resident test is separate.

All clock readings were 333 MHz CPU, 111 MHz GPU, 222 MHz bus and
111 MHz crossbar. The app never changed a clock. There is no direct
DRAM clock or processor temperature measurement. The battery sensor
read 30.50–30.55 °C. That range is too narrow to infer a thermal trend.

## Display timing

Each test discarded 60 warm-up frames, then measured 1,800 successive
callback intervals over 60.06 seconds. The same 180-tick input sequence
repeated ten times. All 16,200 measured presentations were accounted for
with no missing or dropped callbacks. The table gives medians of three
runs, except for the maximum single interval. The 1% low is the reciprocal
of the mean of the 18 longest intervals in a run.

| Area | FPS | 1% low | Median ms | p95 ms | p99 ms | Worst ms | Extra refreshes by run |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Forest Clearing | 29.970 | 19.970 | 33.367 | 33.408 | 50.051 | 50.093 | 39, 39, unknown |
| Elven Ruins | 29.970 | 19.975 | 33.367 | 50.010 | 50.047 | 50.095 | 127, 138, 126 |
| Denerim Market | 29.970 | 19.985 | 33.367 | 33.405 | 49.990 | 50.088 | 19, 17, 19 |

Every run spanned 3,600 refreshes. The extra count sums only positive
deviations above two refreshes per frame. A short interval cannot cancel
a long one in that column. The 59.94 Hz display normally needs 33.367 ms
for two refreshes, so the raw count above 33.333 ms is a poor stutter
measure. These are application callback times. LCD scanout was not
instrumented.

One 1.01 counter crossed a 16-bit boundary. Forest sequence 9, block
10 recorded 4,294,902,120 refreshes in 6.006 seconds. The independent
clock, the frame count and the other blocks identify a single wrap.
The [validator](../../native/vita/area/pace/report.py) rejects that file
by default. For this run alone, `--legacy-vcount-wrap` subtracts
2³² − 2¹⁶ from the block and run totals, giving 360 and 3,600.
It marks both rows `counter_wrap=1` and `lost_vblanks=-1` because
the individual interval cannot be recovered. All interval statistics
come directly from the independent timestamps. The new implementation
takes the difference at counter width and tests the boundary explicitly.

## Where the time went

These are per-frame wall times in ms. Work includes simulation, draw
preparation, submission, explicit waits and other small costs.
Movement is part of simulation. Ready overlaps application work and
includes the driver queue and callback scheduling. Adding it to work
would double-count time.

| Area | Work | Simulation | Movement | Prepare | Submit | Wait | Pacing | Ready |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Forest | 21.582 | 8.415 | 0.430 | 0.777 | 10.594 | 1.769 | 11.670 | 23.740 |
| Ruins | 19.578 | 8.274 | 0.310 | 0.929 | 10.239 | 0.137 | 13.678 | 16.182 |
| Market | 10.929 | 4.324 | 0.229 | 1.474 | 5.002 | 0.123 | 22.325 | 19.250 |

The main loop's p99 interval stayed below 33.5 ms in the median run
in every area. The ruins had the most uneven presentation despite no
measured texture reads, little graphics waiting and lower work time
than the forest. This motivates testing display scheduling first. The
data cannot assign a precise share to GPU work or thread scheduling.
Retail GXM has no independent GPU timer in this implementation.
`gpu_us=-1` means unavailable. Kernel run ticks were excluded.

Each pass covered 85.499, 85.500 and 85.435 metres of total player travel
respectively, including reversals. The follower covered 75.527 and
75.274 metres. Seven movement proposals per market pass were blocked.
No follower step was blocked. The same routes on a PC reproduced these
distances. They exercise collision and following, with no campaign AI,
dialogue, combat, save mutation or audio.

## Streaming and memory

| Area | Full visible texture observations | Promotions / evictions per walk | Bytes read per walk | Largest sampled heap use across tests |
| --- | ---: | ---: | ---: | ---: |
| Forest | 99.998% | 1 / 0 | 174,776 | 7.21 MiB |
| Ruins | 100% | 0 / 0 | 0 | 8.91 MiB |
| Market | 98.006% | 435 / 437 | 41,992,584 | 14.90 MiB |

The denominator counts each distinct visible texture once per frame.
The remaining observations use the lower mip chain. Warm-up is excluded.
The market's repeated reads are worth investigating even though its
display cadence was the most even of the three. No read error occurred.

Across short tests and walks, the 128 MiB application heap had at least
106.10 MiB in the largest reported free span. The highest sampled
fragmentation was 12.948%. The kernel reported at least 212 MiB of free
user memory and 66 MiB of free CDRAM at recorded endpoints. The earlier
market maximum was 26.45 MiB of sampled heap usage. Neither value
includes every driver allocation or proves a process-wide high-water mark.

## Isolated physics

All 180 cases passed across 17,280 ticks, 404,352 moves, 404,352 support
ray hits, 35,742 contacts and 25,290 trigger events. The movement and
ray checksums and event counts match the ARM Linux replays compiled
with Clang and GCC. Checksums use quantized positions. The mixed test
adds eight bodies, a sensor and a pinned 64-particle cloth to actual
area collision, terrain rays and controller movement.

| Controllers | Forest mean / p99 ms | Ruins mean / p99 ms | Market mean / p99 ms |
| ---: | ---: | ---: | ---: |
| 1 | 1.871 / 2.649 | 1.927 / 2.367 | 2.213 / 3.073 |
| 4 | 2.638 / 3.306 | 2.387 / 2.932 | 2.835 / 3.608 |
| 16 | 6.350 / 7.715 | 4.804 / 6.056 | 6.853 / 8.335 |
| 32 | 11.561 / 13.726 | 8.771 / 11.536 | 11.478 / 13.675 |
| 64 | 22.099 / 24.524 | 16.171 / 20.569 | 21.000 / 24.414 |

These medians use the NEON selector. With 96 samples per run, nearest-rank
p99 is each run's maximum. The worst of all four-controller NEON ticks
was 3.611 ms. The 3–5 ms physics budget is feasible for this particular
four-controller mix. Sixteen active controllers already exceed it in
two areas on mean time and all three at p99. Across the 15 mixed cases
the median NEON/scalar time ratio was 0.994. Scalar always ran first.
The tests show a small difference without establishing a general speedup.

Compared with [1.00](trail-100.md), one complete 60-case matrix dropped
from 390,192 to 29,164 observed allocation calls and from 90,649,744 to
20,415,656 requested bytes. These counts include temporary workload
setup and teardown. Mean times fell in 60 of 60 cases, by 3.8% at the
median. The median p99 change was −3.3% with 57 of 60 cases faster.
The runs came from different sessions. This comparison cannot isolate
the effect of any one code change.

## Short rendering checks

The 27 short rows measured 4,860 intervals between returned submissions
without a 30 Hz cap. The display queue still uses vblank. Values below
give median FPS and 1% low. Only two intervals determine each short low.

| Area | 960×544 | 720×408 | 480×272 |
| --- | ---: | ---: | ---: |
| Forest | 34.36 / 25.31 | 44.77 / 29.95 | 49.27 / 30.92 |
| Ruins | 47.96 / 29.94 | 50.66 / 30.10 | 54.22 / 32.88 |
| Market | 52.64 / 29.93 | 56.49 / 29.94 | 59.95 / 59.70 |

The forest benefits most from fewer pixels. Lower resolutions retain
the native UI. These short tests use different content and rendering
features from 1.00. Use the longer walk above for the presentation
target. See the [benchmark definitions](../../native/vita/area/README.md#benchmark-definitions)
for reproduction, memory accounting and interpretation.
