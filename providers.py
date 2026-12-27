"""Build the SpeedTree helper and exercise the middleware on local DAO data.

Uses native MSVC on Windows, or MSVC via Wine with the Windows INCLUDE and LIB
environment already set. Keep the private game, output and SDK trees separate.
"""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys

from probes import game_data, game_units
from scripts import physx284

ROOT = Path(__file__).resolve().parent
TREE_DLL = "c3a26d2f68ff00424877b68e624aa03b57f06ca1d7f096a5021b9e6aa8d83018"
X86_PHYSX = ("PhysXLoader", "NxCooking", "NxCharacter")


def path(s):
    return Path(s).resolve()


def win(p):
    if isinstance(p, Path):
        p = p.resolve()
        return str(p) if os.name == "nt" else "Z:" + p.as_posix()
    return str(p)


def require(test, message):
    if not test:
        raise ValueError(message)


def file(p):
    require(p.is_file(), "Missing " + str(p))
    return p


def sha(p):
    with file(p).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def check_output(dest, *roots):
    for root in (ROOT, *roots):
        if root is not None:
            require(not dest.is_relative_to(root) and not root.is_relative_to(dest),
                    "Use a separate output directory outside " + str(root))


def new_dir(p):
    require(not p.exists() or (p.is_dir() and not any(p.iterdir())),
            "Select a new or empty directory. Already in use: " + str(p))
    p.mkdir(parents=True, exist_ok=True)


def run(cwd, exe, *argv, log, timeout=240):
    # Wine accepts POSIX paths for the program, but the program expects
    # Windows paths as arguments. Never build a shell command.
    cmd = ([str(exe)] if os.name == "nt" else ["wine", str(exe)]) + list(map(win, argv))
    print("Running", exe.name, "->", log, flush=True)
    with (cwd / log).open("wb") as output:
        result = subprocess.run(cmd, cwd=cwd, stdin=subprocess.DEVNULL, stdout=output,
                                stderr=subprocess.STDOUT, timeout=timeout)
    if result.returncode:
        tail = (cwd / log).read_bytes()[-1600:].decode(errors="replace")
        raise RuntimeError(f"{exe.name} exited {result.returncode}. See {cwd / log}\n{tail}")


class Tools:
    def __init__(self, args, cwd):
        self.arch, self.out = args.arch, cwd
        vc = args.compiler
        if not vc:
            cl = shutil.which("cl.exe")
            require(cl, "Use a VS 2022 tools prompt or provide --compiler")
            vc = Path(cl).resolve().parent
        require(vc.name.lower() == self.arch and
                os.environ.get("VSCMD_ARG_TGT_ARCH", self.arch).lower() == self.arch,
                f"Select the {self.arch} compiler and libraries")
        require(os.environ.get("LIB") and os.environ.get("INCLUDE"), "Set MSVC LIB and INCLUDE")
        self.cl, self.lib = file(vc / "cl.exe"), file(vc / "lib.exe")
        self.machine = "/MACHINE:" + self.arch.upper()
        self.common = ["/nologo", "/O2", "/MT", "/Gy", "/std:c++17", "/EHsc", "/DNDEBUG",
                       "/D_CRT_SECURE_NO_WARNINGS", "/I.", "/I" + win(ROOT / "source/include"),
                       "/I" + win(ROOT / "speedtree")]

    def library(self, name, *inputs):
        run(self.out, self.lib, "/nologo", self.machine, "/out:" + name + ".lib", *inputs,
            log="build-" + name + ".log")
        return file(self.out / (name + ".lib"))

    def exe(self, name, sources, deps, flags=()):
        run(self.out, self.cl, *self.common, *flags, *map(file, sources), "/link",
            self.machine, "/SUBSYSTEM:CONSOLE", "/out:" + name + ".exe", *map(file, deps),
            log="build-" + name + ".log")
        return file(self.out / (name + ".exe"))


