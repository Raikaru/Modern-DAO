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
