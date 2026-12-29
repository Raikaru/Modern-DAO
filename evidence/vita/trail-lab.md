# DAO Trail Lab validation

[Installation and source instructions](../../native/vita/companion/README.md)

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

## Fault handling

The integration tests used an ephemeral IPv4 loopback listener and
separate temporary directories for simulated storage and the inbox.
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
metadata matching the VPK, a working private Wi-Fi link and available
external power. Firmware-specific behavior for shell launch, app exit,
suspend, storage permissions and crash dialogs remains unmeasured.
Rollback needs the shell and the link to stay responsive. A console
freeze or interactive system prompt can require the owner.
