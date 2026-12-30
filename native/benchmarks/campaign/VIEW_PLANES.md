# Camera plane tests in the Linux campaign

The game tests the box around each model against all six clip planes.
The packed x86-64 path checks left, bottom and near together, then right,
top and far. It uses the existing matrix product on the transposed storage
of the camera and object matrices. The distance and support products retain
their original order and the rejection tolerance remains `-1e-5`.

To compare the two implementations in one release, put
`DAO_VIEW_PLANES=0` in the game process environment for the GLM path.
Use `1` or omit the variable for the packed path. Hold
[`DAO_SUBMISSION_ORDER`](SUBMISSION_ORDER.md) fixed to compare just
the plane test. Both paths use the same active slots, unbounded object
handling, camera masks and ordered callbacks. Neither uses occlusion
queries or an extra distance cutoff.

When both options are explicitly set, the first query logs one line
with the selected values. For example, `bench: submission_order=0 view_planes=1`
means the original sort and camera flag clear with packed plane tests.
With either variable absent the game omits this line. The
`engine_visibility_options` test covers all nine combinations of
absent, disabled and enabled options and compares their command streams.

## Live validation

A private Linux CPU diagnostic built both complete visible lists at each
camera query. It required identical object pointers at every position
before invoking the depth and color callbacks once. Every comparison
passed. The table covers active windows in the direct Vulkan campaign
with Box3D at 1024 × 768. The benchmark suppressed GPU draws during each
window and drew the HUD before and after it. The windows passed the
activity checks without protecting the player. Market retained 92 living
actors and recorded 148.5 units of movement. The City Gates and Palace
windows included three and eight health changes respectively.

| Scene | Updates | Camera queries | Bounded objects tested | Visible entries | Mean CPU per update, original / packed (µs) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Market, 35 s | 1,131 | 3,399 | 2,153,699 | 611,755 | 121.25 / 61.13 |
| City Gates, 5 s | 316 | 954 | 440,657 | 137,236 | 56.28 / 37.14 |
| Palace, 5 s | 112 | 339 | 172,088 | 71,138 | 100.26 / 71.65 |

The timers measured game-thread CPU for each traversal including list
construction. The mean sums query times within each window and divides
by the number of complete gameplay updates. These averages include
outliers. The benchmark alternated the order of the two implementations
in an ABBA sequence to share cache effects. Groups of 12 consecutive
queries cover three such cycles, usually spanning four gameplay updates.

| Scene | Complete groups | Groups faster packed | Median CPU per query, original / packed (µs) | Median paired change |
| --- | ---: | ---: | ---: | ---: |
| Market | 283 | 265 | 27.88 / 18.02 | −35.9% |
| City Gates | 79 | 73 | 18.34 / 11.33 | −38.3% |
| Palace | 28 | 26 | 27.44 / 22.57 | −31.8% |

Other compilation ran concurrently and all three windows had CPU quota
throttling. These timings measure local CPU costs only. They cannot
establish rendered FPS, presentation tails, or Vita performance.

## Repeatable checks

`engine_visibility_planes` compares 153,738 boxes against the original
GLM calculation. It includes all six boundaries, zero extents,
unbounded objects, arbitrary transforms, signed zero and non-finite
inputs. SSE2, AVX and AVX2 builds matched the reference. The separate
`engine_visibility` check produced byte-identical 12-frame command
summaries under both settings.
