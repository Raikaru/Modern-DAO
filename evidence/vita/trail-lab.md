# DAO Trail Lab validation

[Installation and source instructions](../../native/vita/companion/README.md) · [USB setup and tests](../../native/vita/companion/USB.md)

The Windows x64 kit contains an installable QA VPK inside the signed
baseline, a second signed QA build and a separate VitaCompanion user
module. The starting VPK uses an 8 MiB texture pool and the second uses
4 MiB. Each has its own compiled build identity. Both are uncompressed
VitaSDK SELF applications inside ordinary VPK archives. They include the
same 15 non-executable package files.

## What was verified

| Environment | Exercise | Result |
| --- | --- | --- |
| VitaSDK cross compilation | Two QA apps, standard interactive build and user module | Both QA builds pass the publisher's exact metadata, archive and SELF checks. The module links with no undefined symbols |
| Linux x86-64 | Each QA configuration with private area files, including collision, SIMD, animation and rendering tests | 18 of 18 CTests passed in each build |
| Linux x86-64, packaged jobs | Two launch sequences, one intervening executable replacement, two physics CSVs and two 960×544 captures | All six requests passed. The harness verified the exact installed ARM bytes and ran only its separately compiled Linux QA executables |
| Linux x86-64, unattended polling loop | Both local batches plus a third job arriving after commissioning | Eight runs, two executable changes and three verified summaries under the Go race detector. The test supplied only the simulated OS launch and arrival of a signed file |
| Linux x86-64, area variants | Repeat the same signed pair using historical area packs, the Windows 1.01 converter output and a denser Denerim set | Six successful requests per set. The scene data stayed outside the application packages |
| QEMU user mode, Cortex-A9 | ARMv7 Linux builds of the companion adapter and both QA programs with the release jobs | Six successful requests through the Go client. This simulates ARM/Linux userspace with a dry renderer |
| Windows x64 build under Wine | Run the extracted EXE, panel states, setup and shutdown behavior | Startup and close passed. Paired panel interactions used dummy actions. The pairing store passed a DPAPI round trip, replacement and corruption test |
| Windows x64 worker under Wine and simulated ARM shell in QEMU | Start with the connection refused, restore simulated Wi-Fi, lose it again while the first test finishes, then submit a third signed batch through local rclone | The same worker recovered twice without a restart or duplicate launch. Eight launches, two changes of executable and three summaries passed independent checks. The ARM adapter requested local Linux test launches. No Vita firmware or physical device participated |
| Simulated VitaShell FTP | Stage the three expected files with readback and repeat with an altered readback | Successful round trip and rejection of the altered transfer on Linux and Wine |
| Simulated VitaShell FTP, first-link checker | Two rename reply formats, corrupt data, rename failure, interrupted connection, lost acknowledgment, foreign module, existing backup, changed module, unverified candidate, unavailable file metadata, denied upload and failed readback | All 13 scenarios passed on Linux and in the Windows build under Wine. The first version was preserved or restored after simulated failure. Lost acknowledgment of a completed switch kept the verified new copy |
| Link Check 2, local testing | Six combinations of configuration visibility, missing files and invalid FTP responses. Build the self-contained Windows program twice. | Only filename metadata was requested. The ZIPs matched byte for byte. The packager verified the embedded module and both module hashes. No owner pairing was used in these tests |
| Confirmation dialog under Wine | Run the real Windows prompt with both approved module files, an empty pairing and mock storage. Exercise Yes, the default No and a follow-up read of a simulated startup note. | No left the first copy untouched. Yes changed exactly the test module and preserved the backup. The next check only read the startup note. The earlier helper returned the same first-version label for No and for a missing local file. Neither case identifies what happened on the owner's PC |
| Offline setup verifier | Validate the two signed jobs and all six simulated results, then remove or alter parts of the evidence | Accepted the complete host run only with an explicit host selection. Rejected swapped or repeated jobs, missing or incomplete link receipts, impossible timing and missing results. The physical staging receipt matched the signed baseline, with the link receipt still pending |
| QEMU user mode, Cortex-A9, simulated Vita services | Compile the actual connection worker against VitaSDK declarations. Exercise startup failures, storage readiness, network service delays, Wi-Fi loss and reconnect, two forms of nonblocking I/O and partial records | Four consecutive startup test passes. Retried after the network and pairing became available. Rejected a non-private peer and refused to exchange records without available randomness. Shut down the worker cleanly |
| QEMU user mode, Cortex-A9, simulated services and both ARM Linux QA applications | Two timed 1,800-frame walks, complete polling run, rclone round trip and restart recovery | Eight launches, two executable changes and three valid summaries during uninterrupted polling. Separately verified the Denerim acceptance preset with the pace scorer. The ARM Linux builds used dry rendering. Elapsed emulator time is unsuitable for hardware frame rate estimates |
| Local rclone backends | Copy a signed job in, copy the summary, CSV and image out and verify hashes | Passed using private local directories. The owner's first setup receipt separately reached the private Drive folder through the actual Windows mount |
| Linux timed runs | Execute a 1,800-frame Denerim recording and the acceptance preset list | Validation passed. The acceptance run reconstructed its signed inputs for the existing pace scorer |
| Exact release jobs, Linux host simulator | Place the signed four-test follow-up in the simulated inbox before either startup batch | The two starter batches ran first. The four tests then passed with the reviewed baseline executable. The test uses only locally built host programs and cannot establish a hardware result |
| Windows and Linux builds | Go tests and vet, Linux race detector, AddressSanitizer and UndefinedBehaviorSanitizer on the C adapter | Checked paths passed. The race and sanitizer checks cover local tests only |
| Distribution | Rebuild the Windows bundle from the same approved inputs | Identical ZIP bytes. Both embedded job signatures and the module pin verified. No private keys or converted areas in the archive |

