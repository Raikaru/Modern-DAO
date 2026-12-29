# DAO Physics on Vita

For actual area loading, animated walking and native GXM rendering, see
[DAO Trail](area/README.md) and the [hardware progress tracker](PROGRESS.md).
The [1.01 results](../../evidence/vita/trail-101.md) cover 32 physical
requests, including nine minute-long walks. A running link can execute
[batches](bridge/README.md#preparing-a-batch-without-changing-the-app).
For unattended QA builds, [DAO Trail Lab](companion/README.md) adds
a separate test title, signed updates and a Windows x64 panel.
The [USB edition](companion/USB.md) stages files through VitaShell and
uses one serial cable between the PC and Vita during tests. USB drive
readback alone cannot confirm the active storage, serial link or app launch.
The original smoke benchmark below uses a separate package and title.

This small benchmark runs the same six physics workloads on Vita and a
development PC. Both builds link the game's `dao_collision` target from
[`native/collision.cmake`](../collision.cmake). All geometry, motion and
cloth are generated locally. The test needs no game files, retail SDK or
renderer. The default 1.00 build is offline. The optional 1.01 build adds
[linked mode](#linked-mode) after the same offline run. Both use the same
title ID, so installing one replaces the other.

## Run offline on Vita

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

## Linked mode

Use the **1.01** package and the [standalone Windows helper](bridge/README.md)
from the same kit. Extract both to a local folder in Downloads and run
`Vita-Link.exe`. Paste the full address of the synchronized folder. Both a
mapped drive and a network path work. The older PowerShell package uses
`Link-Test.cmd` and a folder picker instead.

If the initial connection times out, confirm that VitaShell has SELECT set
to FTP. Leave the FTP server popup open. Both devices must be reachable on
the same private LAN. Check the exact address in File Explorer, including
the `ftp://` prefix and port. Guest Wi-Fi may isolate connected devices.
There is no need to open the router or weaken Windows security settings.

Keep both devices on the same trusted private network. Pairing and requests
use plaintext on the LAN. Do not forward ports or put the pairing file in a
synced folder. A party that sees the pairing value could submit benchmark
requests during that session.

1. Follow the [Windows instructions](bridge/Start-Here.txt) to select the
   private benchmark folder and let the helper transfer a fresh pairing
   file over VitaShell FTP. Stop FTP before launching the app.
2. After the three automatic passes, press **Triangle** to opt in or **Cross**
   to exit offline. The app consumes `ux0:data/dao-physics/link.txt` before
   accepting work. It shows the private Wi-Fi address and port on screen.
   The pairing stays off screen and out of reports.
3. Leave the app in the foreground while **LINK READY** is displayed.
   Keep the PC helper open. Each request runs three passes, returns one
   complete CSV, and attempts to save that same report as `results.csv`.
   The PC helper checks each report and keeps a separate copy per request.
   The Vita never accesses the synchronized folder.
4. Press **Cross** to stop the listener and exit. Checks for this button
   occur between workload rows and while waiting for data. Closing the
   Windows helper alone leaves the Vita waiting. The app requests that the
   system defer automatic suspension while linked. Connect power for long
   sessions. The listener stops after two hours, a Wi-Fi address change or
   loss of the address. Pair again for another session.

If **LINK.TXT MISSING OR INVALID** appears, repeat the pairing step.
For **PRIVATE LAN UNAVAILABLE**, check Wi-Fi and run the helper again.
After **SEND FAILED**, the last complete CSV may still be on the device.
**SENT / SAVE FAILED** means that sending succeeded but the device could
not save a local copy.

### Presets

| Name | Difference from the standard pass |
| --- | --- |
| `standard` | All six original workloads with the counts in the results table. |
| `crowd` | 128 active bodies and 128 sleeping bodies per step, in separate worlds. |
| `cloth` | A 16 by 16 sheet with 256 particles over the same area. |
| `queries` | 4,096 rays over a 17 by 17 grid of boxes, 1,536 sweeps and 1,536 walking frames. |

### Local protocol

The only endpoint is TCP port 32187 on the Vita's current RFC 1918 IPv4
address. It accepts only private IPv4 peers. The Linux simulator binds to
and accepts only `127.0.0.1`. Each connection accepts one ASCII line
terminated by LF, with single spaces and no carriage return.

```text
DAOB1 <pairing> <run_id> <preset>
```

Both identifiers are 32 lowercase hexadecimal characters. Use different
values for the pairing and run ID. The local `link.txt` contains exactly
32 ASCII bytes with no trailing newline or byte order mark. Use a fresh
random value for each session. The four presets above return the 18-row
CSV with the supplied run ID. The additional `ping` request returns
`READY DAOB1` followed by LF and leaves the last CSV alone. Invalid
requests receive no response. The connection closes after one reply.
Receive and send deadlines are three and five seconds, respectively.
Benchmark time is separate. There are no commands for files, programs,
installation, URLs or additional job parameters.

## Results

The CSV header is

```csv
run_id,pass,platform,box3d_revision,disable_simd,workload,iterations,items_per_iteration,finite,correct,elapsed_us,status
```

Each of the three numbered passes creates fresh scenes and runs the following
workloads in order. Counts here apply to the standard preset.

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

For linked sessions, use a private directory containing the matching
request and result files for all four presets. The [report tool](report.py)
requires a versioned build. It rejects a missing result, failed check,
malformed row, unexpected platform or mixed build before writing any
aggregate rows. Use `--platform host` for simulator reports. For three
requests of each preset, run

```sh
python3 -B native/vita/report.py /path/to/session --runs-per-preset 3 >summary.csv
```

The [hardware measurements](../../evidence/phase6/vita-physics.md) include
the assumptions and limitations of the first linked handheld run.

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

### Optional linked builds

Pass `-DDAO_VITA_LINK=ON` to either CMake configure command above, using a
fresh build directory such as `build/vita-host-link` or `build/vita-link`.
The Vita output is still named `dao-physics.vpk`. Check the version before
installing it.

The Linux host simulator uses the same parser, presets and CSV format with
`platform=host`. With Python 3.8 or later, CTest launches a temporary
loopback session to check pairing consumption, input handling, the receive
deadline, all four presets and exact equality of sent and saved reports.
Keep TCP port 32187 free for the test.

```sh
ctest --test-dir build/vita-host-link --output-on-failure
build/vita-host-link/dao_physics_smoke --link /path/to/private/test-folder
```

For the second command, the caller must first place a test `link.txt` in
that local folder. It is consumed on startup. Stop the simulator with
Ctrl+C. The linked executable also accepts the ordinary offline arguments.
Host and simulated results cannot establish real Vita network behavior or
device performance.
