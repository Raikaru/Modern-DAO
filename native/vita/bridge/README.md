# Standalone Windows companion for DAO Physics

For unattended native build changes and automatic relaunch, use
[DAO Trail Lab](../companion/README.md). Its Windows x64 panel uses
the owner's rclone mount and a dedicated VitaCompanion user module.
The [USB edition](../companion/USB.md) uses VitaShell storage during
setup and the console's dedicated serial interface for all test traffic.
Use the panel's **Check drive** option if the selected VitaShell volume
does not match the storage containing the DAO files.
An existing USB 2 station can also test the [stock VitaCompanion
client](../companion/Stock-USB.md) on a dedicated offline Vita. Keep
Vita Wi-Fi off while the stock user module is active.
The instructions below cover the older interactive console helpers.

This small console application uses only the Go standard library. It runs
in the foreground on the PC, connects to the owner-specified VitaShell
address and saves validated test reports to a private synchronized folder.
See [Start-Here.txt](Start-Here.txt) for operation and limits.

## Build

Use Go 1.22 or newer. From this directory run `go test ./...`. Compute the
SHA-256 of the finished version 1.01 VPK, then include its lowercase hex
digest in the executable. For example, from a Linux development machine

```sh
digest=$(sha256sum dao-physics.vpk | cut -d' ' -f1)
GOOS=windows GOARCH=amd64 CGO_ENABLED=0 go build -trimpath -buildvcs=false \
  -ldflags "-X main.packageDigest=$digest" -o Vita-Link.exe .
```

Copy that VPK and the companion into the same local directory. The
digest detects a mismatched package and transfer errors. It cannot
authenticate a download. Both pieces are unsigned development builds.

On a Linux host, compile without the target overrides for the local
simulator. The helper accepts IPv4 loopback for this purpose and requires
`host` CSVs on that address. Private LAN reports must say `vita`.
No configuration, IP address, device identifier or pairing secret is
written to the sync folder. Requests describe presets, never files to
transfer. The device program never connects to Google Drive.

## DAO Trail

Use [Trail-Start.txt](Trail-Start.txt) with the [separate exploration
VPK](../area/README.md). The same source also builds this version of
the Windows companion. In the bridge directory set `VPK` to the
absolute path of the finished `dao-area.vpk`, and set `GO_LICENSE`
to the Go distribution's LICENSE. Build only one mode per executable.

```sh
go test ./...
go vet ./...
digest=$(sha256sum "$VPK" | cut -d' ' -f1)
GOOS=windows GOARCH=amd64 CGO_ENABLED=0 go build -trimpath -buildvcs=false \
  -ldflags "-X main.areaDigest=$digest" -o Vita-Link.exe .
python3 -B ../area/package.py "$VPK" Vita-Link.exe "$GO_LICENSE" Trail.zip
```

By default the kit contains no original game assets. After extraction
use the [local converter](../convert/README.md) to populate `data`.
For a private handoff only, `--private-data "$PACKS"` can include the
owner's six converted files. Never distribute a populated kit publicly.

The dedicated folder is `ux0:data/dao-area`. Every session uses a fresh
single-use pairing transferred over local VitaShell FTP. A full install
verifies the VPK, three pairs and pairing file on readback. A later
`LINK` run transfers only a new pairing for the same installed build.
The helper writes `area-online` and `area-closed` markers. Each request is a
small text file named `area-request-<id>-<preset>.txt`. For a fixed test,
write one line containing `DAOV1 <id> <preset>`. Use a different 32-character
lowercase hex ID for each request. Folder readers can see the ID. The PC
adds the separate local pairing only when sending the request to the Vita.

Release 1.00 accepts `status`, and the combinations of `forest`, `ruins`
or `denerim` with `-physics`, `-render` or `-shot`. Captures are generated
in-app and converted to PNG on the PC. The PC checks ID, platform,
workload order, matrix size and schema before publishing each response.
Failed correctness rows are preserved. A test that throws on the device
may return a failure marker with stage 7 for physics, 8 for render or 9
for capture. No remote request can install software, change clocks, read
other files or modify the game's saves. Keep the foreground app and PC
helper open until finished, then press Circle. The session is limited to
32 jobs or two hours.

