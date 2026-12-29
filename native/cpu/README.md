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

This checks the shared math kernels on those inputs. It does not validate
quaternion conversion to matrices, the full animation graph on ARM, or
physical Vita performance. Subnormal handling can differ across targets.
The desktop engine still has x86 vector types outside these portable kernels.
