# Using stock VitaCompanion over USB

[Owner instructions](Offline-USB.txt) · [Prior paired USB edition](USB.md) · [Evidence](../../../evidence/vita/trail-lab.md#stock-vitacompanion-113)

**[Verified on a physical Vita](../../../evidence/vita/trail-lab.md#physical-usb-results).**
This Windows x64 client drives
the released [VitaCompanion 1.13 user module](https://github.com/devnoname120/vitacompanion/releases/tag/1.13)
through its [published serial protocol](https://github.com/devnoname120/vitacompanion/blob/1.13/docs/usb.md).
The upstream release notes say USB serial was covered by host tests
and SDK builds, and the authors did not repeat a hardware cable test
for 1.13. Our separate test covered USB startup, two QA program changes
and a new batch delivered through the Windows PC's private rclone mount.
The original DAO USB client and DAO user module use a different, paired
protocol. They matched each other. Moving to the released user module
requires the new client as well. Never run both modules together.

## Decide whether the station can stay offline

The stock module has built-in FTP and command servers that start when the
Vita connects to Wi-Fi. Anyone with access could use capabilities beyond
the QA app. **Keep Vita Wi-Fi off while the stock plugin is enabled.**
This isolates those services. The owner reported a successful USB run
with Wi-Fi enabled. The Windows client has no network fallback to the Vita.
Use a dedicated physical device, a trusted PC and a private cable. The
PC can be online for the owner's private rclone mount. Closing the panel
leaves the plugin active. Stock VitaCompanion can keep the device awake
and it owns the USB port while active.

The wire is plaintext. The station label protects against card mix-ups.
A party with access to the serial port could impersonate either side.
The panel still checks publisher signatures, command lists and expiry on
the PC. It can only launch or quit `DAOQA0001`. A network drive cannot
supply a command, title, path or program for Windows to execute. These
limits apply to the panel. They do not restrict the services included
in the upstream plugin. Use the [paired edition](USB.md) for development
of a narrower, network-free module.

## Campaign data on an existing station

After the six startup checks, the Campaign panel reuses the original
Windows profile, two signed startup jobs, card marker and installed plugin.
Close the older panel and launch the extracted update under the same
account. No changes on the handheld are required. Keep the account,
mount, converted files and results private.

The publisher takes the output of the offline campaign converter. Run
the following outside version control with the existing private signing
key. The output directory must be new.

```sh
trail-release content -root "$CONVERTED" -out "$PRIVATE_BATCH" -key "$PUBLISHER" -ttl 48h
```

Publish the `.dqb` parts first and the signed `.dqi` descriptor last.
The release ID is the first 32 hex digits of the SHA-256 of the generated
index. Descriptors sign the resource and part sizes and hashes, issuance
and expiry using a separate signing domain. The panel checks the signature,
reassembles a bounded local copy and validates the file types and collision
pairs before any USB write. The maximum uncompressed batch is 512 MiB.
Reserve space for the batch on both devices before starting. There is
no free-space query on the stock serial interface.

Only an idle, identified QA station can receive a batch. Every converted
resource goes under `ux0:data/dao-area/qa-cache/` in a digest directory.
The six original scene files are outside this cache. The panel reads
back staged files before renaming them and refuses a conflicting file.
An interrupted batch can reuse verified files. The index commits last.
The PC saves a receipt with the release ID, platform, byte and file counts,
newly written count and timestamp. Receipt creation proves the transfer.
Running the actual campaign requires a separate signed QA job.

Campaign jobs wait for their own release receipt. Use `campaign-check ID`,
`campaign-tour ID PLAN` or `campaign-photo ID PLAN`. The plan uses the
same numeric fields and bounds as a scene tour. The check returns
sequence-numbered numeric observations. A photo contains private game
imagery. The tour includes the existing display interval distribution.
The panel never accepts a path or a Windows program from any of these
fields. The catalog is authenticated by the PC at transfer time. Local
files still depend on trusted physical storage and a private cable.

The cache keeps old groups for reuse and rollback. Pause the panel to
interrupt a copy. Retiring the station is described in
[the owner guide](Offline-USB.txt). Do not remove data in use.

## One-time migration

This kit is for a station that already passed the USB 2 area check.
It keeps the original Windows pairing, QA bubble, area packs and kernel
provider. A separate local profile is protected by Windows DPAPI.
Before writing, the panel checks the original drive pairing, six area
filenames and minimum sizes, and the staged provider against the
[release digest](USB.md#usb-provider-and-scope). It reads back the new
user module and a public card label in the existing QA directory. Files
that conflict are preserved. Only the owner can activate the module.
The expected SHA-256 for `vitacompanion.suprx` is

```text
88380752e712321000166c47a33d18dfadca68acf570a1443d996359b385a4a5
```

The owner retains a copy of the marker on the card and puts the same
filename in internal storage. The upstream [USB worker](https://github.com/devnoname120/vitacompanion/blob/1.13/src/usb.c)
checks for `ur0:tai/vitacompanion_usb.txt` and waits 15 seconds before
starting serial. Stock VitaCompanion does not use the old custom
`usb-enabled.txt` or write `link-state.txt`. No PC action enables a
plugin, changes an active configuration or installs a system driver.

The [taiHEN loader](https://github.com/yifanlu/taiHEN/blob/master/plugin.c)
tries its [primary and recovery paths](https://github.com/yifanlu/taiHEN/blob/master/plugin.h)
in that order. The PC checks only whether a regular `tai/config.txt`
entry exists on the selected card. It never opens that file. If the
entry is present or ambiguous, the panel warns the owner. A remap can
change the volume visible after boot. Leave both configurations alone
until the active one is known.

## Device checks and recovery

1. The Windows panel opens one present `054c:1338` serial interface. It
   checks the ping, exact version, USB auto-start status and card label
   before accessing QA files. It does not support a streaming plugin.
2. The panel compares installed SFO bytes to the QA metadata and checks
   the existing executable. The original signed image is pinned during
   packaging. For each new build, the panel verifies the whole signed
   job and executable and requires the in-app power policy.
3. Updates go to an incoming file. The panel reads back all the bytes,
   checks that the installed build is unchanged, keeps a verified previous
   copy during replacement and rechecks the installed image. After losing
   a reply the next attempt inspects the files again. Detached signatures
   stay on the PC after pruning old jobs so backups remain verifiable.
   The PC refuses an unknown title, program, backup or incoming image.
4. The app checks for external power or at least 50% battery at entry.
   Stock serial offers no power or foreground-app query. A transfer can
   therefore precede the power check. Close other titles first. The app
   stays alive for at least three seconds, outside measured work, because
   upstream can issue a second launch at 2.5 seconds. A local stop or low
   power sets the pause file. Resume requires the owner.
5. A durable run ID prevents a retry of a launch whose reply was lost.
   An unclaimed request has a 45-second grace period. Claimed work gets
   six minutes after launch while contact is available. Timeouts retain
   the last recorded progress. Recovery tests the last passing build.
   A failed recovery stops the queue. A disconnected or frozen device,
   a system prompt, or failed hardware can still require intervention.

The first waiting report may include `card_config` with one of `present`,
`absent` or `unknown`. The linked receipt records `vcusb`, `1.13`, card
match, title presence, area files and the application power policy. It
contains no battery value. A staged file, a waiting report, a linked
receipt or a host run alone cannot satisfy the physical acceptance check.
The first six tests must return verified `vita` results across two
distinct programs. A subsequent signed batch checks unattended delivery,
a second switch, a screenshot and a scored Denerim tour.

## Rehearse on Linux

Use [the ARM test prerequisites](README.md#test-the-vita-startup-path-under-qemu)
and [an isolated Wine prefix](USB.md#rehearse-without-hardware). Set
`VC_TREE` to a local source tree at tag `1.13` and `USER_MODULE` to the
official release file. Use fresh working paths outside git. No live
serial device, network listener, Drive account or release signing key
is required.

```sh
python3 -B "$LAB/tests/rehearse.py" --stock-tree "$VC_TREE" \
  --stock-module "$USER_MODULE" --box3d "$BOX3D" --packs "$PACKS" \
  --out "$WORK/vc-sim" --arm-shell "$ARM_TOOLCHAIN" \
  --arm-runtime "$ARM_LINUX_PREFIX" --qemu qemu-arm --rclone --long
WINEPREFIX="$WORK/test-wine" python3 -B "$LAB/tests/windows_usb.py" \
  --stock --root "$WORK/vc-sim" --out "$WORK/vc-session" \
  --packs "$PACKS" --wine "$(command -v wine)"
```

The [fixture](tests/stock/CMakeLists.txt) pins the upstream handler,
headers, command dispatcher, parser, version formatter and Python client
by hash. QEMU runs those sources using a simulated OS and provider. The
OS supplies simulated version fields and process launch/quit results.
The shell can create a launch note only. The test runner invokes a local
host program compiled separately from the received ARM bytes. The
Windows worker opens a private Wine pseudo-terminal. Neither test checks
the real console's loader, USB enumeration, storage permissions or GXM.

## Package and verify

Use the existing [publisher and VPK workflow](README.md#build-the-owner-kit)
with `-DDAO_AREA_QA_VCUSB=ON` for both QA builds. Use new build IDs,
the two preset files and the existing publisher. Provide the original
USB 2 signed baseline and corresponding `eboot.bin`. The packager
checks that these match, tests the migration and excludes the old
executable, provider, secrets and original assets from the output.

```sh
python3 -B "$LAB/package.py" --public publisher.pub --module "$USER_MODULE" \
  --usb-provider "$PROVIDER" --previous-job "$OLD_BASELINE" \
  --previous-eboot "$OLD_SELF" --monocypher "$MONO" \
  --baseline first/qa-*.daq --update second/qa-*.daq \
  --output DAO-Trail-Offline-USB-113.zip
./trail-results setup -vcusb -platform vita -pub "$(cat publisher.pub)" \
  -baseline first/qa-*.daq -update second/qa-*.daq -reports "$REPORTS"
```

The `lab,vcusb` build ignores older signed jobs that lack the app power
policy. Issue a fresh review and signature before sending any new build.
The `-usb` and `-vcusb` evidence checks are deliberately separate.
