# Shared engine CPU checks

This standalone CMake target exercises code used in the Linux campaign and the
portable engine without bringing up a renderer, audio, proprietary physics, or
a game installation. Use a fresh build directory for each toolchain.

From the repository root, the five basic checks cover asset lookup, material
bindings, scene traversal and update batches, game poses and the scalar pose
fallback.

```sh
cmake -S native/cpu -B build/cpu -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/cpu --target dao_cpu_checks --parallel 2
ctest --test-dir build/cpu --output-on-failure
```

For ten checks, add the following options to the configure command. Supply
local source trees. Box3D adds campaign queries, body and joint behavior,
cloth and mesh tests. Classic TinyXML adds the campaign OPF decoder test.

```sh
-DDAO_BOX3D_ROOT="$BOX3D_ROOT" -DDAO_CPU_TINYXML="$TINYXML_ROOT"
```

## ARMv7 builds

```sh
cmake -S native/cpu -B build/cpu-vita -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DDAO_CPU_NEON=ON -DDAO_BOX3D_ROOT="$BOX3D_ROOT" -DDAO_CPU_TINYXML="$TINYXML_ROOT"
cmake --build build/cpu-vita --target dao_cpu_checks --parallel 2
```

This links standalone ARM executables. It does not package, install or run
anything on a Vita. For repeatable emulation use a Linux ARMv7 hard-float
toolchain with a Cortex-A9 compatible baseline. Set `ARM_RUNTIME` to the
directory containing the ARM loader and libraries.

```sh
cmake -S native/cpu -B build/cpu-arm -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$ARMHF_TOOLCHAIN" \
  -DCMAKE_CROSSCOMPILING_EMULATOR="qemu-arm;-cpu;cortex-a9;-L;$ARM_RUNTIME" \
  -DDAO_CPU_NEON=ON -DDAO_BOX3D_ROOT="$BOX3D_ROOT" -DDAO_CPU_TINYXML="$TINYXML_ROOT"
cmake --build build/cpu-arm --target dao_cpu_checks --parallel 2
ctest --test-dir build/cpu-arm --output-on-failure
```

`DAO_CPU_NEON` requires the pose check to use the NEON path. The second
pose check always selects the scalar implementation. Both preserve the
order of products and sums with floating point contraction disabled. The
Box3D ARMv7 build defaults to its scalar ABI independently of pose SIMD.

## Verification

Release builds used Box3D revision `804557e` and TinyXML 2.5.3.

| Platform | Result |
| --- | --- |
| Linux x86-64, Clang 19 | All ten checks passed |
| Linux ARMv7 hard-float, GCC 14, QEMU Cortex-A9 | All ten checks passed |
| VitaSDK GCC 15.2 | Ten ARMv7 executables linked, execution untested |

Each pose check exercises 200,000 quaternion and scale cases, 20,000 full
matrix products and a shared bone palette with invalidation. Desktop campaign
checks also covered Vulkan, material range packing, visibility and physics.

A separate private validation sampled 3,087 transform updates in an active
Denerim Market campaign, with 2,968 distinct records. The Linux campaign ran
the gameplay and scene work with GPU draws suppressed during the CPU sample.
The replay checked the composed quaternion against the recorded result, then
used the recorded parent and rotation-translation matrices to recompute the
node, scaled world and model-space transforms. All four outputs matched
bit for bit in every sample on x86-64 SSE, AVX and scalar and on emulated
ARMv7 NEON and scalar. No captured game data is distributed.

## Local translation and rotation

The Linux animated node path now uses the same inline translation and
rotation conversion as these checks. The implementation retains the
original mix of float and double operations and their rounding points.
A three-coordinate vector occupies a four-lane register. Its final lane
has no defined value in the original calculation. The new code writes
zero there and consumes only XYZ. This does not change field layout or
the save format.

Another 28 s Market sample captured 2,158 transforms with 2,085 distinct
inputs and outputs. This replay included the original source vectors,
quaternions, scale, parent and inverse matrices. The composed quaternion,
translation XYZ, rotation-translation matrix, node, scaled world and
model-space matrices all matched bit for bit on the same five paths.
The legacy padding held NaN for 29 records. The new padding was zero for
every sample on every path.

A separate Linux campaign check recomputed the previous translation and
matrix calls immediately after each new transform. It checked all matrix
elements and translation XYZ bitwise, and checked that the new fourth
lane was zero. Counts include complete blocks of 32,768 transforms inside
each measured window.

| Route | Seconds | Live transforms checked | Mismatches |
| --- | ---: | ---: | ---: |
| Denerim Market | 20 | 4,259,840 | 0 |
| City Gates | 5 | 1,048,576 | 0 |
| Palace | 5 | 425,984 | 0 |

These timed combat checks used unprotected parties. All three runs passed
the HUD and activity checks. The sampled live transforms had unit local
scale and identity facial rotation. The automated tests exercise other
scales and rotations.