def build(args):
    out = args.out / args.arch
    check_output(out)
    new_dir(out)
    tools = Tools(args, out)
    flags = ["/W4", "/wd4324"]
    if args.arch == "x86":
        with (ROOT / "evidence/amd64-api.csv").open(newline="", encoding="utf8") as f:
            names = [r["x86_import"] for r in csv.DictReader(f) if r["family"] == "SpeedTree"]
        require(len(names) == len(set(names)) == 61 and
                all(n.startswith("?") and " " not in n for n in names),
                "Review the SpeedTree API list")
        (out / "SpeedTreeRT.def").write_text(
            "LIBRARY speedtreert.dll\nEXPORTS\n" + "\n".join(names) + "\n", encoding="ascii")
        lib = tools.library("SpeedTreeRT", "/def:SpeedTreeRT.def")
        tools.exe("dao-speedtree-x86", [ROOT / "speedtree/worker.cpp"], [lib], flags)
    else:
        run(out, tools.cl, *tools.common, *flags, "/c", ROOT / "speedtree/bridge.cpp",
            log="build-bridge.log")
        lib = tools.library("SpeedTreeBridge", "bridge.obj")
        tools.exe("lod", [ROOT / "probes/lod.cpp"], [lib], flags)
    tools.exe("trees", [ROOT / "probes/trees.cpp"], [lib], flags)
    game_units.forest_lods(out)
    forest = [ROOT / "probes/forest.cpp"]
    if args.arch == "x64":
        tools.exe("forest-control", forest, [lib], flags)
        flags.append("/DDAO_SPEEDTREE_BATCH")
    tools.exe("forest", forest, [lib], flags)
    print("Built", args.arch, "in", out)


def prepare(args):
    check_output(args.out, args.game)
    game_data.collect(args.game, args.out, args.trees_only)


def check_fixtures(dest, data, trees_only):
    for group, extension in (("trees", "spt"), ("wind", "wnd")):
        require(data[group], "Missing " + group)
        for i, record in enumerate(data[group]):
            name = f"{group}{i:04d}.{extension}"
            require(record["file"] == name and sha(dest / name) == record["sha256"],
                    "Altered fixture " + name)
    if trees_only:
        return
    require(data["areas"] and data["cooked"], "Prepare full fixtures for physics tests")
    with (dest / "meshes.bin").open("rb") as f:
        for i, record in enumerate(data["cooked"]):
            head = f.read(8)
            require(len(head) == 8, f"Missing mesh header {i}")
            kind, size = struct.unpack("<4sI", head)
            require(kind == record["kind"].encode("ascii") and
                    0 < size == record["size"] < 268435456, f"Changed mesh header {i}")
            require(hashlib.sha256(f.read(size)).hexdigest() == record["sha256"],
                    f"Changed mesh data {i}")
        require(not f.read(1), "Unreported data at the end of the mesh file")


def game_streams(engine):
    plan = json.loads(file(engine / "build-plan.json").read_text(encoding="utf8"))
    objs = []
    for unit in ("MemoryReadStream", "MemoryWriteStream", "MemoryStream", "PhysicsPCH"):
        records = plan["pchs" if unit == "PhysicsPCH" else "units"]
        matches = [path(r[-1]) for r in records if Path(r[0]).name == unit + ".cpp"]
        require(len(matches) == 1 and matches[0].is_relative_to(engine),
                "Expected exactly one local object for " + unit)
        objs.append(file(matches[0]))
    return objs


def providers(args):
    """Only the original 32-bit test loads the game PhysX DLLs directly."""
    if args.arch == "x64":
        require(args.physx284, "The x64 test needs --physx284")
        libs = physx284.libraries(args.physx284)
        dlls = [args.physx284 / "Bin/win64" / (n + ".dll") for n in physx284.RUNTIME]
        headers = args.engine
        flags = ["/DWIN64", "/DNX64"]
        version = "2.8.4"
    else:
        require(args.sdk, "The x86 test needs --sdk")
        libs = [args.sdk / "lib/physx" / (n.lower() + ".lib") for n in X86_PHYSX]
        dlls = [args.game / "bin_ship" / (n + ".dll") for n in X86_PHYSX]
        headers = args.sdk
        flags = []
        version = "2.8.1"
    libs.append(args.engine / "lib/third" / ("nxustream2-" + version + "-O2Ob1.lib"))
    for src in dlls:
        # Some PC installations use the installed Win32 NVIDIA loader.
        if src.name == "PhysXLoader.dll" and not src.exists():
            print("Using the installed x86 PhysX loader")
            continue
        shutil.copyfile(file(src), args.out / src.name)
    flags.extend(["/DWIN32", "/I" + win(headers / "nxh"), "/I" + win(headers / "nxu")])
    return flags, libs


