"""Compile DAO for x64 without importing symbols or data from an x86 executable."""

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "scripts"))
import box3d
import physx284


def prepare_physx(sdk, build):
    # Keep the original SDK read-only. The 2.8.1 header uses WIN32 for the
    # Windows calling convention and also for an x86-only x87 implementation.
    # Select the header's own portable alternative when compiling for AMD64.
    import re

    target = build / "nxh"
    shutil.copytree(sdk / "nxh", target, dirs_exist_ok=True)
    for path in target.iterdir():
        if path.name.lower() != "nxmath.h":
            continue
        data = path.read_bytes()
        if b"fsincos" not in data:
            continue
        patch, n = re.subn(
            rb"#ifdef WIN32(?=\s+NxF32 localCos, localSin;)",
            b"#if defined(WIN32) && !defined(_WIN64)",
            data,
        )
        if n != 1:
            raise SystemExit("Check the NxMath::sinCos implementation in your SDK")
        path.write_bytes(patch)


def prepare_nxu(sdk, build):
    # The public declarations in 2.8.1 use size_t. Definitions, mStack,
    # file positions and binary block lengths all use 32-bit fields.
    dest = build / "nxu"
    shutil.copytree(sdk / "nxu", dest, dirs_exist_ok=True)
    for path in dest.iterdir():
        if path.name.lower() != "nxu_schemastream.h":
            continue
        data = path.read_bytes()
        for before, after in [
            (b"size_t ftell(void);", b"NxU32 ftell(void);"),
            (b"pushLast(size_t loc);", b"pushLast(NxU32 loc);"),
        ]:
            if data.count(before) + data.count(after) != 1:
                raise SystemExit("Verify NxuStream2 SDK version in NXU_SchemaStream.h")
            data = data.replace(before, after)
        path.write_bytes(data)


def prepare(args):
    build = args.build.resolve()
    sdk = args.sdk.resolve()
    if (
        build == ROOT
        or build in ROOT.parents
        or build.is_relative_to(ROOT / "source")
        or build.is_relative_to(ROOT / "scripts")
        or build.is_relative_to(ROOT / "probes")
        or build.is_relative_to(ROOT / "speedtree")
    ):
        raise SystemExit(
            "Select a dedicated output directory away from the kit sources"
        )
    if build == sdk or sdk.is_relative_to(build) or build.is_relative_to(sdk):
        raise SystemExit("The build and SDK directories must be separate")
    if not args.compiler:
        compiler = shutil.which("cl.exe")
        if not compiler:
            raise SystemExit("Use a VS 2022 x64 tools prompt or pass --compiler")
        args.compiler = Path(compiler).parent
    vc = args.compiler.resolve()
    if vc.name.lower() != "x64" or not (vc / "cl.exe").is_file():
        raise SystemExit("Select the x64 compiler directory")
    if os.environ.get("VSCMD_ARG_TGT_ARCH", "x64").lower() != "x64":
        raise SystemExit("Select the x64 tools environment for both INCLUDE and LIB")
    if not (1 <= args.jobs <= 64):
        raise SystemExit("Choose 1 to 64 workers")
    if not os.environ.get("LIB") or not os.environ.get("INCLUDE"):
        raise SystemExit("Set the Windows SDK and compiler INCLUDE and LIB directories")
    for marker in (
        *([] if args.physx284 or args.box3d else ["nxh/NxPhysics.h", "nxu/NXU_tinyxmlparser.cpp"]),
        "dx/d3dx9.h",
        "eastl/EASTL/vector.h",
        "fmod/fmod_event.h",
        "jpeg-6b/jconfig.vc",
        "zlib-1.2.3/zlib.h",
        "tinyxml/tinyxml.h",
        "expat-1.95.7/lib/expat.h",
    ):
        if not (sdk / marker).is_file():
            raise SystemExit("Missing " + marker)
    if build.exists() and any(build.iterdir()) and not args.resume:
        raise SystemExit("Use a fresh build directory")
    for folder in ["out", "lib/third", "jconfig", "logs"]:
        (build / folder).mkdir(parents=True, exist_ok=True)
    if args.speedtree_bridge:
        args.speedtree_bridge = args.speedtree_bridge.resolve()
        if not args.speedtree_bridge.is_file() or args.speedtree_bridge.suffix.lower() != ".lib":
            raise SystemExit("Supply the x64 SpeedTreeBridge.lib produced by providers.py")
    if args.box3d:
        if args.physx284:
            raise SystemExit("Choose --box3d or --physx284")
        args.box3d = args.box3d.resolve()
        box3d.check(args.box3d)
    selected = "box3d" if args.box3d else "2.8.4" if args.physx284 else "2.8.1"
    pin = build / "physx-version.txt"
    if pin.is_file() and pin.read_text() != selected:
        raise SystemExit("Use a fresh build directory after changing physics")
    pin.write_text(selected)
    if args.box3d:
        args.sdk_digest = box3d.digest(args.box3d)
    elif args.physx284:
        args.physx284 = args.physx284.resolve()
        args.sdk_digest = physx284.stage(args.physx284, build)
    else:
        args.sdk_digest = ""
        prepare_physx(sdk, build)
        prepare_nxu(sdk, build)
    shutil.copyfile(sdk / "jpeg-6b/jconfig.vc", build / "jconfig/jconfig.h")
    src = ROOT / "source"
    env = os.environ.copy()
    for key in ("CL", "_CL_", "LINK", "_LINK_", "DAO_EXE", "REF"):
        env.pop(key, None)
    env.update(
        P=str(build),
        SRC=str(src),
        SDK=str(sdk),
        MSVC_BIN=str(vc),
        DAO_BUILD_ARCH="x64",
        DAO_BUILD_STANDARD_HOST="1" if args.standard_host else "0",
        DAO_PHYSX_VERSION="" if args.box3d else selected,
        DAO_BOX3D_ROOT=str(args.box3d or ""),
        DAO_SPEEDTREE_BATCH="1" if args.speedtree_bridge else "0",
        DAO_COMPACT_PCH="1" if args.compact_pch else "0",
        JOBS=str(args.jobs),
        PYTHONDONTWRITEBYTECODE="1",
        INCLUDE=env["INCLUDE"].rstrip(";")
        + ";"
        + ("" if os.name == "nt" else "Z:")
        + (sdk / "dx").as_posix(),
        PYTHONPATH=os.pathsep.join(
            map(str, (src / "tools", src / "tools/link", ROOT / "scripts"))
        ),
    )
    return env


