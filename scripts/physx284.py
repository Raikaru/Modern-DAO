"""Stage the original NVIDIA 2.8.4 Windows SDK without modifying the installation."""

from pathlib import Path
import hashlib
import os
import re
import shutil

PROVIDERS = ("PhysXLoader64", "PhysXCooking64", "NxCharacter64")
RUNTIME = PROVIDERS + ("PhysXCore64", "PhysXDevice64", "cudart64_30_9")


def libraries(root):
    return [root / "SDKs/lib/win64" / (name + ".lib") for name in PROVIDERS]


def source_files(root):
    dirs = ("Physics", "Foundation", "NxCharacter", "PhysXLoader", "Cooking")
    for name in dirs:
        inc = root / "SDKs" / name / "include"
        for f in sorted(inc.rglob("*.h")):
            yield f, Path("nxh") / f.relative_to(inc)
    for f in sorted((root / "Tools/NxuStream2").iterdir()):
        if f.suffix in (".cpp", ".h"):
            yield f, Path("nxu") / f.name


def stage(root, build):
    if root == build or root.is_relative_to(build) or build.is_relative_to(root):
        raise SystemExit("Use separate PhysX and output directories")
    sdk = root / "SDKs"
    ver = sdk / "Foundation/include/NxVersionNumber.h"
    if not ver.is_file() or not re.search(
        rb"#define\s+NX_SDK_VERSION_NUMBER\s+284\b", ver.read_bytes()
    ):
        raise SystemExit("Expected the v2.8.4_win root of the original PhysX 2.8.4 SDK")
    for path in libraries(root) + [root / "Bin/win64" / (n + ".dll") for n in RUNTIME]:
        if not path.is_file():
            raise SystemExit("Missing " + str(path))
    checksum = hashlib.sha256()
    names = {}
    for src, rel in source_files(root):
        key = rel.as_posix().lower()
        if key in names:
            raise SystemExit("Duplicate SDK header " + key)
        names[key] = src
        data = src.read_bytes()
        checksum.update(key.encode() + b"\0" + hashlib.sha256(data).digest())
        dest = build / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        if not dest.exists() or dest.read_bytes() != data:
            dest.write_bytes(data)
    if sum(p.endswith(".cpp") for p in names) != 21:
        raise SystemExit("Expected 21 NxuStream2 translation units")
    for f in libraries(root):
        checksum.update(hashlib.sha256(f.read_bytes()).digest())
    return checksum.hexdigest()
