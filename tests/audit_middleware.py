"""Read PE metadata on disk. The audit never loads game code or DLLs."""

from pathlib import Path
from collections import Counter
import argparse
import csv
import hashlib
import json
import pefile

FAMILIES = {
    "binkw32.dll": "Bink",
    "fmod_event.dll": "FMOD",
    "fmodex.dll": "FMOD",
    "nxcharacter.dll": "PhysX",
    "nxcooking.dll": "PhysX",
    "physxloader.dll": "PhysX",
    "speedtreert.dll": "SpeedTree",
    "umbra.dll": "Umbra",
}
GRAPHICS = {"d3d9.dll", "dinput8.dll", "d3dx9_36.dll"}
EXTRA = {"physxcore.dll", "physxdevice.dll", "msvcp71.dll", "msvcr71.dll"}


def symbol(s):
    return s.name.decode("ascii") if s.name else f"#{s.ordinal}"


def inspect(path):
    with pefile.PE(str(path), fast_load=True) as pe:
        pe.parse_data_directories(directories=[0, 1, 2, 13])
        v = (getattr(pe, "VS_FIXEDFILEINFO", None) or [None])[0]
        version = None
        if v:
            version = ".".join(
                str(n)
                for n in [
                    v.FileVersionMS >> 16,
                    v.FileVersionMS & 65535,
                    v.FileVersionLS >> 16,
                    v.FileVersionLS & 65535,
                ]
            )
        exports = set()
        if hasattr(pe, "DIRECTORY_ENTRY_EXPORT"):
            for entry in pe.DIRECTORY_ENTRY_EXPORT.symbols:
                exports.add(symbol(entry))
                exports.add(f"#{entry.ordinal}")

        def imports(directory):
            return {
                d.dll.decode("ascii").lower(): sorted(symbol(s) for s in d.imports)
                for d in getattr(pe, directory, [])
            }

        return dict(
            arch={0x14C: "x86", 0x8664: "AMD64"}.get(
                pe.FILE_HEADER.Machine, hex(pe.FILE_HEADER.Machine)
            ),
            version=version,
            sha256=hashlib.sha256(path.read_bytes()).hexdigest(),
            imports=imports("DIRECTORY_ENTRY_IMPORT"),
            delayed=imports("DIRECTORY_ENTRY_DELAY_IMPORT"),
            exports=exports,
        )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--retail", type=Path, required=True)
    p.add_argument("--built", type=Path, required=True)
    p.add_argument("--bin-dir", type=Path, required=True)
    p.add_argument("--d3dx64", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True)
    args = p.parse_args()
    base = inspect(args.retail)
    built = inspect(args.built)
    dx = inspect(args.d3dx64)
    if base["arch"] != "x86" or built["arch"] != "x86" or dx["arch"] != "AMD64":
        raise SystemExit("Expected two x86 executables and an AMD64 D3DX runtime")
    paths = {
        d.name.lower(): d
        for d in args.bin_dir.iterdir()
        if d.is_file() and d.suffix.lower() == ".dll"
    }
    images = {
        k: inspect(v) for k, v in paths.items() if k in set(FAMILIES) | GRAPHICS | EXTRA
    }
    rows = []
    failures = []
    table = []
    for name in sorted(base["imports"].keys() | built["imports"].keys()):
        retail = base["imports"].get(name, [])
        actual = built["imports"].get(name, [])
        lib = images.get(name)
        names_match = retail == actual
        if name in FAMILIES or name in GRAPHICS:
            if not names_match:
                failures.append(name + " import set changed")
        if name in FAMILIES and not lib:
            failures.append(name + " not supplied")
        missing = set(actual) - lib["exports"] if lib else None
        if missing:
            failures.append(name + " missing " + str(sorted(missing)))
        rows.append(
            [
                name,
                FAMILIES.get(name, "DirectX" if name in GRAPHICS else "Windows"),
                len(retail),
                len(actual),
                names_match,
                lib["arch"] if lib else "",
                (lib["version"] or "") if lib else "",
                len(missing) if lib else "",
            ]
        )
        if name in FAMILIES or name in GRAPHICS:
            table.extend([[name, s] for s in actual])
    missing_dx = sorted(set(built["imports"]["d3dx9_36.dll"]) - dx["exports"])
    if missing_dx:
        failures.append("D3DX missing " + str(missing_dx))
    groups = Counter()
    for name, family in FAMILIES.items():
        groups[family] += len(built["imports"].get(name, []))

    def summary(img):
        return {k: img[k] for k in ("arch", "version", "sha256")} | {
            t: {n: len(a) for n, a in img[t].items()} for t in ("imports", "delayed")
        }

    report = {
        "retail": summary(base),
        "built": summary(built),
        "direct_middleware": dict(groups),
        "middleware_imports": sum(groups.values()),
        "vendor_dlls": len(FAMILIES),
        "local_dlls": {n: summary(images[n]) for n in sorted(images)},
        "amd64_d3dx": summary(dx),
        "missing_d3dx_exports": missing_dx,
        "errors": failures,
    }
    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "middleware.json").write_text(json.dumps(report, indent=2) + "\n")
    for path, header, data in [
        (
            "imports.csv",
            [
                "dll",
                "family",
                "retail_imports",
                "built_imports",
                "same_names",
                "local_arch",
                "local_version",
                "missing_local_exports",
            ],
            rows,
        ),
        ("x86-api.csv", ["dll", "symbol"], table),
    ]:
        with (args.out / path).open("w", encoding="utf8", newline="") as out:
            w = csv.writer(out)
            w.writerow(header)
            w.writerows(data)
    print("Direct middleware imports", dict(groups), "total", sum(groups.values()))
    print("D3DX AMD64 missing exports", missing_dx)
    if failures:
        raise SystemExit(str(failures))


if __name__ == "__main__":
    main()
