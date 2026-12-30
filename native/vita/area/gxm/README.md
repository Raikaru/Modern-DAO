# Native Vita area renderer

`dao_area_gxm` owns one immediate GXM context. The host build provides the
`vita_gxm_layout` CTest for the portable upload, lighting, projection and
shader data. [Shader sources and notices](shaders/SOURCES.md) are included.

## Memory accounting

`Renderer::metadata()` reports retained CPU array capacity in bytes for
geometry descriptors and visibility bounds, per-instance lighting bindings,
actor records, texture descriptions and cache tables, and the prepared
draw list. A live Vita pose upload worker also reports its stack budget.
Call after rendering a representative view to include draw-list growth.
The `bytes()` sum is additional to `Renderer::usage()` and leaves benchmark
columns unchanged. Both account for storage already reflected in process
memory measurements. Inline object fields, allocator overhead, transient
load-time scratch, driver allocations and simulation workers are outside
this metadata count.

## Drawing

* GXM fetches float3 positions and a pair of IEEE binary16 texture
  coordinates from a 16-byte stream. A second stream supplies normalized
  RGBA bytes. Upload splits the 24-byte DAV vertex without changing the
  precision of any attribute. The CPU keeps eight bytes of original color
  and normal per vertex for billboards and recoloring. It combines vertex
  color, instance tint and ambient plus
  directed light. The normal transform handles nonuniform and mirrored
  models. At upload, static instances share one baked color stream when
  mesh, tint and the three linear columns of their model transforms match
  byte for byte. Translation has no effect on directional light. Unlit
  instances only require the mesh and tint to match. Grouping uses two
  temporary arrays of 32-bit instance IDs at load time. Camera-facing
  billboards receive fresh colors per frame. Animated meshes can reuse
  their previous vertex and color streams.
  `unlit` retains vertex color and tint. Lighting is clamped to the range
  of the 8-bit stream.
* The textured shader multiplies vertex color and the sampled material in
  one pass. The `cutout` variant discards fragments whose combined alpha
  falls below 0.5. Opaque and cutout surfaces test and write depth. A
  translucent tint on a non-cutout mesh or an unmasked billboard selects
  straight-alpha blending with depth writes disabled. The renderer submits
  solid draws before cutouts so terrain and other solid surfaces can hide
  foliage before its fragment shader runs. It preserves the order within
  each pass and never moves a draw across a blended surface. Exact depth
  ties between solid and cutout pixels can favor the cutout. Use
  `-DDAO_GXM_OPAQUE_FIRST=OFF` for the original submission order.
  Face culling defaults to disabled.
* The input clip matrix is column-major with downward Y and depth in
  `[0,w]`. For `mul(mvp_matrix, float4(in_pos, 1))` the uniform contains
  matrix rows. Its Y row is negated and its Z row becomes `2 Z - W`.
  With viewport scales `(width/2, -height/2, 0.5)` and offsets
  `(width/2, height/2, 0.5)`, window depth equals the original `Z/W`.
  HUD coordinates are native pixel edges measured from the top left.
* Power-of-two RGBA8, BC1 and BC3 textures are swizzled at upload.
  Each mip is stored in Morton order, with the low bit advancing Y.
  BC textures retain complete DDS blocks including their selectors.
  Mesh indices are local. An index of 64,000 or greater selects a
  widened 32-bit index buffer. Draws exceeding 63,996 indices are split
  on triangle boundaries.
  The optional [bounded texture cache](../texture_cache/README.md) keeps
  smaller mip chains resident and loads detail on an I/O thread.
* The display normally uses three 960×544 buffers. A 720×408 or 480×272
  world is drawn to a second pair of buffers and sampled linearly by
  a full-screen quad. The HUD supports up to 4,096 rectangles and runs
  at native resolution even before area upload. Requesting readback
  returns the displayed RGB image with opaque alpha, including the HUD.

### Static geometry visibility

