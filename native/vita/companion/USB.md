# DAO Trail USB

[Windows and Vita setup](USB-Start.txt) · [Hardware status](../PROGRESS.md) · [Validation](../../../evidence/vita/trail-lab.md)

This page covers the paired DAO user module. The [stock VitaCompanion
client](Stock-USB.md) uses the official user module, a separate Windows
profile and different USB messages. Use just one edition at a time.

The cable carries setup files, authenticated tests, compatible signed
updates and results between a dedicated homebrew Vita and a Windows
10/11 x64 PC. The PC needs the owner's existing rclone mount to exchange
jobs and reports with the developer. Only the PC uses the internet.
A local rehearsal uses private directories in place of remote storage.

## Two uses of the same cable

1. **Storage during setup.** Use VitaShell's USB drive mode to expose the
   storage that holds `ux0:`. Select its Windows drive letter explicitly.
   It must have `data` and either `app` or `user`. The panel checks the
   six converted area files in `data\dao-area` by name and minimum size.
   It never copies their contents. In a migration it also checks
   `data\dao-trail-qa\pair.bin` against the local Windows pairing and
   the user module against the reviewed release hashes. It stages the
   driver in that directory as an ordinary file. The owner enables it
   separately. Eject the drive safely and finish the one-time steps
   in [USB-Start.txt](USB-Start.txt).
