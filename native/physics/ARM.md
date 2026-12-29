# ARMv7 physics under QEMU

The standalone [physics library](.) and its five synthetic test programs
passed on emulated 32-bit ARMv7 Linux. The test builds only Box3D and the
portable C++ sources. It needs no PhysX binaries, renderer or game data.
The full campaign still has x86-specific dependencies described in
[DEPENDENCIES.md](DEPENDENCIES.md#arm-and-neon).

## Run the checks

Use Bash, CMake 3.22 or newer, Make or Ninja, GNU `readelf`, Linux
hard-float cross-compilers, the armhf C and C++ runtime, and `qemu-arm`.
The Debian package names are `gcc-arm-linux-gnueabihf`,
`g++-arm-linux-gnueabihf` and `qemu-user`. Supply an existing Box3D source
checkout. From the repository root, run

```sh
bash native/tools/test_arm_physics.sh /path/to/box3d
```

The [script](../tools/test_arm_physics.sh) configures
[`DAO_PHYSICS_ONLY`](../collision.cmake) twice under `TMPDIR`. It checks
the ARM attributes of the Box3D and collision archives. CTest then runs
the synthetic tests through `CMAKE_CROSSCOMPILING_EMULATOR`.
Set `KEEP_ARM_BUILD=1` to retain the build directories for inspection.

| Optional setting | Use |
| --- | --- |
| `ARM_CC`, `ARM_CXX` | Override `arm-linux-gnueabihf-gcc` and `arm-linux-gnueabihf-g++`. |
| `ARM_TOOLCHAIN_FILE` | Supply a CMake cross-toolchain file in place of the two compiler names. For Clang set both compiler targets to `arm-linux-gnueabihf`, the compiler sysroot, GCC toolchain location and ARM-capable linker. |
| `ARM_RUNTIME` | Absolute path for QEMU's `-L` prefix containing `lib/ld-linux-armhf.so.3`. Defaults to `/usr/arm-linux-gnueabihf`. |
| `ARM_QEMU` | A command on `PATH` or an absolute path to the emulator. |
| `CMAKE_GENERATOR`, `CMAKE_BUILD_PARALLEL_LEVEL` | Select a single-configuration generator and job count. The default is two build jobs. |

### Replay local data

`DAO_PHYSICS_INPUTS` enables the mesh and cloth stream tests using
`meshes.bin` from [game_data.py](../../probes/game_data.py). To compare
against earlier results, also set `DAO_PHYSICS_CONTROL` to a directory
containing `meshes.csv`, `cloth.csv` and matching `area*.csv` files for the
`area*.bin` inputs. Independently, `DAO_GAME_ROOT` enables the
[cloth attachment replay](../tests/portable_cloth.md) using host Python 3
and a local game installation.

```sh
DAO_PHYSICS_INPUTS=/path/to/inputs \
DAO_PHYSICS_CONTROL=/path/to/controls \
DAO_GAME_ROOT="/path/to/Dragon Age" \
bash native/tools/test_arm_physics.sh /path/to/box3d
```

## What the two builds exercise

Both runs use ARMv7-A, hard-float, single precision, Release optimization
and `-ffp-contract=off`. QEMU emulates a Cortex-A15.

| Build | Compiler FPU | `BOX3D_DISABLE_SIMD` | QEMU |
| --- | --- | --- | --- |
| Scalar | `vfpv3-d16` | `ON` | NEON and VFP-D32 disabled |
| NEON enabled | `neon` | `OFF` | NEON available |

At Box3D revision `804557eb957ae77454c33f09b34a23bd4ffb0708`,
`src/core.h` selects `B3_SIMD_NONE` for both ARMv7 builds. Its handwritten
`src/simd_neon.h` targets AArch64. A separate syntax check with both ARMv7
compilers confirmed that vector division and square root intrinsics such
as `vdivq_f32` and `vsqrtq_f32` are unavailable. The NEON-enabled build
allows the compiler to use ARMv7 NEON operations on the scalar sources.
The library objects carried NEONv1 attributes and disassembly showed
instructions including `vmov.i32` and `vst1`. Inspect the archive objects
directly, since a linked executable may retain the startup object's FPU
attributes.

## Observed results

The host ran QEMU user mode 10.0.13 with Debian armhf glibc 2.41.
Clang 19.1.7 and GCC 14.2 both built the library and tests. Each compiler
and FPU configuration produced the following results against the same
Linux x86-64 PhysX 2.8.3 reference controls.

| Check | Per configuration |
| --- | --- |
| Synthetic | World, campaign queries, campaign bodies, portable mesh and portable cloth passed |
| Geometry | 1,195 mesh records matched vertex and index fingerprints, covering 424,026 vertices and 734,025 triangles |
| Area queries | 13,312 rays across 13 areas, 7,644 hits, all hit flags and shape types agreed |
| Gravity and pin | 50 fabrics and 3,000 steps, zero anchor drift or render-buffer differences. Absolute peak displacement differences averaged 0.005017347 and reached 0.01640177 |
| Authored supports | 50 fabrics and 15,000 steps with wind, 244 pinned vertices, maximum support drift 0.0000022013407 world units |

The largest ray distance error was 0.000995635986 world units in
`area0010`. All queries passed the existing
`0.001 + 0.000001 × distance` tolerance. Cloth displacement differences
are diagnostic. These runs measure correctness under emulation. Native
device performance, AArch64 SIMD execution and a full ARM campaign remain
untested.
