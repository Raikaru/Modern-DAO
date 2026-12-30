# Vita character skinning

By default the CPU animates a pose once per simulation tick. GXM can display that
pose again at a different camera position without skinning it again.
The scalar and ARMv7 NEON kernels write positions and three signed normal
bytes. Both preserve contribution order, the zero-length guard, square
root, division and truncation. The caller owns all static vertex fields.

## Texture seams

`BindPose::assign` runs while loading a mesh. It groups vertices only if
position bits, the three normal bytes and all four pairs of bone IDs and
weights match. Colors, UVs and the unused fourth normal byte may differ.
Each mesh has its own table, so separate palettes and animated characters
cannot share results.

The compact kernel uses the first appearance of each group in draw order.
Every source index is therefore less than or equal to its destination.
Skinning writes the compact prefix of the normal output buffer, then
expands just the animated fields from back to front. This preserves the
original draw indices and requires no second output or per-frame allocation.
If the expansion map would cost as much as the repeated points, the
kernel writes each point directly.

Each 24-byte input point stores its own indices and weights in the eight
bytes the draw vertex reserves for static color and UV. The scene can
release the original weights after upload. The compiler records each bone
with at least one nonzero influence. NEON transposes only these entries,
retaining the original byte indices so no per-frame remapping is needed.

## Verification

Run `ctest -R area_skinning --output-on-failure` in a host area build.
The synthetic cases include all byte weights in each lane and a 65,536
vertex seam test with different UVs, colors, signed zeros, normals, weights
and palette indices. Configuring `DAO_AREA_PACKS` adds complete and blended
poses from the private local packs. The tests require byte identity with
the independent scalar expression and verify the guard vertex.

The host and ARMv7 Linux emulation tests covered 141 poses per area.
The table compares the previous seam compiler and the current packed
compiler. It includes all retained weights, indices and bind buffers,
excluding vector headers, allocator overhead, shared outputs and temporary
sorting space. Bone columns count transposes across all meshes of a
complete pose. These figures describe work and storage, not frame time.

| Scene | Transforms before → after | Bone columns before → after | Bind bytes before → after |
| --- | ---: | ---: | ---: |
| Forest, stock player and companion | 8,919 → 8,429 | 1,196 → 142 | 362,998 → 223,322 |
| Ruins, stock player and companion | 8,919 → 8,429 | 1,196 → 142 | 362,998 → 223,322 |
| Market, stock player only | 2,702 → 2,702 | 132 → 48 | 119,454 → 71,494 |
| Forest, saved hero and companion | 14,345 → 12,871 | 2,400 → 182 | 566,920 → 344,558 |

## Optional paired animation

`-DDAO_AREA_PARALLEL_SKINNING=ON` enables a persistent helper for the
DAV v3 or v5 party. The default is off for hardware comparisons. It only runs
when both playheads need a new pose. Simulation, input, collision, palette
interpolation and draw preparation stay on the main thread. Sampling
both playheads first ensures the complete shared palette is available
to both threads. The caller joins the results before the next view.

The split is chosen at load time near half the active transform count.
The two threads have disjoint output meshes and revision counters. The
scene owns their inputs and outputs for the worker's entire lifetime.
If thread or semaphore creation fails, normal serial updates continue.
Single-actor scenes, crowd poses and resets keep the serial path.

On Vita the helper requests a 64 KiB thread stack. The NEON kernel
reserves a 16 KiB array for up to 256 transposed bones, excluding other
stack and runtime overhead. The two semaphores and three pointers per
part are allocated once. Updates need no worker queue or staging copy.

For a comparison, build with the option both off and on and use identical
party packs, clocks, texture budget, cadence, resolution and recorded
inputs. Compare simulation time, displayed frame intervals, missed
refreshes, and all movement and contact counters. The solo area provides
a control. The enabled host test also exercises repeated startup,
shutdown, changing poses, revision wraparound and alternating kernels.

## Display-rate party motion

`-DDAO_AREA_INTERPOLATED_POSES=ON` makes scene preparation sample the
moving party's original animation clip at the same fraction used by the
camera and actor transforms. The 30 Hz controller still advances the walk
phase only by accepted movement. The display fraction interpolates that
phase through loop boundaries and the existing stand-to-walk blend. It
never advances AI, movement, collision or resident clocks. Repeating a
view reuses the last pose, and a full-fraction view uses the exact end
of the simulation tick. A stationary pose needs no extra update.

The option defaults off. It moves party skinning work from simulation into
scene preparation, so compare the sum of those counters. While walking at
60 Hz it can require two pose samples per 30 Hz tick. No additional
full-size pose arrays are allocated. The same optional two-thread split
handles both members when both are moving. A populated DAV v5 uses the
two moving members' shared palette and keeps resident clips separate.

Only visible members need an interpolated pose. Their walk clocks still
advance while hidden. The first visible frame samples the current phase
directly, including when the camera leaves first person.

## Optional walk cache

`-DDAO_AREA_WALK_CACHE_MIB=20` permits 20 MiB of additional main memory per
scene. The default is zero. Use the same value in the application and any
code linking the area library. CMake propagates the definition to linked
targets. A scene staged for travel has its own budget until the outgoing
scene is released. A mesh that would exceed the remaining budget or
cannot allocate its cache uses the ordinary palette path.

The cache stores full-precision positions and unnormalized normals for
each original party walk key and resting pose. A mesh consumes 96 bytes
per four vertices per key, rounding its last group up. Weighting before
interpolation is possible because each influence is linear in the palette
entries and has a constant weight. Normalization and conversion to signed
bytes still happen after the final blend. The ARMv7 NEON path interpolates
four vertices together and refines an inverse square root twice. The
portable path handles the final one to three vertices. Different float
rounding can move a vertex by a small fraction of a millimetre or change
a quantized normal component by one. Residents, action clips, collision
and controller sampling all use their existing paths.

`Scene::walkCacheStats()` reports reserved bytes, cached and eligible party
mesh counts, and cumulative hits and misses. One completed pose update
counts once per mesh. Capture a before and after sample around the replay
to exclude area staging. A repeated display of the same phase contributes
no updates. The optional paired worker supports partial caches on either
member.

Two private Denerim Market replays on a Linux host compared 1,800 views
each against the previous palette path. Both retained identical transforms,
ordered draws, controller positions, tint and UVs. Over 113,303,186 animated
vertices the largest position difference was under 0.0000005 m and 436
normals differed by one signed byte. The six-resident and expanded packs
used 16,716,672 and 15,071,616 bytes respectively. ARMv7 QEMU also passed
the synthetic scalar and NEON tests. These checks do not measure Vita
frame times.