def control284(args, tools, source):
    """Separate x86 run isolating compiler architecture from SDK solver version."""
    root = args.physx284
    dest = args.out / "control284"
    new_dir(dest)
    for name in ("PhysXCore", "PhysXCooking", "PhysXDevice", "PhysXLoader", "cudart32_30_9"):
        shutil.copyfile(file(root / "Bin/win32" / (name + ".dll")), dest / (name + ".dll"))
    include = root / "SDKs"
    flags = ["/DWIN32", "/D_SILENCE_STDEXT_HASH_DEPRECATION_WARNINGS",
             "/I" + win(args.sdk / "eastl")]
    for sdk in ("Physics", "Cooking", "NxCharacter", "PhysXLoader", "Foundation"):
        flags.append("/I" + win(include / sdk / "include"))
    flags += ["/I" + win(include / "Physics/include" / d) for d in ("cloth", "fluids", "softbody")]
    libs = [include / "lib/win32" / (name + ".lib") for name in ("PhysXLoader", "PhysXCooking")]
    sources = [ROOT / "probes/cloth.cpp"] + [
        ROOT / "source/src/Physics" / (unit + ".cpp")
        for unit in ("MemoryStream", "MemoryReadStream", "MemoryWriteStream")]
    app = tools.exe("cloth284", sources, libs, flags)
    shutil.copyfile(app, dest / app.name)
    run(dest, dest / app.name, source, "cloth.csv", log="cloth.log")


