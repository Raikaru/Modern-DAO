# DAO Trail Lab

The Lab updates one installed homebrew title for unattended tests on a
dedicated Vita. The device owner installs [the kit once](Start-Here.txt).
A developer can then submit a signed build and up to 32 test inputs in
one file. Windows verifies it, the handheld runs one test per launch and
the results return through the owner's private rclone mount.

The ordinary [DAO Trail](../area/README.md) and [DAO Physics](../README.md)
titles keep their existing behavior. `DAOQA0001` is the separate test title.
It reads the six installed `ux0:data/dao-area` files and can exercise real
Box3D and GXM code. A QA build is a benchmark program. It has no interactive
campaign, background file server or game assets.

[Validation notes](../../../evidence/vita/trail-lab.md) distinguish physical
runs, Linux tests, Wine and ARM emulation. The first transfer and a
diagnostic module replacement were verified on the device. The link
and unattended QA executable switch still require physical results.

## How an update runs

1. At setup the panel transfers the QA VPK, `trailcompanion.suprx` and a
   locally generated random pairing to `ux0:data/dao-trail-qa/` through
   VitaShell FTP. It reads back all three files. The owner installs the
   bubble and activates the user plugin under `*main` once. The installer
   never edits the shell configuration. Stop FTP after this one transfer.
2. On external power at the unlocked home screen, the module answers a
   paired status check. The panel runs the first local [batch](presets/baseline.txt)
   and sends the second [build and batch](presets/update-test.txt) through
   the normal deployment path. Six successful receipts across two different
   build IDs demonstrate an actual launch and replacement on that device.
3. The Windows panel polls the private folder for `qa-<job>.daq`. The
   acceptance window defaults to 48 hours and is capped at seven days.
   Two specific starter jobs are pinned into the panel for offline setup.
   A generic expired inbox file cannot start a new test. Once an admitted
   run has begun its result can still be collected after expiration.
4. Before a change the module checks external power, the installed title,
   its metadata, the area files and whether another application is running.
   It verifies the publisher signature and SHA-512 digest, skips identical
   content and otherwise checks a temporary copy before changing the
   executable. It keeps the previous file for interruption recovery.
   Before each launch it verifies the installed bytes again.