Scene preparation first rejects invisible rooms, cells and placements.
For each remaining static mesh with at least 64 triangles, GXM tests
local bounds built at upload over consecutive runs of 256 triangles.
The current clip matrix includes the instance and any billboard rotation.
A run can be dropped only if the entire box lies beyond one side plane
with a margin for floating-point error. Characters always bypass this
test because their bind positions cannot bound a live pose.

Trimming just the prefix and suffix of the original index range preserves
draw order, winding and word alignment without creating any more draws.
The renderer retains interior runs between visible spans. This check
supplements the scene culler and leaves texture requests unchanged.
With `DAO_AREA_PACKS` set, `vita_gxm_visibility_packs` replays the
three routes on the host and independently projects every omitted index
to check that the complete run shares at least one outside plane.

### Optional single-sided scenery

`-DDAO_GXM_CULL_STATIC=ON` uses the desktop scene builder's choice of
single-sided meshes. The pack's `twoSided` flag excludes mixed and
unspecified windings. To recover the retained side, the loader compares
each triangle's cross product with its first corner's normal. It ignores
ambiguous votes within the signed-byte rounding interval. A disagreement
or no reliable vote leaves both faces enabled.

At upload, mirrored, near-singular and translucent instances keep both
faces. Characters, movable props, billboards and cutouts always keep
both faces. The submitter resets culling before shadows and the HUD.
Back faces of open scenery may have been visible in the two-sided
renderer. Compare the same camera views against the desktop geometry
and check the retained winding on a physical Vita before enabling it.
The triangle counter still measures submitted indices. Hardware culling
can only reduce work after vertices have been transformed.

