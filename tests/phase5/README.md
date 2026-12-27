# Platform and middleware tests

From the root of the port, use CMake 3.20 or newer and a C++17 compiler. The synthetic tests run without the game, vendor SDKs or proprietary runtime libraries. CMake 3.16 through 3.19 also work if you change into the build directory before running CTest and omit `--test-dir build-host`.

    cmake -S tests/phase5 -B build-host -DCMAKE_BUILD_TYPE=Release
    cmake --build build-host --config Release
    ctest --test-dir build-host -C Release --output-on-failure

With Visual Studio 2022 use `-A x64` or `-A Win32` and separate build directories. Python 3.10 or newer enables three additional tests for source dependencies, violations introduced in a scratch tree and deployment checks. Run `python -B tests/phase5/check_boundaries.py --report` from the port root to list the files involved. The default command fails on new violations. Report mode prints an inventory even when checking a historical tree with `--root`.

To include the optional read-only tests, configure again with the paths to a local installation, a save copy and a copy of the Settings directory. Keep the quotes around paths containing spaces.

    cmake -S tests/phase5 -B build-host -DDAO_GAME="D:/Games/Dragon Age Origins" -DDAO_SAVE="D:/Test/Slot_1/savegame.das" -DDAO_SETTINGS="D:/Test/Settings"
    cmake --build build-host --config Release
    ctest --test-dir build-host -C Release --output-on-failure

`game_data` checks ERF index ranges, the campaign file and an optional GFF4 save header. It does not hash every payload or validate the semantics of every record. `profile` compares single-key lookups against the entries in `DragonAge.ini` and `KeyBindings.ini`. Give it a game-created ASCII or UTF-8 profile with unique keys. It reports counts and line numbers only.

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
| Optional updater lifecycle | UPDATE | `updater::Backend` |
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

## What the targets exercise

* `portable` tests clock rollover, calendar boundaries, UTF-8 and tag conversion, allocation, recursive locks, manual and automatic events, semaphores, worker completion, updater timeouts, file arithmetic, visibility lifetime, wind defaults, movie sequencing, audio retry policy and simulation steps. It selects the standard implementations explicitly where possible.
* `engine_core` compiles the production atomic, mutex, event and semaphore sources and exercises the graphics command ring. Only this target puts a minimal stand-in for the engine precompiled header on its include path.
* `windows_host` exercises a hidden window and quit messages, named locks, file and directory notifications, INI operations, UTF-16 conversion, the heap and threads. It leaves services and web pages alone.
* `linux_host` tests UTF-8 file paths, metadata, directory enumeration, inotify, profile updates and cleanup. The INI implementation accepts game-style ASCII section and key names, UTF-8 values and a UTF-8 BOM. It refuses to overwrite a link, a binary file or invalid text. Writes replace one file via a temporary sibling. Only concurrent writers in the same process are serialized.

A pass here covers specific components. The full Windows game also needs the [engine and provider tests](../../LINKED.md), installed game files and a playtest. Keep the private runtime, original saves, SDKs and profile contents outside the source tree.
