# Phase 5 provider tests

Use CMake 3.16 or later and a C++17 compiler. Run from the port root or from a directory created with the generator's --core option. The tests build without any game assets, middleware SDKs, third-party DLLs or Python packages.

    cmake -S tests/phase5 -B build-host
    cmake --build build-host --config Release
    ctest --test-dir build-host -C Release --output-on-failure

Use CMake 3.20 or later for --test-dir. With older CMake, run ctest from build-host and omit --test-dir build-host. Set -A x64 when configuring with the Visual Studio 2022 generator.

## Boundaries

The Windows build keeps its existing runtime and helper processes. Provider selection is at compile time. Define a DAO_*_PROVIDER_HEADER macro to a quoted include path in the target's compile definitions before building its headers and precompiled headers. Rebuild the entire target if the configuration changes. Each implementation must use the same selection in every translation unit.

| Host service | Macro suffix before _PROVIDER_HEADER | Entry point below dao::port |
| --- | --- | --- |
| Monotonic time and scheduling | TIME | Time |
| Process launch and application quit | APPLICATION | application() |
| Message pump, cursor, placement and styles | WINDOW | window::display() |
| Optional updater lifecycle | UPDATE | updater::Backend |
| Profile settings | SETTINGS | settings() |
| File access, search, directory watches | FILE | files::Storage and files operations |
| Locking and events | SYNC | sync |
| Worker management | THREAD | threads |
| Movie playback | MOVIE | movie::provider() |
| Audio | AUDIO | audio::mixer() and audio::voice() |
| Physics stepping | SIMULATION | simulation::bind() |
| Visibility | VISIBILITY | visibility::bind() |
| Vegetation | VEGETATION | vegetation::view() and vegetation::bind() |

The portable target exercises timing, worker lifecycle, recursive locks, manual and auto-reset events, launch policy, updater checkpoints and timeouts, file arithmetic, projection, wind defaults, playback, audio retry rules and physics scheduling. The Windows target adds a hidden window with a filtered quit request, real file and directory notifications, profile reads, filename conversion, events and thread handles. Both use explicit checks in Release builds.

The integration keeps the Windows file layout, byte counts and seek origins. The clock uses monotonic microseconds and retains unsigned 32-bit millisecond deadlines. Profile reads use the actual buffer capacity. Movie loading resolves an absolute path without changing the process directory. The splash message pump preserves quit requests for the main loop. The updater timeout tracks actual checkpoint progress. Tests never start a service. Thread descriptions are optional on older Windows. These are behavior changes to verify on the target host.

## Game regression checks

1. Use a separate worktree, fresh build folders and isolated test saves. Follow LINKED.md to rebuild both helper architectures and the full AMD64 engine. Do not relink stale objects.
2. Run the Phase 4 provider comparisons and stage the new image separately. Check the architecture and imports with the existing audit. Investigate changed imports before changing expectations. Preserve the original Phase 4 evidence.
3. Test profile writes, a non-ASCII path, resource reload, intro video, skip, pause, resize, device reset and speech playback. Close the game during a pending watch.
4. Load the same reference save, walk through vegetation and occlusion transitions, run combat and a conversation, quicksave, reload, quit and check for leftover helpers. Confirm the test save loads in an isolated original installation.

The tests do not certify the full game. Renderer, input, native window handling, audio projects and DSP, physics objects, visibility scene objects and vegetation model loading still depend on the original APIs.
