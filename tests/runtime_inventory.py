"""Inventory local runtime candidates and loose media counts without loading a DLL.

Run after map_api.py. No asset contents are read. A native architecture and
matching exports are minimum requirements, not a verification of the ABI.
"""

import argparse
from collections import Counter, defaultdict
import csv
import json
from pathlib import Path
import re
from audit_middleware import FAMILIES, inspect


def scan_content(game):
    counts = Counter()
    sizes = Counter()
    projects = set()
    banks = set()
    extensions = (".fev", ".fsb", ".bik", ".spt", ".erf", ".rim")
    for directory in ("data", "packages", "modules"):
        root = game / directory
        if not root.is_dir():
            continue
        for f in root.rglob("*"):
            ext = f.suffix.lower()
            if ext not in extensions or not f.is_file():
                continue
            counts[ext] += 1
            sizes[ext] += f.stat().st_size
            if ext in (".fev", ".fsb"):
                key = f.relative_to(game).with_suffix("").as_posix().lower()
                (projects if ext == ".fev" else banks).add(key)
    return {
        "loose_files": {e: {"count": counts[e], "bytes": sizes[e]} for e in extensions},
        "same_path_and_stem_fev_fsb_pairs": len(projects & banks),
        "scope": "File metadata under data, packages and modules. Does not inspect archives.",
    }


def required_exports(api):
    required = defaultdict(set)
    with api.open(encoding="utf8", newline="") as f:
        for r in csv.DictReader(f):
            required[r["original_dll"]].add(r["amd64_symbol"])
    if set(required) != set(FAMILIES):
        raise ValueError("Expected the original middleware map from map_api.py")
    return required


def role(dll):
    # Recognize common 32/64 suffix spellings. A name is only a search hint.
    name = dll.stem.lower()
    if name in ("bink2w64", "binkw64"):
        return "binkw32.dll"
    return re.sub(r"[_-]?(?:x64|64)$", "", name) + ".dll"


def scan_dlls(roots, required):
    runtime = set(required) | {"physxcore.dll", "physxdevice.dll", "physxcooking.dll"}
    records = []
    seen = set()
    for label, folder in enumerate(roots):
        if not folder.is_dir():
            raise ValueError(f"Directory missing: {folder}")
        for dll in sorted(folder.rglob("*")):
            if dll.suffix.lower() != ".dll" or role(dll) not in runtime:
                continue
            if not dll.is_file() or dll.resolve() in seen:
                continue
            seen.add(dll.resolve())
            original = role(dll)
            info = inspect(dll)
            expected = required.get(original, set())
            found = len(info["exports"] & expected)
            records.append({
                "root_index": label,
                "file": dll.relative_to(folder).as_posix(),
                "role": original,
                "architecture": info["arch"],
                "version": info["version"],
                "exports_required": len(expected) or None,
                "named_exports_found": found if expected else None,
                "candidate_by_name_and_machine": (
                    info["arch"] == "AMD64" and found == len(expected)
                    if expected else None
                ),
                "vendor_imports": {
                    module: len(imports) for module, imports in info["imports"].items()
                    if role(Path(module)) in runtime
                },
                "delay_imports": {k: len(v) for k, v in info["delayed"].items()},
            })
    return records


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--map", type=Path, required=True, help="amd64-api.csv")
    p.add_argument("--game", type=Path, required=True, help="Parent of bin_ship")
    p.add_argument("--extra", type=Path, action="append", default=[])
    p.add_argument("--out", type=Path, required=True)
    args = p.parse_args()
    required = required_exports(args.map)
    records = scan_dlls([args.game / "bin_ship"] + args.extra, required)
    candidates = {r["role"] for r in records if r["candidate_by_name_and_machine"]}
    result = {
        "scope": "Root 0 is bin_ship. Extra roots follow in argument order. "
                 "Only common file name variants are checked. No DLLs are loaded.",
        "content": scan_content(args.game),
        "runtime_files": records,
        "without_named_amd64_candidate": sorted(required.keys() - candidates),
    }
    args.out.parent.mkdir(exist_ok=True, parents=True)
    args.out.write_text(json.dumps(result, indent=2) + "\n", encoding="utf8")
    print("Local DLLs by machine", dict(Counter(r["architecture"] for r in records)))
    print("Direct vendor DLLs without a viable named candidate", len(required) - len(candidates))
    print("Paired loose FEV/FSB names", result["content"]["same_path_and_stem_fev_fsb_pairs"])


if __name__ == "__main__":
    main()
