# Platform and middleware tests

From the root of the port, use CMake 3.20 or newer and a C++17 compiler. The synthetic tests run without the game, vendor SDKs or proprietary runtime libraries. CMake 3.16 through 3.19 also work if you change into the build directory before running CTest and omit `--test-dir build-host`.

    cmake -S tests/phase5 -B build-host -DCMAKE_BUILD_TYPE=Release
    cmake --build build-host --config Release
    ctest --test-dir build-host -C Release --output-on-failure

With Visual Studio 2022 use `-A x64` or `-A Win32` and separate build directories. Python 3.10 or newer enables tests for UTF-8 encoding, source dependencies, violations introduced in a scratch tree and deployment checks. On Windows and Linux a generated archive fixture also exercises both file access paths without an installation. Run `python -B tests/phase5/check_boundaries.py --report` from the port root to list the files involved. The default command fails on new violations. Report mode prints an inventory even when checking a historical tree with `--root`.

To include the optional read-only tests, configure again with the paths to a local installation, a save copy and a copy of the Settings directory. Keep the quotes around paths containing spaces.

    cmake -S tests/phase5 -B build-host -DDAO_GAME="D:/Games/Dragon Age Origins" -DDAO_SAVE="D:/Test/Slot_1/savegame.das" -DDAO_SETTINGS="D:/Test/Settings"
    cmake --build build-host --config Release
    ctest --test-dir build-host -C Release --output-on-failure

`game_data` checks ERF index ranges, the campaign file and an optional GFF4 save header. Add `-DDAO_COMPARE_STREAMS=ON` at configure time to compare every byte through both the engine's random-access provider and its binary stream. This reads the selected archives and GFF files twice and writes no game data. Agreement checks the file providers, leaving the interpretation of individual resources to the engine.

After linking, check for accidental Windows macro expansion of C++ virtual functions. Pass each available MSVC map to the source check.

    python -B tests/phase5/check_boundaries.py --link-map ../engine64/out/DAOrigins64.map --link-map ../engine32/out/DAOrigins.map

`profile` compares single-key lookups against the entries in `DragonAge.ini` and `KeyBindings.ini`. Give it a game-created ASCII or UTF-8 profile with unique keys. It reports counts and line numbers only.

## Optional SDL2 keyboard and mouse

With SDL2 development files version 2.0.18 or newer, the same input state machine can read an SDL window. Select `DAO_INPUT_PROVIDER_HEADER="Port/Providers/SdlInput.h"` for a target with an SDL window and link `SDL2::SDL2`. Keep the default DirectInput provider in the Windows game while its window is an HWND.

    cmake -S tests/phase5 -B build-sdl -DDAO_SDL_INPUT=ON -DCMAKE_BUILD_TYPE=Release
    cmake --build build-sdl --config Release --target sdl_input
    ctest --test-dir build-sdl -C Release -R "^sdl_input$" --output-on-failure

The CTest case uses the dummy video driver. For an interactive check, run `build-sdl/sdl_input --live` or `build-sdl\Release\sdl_input.exe --live`. Focus the window, move the mouse, press and release W, right-click and scroll up within 45 seconds. The program prints the driver and which actions arrived.

Pass a borrowed `SDL_Window*` to `input::open`. Pump events on the window thread before polling the devices. An event watch observes physical scancodes, buttons, relative motion, precise vertical scrolling and focus changes without draining the application's queue. Destroy the capture before closing the window or shutting down SDL. The mapping covers PC gameplay keys. The window loop still owns text, IME and controller events.

## Selecting a provider

The game calls these through `dao::port`. The third column names a service or type used at that boundary. Put the full selector in target-wide definitions, for example `DAO_TIME_PROVIDER_HEADER="Local/Clock.h"` with the quotes retained. Rebuild the whole target including its precompiled headers after a change. Some backend files also call native SDK methods directly and require changes when replacing the SDK. See [the migration notes](../../PHASE5.md).

| Service | Selector between `DAO_` and `_PROVIDER_HEADER` | Contract or entry point |
| --- | --- | --- |
| Deadlines, performance counter and scheduling | TIME | `Time` |
| Local and UTC time | CALENDAR | `calendar::local` and `calendar::utc` |
| Text and number conversion | TEXT | `text::fromUtf8`, `text::toUtf8`, `text::formatNumber` |
| Application launch, process locks and warnings | APPLICATION | `application()` and `openMutex` |
| Install language, updater ports and host information | MACHINE | `machine::language`, `machine::ports` and `machine::details` |
| Message pump, cursor, placement and styles | WINDOW | `window::display()` |
| Adapter memory estimate | ADAPTER | `adapter::videoMemoryBytes` |
| Keyboard and mouse events | INPUT | `input::open` and `input::Devices` |
| TCP and UDP sockets | NETWORK | `network::transport` |
| Local updater and transport | UPDATE | `updater::Backend` and `updater::Channel` |
| Single-key profile settings | SETTINGS | `settings()` |
| Paths and user data | LOCATION | `paths::absolute`, `paths::documents` |
| File access, search and directory watches | FILE | `files::Storage` and operations in `files` |
| Bootstrap allocation | POOL | `memory::Reservation` |
| Locks, atomics, semaphores and events | SYNC | `sync` |
| Worker lifecycle | THREAD | `threads` |
| Movie playback | MOVIE | `movie::provider()` |
| Audio | AUDIO | `audio::mixer()` and `audio::voice()` |
| Simulation scheduling | SIMULATION | `simulation::bind` |
| Visibility | VISIBILITY | `visibility::bind` and `visibility::selectedObjects()` |
| Vegetation | VEGETATION | `vegetation::view()`, `vegetation::createWind()` and `vegetation::evaluate` |