def fingerprint():
    digest = hashlib.sha256()
    for p in sorted(ROOT.rglob("*")):
        if not p.is_file() or p.suffix not in {
            ".cpp",
            ".h",
            ".inl",
            ".py",
            ".tsv",
            ".json",
        }:
            continue
        if p.relative_to(ROOT).parts[0] not in (
            "source",
            "scripts",
            "reference-plan.json",
            "build64.py",
        ):
            continue
        digest.update(p.relative_to(ROOT).as_posix().encode() + b"\0")
        digest.update(hashlib.sha256(p.read_bytes()).digest())
    return digest.hexdigest()


def run():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--compiler", type=Path)
    p.add_argument("--speedtree-bridge", type=Path,
                   help="Use the AMD64 bridge library and batch forest LOD queries")
    p.add_argument("--physx284", type=Path, help="Root of the NVIDIA v2.8.4_win SDK")
    p.add_argument("--box3d", type=Path,
                   help="Root of an erincatto/box3d checkout. Replaces PhysX")
    p.add_argument("--compact-pch", action="store_true",
                   help="Build one precompiled-header group at a time to limit disk use")
    p.add_argument("--sdk", required=True, type=Path)
    p.add_argument("--build", required=True, type=Path)
    p.add_argument("--jobs", type=int, default=4)
    p.add_argument("--resume", action="store_true")
    p.add_argument("--standard-host", action="store_true",
                   help="Use the experimental standard C++ host profile and offline updater")
    p.add_argument("--part", choices=["all", "game", "libs", "link"], default="all")
    p.add_argument(
        "--link", action="store_true", help="Also run LINK after a successful build"
    )
    p.add_argument("--d3dx9", type=Path, help="AMD64 DirectX SDK d3dx9.lib")
    p.add_argument(
        "--lib",
        type=Path,
        action="append",
        default=[],
        help="Additional real x64 library. Can be used more than once.",
    )
    args = p.parse_args()
    if args.part == "link":
        args.resume = True
        args.link = True
    if args.link and not args.d3dx9:
        p.error("Use --d3dx9 PATH to specify the AMD64 DirectX import library")
    env = prepare(args)
    failed = []
    build = Path(env["P"])
    def inputs():
        marker = fingerprint() + ("+" + args.sdk_digest if args.sdk_digest else "")
        if args.box3d:
            marker += "+" + box3d.digest(args.box3d)
        if args.standard_host:
            marker += "+standard-host"
        return marker + ("+tree-batch" if args.speedtree_bridge else "")

    identity = inputs()
    print("Checked input manifest", identity, flush=True)
    markers = {part: build / ("verified-" + part + ".txt") for part in ("game", "libs")}
    for part, script in [("libs", "build_libs.py"), ("game", "build_game.py")]:
        if args.part not in ("all", part):
            continue
        markers[part].write_text("building")
        result = subprocess.run(
            [sys.executable, ROOT / "scripts" / script], cwd=env["P"], env=env
        )
        if result.returncode:
            failed.append(part)
        elif identity != inputs():
            raise SystemExit("Source changed during the build. Rebuild before linking.")
        else:
            markers[part].write_text(identity)
    if failed:
        raise SystemExit("Failed compilation groups: " + ", ".join(failed))

    if args.link:
        for part, stamp in markers.items():
            if not stamp.is_file() or stamp.read_text() != identity:
                raise SystemExit("Missing or outdated compilation group: " + part)
        command = [
            sys.executable,
            ROOT / "scripts/link64.py",
            "--d3dx9",
            args.d3dx9.resolve(),
        ]
        if args.speedtree_bridge:
            args.lib.append(args.speedtree_bridge)
        if args.physx284:
            args.lib.extend(physx284.libraries(args.physx284))
        for lib in args.lib:
            command.extend(["--lib", lib.resolve()])
        result = subprocess.run(command, cwd=build, env=env).returncode
        if not result:
            (build / "out/physics.txt").write_text("box3d\n" if args.box3d else "physx\n")
        raise SystemExit(result)


if __name__ == "__main__":
    run()
