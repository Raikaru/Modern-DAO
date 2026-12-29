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

## Owner installation and open hardware checks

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
No Lab benchmark or unattended QA executable update is counted at this point.

The latest [physical DAO Trail measurements](trail-101.md) are from the
1.01 interactive title. They establish the installed data and earlier
benchmark workflow. They do not validate the Lab.

For the first physical run, require both startup reports with platform
`vita`, the expected build IDs and digests, six validated results and
distinct executable identities. A separate signed
[acceptance job](../../native/vita/companion/presets/acceptance.txt)
was queued through the private folder after rehearsal. The uploaded bytes
matched the local file. Execution is still pending.
Verify a second switch, actual on-device
captures, Denerim timing rows and power behavior. A host or emulator
report cannot satisfy this gate. A paired machine must still be trusted
to provide genuine results.

The user module depends on shell access to the test title, installed
metadata matching the VPK, a working link and adequate power. USB uses
the stock VitaCompanion 1.13 provider and the separate DAO user module.
Firmware-specific behavior for shell launch, app exit,
suspend, storage permissions and crash dialogs remains unmeasured.
Rollback needs the shell and the link to stay responsive. A console
freeze or interactive system prompt can require the owner.