2. **Serial during testing.** After restart the USB user module waits about
   15 seconds for the shell. It requests the stock CDC ACM interface only
   if the local enable marker and pairing exist. Windows binds its built-in
   serial driver. The panel finds the present dedicated interface, connects
   exclusively and checks a protected status reply. Tests reuse the
   [normal signed job workflow](README.md#how-a-paired-update-runs).
   The Vita needs no FTP, Sony Content Manager, assigned address or Wi-Fi.

The two modes cannot run together. Never expose a mounted card to Windows
while the module is updating a test. Keep the Vita on the unlocked home
screen, other applications closed, the panel active and rclone mounted.
A hard freeze, a boot prompt or sleep may require local intervention.
A connected cable does not guarantee that the Vita is charging. By design
the USB module accepts a new test on external power or a reported battery
level of 50–100%. A failed battery query cannot authorize a battery-only test.
The original Wi-Fi edition still requires external power.

### If VitaShell showed the other card

A Vita memory card and a microSD in SD2Vita may both contain `data` and
`app`. The first USB panel only verified files on the drive it was given.
If the files are missing on `ux0:`, keep the system configuration intact.
Change the storage exposed by **VitaShell → START → USB device**. Leave
YAMT mount settings alone. Choose **Check drive** in the updated panel
to pause polling, then enter the corrected drive letter and prepare it.
No profile reset, new pairing or reinstall of an existing QA bubble is
needed. The panel cannot see the Vita's mount table or differentiate two
identical copies. Confirm both `usb-enabled.txt` and
`vitacompanion_kernel.skprx` on the console in `ux0:data/dao-trail-qa/`
before enabling the driver.

The panel writes only within `data\dao-trail-qa` on the selected drive.
It preserves a matching pair and VPK, checks temporary copies before
rename and retains a verified old Wi-Fi module as `trail-wifi.bak`.
Unrecognized data at a managed name blocks the transfer. Windows stores
the separate USB pairing under per-user DPAPI, retaining the old profile.
Keep all copies of the pairing private, including a previously selected
card. Never put a pairing or signing seed in the synced folder.

### When the module leaves no note after a restart

First check the active configuration against the actual filenames in
VitaShell. Each entry belongs in exactly one section. A correct-looking
configuration does not prove that the shell loaded both modules.
The [upstream installation instructions](https://github.com/devnoname120/vitacompanion/tree/1.13)
place both modules on internal storage. For a station using a remapped
card, the owner can test that location without changing the storage
mapping or the Windows pairing.

1. Back up the active configuration. Confirm the USB driver already exists
   at `ur0:tai/vitacompanion_kernel.skprx`. Leave its `*KERNEL` entry alone.
2. Copy the verified USB build of `trailcompanion.suprx` from the setup
   directory into `ur0:tai/`. Preserve the copy on the card. Stop if an
   unfamiliar file already exists at the destination.
3. In `*main`, replace just the DAO user module path with
   `ur0:tai/trailcompanion.suprx`. Keep a single entry. Leave the pairing,
   enable marker, area files and QA app on `ux0:`.
4. Restart and unlock the Vita. Leave it on the home screen for one minute.
   If the panel still has no reply, check the note below in VitaShell.
   To undo this test, restore the previous DAO entry and restart.

This test separates early module location from the later data mount.
The code still requires the card to read the enable marker and pairing.
If the internal copy is active, a future change to the user module also
requires updating that copy locally. Normal signed QA app updates leave
the two modules alone.

## USB provider and scope

Use the unmodified `vitacompanion_kernel.skprx` from
[VitaCompanion 1.13](https://github.com/devnoname120/vitacompanion/releases/tag/1.13)
under its [MIT license](VitaCompanion-LICENSE). The packager and the
panel check its SHA-256 before use.

```text
d1f00fb63cb8879252dee67c14a8db9aaa59f00003d1c5d3150de52c2992d00e
```

This driver has **kernel privileges** and more functionality than the
DAO service uses. It may affect startup or conflict with another USB
provider. The owner decides whether to enable it and backs up the active
configuration first. The panel cannot edit that configuration, install
kernel components or administer other titles. Keep a recovery copy.
The USB module and the upstream user plugin must never run together.

[The published USB documentation](https://github.com/devnoname120/vitacompanion/blob/1.13/docs/usb.md)
describes the upstream service. This implementation uses its published
driver interface to start, stop, query, read and write USB. VitaSDK creates
the five user imports from [usb-imports.yml](usb-imports.yml). The user
module has no network imports or generic command or file service.
Only the dedicated serial function (`054c:1338`) is supported. Streaming
video and other composite USB services are outside this implementation.

The Windows program checks whole USB instance fields through SetupAPI.
It accepts a single present COM device interface, opens its device path
and rediscovers the interface after a failed exchange. Each direction has
its own overlapped event. A close cancels outstanding I/O and waits for
completion before freeing buffers. A request deadline bounds a stalled
read. An assigned COM number by itself cannot authorize a test.

### Framing

Each little-endian frame carries a 16-byte header.

| Offset | Bytes | Value |
| --- | ---: | --- |
| 0 | 4 | `DTU1` from PC or `DTR1` from Vita |
| 4 | 4 | Fresh nonzero session token echoed by the Vita |
| 8 | 4 | Request sequence beginning at zero |
| 12 | 2 | Begin (1), push (2), pull (3), acknowledgment (4), data (5) or closed (6) |
| 14 | 2 | Pushed, requested or returned byte count |

One host request is outstanding at a time. Each occupies 512 bytes with
zero padding. A push carries up to 496 bytes. The host can request up to
4,080 bytes. If a reply including its header would be an exact multiple
of 512 bytes, the Vita defers one payload byte to the next read so that
the last USB packet is short. Both sides handle
split reads. A new begin retires an incomplete exchange before accepting
another. The token and sequence only frame the byte stream. The existing
[authenticated records and publisher checks](README.md#trust-and-scope)
authorize the six fixed operations. Neither the signing protocol nor the
installed game data changes.

## Verify the link

The Windows panel distinguishes **CHECKING LINK**, **NO VITA REPLY**
and **VITA LINKED**. A local status file at
`ux0:data/dao-trail-qa/link-state.txt` starts with `DAO-USB-01`. It records
a short stage and a numeric result. Only 40 changes are saved per module
start. An absent or stale file cannot identify the cause of a startup failure.

Source builds after USB kit 2 also record three early stages. The two
original USB kits make their first normal enabled-state write only after
the provider returns. The early stages do not require a change to the
panel or to the USB protocol. A note can be stale after a restart.
Only interpret a stage as current if it was written during this boot.

| Evidence | What it tells you |
| --- | --- |
| `usb-staged` | The panel verified the selected drive. Check the active storage separately |
| `usb-area-checked` | The updated panel also checked the names and minimum sizes of all six area files on that volume |
| `usb-waiting-device` | No dedicated serial node at the time of that attempt. This is expected before the first restart |
| `usb-waiting-driver`, `-multiple` or `-busy` | An interface was unavailable, ambiguous or occupied. Check Windows Device Manager and close any competing serial client |
| `THREAD` on the Vita | The worker started and could write the local note. Startup includes a 15-second wait |
| `QUERY` on the Vita | The worker saw the enable marker and 32-byte pairing. It reached the initial driver state query |
| `STARTING` on the Vita | The driver reported inactive. The worker reached the initial start request |
| `PROVIDER`, `START` or `STOP` on the Vita | Driver ownership, initialization or release needs attention |
| `CABLE` or `READY` on the Vita | The driver is waiting for a host or has reported a connection |
| `VERIFIED` on the Vita | The module received a protected request |
| `usb-linked` | The PC received and authenticated the serial status reply. Check title, areas, power and test results separately |

The panel records each category of initial waiting state only once.
Historical waiting files can remain after a successful link. The reports
contain no COM paths, serial numbers, network addresses or pairings.
For a deployment first linked over USB, verify its startup sequence with
the developer's previously issued files and the current Linux checker.

```sh
./trail-results setup -usb -pub "$PUB" -baseline first/qa-*.daq \
  -update second/qa-*.daq -reports "$REPORTS"
```

This requires both the generic startup receipts and the USB staging
and link receipts for the same baseline. A previous Wi-Fi link or a
waiting note cannot pass this check. Verify all six results on two
distinct signed builds, then [check a separate inbox job](README.md#submit-changes-and-check-results).
The checker trusts the owner's PC and folder. It cannot attest to hardware.

## Build the USB kit

Follow the [build prerequisites](README.md#build-and-rehearse) and
[publisher and QA title build](README.md#build-the-owner-kit). Preserve
the original two signed starter jobs and the publisher when upgrading
an existing station. Keep all inputs outside this repository. Set
`PROVIDER` to the stock file above. For a migration, set `WIFI_FIRST`
and `WIFI_DIAGNOSTIC` to both reviewed earlier DAO user modules.

```sh
cd "$WORK"
PUB=$(cat publisher.pub)
cmake -G Ninja -S "$LAB" -B module-usb -DTRAIL_USB=ON \
  -DCMAKE_BUILD_TYPE=Release -DMONOCYPHER_ROOT="$MONO" \
  -DTRAIL_PUBLISHER="$PUB" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake"
cmake --build module-usb --parallel 4
python3 -B "$LAB/package.py" --public publisher.pub --baseline first/qa-*.daq \
  --update second/qa-*.daq --module module-usb/trailcompanion.suprx \
  --usb-provider "$PROVIDER" --wifi-first "$WIFI_FIRST" \
  --wifi-diagnostic "$WIFI_DIAGNOSTIC" --monocypher "$MONO" \
  --output DAO-Trail-USB.zip
```

For a fresh installation omit both Wi-Fi options. This disables migration
from earlier modules. The Windows build uses `-tags=lab,labusb`. The
archive contains the two signed jobs, USB module, unchanged provider,
panel, checksums, notices and owner guide. No game assets or credentials
belong in the archive. No binary inputs are committed here.

## Rehearse without hardware

Use [the ARM Linux test prerequisites](README.md#test-the-vita-startup-path-under-qemu)
and a private 64-bit Wine prefix initialized for testing, with the
normal `Z:` mapping and no `COM71`. Each output path must be new.

```sh
python3 -B "$LAB/tests/rehearse.py" --box3d "$BOX3D" --monocypher "$MONO" \
  --packs "$PACKS" --out "$WORK/usb-check" --rclone --long --usb \
  --arm-shell "$ARM_TOOLCHAIN" --arm-runtime "$ARM_LINUX_PREFIX" \
  --qemu qemu-arm
WINEPREFIX="$WORK/test-wine" python3 -B "$LAB/tests/windows_usb.py" \
  --root "$WORK/usb-check" --out "$WORK/usb-session" \
  --packs "$PACKS" --wine "$(command -v wine)"
```

The ARM Linux shim implements the public driver calls with two anonymous
pipes. The Windows worker opens a temporary pseudo-terminal in the test
prefix. A dropped reply forces the worker to reopen the connection after
a successful launch. The harness checks for duplicate launches and verifies
three batches through local rclone. The physical USB controller, Windows
driver binding, Vita firmware, GXM and power circuitry remain outside this
simulation. Discard the disposable issuer and fixtures when finished.
