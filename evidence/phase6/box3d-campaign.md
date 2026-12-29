# Linux campaign with Box3D

The x86-64 Linux game loaded saved areas, moved characters and exchanged
stationary quicksaves with the PhysX reference. **Five of six scripted
play checks passed.** A travel prompt dimmed the party portraits in the
sixth. Both providers reached that prompt during a separate replay and
returned to normal play. Two static ray distances remain outside tolerance.

These checks cover the [Box3D campaign provider](../../native/physics/REPLACEMENT.md).
The desktop tests used Clang 19, single-precision Box3D
[`804557eb`](https://github.com/erincatto/box3d/commit/804557eb957ae77454c33f09b34a23bd4ffb0708)
and, for comparisons, Linux PhysX 2.8.3.3. The play checks used Mesa
software Vulkan. The checks measure correctness in selected scenes.
The [separate T4 tests](denerim-t4-trace.md) measure uncapped campaign
throughput on earlier builds. Full campaign compatibility remains open.
[Vita testing](../../native/vita/PROGRESS.md) covers separate applications
using the shared collision library.

## Playing and saving

Six launches used the same staged [Linux game](../../native/ENGINE.md#build-and-launch)
and direct Vulkan library at 1280 × 800. Each resumed a copied profile. A test layer read
back frames while the [input driver](../../native/benchmarks/campaign/trial.py)
operated the game. Scenario overrides and controller recording were off.

| Check | Result |
| --- | --- |
| Idle, inventory and camera turn | Passed in Forest Clearing and two Denerim gate encounters |
| Forward movement while turning | Passed in Elven Ruins and the Denerim market |
| Movement during the market siege | The party display passed the image check before and during movement. The final image failed it after the keys were released. |

All six processes exited normally. Each reported Box3D, with no detected
PhysX modules or logged failures creating collision actors or loading
static collections. The failed check uses HUD color and image contrast.
The last frame shows the area exit asking “Gather your party and venture
forth?” over the dimmed party display.

**Market siege replay.** In a separate unscored pair, both providers
reached the same prompt on the short forward and left-turn route. Both
lost the normal HUD check by the end of the movement. On each run we
compared the question and choices to the original capture, declined,
opened and closed inventory and walked back. The portrait color count
went from 637 to zero with the prompt open and returned to 637 after
declining. Both processes exited normally. The source save checksum
stayed unchanged. The original six results and HUD criteria stand.
The replay checks recovery from the prompt, with no area transition.

**F5 round trip.** Three separate profiles loaded and wrote one quicksave
each in sequence, Box3D → PhysX → Box3D. Each launch after the first
loaded the preceding output. The original slot remained unchanged.
The process check found zero PhysX modules in both Box3D launches and
four in the reference.

All three input/output pairs passed the
[save comparison](../../native/ENGINE.md#check-a-save-round-trip).
The area, player, selection, two active members, 52 base stat entries,
five quickbar entries and one backpack stack agreed. Maximum position
and orientation component differences were zero. The party was
stationary. The check excludes elapsed time, temporary effects, corpses
and other serialized state.

## Campaign interfaces

Both providers passed the [headless game test](../../native/tests/campaign_binding.cpp).
All 29 [paired controller requests](../../native/tests/controller_binding.py)
matched on input, final flags, ceiling retries and callback categories.
The largest endpoint difference was 0.00000204 game units on a glancing
character contact. Cases included moving crates, a raised platform,
stairs, slopes and a low ceiling.

In the door trigger test, both providers distinguished a padding overlap
from a trap crossing. Each reported one crossing and a stationary stay.
Reversing the creation order of the door and controller gave the same
result.

The rigid body checks allow different solver trajectories. Over 30 steps
the supported box produced two contact reports with Box3D and four with
PhysX. The box with collision response disabled fell through in both.
After a limb impulse and 12 steps, the two-body ragdoll's anchor gap was
0.001269 with Box3D and 0.000465 with PhysX. Both met the 0.04 limit and
returned to animation control. This covers one synthetic D6 joint.

## Recorded movement

Ten Denerim windows supplied **76,973 controller calls** from the market,
gates and palace district. Each [replay](../../native/tests/controller_replay.md)
started both controllers at the recorded center in the matching static
collection. The table compares those two independent replays in game units.

| Live source of inputs | Calls | Flags agreed | Within 0.001 | Within 0.01 |
| --- | ---: | ---: | ---: | ---: |
| Box3D | 45,130 | 45,130 | 44,631 | 45,129 |
| PhysX | 31,843 | 31,843 | 31,358 | 31,841 |
| Total | 76,973 | 76,973 | 75,989 | 76,970 |

Median endpoint error was 0.000000313, the 99th percentile was 0.001729
and the maximum was 0.027845. Errors do not accumulate across calls in
this test.

Live and static flags agreed on 75,630 calls. The 1,343 differences
included all 1,333 calls reporting another controller and ten without
a reported moving hit. Neither replay includes the other characters,
moving obstacles or cached contacts of the running scene.

## Area measurements

The [two sets of control grids](../../native/PHYSICS.md#interpret-the-comparisons)
contain 38,912 downward ray samples. The 13 saved area collections also
appear byte-for-byte in the fresh set of 25. Each grid uses its own
recorded origins. The viewer and campaign query paths replayed the same
rays, counted once here.

| Comparison | Saved grids | Fresh grids |
| --- | ---: | ---: |
| Rays / hits | 13,312 / 7,644 | 25,600 / 16,396 |
| Hit or shape-type disagreements | 0 | 0 |
| Distances outside tolerance | 0 | 2 |
| Largest distance error | 0.000996 | 0.001938 |
| Independent moves | 38,220 | 81,980 |
| Endpoints within 0.01 | 37,806 | 80,902 |
| Endpoints farther than one unit | 25 | 26 |
| Ground flags agreed | 38,204 | 81,964 |

The same two capsule end-sphere hits failed both ray paths at the
unchanged tolerance of `0.001 + 0.000001 × reference distance`. Independent
double-precision intersections of the two serialized end spheres agreed
with Box3D within 0.000002 game units. Both reference discrepancies still
count. All movement grids passed their per-area limits. Every error over one unit
began inside a steep obstruction. No initially clear start lost support
where the reference had ground. See [placement and overlap diagnostics](../../native/physics/CONTROLLERS.md#interpreting-large-movement-differences)
for the remaining risks.

## Build and asset checks

The [standalone dependency audit](../../native/physics/REPLACEMENT.md#choose-and-verify-the-provider)
found no PhysX headers or linked PhysX libraries across 751 game and
collision objects and 3,842 distinct compiler inputs. The standalone
Release build had an empty PhysX kit setting and no reference loader
profile. Its full CTest run passed 71 of 71 checks, including the 13
saved grids. The fresh grids, paired bindings and staged play checks
above were separate runs.

* [CPU-only builds](../../native/PHYSICS.md#build-without-physx) passed
  48 of 48 checks each with Box3D SIMD disabled and with its default
  configuration. A separate build with both providers passed 68 of 68,
  including the reference drop and stream comparisons.
* All 23 [static XML fallbacks](../../native/tests/portable_opf.cpp)
  matched the corresponding binary collections across 13,933 actors,
  19,786 shapes and 915 meshes. Topology and metadata agreed. Maximum
  numeric field difference was `9.31 × 10⁻¹⁰` against a `10⁻⁸` limit.
  This covers the observed PC subset.
* [Cloth attachment replay](../../native/tests/portable_cloth.md) tested
  50 fabrics and 244 attached vertices over 15,000 steps. Maximum support
  drift was 0.00000220 units. Free cloth motion and gameplay with
  animated supports require separate comparisons.
