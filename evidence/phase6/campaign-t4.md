# Linux campaign performance on a Colab Tesla T4

**Historical measurements.** The [updated 1080p results](vulkan-throughput.md) cover the optimized engine, one-minute movement tests and a new comparison with DXVK Native. The figures below refer to the earlier builds. Use the matched pairs within each study for comparisons.

[Run the comparison](../../native/benchmarks/campaign/README.md) · [Primary timings](campaign-timings.csv) · [4K timings](campaign-4k.csv) · [1080p retest](campaign-inventory-check.csv) · [Running at 1080p](campaign-movement.csv) · [API counts](campaign-calls.csv) · [Playtest record](campaign-vulkan.md)

**Movement was effectively tied at 1080p. Inventory was the biggest gap.** On the updated Linux builds, direct Vulkan averaged 213.6 FPS while running and turning, versus 213.9 FPS on DXVK Native. With inventory open the rates were 138.6 and 180.2 FPS, respectively. These uncapped, offscreen tests used the campaign executable and two out-of-combat saves on a single Colab T4.

**The original direct build crashed twice when opening inventory in Elven Ruins.** Both affected pairs were repeated on the original builds. After a fix, both renderers passed the [1080p inventory retest](#inventory-retest) and a separate 4K replay. The [running test](#running-while-turning) also used the updated builds. The [verification notes](#verification-and-exclusions) describe the excluded attempts.

## Original build comparison

**DXVK Native led the primary comparison.** With the party in place and the camera fixed or turning, the game averaged 202.3 FPS on direct Vulkan and 209.0 on DXVK across 1280 × 800 and 1920 × 1080. That puts direct Vulkan 3.2% behind, with 4.2% lower 1% lows. Fixed views were 6.4% slower. Camera turns were effectively tied at +0.1%. With the inventory open, direct Vulkan trailed in all 16 pairs by an average of 21.3%.

Across four rounds, the difference for the fixed and turning views ranged from −4.3% to −2.5%, and the inventory difference from −22.2% to −19.5%. Giving all three views equal weight puts direct Vulkan 9.7% behind. The inventory accounts for one third of that score. A play session with less menu time would weight these scenes differently.

The frame rates in this first table show **direct Vulkan / DXVK Native 3.1.1**. They use geometric means, giving each run and view equal weight. Percentages show how direct Vulkan changed relative to DXVK. Higher is better. The Linux campaign executable ran uncapped with offscreen presentation. In this table, game FPS combines a stationary view of the animated party with sustained camera rotation in place. The inventory is a separate workload. The primary result excludes the later 4K test, inventory retest and running test.

| Resolution | Game FPS | Change | 1% low Δ | Inventory FPS | Change | 1% low Δ | All views Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1280 × 800 | 206.9 / 208.0 | −0.5% | +0.5% | 151.9 / 191.0 | −20.5% | −14.4% | −7.7% |
| 1920 × 1080 | 197.8 / 210.0 | −5.8% | −8.7% | 150.2 / 192.9 | −22.1% | −18.9% | −11.6% |
| 3840 × 2160 | 159.8 / 163.1 | −2.0% | −7.6% | 129.2 / 138.7 | −6.9% | −30.1% | −3.7% |

Each renderer ran four times per resolution and area. The three detailed tables below give the median of four frame rates and the median of four 1% lows for each view, all in FPS. The FPS change column uses the geometric mean of the four paired FPS ratios. It can differ from dividing the displayed medians. A win counts a pair in which direct Vulkan rendered more frames per second. Small differences varied with launch order. In the primary tests, direct Vulkan led by 3.0% while turning when it ran first and trailed by 2.8% when it ran second. The inventory deficit held in both orders at 20.9% and 21.7%.

### 1280 × 800

| Area | View | Direct FPS | DXVK FPS | Direct 1% low | DXVK 1% low | FPS change | Direct wins |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Forest Clearing | Fixed view | 172.1 | 160.3 | 67.7 | 62.3 | +5.3% | 3/4 |
| Forest Clearing | Turning | 193.8 | 183.7 | 74.8 | 72.4 | +5.5% | 4/4 |
| Forest Clearing | Inventory | 158.8 | 186.4 | 64.5 | 71.9 | −17.7% | 0/4 |
| Elven Ruins | Fixed view | 188.1 | 210.6 | 71.9 | 76.5 | −11.5% | 0/4 |
| Elven Ruins | Turning | 298.2 | 301.6 | 97.3 | 102.0 | −0.4% | 1/4 |
| Elven Ruins | Inventory | 147.9 | 194.1 | 60.7 | 71.0 | −23.2% | 0/4 |

### 1920 × 1080

| Area | View | Direct FPS | DXVK FPS | Direct 1% low | DXVK 1% low | FPS change | Direct wins |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Forest Clearing | Fixed view | 159.3 | 165.8 | 64.9 | 69.2 | −3.2% | 0/4 |
| Forest Clearing | Turning | 181.5 | 185.6 | 68.7 | 75.8 | −1.9% | 2/4 |
| Forest Clearing | Inventory | 151.1 | 190.9 | 60.3 | 70.9 | −21.3% | 0/4 |
| Elven Ruins | Fixed view | 183.5 | 214.9 | 70.5 | 80.1 | −14.7% | 0/4 |
| Elven Ruins | Turning | 291.5 | 300.0 | 92.8 | 98.9 | −2.8% | 0/4 |
| Elven Ruins | Inventory | 149.3 | 193.4 | 63.8 | 77.0 | −23.0% | 0/4 |

### Supplementary 3840 × 2160

| Area | View | Direct FPS | DXVK FPS | Direct 1% low | DXVK 1% low | FPS change | Direct wins |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Forest Clearing | Fixed view | 134.8 | 136.0 | 59.7 | 59.6 | −2.3% | 1/4 |
| Forest Clearing | Turning | 145.6 | 149.4 | 62.8 | 66.3 | −2.5% | 0/4 |
| Forest Clearing | Inventory | 120.2 | 126.2 | 54.2 | 88.3 | −4.6% | 0/4 |
| Elven Ruins | Fixed view | 167.4 | 174.6 | 66.3 | 83.9 | −4.4% | 0/4 |
| Elven Ruins | Turning | 203.3 | 200.1 | 87.3 | 82.9 | +1.1% | 3/4 |
| Elven Ruins | Inventory | 138.6 | 152.6 | 55.2 | 69.7 | −9.1% | 0/4 |

At 4K the gameplay gap narrowed to 2.0%. The inventory still ran slower on direct Vulkan in all eight pairs. The 6.9% difference in average inventory FPS hides a larger difference in frame times. Direct Vulkan’s inventory 1% lows were 30.1% lower. In Forest Clearing the median frame took 7.60 ms on direct Vulkan and 7.87 ms on DXVK, yet the 99th percentile reached 16.59 ms versus 8.77 ms. These are medians of four per-run statistics. At 4K the game draws the same fixed-size inventory window over more scene pixels. The workload changes with the resolution.

## Inventory retest

Holding the inventory key reproduced a crash on the first opening under a debugger with Mesa software Vulkan. The character preview called `GUIPaperdoll::UpdateCharGenScreenshot`. The shared graphics driver then tried to read a depth surface in `CreateTextureRenderTarget` without checking whether the current render pass had one. The T4 logged the same transition and signal, but no backtrace. A shared cause is plausible and remains unconfirmed.

The [fix](https://github.com/Raikaru/Modern-DAO/commit/f09d71caaa285ba3edbc41af952334608a4ac9cf) lets the preview acquire a private depth surface when none is bound. It also protects the direct device’s depth reference during a binding change. A headless regression test covers both the shared and unbound cases and verifies that preview creation leaves the current binding alone.

The updated builds completed eight new 1080p launches and 70,454 timed intervals on the same T4. Each launch included one inventory visit in the ordinary test and five extra visits after timing. The runner verified all **48 openings and 48 closings**, 24 of each per renderer. A separate replay of the failed 4K pair completed on both updated builds. That replay checked stability and contributed no scores. The updated direct device also passed the headless preview test on the T4. This limited retest cannot rule out another intermittent crash.

In the 1080p retest, direct Vulkan averaged 182.5 FPS in the fixed and turning views versus 197.6 FPS on DXVK (−7.7%). The inventory averaged 138.6 versus 180.2 FPS (−23.1%).

| Area | View | Direct FPS | DXVK FPS | Direct 1% low | DXVK 1% low | Retest gap | Original gap |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Forest Clearing | Fixed view | 150.8 | 158.6 | 62.1 | 69.3 | −4.9% | −3.2% |
| Forest Clearing | Turning | 159.3 | 178.2 | 61.8 | 73.1 | −10.4% | −1.9% |
| Forest Clearing | Inventory | 134.3 | 177.5 | 55.4 | 68.6 | −24.4% | −21.3% |
| Elven Ruins | Fixed view | 171.1 | 189.6 | 63.7 | 69.3 | −9.7% | −14.7% |
| Elven Ruins | Turning | 270.2 | 285.4 | 85.1 | 94.3 | −5.4% | −2.8% |
| Elven Ruins | Inventory | 143.2 | 183.0 | 59.2 | 72.3 | −21.8% | −23.0% |

The retest columns show median FPS and median 1% lows from **two** fresh pairs per area. The last two columns compare renderers within each experiment. The experiments ran at different times on the same VM. Comparing the two gaps cannot isolate the performance cost or benefit of the fix.

## Running while turning

Across eight pairs at 1080p with movement input held, direct Vulkan averaged **213.6 FPS** and DXVK averaged **213.9 FPS**. The paired change was −0.1% in average FPS and −1.9% in 1% lows. Direct Vulkan led in 3 of the eight pairs. Individual differences ranged from −4.2% to +2.6%.

| Area | Direct FPS | DXVK FPS | Direct 1% low | DXVK 1% low | FPS change | Direct wins |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Forest Clearing | 168.0 | 169.4 | 62.1 | 67.0 | −1.2% | 1/4 |
| Elven Ruins | 270.5 | 267.2 | 89.4 | 86.6 | +1.0% | 2/4 |

The table shows per-area medians of four runs. Direct Vulkan’s 1% lows were 7.8% lower than DXVK’s in the forest and 4.3% higher in the ruins. The difference in average FPS across the two areas ranged from −2.2% to +2.1% by round, larger than the overall difference between renderers.

This separate experiment used the updated builds and the [published benchmark layer](../../native/benchmarks/campaign/offscreen.cpp). The runner held W and A together to move forward while turning left. It measured 16 seconds after seven seconds of warm-up, with one timed window per launch and four pairs per area. Captures showed the starting position, the running character before and after timing, and the party after releasing the keys. In the forest the player ran in a small circle. In the tighter ruins, the player sometimes reached a wall. The same inputs can produce different positions and camera angles. The rates cover movement controls and animation in two loaded areas. Longer trips would also test asset streaming.

## Workload and measurement

* **Game.** The original comparison used two 64-bit Linux release builds of [the same engine revision](https://github.com/Raikaru/Modern-DAO/commit/7e24fdf0b76a7455f414433d000ca0d1309327f1). Both use Clang 19, SDL2, Linux PhysX and a converted vegetation cache. A binary comparison found 744 of 746 object files in the game target identical. The two differences were `linuxmain.cpp` and `D3DGraphicsDriverManager.cpp`. The renderer libraries are separate. Direct Vulkan uses the project's [campaign device](../../native/engine/vulkan) with libvkd3d-shader. The comparison uses Linux DXVK Native. Neither path runs a Windows executable or Wine.
* **Machine.** One Ubuntu 24.04.5 LTS Colab VM with two Intel Xeon vCPUs reporting 2.00 GHz, one Tesla T4 with 15 GiB of memory and NVIDIA driver 580.82.07. GPU clocks varied under the driver's control. The host had no physical display.
* **Conditions.** Each launch resumed a fresh copy of the same Forest Clearing or Elven Ruins save. The party was out of combat. The game used graphics detail 3, texture pack 1 and framebuffer effects. Multisample antialiasing, trilinear filtering, tutorials, VSync, sound and online services were off. The runner checked the saved settings after exit. The original trials and inventory retest showed the animated party and HUD, opened inventory, then closed it and held A to turn in place.
* **Scheduling.** Pairs used consecutive launches in the same area at the same resolution. Each renderer went first in half of the pairs for each condition. The primary test rotated four conditions through four time slots. Each 16-second window followed a warm-up of at least five seconds, seven while turning. Captures before and after each window verified the game state. No readbacks occurred during measurement. Each launch had its own profile. The driver cache was shared.
* **Presentation.** Desktop presentation on the T4 with Xvfb failed during setup. Xvfb still handles input and the game window. A shared, opt-in [Vulkan layer](../../native/benchmarks/campaign/offscreen.cpp) replaces the display swapchain. Direct Vulkan requested FIFO and DXVK requested immediate presentation. Both received three device-local BGRA8 images, with the actual game drawing and final image work preserved. The layer signals acquisition, waits on the presentation semaphores, writes a bottom-of-pipe timestamp and fences image reuse. This measures uncapped throughput, including CPU gaps and instrumentation overhead. It excludes desktop composition, scanout and normal refresh pacing.
* **Statistics.** The host and GPU clocks used the same sequence of presents. FPS is the number of completed intervals divided by elapsed GPU timestamp time. A completion interval includes idle time. The 1% low is the reciprocal of the mean of the slowest 1% of intervals, rounding the sample count up. The CSV also contains 0.1% lows, nearest-rank p99 times and the longest interval. A 0.1% low is sensitive to a handful of frames.
* **Content checks.** To limit private transfer, the VM received the actual data needed for these saves. A private manifest selected 471,479,084 bytes from 1,147 installation files, retaining archive indices and the recorded byte ranges in sparse copies. The tree cache and saves were separate. Short independent audit runs logged installation reads through the engine's `read` calls and checked their offsets against populated ranges. All 16 short checks across both renderers, including the four counter runs, found zero reads outside these ranges. Each forest check recorded 4,600 reads from 123 files. Ruins checks recorded 5,042–5,046 reads from 81 files. The check covers these observed reads for these saves only. Read tracing, draw tracing and API counters were off for all performance measurements.
* **Runner.** The [public runner](../../native/benchmarks/campaign/run.py) accepts a full local installation. The original runs used a private controller with the same schedule, inputs and timing rules. Both follow-up experiments ran the public scripts. The original comparisons and the inventory retest used the same build of the offscreen layer. The running comparison used the public CMake build, which adds optional call counters and checks for unavailable submit entry points.

## Verification and exclusions

The four experiments contributed 72 accepted launches, 184 timing windows and 549,325 completed intervals. Each experiment has its own scores. These counts exclude diagnostics, failed attempts, superseded pairs and the unscored 4K replay.

* The primary schedule produced 32 accepted launches, 96 measured windows and 304,498 completed intervals. On the first attempt at pair `r4p3`, DXVK completed its run. Direct Vulkan exited with SIGSEGV after the fixed view and before the inventory capture at 1920 × 1080 in Elven Ruins. Both original attempts were set aside. The full pair was rerun in the same order with the same binaries, settings, save and fresh profiles. No partial scores were used.
* The separate 4K schedule produced 16 accepted launches, 48 measured windows and 118,110 intervals. The first attempt at `k3p2a` ended in the same transition with the same signal in Elven Ruins, before the second renderer started. The failed attempt was retained privately. A fresh pair in the same order completed on the original builds. Host and GPU throughput differed by at most 0.096% in this comparison.
* The two timing streams in each run contained contiguous frame numbers and monotonic timestamps. An independent pass over the frame logs recalculated every published frame statistic. Host and GPU throughput differed by at most 0.025% in the primary comparison. All accepted trials reported the T4, a 64-bit counter with a one-nanosecond period, and the specified resolution and image format.
* We reviewed thumbnails of 392 private captures from the 48 original scored launches and eight inventory retests. Each set covered the main menu and both ends of all three windows. For the paired fixed and inventory views, we also compared 112 pairs of full-resolution JPEGs. The largest mean absolute difference over all RGB channels on a 0–255 scale was 2.46 for fixed views and 1.11 for inventory. These checks can catch mismatched screens. They cannot establish pixel parity because poses, effects, compression and timing vary.
* The movement experiment used an additional 467,584-byte archive region that overlapped the earlier selection. This raised coverage to 471,914,292 distinct bytes. Four dedicated runs checked file access with movement inputs, two per renderer. Each forest run recorded 4,580 reads from 127 game files. Each ruins run recorded 5,009 reads from 81 files. None of these reads fell outside the populated ranges. The 16 timed launches produced 56,263 intervals. We reviewed 80 captures. Host and GPU throughput differed by at most 0.013% in this test.
* Both updated Linux builds passed the local inventory sequence with 12 long-key transitions each. Separate software rendering checks, including an experimental override of DXVK descriptor settings that also crashed, contributed no timings. All scored DXVK launches used the default descriptor buffer model on the T4.

## Device and process observations

For the original builds, the device figures average the per-window means of NVML samples at about 2 Hz. Power is for the board. CPU cores are game-process CPU seconds divided by elapsed seconds. The last three columns count completed intervals and misses of the 60 and 30 Hz time budgets across all scored views. The tests ran uncapped.

| Resolution | Renderer | CPU cores | GPU active | GPU MHz | Board W | Intervals | >16.67 ms | >33.33 ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1280 × 800 | Direct Vulkan | 1.69 | 35.0% | 574 | 38.1 | 73,852 | 113 | 0 |
| 1280 × 800 | DXVK Native | 1.65 | 34.9% | 765 | 39.6 | 79,283 | 97 | 0 |
| 1920 × 1080 | Direct Vulkan | 1.65 | 35.0% | 1013 | 47.2 | 71,389 | 114 | 0 |
| 1920 × 1080 | DXVK Native | 1.67 | 36.5% | 1289 | 55.2 | 79,974 | 59 | 0 |
| 3840 × 2160 | Direct Vulkan | 1.57 | 86.1% | 1019 | 66.4 | 58,035 | 210 | 4 |
| 3840 × 2160 | DXVK Native | 1.47 | 94.8% | 956 | 66.6 | 60,075 | 85 | 2 |

In the primary fixed and turning views, 98 of 106,537 intervals on direct Vulkan and 103 of 110,083 on DXVK exceeded 16.67 ms, about 0.09% for each renderer. With the inventory open the rates diverged. Direct Vulkan exceeded that budget on 129 of 38,704 intervals (0.33%) and DXVK on 53 of 49,174 (0.11%). Neither renderer exceeded 33.33 ms in those primary windows. These counts measure long completion intervals. They cannot predict how many frames a synchronized display would miss.

The T4 was active about 35% of the time in the primary tests. The game used about 1.7 of two CPU cores. CPU work or scheduling could limit throughput here. At 4K the GPU was active 86% of the time for direct Vulkan and 95% for DXVK. The board averaged roughly 66 W on both. GPU clocks varied between runs. This machine cannot isolate the cost of each driver call or predict the gap on a desktop GPU.

## What to profile next

**Start with CPU time spent preparing inventory draws and the GPU time spent on the inventory passes.** At 1080p, the median of the mean frame times across runs was 6.62 ms on direct Vulkan and 5.24 ms on DXVK in the forest inventory. In the ruins those figures were 6.70 and 5.17 ms. The gap was about 1.4–1.5 ms per frame.

Four separate, unscored launches counted application Vulkan calls at 1920 × 1080. Each window lasted 2.5 seconds. The entries show calls per present as **direct Vulkan / DXVK Native**. The layer excludes its own signals, readbacks and queries. Recording can overlap frame boundaries. Interpret the values as window averages.

| Area | View | Draws | Pipeline binds | Set updates | Descriptor buffer offsets | Submits |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Forest Clearing | Fixed view | 709.0 / 710.0 | 190.0 / 141.3 | 709.0 / 0.0 | 0.0 / 816.3 | 1.0 / 12.0 |
| Forest Clearing | Turning | 491.6 / 491.8 | 151.3 / 123.8 | 491.6 / 0.0 | 0.0 / 580.5 | 1.0 / 11.0 |
| Forest Clearing | Inventory | 882.0 / 883.0 | 238.0 / 184.1 | 882.0 / 0.0 | 0.0 / 1025.1 | 1.0 / 12.9 |
| Elven Ruins | Fixed view | 621.0 / 622.0 | 111.0 / 191.0 | 621.0 / 0.0 | 0.0 / 771.0 | 1.0 / 12.0 |
| Elven Ruins | Turning | 270.0 / 280.4 | 86.9 / 96.7 | 270.0 / 0.0 | 0.0 / 343.0 | 1.0 / 8.2 |
| Elven Ruins | Inventory | 798.0 / 799.0 | 161.0 / 237.0 | 798.0 / 0.0 | 0.0 / 991.0 | 1.0 / 15.0 |

The two paths made nearly the same number of draws with the camera fixed or the inventory open. The direct [draw routine](../../native/engine/vulkan/render.cpp) [allocates a descriptor set](../../native/engine/vulkan/pipeline.cpp), updates it and binds it once per draw. Inventory frames averaged 882 allocations and 3,876 descriptor writes in the forest, 798 allocations and 3,704 writes in the ruins. DXVK selected its descriptor buffer model on this driver. Offsets into those buffers, descriptor writes and set updates are different operations. The counts do not tell us how expensive they were.

Neither path called `vkQueueWaitIdle` or `vkDeviceWaitIdle` during the sampled windows. Direct Vulkan used one queue submission and one fence wait per present. The duration of the wait is unknown. The steady inventory windows had no graphics pipeline creation calls. These measurements cannot rule out shader or pipeline creation during loading or the inventory transition.

During the counter runs, the direct renderer also logged one frame in 60. The following medians use only those samples from the same diagnostic windows. An alpha overlay is a draw with blending enabled and depth testing disabled. Skinned draws use a blend-index declaration. The upload column is the renderer's byte count converted to MiB, which differs from measured bus traffic.

| Area | View | Samples | Draws | Alpha overlays | Skinned draws | Triangles | Upload MiB | Passes |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Forest Clearing | Fixed view | 8 | 709 | 111 | 44 | 369,225 | 5.12 | 17 |
| Forest Clearing | Inventory | 6 | 882 | 261 | 55 | 392,403 | 6.32 | 22 |
| Elven Ruins | Fixed view | 8 | 621 | 123 | 42 | 256,257 | 3.81 | 19 |
| Elven Ruins | Inventory | 6 | 798 | 276 | 53 | 279,605 | 5.28 | 24 |

Opening the inventory added five render passes in both scenes and roughly 150 alpha overlays. First measure the time spent allocating and updating descriptors, issuing UI draws, waiting for the frame fence and rendering the extra passes. Then compare descriptor reuse and batching of consecutive compatible UI draws on the same saves. Preserve draw order, clipping and blending. The counters identify candidate costs, while the timing comparison alone cannot establish a cause.

## Scope

These rates apply to two out-of-combat campaign saves on one shared VM. They do not characterize combat, heavy spell effects, crowds, loading, dialogue, cinematics, audio or long play sessions. A fixed camera and a player turning in place exercise different parts of the engine. The game turns the camera according to elapsed time, so the exact angles vary by run. Four pairs show the spread on this machine. They give limited evidence for differences of a few percent on another machine.

The repository includes a [local runner](../../native/benchmarks/campaign) and aggregate CSV rows. The published benchmark files exclude private game data, binaries, screenshots, frame logs, credentials and saves.
