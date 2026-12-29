# Native Vita area renderer

`dao_area_gxm` owns one immediate GXM context. The host build provides the
`vita_gxm_layout` CTest for the portable upload, lighting, projection and
shader data. [Shader sources and notices](shaders/SOURCES.md) are included.

## Drawing

* GXM fetches float3 positions and a pair of IEEE binary16 texture
  coordinates from each 24-byte vertex. A second stream supplies normalized
  RGBA bytes. The CPU combines vertex color, instance tint and ambient plus
  directed light. The normal transform handles nonuniform and mirrored
  models. Static instance colors are calculated at upload. Camera-facing
  billboards and animated characters receive fresh colors per frame.
  `unlit` retains vertex color and tint. Lighting is clamped to the range
  of the 8-bit stream.
* The textured shader multiplies vertex color and the sampled material in
  one pass. The `cutout` variant discards fragments whose combined alpha
  falls below 0.5. Opaque and cutout surfaces test and write depth. A
  translucent tint on a non-cutout mesh or an unmasked billboard selects
  straight-alpha blending with depth writes disabled. Draw order comes
  from the caller. Face culling is disabled.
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
* The display always uses two 960×544 buffers. A 720×408 or 480×272
  world is drawn to a second pair of buffers and sampled linearly by
  a full-screen quad. The HUD supports up to 4,096 rectangles and runs
  at native resolution even before area upload. Requesting readback
  returns the displayed RGB image with opaque alpha, including the HUD.

## Timing and storage

The display queue permits one pending swap. Its callback presents on
the next frame and waits for vertical blank. The immediate context
submits both the reduced world and its composite in order. A fragment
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
  including clear, composite and HUD. Instances count world batches.
  Bindings count texture changes.
* `usage()` reports page-rounded geometry and texture blocks, static
  instance colors, active color and depth surfaces, and staging.
  Staging includes both dynamic streams, UI buffers, context storage,
  ring buffers, shader pools and the requested 16 MiB GXM parameter
  buffer. Its placement is driver-managed. Driver-private allocations,
  application vectors, source packs and screenshots are outside this
  accounting.
* The native display and depth use 6 MiB with 256 KiB CDRAM pages.
  The optional 720 or 480 targets add 3.75 or 1.75 MiB respectively.
  While switching between them both can coexist briefly. Display colors
  require CDRAM. Other surfaces and immutable geometry and textures
  prefer CDRAM and can fall back to uncached main memory. The CPU-written
  streams use uncached main memory.

Host layout tests and a VitaSDK link can verify data and ABI assumptions.
The display, device-specific allocation limits and GPU performance require
testing on a Vita.
