# Standalone Windows companion for DAO Physics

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
small text file named `area-request-<id>-<preset>.txt` containing one line
`DAOV1 <id> <preset>`. Use a different 32-character lowercase hex ID
for each request. This ID is public to the private folder's readers and
is independent of the local pairing.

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

For a Linux integration check, install pyftpdlib, build the
[area host](../area/README.md#build-and-test-on-a-pc), set `HOST` to
that executable and use the same VPK and digest as above.

```sh
go build -trimpath -buildvcs=false -ldflags "-X main.areaDigest=$digest" -o Vita-Link .
python3 -B ../tests/area_bridge.py ./Vita-Link "$HOST" "$VPK" "$PACKS"
```

The loopback test checks staging, readback, all sixteen presets, six
mock images and paced CSV validation. Allow at least three minutes for
the real-time walks. Reports are tagged `host` and contain no Vita timing
data.
