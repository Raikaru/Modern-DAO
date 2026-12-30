# Campaign travel and presentation on a physical Vita

These [28 runs](trail-104-campaign.csv) measure the 1.04 campaign
path with a converted two-person party. The saved equipment, movement,
camera, streamed textures, Box3D scene, native GXM renderer and HUD are
active. The earlier [explorer measurements](trail-103-motion.md) used a
different workload. There is no full combat or AI timing claim here.

## Travel check

A signed private conversion reached the handheld with 263 files and
184,876,090 uncompressed bytes. It included seven area scenes. A separate
check ran the same doorway sequence twice, once with each program build.
The pause check preserved position and random state. The leader walked
11.020 m from Forest Clearing to Elven Ruins, then 3.325 m to return
through the reciprocal entrance. The checks recorded two area arrivals,
one trigger entry and exit, 4,677 script instructions, two random words,
two plot changes and one spoken text line. No reply was selected.

| Run | Initial load (ms) | Outward load (ms) | Return load (ms) | Maximum sampled heap (bytes) |
| --- | ---: | ---: | ---: | ---: |
| B1 | 4,338.47 | 1,964.26 | 3,731.06 | 12,382,728 |
| B3 | 4,343.61 | 1,963.61 | 3,745.78 | 12,394,464 |

At the Elven Ruins entrance a scripted conversation took over. A timed
route cannot advance with this panel active. Its image helped identify
two presentation issues, an actor selector in place of a name and visible
inline emphasis tags. This area has no timed result in the table.

## Matched walking routes

Each cell shows **mean display FPS / 1% low FPS / missed refreshes**.
A range covers the two runs at the same resolution, rounded after
measurement. The columns show internal world resolution. The UI stays
at 960×544. These are the NEON runs.

| Start | 960×544 | 720×408 | 480×272 |
| --- | --- | --- | --- |
| B2 Forest Clearing | 57.82 / 29.93 / 66 | 59.64 / 39.90 / 9 | 59.94 / 59.71–59.72 / 0 |
| B4 Denerim Market | 50.80–50.85 / 19.59–19.96 / 322–324 | 54.08 / 25.65–26.28 / 195 | 55.10 / 28.34 / 158 |
| B5 City Gates | 59.09–59.15 / 29.93–29.94 / 24–26 | 59.54–59.58 / 35.90–37.14 / 11–12 | 59.87 / 53.73–53.74 / 2 |
| B6 Palace District | 42.68–42.70 / 16.85–17.67 / 727–728 | 45.31–45.43 / 19.95–19.96 / 575–581 | 53.07 / 29.91 / 233 |

The input plan drives 900 fixed 30 Hz ticks. The renderer interpolates
two views per tick and aims for the display's 59.94 Hz. Each run excludes
60 warmup frames and measures 1,800 presented intervals. A missed refresh
extends the displayed frame. Every batch completed the same player and
companion distance within its area at all three resolutions. All 50,400
measurement frames had a presentation record. The 1% low is the inverse
of the mean of the 18 slowest displayed intervals. Read `p99_us`
separately. A low average cost can hide a late presentation.

B1 and B3 each include one Forest walk as a smoke check. B2 used the B1
program. B4–B6 used B3 with the starting location changed. In B2, B4,
B5 and B6 the sequence of widths was 960, 720, 480 and then the reverse.
B2 also ran two scalar walks at 960 between the two halves. Scalar
preparation averaged 6.95–6.96 ms, versus 5.80 ms with NEON. The
corresponding scalar runs missed 69 and 68 refreshes. These initial packs
precede the later expanded tracked actor and animation conversion.
The resident limit was 12 and the texture budget was 8 MiB.

## Interpretation

* Palace display waits dropped from 11.72–11.75 ms to 7.01–7.02 ms at
  one quarter of the pixels. Preparation stayed near 6.35 ms. Inspect
  surface coverage and texture traffic alongside CPU work.
* Market still missed 158 refreshes at 480×272. It averaged about 408
  draws and 217,000 triangles. Its 6.94 ms preparation and 5.50 ms
  submission leave little room for other work.
* City Gates approached the refresh rate while still missing frames.
  Judge changes on both repeatability and the slowest intervals.
* The measurement hooks expose CPU preparation, submission and waiting.
  They provide no direct GXM execution time. These intervals can overlap
  device work. The CSV's movement time is part of simulation time. Both
  are amortized over displayed frames.
* Clock samples at both ends were 333 MHz CPU, 111 MHz GPU, 222 MHz bus
  and 111 MHz crossbar. The battery sensor ranged from 30.21 to 30.42 °C.
  No CPU or GPU junction temperature was available. Maximum sampled
  tour heap was 16,790,112 bytes. GPU resources and other allocations
  outside newlib are separate.

See the [campaign verification commands](../../native/vita/adventure/README.md#testing-and-limits).
Only aggregate results are stored here. The local conversion, captures,
USB messages and saves stay outside the repository.