5. The app consumes one [local request](../area/README.md#offline-qa-title),
   executes the requested preset, publishes its result and completion record,
   and exits. The panel checks run ID, compiled build ID, platform, exact size
   and payload. A complete CSV with any `FAIL` row is a failed check. Only
   complete passing batches become the new recovery build.
6. The panel saves the active run before launch. After a connection loss
   or PC restart it tries to collect that same ID first. A missing launch
   record allows one retry with the same ID within 45 seconds. A completed
   request cannot be launched twice by retrying its acknowledgment.
7. An app exit without a receipt gets a 45-second grace period. A still
   running test has a six-minute budget. An unreachable shell can delay
   recovery until it answers. A failed candidate triggers restoration of
   the last verified build and a new `status` launch. A failed initial batch
   or recovery stops the queue for local review. A checkpoint records the
   last observed phase, area and percent. It cannot distinguish a crash,
   power loss or manual exit by itself.

**Owner control.** The foreground Windows panel can be minimized. Pause
stops dispatch and polling. Circle inside a QA run requests a persistent
local stop. Only an explicit local Resume clears that stop. The AC checkbox
refreshes the PC idle timer while the panel is enabled. No service or
scheduled task is installed. Wi-Fi, power, an unlocked device, a stable
private address, Windows sign-in and the mount must remain available.
A frozen shell, reboot, system confirmation, changed address or unavailable
mount can still require local intervention.

## Trust and scope

The user module adapts the lifecycle, network ownership, launch and power
handling of [VitaCompanion at 89f2f0f](https://github.com/devnoname120/vitacompanion/tree/89f2f0fbd31b7b60efd298a09b0c636a9716f5f6)
under its [MIT license](VitaCompanion-LICENSE). It replaces the upstream
command service with six typed operations. There is no general FTP server,
shell, configurable target, kernel plugin, button injection or remote
management of plugins, the operating system or other apps. This edition
does not use the stock wire protocol. Install only this edition for the Lab.

* The initial FTP transfer is plaintext. Use a trusted private LAN. Anyone
  who sees that transfer may obtain the device pairing. The Vita stores
  `pair.bin` locally. Windows protects its pairing with per-user DPAPI.
  Neither is distributed with the kit. Do not forward ports.
* Subsequent exchanges use TCP 32192 on a private IPv4 interface. The Windows
  client only contacts the selected address. Each endpoint contributes a
  random challenge. The record layer uses XChaCha20-Poly1305 with random
  nonces and binds the challenges, direction, record number and length.
  The device implementation uses [Monocypher 4.0.3](https://monocypher.org/download/).
  The Go side uses `golang.org/x/crypto`.
* The [publisher](../bridge/qapack/README.md) signs both the complete job
  and a separate certificate binding the build ID to the executable digest.
  The Windows verifier also checks the safe VitaSDK SELF profile, title,
  fixed VPK files, sizes and every command. The module verifies the native
  executable's certificate independently. Only the local panel converts
  the authenticated list to individual test requests.
* The publisher is trusted to approve native code. No archive inspection
  proves that a program is harmless. Protect the signing seed outside
  source control, kits, CI logs and synced folders. Review all source and
  build inputs. Use a separate disposable publisher for simulation.
* Each signed file carries a complete VPK for review and local recovery.
  Only the verified executable changes on the device. New title metadata,
  protocol versions, a replacement publisher, a new module, app resources
  or a different asset format may require a new installation. Keep the
  stable interface when iterating on engine code.

## Build and rehearse

Use Linux, Go 1.26 or newer, Python 3.9+, CMake 3.22+, Ninja, VitaSDK on
`PATH` with `VITASDK` set and a clean Box3D checkout at
`804557eb957ae77454c33f09b34a23bd4ffb0708`. Set `BOX3D` to that checkout
and `PACKS` to the private [converted areas](../convert/README.md). Use
absolute paths. The ordinary console helpers still use the Go 1.22 module.
The Lab uses a separate `lab.mod` and `lab.sum`.

From the project root, use a private directory outside all repositories
and cloud mounts. The CMake build pins the four Monocypher source hashes.

```sh
umask 077
ROOT="$PWD"
LAB="$ROOT/native/vita/companion"
BRIDGE="$ROOT/native/vita/bridge"
WORK="$HOME/.local/share/dao-trail"
mkdir -p "$WORK"
MONO="$WORK/monocypher"
git clone https://github.com/LoupVaillant/Monocypher.git "$MONO"
git -C "$MONO" checkout --detach ab2b16dd619ad5f6979a4fbe69cfa324a6fcc35f
python3 -B "$LAB/tests/rehearse.py" --box3d "$BOX3D" --monocypher "$MONO" \
  --packs "$PACKS" --out "$WORK/rehearsal" --long --rclone
```

The output path must be new. The last two flags add two 1,800-frame
walks, a continuous eight-test run and a local rclone round trip. The test adapter uses
an ephemeral loopback port, temporary files and launch markers. Tests
execute only the locally compiled Linux QA binaries. They never execute
received files. The two Linux simulations use a dry renderer. Nothing in
the rehearsal contacts a real Vita, publishes a job or logs into a drive.

## Build the owner kit

Use reviewed builds and a separate owner publisher. Reuse the existing
private publisher for all subsequent jobs. The first command group below
builds local tools and generates a publisher **once**. Keep a private
backup of the seed. Never send it to a handheld or package it.

```sh
cd "$BRIDGE"
mkdir -p "$WORK/jobs"
go build -trimpath -buildvcs=false -o "$WORK/trail-release" ./cmd/trail-release
go build -trimpath -buildvcs=false -tags lab -modfile=lab.mod -o "$WORK/trail-results" .
cd "$WORK"
./trail-release keygen -key publisher.seed > publisher.pub.new && mv publisher.pub.new publisher.pub
```

For a new build, change `BUILD` and the texture budget as needed. Use the
same format for all future candidates. Each build gets a fresh identity.

```sh
BUILD="$WORK/base"
BUDGET=8
BUILD_ID=$(python3 -c 'import secrets; print(secrets.token_hex(16))')
cmake -G Ninja -S "$ROOT/native/vita/area" -B "$BUILD" \
  -DCMAKE_BUILD_TYPE=Release -DDAO_BOX3D_ROOT="$BOX3D" \
  -DDAO_AREA_QA_BUILD="$BUILD_ID" -DDAO_AREA_TEXTURE_MIB="$BUDGET" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake"
cmake --build "$BUILD" --parallel 4
```

Repeat the build block starting with `BUILD="$WORK/probe"` and `BUDGET=4`.
The module and panel must have the same public key. The packaging tool
checks that pin in the module and the exact two startup command lists.
It creates a new archive, includes notices and verifies its contents.

```sh
cd "$WORK"
PUB=$(cat publisher.pub)
cmake -G Ninja -S "$LAB" -B module -DCMAKE_BUILD_TYPE=Release \
  -DMONOCYPHER_ROOT="$MONO" -DTRAIL_PUBLISHER="$PUB" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake"
cmake --build module --parallel 4
mkdir first second
./trail-release sign -key publisher.seed -vpk base/dao-qa.vpk \
  -commands "$LAB/presets/baseline.txt" -out first
./trail-release sign -key publisher.seed -vpk probe/dao-qa.vpk \
  -commands "$LAB/presets/update-test.txt" -out second
python3 -B "$LAB/package.py" --public publisher.pub --baseline first/qa-*.daq \
  --update second/qa-*.daq --module module/trailcompanion.suprx \
  --monocypher "$MONO" --output DAO-Trail-Lab.zip
```

## Submit changes and check results

Before publishing the first inbox test, check both startup jobs together.
Use the original local signed files in the `first` and `second` directories.
`REPORTS` is a private local copy of the setup receipts, summaries and
six result files from the bench folder.

```sh
./trail-results setup -pub "$PUB" -baseline first/qa-*.daq \
  -update second/qa-*.daq -reports "$REPORTS"
```

The checker verifies the staging and link receipts, distinct signed
executables, exact test lists, launch order and both sets of results.
It stops on a partial transfer, missing link, mismatched platform,
failed test or absent report. The default platform is `vita`. A Linux
simulation must explicitly select `-platform host`. Pass the appropriate
`-baseline-receipt` or `-update-receipt` if a local retry used a new ID.
An early link receipt can precede connecting power or installing the
application, so its flags record the initial state only. The timestamps
are from the same Windows clock. An adjustment backward can leave their
order uncertain and requires review.

For subsequent candidates, use the same title and safe profile.
A new Windows package is unnecessary for compatible changes.
For a repeatable first remote test use [the acceptance batch](presets/acceptance.txt).
It requests status, Elven Ruins physics, a Denerim photo and a one-minute
Denerim walk at 720×408. The app uses the existing installed scenes.

```sh
cd "$WORK"
./trail-release sign -key publisher.seed -vpk "$BUILD/dao-qa.vpk" \
  -commands "$LAB/presets/acceptance.txt" -out jobs -ttl 48h
```

Keep the original signed job locally. Record its printed `ID` and use
`JOB="$WORK/jobs/qa-$ID.daq"`. Verify with
`./trail-release verify -pub "$PUB" -job "$JOB"`. Put only that file in
the existing private bench folder. The panel ignores old text requests,
unknown names, incomplete syncs, invalid signatures and replayed job IDs.
An initial acceptance job can be queued in advance. The panel prioritizes
the local startup batches. Do not count the mere presence of a file as
receipt, launch or proof that the update worked. A pending inbox job must
still be valid when selected. If it expires, issue a fresh job after the
underlying connection problem is resolved. Only count commissioning when
the setup check passes separately.

Directory caching and write-back in rclone can delay visibility. Local
readback through a mount is distinct from remote receipt. Wait for all
listed result files, since a summary may synchronize first.

The first setup writes `qa-<id>-staged.json` and `qa-<id>-linked.json`.
Each job writes `qa-<id>-accepted.json`, `qa-result-<run>-<preset>.*` and
`qa-<id>-summary.json`. Private captures contain only the test scene.
Collect these into a local directory `REPORTS`. Verify them using the
previously issued local job, even if its dispatch window has now closed.

```sh
./trail-results -pub "$PUB" -job "$JOB" -id "$ID" -reports "$REPORTS" \
  -plans "$WORK/inputs-$ID"
python3 -B "$ROOT/native/vita/area/pace/report.py" --source vita \
  --packs "$PACKS" --requests "$WORK/inputs-$ID" "$REPORTS"/qa-result-*-tour.csv
```

Use one job per report directory for the scoring example. The optional
`-plans` output must be new. The checker defaults to `vita`. Use
`-platform host` for the Linux simulator and `--source desktop` for its
pace report. A local owner retry of a failed baseline gets a new receipt
ID. In that case set `-receipt` to the retry ID. A failed test exits
nonzero even after a successful restore. The checker binds the results to
the signed job and validates their internal consistency. Reports depend
on the integrity of the paired PC and private folder. They do not provide
independent hardware attestation.

## Diagnose the first link

The Windows status and the startup receipts distinguish three steps.

| Evidence | Established | Still to check |
| --- | --- | --- |
| `staged` | The PC read back the VPK, user module and pairing. Receipt delivery also exercises the private mount. | Active configuration, startup and the encrypted connection |
| `linked` | The module sent an authenticated status reply. | Power, title installation, area data and availability for launch |
| Two successful startup summaries | Both distinct executables answered in the expected order. | Delivery of an independently signed inbox job |

The first release displays a single waiting message for several connection
errors. The [owner-run Link Check](Link-Check.txt) tests the saved address.
An explicit refusal means the connection was rejected before setup could
finish. It does not establish whether the module loaded, or whether the
VPK, pairing, power or area data passed the later checks. If the same
address returns the expected module through VitaShell, check the active
`*main` configuration and the module's startup status first.

When the link fails the checker can ask the owner to enable VitaShell
FTP temporarily on the saved private address and port 1337. The first
step reads the installed DAO module and, when applicable, a short local
note. An unknown module stops the check. With the owner's consent it
also asks whether VitaShell can see `ux0:tai/config.txt` and
`ur0:tai/config.txt` using FTP `SIZE`. No configuration contents or
file lengths are saved. A result only describes FTP visibility.
A separate owner confirmation
is required before replacing the specific first release. No configuration,
game data, pairing, VPK or other application is read or written over FTP.
The checker copies the candidate to `trail-link.tmp`, verifies its bytes,
keeps the original as `trail-link-v1.bak` and verifies the final name.
An ambiguous rename result triggers a fresh read before deciding whether
to restore the verified backup. A lost connection during recovery may
require local review. This code is absent from the ordinary panel build.

The diagnostic module records a bounded, local `link-state.txt` in
`ux0:data/dao-trail-qa/`. Only changed stages and numeric results are
written, at most 40 successful writes per module start. The file can be
stale after an interruption, a write failure or the write limit. The
absence of a note alone does not prove a particular cause.

| Last stage | Meaning |
| --- | --- |
| `THREAD-CREATE`, `THREAD-START`, `THREAD` | Worker creation failed, startup failed, or the worker reached its first check |
| `PAIR-FILE`, `PAIR-READ` | The pairing was unavailable, had the wrong length or could not be read |
| `NETCTL`, `WIFI`, `IP-INFO`, `PRIVATE-LAN` | Waiting for shell networking, Wi-Fi or a usable private IPv4 address |
| `SOCKET`, `NONBLOCK`, `BIND`, `LISTEN`, `ACCEPT` | The listener did not open or encountered an error |
| `READY` | Listener opened. The PC has not yet confirmed the session. |
| `RANDOM`, `GREETING`, `RECORD` | The handshake or first protected record did not complete |
| `VERIFIED` | A paired request was received. Check the panel for the reply and any launch prerequisites. |

With the owner's permission the checker writes a small `qa-link-*.json`
to the existing private folder. The current version distinguishes an
inspection from an attempted update, describes the stage where an
update stopped and can name the visible volumes. It has no address,
file contents, identities or credential fields. The first checker only
reported `first` in several of these cases. A missing companion file,
declining the update and a failure before the swap could give the same
report. The Windows prompt defaults to **No**. An update is confirmed
only when the final readback succeeds. A diagnostic report is separate
from a linked receipt and can never count as a test result.

For a first-release installation, package the owner tool only from the
reviewed old and new modules with the same pinned publisher. The Windows
binary embeds the checked replacement through a temporary build overlay.
The packager checks the exact embedded bytes. Keep the
original ZIP available. Ordinary app changes do not use this tool.

```sh
python3 -B "$LAB/package.py" --public publisher.pub \
  --link-check-from "$OLD/trailcompanion.suprx" \
  --module module/trailcompanion.suprx --monocypher "$MONO" \
  --output DAO-Trail-Link-Check.zip
```

## Test the Vita startup path under QEMU

The default Linux adapter substitutes a listener for the entire shell.
For coverage of the Vita worker, use an ARMv7 hard-float Linux CMake
toolchain with `CMAKE_SYSTEM_PROCESSOR` set to `armv7`, a QEMU user-mode
runtime and the same VitaSDK headers used by the VPK build.

```sh
python3 -B "$LAB/tests/rehearse.py" --box3d "$BOX3D" --monocypher "$MONO" \
  --packs "$PACKS" --out "$WORK/arm-check" --rclone --long \
  --arm-shell "$ARM_TOOLCHAIN" --arm-runtime "$ARM_LINUX_PREFIX" \
  --qemu qemu-arm
```

This option compiles `module.c`, `commands.c`, `files.c` and the normal
protocol code for ARM Linux. [Test services](tests/arm_shell.c) supply
the SDK calls, the address is mapped to an ephemeral loopback socket and
the test harness still runs only locally compiled host QA builds. Simulated
startup and reconnects do not establish that firmware resolves a module's
imports, grants access to storage or launches the game.

### Run the Windows worker with the ARM simulator

On Linux, the following optional integration test uses a completed
`--arm-shell` rehearsal, a dedicated 64-bit Wine prefix and local rclone.
The Wine prefix must have its normal `Z:` mapping to the local filesystem.
Use disposable fixtures and keep them outside all repositories and
sync folders. The output must be a new directory.

```sh
WINEPREFIX="$WORK/test-wine" python3 -B "$LAB/tests/windows_arm.py" \
  --root "$WORK/arm-check" --out "$WORK/windows-session" \
  --packs "$PACKS" --wine "$(command -v wine)"
```

The harness compiles a Windows test executable with the same worker and
two real signed test packages. It generates a disposable pairing and uses
DPAPI under Wine in an isolated test directory. The ARM simulator first
opens an ephemeral loopback port and simulates losing Wi-Fi. The runner
waits for Windows to report a refused connection, then restores the
simulated network. It drops the link again after the first launch,
lets the test finish offline and waits for Windows to observe the
interruption. A successful run requires the same worker to recover,
collect the result without launching that request twice,
complete both built-in batches, accept another signed job delivered by
local rclone, and pass independent checks of every returned result.

The hardware address, the owner's publisher, the Windows panel's own
profile and the owner's drive do not participate. The fixture's pairing,
reports and local copies of the signed jobs are private test data.
