# Preparing camera flags and material order on Linux

Two changes shorten frame preparation in the native Linux campaign.
Both are enabled by default. To compare the original paths in the same
binary, set `DAO_SUBMISSION_ORDER=0` in the game process before launch.
Set it to `1` or omit it to enable both. The engine reads the setting
once. Keep graphics settings and the separate
[queue binding option](QUEUE_BINDINGS.md) fixed across launches.

## Material ordering

For groups of at least 64 nodes, the submission operation collects one
technique and material identity per node on the game thread. Sorting
these entries avoids repeated virtual calls and dependent reads. The
comparison still orders the full pointers by technique, then material,
then renderable node. Equal keys represent the same node. Each operation
retains its temporary buffer, but rebuilds all entries for each pass so
changes to materials and overrides take effect immediately.

Smaller groups keep the in-place comparison. Their extra key storage
cost can outweigh the saved calls. Transparent distance ordering, draw
counts and pass selection are unchanged.

## Camera visibility

The concrete scene object list clears bit `0x20` before each camera
query. The old path invokes the virtual flag setter and may call
`GraphicsStructures::Object::OnFlagsChanged`. That handler observes masks
`1`, `2` and `0x4000` only. The direct clear leaves all these masks
untouched. Recheck this assumption if adding new flag observers or
overriding the setter for a derived scene object.

## Correctness and timing

A private Linux campaign diagnostic sorted two copies of every live
group with at least two nodes and checked pointer equality at **every**
position. It alternated which implementation ran first in an ABBA
sequence. A separate loop checked every object's reported and stored
flags and required the camera bit to be clear. The table includes the
small groups checked in this diagnostic.

| Active window | Updates | Sort calls | Ordered pointers | Camera passes | Objects checked |
| --- | ---: | ---: | ---: | ---: | ---: |
| Denerim Market, 35 s | 3,667 | 22,004 | 1,476,737 | 3,668 | 5,844,671 |
| City Gates, 5 s | 409 | 2,046 | 87,794 | 410 | 396,528 |
| Palace, 5 s | 580 | 2,905 | 200,930 | 581 | 686,706 |

All comparisons passed. Market had 92 living actors and 156.7 units of
movement. The combat windows had two and seven health changes respectively.
No time window recorded CPU quota throttling. The diagnostic used the CPU
mode of the Vulkan benchmark with rendering enabled for HUD validation
before and after each window.

| Area | Large sorts, original / cached (µs per update) | Camera clear, original / direct (µs per pass) | Blocks won by direct clear |
| --- | ---: | ---: | ---: |
| Market | 77.54 / 27.02 | 73.98 / 40.04 | 567 / 611 |
| City Gates | 52.41 / 51.17 | 62.37 / 28.95 | 61 / 67 |
| Palace | 44.90 / 14.89 | 43.76 / 18.61 | 88 / 96 |

The first column sums thread CPU time for sorts of at least 64 nodes and
divides by complete updates. Array copying for the comparison and equality
checks occurred outside the timers. Cache warmth and a few outliers can
affect these means, especially in the short City Gates sample. The camera
test grouped six consecutive passes, running the original, direct and
conditional clear in order, then in reverse. Values are medians of each
method's two-pass average per complete block. These local costs do not
measure full frame rates or predict presentation tails.

The `engine_material_bindings` CTest compares both orderings on groups
up to 513 entries, including null material handles, repeated node identities,
threshold boundaries and changes between passes. The portable version is
`dao_cpu_material_bindings`. Both host and ARM Linux tests passed, and the
same portable test cross-linked for ARMv7 with VitaSDK.