Host captures are synthetic software test images. No frame rate, thermal
reading or GXM rendering conclusion follows from these runs.

## USB validation

| Environment | Observation | Limit |
| --- | --- | --- |
| VitaSDK cross build | The USB user module linked with five public provider imports, no unresolved symbols and no Vita network imports. The two release ZIP builds with identical inputs were byte-identical | The hardware must resolve the imports and start the module |
| Linux and Windows x64 under Wine | The 18 USB tests covered interface selection, deadlines, cancellation, split messages, bad replies, retries, card identity, migration, conflicts, interrupted writes and readback | Device enumeration on a real Windows installation remains separate |
| Extracted Windows application under Wine, two mock cards | The original panel accepted a second Vita-like drive with no DAO packs. The revised panel refused that drive, allowed a new selection in the same process and verified the paired card. The original pairing, VPK and a backup of the Wi-Fi module all matched | Windows can verify the selected volume. Only the Vita can show which storage is active as `ux0:` |
| ARM Linux under QEMU, simulated USB provider | Tested a busy or unavailable provider, a failed start and stop, disabled state, disconnect, wrong pairing, partial records and interrupted deployment. A 49% reading and a failed battery query both blocked new work on battery. A 50% reading allowed it | Provider and power responses were simulated. No measured battery endurance |
| ARM Linux under QEMU, delayed card | In four runs with the Go race detector the worker started before the QA directory existed. It retried after the directory became available, waited for a pairing and then completed a protected status exchange | This exercises a running worker. It cannot establish whether the console loads the user module early enough |
| ARM Linux under QEMU, startup checkpoints | Four repeated tests held the warmup, first state query and first start call separately. Each time the expected local note was visible and the protected check passed after release | These changes are in source builds after USB kit 2. The hold points exist only in the simulated provider and OS |
| Windows x64 worker under Wine, simulated ARM shell, release jobs | The test started without a serial interface, attached a pseudo-terminal and dropped a reply after launch. The worker reopened the port, completed the two starter batches and the queued four-test job. All ten launch records, two executable changes and three summaries passed. The Denerim recording passed the desktop pace checker | A host test program ran instead of each received ARM executable. The in-process panel did not enumerate physical hardware |
| Offline setup verifier | The USB check required the serial status receipt, drive receipt and correct platform. Tests removed required files and supplied mismatched transport, power and platform records. The verifier also rejected an older Wi-Fi reply when USB was required | Receipts depend on a trusted paired PC |

The original panel reported a successful drive readback on the owner's PC.
The console still showed only old files on the active volume. The evidence
is consistent with two separate storage volumes. The revised panel
subsequently returned a distinct `usb-area-checked` receipt through the
owner's rclone mount. It verified the prior station identity, checked
the names and minimum sizes of the six area files and read back the
staged USB files. Neither check can read the console's mount table.
The initial `usb-waiting-device` observation identifies a moment when
Windows saw no dedicated serial interface. It can predate enabling the
driver and does not diagnose a driver failure.