Use [`--material-culling`](../../convert/README.md#confirming-the-original-material-winding)
when building a pack to restrict the candidates to confirmed opaque
material passes. The extra validation happens on the PC. At runtime
there are no new branches or draws. Fewer eligible meshes can increase
the number of cull state changes and the number of back faces rasterized.
Compare submission, wait and total display time at the same resolution.
The flag alone cannot recover pass information from an older pack.

The Linux source audit compared 20,868 scenery placements from seven
campaign layouts with their desktop draw flags. All decisions matched,
including the front winding on 5,039 single-sided placements. A separate
host projection of 50 samples per saved-party route estimated 55,325
back-facing triangles per Palace District view and 54,062 per Market
view after range trimming. Some of these triangles would also be
rejected by clipping. These estimates cannot predict a frame rate.

### Optional exact depth ties

With opaque-first rendering enabled, `-DDAO_GXM_STABLE_DEPTH=ON` preserves
the original winner of an equal-depth test between a solid surface and
a cutout. The renderer draws the later part of the opaque list first
with `LESS_EQUAL`. It then draws the early foliage and any intervening
geometry in reverse order with `LESS`. This reverses both draw and triangle
order while retaining the winding of every triangle. An earlier fragment
must therefore be strictly closer to replace a later one.

An early mesh whose box could touch the far plane first draws with
`EQUAL` against the cleared buffer. This preserves fragments at exactly
clear depth, which the reversed `LESS` test would otherwise discard.
At most eight extra draws and 2,048 triangles can use this pass. The
reverse prefix stops before a larger clear-depth workload or an animated
or wide-index mesh. Blending
and contact shadows retain their normal order and depth tests. Reversed
index copies cost up to two MiB per area before page rounding. Missing
copies restrict the reverse pass, preserving the forward draw order.
This option defaults off for hardware comparison. If vertex reuse is
also enabled, the reference order within a reordered opaque mesh is its
new triangle order.

### Optional vertex reuse

`-DDAO_GXM_REORDER_OPAQUE=ON` groups adjacent static triangles at upload.
The pass walks each vertex fan and keeps all three indices of each
triangle in their original winding. A 16-entry FIFO estimates transform
reuse. Only meshes with at least a 50% estimated reduction receive an
alternate draw order. This heuristic makes no assumption about the
precise size or replacement policy of the hardware cache.

The pass skips characters, billboards, alpha-tested surfaces and wide
indices. If a solid mesh becomes translucent, the renderer uses the
complete original sequence. The alternate stream has its own bounds
and can add up to one MiB to the index allocation before page rounding.
Load-time adjacency scratch uses three 16-bit tables and one byte per
triangle for at most 63,996 indices at once. No sorting happens per frame.

The feature defaults off. Coplanar surfaces can differ at equal depth
when submission order changes. Compare matched device captures and
display intervals before enabling by default. The host visibility tests
check the oriented triangle multiset, duplicate and zero-area faces,
alignment, the reuse threshold and every culled range in both orders.

## Reusing light values from a retired frame

`-DDAO_GXM_REUSE_LIGHTS=ON` keeps an optional CPU table for each of the
two fallback buffers. These buffers supply lighting for additional
placements of the same actor, movable objects and other draws without
an immutable light stream. The renderer waits for the slot's GPU fence
before it can update that buffer.

Every entry describes one contiguous color range. A hit requires the
same output address, mesh, tint and exact three linear columns of the
model matrix. Translation and camera movement do not affect directional
light. Animated poses also need an unchanged nonzero revision. Independent
actions keep revision zero and always recompute their colors.

Repeated placements within the current mesh group can also share an
earlier draw's lighting when they have the same model-space vertices,
pose revision, tint and heading. The backward search is bounded by one
resident roster. It starts after the pose upload worker has finished.

The table uses no additional GPU storage. It records only completed
uploads and is invalidated on allocation changes. A changed color offset
after a vertex upload, a changed basis or an interrupted frame forces
fresh lighting. The option defaults off for matched device comparisons.

A Linux test of `Assets::prepare` used host memory in place of device
allocations and retained the parallel pose worker. It replayed 1,800
views each of two Market and two Palace District packs. The harness
independently rebuilt 263,921,547 vertex and color pairs, including all
animated and movable draws. Every pair matched. It also compared the
previous frame's pinned streams after the next upload and found no
overwrites.

| Expanded area | Vertex lighting work over 1,800 views | Baseline | Reuse enabled |
| --- | --- | ---: | ---: |
| Market | Movable scenery | 3,480,837 | 424,923 |
| Market | Actors | 28,519,671 | 28,519,671 |
| Palace District | Movable scenery | 7,109,490 | 861,951 |
| Palace District | Actors | 63,607,923 | 35,715,044 |

These counts measure calls into the lighting kernels weighted by vertex
count. The number of submitted triangles and packed positions stayed
the same. The table does not measure hardware speed.

## Static vertex reuse

`-DDAO_GXM_MERGE_STATIC=ON` packs byte-identical static vertices once
per mesh, including all normal, color and texture-coordinate bits. It
keeps triangle order, winding, draw ranges and the scalar lighting tail
unchanged. Visibility and optional opaque reordering use the original
indices. Actors, billboards and shared vertex ranges retain the original
layout. The original pack, collision data and skin indices stay intact.

The temporary table uses two bytes per source vertex and a copy of
the mesh descriptors. Building it needs a hash table for one mesh at a
time. Packing and baking then reuse a separate single-mesh scratch
buffer. All of this storage is released before the first frame. Compare
geometry, staging and instance allocations with identical texture and
display settings. The feature defaults off pending hardware comparison.

### Optional first-use vertex packing

With static merging enabled, `-DDAO_GXM_VERTEX_FETCH=ON` packs each
static mesh's vertices and baked light values by first use. The preferred
stream is the opaque index sequence when available, otherwise the
authored sequence. The scalar tail stays in its original lighting path.
All index streams, including the original sequence for fading draws,
refer to the same remapped vertices. First-use packing changes no triangle
order, attributes, winding or per-frame work.

The loader reuses the merge scratch table and keeps one byte per mesh
until upload finishes. It skips full 65,536-vertex output meshes, animated
characters, billboards and shared ranges. No additional GPU storage is
required. The option defaults off. Compare it on the same route and
with the same triangle ordering because the benefit depends on locality.

Host validation used seven converted campaign areas with both authored
and alternate opaque sequences. The checks covered 5,312,096 source
vertices, 23,674,968 index references including fading fallbacks, and
24,350,570 baked colors. Every referenced vertex and color matched the
source bytes. A separate check of opaque reordering compared 39 desktop
Vulkan preview frames from three saved-party walks. All 20,367,360 RGBA
pixels matched. Coplanar ties in other views remain a risk of reordering.

The following estimates sample every eighteenth tick of each 900-tick
walk. The host model uses separate 32-entry FIFO caches with 64-byte
lines for position/UV and lighting, reset at each draw. It approximates
alignment with each packed mesh's vertex offset and counts accesses
after side-plane trimming. These are mean estimated line fills per
view. Actual SGX cache behavior and frame times require physical tests.

| Saved-party route | Merged | Merged + opaque reorder | Both + first-use packing |
| --- | ---: | ---: | ---: |
| Palace District | 199,179 | 125,153 | 101,260 |
| Palace District, expanded population | 223,028 | 149,002 | 125,108 |
| Denerim Market | 114,398 | 112,715 | 112,203 |

With opaque reordering disabled, first-use packing alone left the
rounded mean unchanged on all three routes.

## Actor streams

Each actor mesh has two fixed ranges of 16-byte vertices and 4-byte colors.
The first draw of that mesh reuses its latest copy if the nonzero
`Batch::poseRevision`, animated state, tint and model's linear transform
match. Camera and translation changes still update its clip transform.
The caller advances the revision whenever the pose changes, including
animation resets. A zero revision always requests an update.
The frame selects its vertex and color copies independently. A turn
between simulation ticks can refresh the colors in one copy while both
frames continue reading the same unchanged positions and UVs.

Each frame slot records both selections until the slot fence retires.
The renderer can present the same pose in both slots, then update the free
copy without waiting for both frames. A retried frame preserves any copy
still used by the other slot. Duplicate draws of the same actor mesh,
billboards and recolored scenery use separate per-frame scratch space.

`-DDAO_GXM_PARALLEL_ACTORS=ON` stages the first pose and lighting streams
of each actor mesh on a persistent worker while the render thread prepares
texture bindings and static draws. Only CPU writes into retired streams
run on that worker. The render thread owns all GXM operations and joins
on every path, including failed prepares. Startup falls back to serial
execution if the worker cannot start. This option is independent of the
simulation-side `DAO_AREA_PARALLEL_SKINNING` switch and defaults off.

## Ground contact shadows

`Frame::contacts` accepts up to 16 world-space floor hits and their shared
world-to-clip transform. Set `count` to zero to disable the pass. Supply the
surface point directly, a positive-Z normal, radius in metres and center
opacity in [0,1]. The portable [geometry helper](contacts.h) orients the
disc along the floor and lifts it 1 cm along the normal to limit depth
fighting. A center fan and a fading outer ring give 25 vertices and
36 triangles per contact. This approximates a small local shadow on a
tangent plane. Uneven ground and ledges can clip or expose its edges.

GXM uses one indexed draw with the existing colored shader, straight alpha,
the world's depth test and depth writes disabled. It runs after opaque and
cutout draws, before translucent material, upscaling and the HUD. The draw
uses no texture or additional scene. The index table fits in the existing
quad allocation. Contact vertices follow the HUD range in each fenced
stream, adding 4 KiB of uncached main memory per slot after page rounding.
An empty batch incurs no draw.

Invalid inputs, radii above 1.5 m, normal Z below 0.5 after normalization,
offscreen discs and near-plane intersections are skipped. Large close-ups
fade as their visible bounding box grows from 15% to 35% of the viewport.
The sum of accepted boxes is limited to one viewport, in input order.
The `vita_gxm_contacts` host test covers slope orientation, winding, alpha
falloff, capacity, projection, depth and these visibility limits.

## Timing and storage

The default display queue permits one pending swap. The third native
buffer lets GXM start the next render while one buffer is still on
screen and another is waiting to flip. Set `-DDAO_GXM_TWO_PENDING=ON`
for a second pending swap. This can absorb irregular frame preparation
but increase control latency. It requires three display buffers.
Set both `DAO_GXM_TWO_PENDING` and `DAO_GXM_TRIPLE_BUFFER` to `OFF` for
a two-buffer comparison on the same route. Each successful enqueue rotates
the display buffer and the independent pair of staging slots. A retry
keeps both indices. No extra texture or actor slot is allocated.

For consecutive paced gameplay
frames, a callback arriving on the same pulse as the last flip first waits
one refresh. It requests the next flip and waits for that buffer with
`sceDisplayWaitSetFrameBuf`. An unpaced frame requests the next flip
immediately and waits for that flip as well. The immediate context submits
both the reduced world and its composite in order. A fragment
notification at the end of the native pass guards CPU reuse of each
slot's HUD, colors and animation data. Readback waits for the same
notification. Context completion is used when notifications are
unavailable and when replacing or releasing GPU resources.

* `waitMs` measures time spent in frame-fence waits, scene begin and
  display enqueue calls, including their CPU overhead. `cpuMs` is the
  remaining wall time inside `render`. It includes optional readback
  copies. The asynchronous display callback runs separately.
* `gpuMs` remains −1. GXM notifications write a supplied integer and
  carry no GPU timestamp. CPU time to observe completion includes
  queueing and scheduling delays. The stock build has no dependency
  on development-kit performance modules.
* Triangles and draw calls count submitted primitives and commands,
  including clear, contact shadows, composite and HUD. Instances count world batches.
  Bindings count texture changes.
* `usage()` reports page-rounded geometry and texture blocks, static
  instance colors, active color and depth surfaces, and staging.
  Staging includes both dynamic streams, UI buffers, context storage,
  ring buffers, shader pools, the cached material inputs on the application
  heap, any texture worker's staging, and the
  requested 16 MiB GXM parameter buffer. Its placement is driver-managed.
  The material inputs also appear in process heap readings. Other
  application vectors, driver-private allocations, source packs and screenshots are outside this
  accounting.
* The native display and depth use 8 MiB with 256 KiB CDRAM pages
  (6 MiB with two display buffers).
  The optional 720 or 480 targets add 3.75 or 1.75 MiB respectively.
  While switching between them both can coexist briefly. Display colors
  require CDRAM. Other surfaces, immutable geometry, baked colors and textures
  prefer CDRAM and can fall back to uncached main memory. The CPU-written
  streams use uncached main memory.

## Optional presentation samples

Call `trackPresentation(true)` on the render thread to start a new series.
Each successful display callback publishes a `Presentation` after the
flip wait. Drain `pollPresentation(sample)` on the
render thread while it returns true and match `sample.serial` to the
`gfx::Timing` returned by `render`. An empty result means no matching
callback has completed since the last poll. The latest frames may still
be queued.

* `readyUs` runs from just before the final `sceGxmEndScene` call to entry
  into the GXM display callback. It includes queued work, host scheduling
  and any synchronous readback before display enqueue. Exclude readback
  frames from latency comparisons.
* `presentedUs` uses the same origin and ends immediately after the
  callback's final flip or vertical blank wait. It includes any refresh
  held for pacing. Both values use the process clock. Neither measures
  hardware GPU execution or LCD scanout.
* `intervalUs` and `vblanks` are differences between successive callback
  wakeups, using the process clock and `sceDisplayGetVcount` respectively.
  The first sample in a series has zero deltas. Host scheduling jitter
  affects the observed time. Tracking across a resize includes the time
  spent resizing.
* The lock-free queue holds 256 records. If it fills, callbacks continue
  presenting. The next published sample reports the number of omitted
  records in `dropped`. Deltas always refer to adjacent successful display
  callbacks, including any omitted observations.

`trackPresentation(false)` leaves previously stamped frames pollable while
normal untracked frames continue. A later `trackPresentation(true)` starts
fresh, discarding any unconsumed records and excluding late callbacks
from older series. Tracking adds no GPU wait or profiler dependency.
The host `vita_gxm_presentation` test checks these transitions, counter
wrap, overflow and concurrent publication. Measuring real presentation
cadence requires a Vita.