def test(args):
    check_output(args.out, args.game, args.providers, args.fixtures, args.reference,
                 args.sdk, args.engine, args.physx284)
    out, root = args.out, args.providers / args.arch
    x64 = args.arch == "x64"
    tree = args.game / "bin_ship/speedtreert.dll"
    require(sha(tree) == TREE_DLL, "Use the tested PC SpeedTree 4.1 DLL. See PROVIDERS.md.")
    require(not args.trees_only or not args.workers, "--workers needs physics tests")
    require(not args.two_cpus or args.workers, "--two-cpus needs --workers")
    if not args.trees_only:
        require(args.engine, "Full tests need --engine or use --trees-only")
        if x64:
            require(args.reference, "Use --reference to replay the x86 ray origins")
    manifest = args.fixtures / "manifest.json"
    data = json.loads(file(manifest).read_text(encoding="utf8"))
    check_fixtures(args.fixtures, data, args.trees_only)
    fingerprint = sha(manifest)
    if args.reference:
        require(file(args.reference / "inputs.sha256").read_text().strip() == fingerprint,
                "Input sets differ. Use the same fixtures on both targets.")
    new_dir(out)
    (out / "inputs.sha256").write_text(fingerprint + "\n", encoding="ascii")
    shutil.copyfile(tree, out / tree.name)
    if x64:
        helper = args.providers / "x86/dao-speedtree-x86.exe"
        shutil.copyfile(file(helper), out / helper.name)
    for exe in (["trees", "lod"] if x64 else ["trees"]):
        app = file(root / (exe + ".exe"))
        shutil.copyfile(app, out / app.name)
        run(out, out / app.name, args.fixtures, len(data["trees"]),
            log="lod.csv" if exe == "lod" else "trees.log")
    run(out, out / "trees.exe", args.fixtures, len(data["trees"]), "--provider", log="wind.log")
    direct, adapted = out / "direct-wind.bin", out / "provider-wind.bin"
    require(direct.stat().st_size > 0 and direct.read_bytes() == adapted.read_bytes(),
            "Wind matrices, angles or strength diverged from the direct API")
    require((out / "wind.csv").read_bytes() == (out / "provider-wind.csv").read_bytes(),
            "Camera or wind profile changed")
    for exe in (["forest", "forest-control"] if x64 else ["forest"]):
        app = file(root / (exe + ".exe"))
        shutil.copyfile(app, out / app.name)
        run(out, out / app.name, args.fixtures, len(data["trees"]), exe + ".csv", log=exe + ".log")
    if x64:
        require(sha(out / "forest.csv") == sha(out / "forest-control.csv"),
                "Grouped and individual forest updates differ")
    if args.reference:
        for name in ("trees.csv", "wind.csv", "forest.csv"):
            require(sha(out / name) == sha(args.reference / name), name + " differs from x86")
    if args.trees_only:
        print("Tree tests passed in", out)
        return

    tools = Tools(args, out)
    flags, libs = providers(args)
    tree_lib = root / ("SpeedTreeBridge.lib" if x64 else "SpeedTreeRT.lib")
    objects = game_streams(args.engine)
    meshes = file(args.fixtures / "meshes.bin")
    game_units.cloth_output(out)
    for name in ("provider_formats", "provider_cloth"):
        app = tools.exe(name, [ROOT / "tests" / (name + ".cpp")], libs, flags)
        run(out, app, log=name + ".log")

    def link(name, source=None, *, streams=False, trees=False, extra=()):
        deps = libs + (objects if streams else []) + ([tree_lib] if trees else [])
        opts = flags + (["/DDAO_GAME_STREAMS"] if streams else []) + list(extra)
        return tools.exe(name, [ROOT / "probes" / ((source or name) + ".cpp")], deps, opts)

    for name in ("meshes", "game-meshes"):
        app = link(name, "meshes", streams=(name != "meshes"))
        run(out, app, meshes, name + ".csv", log=name + ".log")
    require(sha(out / "meshes.csv") == sha(out / "game-meshes.csv"),
            "Engine streams and test streams disagree")
    run(out, link("cloth", streams=True), meshes, "cloth.csv", log="cloth.log")
    if not x64:
        app = link("recook", "cloth", streams=True, extra=["/DDAO_RECOOK_CONTROL"])
        run(out, app, meshes, "recook.csv", log="recook.log")
        if args.physx284:
            control284(args, tools, meshes)
    run(out, link("motion", trees=True), args.fixtures, len(data["trees"]), log="motion.log")
    app = link("areas")
    for i, record in enumerate(data["areas"]):
        name = f"area{i:04d}"
        require(record["file"] == name + ".bin", "Unexpected area filename")
        source = file(args.fixtures / record["file"])
        require(sha(source) == record["sha256"], "Altered fixture " + name)
        origins = [file(args.reference / (name + ".csv"))] if args.reference else []
        run(out, app, source, name + ".csv", *origins, log=name + ".log")
    if args.workers:
        index = max(range(len(data["areas"])), key=lambda i: data["areas"][i]["actors"])
        area = file(args.fixtures / data["areas"][index]["file"])
        app = link("workers")
        run(out, app, meshes, area, "workers.csv", 90, 5, log="workers.log", timeout=1200)
        if args.two_cpus:
            run(out, app, meshes, area, "two-cpus.csv", 90, 5, "--two-cpus",
                log="two-cpus.log", timeout=1200)
    print("Provider tests passed in", out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    cmds = parser.add_subparsers(required=True)
    builder = cmds.add_parser("build", help="Build helper, bridge and tree probes")
    prep = cmds.add_parser("prepare", help="Collect private test inputs")
    prep.add_argument("--trees-only", action="store_true", help="Only extract tree and wind resources")
    runner = cmds.add_parser("test", help="Test the providers on one architecture")
    for command in (builder, runner):
        command.add_argument("--arch", choices=["x86", "x64"], required=True)
        command.add_argument("--compiler", type=path, help="Directory containing cl.exe and lib.exe")
    for command in (prep, runner):
        command.add_argument("--game", type=path, required=True, help="Original PC installation")
    for command, func in ((builder, build), (prep, prepare), (runner, test)):
        command.set_defaults(func=func)
        command.add_argument("--out", type=path, required=True)
    runner.add_argument("--providers", type=path, required=True, help="Root containing x86 and x64")
    runner.add_argument("--fixtures", type=path, required=True, help="Output of prepare")
    runner.add_argument("--reference", type=path, help="Directory with x86 test output")
    runner.add_argument("--sdk", type=path, help="Original DAO SDK layout for x86")
    runner.add_argument("--engine", type=path, help="Engine build for this architecture")
    runner.add_argument("--physx284", type=path, help="v2.8.4_win root. Enables extra x86 control.")
    runner.add_argument("--trees-only", action="store_true", help="Skip compiling and running physics")
    runner.add_argument("--workers", action="store_true", help="Run fixed-step worker timing trials")
    runner.add_argument("--two-cpus", action="store_true", help="Repeat timings on two logical processors")
    args = parser.parse_args()
    try:
        args.func(args)
    except (ValueError, OSError, RuntimeError, subprocess.TimeoutExpired) as exc:
        raise SystemExit(str(exc)) from exc


if __name__ == "__main__":
    main()