Version 1.01 keeps those requests and adds `-walk` and `-pace` for
all three areas. Use a 1.01 helper and VPK together. The former captures
the scene after 25 forward ticks. The latter collects [display timing,
movement, streaming and clocks](../area/README.md#benchmark-definitions)
for a one-minute walk. The helper keeps failed timing rows for inspection.
It leaves any earlier completed requests in the folder alone. The area
files remain on the PC and Vita. The helper never copies them to the
shared request folder.

### Preparing a batch without changing the app

The developer-side [batch tool](../area/pace/recordings.py) needs only
Python 3.8 or newer. The Windows companion and the Vita do not require
Python. A batch is a text file with one preset per line, optionally
followed by numeric recording fields for 1.02. For instance a 1.01
recheck could contain the following lines.

```text
status
forest-walk
ruins-pace
denerim-physics
```

From the bridge directory, prepare up to 32 requests locally.

```sh
python3 -B ../area/pace/recordings.py --build 1.01 recheck.txt new-batch
```

The tool validates the entire input before writing anything. It creates
a fresh directory and new IDs without pairing or using the network.
Only the generated text requests belong in the private link folder.
Keep a copy for scoring. The companion skips completed IDs. A slow
sync provider can deliver files out of order, so avoid depending on
the previous scene or camera. Every test loads a new scene.

The same installed build can accept new batches during a foreground
link within its time and request limits. Native code updates still need
owner installation. Starting a new session requires a fresh local
pairing. This workflow automates test selection and collection once
connected. It cannot relaunch the app or recover a disconnected device.

### Optional tours and photos in 1.02

The 1.02 helper also accepts the 1.03 VPK. All 16 fixed requests remain
available. For a custom walk, append `-tour` or `-photo` to one of
`forest`, `ruins` or `denerim`. A tour plays 60 warm-up frames, then
repeats the sequence for 1,800 measured frames at the chosen rate.
A photo plays it once and returns a 960×544 in-app image, including
when the world renders at a reduced resolution.

For example, save the following as
`area-request-0123456789abcdef0123456789abcdef-denerim-tour.txt`.
Use a fresh ID in both places for each run.

```text
DAOV1 0123456789abcdef0123456789abcdef denerim-tour 960 8 1 1 12 60,0,600,0,0,0 60,0,-600,0,0,0 30,0,0,500,0,0 30,0,0,-500,0,0
```

The line must be ASCII, under 1,536 bytes including a single final LF.
Use single spaces, no carriage return or byte order mark. After the
preset, enter five unsigned decimal settings in this order.

| Setting | Accepted values |
| --- | --- |
| World width | 960, 720 or 480 pixels, with heights 544, 408 or 272 |
| Texture pool | 0 loads all textures, or use 4, 8, 12 or 16 MiB |
| Kernel | 0 selects scalar, 1 selects automatic |
| Cadence | In 1.03 use 0 for one refresh per frame or 1 for two. On 1.02 both target 30 Hz and 1 adds display pacing |
| Actor limit | 0 plays solo, 1–12 caps companions or residents available in the pack |

Follow the settings with 1–32 space-separated segments in the form
`ticks,right,forward,lookX,lookY,zoom`. Each segment lasts 1–1,800 ticks.
The sum must be at most 1,800. A 1.03 one-refresh tour plays only the
first 900 simulation ticks. Use `recordings.py --build 1.03` to flag
longer plans before dispatch. The five signed axes range from −1,000 to
1,000 in thousandths of full input. Use canonical decimal integers without
leading zeros, plus signs or negative zero. No other inputs are accepted.

Results use `area-result-<id>-<preset>.csv` for tours and
`area-result-<id>-<preset>.png` for photos. A tour CSV has a warm-up row,
ten 180-frame blocks and a total. The helper checks the plan settings,
revision 102 and `plan_crc` on every row. The checksum is unsigned decimal
IEEE CRC-32 over the exact plan from the first width digit through the
last axis, excluding the final LF. It identifies a recording across runs.
The extra telemetry covers visible residents, their draw calls and pose
updates, and the number of contact shadows drawn. The host dry run uses
the scalar kernel and may report zero texture budget.

### Integration check

For a Linux integration check, install pyftpdlib, build the
[area host](../area/README.md#build-and-test-on-a-pc), set `HOST` to
that executable and use the same VPK and digest as above.

```sh
go build -trimpath -buildvcs=false -ldflags "-X main.areaDigest=$digest" -o Vita-Link .
python3 -B ../tests/area_bridge.py ./Vita-Link "$HOST" "$VPK" "$PACKS"
```

The loopback test checks staging, readback, fixed presets, custom
recordings, mock images and paced CSV validation. Allow six minutes for
the five real-time walks. To check the original 16 presets against a
1.01 helper, host and VPK, append `--build 1.01`. Reports are tagged
`host` and contain no Vita timing data.
