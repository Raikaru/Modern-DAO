# Vita physics on hardware

One physical PlayStation Vita completed 12 linked requests. Three
requests per preset, each creating three fresh scenes per workload,
gave **216 passing rows**. All the recorded iterations were finite
and met the [workload checks](../../native/vita/README.md#results).
The app tested synthetic collision, movement, rigid bodies and cloth.
It ran without the campaign, game data or a graphics workload.

| Workload | Size | Median per iteration | Range of pass means |
| --- | --- | ---: | ---: |
| Closest ray | Standard grid | 27.59 µs | 27.43–27.66 µs |
| Mixed sweep | Sphere, capsule and box | 51.97 µs | 51.64–52.50 µs |
| Capsule movement | Step and wall course | 51.82 µs | 51.54–52.25 µs |
| Active bodies | 32 spheres | 1.199 ms | 1.195–1.200 ms |
| Sleeping bodies | 32 spheres | 0.110 ms | 0.109–0.111 ms |
| Active bodies | 128 spheres | 4.936 ms | 4.927–4.953 ms |
| Sleeping bodies | 128 spheres | 0.536 ms | 0.534–0.538 ms |
| Cloth | 64 particles | 0.397 ms | 0.396–0.399 ms |
| Cloth | 256 particles | 1.757 ms | 1.749–1.759 ms |

The [full summary](vita-physics.csv) includes all four presets and
reports microseconds. The table uses the standard preset except for
128 bodies and 256 particles. Each row aggregates nine pass means.
One pass includes 120 steps at a simulated 30 Hz for rigid bodies,
90 at 60 Hz for cloth, or a loop of queries or moves. The timer covers
physics, state readback and correctness checks. Setup, display and
network transfers are outside it. Individual step times and tail
latencies cannot be recovered from these totals.

The 128-body sleeping workload took about 89% less time per step than
the active one. This supports keeping inactive scenery asleep on the
handheld. The test wakes no sleeping bodies and checks every body even
when sleeping. Its sphere grid has no character rigs, AI, game callbacks
or busy stacks. Cloth runs separately. Combining these figures into a
campaign frame rate would ignore both workload differences and the
remaining CPU, graphics and memory costs.

## Setup and reproduction

* DAO Physics 1.01, VitaSDK release build, single precision, Box3D
  `804557eb957ae77454c33f09b34a23bd4ffb0708`, `BOX3D_DISABLE_SIMD=ON`.
  This package predates the final controller incline corrections. It
  measures the scalar path. No claim about handwritten NEON performance
  follows from this run. The device model, clock policy and temperature
  were unrecorded.
* The [Windows companion](../../native/vita/bridge/README.md) transferred
  the package over local Wi-Fi, checked the reply to each request and
  wrote each CSV to a private mounted folder. The offline startup pass
  was excluded. Only the aggregate results are tracked here.
* For a new session use [linked mode](../../native/vita/README.md#linked-mode)
  and a separate folder. Submit each of the four presets three times
  with distinct request IDs. Run
  `python3 -B native/vita/report.py /path/to/session --runs-per-preset 3`.
  The report checks all request IDs, counts, workload order, build
  identity, platform and pass status before releasing aggregate data.
