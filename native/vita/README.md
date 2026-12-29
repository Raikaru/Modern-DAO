# DAO Physics on Vita

This small offline app runs the same six physics workloads on Vita and a
development PC. Both builds link the game's `dao_collision` target from
[`native/collision.cmake`](../collision.cmake). All geometry, motion and
cloth are generated locally. The test needs no game files, retail SDK,
renderer or network connection.

## Run on Vita

1. On a Vita already set up for running development apps, install
   `dao-physics.vpk` using your usual workflow. Its title is **DAO Physics**
   and its title ID is `DAOP60001`.
2. Launch the app once. Three passes run automatically. Leave it in the
   foreground. The screen fills in the elapsed microseconds for each pass
   and marks any failed checks in red.
3. Wait for **ALL PASSED** or **CHECK FAILED** and the path at the bottom.
   Press **Cross** to exit. If the screen says **COULD NOT SAVE RESULTS.CSV**,
   check free space and write access to `ux0:data/dao-physics` before retrying.
   Any older file may still be present.
4. Copy `ux0:data/dao-physics/results.csv` before running again. Please keep
   failed results too. Each successful save replaces the previous file only
   after the new CSV has been closed. Ignore temporary or backup files.

The [Windows quickstart](Windows-Quickstart.txt) covers the optional
[VitaShell FTP helper](../tools/Vita-Benchmark.ps1) for file transfers on a
trusted local network. The app itself never opens an FTP session. Install and
launch the app on the device, then return to VitaShell and re-enable FTP for
collection.

An external collector can write an ASCII identifier to
`ux0:data/dao-physics/run.txt` before launch. It must be exactly 32 lowercase
hexadecimal characters, optionally followed by one LF or CRLF. Missing or
malformed input gives `run_id=manual`. The app leaves the marker in place.
Use a fresh identifier for each automated run and check it on **all 18 rows**
to distinguish a new report from a previous one.

## Results

The CSV header is

```csv
run_id,pass,platform,box3d_revision,disable_simd,workload,iterations,items_per_iteration,finite,correct,elapsed_us,status
```

Each of the three numbered passes creates fresh scenes and runs the following
workloads in order.

| Workload | Iterations | Items per iteration | Checks |
| --- | ---: | ---: | --- |
| rays | 1,024 | 1 ray | Filtered closest hits alternate between raised boxes and a two-triangle floor. Check distance, shape type and normal. |
| sweeps | 384 | 1 sweep | Sphere, capsule and box casts hit the same wall at the expected distance. Check object, shape and normal. |
| walking | 384 | 1 move | A creature capsule crosses a 0.25-unit step and stops at a wall four times. Check ground support, height and side contact. |
| active | 120 | 32 bodies | At 30 Hz, spheres fall, contact the floor and receive periodic upward velocities. Check movement and wake state. |
| sleeping | 120 | 32 bodies | At 30 Hz, spheres stay asleep at their resting height. |
| cloth | 90 | 64 particles | At 60 Hz, an 8 by 8 cloth patch falls under gravity with two corners pinned. Check pins, free corner and finite positions and normals. |

`finite` and `correct` count complete iterations. Missing hits or nonfinite
results stop the affected workload early. A `PASS` row requires both counts to
equal the positive iteration count and a positive `elapsed_us`. A setup error
can yield a `FAIL` row with zero counts.

For each passing workload, divide `elapsed_us` by `iterations` and take the
median of the three values. This gives microseconds per query, move or whole
simulation step. The clock covers the physics loop, state reads and checks.
Scene setup, cooking, CSV writes and display refresh happen outside it. Vita
uses `sceKernelGetProcessTimeWide`, and the host uses a monotonic clock.
Scheduling and device power settings can affect these elapsed times. Compare
like builds and report the device model and settings alongside the CSV.
These synthetic timings alone cannot establish full-game frame rates.

## Build from source

Use CMake 3.22 or later, Ninja, a C/C++17 toolchain and a local
[Box3D checkout](https://github.com/erincatto/box3d/tree/804557eb957ae77454c33f09b34a23bd4ffb0708).
The tested revision is `804557eb957ae77454c33f09b34a23bd4ffb0708`. With Git
and a checkout, the revision appears in the CSV. A source archive reports
`unversioned`. Both builds default to single precision and scalar Box3D
kernels (`disable_simd=1`). Run the commands from the repository root.

### Linux host

```sh
export BOX3D=/absolute/path/to/box3d
cmake -S native/vita -B build/vita-host -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DDAO_BOX3D_ROOT="$BOX3D"
cmake --build build/vita-host
ctest --test-dir build/vita-host --output-on-failure
build/vita-host/dao_physics_smoke build/vita-host/results.csv
```

The executable accepts `[results.csv [run.txt]]`. With no arguments it writes
`results.csv` in the current directory with the manual identifier. Exit codes
are 0 for success, 1 for failed checks and 2 for a usage or write error.
When Python 3.8 or later is available, CTest also verifies the CSV layout,
marker validation, repeated saves and output failures.

### VitaSDK

Use a separate build directory, a local VitaSDK installation and Python 3.8
or later. Python generates the LiveArea icons and background at build time.

```sh
export BOX3D=/absolute/path/to/box3d
export VITASDK=/absolute/path/to/vitasdk
export PATH="$VITASDK/bin:$PATH"
cmake -S native/vita -B build/vita -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DDAO_BOX3D_ROOT="$BOX3D"
cmake --build build/vita
```

The result is `build/vita/dao-physics.vpk`. The package includes the Box3D
license from the local checkout and [third-party notices](licenses/SOURCES.txt).
Check those notices when changing dependency versions.
