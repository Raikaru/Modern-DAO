# Linux campaign object reads and archive sweeps

Two repeated jobs in Denerim use less work per visit.

* The client asks for a game object through a proxy in the world database.
  Previously it retained the proxy, read its object and immediately released
  the proxy. The fast path reuses the existing non-owning ID index and
  reads the **current** object pointer. It accepts only exact game proxies
  whose reference count can safely increase and return to its original
  value. Missing IDs, collisions, detached objects, exceptional counts and
  custom proxy subclasses still use the normal lookup and reference path.
  The database map remains authoritative for save traversal.
* The manager sweeps registered resource sources each update. An open
  ERF or RIM archive has no work in this sweep. The manager lock already
  serializes closing the archive, so these visits can return before
  acquiring its individual lock. Closed archives keep the source lock and
  the original cleanup logic. Directory watchers still run as before.

Both paths are enabled by default. Set `DAO_OBJECT_LOOKUP=0` or
`DAO_ARCHIVE_SWEEP=0` in the game process to select the corresponding
previous path. To test against the behavior in `7c6593f`, disable both
and leave `DAO_MATERIAL_PLAN=1`. Supplying both new settings logs the
three resolved values once at launch, for example
`bench: object_lookup=1 archive_sweep=0 material_plan=1`. The default
launch remains silent about these options.

## Correctness

The four `campaign_lookups_*` CTests run the actual Linux campaign
classes without game data or a GPU. They cover held references, proxy
detachment, replacement, ID reuse, collisions, custom reference behavior,
database clearing, open archives and cleanup of a closed archive. A
separate launch check exercised all 27 combinations of omitted, 0 and 1
for the three switches.

A private diagnostic compared each direct game-object pointer to the
original retained lookup on that same request in the running campaign.
All 6,945,336 returned pointers matched. The archive counter recorded
499,446 visits to archives that had yet to close. It excluded directory
watchers. These live windows had no closed archives, so the cleanup
case is covered by the integrated tests.

| Scene | Active updates | Successful object reads compared | Open archive visits |
| --- | ---: | ---: | ---: |
| Market, 32 s | 1,106 | 2,101,056 | 247,726 |
| City Gates, 24 s | 932 | 1,739,552 | 91,336 |
| Palace, 24 s | 1,432 | 3,104,728 | 160,384 |

The client still visits the same object list. The existing AI deadlines,
ordering, timers and scripts are unchanged. The number of updates that
fit a wall-clock deadline can vary with host speed. These checks cover
individual reads and resource management, and cannot establish identical
whole-session outcomes.

## CPU results

A separate diagnostic ran the Linux x86-64 campaign at 1024×768 on a
shared VM. Clang 19 used `-O2 -ffp-contract=off`. The harness suppressed
GPU draws between the HUD checks. It kept the game, animation, physics
and render preparation active. Market used 60 seconds of movement.
Both 24-second combat tests used a party health floor. Every run passed
the activity checks and recorded zero CPU quota throttles.

One process per scene alternated the old and new paths every 16 updates
in an A B B A pattern, reversed at City Gates. A kept both optimizations
off and B enabled both. The material plan stayed enabled throughout. Each
complete cycle supplied 32 updates per setting. The diagnostic recorded
thread CPU time for the resource sweep, the `game` stage and the update
from input through end-of-frame cleanup. It summed the first two times
per update. The table shows pooled means in ms over the complete cycles.
Percentage changes are medians of the ratios between each cycle's B and A
means. A negative change indicates less CPU time.

| Scene | Cycles | Sweep A → B | Sweep change | Game + sweep A → B | Game + sweep change | Whole update change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Market | 172 | 0.077 → 0.054 | −28.3% | 1.385 → 1.252 | −5.1% | −1.4% |
| Gates stress | 72 | 0.041 → 0.032 | −28.0% | 1.537 → 1.553 | −3.2% | −0.3% |
| Palace stress | 33 | 0.069 → 0.050 | −24.8% | 2.666 → 2.630 | −4.5% | −0.8% |

The resource sweep was faster in 157/172, 61/72 and 33/33 cycles,
respectively. The game stage and overall update were noisier. At City
Gates, the pooled game plus sweep mean rose. Dropping the first two
updates from every 16-update interval changed the median paired result
there to +1.1%. The trimmed Market and Palace changes remained negative
at −4.5% and −3.5%. Consecutive blocks share the same evolving world.
This diagnostic establishes lower sweep costs under these workloads.
Frame rate, tail latency and the individual object lookup contribution
still need independent checks in the full renderer.
