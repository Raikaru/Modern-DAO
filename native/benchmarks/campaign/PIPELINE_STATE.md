# Linux startup and Vulkan pipeline state

## Splash screen

The Windows splash worker pumps messages in a loop until the main
thread finishes loading core files. The Linux SDL platform inherits
empty splash callbacks. Its pump always returns success, so the worker
continuously checked for shutdown without doing any window work.

Two Denerim Market launches of a diagnostic build counted 88,833,685
and 107,716,062 iterations. The worker consumed 1.272 and 1.703 seconds
of thread CPU respectively. Omitting the worker produced zero polls in
City Gates and Palace, and both reached live combat with a working HUD.
The Linux build now skips scheduling the task. Windows still uses it.

The areas, filesystem cache and CPU contention varied. The measurement
establishes the CPU cost of the redundant task. It gives no estimate
of the change in elapsed loading time.

## Pipeline state checks during gameplay

The direct Vulkan backend builds the fixed part of the pipeline key
as a local array of 44 words. A hit in the recent pipeline cache avoids
rewriting the variable-length vector. A miss still copies the same
prefix into the vector before appending vertex attributes. Shader IDs,
render targets, render states, instance flags, strides and vertex
declaration contents all remain part of the cache check.

A diagnostic build ran both prefix checks on each draw. It compared
every word and the decision to continue checking the cached entry.
These decisions matched throughout four campaigns on a Linux x86-64 VM
with Clang 19, `-O2`, `-ffp-contract=off`, Box3D and direct Vulkan.
The table counts complete groups of 512 checks ending in each gameplay
window. The order alternated in an ABBA sequence to share cache effects.
The median is the median group time divided by 512. The paired change
uses the median of the ratios for corresponding groups.

| Scene | Draws checked | Groups faster with array | Median per draw, vector / array (ns) | Paired change |
| --- | ---: | ---: | ---: | ---: |
| Market, 30 s | 1,235,968 | 2,308 / 2,414 | 97.57 / 53.50 | −45.6% |
| City Gates, 5 s | 241,152 | 450 / 471 | 95.83 / 55.30 | −42.7% |
| Palace, 5 s | 217,600 | 405 / 425 | 98.65 / 55.49 | −44.5% |
| Market, 30 s | 1,678,336 | 3,088 / 3,278 | 99.12 / 54.27 | −45.3% |

The monotonic timers include clock overhead and an extra verification
copy for the array. They cover only construction and comparison of the
fixed prefix. A diagnostic Vulkan layer suppressed GPU draws in the
timed windows and restored drawing for the HUD checks. Compilation ran
concurrently and the VM reported CPU throttling in every window. These
numbers cannot predict whole-frame savings or GPU performance.

The separate campaign Vulkan readback test passed with push descriptors
enabled and disabled under Vulkan synchronization validation. The
pipeline store test also passed.