The owner saw the staged driver on the active card. The USB panel
continued waiting and there was no startup note, including after the
[internal storage check](../../native/vita/companion/USB.md#when-the-module-leaves-no-note-after-a-restart).
Both internal module filenames and rounded sizes matched the kit.
File presence alone cannot establish whether either module was loaded.
In kits 1 and 2 a stalled first provider call could also leave no note.
The new checkpoints distinguish those stages when the worker can write.

## Stock VitaCompanion 1.13

The [offline station](../../native/vita/companion/Stock-USB.md) uses
the upstream user module and a separate Windows client. The following
table covers development checks. Hardware results follow separately.
The earlier FTP check saw only the internal configuration.
The name of a configuration on a mounted card cannot establish which
configuration the console actually loaded.

| Environment | Observation | Remaining gap |
| --- | --- | --- |
| VitaSDK and Linux | Built both signed QA programs with the in-app power policy. Each corresponding host configuration passed 17 CTests. Fresh fixtures with the optional checks enabled passed 18 of 18 each | Battery readings and shell scheduling are unmeasured |
| ARM Linux under QEMU, anonymous pipes | Upstream USB loop with the original Python client and the Go client. Both passed ten transfer lengths in each direction, including 512, 5120, 61440 and 65536 bytes. The harness also uses the upstream dispatcher, parser and version formatter | USB controller, serial driver, version fields and application services are simulated |
| Windows x64 under Wine | All 20 tests of card selection, name-only checks, staging, DPAPI, USB interfaces, framing, partial I/O, deadlines and cancellation passed. Two builds of the owner ZIP with the same inputs were byte-identical | The package is private and has no automatic activation path |
| Windows x64 UI under Wine | Rejected the wrong volume, verified two files on the selected test volume and preserved the original pairing, driver and user module. A second configuration triggered an advisory without reading the contents. Pausing and reopening worked | Windows DPAPI and USB storage on real hardware still require confirmation |
| Windows worker under Wine and ARM USB loop | Started from the previous signed QA image, installed the first build, changed builds twice more, dropped the first launch reply and reopened a simulated COM port. Ten distinct tests across three batches returned three verified summaries. The Denerim recording passed the desktop scorer | The local runner executed host programs compiled separately. It did not boot a Vita, enumerate a real port or execute received ARM code |
| Go race detector, ARM USB loop and rclone local backend | Tested crash recovery, a hang, failed rollback, invalid jobs, owner stop, detached backup verification, exact metadata, refused rename and mid-swap recovery. The timed polling run returned eight tests and three summaries | No real cloud mount or cable was involved |
| Offline verifier | Rejected missing setup evidence, an altered capture, unsupported versions, inconsistent battery or station flags, swapped protocols and host reports presented for a physical run. Retested the original paired USB 2 workflow under Wine with all ten launches | Trust still depends on the owner's PC and private mount |

A clean rehearsal exposed an early timeout in the simulated provider.
Its 60 ms shutdown poll could end a transfer even though the upstream
worker allowed five seconds. A 200 ms gap reproduced the defect. The
fixture now uses a monotonic deadline from the caller. Four consecutive
delayed-transfer tests and six queue recovery runs passed. This correction
does not explain the missing serial response on physical hardware.

## Physical USB results

The Windows panel verified the selected volume and existing area files.
It then reported the stock 1.13 serial interface, matching station,
installed QA title and app-side power check. The offline verifier
checked the signed jobs, executable identities, test order, platform
and result bytes. The last four tests were sent to the private rclone
inbox after the first two jobs completed. No new installation was needed.

| Job | QA executable | Results on one physical Vita |
| --- | --- | --- |
| First local batch | A | Status, Forest Clearing physics and a walk capture passed |
| Second local batch | B | Status, Denerim Market physics and an Elven Ruins walk capture passed |
| [Remote batch](../../native/vita/companion/presets/acceptance.txt) | A | Status, Elven Ruins physics, a Denerim capture and a Denerim tour passed |

The three 960×544 captures were inspected privately. Both outdoor party
members were visible in the forest and ruins. The market had the player
alone. The last job proves inbox delivery and a return to a previously
verified executable. A new program built after setup is a separate test.

### Physics

The [physics checker](../../native/vita/area/report.py) validated 60 rows
from the installed collision packs. Each area ran motion and mixed
workloads at 1, 4, 16, 32 and 64 controllers with both scalar and NEON
kernels. All 30 pairs had identical quantized motion and ray digests.
The table shows one NEON mixed run of 96 ticks per cell. The p99 here
is the slowest tick. Use the [repeated interactive baseline](trail-101.md)
for comparisons across runs.

| Area | 4 controllers mean / p99 ms | 16 controllers mean / p99 ms |
| --- | ---: | ---: |
| Forest Clearing | 2.647 / 3.318 | 6.441 / 7.605 |
| Elven Ruins | 2.403 / 3.040 | 4.842 / 6.180 |
| Denerim Market | 2.868 / 3.654 | 6.932 / 8.510 |

### Presentation

The [pace checker](../../native/vita/area/pace/report.py) matched the
issued input recording and installed Denerim packs. The 720×408 world
and native HUD ran for 60 warm-up and 1,800 scored frames under the
two-refresh policy. All measured frames produced display callbacks.
Over 3,600 refreshes the mean was 29.970 FPS, 1% low 29.919 FPS, p99
33.416 ms and worst 33.456 ms. The player travelled 68.337 units.
There were no dropped callback records or excess refreshes.

Mean simulation was 3.673 ms, preparation 1.490 ms, submission 2.707 ms
and renderer wait 8.886 ms. Mean callback readiness took 18.837 ms
after submission and includes queueing. It is not a GPU timer.
The 8 MiB pool saw 533 promotions and 532 evictions. Observed CPU,
GPU, bus and crossbar clocks were 333, 111, 222 and 111 MHz.
Battery temperature across physics and the walk was about 30 °C.
These measurements describe a scripted area walk, without campaign AI.

### Limits

Both USB kits use the same stock kernel provider. The successful one
changed the user module, its startup marker and the matching client.
The failure of the earlier module remains unexplained. A missing
`link-state.txt` is expected with the stock user module. The owner
reported Wi-Fi was enabled during the USB test. Keep it off to isolate
the stock network services. The serial wire is plaintext, and the
reports rely on a trusted PC and private mount. The link receipt alone
cannot establish the power state or independently attest hardware.

## Fault handling

The integration tests used an ephemeral IPv4 loopback listener for Wi-Fi
or local pipes for USB, and separate temporary directories for simulated
storage and the inbox.
They covered the following cases.

* Wrong pairing, unexpected title metadata, changed executable signature,
  mixed-up build and platform, unreadable or missing area files, another
  app running and battery-only operation.
* Truncated upload before staging completion and an interruption between
  device renames. The previous executable survived and the next valid
  transaction restored it.
* Lost launch acknowledgment, fresh panel state from disk and duplicate
  job file. The simulator observed one launch per run ID.
* A missing folder marker while a job ran, later restoration of the mount,
  a partially visible file, a delayed upload and a conflicting output.
* A launch failure, app exit without a completion receipt, last checkpoint,
  six-minute timeout, successful rollback with a fresh status response and
  an intentionally failed recovery that halted dispatch. Deadline tests
  advanced the test clock.
* A failed CSV row, short writes and Circle-equivalent cancellation.
  Failed data remained available. Only a local resume cleared the stop.
* Rejection of changed report contents, missing rows, unexpected file
  names, out-of-window jobs and mislabelled host results.

## Earlier paired installation and open hardware checks

The Windows panel staged and read back the three files through VitaShell
on a physical console. The private folder received the expected staging
receipt. After the owner restarted, the panel was still waiting for its
first authenticated response. The owner-run checker recorded a connection
refusal and matched the original module bytes through VitaShell at the
saved address. The next checker verified a diagnostic user-module
replacement on the device. Of the two standard configuration paths, only
`ur0:tai/config.txt` was visible to VitaShell FTP. No configuration
contents were requested. File visibility does not prove which file was
loaded. The refusal was observed before replacement. Module startup and
the network listener still require a fresh result.
These observations apply only to the paired Wi-Fi edition. The
separate stock USB runs above establish launch and normal-exit behavior.
Neither the earlier interactive title nor the simulation tests count
toward hardware acceptance for the Lab.

The paired user module depends on shell access to the test title, installed
metadata matching the VPK, a working link and adequate power. Paired USB uses
the stock VitaCompanion 1.13 provider and the separate DAO user module.
Recovery from low power, suspend, a mid-transfer disconnect or a crash
dialog is still unverified on the physical device.
Rollback needs the shell and the link to stay responsive. A console
freeze or interactive system prompt can require the owner.
