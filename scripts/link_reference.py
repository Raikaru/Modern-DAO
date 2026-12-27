"""Modern x86 link. The reference input supplies only PE metadata, public imports and resources."""

from pathlib import Path
import os
import subprocess
import hashlib
import json
import collections
import re
import struct
import time
from host import tool_command
import pefile, linklib as L, pure_link as PL, rsrc_extract as R

P, REF = [Path(os.environ[k]) for k in ("P", "REF")]
GOG = "b042358afa02d3a1a7384b0628103eadf4da4d46ea05e86d7ba59b785a6694f9"


def rel(p):
    return os.path.relpath(p, P)


def ref_resources():
    if hashlib.sha256(REF.read_bytes()).hexdigest() != GOG:
        raise RuntimeError("Requires second GOG 1.05.13263.0 reference")
    data = R.res_entry(0, 0, 0, b"", 0)
    with pefile.PE(str(REF), fast_load=True) as pe:
        pe.parse_data_directories(
            [pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_RESOURCE"]]
        )
        entries = R.tree(pe)
        for t in entries:
            if t["type"] not in (2, 3, 14, 16, 24):
                raise ValueError(t["type"])
            data += R.res_entry(
                t["type"], t["name"], t["language"], pe.get_data(t["rva"], t["size"])
            )
    path = P / "out/DAOrigins.res"
    obj = P / "out/DAOrigins.resources.obj"
    path.write_bytes(data)
    subprocess.run(
        [*tool_command("cvtres"), "/machine:x86", "/out:" + rel(obj), rel(path)],
        check=True,
        cwd=P,
    )
    return obj, entries


def compare_resources(image, expected):
    with pefile.PE(str(image), fast_load=True) as pe:
        pe.parse_data_directories([2, 10])
        actual = R.tree(pe)
        key = lambda r: (r["type"], r["name"], r["language"])
        codes = {key(r): r["codepage"] for r in expected}
        if sorted((key(r), r["sha1"]) for r in actual) != sorted(
            (key(r), r["sha1"]) for r in expected
        ):
            raise ValueError("Linked resource differs from the supplied PE")
        # cvtres records a neutral codepage. Preserve the supplied resource language metadata.
        buf = bytearray(image.read_bytes())
        for r in actual:
            if r["codepage"] != codes[key(r)]:
                struct.pack_into("<I", buf, r["entry_offset"] + 8, codes[key(r)])
        lc = pe.DIRECTORY_ENTRY_LOAD_CONFIG.struct
        struct.pack_into(
            "<I",
            buf,
            lc.get_field_absolute_offset("ProcessAffinityMask"),
            PL.AFFINITY_MASK,
        )
    image.write_bytes(buf)


def main():
    out = P / "out"
    out.mkdir(parents=True, exist_ok=True)
    pe = out / "DAOrigins.exe"
    mapfile = out / "DAOrigins.map"
    pdb = out / "DAOrigins.pdb"
    resources, expected = ref_resources()
    plan = json.loads((P / "build-plan.json").read_text())
    PL.OBJS_DIR = P / "obj"
    objs = sorted([Path(u[-1]) for u in plan["units"]], key=PL._tu_sort_key)
    pchs = sorted([Path(u[-1]) for u in plan["pchs"]])
    if not objs or not all(t.is_file() for t in objs + pchs):
        raise RuntimeError("Object(s) missing")
    imports = [
        P / "lib/import" / (dll.rsplit(".", 1)[0] + ".lib")
        for dll, _ in L.import_dlls()
        if dll.rsplit(".", 1)[0].lower() not in L.STOCK_DLLS
    ]
    third = [P / "lib/third" / n for n in L.THIRD_PARTY_LIBS]
    libs = L.final_library_order([rel(l) for l in third + imports], list(L.SYSLIBS))
    facts = PL.exe_facts()
    flags = [
        "/NOLOGO",
        "/SUBSYSTEM:WINDOWS,6.00",
        "/MANIFEST:NO",
        "/MACHINE:X86",
        "/STACK:%d,%d" % facts["stack"],
        "/HEAP:%d,%d" % facts["heap"],
        "/ENTRY:WinMainCRTStartup",
        "/NODEFAULTLIB:libc",
        "/NODEFAULTLIB:msvcrt",
        "/OPT:REF",
        "/OPT:ICF",
        "/LARGEADDRESSAWARE",
        "/FIXED:NO",
        "/INCREMENTAL:NO",
        "/DYNAMICBASE",
        "/NXCOMPAT",
        "/PDBALTPATH:%_PDB%",
        "/OUT:" + rel(pe),
        "/MAP:" + rel(mapfile),
    ]
    flags.extend(["/DEBUG", "/PDB:" + rel(pdb)])
    # Matching-only symbol retention is unnecessary in the port.
    flags += ["/LIBPATH:lib/" + n for n in ("dx", "physx")]
    cmd = (
        flags
        + [rel(o) for o in objs + pchs]
        + [rel(resources)]
        + [str(f) for f in libs]
    )
    rsp = out / "link.rsp"
    rsp.write_bytes(
        ("\r\n".join('"' + c + '"' if " " in c else c for c in cmd) + "\r\n").encode(
            "ascii"
        )
    )
    print(
        "Linking",
        len(objs),
        "units,",
        len(pchs),
        "precompiled headers,",
        len(libs),
        "libraries,",
        len(expected),
        "resources",
        flush=True,
    )
    st = time.monotonic()
    with (out / "link.log").open("wb") as log:
        code = subprocess.run(
            [*tool_command("link"), "@" + rel(rsp)],
            cwd=P,
            stdout=log,
            stderr=subprocess.STDOUT,
            timeout=600,
        ).returncode
    log = (out / "link.log").read_text("latin1")
    print(
        "MSVC link returned",
        code,
        "in",
        round(time.monotonic() - st, 1),
        "seconds",
        collections.Counter(re.findall("LNK[0-9]+", log)),
    )
    if code:
        for line in [s for s in log.splitlines() if "LNK4099" not in s][:12]:
            print(line[:270])
        raise SystemExit(1)
    compare_resources(pe, expected)
    print(
        "EXE",
        pe.stat().st_size,
        "SHA256",
        hashlib.sha256(pe.read_bytes()).hexdigest(),
        flush=True,
    )


if __name__ == "__main__":
    main()
