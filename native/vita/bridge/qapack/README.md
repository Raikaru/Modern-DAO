# Offline DAO Trail QA publisher

Use a trusted POSIX machine with Go 1.22 or newer. Keep the working directory
outside repositories and synchronized folders, on a filesystem enforcing Unix
permissions. Build from `native/vita/bridge`. The tool uses the Go standard
library and has no network, device or installation commands.

```sh
umask 077
private="$HOME/.local/share/dao-trail-publisher"
mkdir -p "$private/jobs"
go test ./qapack ./cmd/trail-release
go build -trimpath -buildvcs=false -o "$private/trail-release" ./cmd/trail-release
cd "$private"
```

## One-time publisher setup

```sh
./trail-release keygen -key publisher.key
```

Record the printed 64-character public key and pin it in the manager and
handheld verifier through a trusted channel. Keep `publisher.key` and its
private backup offline. It contains the raw 32-byte Ed25519 seed with mode
`0600`. The generator refuses to overwrite it. Never put this file in a kit,
source tree, shared folder or job. Anyone holding the seed can sign builds.

## Prepare and check a job

Only sign a locally built, reviewed `dao-qa.vpk`. Use a fresh nonzero
32-character lowercase hex build ID for each build. The package must use
the safe, uncompressed VitaSDK application profile, title `DAO Trail QA`,
ID `DAOQA0001` and APP_VER `01.00`. All 14 graphics and notice entries must
match Trail 1.02 exactly. Keep game files, saves and private paths out of
the build. Structural checks and checks for known data markers cannot
establish what arbitrary program code does.

Set `VPK` to that build's absolute path and `PUB` to the trusted public key.
Prepare 1 to 32 ordered commands, one per line, with no blank lines. For
example, to request a status check followed by a Denerim timing run, use

```sh
printf '%s\n' status denerim-pace > batch.txt
./trail-release sign -key publisher.key -vpk "$VPK" -commands batch.txt -out jobs
```

The tool verifies both signatures and writes one new `qa-<id>.daq` in
the existing output directory. The default validity is 48 hours from
issue. Use `-ttl 12h` for a shorter job. The maximum is 168 hours. Keep
clocks synchronized. Set `JOB` to the printed filename, then verify locally.

```sh
./trail-release verify -pub "$PUB" -job "jobs/$JOB"
```

The signed job contains the exact VPK and command list in cleartext.
Commands allow lowercase ASCII letters, digits, single spaces, commas
and hyphens, up to 1,461 bytes per row. The manager must also validate
each command with `trailCommand` and check the signed filename before use.

## Verification boundary

- `Open` enforces an 8 MiB limit and verifies the publisher's Ed25519
  signature over every preceding byte before parsing the job or archive.
  It enforces `issued <= now < expires` in Unix seconds.
- `OpenCached` permits an expired, previously accepted local job only for
  rollback. Supply the accepted ID from trusted manager state. Never use
  it on incoming jobs or derive the accepted ID from a filename.
- `RunID(i)` is the first 16 bytes of SHA-256 of `DAOQA1-RUN`, NUL,
  the 32 ASCII job ID characters and a single zero-based index byte,
  encoded in lowercase hex. Retries keep the same IDs.
- The detached 64-byte Ed25519 signature covers exactly 108 bytes.
  Concatenate `DAOQA1-SELF`, NUL, the 32 ASCII build ID characters and
  the raw 64-byte SHA-512 digest of `eboot.bin`.

For an integration test, run the following from `native/vita/bridge` with
the trusted VPK path set. Tests use disposable keys.

```sh
DAO_QA_TEST_VPK="$VPK" go test -count=1 ./qapack ./cmd/trail-release
```
