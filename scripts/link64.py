"""Perform a real AMD64 link and keep the unresolved symbol list for porting."""

import argparse
from collections import Counter
import csv
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

from host import BUILD, X64, tool_command, as_include

SYSTEM = """kernel32 user32 gdi32 advapi32 shell32 ole32 oleaut32 winmm ws2_32
wsock32 version dbghelp d3d9 dinput8 dxguid shlwapi winhttp wininet setupapi
imm32 comctl32 netapi32 psapi""".split()


def machine(b):
    if len(b) < 8:
        raise ValueError("Invalid COFF header")
    return struct.unpack_from("<H", b, 6 if b[:4] == b"\0\0\xff\xff" else 0)[0]


def verify_coff(path):
    with path.open("rb") as f:
        start = f.read(8)
        if start != b"!<arch>\n":
            if machine(start) != 0x8664:
                raise ValueError("Expected AMD64 object: " + str(path))
            return 1
        members = 0
        while True:
            h = f.read(60)
            if not h:
                break
            if len(h) != 60 or h[58:] != b"`\n":
                raise ValueError("Malformed library: " + str(path))
            n = int(h[48:58])
            data = f.read(n)
            if n % 2:
                f.read(1)
            if h[:16].strip() in (b"/", b"//", b"/SYM64/"):
                continue
            if machine(data) != 0x8664:
                raise ValueError("Non-AMD64 library member: " + str(path))
            members += 1
        if not members:
            raise ValueError("Empty library: " + str(path))
        return members


def group(symbol):
    for label, pattern in [
        ("Bink", r"Bink"),
        ("SpeedTree", r"SpeedTree|CSpeedWind"),
        ("Umbra", r"Umbra"),
        ("FMOD", r"FMOD"),
        ("PhysX", r"\bNx[A-Z]|_Nx[A-Z]|PhysX|NXU::|@Nx[A-Z]"),
        ("DirectX", r"D3DX|Direct3D|DirectInput"),
    ]:
        if re.search(pattern, symbol):
            return label
    return "Unclassified"


def diagnose(log, out, counts, returncode):
    unresolved = {}
    other = set()
    for line in log.splitlines():
        m = re.search(
            r"error LNK(2001|2019): unresolved external symbol (.*?)(?: referenced in function |$)",
            line,
        )
        if m:
            symbol = m[2].strip()
            key = re.sub(r"^__imp_", "", symbol)
            unresolved.setdefault(key, (group(symbol), symbol, line.split(" : ")[0]))
        elif "error LNK" in line and "LNK1120" not in line:
            other.add(line.strip())
    rows = sorted(unresolved.values())
    # Cross-check the parser against the count emitted by the Microsoft linker.
    count = re.search(r"LNK1120: (\d+) unresolved external", log)
    if count and int(count[1]) != len(rows):
        other.add("Unparsed symbols. Compare link64.log with unresolved.csv.")
    with (out / "unresolved.csv").open("w", newline="", encoding="utf8") as f:
        w = csv.writer(f)
        w.writerow(["group", "symbol", "example_object"])
        w.writerows(rows)
    summary = dict(
        architecture="AMD64",
        **counts,
        link_exit=returncode,
        groups=dict(sorted(Counter(r[0] for r in rows).items())),
        distinct_symbols=len(rows),
        other_link_errors=sorted(other)
    )
    (out / "link-summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(json.dumps(summary)[:1024])


def run(dx, extra):
    if not X64:
        raise ValueError("Set the x64 build environment")
    plan = json.loads((BUILD / "build-plan.json").read_text())
    objects = [Path(o[-1]) for o in plan["units"] + plan["pchs"]]
    if len(set(objects)) != len(objects) or not all(
        p.is_relative_to(BUILD) for p in objects
    ):
        raise ValueError("Duplicate or out-of-tree object in compilation plan")
    third = sorted((BUILD / "lib/third").glob("*.lib"))
    if os.environ.get("DAO_BOX3D_ROOT"):
        if not any(f.name == "box3d.lib" for f in third) or len(third) != 5:
            raise ValueError("Unexpected Box3D library inventory")
    elif (len(plan["units"]), len(plan["pchs"]), len(third)) != (764, 25, 5):
        raise ValueError("Unexpected build inventory")
    for obj in objects:
        verify_coff(obj)
    archived = {f.name: verify_coff(f) for f in third}
    dependencies = [dx] + extra
    for lib in dependencies:
        if not lib.is_file() or lib.suffix.lower() != ".lib":
            raise ValueError("Supply a real x64 .lib file: " + str(lib))
        verify_coff(lib)
    out = BUILD / "out"
    out.mkdir(exist_ok=True)
    rsp = out / "link64.rsp"
    flags = [
        "/NOLOGO",
        "/MACHINE:X64",
        "/SUBSYSTEM:WINDOWS",
        "/ENTRY:WinMainCRTStartup",
        "/STACK:8388608",
        "/INCREMENTAL:NO",
        "/FIXED:NO",
        "/DYNAMICBASE",
        "/HIGHENTROPYVA",
        "/NXCOMPAT",
        "/OPT:REF",
        "/OPT:ICF",
        "/PDBALTPATH:%_PDB%",
        "/OUT:out/DAOrigins64.exe",
        "/MAP:out/DAOrigins64.map",
    ]
    items = [p.relative_to(BUILD).as_posix() for p in objects + third]
    items += [as_include(f.resolve()) for f in dependencies]
    items += [s + ".lib" for s in SYSTEM]
    rsp.write_text(
        "\n".join(flags + ['"' + p + '"' for p in items]) + "\n", encoding="ascii"
    )
    proc = subprocess.run(
        tool_command("link") + ["@out/link64.rsp"],
        cwd=BUILD,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        timeout=600,
    )
    log = proc.stdout.decode("utf-8", "replace")
    (out / "link64.log").write_bytes(proc.stdout)
    counts = dict(
        game_units=len(plan["units"]),
        pch_objects=len(plan["pchs"]),
        archive_members=archived,
        external_libraries=[p.name for p in dependencies],
    )
    diagnose(log, out, counts, proc.returncode)
    if proc.returncode or not (out / "DAOrigins64.exe").is_file():
        raise SystemExit("x64 link failed. See out/link64.log and out/unresolved.csv.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--d3dx9", type=Path, required=True)
    p.add_argument("--lib", type=Path, action="append", default=[])
    a = p.parse_args()
    run(a.d3dx9, a.lib)