The [socket contract](../../source/include/Port/Network.h) defines endpoint records, task entry points and pointer-sized handles. The [IPv4 transport](../../source/include/Port/Providers/Ipv4Sockets.h) implements the default Windows and Linux providers. The [game integration](../../source/src/Network/CNetLayerInternalWin32.cpp) keeps its historical build-plan filename. Define `DAO_NETWORK_PROVIDER_HEADER` to provide the same transport operations for a different host.

For a full game build with multiple providers switched together, see [the alternative AMD64 host profile](../../LINKED.md#alternative-host-profile).

For the optional updater, `DAO_DISABLE_UPDATER` selects the offline provider on Windows. A custom `DAO_UPDATE_PROVIDER_HEADER` takes precedence. The offline provider leaves installed content alone. It does not change the game's other network code.

## What the targets exercise

* `portable` tests clock rollover, calendar boundaries, UTF-8 and tag conversion, allocation, recursive locks, manual and automatic events, semaphores, worker completion, updater timeouts, endpoint parsing and byte order, file arithmetic, visibility lifetime, wind defaults, movie sequencing, audio retry policy and simulation steps. It selects the standard implementations explicitly where possible.
* `unicode` checks every Unicode scalar value on the current host, including embedded zero and supplementary characters. `unicode_reference` compares all encoded bytes with an independent stream from Python.
* `engine_core` compiles the production atomic, mutex, event and semaphore sources and exercises the graphics command ring. On Windows, `engine_standard` recompiles those same files against the standard synchronization provider. Only these targets put a minimal stand-in for the engine precompiled header on the include path.
* `network` checks UDP port allocation, readiness, peeking, oversized frames, source endpoints, TCP in both directions, remote close and repeated startup and teardown. All sockets bind to the local loopback interface. No remote service is required.
* `input` replays keyboard and mouse changes, tests held modifiers, focus and reacquisition, checks wheel accumulation and verifies that movement uses the last contributing event timestamp.
* `updater_channel` checks that a missing service opens no transport. The Windows test uses its own loopback peers for the command channel and heartbeat. It never invokes an installed updater. The offline variant exercises the no-service path.
* `windows_host` exercises a hidden window, resize and quit messages, an adapter memory query, named locks, file and directory notifications, INI operations, UTF-16 conversion, the heap and threads. It leaves services and web pages alone.
* `linux_host` tests UTF-8 file paths, metadata, directory enumeration, inotify, profile updates and cleanup. The INI implementation accepts game-style ASCII section and key names, UTF-8 values and a UTF-8 BOM. It refuses to overwrite a link, a binary file or invalid text. Writes replace one file via a temporary sibling. Only concurrent writers in the same process are serialized.

A pass here covers specific components. The full Windows game also needs the [engine and provider tests](../../LINKED.md), installed game files and a playtest. Keep the private runtime, original saves, SDKs and profile contents outside the source tree.

## Optional movie sampling check

`movie_vectors` evaluates the production placement function for a synthetic 1280 × 720 source, matching the size of the seven sampled clips. It tests fit and crop on 15 displays from 640 × 480 to 7680 × 4320, including 1280 × 800, ultrawide, portrait and odd-sized displays. CTest runs the geometry test on the CPU.

For a separate GPU check, generate the inputs locally from the port root. Use the executable path for the generator you selected. Visual Studio places it in the configuration subdirectory, such as `build-host/Release/movie_vectors.exe`. Use a terminal that sends standard output to a file as plain UTF-8 or ASCII.

    build-host/movie_vectors > vectors.json
    python tests/phase5/check_movie_gpu.py vectors.json movie_gpu.py

The generated Python file contains the test and numeric rectangles only. Run `python movie_gpu.py` on a CUDA host with PyTorch. It uses a synthetic four-channel texture, bilinear interpolation and clamped edges. Each sampled pixel center is checked against an independent aspect-ratio calculation and an analytical color function. The test reports edge ties separately. It does not run the D3D9 rasterizer, sample decoded film or measure frame rate. No test in this directory starts a paid cloud session.
