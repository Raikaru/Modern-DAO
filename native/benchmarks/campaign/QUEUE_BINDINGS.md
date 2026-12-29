# Repeated bindings in the campaign render queue

The game thread previously serialized every vertex shader, pixel shader
and texture selection. The render worker decoded those commands and its
device state cache ignored unchanged bindings.

The Linux command writer now filters repeats within a submission stage
and the depth queue. Each texture slot has its own validity bit. A null
texture must be sent once to unbind it. A draw publishes pending changes
in the original order. A drain or a non-draw publication ends reuse, as
does a switch to the direct driver. Nested stages discard the old state.
This cache is producer-only. The worker's device cache remains authoritative.
No frame, draw, update, or wait was moved to a different thread.

To compare both paths, set `DAO_QUEUE_BINDINGS=0` in the game process
environment before launching the Linux campaign. Omit the variable to
enable reuse. The driver reads this setting once on creation. For launchers that construct a sanitized environment, pass the
setting directly to the game process. The original Windows implementation is unchanged.

## Correctness measurements

In a private diagnostic build the producer marked proposed skips but
still sent every original command. Each marked command had to reach the
correct consumer setter and match the device shader or underlying texture
already selected by the worker. A state change or missing setter failed
the run. This checks effective resource identity even when the game uses
a wrapper object. Counters bracketed complete intervals of 1,024 draws
within each active window.

| Linux campaign route | Timed window | Proposed skips | Share of shader and texture commands | Queue bytes avoided |
| --- | ---: | ---: | ---: | ---: |
| Denerim Market | 24 s | 15,327,356 | 72.76% | 212.0 MiB |
| City Gates | 5 s | 2,684,876 | 69.60% | 37.0 MiB |
| Palace | 5 s | 1,509,855 | 73.89% | 20.8 MiB |

All 19,522,087 marked commands among 26,967,023 shader and texture
selections reached an unchanged setter. Byte counts use the actual x86-64
packet widths of 12 bytes per shader and 16 per texture. These totals
measure avoided traffic. Resident memory and frame time are separate metrics.
The Market route moved 136.2 game units. Both fights reached 16 nearby combatants,
registered health changes and passed the party HUD checks without player
protection. Earlier exploratory 21-second battles with a longer warm-up
lost the player and failed the activity gate. Neither was scored.

The Linux CPU diagnostic suppresses GPU drawing during timed intervals
and restores it for HUD checks. These runs cannot verify every effect or
establish rendered FPS. The normal engine queue test also checks null
unbinds, independent texture slots, nested scopes, publication and drains.

## CPU timing in the campaign

Two Linux Clang 19 release builds used Box3D and the same native Vulkan
library. The candidate had the draw filter enabled. Both were built before
the runtime comparison switch was added. Four fresh launches resumed
the same private save and walked with W and A held in Market, with control,
candidate, candidate and control order. Each used a 12 s warm-up and 60 s
of measured input. All four passed the HUD, movement and activity checks
with 92 live actors. CPU quota throttling was zero. Sampled guest steal
ranged from 3.71% to 4.83%.

| Pooled over two launches | Control | Candidate |
| --- | ---: | ---: |
| Complete game updates | 15,186 | 15,209 |
| Simulation steps | 3,600 | 3,599 |
| Mean commands between consecutive presents | 15,161 | 11,033 |
| Mean vertex buffer binds per measured frame | 1,298 | 1,312 |
| Mean visibility and draw preparation CPU, ms | 2.821 | 2.826 |
| Mean game thread CPU, ms | 7.595 | 7.579 |
| Mean render worker CPU, ms | 4.435 | 4.365 |
| Mean elapsed per update, ms | 7.856 | 7.844 |
| Median elapsed per update, ms | 7.222 | 7.235 |
| p99 elapsed per update, ms | 16.950 | 18.739 |
| Mean elapsed of slowest 1%, ms | 44.807 | 40.662 |
| Mean elapsed of slowest 0.1%, ms | 200.078 | 169.052 |
| Updates at least 100 ms | 19 | 11 |
| Peak sampled resident memory, MiB | 1,517.7 | 1,516.4 |

The producer sent 27.2% fewer commands per presentation interval. The
render worker used 1.6% less mean CPU. The game thread mean was nearly
unchanged. The p99 regression and variable routes preclude a claim of
smoother gameplay. Travel varied between 298 and 343 game units and the
two threads can overlap. Command counts use consecutive numbered presents
matched to the same Vulkan frames. Vertex buffer binds indicate workload
and can vary with the camera and scene. The CPU diagnostic retains these
binds while suppressing GPU draws.

A repeat with the comparison switch in the final binary passed the Market
activity and HUD checks with reuse both off and on. The enabled path
also passed the two combat routes. Host CPU quotas throttled every sample
window in these follow-ups, so their timings are excluded.
