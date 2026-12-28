# Phase 5 verification

The Windows x64 port loaded a Win32 character, played through combat and dialogue and saved the result. The Win32 port and the original executable both opened that save. The x64 build reopened a new slot written by the original game. All test sessions used copies in isolated profiles.

Use [the Windows setup guide](../../PLAY64.md) for the prebuilt kit. [Phase 5](../../PHASE5.md) describes the code changes. [Build instructions](../../LINKED.md) cover both AMD64 configurations.

## Builds and package

| Target | Full game build | Evidence |
| --- | --- | --- |
| AMD64 with Windows providers | Default build in the Windows ZIP | [AMD64 link, checksums and staging](amd64.json) |
| AMD64 with seven C++ providers | Separate build selected with `--standard-host` | [Alternative link and checksums](standard.json) and [import differences](host_profiles.json) |
| Win32 port | Compatibility reference built with current MSVC | [Resources, import counts and executable hash](win32.json) |
| Original game | Supplied PC executable, version 1.05.13263.0 | [Reference SHA-256](win32.json) |

The default Windows and Win32 builds used `02487f8fef4ba1fc36168e79f60c4ce0f8455d3c`. The alternative was built at `9a9707003caf3463c2163f277683ee9c33595647`. Only three Markdown files changed between those commits. The final evidence commit leaves the compiled sources and scripts unchanged. The Windows kit SHA-256 is `35d816bb7b34496117da8fcc6a93b8fcc1c982503319f99a74b136848f9f2a9b`.

MSVC 19.44.35230 and the Windows 10.0.22621.0 SDK built 764 translation units and 25 precompiled header objects for each target. Both AMD64 links included 84 members from five source libraries and completed with zero unresolved symbols and no forced link. The images have large address awareness, ASLR, high-entropy virtual addresses and NX enabled. All 23 Win32 resources matched the reference. The Win32 import table changed, including removal of `psapi.dll`. No new middleware imports were needed.

The alternate profile uses standard implementations for timing, calendar conversion, machine information, pool memory, synchronization, threads and text. It disables the local updater. The binaries share 421 named or ordinal imports. The default uses 440 total and the alternative 426. The latter omits five Windows service-management calls. Its map contains the standard clock and thread-state symbols. Both maps still contain Windows display and DirectInput symbols. A relink attempt with the wrong profile stopped at the build marker check and left the verified image unchanged.

Every build emitted 31 warnings in the game unit logs. Counts include repeated diagnostics from headers.

| MSVC warning | Per build | Topic |
| --- | ---: | --- |
| C4584 | 15 | A base class occurs through more than one inheritance path |
| C4291 | 6 | Placement allocation without matching placement deletion |
| C4805 | 5 | Mixing Boolean and integer operands |
| C4244 | 3 | Potential loss during numeric conversion |
| C4834 | 2 | Ignored return values marked `nodiscard` |

Setup validated all six compiled files and twelve runtime dependencies. Check-only mode left the game directory unchanged. Staging rejected the original `bin_ship` name, an x86 DirectX runtime, a missing PhysX directory, an altered payload, a missing helper and a second deployment over an existing folder. The release archive contains the six compiled files, setup code, manifests and documentation. It has no retail executable, game data, SDKs or user profiles.

## Gameplay and save compatibility

We used Wine 11 with a virtual display, Mesa software rendering and a metered null audio output. This setup can detect nonzero PCM samples and compare images on screen. It cannot establish listening quality, native Windows frame rates or GPU performance. [Session details](gameplay.json) include executable hashes, completed saves and loads, audio meter counts, process exits, updater activity and property checks.

| Build and scene | What was observed |
| --- | --- |
| Default AMD64, Elven Ruins | Loaded a Win32 save, switched to Tamlen, opened his inventory, moved, quicksaved, moved again and restored the previous position. Switched to the tactical camera, paused and issued orders, defeated two giant spiders, spoke to Tamlen and saved again. |
| Win32 port | Loaded the AMD64 post-combat save with both spiders defeated, switched to Tamlen and moved. The input slot stayed unchanged. |
| Original PC game | Opened the same AMD64 save, moved to the roots by the stone wall, wrote a separate named slot and left the input slot unchanged. |
| Default AMD64, return test | Loaded the original game's new slot in isolation at the changed position. Switched to Tamlen and moved back toward the two defeated spiders. |
| Default AMD64, Forest Clearing | Loaded an outdoor save, exercised foliage, party selection, movement and tactical camera controls. The area wrote an autosave. |
| Alternative AMD64, both areas | Started from the same inputs. Switched characters, inspected equipment, made and restored a quicksave indoors. Checked an outdoor autosave, party movement, tactical view, quest and codex updates. |
| Default AMD64, copied preferences | A fresh profile selected Medium textures on this Medium-only install. A copied High preference stayed selected. Restore Defaults showed Medium. Cancel preserved High after exit. |

