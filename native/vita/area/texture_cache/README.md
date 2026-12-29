# Optional DAV texture cache

The standard loader keeps the complete texture set. Pass a nonzero
`textureBudget` in bytes to `AssetPack::load` or the background area loader
to use the cache with the same local v2 DAV file. The GXM renderer consumes
`Upload::streamed` during upload. The source file must stay available until
the next area upload or renderer destruction.

## What the budget covers

The budget bounds **one mapped texture pool**, rounded down to 256 KiB
CDRAM blocks. Requests below one block and budgets that cannot fit the
minimum resident mip chains are rejected. If the complete texture set fits,
the loader swizzles everything once and allocates just the rounded size
needed. There is then no background texture worker.

Otherwise, the loader reads the smaller end of every mip chain, aiming for
a longest side of 128 pixels. It lowers this limit by powers of two to
leave at least half the pool available for upgrades where possible. Short
chains always keep their smallest authored level. Each texture therefore
has a valid fallback from the first draw. A larger chain is admitted only
when its complete span fits. Very large images may promote to an intermediate
level. Only the original full chain counts toward `Stats::full`.

The application releases the loader's copy of the resident data after
upload. The active worker uses a 128 KiB read buffer and a 64 KiB Vita
stack in addition to the pool. Allocation and descriptor tables scale with
the number of textures and 4 KiB pages. For budgeting, compare the complete
eager texture allocation with the selected pool **plus** worker memory
and metadata. A budget close to the eager size may give negligible savings.

## Frame and thread ownership

1. After waiting for an existing frame-slot fence, the renderer calls
   `begin(slot)`. Only that slot's references retire. Completed reads are
   published on the render thread.
2. Call `request` for each visible batch. Requests merge by texture.
   Character materials come first. The remaining priority approximates
   projected area per page using the squared projected radius. A 1.5×
   preference on the linear score keeps resident images stable as the
   camera moves.
3. `submit()` reserves contiguous page runs by priority. It prefers free
   spans and older invisible images. A displaced image switches back to
   its resident chain before its pages can be reused. Both slots must
   release a run before it becomes a write destination. `binding(id)`
   supplies a complete swizzled chain for each requested material. Each
   slot has an independent GXM descriptor table.
4. One CPU worker reads into the reserved runs. A batch holds at most
   eight requests and normally up to 512 KiB, or one larger texture.
   Adjacent spans can share a read. Large levels are read in complete row
   strips and swizzled directly to their final location. On Vita the worker
   uses a dedicated `sceIoPread` descriptor and a kernel semaphore. It
   performs no GXM calls and makes no allocations per job.
5. A short read leaves the resident chain in use and increments the error
   counter. The failed request stays disabled until reload. Area replacement
   and teardown join the worker before unmapping its pool. No extra GPU
   waits are introduced during rendering.

## Measuring the tradeoff

`Renderer::textureStats()` returns a snapshot. `visible` and `full` count
unique materials in the latest submission, and `pending` counts requests
awaiting publication. `readBytes` includes the initial mip tails and complete
successful reads. `loads`, `evictions` and `errors` accumulate for one area
upload. In eager mode these cache counters stay zero. `Renderer::usage()`
includes the mapped pool in `textureBytes` and the worker allowance in
`stagingBytes`. CPU tables, transient loader copies and driver overhead
remain outside those totals.

Use `ctest -R 'vita_texture_cache|vita_gxm_layout' --output-on-failure`
in a host build. Synthetic tests cover mip layout, oversized and damaged
inputs, pool pressure, in-flight protection, camera priority changes,
large row strips and teardown during I/O. Actual device results also depend
on storage speed and display pacing.
