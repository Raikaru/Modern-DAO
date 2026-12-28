# Vulkan throughput and synchronization

The [headless benchmark](render.cpp) draws 1,212 synthetic objects grouped into 24 materials at 1280 × 800. Each object has 24 alpha-tested triangles, for 29,088 triangles per frame. The benchmark animates a transform on each object. No game files, character simulation, SDL presentation, audio or gameplay are involved.

For actual gameplay, see the [Linux campaign comparison](../../evidence/phase6/campaign-t4.md). It measures the party, HUD, inventory and camera motion in two saved areas.

## T4 measurements

Each of four alternating trials measured 1,200 frames per variant after one verified readback and 20 warm-up frames. The timed interval includes collecting the final outstanding frames. The table shows medians across the four trials. See [the 20 aggregate rows](../../evidence/phase6/render-timings.csv) for the individual results. All variants had the same initial pixel checksum on this GPU.

| Submission path | Simultaneous frames allowed | Draws | Wall ms/frame | GPU median ms | CPU submission p99 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Original push constants, queue wait | 1 | 1,212 | 0.2984 | — | 0.3965 |
| Instance stream, forced frame completion | 1 | 1,212 | 0.2512 | 0.0904 | 0.3260 |
| Instance stream, overlapping frames | 2 | 1,212 | 0.1300 | 0.0949 | 0.2139 |
| Batched, forced frame completion | 1 | 24 | 0.1880 | 0.0788 | 0.2333 |
| Batched, overlapping frames | 2 | 24 | 0.1065 | 0.0994 | 0.1840 |

Throughput improved by about 2.8× on the T4 in this specific workload. The largest improvement came from overlapping frames. The GPU duration per frame changed little. The benchmark does not measure game FPS or monitor frame pacing. Submission percentiles include waiting to reuse a slot or the explicit per-frame drain in serial mode. GPU timestamps span execution on the graphics queue and can overlap. The earlier renderer did not record them.

A preliminary 140-frame run with the llvmpipe CPU driver on a Linux VM took 18.9 ms/frame on the original path and 21.3 ms/frame on the batched path. Software rasterization and discrete GPUs have different costs. Measure the intended hardware before choosing defaults.

## Reproduction

Build the [native tests](../README.md) with optimizations. For a quick comparison run the following commands.

    ./dao_render_bench 1200 --serial --no-batch
    ./dao_render_bench 1200 --no-batch
    ./dao_render_bench 1200 --serial
    ./dao_render_bench 1200

To include the original renderer, build the native target at revision 62642cb separately. Copy just renderer.cpp, renderer.h and its own generated scene_vert.h and scene_frag.h into a private baseline directory. Compile render.cpp with that directory on the include path and DAO_SYNC_BASELINE defined, using the matching renderer.cpp. On a T4 machine, the [headless test generator](../tests/prepare_t4.py) accepts --baseline pointing to that directory. Passing --benchmark alone runs the four current configurations. Check the generated file before transferring it. A hosted GPU run consumes account credits.

The renderer keeps separate command buffers, fences, instance buffers, timestamps, color and depth targets for two frames. Each swapchain image has its own presentation semaphore. Normal frame submission has no queue-wide wait. A readback waits on the chosen frame. Uploads use two reusable staging buffers, with waits for individual transfers when both are occupied. Replacing an entire scene drains outstanding users of the old resources. Resizing a live swapchain and shutdown still wait for the device. This does not provide incremental asset streaming.

Use Renderer::takeTimings to retrieve up to 512 completed samples. Pass true to finish pending work when a benchmark ends. Renderer::usage returns buffer sizes, texture and attachment allocations, compressed texture counts, total mip levels and elapsed pipeline setup time. The counters exclude driver overhead, swapchain storage and the host copies of the input scene.