The game and all three helpers were present in both AMD64 gameplay configurations. Each of the eight sessions ended with a normal shutdown and no live game or helper process. Wine emitted one D3D9 `UNKNOWN_STATE(0)` diagnostic in each session, including the original game. The original made 21 attempts to reach the unavailable local updater. Each port session emitted one offline notice with no connection attempts.

Seven save samples passed independent Win32 and AMD64 property reads. The table reports the result shared by both probes.

| Save sample | File bytes | Property records | Reconstructed payload bytes |
| --- | ---: | ---: | ---: |
| Default AMD64, before combat | 337,572 | 106 | 652 |
| Default AMD64, after combat and dialogue | 341,460 | 108 | 668 |
| Original game, new slot after moving | 341,332 | 108 | 668 |
| Forest input | 198,620 | 67 | 380 |
| Default AMD64, forest autosave | 200,724 | 103 | 632 |
| Alternative AMD64, ruins quicksave | 337,636 | 106 | 652 |
| Alternative AMD64, forest autosave | 200,932 | 103 | 632 |

For each sample, the two probes reconstructed the same property payload, kept indexes, padding and guards intact and left the file unchanged. The probes examine selected actor records. They do not validate every byte of every game system. The gameplay test is a short base-campaign sample.

## Component and data tests

The [test summary](tests.json) and [test commands](../../tests/phase5/README.md) cover the following checks.

* All 16 Linux CTest cases passed with GCC 14.2 in release mode and with AddressSanitizer and UndefinedBehaviorSanitizer. Seven cases each passed 30 additional runs. SDL2 received a key press and release, pointer motion, a right click and a wheel step from an X11 test window. The full game still uses DirectInput.
* Both Windows targets passed the host, input, event, locking, text, file, updater and loopback tests under Wine. Each ran eight TCP and UDP tests with three transport lifetimes per run. These were local tests. External services and online play remain unverified.
* The engine probes passed 36 checks on AMD64 and 34 on Win32, including two real saves with 106 and 107 property records. The AMD64 graphics probe created DirectInput and a D3D9 device, checked its view matrix, cleared and read back 4,096 pixels, then presented the frame.
* Linux and both Windows targets compared 2,539,596,394 bytes in 41 archives with 64,802 entries. They also compared 385,692 bytes of GFF data, read a campaign header and a Win32 save and checked 81 settings and 102 bindings. The UTF-8 output for all 1,112,064 Unicode scalar values matched the Python reference.
* All three builds of the movie layout test returned the same 30 rectangles for fit and crop at 15 display sizes. A separate synthetic PyTorch test on a Tesla T4 checked 144,106,338 pixel centers. It reported zero coverage errors, zero boundary tie differences and a maximum channel error of 2.98 × 10⁻⁷. It received numeric rectangles and procedural test data only. The game ran locally under Wine.

The [dependency inventory](dependencies.json) records both revisions. The checks found direct uses of the selected Windows calls in 49 of 579 first-party implementation files before the changes and zero afterward. The scan counts listed source symbols and includes. Windows-specific code remains in the providers, renderer, entry point and helper transport.

## Middleware and remaining limits

The AMD64 process uses PhysX 2.8.4.6 and D3D9. Three Win32 helpers run the original game libraries for FMOD and Bink, Umbra, and SpeedTree. They still require a compatible local install. See the [comparison hashes](comparison.json), [physics and tree measurements](../providers/measurements.json) and [per-area results](../providers/areas.csv).

| Test | Observed result |
| --- | --- |
| Bink | Seven available clips produced 84 matching sampled rows. A 30-cycle run with 210 opens produced 2,520 matching frame records. |
| FMOD | 126 matching rows, including 87 events, 20 categories, three banks and seven speech checks. The comparison covers the selected operations and metadata. |
| Umbra | 12 matching frames, 237 instances, 55 queries and 55 results. |
| SpeedTree | 47 tree files, 611 forest instances and 24,396 batched level-of-detail queries. Six wind profiles produced 720 frames. All four direct and provider wind captures matched byte for byte. |
| PhysX geometry | The tests exercised 1,195 triangle mesh and 50 cloth records. The new measurements and area results matched the previous test reports byte for byte. |
| PhysX differences | Across 13 areas, 13,312 rays produced 7,644 hits. Distances changed for 1,280 rays, with a maximum delta of 0.000988. All 50 cloth samples differed in peak displacement over the simulation. The mean delta was 0.027756396, the maximum 0.24961519, and fixed anchors showed no drift. |

The test installation contains only part of the game. Four of the five core opening movies were available. The missing `game_introduction.bik` can leave narration over a black screen. Earlier new-game tests showed this in the original and the port. Escape reached character creation. This pass used existing saves, so complete intro playback remains unverified.

Full Windows hardware performance, longer campaigns, downloadable content, mods and online services still need testing. The Linux results cover components only. Further work remains on Windows windowing, D3D9, the helper transport and vendor-specific code. Keep the kit private and preserve original saves.
