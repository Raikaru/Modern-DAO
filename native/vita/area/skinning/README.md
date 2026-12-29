# Vita character skinning

The CPU animates a pose once per simulation tick. GXM can display that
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
If local weights plus the expansion map make the compact stream as large
as the original bind vertices, that mesh uses the direct kernel.

## Verification

Run `ctest -R area_skinning --output-on-failure` in a host area build.
The synthetic cases include all byte weights in each lane and a 65,536
vertex seam test with different UVs, colors, signed zeros, normals, weights
and palette indices. Configuring `DAO_AREA_PACKS` adds complete and blended
poses from the private local packs. The tests require byte identity with
the independent scalar expression and verify the guard vertex.

For the three v3 party packs used by the linked benchmark, the desktop
and ARMv7 Linux replays covered 141 poses per area. The following counts
are work and storage measurements for a complete active pose. They
exclude vector metadata, immutable source weights, shared output buffers
and temporary sorting storage. They do not measure physical frame time.

| Area | Meshes | Original transforms | Compiled transforms | Bind bytes before | Bind bytes after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Dalish Forest | 13 | 12,853 | 8,919 | 308,472 | 260,174 |
| Elven Ruins | 13 | 12,853 | 8,919 | 308,472 | 260,174 |
| Denerim Market | 4 | 4,397 | 2,702 | 105,528 | 84,278 |

## Optional paired animation

`-DDAO_AREA_PARALLEL_SKINNING=ON` enables a persistent helper for the
DAV v3 party. The default is off for hardware comparisons. It only runs
when both playheads need a new pose. Simulation, input, collision, palette
interpolation and draw preparation stay on the main thread. Sampling
both playheads first is important because the NEON kernel reads the whole
shared palette. The caller joins the results before the next view.

The split is chosen at load time near half the active transform count.
The two threads have disjoint output meshes and revision counters. The
scene owns their inputs and outputs for the worker's entire lifetime.
If thread or semaphore creation fails, normal serial updates continue.
Single-actor scenes, crowd poses and resets keep the serial path.

On Vita the helper requests a 64 KiB thread stack. The VitaSDK release
compiler reports 16,472 bytes for the NEON kernel, mainly its 256-entry
palette. This is a compiler estimate and excludes runtime overhead.
The two semaphores and four pointers per part are allocated once. No
worker queue or staging vertex copy is added per update.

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
