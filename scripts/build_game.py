"""Compile the plain DAO units in a private staging tree using the modern Microsoft compiler."""

from pathlib import Path
from concurrent.futures import ThreadPoolExecutor, as_completed

import hashlib
import os
import subprocess
import re
import json
import time
import tempfile
import box3d
import daocheck, pch_build, daodb
from plan import check_plan
from host import as_include, tool_command, includes, ARCH, CODEGEN, target_flags

from host import BUILD as P, SDK, SOURCE as SRC

JOBS = int(os.environ.get("JOBS", "4"))
STAGE = P / "stage"
BOX3D = Path(os.environ["DAO_BOX3D_ROOT"]) if os.environ.get("DAO_BOX3D_ROOT") else None


def rel(p):
    return os.path.relpath(p, STAGE)


def update(path, data):
    if path.is_file() and path.read_bytes() == data:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def stage():
    # The Box3D headers replace the game's own files in the private copy. An
    # include path would not be enough: cl.exe searches the includers' folders first.
    overrides = {}
    if BOX3D:
        overrides = {Path("include") / p.relative_to(box3d.API): p
                     for p in box3d.API.rglob("*.h")}
    for sub in ("include", "src"):
        for p in sorted((SRC / sub).rglob("*")):
            if not p.is_file():
                continue
            b = overrides.get(p.relative_to(SRC), p).read_bytes().replace(
                b"C:/toolchains/physx281/PFiles/NVIDIA Corporation/NVIDIA PhysX SDK/v2.8.1/Tools/NxuStream2/",
                (as_include((P if ARCH == "x64" else SDK) / "nxu") + "/").encode(),
            )
            update(STAGE / p.relative_to(SRC), b)


def compile_one(task):
    src, _group, flags, extra, obj = task
    obj.parent.mkdir(parents=True, exist_ok=True)
    strict_pointers = ["/we4302", "/we4311", "/we4312", "/we4313"] if ARCH == "x64" else []
    standard_host = ARCH == "x64" and os.environ.get("DAO_BUILD_STANDARD_HOST") == "1"
    cmd = [
        *tool_command("cl"),
        *incs,
        "/nologo",
        "/bigobj",
        *CODEGEN,
        *strict_pointers,
        *(["/FIPort/Providers/StandardHost.h"] if standard_host else []),
        *(["/DDAO_SPEEDTREE_BATCH"] if ARCH == "x64" and os.environ.get("DAO_SPEEDTREE_BATCH") == "1" else []),
        "/fp:precise",
        "/D_SILENCE_STDEXT_HASH_DEPRECATION_WARNINGS",
        "/D_CRT_SECURE_NO_WARNINGS",
        "/D_CRT_NONSTDC_NO_WARNINGS",
        "/D_SCL_SECURE_NO_WARNINGS",
        *(["/DDAO_ENGINE_BOX3D"] if BOX3D else []),
        "/c",
        *extra,
        "/Fo" + rel(obj),
        *target_flags(flags),
        src.as_posix(),
    ]
    log = obj.with_suffix(".log")
    with log.open("wb") as stream:
        result = subprocess.run(
            cmd, cwd=STAGE, stdout=stream, stderr=subprocess.STDOUT, timeout=300
        )
    if result.returncode or not obj.is_file():
        print("FAIL", src, result.returncode, log.relative_to(P), flush=True)
        return False
    return True


def run(tasks, name):
    print(name, len(tasks), "to build", flush=True)
    if not tasks:
        return
    failed = 0
    with ThreadPoolExecutor(JOBS) as pool:
        for n, f in enumerate(
            as_completed([pool.submit(compile_one, t) for t in tasks]), 1
        ):
            if not f.result():
                failed += 1
            if n % 50 == 0 or n == len(tasks):
                print(
                    name,
                    n,
                    "done",
                    failed,
                    "failed",
                    int(time.time() - start),
                    "seconds",
                    flush=True,
                )
    if failed:
        raise SystemExit(1)


