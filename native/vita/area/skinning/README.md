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
