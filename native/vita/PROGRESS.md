# Vita port progress

## What can run now

[DAO Trail 1.00](area/README.md) builds a native 32-bit ARM VPK. It is a
controlled area explorer. The separate PC converter reads a private game
installation. The initial kit uses Forest Clearing and Elven Ruins starts
from two saved positions and the market arrival waypoint in Denerim. No
save file is needed on the handheld. [Windows transfer instructions](bridge/Trail-Start.txt)
and [offline build instructions](area/README.md#build-the-vpk) are available.

| Milestone | Status | Remaining proof or dependency |
| --- | --- | --- |
| Linked hardware path | DAO Physics 1.01 completed 12 physical requests. DAO Trail 1.00 completed another 22, including three real GXM captures | Verify future builds against the same workloads |
| Real area physics | 180 hardware rows passed with actual terrain, controller groups, probes, props, triggers and pinned cloth. Four-controller mixed means were 2.45–2.92 ms | Reduce repeated queries and allocation costs at 16+ controllers |
| Renderer | Three areas rendered on hardware with a character, native HUD, BC mip chains, alpha discard, lighting and depth. All 27 resolution tests passed | Independent display pacing, repeated longer routes and combined gameplay load |
| Asset conversion | C++17 converter for local installations. Authored player LODs, compact skin palettes, terrain baking, foliage billboards, spatial batching and lower-detail distant geometry | Confirm visual quality on device. Unsupported models, dynamic objects and advanced material effects remain |
| Memory | One live world, background area load, reusable frame streams. Peak sampled heap was 26.45 MiB of 128 MiB in Denerim | Validate the streaming pool on the device, including rapid area changes |
| Exploration | Orbit / first-person camera, analog movement, slope and step sweeps, distance-driven walk animation, reset, area change and surface inspection | Verify long walks on hardware. NPCs, dialogue, party navigation, combat, scripting, save restoration and native sound remain outside 1.00 |
| Campaign portability | Shared portable Box3D adapter, PC resource readers, game physics settings and renderer data types | Replace platform and x86-only assumptions in the full game, see [dependency map](../physics/DEPENDENCIES.md) |

## Physical PlayStation Vita

The earlier [hardware sessions](../../evidence/phase6/vita-physics.md)
used generated scenes. Median walking cost was 51.820 µs per iteration.
32 active bodies took 1.199 ms per step and 32 sleeping bodies took 0.110 ms.
These figures exclude loading, the campaign, GXM and actual game collision.
No clocks were recorded in that build.

**[DAO Trail 1.00 hardware results](../../evidence/vita/trail-100.md)**
cover 207 passing rows on one handheld, 17,280 physics ticks and 4,860
timed graphics submissions. Three runs per area used 333 MHz CPU,
111 MHz GPU, 222 MHz bus and 111 MHz crossbar throughout. No clock was
changed. Battery readings spanned 30.45–30.48 °C.

| Area | Native FPS / 1% low | 4 mixed mean / p99 ms | 16 mixed mean / p99 ms |
| --- | ---: | ---: | ---: |
| Forest Clearing | 59.94 / 59.76 | 2.700 / 3.487 | 6.585 / 7.814 |
| Elven Ruins | 59.94 / 59.76 | 2.450 / 3.001 | 4.986 / 6.295 |
| Denerim Market | 59.95 / 59.75 | 2.920 / 3.609 | 7.122 / 8.633 |

These are medians of three short runs at native resolution or with
NEON enabled for mixed physics. The graphics route walks one character.
The separate mixed tests have no renderer. No timing includes campaign AI.
See the [full aggregate](../../evidence/vita/trail-100-hardware.csv)
for both kernels, all controller counts, three resolutions and memory.

The intended steady-state budget is 33.33 ms per displayed frame,
including about 3–5 ms for representative physics. The 64-agent case
is a scaling test. Check frame-time tails and repeat after sustained
load with clock and battery sensor readings. A successful short route
alone cannot establish sustained 30 FPS. Stock GXM exposes no GPU timer
in this implementation. Wait, render submission and wall intervals are
separate. The battery sensor is not a processor temperature sensor.

## ARMv7 Linux emulation

QEMU Cortex-A9 executed the actual collision packs using Clang 19.1.7
and GCC 14.2. Each compiler passed all 60 rows, 5,760 ticks, 134,784
controller moves and 134,784 support rays. The tables count one compiler.
The second produced the same counts and quantized movement and ray
digests. The scalar rows also matched native Linux x86-64.

| Area | Static actors / shapes | Moves / ray hits | Contacts | Trigger events | NEON calls |
| --- | ---: | ---: | ---: | ---: | ---: |
| Forest Clearing | 102 / 119 | 44,928 / 44,928 | 3,900 | 3,438 | 2,010 |
| Elven Ruins | 495 / 934 | 44,928 / 44,928 | 4,204 | 2,744 | 2,020 |
| Denerim Market | 1,120 / 1,530 | 44,928 / 44,928 | 3,810 | 2,248 | 2,010 |

[Controller count breakdown](../../evidence/vita/area-arm-qemu.csv).
The mixed workloads exercise explicit NEON. Motion-only cases make
zero four-wide calls. A separate generated comparison matched 29,930
trajectory and contact values. All 344 blocked market proposals in the
recorded runs exceeded the viewer's one-unit permitted drop. Rejected
moves kept their old position. This guard still needs comparison with
campaign traversal on irregular terrain. There are no Vita emulator results.

## Desktop content and transfer checks

The release conversion used BC1 / BC3, a 512-pixel maximum dimension,
authored player LOD 2 and spatial simplification. Independent release
builds produced identical bytes. Each area includes 4,397 skinned
vertices, 33 used bones, a resting pose and 35 walk samples. The entire
set contains 238 textures and 2,236 mip levels. The armature and
equipment are fixed. The stored numbers include alternate LODs.

| Area | DAV / collision bytes | Stored instances | Opening draws / triangles | Skipped model entries |
| --- | ---: | ---: | ---: | ---: |
| Forest Clearing | 13,583,560 / 1,123,718 | 996 | 168 / 90,352 | 8 |
| Elven Ruins | 7,951,400 / 367,557 | 930 | 238 / 120,664 | 160 |
| Denerim Market | 26,837,704 / 795,504 | 2,157 | 381 / 199,812 | 523 |

Desktop Vulkan with Mesa llvmpipe displayed the player and walk sequence
in all three areas. Opening draw counts above exclude UI, full-screen
passes and hardware draw splitting. GXM shader and vertex tests on the
host validate data and transforms only. The PC loopback verified the
VPK and six file readbacks, status, three physics suites, three scripted
walks and three mock PNG transfers. All four earlier DAO Physics presets
also passed their link regression. Windows x64 and the ARM SELF have
been cross-built. Neither loopback nor the desktop preview exercises
Vita drivers.

## Memory budgets and graphics allocation estimates

The measured 1.00 graphics runs left at least 212 MiB of kernel user
memory and 60 MiB of CDRAM free at row endpoints. The largest free
heap span was at least 109.81 MiB. Use these provisional engineering
limits for the next content pass. Leave the application heap reservation
at 128 MiB, keep sampled heap below 64 MiB, prefer no more than 40 MiB
of tracked CDRAM and leave at least 32 MiB of CDRAM and 128 MiB of
kernel user memory free after loads. These margins allow for the next
area's staging, captures, animation, audio and unmeasured driver work.
Monitor them during longer runs. They are project targets on one
handheld, not new limits on all devices.

These are [page-rounded estimates](../../evidence/vita/area-memory-estimate.csv)
from the GXM resource layout for the release packs. Each cell shows
CDRAM / total tracked renderer MiB. They assume CDRAM allocation succeeds.
Totals include the 16 MiB driver-managed parameter buffer. They exclude
driver-private allocations, the process heap, staging of source packs,
the OS and the optional 1.99 MiB capture buffer. The application cannot
treat all system memory as available.

| Area | 960×544 | 720×408 | 480×272 |
| --- | ---: | ---: | ---: |
| Forest Clearing | 19.25 / 41.03 | 23.00 / 44.78 | 21.00 / 42.78 |
| Elven Ruins | 13.75 / 36.94 | 17.50 / 40.69 | 15.50 / 38.69 |
| Denerim Market | 31.75 / 60.65 | 35.50 / 64.40 | 33.50 / 62.40 |

Reduced sizes keep the native screen pair and add two smaller world
targets. A 720↔480 change can temporarily reach 37.25 MiB CDRAM and
66.15 MiB total renderer allocations in the market. Compare lower pixel
cost with that overhead on hardware.

## Reproducing the checks

Follow [the benchmark guide](area/README.md#benchmark-definitions) and
[converter options](convert/README.md#detail-and-compatibility). Keep
individual captures and reports private. The regression tables contain
counts without character names, file paths, pairing data, IP addresses,
screenshots or game assets. The link's last-stage marker can identify an
interruption, including a manual exit. It is not a crash dump.
