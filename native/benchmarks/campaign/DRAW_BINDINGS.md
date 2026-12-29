# Campaign draw bindings on Linux

## Scope

The Linux material pass now packs its vertex and pixel register ranges when
each shader stage is resolved. Each draw still evaluates its own parameters
and reads its own offset in the parameter pool. A shader reload replaces the
stage's old ranges, even when the new stage uses no constants. A final
non-contiguous register range uses the parameter's assigned slot. The
legacy path leaves that slot unwritten.

The campaign Vulkan backend binds an index buffer at its page base and
selects the current slice with `firstIndex`. This works for 16- and 32-bit
indices. A slice too large for a 32-bit index plus count uses the original
byte offset. The pipeline uses a single descriptor set layout for every
campaign graphics draw. When push descriptors are available, each draw
updates only sampled images whose view or sampler has changed. Uniform
writes still happen on each draw. Allocated descriptor sets still receive
all required bindings.

Only `Campaign::Impl::draw` writes graphics bindings in the command buffer.
Ending dynamic rendering for a transfer or a new render target preserves
them. Command buffer start invalidates all cached bindings. Any future
external draw or secondary command buffer that disturbs graphics state must
also invalidate those bindings.

## Live Denerim checks

A private diagnostic checked the chosen buffer, index type and effective
byte offset against the original slice on every indexed draw. It tracked
the result of all descriptor writes and checked the view, sampler and image
layout for every sampled slot. It also compared slot, register, count, stage
and data type for each material upload against the former per-instance
packing code. It aborted on any mismatch.

The following counts cover the 30-second Denerim Market measurement window
at 1024 × 768, with 92 actors and 145.69 game units of party travel. The
route used an instrumented development build with a software Vulkan driver
and suppressed draw execution during the timed interval. The old counts
are the operations requested by the original binding policy for **the same
draws**, calculated alongside the new path.

| In 1,420 recordings with 1,877,885 draws | Previous policy | New policy |
| --- | ---: | ---: |
| Index buffer binds | 1,721,368 | 106,960 |
| Combined image sampler writes | 5,028,587 | 986,947 |

Across the complete launch including menus, 2,208,516 material uploads and
4,034,021 range descriptors agreed. This workload had no final-parameter
split with an unwritten slot. These counts measure eliminated work. They
do not establish rendered FPS, GPU time or speedup on any hardware.

A separate 24-second Palace combat diagnostic used the opt-in stress
scenario with two protected actors. The activity checks counted 86
samples, 22 peak nearby combatants and 10 health or death changes. In
that window the same checks covered 1,756,633 draws. Index binds fell
from 1,526,493 to 8,610. Image writes fell from 4,434,150 to 874,502.
An initial Gates attempt had a gap in gameplay samples and was excluded.
The measurements preceded the final alignment guard and reload tests.

## Regression tests

The Linux `campaign_material_ranges` test builds a real pass with a split
final vertex register. It then changes to a contiguous pair, followed by
an empty pixel stage and an empty vertex stage. It verifies the packed
slots, stages and register counts after each change.

The `campaign_vulkan` test reads back pixels for 16- and 32-bit index slices
in both static and dynamic storage. Degenerate triangles before and after the
visible slices make stale offsets observable. A red, green, red texture
sequence retains the same sampler and interrupts dynamic rendering for an
upload. The test also checks descriptor pool rollover, vertex streams, a
skin palette and changes in required constant range.

Run the test with `DAO_VK_PUSH_DESCRIPTORS=1` and again with
`DAO_VK_PUSH_DESCRIPTORS=0`. The first mode requires a device that actually
supports push descriptors. Set `DAO_VK_TRACE=1` to verify which mode the
device selected. Enable Vulkan synchronization validation when available.
