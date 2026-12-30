# Vita port progress

## What can run now

[DAO Trail](area/README.md) is the working name for the native 32-bit
Vita program. The [campaign build](adventure/README.md) uses the same
renderer and movement code with data converted from the PC installation.
The campaign can start a new Dalish hero or import a selected save.
This is a partial port of the original campaign.
The separate three-area explorer can run without campaign files.

The [fresh Dalish start on hardware](../../evidence/vita/dalish-origin.md)
went through character creation, Forest Clearing arrival, six dialogue
choices, an item award, Tamlen joining and travel into the Elven Ruins.
The linked Vita restored a manual party save in the ruins and the earlier
forest autosave, then accepted movement. All 70 comparable fields agreed
with the desktop recording. This travel run predates autonomous enemy
acquisition. Dialogue uses localized text and skips cinematic playback.

| Campaign gate | Evidence | Still to verify |
| --- | --- | --- |
| Character creation | Four class and gender combinations on desktop, female rogue on Vita | More creation choices and other origins |
| Dalish origin | [Desktop controller run](../../evidence/vita/dalish-origin.md#desktop-origin-through-ostagar) from character creation through the farewell, six transitions and both Ostagar arrival conversations | Repeat the expanded route on Vita, restore cinematics and missing motion clips |
| Combat | [Two wolves and 54 XP on Vita](../../evidence/vita/dalish-origin.md#forest-wolf-encounter-on-desktop-and-physical-vita). Desktop origin includes the Ruins fights, 21 hostile deaths and 4,980 XP | Verify the later fights on Vita |
| Save and travel | Two-person party restored in the earlier handheld test. Desktop rebuilt each of six arrival states and resumed manual and automatic saves at Ostagar in separate launches | Verify the new area checkpoints on Vita |
| Ostagar | Reached through the story on desktop. Converted models cover 49 of 96 placed creatures, including the arrival speakers | Complete the missing actor coverage and verify handheld arrival |
| Performance | Historical scene and traversal measurements below | Resume optimization after integrated gameplay |

The 1.04 QA title has walked through two scripted entrances on the
physical handheld. The [28 measured campaign tours](../../evidence/vita/trail-104-campaign.md)
cover four locations with a two-person party. None maintained one
presentation per refresh at 960×544. The campaign results cover the
USB QA build. The most recent separately verified interactive release
is explorer 1.01. See [build instructions](area/README.md#build-the-vpk)
and [the USB testing workflow](companion/Stock-USB.md).

| Milestone | Status | Remaining proof or dependency |
| --- | --- | --- |
| Linked hardware path | DAO Physics 1.01 completed 12 requests. DAO Trail 1.00 completed 22 and 1.01 completed 32 with four GXM captures | The original link still needs a manual VPK install for program changes. Stock USB QA handles later campaign tests |
| [Unattended QA](companion/README.md) | The Windows panel completed VitaShell staging and verified a Wi-Fi module update. [Local checks](../../evidence/vita/trail-lab.md) covered automatic reconnect, app changes and recovery | The original Wi-Fi listener refused the connection. The owner has switched to USB for further testing |
| [Paired USB QA](companion/USB.md) | The original pairing, active volume and six area filenames were checked. A simulated cable carried ten launches | No startup note or authenticated serial reply from the custom user module on the device. The stock edition supersedes it for hardware tests |
| [Stock VitaCompanion USB](companion/Stock-USB.md) | [Physical verification](../../evidence/vita/trail-lab.md#physical-usb-results) passed ten tests in three signed batches, including a new submission via rclone, two program changes, three GXM images, all three physics areas and a scored Denerim walk | Only the QA title updates. Keep the serial link private and Vita Wi-Fi off for isolation. Recovery from disconnect, crash and low power still need hardware tests |
| Real area physics | 180 physical cases per release, real terrain, controller groups, probes, props, triggers and pinned cloth. Four-controller mixed means were 2.39–2.83 ms on 1.01 | All 16-controller p99 results exceed 5 ms. Compare with the cost of simulation in a live encounter |
| Renderer | The native GXM renderer supports depth, lighting, alpha discard, compressed mip chains, skinning and native HUD. The [1.03 explorer](../../evidence/vita/trail-103-motion.md) and [1.04 campaign](../../evidence/vita/trail-104-campaign.md) have separate results | Check visibility, animation and shading costs in Market and Palace. Measure active combat and input latency |
| Asset conversion | C++17 converter with authored player LODs, compact skin palettes, terrain baking, foliage billboards, spatial batching, saved companion and optional residents | Unsupported equipment, models, dynamic objects and advanced materials remain |
| Memory | One live world, background area loading and an 8 MiB mip pool. Campaign tours sampled up to 16.01 MiB of heap on the handheld | Capture transition peaks including graphics allocations. Measure longer sessions and denser groups |
| Exploration | The original three-area viewer has terrain motion, camera, companion controls, inspection and animated walking | Follower overlap persists. This mode lacks campaign scripts |
| [Campaign exploration](adventure/README.md) | The [physical round trip](../../evidence/vita/trail-104-campaign.md) executed 4,677 script instructions, one dialogue line and two plot changes. Converted inventory, map and roster are viewable. Desktop tests cover rejected travel and menus | Check choices, new areas, party changes, actor placement, battles and saved state on hardware |
| [Private campaign transfers](companion/Stock-USB.md#campaign-data-on-an-existing-station) | The physical USB station verified a 263-file campaign conversion with seven scenes. Later programs and starting locations reached the same QA title unattended | Keep the content private and monitor card space. The serial interface has no free-space report |
| Campaign portability | [Item restrictions and interactions](campaign/README.md), saved equipment, typed orders and original script events run in portable C++. The converter reads the game data offline | Gameplay AI, combat resolution, effects, audio, cinematics, full save compatibility and a complete UI remain. See the [dependency map](../physics/DEPENDENCIES.md) |

## Physical PlayStation Vita

The earlier [hardware sessions](../../evidence/phase6/vita-physics.md)
used generated scenes. Median walking cost was 51.820 µs per iteration.
32 active bodies took 1.199 ms per step and 32 sleeping bodies took 0.110 ms.
These figures exclude loading, the campaign, GXM and actual game collision.
No clocks were recorded in that build.

### One view per refresh on hardware

The [1.03 report](../../evidence/vita/trail-103.md) covers the initial
recording, intermediate builds and a depth-order correction. At 960×544
the P10 runs delivered 59.94 FPS with 1% lows of 59.710 in Forest,
59.718 in Ruins and 59.689 in Market. The first two had a companion.
Market was solo. Each run measured 1,800 display intervals with no
missed refreshes. The same inputs also passed at 720×408 in both party
areas. The controller and simulation ran at 30 Hz. A 60 Hz presentation
rate for this workload does not establish full-game performance.

### USB station baseline

The stock VitaCompanion 1.13 station exercised the installed party packs.
In Denerim the player was alone. With a 720×408 world and a 960×544
interface, the first recorded walk produced **29.970 FPS and a 29.919
FPS 1% low** across 1,800 display intervals. The 30 Hz policy used
exactly 3,600 panel refreshes. A single tour does not establish campaign
performance. The current target is **one presentation per panel refresh**
(roughly 59.94 Hz, 16.68 ms), with simulation and scripting time preserved.

### Interactive physical baseline

The [1.01 hardware report](../../evidence/vita/trail-101.md) covers
17,280 isolated physics ticks, 4,860 short graphics intervals and
16,200 displayed intervals after warm-up. The longer walks were at
960×544, with the original 333/111/222/111 MHz CPU/GPU/bus/crossbar
readings. The battery sensor ranged from 30.50 to 30.55 °C. No
overclock was applied. Medians below use three passes per area.

| Area | Characters | Display FPS / 1% low | Display p99 ms | 4 mixed mean / p99 ms | 16 mixed mean / p99 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Forest Clearing | 2 | 29.97 / 19.97 | 50.05 | 2.638 / 3.306 | 6.350 / 7.715 |
| Elven Ruins | 2 | 29.97 / 19.98 | 50.05 | 2.387 / 2.932 | 4.804 / 6.056 |
| Denerim Market | 1 | 29.97 / 19.99 | 49.99 | 2.835 / 3.608 | 6.853 / 8.335 |

The runs fit two display refreshes *on average*. The repeated three-refresh
intervals matter in play. Elven Ruins showed the most uneven spacing
despite no texture reads in the measured minute. The CPU loop p99 stayed
under 33.5 ms in the median run. Prioritize the display scheduling
comparison. The [per-block data](../../evidence/vita/trail-101-pace.csv)
marks one rollover and withholds its excess count. Callback timestamps
are independent of that counter. The [short test data](../../evidence/vita/trail-101-hardware.csv)
separately covers CPU physics and graphics submission intervals.

### Historical solo baseline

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

The original steady-state budget was 33.33 ms per displayed frame,
including about 3–5 ms for representative physics. The 64-agent case
is a scaling test. Check frame-time tails and repeat after sustained
load with clock and battery sensor readings. A successful short route
alone cannot establish sustained 30 FPS. Stock GXM exposes no GPU timer
in this implementation. Wait, render submission and wall intervals are
separate. The battery sensor is not a processor temperature sensor.

## Development build 1.02

These development checks precede the separate QA station results above.
The interactive VitaSDK VPK uses the same title and contains no game assets.

* A [recording](bridge/README.md#optional-tours-and-photos-in-102)
  can change the route, camera, world size, solver, texture budget,
  actor limit and display pacing within a running session. The local
  [batch tool](bridge/README.md#preparing-a-batch-without-changing-the-app)
  defaults to the existing 1.01 presets. It refuses unsupported commands.
  It creates text inputs on the developer machine without connecting
  to the device. Reconnecting and changing native code still need an
  owner present for the interactive title. The separate QA title
  supports unattended relaunch and replacement.
* The Denerim converter resolved 55 of 90 active records in a private
  market save to supported humanoids. The four-resident DAV occupies
  30,362,544 bytes and the twelve-resident DAV 33,778,084 bytes. The
  latter stores 750 bones across 82,463 skinned vertices. Idle clips
  use distance-based sampling. Stationary characters block movement
  and can be inspected. They have no dialogue or behavior scripts.
* The Linux converter and Windows x64 build under Wine produced identical
  resident sections. The original player showed small floating-point
  differences. Both tools retained the earlier solo and party formats.
  Windows hardware testing of the converter remains open.
* The batch tool exercised all 16 fixed presets with the original 1.01
  helper and host player on Linux. A separate 1.02 loopback accepted
  20 requests, including two new recordings,
  and returned eight mock PNGs. It verified the matching VPK and data,
  controller limits, CRCs, settings, response format and closure. The
  separate desktop Vulkan preview replayed recordings in all three
  areas at three world sizes with native-sized HUDs.
* The new [GXM actor streams](area/gxm/README.md#actor-streams) cache
  unchanged posed vertices and lighting. A host replay of 1,800 measured
  frames per area skipped relighting 41.3% of visible character vertices
  in the forest, 41.6% in the ruins and 79.6% in the twelve-resident
  market. The market's two pose buffers occupied 4,620,288 bytes. These
  are observed work counts from a host test double. Time saved on the
  handheld is unknown.
* The new display policy waits for the submitted flip and prevents
  a second flip on the next consecutive refresh if the callback arrived
  on the same pulse. The refresh wrap, pacing model, joint pose limits,
  contact shadows, lighting tolerance and schema checks passed locally.
  The first hardware comparison should vary only display pacing, then
  separately compare resolution and the number of residents.
* A VitaSDK ARM build completed from the app in `8b299f0`. The
  [60 physics cases](../../evidence/vita/area-arm-qemu.csv) were
  replayed with the newer packs under ARM Linux QEMU. GCC and Clang
  matched on every quantized motion and ray digest and reproduced
  the earlier aggregate. These tests isolate the collision workload
  from the viewer's resident roster.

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

The original 1.00 conversion used BC1 / BC3, a 512-pixel maximum dimension,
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

The 1.01 checks left at least 212 MiB of kernel user memory and 66 MiB
of free CDRAM at recorded endpoints. The highest sampled fragmentation
was 12.948%. At least one free heap span of 106.10 MiB or more remained
at each sample. The
1.01 market's 8 MiB cache covered about 98% of visible texture requests
at full detail. These samples exclude short-lived allocations between
measurements.

The measured 1.00 graphics runs left at least 212 MiB of kernel user
memory and 60 MiB of CDRAM free at row endpoints. The largest free
heap span was at least 109.81 MiB. Use these provisional engineering
limits for the next content pass. Reserve 128 MiB for the explorer and
192 MiB for campaign builds, which stage a replacement session while
keeping the original session playable on a rejected save. Aim for less
than 64 MiB sampled steady-state heap use, prefer no more than 40 MiB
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
