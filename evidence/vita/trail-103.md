# Vita display and game simulation at one view per refresh

The [extended motion tests](trail-103-motion.md) cover 85 additional
physical tours and the cost of queuing an extra display swap.

## Measurement scope

The physical device presented all 9,000 measured frames on time in the
first five-run P7 batch. The later P8 batch did the same with a second
animation thread enabled. The [numeric totals](trail-103-display.csv)
include the slower configurations too. The routes cover a converted
exploration scene, terrain collision, a skinned hero, camera, GXM and
the native HUD. Forest Clearing and Elven Ruins have a second moving
actor except where the actor limit is zero. Denerim Market has the
hero alone. These runs cannot establish performance for campaign AI,
dialogue, movies, full equipment, scripted combat or city crowds.

All 56 tours in the first nine measured batches ran on a physical stock-clock
Vita. The CPU, GPU, bus and crossbar readings stayed at 333, 111, 222 and
111 MHz respectively. The battery sensor at the recorded endpoints
ranged from 30.27 to 30.35 °C. This sensor does not measure the processor
junction. No overclock or thermal extrapolation enters the comparison.

## Comparative results

Every cell uses the 960×544 world, native interface and 8 MiB texture
budget. The numbers are mean presentation FPS and missed refreshes for
one observation per build per area. There is no pooling across resolutions.

| Configuration | Forest + companion | Ruins + companion | Market solo |
| --- | ---: | ---: | ---: |
| Initial 60 Hz replay | 31.264 / 1,651 | 53.044 / 234 | 59.774 / 5 |
| P1 triple display buffers and state reuse | 42.578 / 734 | 53.044 / 234 | 59.907 / 1 |
| P2 bounded static index ranges | 44.002 / 652 | 53.044 / 234 | 59.940 / 0 |
| P3 packed positions and UVs | 44.400 / 630 | 53.044 / 234 | 59.940 / 0 |
| P4 opaque before alpha test | 52.811 / 243 | 53.044 / 234 | 59.940 / 0 |
| P5 NEON skinning | 54.354 / 185 | 59.907 / 1 | 59.940 / 0 |
| P7 merge identical skin transforms | 59.940 / 0 | 59.940 / 0 | 59.940 / 0 |
| P8 optional parallel skinning | 59.940 / 0 | 59.940 / 0 | 59.940 / 0 |
| P10 stable depth ordering, single skinning thread | 59.940 / 0 | 59.940 / 0 | 59.940 / 0 |

At P7 the native Forest, Ruins and Market 1% lows were 59.714, 59.715
and 59.696 FPS. The slower of the two 720×408 party routes still had
a 59.698 FPS 1% low. The longest displayed frame on any P7 route was
16.79 ms. P8 reduced average simulation wall time per displayed view
from 2.00 to 1.59 ms in Forest and from 1.91 to 1.51 ms in Ruins.
The P8 worker sleeps when there is no paired update. The display ceiling
makes the gain visible as CPU headroom rather than a higher frame rate.

The P5 solo controls held the refresh rate in both areas even at 960×544.
P4 at 480×272 still lost 130 refreshes in Forest. These tests helped
separate animation cost from screen fill. The P4 Market texture trial at
16 MiB kept 15 MiB resident, recorded no evictions and reported all
visible texture observations at full detail. At 8 MiB there were 243
evictions and 98.253% were at full detail. Both delivered 59.94 FPS.
The handheld still needs memory for new gameplay systems.

The fixed-camera captures at P1, P2 and P3 matched the earlier 1.02
images exactly. At P4 two pixels in the Ruins comparison changed by up to
19 channel levels out of 255. A depth tie between opaque and cutout
surfaces can change winners when reordered. Forest and Market matched.
P5, P7 and P8 matched all P4 captures. P10 preserved the order of
equal-depth surfaces. Its three PNG files were byte-identical to the
original hardware captures. The five P10 tours also missed no refreshes.
P10 ran the item and area interpreter checks in a separate status launch.
Those checks exercise original test programs and do not load game scripts
or time normal campaign work. Three images cannot exclude changes elsewhere
along a route. Captures are private.

## Reproduction

Use the [offline QA publisher](../../native/vita/bridge/qapack/README.md)
and the same three user-converted DAV/bin pairs with an approved test
title. For a native-resolution paired Forest tour the command is

```text
forest-tour 960 8 1 0 1 60,0,600,0,0,0 60,0,-600,0,0,0 30,0,0,500,0,0 30,0,0,-500,0,0
```

Change only area, width, pool or actor limit as specified by a CSV row.
Use the same movement and camera inputs. The 1.03 replay preserves the
existing 1.02 transport schema. A zero display-pacer flag selects two
views per tick on the new builds. The benchmark discards 60 warm-up
views, measures 1,800 adjacent display intervals, then drains callbacks
outside timing. This is 900 movement ticks in five repetitions of the
180-tick recording. Replay keeps input and tick counts fixed even when
the panel misses a refresh. Interactive play advances a fixed 30 Hz
simulation using elapsed time. Both draw interpolated views. Animation
and collision do not run twice per simulation tick.

The GXM callback records the completed presentation and display counter.
Mean FPS is the reciprocal of the mean displayed interval. The 1% low
is the reciprocal of the mean of the slowest 18 intervals. Excess refresh
counts use the panel counter and account for wraparound. CPU stages
are averaged over all displayed views. Wait times and callback readiness
include queue delays. The console has no isolated GPU-duration measurement
in this harness. Process heap samples are separate from driver allocations.
A sensor reading or a flat 60 Hz line alone does not establish headroom.

First check the signed result receipts and validate each raw report with
[report.py](../../native/vita/area/pace/report.py) against its area packs.
Keep its exported CSV files private. Then use
[summary.py](../../native/vita/area/pace/summary.py) with arguments such as
`p7=p7/tour.csv p8=p8/tour.csv`. It selects numeric totals from complete
physical display runs. The output omits private names, IDs and paths.
