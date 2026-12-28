# CPU physics comparison

This test compares the port's [Box3D adapter](../PHYSICS.md) with the Linux x86-64 PhysX 2.8.3.3 SDK. Both run in one release executable. The measurements include the adapters and exclude game rendering, file I/O, network access and SDK startup. They cannot establish a frame rate for the game or predict how much time the original Windows executable spends in physics.

Box3D was compiled locally from [804557eb](https://github.com/erincatto/box3d/commit/804557eb957ae77454c33f09b34a23bd4ffb0708), the main branch tip at the time of the test, 56 commits after v0.1.0. The linked b3GetVersion function reports 0.2.0. Upstream CMake metadata still says 0.1.0. The release configuration used -O3, single precision and SIMD, with AVX2 available. The benchmark prints the linked version, configure-time revision and CPU support at startup. Reconfigure after updating the checkout.

## Results

Medians across 32 paired trials on an AMD EPYC 9V74 virtual machine with Clang 19.1.7. Two 16-pair runs used one pinned virtual CPU apiece, CPU 3 and CPU 1, in sequence. The [per-scene table](../../evidence/phase6/physics-timings.csv) includes both runs, paired ratios and interquartile ranges. For active bodies the relative performance depends on the number of bodies. The difference at 256 is small compared with variation in the first run.

| Workload | PhysX | Box3D | Change in time with Box3D | Faster Box3D trials |
| --- | ---: | ---: | ---: | ---: |
| Load all 13 areas from memory | 729.445 ms | 172.856 ms | −76.3% | 32/32 |
| One downward ray | 0.661 µs | 0.420 µs | −36.5% | 32/32 |
| Reset then move one controller | 9.257 µs | 1.810 µs | −80.4% | 32/32 |
| One continuous walk update | 1.978 µs | 1.423 µs | −28.0% | 32/32 |
| One active step, 64 boxes | 32.962 µs | 40.073 µs | +21.6% | 4/32 |
| One active step, 256 boxes | 159.692 µs | 150.901 µs | −5.5% | 27/32 |
| One sleeping step, 64 boxes | 1.326 µs | 0.357 µs | −73.1% | 32/32 |
| One sleeping step, 256 boxes | 1.540 µs | 0.358 µs | −76.8% | 30/32 |

The first implementation took 3.43 µs per continuous walk update in a 12-pair pilot. Profiling found that it was traversing the same mesh twice. The revised adapter visits the overlapping shapes once per sweep, solves face-interior contacts directly on vertical sweeps, and uses Box3D shape casts for the other contacts. It skips copying body states when the world is asleep. Both the pilot and revised build reached the same peak positional error on the continuous walks.

## Reproduction

Build native with the [Linux PhysX prerequisites](../README.md) and [Box3D checkout](../PHYSICS.md), set DAO_PHYSICS_INPUTS and supply private walk starts. Use an idle machine, choose a CPU in the process's allowed list, and finish the correctness tests before timing.

    cmake --build ../box-build --parallel
    ctest --test-dir ../box-build --output-on-failure
    HOME="$PWD/../box-build/physics/profile" taskset -c 3 \
      ../box-build/dao_physics_bench ../private-inputs ../box-build/physics \
      ../timings.csv ../private-routes 16
    python3 native/benchmarks/report.py ../timings.csv
    python3 native/benchmarks/report.py ../timings.csv --split

Use a dash instead of the routes directory to skip continuous walks. Keep the raw CSV private. It includes aggregate checksums to ensure the compiler cannot discard the operations. Run the benchmark on the CPU. A GPU allocation would add no value here.

## Method and limitations

- Warm both engines once per scene and workload. Alternate which engine goes first. Measure entire batches with a monotonic clock. Accumulate elapsed times per trial before dividing by the number of operations. Compare the two medians. The VM reported one CPU throttling interval of about 42 ms in the second run and none in the first.
- Loading includes parsing the in-memory area envelope, constructing geometry and binding records. PhysX uses the SDK's NXU reader, cooking and observer. Box3D uses a direct reader for the static subset. Release the scenes outside the timer and verify the SDK mesh cache is empty before each load.
- Replay 13,312 identical downward rays eight times each, 106,496 queries per trial. Compare all query results separately in the fidelity tests.
- Reset for each of the 38,220 independent moves. PhysX must reposition its controller, while the candidate starts from a value. Use the continuous walk result to estimate uninterrupted motion. Each trial covers 3,840 frames across 16 routes from two party members in Forest Clearing. These routes use the original static area and synthetic input commands.
- For rigid bodies, time 90 fixed 1/30-second steps on each fresh world with 64 or 256 separated falling boxes. The active workload includes free flight, rebounds and settling. For the sleeping workload, advance another fresh scene for 240 untimed steps, verify every body is asleep and then time 90 steps. The game contact groups let these boxes hit the floor and exclude box-to-box contacts. This is a simple drop workload. Stacks, joints, cloth, full AI and combat remain unmeasured.
- See [the accuracy results](../PHYSICS.md) before adopting the adapter. The speed comparison does not imply identical behavior.