An isolated Linux x86-64 replay compared the previous out-of-line conversion
against this inline path, each including quaternion composition and all
three matrix products. Clang 19 used `-O2` with FP contraction disabled.
Each block repeated the 2,158 records 128 times. The table reports median
thread CPU time across ten blocks per path after two warm-ups, alternating
which path ran first. Complete outputs were compared after each pair.

| Target | Previous ns per transform | Inline ns per transform |
| --- | ---: | ---: |
| SSE2 | 37.09 | 27.84 |
| AVX | 33.87 | 25.04 |

The isolated replay excludes scene traversal and cannot establish an
FPS change. Profile-guided builds can already inline across translation
units. ARM emulation checks correctness only. The full animation graph
on ARM and physical Vita performance remain unverified. Subnormal handling
can differ across targets. The desktop engine still has x86 vector types
outside these portable kernels.

## Identity transforms

The x86 SIMD path can copy a rotation when the face rotation is the
identity, and a pose when all scale factors are one. Both shortcuts
check for negative zero, subnormals, infinity and NaN in the data they
would copy. Those cases still use the arithmetic path. Non-identity
rotations and non-unit scales keep the previous products.

The standalone pose checks now include 4,096 identity products using
every combination of eight input values. The comparison uses the full
Hamilton product of the selected backend. Signed zero must match,
and two NaNs are accepted regardless of their sign or payload. ARMv7
NEON may flush a tiny subnormal to zero while scalar arithmetic retains
it. This pre-existing difference appeared in the emulated ARMv7 edge
cases. The new shortcuts apply only to x86.

A diagnostic Linux campaign compared the full Hamilton product and the
full 4×4 scale product against the new outputs at every observed node.
All components matched bit for bit. Each thread reported cumulative
counters every 16,384 transforms. The table includes differences
between complete reports within each active gameplay window.

| Scene | Nodes | Used identity rotation | Copied unscaled pose |
| --- | ---: | ---: | ---: |
| Denerim Market, 30 s | 5,881,856 | 5,881,856 | 5,881,856 |
| City Gates, 5 s | 1,081,344 | 1,080,907 | 1,081,344 |
| Palace, 5 s | 704,512 | 704,202 | 704,108 |

A separate private Market replay used all 2,307 captured transforms,
including the warm-up. Clang 19 used `-O3 -ffp-contract=off`. Each path
processed the capture eight times per block. The test alternated order
in an ABBA sequence, warmed up for eight pairs and measured another
200 pairs using the thread CPU clock. It verified every final rotation,
world and model-space matrix against the capture after each block.
The timings include local translation, quaternion composition,
rotation conversion and parent, scale and inverse products.

| Target | Median previous / new (ns per node) | Pairs faster | Median paired change |
| --- | ---: | ---: | ---: |
| SSE2 | 27.24 / 23.54 | 184 / 200 | −13.6% |
| AVX2 | 21.64 / 16.64 | 187 / 200 | −22.1% |

An earlier run also favored both shortcuts with smaller changes of
about −11% and −15% respectively. These results apply to the recorded
input distribution. Scenes with frequent facial animation or rescaling
can spend more time on the fallback paths. Neither run measures FPS.

## Animation track presence

For each exported channel the Linux controller previously searched the
clip rows for any bound key on every update. Binding a clip is the only
operation that changes these key pointers. The first cursor for each
channel now stores the answer in its existing padding. A bind refreshes
the table, including released rows until they are rebound. Advancing
or resetting a playhead changes only the cursor index. These operations
leave the answer intact. The scene update test exercises adding and
replacing rows, changing indices and clearing key pointers.

The same active Linux campaign runs compared every new lookup to a full
row search. The answers matched, including after clip changes. Counts
use the difference between complete 16,384-lookup reports on each of
five reporting threads. A cached lookup reads at most one presence flag.

| Scene | Lookups | Key pointers read before | Mean previous reads per lookup | Row binds |
| --- | ---: | ---: | ---: | ---: |
| Market | 7,651,328 | 24,381,195 | 3.19 | 1,667 |
| City Gates | 1,277,952 | 4,414,113 | 3.45 | 106 |
| Palace | 802,816 | 3,146,680 | 3.92 | 118 |

A diagnostic loop also counted the bound channels of each object using
both methods in ABBA order. The times below sum the elapsed nanoseconds
from monotonic timers across reporting threads, then divide by the number
of complete traversals. The cached time includes the separately measured
cost of all table refreshes in the same samples.

| Scene | Traversals | Mean scan / cached with refresh (ns) |
| --- | ---: | ---: |
| Market | 67,901 | 1,341 / 354 |
| City Gates | 8,029 | 2,517 / 448 |
| Palace | 6,943 | 1,482 / 329 |

The diagnostic loop reads consecutive columns without doing animation
blends. Its times exclude the rest of the controller. The x86-64 VM
ran Box3D with direct Vulkan, GPU draws suppressed during the windows
and restored for HUD checks. Compilation ran concurrently and the VM
reported CPU throttling throughout. The elapsed times include clock and
scheduling costs. They do not quantify savings per frame.
