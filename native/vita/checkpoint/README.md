# Local campaign replay checkpoints

A DVJ1 checkpoint records the initial simulation seed, campaign content ID,
replay revision, final character draft (absent for an imported start), and
the inputs used to reach a committed game state. Resuming requires the same
content and deterministic simulation. This is a local Vita checkpoint format.
It does not write retail PC saves. Keep the journal in application-private
storage, outside test reports and synchronized folders.

## Recording and restoring

1. Create a `Journal` at campaign start. Record each fixed step, pause,
   menu key, and directly invoked use or attack in dispatch order. An input
   that already causes an action needs only its original event.
2. After a pending area finishes, append the area ID, outcome and state
   digest. Save at a committed boundary with the final digest.
3. Read the slot using the expected `Identity`. Create a fresh campaign and
   submit the recorded draft through its normal creation path if present.
   Use `Cursor` to replay every event. Wait for each transition to finish,
   compare its outcome and digest and check direct action returns.
4. Compare the final state with `Saved::finalStamp` before accepting the
   restored campaign. Retain the loaded journal to append further inputs.
   Bump the identity revision when simulation or digest semantics change.

All fields use little-endian encodings. A 512-byte header holds the identity,
draft, generation, counts and final digest. The event stream stores changes
to the exact 32-bit float representation and runs of repeated controls.
A CRC32 covers the header and stream. This detects accidental damage. It
provides no authentication. Recording grows in 4 KiB pages, up to one million
ticks or 4 MiB per file. Reaching either limit raises an exception on the
first excess append and blocks saving that incomplete recording. The last
saved generation remains available.

Slots 0–7 support one writer each. A save writes and flushes a temporary
file, reads it back, then publishes it as the inactive generation. A reader
ignores abandoned temporary files and chooses the highest intact generation.
An incompatible newest generation reports a mismatch. A caller can request
the previous generation explicitly when its identity matches. Device and
permission errors propagate to the caller.

## Standalone tests

Run from this directory.

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

These tests replay a deterministic scripted model and exercise malformed
records, interrupted saves, rollback, input precision, limits and slot
isolation. Live campaign replay and power loss on physical storage require
separate integration checks.

## Content and simulation checks

The adventure layer calls `identify(files,revision)` once when opening a
content set. QA builds reuse the validated release ID with no additional
file reads. Standalone builds enumerate the converter output and sort its
logical names. Four CRC32 values cover the following groups.

* The start manifest, both talk tables and all supported rule files
* Area records and optional actor template sidecars
* Scene meshes and animation data, including appearance packs
* Collision and optional placeable data

File names, lengths and complete file contents contribute to the check.
Copies in other directories produce the same ID. Save slots and reports
are ignored. The scan reads at most one 32 KiB block at a time plus a
bounded list of up to 4,096 file names. A fingerprint checks compatibility
and does not authenticate files. Changing data under a running session
requires reopening the content set.

`snapshot(session)` checks a committed playable area, including inventory,
script variables, plots, actor properties, actions and queues, combat and
projectile state, simulation random streams, travel, conversation, menu
selection and fixed-step positions. It omits rendered poses, texture cache
state, GPU work, elapsed wall time and diagnostic counters. It samples
public scene endpoints. Private movement history and simulation internals
are recreated by replay. A digest alone cannot reconstruct a session.

The host identity test runs without assets. Pass a private campaign directory
to time the standalone scan. The adventure snapshot test uses a private new
or imported campaign to compare identical inputs with and without drawing.
