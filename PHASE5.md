# Phase 5 • Separating the engine from host services

**Goal.** Keep the Windows game playable while moving platform decisions out of game systems. Package the port privately, keep the original installation intact and let the next renderer work start from tested contracts.

| I want to | Start here |
| --- | --- |
| Check the measured results | [Build, middleware and gameplay tests](evidence/phase5/README.md) |
| Try the Windows x64 kit | [Requirements and profile isolation](PLAY64.md) |
| Rebuild both architectures and audit the x64 link | [AMD64](LINKED.md) and [Win32](BUILD-X86.md) |
| Work without the installed game or licensed SDKs | [Component tests and provider selection](tests/phase5/README.md) |
| Exercise the vendor adapters | [Physics and vegetation](PROVIDERS.md) and [audio, movies and visibility](LINKED.md#test-the-two-adapters) |

## What changed

The branch starts at `c9487ee849e6b67c0138a22e8cd6d508516c1268`, the private Phase 4 linked build. The implementation is under [source/include/Port](source/include/Port). Small headers describe the data the game needs. Selectors choose a concrete implementation for the whole target. The [providers directory](source/include/Port/Providers) owns platform and SDK headers where practical. Keep each selection consistent across translation units, including PCH creation.

### Host services

* The Windows build still uses the native message pump, process operations, named mutexes and cursor behavior. The engine addresses these through the application and display providers. Install language, updater settings and hardware queries have typed return values. A missing registry value preserves the game's fallback.
* Window handles are opaque outside the Windows integration. Display queries, cursor clipping, screen placement and resizing use `window::Display`. The rendering queue carries plain points and rectangles, with conversion at the D3D9 call. The video memory estimate uses a short-lived DirectDraw interface and 64-bit rounding.
* The input provider reports device snapshots and timestamped changes. The engine processes key bindings, modifiers, held keys and buttons, mouse motion, click sequences and wheel steps. DirectInput stays inside the Windows implementation. Tests also feed recorded event sequences to the same code without a window.
* Monotonic deadlines, wall time and counter sampling are separate. Gameplay uses elapsed unsigned ticks for wrapping 32-bit timers. The offer age comparison uses whole UTC seconds. Recursive locks, events, semaphores, thread operations and counters have Windows and standard implementations. Engine pool reservation releases the host lock after the reserved storage transfers to the engine.
* File access, enumeration and change notification use a common interface. Windows has native overlapped watches. Linux uses inotify, maps the game's path separators and converts wide names to UTF-8. The Linux profile provider changes a single entry, preserves unrelated lines and replaces the file atomically. It handles ASCII and UTF-8 game profiles. Windows keeps its profile API and code-page behavior.
* The standard text provider handles UTF-8 and both 16-bit and 32-bit `wchar_t`. Tests cover supplementary characters as well as individual malformed input cases. Files, profiles and paths use the same conversion behavior on Linux.
* On **both port targets**, `-writedir=.\UserData` keeps settings, save discovery and logs under the supplied directory. Use the launcher for x64. An unmodified executable may read the usual Documents folder even with this switch. Use separate profiles for retail comparisons.
* The updater checks for the local service before opening a channel. An absent service leaves installed content available offline. On hosts with a service, startup deadlines follow progress. Define `DAO_DISABLE_UPDATER` for the entire target to build without the service provider. This switch only affects the local updater. Other online features may still report unavailable servers. Browser requests are limited to HTTP and HTTPS.
* Game networking keeps the IPv4 address in wire order, the port in host order and a native socket handle at pointer width throughout the receive task. The Win32 implementation owns Winsock structures, startup, address resolution, readiness and socket operations. The updater has a separate transport.

### Middleware

| Subsystem | What the engine owns | What remains specific to this backend |
| --- | --- | --- |
| Audio | Voice operations, event handles, output selection and retry rules | FMOD event projects, banks, DSP and native callbacks in the audio integration |
| Movies | Stream lifetime, presentation rectangle, sequencing, pause, looping and restore | Bink decoding and D3D9 plane textures |
| Physics | Scheduling and locks, gameplay selection, contact data, cloth wind requests and cooked-mesh validation | PhysX scenes, actors, cooking, cloth and simulation objects inside the physics layer |
| Visibility | Borrowed proxies, model operations, shadow query results and render metadata lifetime | Umbra scene construction, native cameras and the D3D9 query implementation |
| Vegetation | View, camera, level-of-detail results and wind state, including ownership per library or instance | SpeedTree model geometry, cached material data, native billboard calls and transport |

The AMD64 process loads native PhysX 2.8.4.6. Three Win32 helper processes provide SpeedTree, Umbra and a shared FMOD/Bink runtime. They still require the original DLLs. For a replacement, implement one interface, build both targets and compare the same data before removing the old provider. The Win32 path provides a useful direct-call control. Retain the x64 helper until the replacement handles real assets, shutdown and failure paths.

## Measuring progress

`python -B tests/phase5/check_boundaries.py` inspects direct includes and selected symbols in first-party `source/src` C++ files. It checks the portable headers and selected engine contracts separately. The same scanner ran on both source trees. The unit counts below refer to files that have at least one match.

| Dependency | Phase 4 | Phase 5 | Where direct use belongs |
| --- | ---: | ---: | --- |
| Selected Windows calls | 49 | 0 | Host implementations |
| DirectInput | 2 | 0 | Windows input provider |
| Winsock | 4 | 1 | Windows network integration |
| Bink | 3 | 1 | Video implementation |
| FMOD | 7 | 1 | Audio content implementation |
| PhysX | 27 | 20 | Physics sources |
| SpeedTree | 2 | 1 | Forest rendering integration |
| Umbra | 9 | 3 | Visibility integration in World |

The inventory covers 579 source files in each tree. The separate direct-include count looks for a defined list of Windows, Direct3D, DirectInput and shell headers. Outside `Port/`, this count fell from 80 to 31 implementation files and from 97 to 54 headers. The current scan checks 19 portable headers and the named engine interfaces. The [recorded inventory](evidence/phase5/dependencies.json) lists the remaining files.

The complete MSVC build compiles 764 units, including libraries and third-party sources outside that inventory. Counts can overlap. The scanner is a regression test for listed calls. It does not follow transitive includes, inspect object code or estimate a percentage of the game that is portable.

## Remaining platform work

D3D9 devices and swap chains, native window creation, COM/XML utilities, optional hardware features and the Win32 helper transport still use Windows. The input and game network contracts also need implementations for other platforms. The `Physics/` implementation still depends on PhysX and the forest renderer still builds SpeedTree geometry. The portable tests run on Linux. The complete game requires Windows APIs and third-party runtimes. A new graphics backend will need a device and presentation interface, shader and resource management, and comparable captures from gameplay, shadows, foliage, movies and UI.

Physics comparisons include measurable differences between the x86 and AMD64 SDKs. Retain both reference runs for regression checks. No performance conclusion follows from software-rendered Wine playtests. Encrypted add-ins, native Windows hardware, extended campaigns and mod compatibility have separate validation needs.
