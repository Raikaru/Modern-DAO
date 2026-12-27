"""Compare compiler choice, per-source flags and precompiled-header bindings."""

import hashlib
import json
from pathlib import Path


def fingerprint(units, pchs):
    # VC8 is sensitive to the compiler generation and debug flags of a PCH.
    # Use slash-normalized names so the same plan hashes on Windows and Linux.
    def entries(tasks):
        return sorted(
            (
                str(source).replace(chr(92), "/"),
                compiler,
                flags,
                [option.replace(chr(92), "/") for option in extra],
            )
            for source, compiler, flags, extra, _output in tasks
        )

    canonical = json.dumps([entries(units), entries(pchs)], separators=(",", ":"))
    return hashlib.sha256(canonical.encode("utf-8")).hexdigest()


def check_plan(units, pchs):
    config = Path(__file__).resolve().parents[1] / "reference-plan.json"
    expected = json.loads(config.read_text(encoding="utf-8"))
    actual = fingerprint(units, pchs)
    if actual != expected["settings_sha256"]:
        raise SystemExit(
            "The compilation plan changed. Check the source flags, PCHs, "
            "RTM markers and dev/debug-info-buckets.tsv against the pinned tree. "
            "The generated build-plan.json contains the per-file settings."
        )
    print(
        "Verified inherited flag groups and PCH assignments for",
        len(units),
        "units.",
        flush=True,
    )
