"""Inventory direct physics dependencies and check a built Linux campaign.

Run after Ninja builds dao_game. The source inventory is intentionally
conservative. A guarded implementation will still appear in it. The build
check also reads compiler dependency records and the ELF dynamic section.
"""
import argparse
from collections import Counter
import csv
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
TOKEN = re.compile(r'\b(?:Nx[A-Z]\w*|NXU(?:_\w+)?|NX_[A-Z0-9_]+|NX64|PhysXLoader|PhysXCore|'
                   r'PhysXSimulation|DAO_PHYSX_ROOT|DAO_CAMPAIGN_BOX3D_AUDIT|GetNx(?:Actor|Controller))\b')
LINK = re.compile(r'lib(?:PhysX(?:Loader|Core)|Nx(?:Cooking|Character))\.so(?:\.\d+)*\b', re.I)
HEADER = re.compile(r'/(?:Nx[A-Z][^/]*|NXU_[^/]*|PhysXLoader)\.h$|/include/PhysX/|/ThirdParty_PhysX/')
COMMENT = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:[^"\\]|\\.)*"|\'(?:[^\'\\]|\\.)*\'', re.S)
VENDOR_CALL = re.compile(r'\b(?:NxCreate\w+|NxInitCooking|NxCloseCooking|NxGetCookingLib|NxCook\w+)')
BUILD_FLAG = re.compile(r'(?<!\w)(?:-DNX64\b|dao_nxu[./]|libdao_nxu\.a|/[^ \n]*/include/PhysX/)')


def require(ok, message):
    if not ok:
        raise ValueError(message)


def inventory():
    # Ignore address and type annotations in comments, keep includes intact.
    def retain(m):
        return "" if m.group(0).startswith("/") else m.group(0)

    for directory in ("source/include", "source/src", "native", "probes"):
        for p in sorted((ROOT / directory).rglob("*")):
            if p.suffix not in (".cpp", ".h", ".hpp", ".cc", ".inl", ".cmake") and p.name != "CMakeLists.txt":
                continue
            rel = p.relative_to(ROOT).as_posix()
            text = p.read_text(encoding="utf-8", errors="replace")
            if not TOKEN.search(text):
                continue
            if p.name == "CMakeLists.txt" or p.suffix == ".cmake":
                group = "build selector"
            else:
                text = COMMENT.sub(retain, text)
                if "/ThirdParty_PhysX/" in rel or "/Physics/" in rel or "/Providers/PhysX" in rel:
                    group = "reference or shared physics"
                elif "/PCH/" in rel or rel.endswith("Port/SimulationProvider.h"):
                    group = "selection headers"
                elif rel in ("native/engine/box/opf.cpp", "native/tests/portable_opf.cpp"):
                    # XML uses the historical descriptor names as tag values.
                    group = "serialized PC data"
                elif rel.startswith(("probes/", "native/tests/", "native/benchmarks/")):
                    group = "controls and benchmarks"
                elif rel.startswith("native/engine/box3d_audit."):
                    group = "live reference observer"
                else:
                    group = "outside physics"
            matches = sorted(set(TOKEN.findall(text)))
            if matches:
                yield (rel, group, len(matches), " ".join(matches))


def command(build, *args):
    return subprocess.check_output(args, cwd=build, text=True, errors="replace")


def inspect_build(build, standalone):
    engine = build / "engine/dao_game"
    expected = engine.with_name("campaign-physics.txt").read_text().strip()
    require(expected in ("BOX3D", "PHYSX"), "Invalid provider marker")
    cache = (build / "CMakeCache.txt").read_text()
    require(f"DAO_CAMPAIGN_PHYSICS:STRING={expected}\n" in cache, "Provider marker differs from cache")
    require((build / "build.ninja").is_file(), "A Ninja build is required to verify included headers")
    if standalone:
        require(expected == "BOX3D" and "DAO_PHYSX_ROOT:PATH=\n" in cache, "Expected a standalone Box3D build")
        require(not (build / "physics/profile/.PhysX.conf").exists(), "Unexpected vendor loader profile")

    deps = set()
    active = False
    objects = 0
    for line in command(build, "ninja", "-t", "deps").splitlines():
        if line.startswith("    "):
            if active:
                deps.add(line.strip().replace("\\", "/"))
        else:
            active = line.startswith(("engine/CMakeFiles/dao_game.dir/", "CMakeFiles/dao_collision.dir/"))
            if active:
                require("(VALID)" in line, "Stale object in Ninja database, use a fresh build tree")
                objects += 1
    require(objects and any(path.endswith("/Physics/PhysicsWorld.h") for path in deps),
            "Missing compiler dependency records")
    sdk = sorted(d for d in deps if HEADER.search(d))
    game = command(build, "ninja", "-t", "commands", "engine/dao_game")
    elf = command(build, "readelf", "-dW", str(engine))
    libs = sorted(set(LINK.findall(elf)))
    imports = command(build, "nm", "-uC", str(engine))
    if expected == "BOX3D":
        require(not sdk, "Unexpected SDK headers " + ", ".join(Path(p).name for p in sdk[:5]))
        require("-DDAO_ENGINE_BOX3D" in game and "libdao_collision.a" in game, "Box3D provider missing")
        require(not BUILD_FLAG.search(game) and not LINK.search(game), "Vendor command in Box3D build")
        require(not libs and not VENDOR_CALL.search(imports), "Vendor symbol or library in Box3D binary")
        require(any(d.endswith("/box/api/Physics/PhysicsScene.h") for d in deps), "Wrong scene header")
    else:
        require(sdk and libs, "Missing reference SDK headers or runtime dependencies")
    return expected, objects, len(deps), len(sdk), libs


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--csv", type=Path, help="write the direct source inventory")
    cli.add_argument("--build", type=Path, help="inspect a Ninja build containing engine/dao_game")
    cli.add_argument("--standalone", action="store_true", help="also require an empty PhysX kit setting")
    args = cli.parse_args()
    if args.standalone and not args.build:
        cli.error("--standalone requires --build")
    if args.csv or not args.build:
        rows = list(inventory())
        if args.csv:
            with args.csv.open("w", encoding="utf-8", newline="") as f:
                writer = csv.writer(f, lineterminator="\n")
                writer.writerow(("path", "scope", "distinct_tokens", "tokens"))
                writer.writerows(rows)
        for name, count in sorted(Counter(row[1] for row in rows).items()):
            print(name, count)
        for path, scope, _, _ in rows:
            if scope == "outside physics":
                print("Review", path)
    if args.build:
        provider, objects, headers, vendor, libraries = inspect_build(args.build.resolve(), args.standalone)
        print(provider, f"objects={objects} inputs={headers} vendor_headers={vendor} vendor_libraries={len(libraries)}")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        print(exc, file=sys.stderr)
        sys.exit(1)
