# Extended motion tests on a physical Vita

The [first set of short routes](trail-103.md) fit the display budget.
Longer walks and rapid camera changes exposed a queueing problem.
The most effective change here was allowing two pending display swaps
on a triple-buffered target. It reduced missed refreshes substantially
and added about 11 ms to the average time between submission and the
callback finishing the flip. That tradeoff matters for input response.

## Procedure

The [numeric results](trail-103-motion.csv) retain 85 individual tours.
Each ran on the USB-linked physical Vita with 60 warm-up frames followed
by 1,800 measured intervals. The display refresh is about 59.94 Hz. Game
simulation and controller sampling stay at 30 Hz. The clocks read 333 MHz
CPU, 111 MHz GPU, 222 MHz bus and 111 MHz crossbar. Recorded battery
temperatures spanned 30.30–30.35 °C. These readings do not establish
sustained performance across a range of processor temperatures.

The test data is the original set of three converted explorer scenes.
Forest Clearing and Elven Ruins include a traveling companion when
enabled. Denerim Market is solo. The measurement covers GXM, character
animation, terrain collision, camera, texture streaming and a native
HUD. It excludes story logic, crowds, area transitions and combat.
No campaign frame rate can be inferred from these explorer results.

## Longer walks

| Build | Tours | Excess refreshes | Lowest tour mean FPS | Lowest tour 1% low FPS | Mean time to flip callback completion |
| --- | ---: | ---: | ---: | ---: | ---: |
| road10 | 7 | 279 | 56.165 | 29.918 | 27.88 ms |
| road11 | 7 | 139 | 58.637 | 29.929 | 28.06 ms |
| road11q | 7 | 3 | 59.907 | 56.543 | 39.07 ms |
| road13q | 10 | 6 | 59.874 | 53.755 | 39.56 ms |
| road14q | 7 | 1 | 59.907 | 56.568 | 42.12 ms |
| road15 | 7 | 2 | 59.907 | 56.562 | 42.10 ms |
| road16 | 10 | 6 | 59.907 | 56.520 | 39.39 ms |

Compare road11 with road11q for the queue depth change. Their average
submission times were 2.799 and 2.803 ms. Both batches contained 12,600
measured intervals. The seven- and ten-tour sets have different coverage.
The absolute miss counts across those sets are not paired comparisons.
A single missed refresh affects the slowest 18 frames in a tour. The
[display clock definitions](../../native/vita/area/gxm/README.md)
explain why callback latency includes scheduling and pacing. Direct GPU
execution time and input-to-photon latency remain unmeasured.

## Animation at display cadence

The [recorded controls](../../native/vita/companion/presets/orbit-60.txt)
specify ten tours and three additional captures. Each measured batch has
18,000 display intervals. The 8 MiB texture budget and input rate stay
fixed. All timing numbers are means over equal-length tours.

| Build | Excess refreshes | Simulation | Frame preparation | Submission | Lowest 1% low FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| orbit16 | 4 | 1.908 ms | 1.164 ms | 2.624 ms | 56.528 |
| orbit19 | 3 | 0.361 ms | 4.200 ms | 2.830 ms | 56.534 |
| orbit21 | 4 | 0.366 ms | 3.941 ms | 2.830 ms | 56.490 |

Orbit16 interpolates movement while sampling poses at simulation rate.
Orbit19 moves pose work into display preparation and updates moving
character poses at display cadence. Compare the sum of simulation and
preparation when evaluating that change. Orbit21 uses packed influences
and transposes only referenced bones. Its preparation time fell by
0.259 ms (6.2%) against orbit19. All three endpoint captures compared
pixel-for-pixel with orbit19. The captures stay private. Three images
cannot rule out differences at other points in the animation.

Every orbit21 tour averaged 59.907–59.940 displayed FPS. Four missed
refreshes remain. The extra rendering work still needs testing under
the larger campaign workloads and on longer runs with changing clocks.
