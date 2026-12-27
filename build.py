"""Build the DAODecomp base campaign with MSVC 2022 targeting x86."""

from __future__ import annotations

import argparse
import hashlib
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
SCRIPTS = HERE / "scripts"
SOURCE = HERE / "source"
REFERENCE_SHA256 = "b042358afa02d3a1a7384b0628103eadf4da4d46ea05e86d7ba59b785a6694f9"

# Keep the SDK libraries separate. In particular use the DirectX SDK's d3d9.lib
# before the copy in the Windows SDK.
LIBRARIES = {
    "dx": "d3d9.lib d3dx9.lib dinput8.lib dxguid.lib",
    "physx": "physxloader.lib nxcooking.lib nxcharacter.lib",
}


def arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--compiler",
        type=Path,
        help="Directory containing the x86-targeting cl.exe and link.exe. Defaults to PATH.",
    )
    parser.add_argument(
        "--sdk",
        required=True,
        type=Path,
        help="Developer files arranged as in README.md",
    )
    parser.add_argument(
        "--reference", required=True, type=Path, help="Original 1.05.13263 executable"
    )
    parser.add_argument(
        "--build", required=True, type=Path, help="New, empty output directory"
    )
    parser.add_argument(
        "--jobs", default=4, type=int, help="Number of parallel compiler processes"
    )
    parser.add_argument(
        "--compact-pch",
        action="store_true",
        help="Build one precompiled header group at a time to reduce disk usage",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Check prerequisites without starting a build",
    )
    return parser.parse_args()


def digest(file):
    with file.open("rb") as handle:
        return hashlib.file_digest(handle, "sha256").hexdigest()


def detect(args):
    errors = []
    if sys.version_info < (3, 11):
        errors.append("Use Python 3.11 or newer")
    if not 1 <= args.jobs <= 64:
        errors.append("Choose a job count from 1 through 64")
    for module in ["capstone", "pefile"]:
        if importlib.util.find_spec(module) is None:
            errors.append("Missing Python module " + module)
    if not args.reference.is_file() or digest(args.reference) != REFERENCE_SHA256:
        errors.append(
            "The reference must be the supplied 1.05.13263.0 executable listed in README.md"
        )
    if args.compiler is None:
        compiler = shutil.which("cl.exe")
        if compiler:
            args.compiler = Path(compiler).resolve().parent
        else:
            errors.append(
                "Open an x86 Native Tools Command Prompt for VS 2022 or pass --compiler"
            )
    if args.compiler is not None:
        for name in ("cl.exe", "c1xx.dll", "c2.dll", "link.exe", "cvtres.exe"):
            if not (args.compiler / name).is_file():
                errors.append("Missing " + name + " under " + str(args.compiler))
        if args.compiler.name.lower() != "x86":
            errors.append("Select the Hostx64/x86 or Hostx86/x86 compiler directory")
    if not os.environ.get("INCLUDE") or not os.environ.get("LIB"):
        errors.append("Set up the VS x86 environment, including INCLUDE and LIB")
    if os.environ.get("VSCMD_ARG_TGT_ARCH", "x86").lower() != "x86":
        errors.append("This build uses the x86 target")
    if args.build.exists() and (not args.build.is_dir() or any(args.build.iterdir())):
        errors.append(
            "Use an empty build directory to avoid stale headers, objects or symbols"
        )
    if os.name != "nt" and not shutil.which("wine"):
        errors.append("Missing Wine on PATH")
    for marker in (
        "nxh/NxPhysics.h",
        "nxu/NXU_tinyxmlparser.cpp",
        "tinyxml/tinyxml.h",
        "zlib-1.2.3/zlib.h",
        "jpeg-6b/jconfig.vc",
        "expat-1.95.7/lib/expat.h",
        "dx/d3d9.h",
        "fmod/fmod_event.h",
        "eastl/EASTL/vector.h",
    ):
        if not (args.sdk / marker).is_file():
            errors.append("Missing SDK file " + marker)
    for relative in ("dev/debug-info-buckets.tsv", "LICENSE"):
        if not (SOURCE / relative).is_file():
            errors.append("Missing project input " + relative)
    libraries = {}
    for category, required in LIBRARIES.items():
        root = args.sdk / "lib" / category
        files = {file.name.lower(): file for file in root.glob("*") if file.is_file()}
        for name in required.split():
            if name in files:
                libraries[Path("lib") / category / name] = files[name]
            else:
                errors.append(f"Missing {category}/{name}")
    if errors:
        raise SystemExit("Prerequisites failed\n  " + "\n  ".join(errors))
    return libraries


def run():
    args = arguments()
    libraries = detect(args)
    print(
        f"Found the reference and {len(libraries)} middleware and graphics import libraries.",
        flush=True,
    )
    if args.check:
        return
    build = args.build.resolve()
    build.mkdir(parents=True, exist_ok=True)
    for sub in ("logs", "out", "lib/third", "lib/import", "jconfig"):
        (build / sub).mkdir(parents=True, exist_ok=True)
    for name, file in libraries.items():
        target = build / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(file, target)
    shutil.copyfile(args.sdk / "jpeg-6b/jconfig.vc", build / "jconfig/jconfig.h")
    env = os.environ.copy()
    for name in ("CL", "_CL_", "LINK", "_LINK_"):
        env.pop(name, None)
    env.update(
        P=str(build),
        SRC=str(SOURCE),
        SDK=str(args.sdk.resolve()),
        DAO_BUILD_ARCH="x86",
        DAO_COMPACT_PCH="1" if args.compact_pch else "0",
        MSVC_BIN=str(args.compiler.resolve()),
        INCLUDE=env["INCLUDE"].rstrip(";")
        + ";"
        + ("" if os.name == "nt" else "Z:")
        + (args.sdk.resolve() / "dx").as_posix(),
        REF=str(args.reference.resolve()),
        DAO_EXE=str(args.reference.resolve()),
        JOBS=str(args.jobs),
        PYTHONDONTWRITEBYTECODE="1",
        PYTHONPATH=os.pathsep.join(
            str(d) for d in (SOURCE / "tools", SOURCE / "tools/link", SCRIPTS)
        ),
    )
    for script in ("build_libs.py", "build_game.py", "link_reference.py"):
        print("Running", script, flush=True)
        subprocess.run(
            [sys.executable, SCRIPTS / script], env=env, check=True, cwd=build
        )
    output = build / "out"
    report = subprocess.check_output(
        [sys.executable, SCRIPTS / "verify.py", output, "--reference", env["REF"]],
        env=env,
    )
    (output / "verification.json").write_bytes(report)
    print("Verified", output / "DAOrigins.exe")


if __name__ == "__main__":
    try:
        run()
    except subprocess.CalledProcessError as err:
        sys.exit(err.returncode or 1)