def compact_build(creators, tasks):
    """Keep .obj files and create one temporary .pch per group."""
    run([t for t in tasks if not t[3]], "C++ without PCH")
    for creator in creators:
        current = creator[3][1]
        users = [t for t in tasks if t[3] and t[3][1] == current]
        with tempfile.TemporaryDirectory(dir=P, prefix="headers-") as temp:
            fp = "/Fp" + rel(Path(temp) / "group.pch")

            def local(t):
                return (*t[:3], [t[3][0], fp], t[4])

            run([local(creator)], "PCH")
            run([local(t) for t in users], "C++")


if __name__ == "__main__":
    start = time.time()
    stage()
    incs = ["/Iinclude"] + ["/I" + rel(p) for p in includes()]
    registry = pch_build.discover_pchs(SRC)
    creators = {}
    tasks = []
    for s in sorted((SRC / "src").rglob("*.cpp")):
        if pch_build.is_pch_source(s) or daodb.unity_owner(s) is not None:
            continue
        src = s.relative_to(SRC)
        text = s.read_text(encoding="utf-8", errors="replace")
        flags = [
            i
            for i in daocheck.source_flags(s).split()
            if not i.startswith("/IC:/toolchains/dxsdk-")
        ]
        if any(
            not re.fullmatch(
                r"/(O[12]|Ob[12]|Oy|GS-?|Gy-?|G[FR]-?|MT|EH(s|sc|a)|Z7|D[A-Za-z0-9_]+)",
                f,
            )
            for f in flags
        ):
            raise SystemExit(f"Unrecognized flags in {src}: {flags}")
        # Preserve original PCH groups for comparison. Both use modern cl.exe.
        tool = "rtm" if re.search("^// TOOLCHAIN: rtm", text, re.M) else "spbin"
        extra = []
        spec = pch_build.detect_pch(s, text=text, registry=registry)
        if spec:
            key = (spec["name"], tool, tuple(flags))
            if key not in creators:
                ident = hashlib.sha256(repr(key).encode()).hexdigest()[:10]
                obj = P / "pch" / (spec["name"] + "-" + ident + ".obj")
                creators[key] = (
                    spec["creator_cpp"].relative_to(SRC),
                    tool,
                    flags,
                    ["/Yc" + spec["header_rel"], "/Fp" + rel(obj.with_suffix(".pch"))],
                    obj,
                )
            extra = ["/Yu" + spec["include_spelling"], creators[key][3][1]]
        tasks.append((src, tool, flags, extra, P / "obj" / (str(src) + ".obj")))
    print(
        len(tasks),
        "source units",
        len(creators),
        "PCH variants",
        f"using MSVC 2022 {ARCH}",
        flush=True,
    )
    check_plan(tasks, list(creators.values()))
    if BOX3D:
        # The inherited plan is checked whole, then the provider is swapped.
        physics = next(t for t in tasks if t[0].as_posix().endswith("Physics/PhysicsWorld.cpp"))
        tasks = [t for t in tasks if not box3d.uses_physx(t[0])]
        used = {t[3][1] for t in tasks if t[3]}
        creators = {k: c for k, c in creators.items() if c[3][1] in used}
        for s in box3d.ADAPTERS + box3d.COLLISION:
            inside = s.relative_to(box3d.NATIVE_ROOT)
            tasks.append((Path(rel(s)), physics[1], physics[2], [], P / "obj/native" / (str(inside) + ".obj")))
        incs += ["/I" + rel(box3d.NATIVE_ROOT), "/I" + rel(box3d.NATIVE_ROOT / "engine"),
                 "/I" + rel(BOX3D / "include")]
    update(
        P / "build-plan.json",
        json.dumps(
            dict(includes=incs, units=tasks, pchs=list(creators.values())),
            default=str,
            indent=1,
        ).encode(),
    )
    if os.environ.get("DAO_COMPACT_PCH") == "1":
        compact_build(list(creators.values()), tasks)
    else:
        run(list(creators.values()), "PCH")
        run(tasks, "C++")
