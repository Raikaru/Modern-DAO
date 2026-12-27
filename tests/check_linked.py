"""Check a staged game against the MSVC link, the import manifest and private DLLs.

Uses PE metadata only. Does not launch an executable or load a DLL.
"""
import argparse
import csv
import hashlib
import json
from collections import defaultdict
from pathlib import Path
import sys

import pefile
from audit_middleware import inspect

ROOT = Path(__file__).resolve().parents[1]
GAME = "DAOrigins64.exe"
ADAPTERS = {"dao-media64.dll": {"FMOD", "Bink"}, "dao-visibility64.dll": {"Umbra"}}
PHYSX = {"physxloader.dll": "physxloader64.dll", "nxcooking.dll": "physxcooking64.dll",
         "nxcharacter.dll": "nxcharacter64.dll"}
WORKERS = {
    "dao-media-x86.exe": {"binkw32.dll", "fmodex.dll", "fmod_event.dll"},
    "dao-visibility-x86.exe": {"umbra.dll"},
    "dao-speedtree-x86.exe": {"speedtreert.dll"},
}
# The x64 process owns Umbra user data, and SpeedTree uses worker-local
# allocation and virtual destruction. These are absent from the PE imports.
LOCAL = {
    "umbra.dll": {"?getUserPointer@ReferenceCount@Umbra@@QBEPAXXZ"},
    "speedtreert.dll": {"??3CSpeedTreeRT@@SAXPAX@Z", "??1CSpeedTreeRT@@UAE@XZ",
                        "?SetAllocator@CSpeedTreeRT@@SAXPAVCSpeedTreeAllocator@@@Z"},
}


def check(condition, what):
    if not condition:
        raise ValueError(what)


def equal(actual, expected, label):
    a, b = set(actual), set(expected)
    check(a == b, f"{label} differs. Missing {sorted(b-a)}, extra {sorted(a-b)}")


def audit(engine, stage):
    output = engine / "out"
    summary = json.loads((output / "link-summary.json").read_text(encoding="utf8"))
    check(summary["architecture"] == "AMD64" and summary["link_exit"] == 0
          and summary["distinct_symbols"] == 0 and not summary["other_link_errors"]
          and not summary["groups"], "Link did not succeed cleanly")
    check(summary["game_units"] == 764 and summary["pch_objects"] == 25
          and len(summary["archive_members"]) == 5 and sum(summary["archive_members"].values()) == 84,
          "Unexpected compilation plan")
    flags = (output / "link64.rsp").read_text(encoding="utf8").upper()
    check("/FORCE" not in flags and "-FORCE" not in flags, "Forced link")
    with (output / "unresolved.csv").open(encoding="utf-8-sig", newline="") as f:
        check(len(list(csv.reader(f))) == 1, "Expected header only in unresolved.csv")
    expected = json.loads((ROOT / "evidence/linked/dependencies.json").read_text(encoding="utf8"))
    images = {name: "AMD64" for name in [GAME, *ADAPTERS]}
    images.update({name: "x86" for name in WORKERS})
    digests = {}
    for key, arch in [("x86", "x86"), ("x64", "AMD64")]:
        digests.update(expected[key])
        images.update({name: arch for name in expected[key]})
    check(len(images) == 18, "Expected six new and twelve existing files")
    with (ROOT / "evidence/amd64-api.csv").open(encoding="utf-8-sig", newline="") as f:
        api = list(csv.DictReader(f))
    check(len(api) == 197, "Wrong AMD64 API table")
    by_family, x86, physx = defaultdict(set), defaultdict(set), defaultdict(set)
    for r in api:
        dll = r["original_dll"].lower()
        by_family[r["family"]].add(r["amd64_symbol"])
        if dll in PHYSX:
            physx[PHYSX[dll]].add(r["amd64_symbol"])
        else:
            x86[dll].add(r["x86_import"])
    inspected = {}
    for name, arch in images.items():
        entry = inspect(stage / name)
        check(entry["arch"] == arch, f"Machine mismatch in {name}")
        if name in digests:
            check(entry["sha256"] == digests[name], f"Unexpected version of {name}")
        inspected[name.lower()] = entry
    main = inspected[GAME.lower()]
    check(main["sha256"] == hashlib.sha256((output / GAME).read_bytes()).hexdigest(),
          "Staged game differs from the link output")
    with pefile.PE(str(stage / GAME), fast_load=True) as pe:
        check(pe.OPTIONAL_HEADER.Magic == 0x20b, "Expected PE32+")
        check(pe.FILE_HEADER.Characteristics & 0x20, "Large-address awareness is disabled")
        check(pe.OPTIONAL_HEADER.DllCharacteristics & 0x160 == 0x160,
              "Expected NX, ASLR and high entropy VA")
    edge_counts = {}
    for name in [GAME, *ADAPTERS, *WORKERS]:
        src = inspected[name.lower()]
        check(not src["delayed"], f"Unexpected delay imports in {name}")
        deps = src["imports"]
        if src["arch"] == "AMD64":
            check(not set(deps).intersection(x86.keys() | PHYSX.keys()),
                  f"Win32 import in {name}")
        local = set(deps).intersection(inspected)
        if name == GAME:
            equal(local, [*ADAPTERS, *physx, "d3dx9_36.dll"], name)
        else:
            equal(local, WORKERS.get(name, set()), name)
        for dll in sorted(local):
            target = inspected[dll]
            check(target["arch"] == src["arch"], f"Wrong machine for {name} -> {dll}")
            symbols = set(deps[dll])
            missing = symbols - target["exports"]
            check(not missing, f"Unresolved {name} -> {dll} imports {sorted(missing)}")
            if dll in ADAPTERS:
                names = set().union(*(by_family[family] for family in ADAPTERS[dll]))
                equal(symbols, names, dll + " imports")
                equal((s for s in target["exports"] if not s.startswith("#")), names, dll + " exports")
            elif dll in x86:
                equal(symbols, x86[dll] - LOCAL.get(dll, set()), dll)
            elif dll in physx:
                equal(symbols, physx[dll], dll)
            edge_counts.setdefault(name, {})[dll] = len(symbols)
    return {
        "format": "PE32+", "machine": "AMD64", "large_address_aware": True,
        "aslr": True, "high_entropy_va": True, "nx": True, "forced": False,
        "link": summary, "matched_imports": edge_counts,
        "resolved_by_adapter": {k:len(by_family[k]) for k in ("FMOD", "Umbra", "Bink")},
        "verified_private_files": len(digests),
        "built_sha256": {n: inspected[n.lower()]["sha256"] for n in [GAME, *ADAPTERS, *WORKERS]},
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--stage", type=Path, required=True, help="Folder created by stage64.py")
    args = parser.parse_args()
    try:
        print(json.dumps(audit(args.engine, args.stage), indent=2))
    except (OSError, KeyError, ValueError, pefile.PEFormatError) as exc:
        sys.exit(str(exc))
