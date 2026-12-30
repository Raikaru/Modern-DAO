#!/usr/bin/env python3
"""Build a private, data-only campaign directory from installed content."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


def read_route(lines):
    result = []
    seen = set()
    for i, raw in enumerate(lines, start=1):
        line = raw.partition("#")[0].split()
        if not line:
            continue
        if (len(line) != 2 or not re.fullmatch("[a-z0-9_-]{1,32}", line[0])
                or not re.fullmatch("[A-Za-z0-9_-]{1,64}", line[1])
                or line[0] in seen or line[1] == "-"):
            raise ValueError(f"invalid area, waypoint or duplicate resource on line {i}")
        result.append(tuple(line))
        seen.add(line[0])
    if not result:
        raise ValueError("empty route")
    return result


def program(root, name):
    exe = root / (name + (".exe" if os.name == "nt" else ""))
    if not exe.is_file():
        raise ValueError(f"build {name} before converting")
    return exe.resolve()


def check_file(name):
    if not name.is_file() or name.is_symlink() or not name.stat().st_size:
        raise ValueError(f"missing generated data {name.name}")


def prepare(args):
    route = read_route(args.route.read_text(encoding="ascii").splitlines())
    if not 0 <= args.snapshot < len(args.save):
        raise ValueError("snapshot must select one of the input saves, starting at zero")
    if any(not 0 <= value < 2**32 for value in args.state) or not any(args.state):
        raise ValueError("expected four unsigned 32-bit replay words, not all zero")
    game = args.game.resolve(strict=True)
    if not game.is_dir() or any(not save.is_file() for save in args.save):
        raise ValueError("expected a game directory and one or more save files")
    dest = args.output.absolute()
    if dest.exists() or dest.is_symlink():
        raise ValueError("choose a new output directory")
    for forbidden in [game, Path(__file__).resolve().parents[3]]:
        if dest.resolve() == forbidden or forbidden in dest.resolve().parents:
            raise ValueError("keep private data outside the installation and repository")

    world = program(args.converter, "dao_world_collect")
    convert = program(args.converter, "dao_vita_convert")
    collectors = ["item", "interaction", "module", "plot", "worksheet", "objects", "dialog"]
    if args.effects:
        collectors.append("effect")
    tools = {name: program(args.scripts, "dao_" + name + "_collect") for name in collectors}
    check = program(args.host, "dao_route_test") if args.host else None
    module = game / "modules/single player"
    text = ((module / "data/talktables" / f"singleplayer_{args.language}.tlk", "campaign.tlk"),
            (game / "packages/core/data/talktables" / f"core_{args.language}.tlk", "core.tlk"))
    if not (module / "singleplayer.cif").is_file() or not all(t.is_file() for t, _ in text):
        raise ValueError("missing single-player campaign or selected language")

    def run(*command):
        subprocess.run([os.fspath(arg) for arg in command], check=True)

    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent, prefix=".campaign-") as folder:
        base = Path(folder)
        out = base / "campaign"
        out.mkdir(mode=0o700)
        scenes = out / "scenes"
        scenes.mkdir()
        areas = out / "areas"
        run(world, game, base / "world")
        (base / "world/areas").rename(areas)
        run(tools["item"], game, out / "rules.dvi", *args.save)
        run(tools["interaction"], game, areas, out / "rules.dva")
        run(tools["module"], game, module / "singleplayer.cif", out / "rules.dvm")
        run(tools["plot"], game, out / "rules.dvp", *args.save)
        run(tools["plot"], "--bank", game, out / "rules.dvs")
        run(tools["worksheet"], game, out / "rules.dvg")
        inventory = ["--inventory"] if args.inventory else []
        run(tools["objects"], game, out / "rules.dvg", out / "rules.dvo", *inventory, *args.save)
        run(tools["dialog"], game, out / "rules.dvc")
        if args.effects:
            run(tools["effect"], out / "rules.dve", *args.save)
            check_file(out / "rules.dve")
        for extension in ("dvi", "dva", "dvm", "dvp", "dvs", "dvg", "dvo", "dvc"):
            check_file(out / ("rules." + extension))
        for source, target in text:
            shutil.copyfile(source, out / target)
            check_file(out / target)
        for index, (area, waypoint) in enumerate(route):
            check_file(areas / (area + ".daw"))
            command = [convert, "--game", game, "--out", scenes, "--resource", area,
                       "--bc", "--packed-collision",
                       "--player-lod", str(args.lod), "--max-texture", str(args.max_texture)]
            if not index and args.saved_position:
                # The converter verifies the area's layout and tag. Let
                # it place both the leader and follower from that save.
                command.extend(["--save", args.save[args.snapshot]])
            else:
                command.extend(["--waypoint", waypoint])
                if args.saved_player or args.with_companion:
                    command.extend(["--party-save", args.save[args.snapshot]])
            if args.saved_player:
                command.append("--saved-player")
            if args.full_party:
                command.append("--full-party")
            elif args.with_companion:
                command.append("--with-companion")
            if args.area_actors:
                command.extend(["--area-actors", str(args.area_actors), "--resident-lod", str(args.resident_lod)])
                if args.actor_instances:
                    command.extend(["--actor-instances", str(args.actor_instances)])
                if args.inactive_actors:
                    command.append("--inactive-actors")
            if args.allow_missing_actors:
                command.append("--allow-missing-actors")
            if args.placeables:
                command.append("--placeables")
            if args.combat_motions:
                command.append("--combat-motions")
            for motion in args.motion:
                command.extend(["--motion", motion])
            if not args.keep_geometry:
                command.append("--simplify")
            run(*command)
            for ext in (".bin", ".dav"):
                check_file(scenes / (area + ext))
        first, waypoint = route[0]
        start = ("DAO-START-1", first, "-" if args.saved_position else waypoint, args.snapshot, *args.state)
        if args.area_actors:
            start += ("placed-actors",)
        (out / "start.txt").write_bytes((" ".join(map(str, start)) + "\n").encode("ascii"))
        if check:
            for area, _ in route:
                run(check, out, area)
            run(check, out)
            run(check, out, "--menus")
            if args.test_doors:
                run(check, out, "--round-trip")
                run(check, out, "--refuse")
        if dest.exists() or dest.is_symlink():
            raise ValueError("output appeared during conversion")
        out.rename(dest)
    size = sum(p.stat().st_size for p in dest.rglob("*") if p.is_file())
    print(f"Prepared {len(route)} private scenes, {size:,} bytes. Keep all data out of the VPK.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("game", "scripts", "converter", "route", "output"):
        parser.add_argument("--" + arg, type=Path, required=True)
    parser.add_argument("--save", type=Path, action="append", required=True)
    parser.add_argument("--snapshot", type=int, default=0)
    parser.add_argument("--language", default="en-us")
    parser.add_argument("--host", type=Path, help="directory containing dao_route_test")
    parser.add_argument("--test-doors", action="store_true", help="require reciprocal walk and recovery tests")
    parser.add_argument("--lod", type=int, choices=(0, 2, 3), default=2)
    parser.add_argument("--max-texture", type=int, choices=(64, 128, 256, 512, 1024, 2048), default=128)
    parser.add_argument("--keep-geometry", action="store_true", help="disable geometric simplification")
    parser.add_argument("--saved-player", action="store_true", help="read character art from the selected save")
    parser.add_argument("--saved-position", action="store_true",
                        help="start the first area at the saved player position instead of the listed waypoint")
    parser.add_argument("--combat-motions", action="store_true", help="pack weapon actions and hit reactions")
    parser.add_argument("--motion", action="append", default=[], help="additional animation row, node or resource")
    parser.add_argument("--with-companion", action="store_true")
    parser.add_argument("--full-party", action="store_true",
                        help="include all active saved party rigs, equipment IDs and inventory")
    parser.add_argument("--area-actors", type=int, choices=range(1,13))
    parser.add_argument("--actor-instances", type=int, choices=range(1,53), metavar="1..52",
                        help="place up to this many extra actors that share an existing rig")
    parser.add_argument("--resident-lod", type=int, choices=(0, 2, 3), default=3)
    parser.add_argument("--inactive-actors", action="store_true",
                        help="include dormant NPCs that scripts can activate")
    parser.add_argument("--allow-missing-actors", action="store_true")
    parser.add_argument("--placeables", action="store_true", help="convert supported door records and geometry")
    parser.add_argument("--effects", action="store_true", help="read the saved script effect lists")
    parser.add_argument("--inventory", action="store_true", help="include saved inventories and equipment")
    parser.add_argument("--state", nargs=4, type=int, metavar="WORD",
                        default=(391500077, 613566701, 858993401, 943651322),
                        help="four simulation RNG words for a repeatable replay")
    args = parser.parse_args()
    if args.full_party:
        args.saved_player = args.with_companion = args.inventory = True
    if args.test_doors and not args.host:
        parser.error("--test-doors requires --host")
    if args.inactive_actors and not args.area_actors:
        parser.error("--inactive-actors requires --area-actors")
    if args.actor_instances and not args.area_actors:
        parser.error("--actor-instances requires --area-actors")
    if args.saved_position and not args.saved_player:
        parser.error("--saved-position requires --saved-player or --full-party")
    if len(args.motion) > 16 or any(not re.fullmatch(r"[A-Za-z0-9_.-]{1,63}", name) for name in args.motion):
        parser.error("expected at most 16 animation rows, nodes or resource names")
    if args.allow_missing_actors and not (args.with_companion or args.area_actors):
        parser.error("--allow-missing-actors requires --area-actors or --with-companion")
    if not re.fullmatch("[a-z]{2}-[a-z]{2}", args.language):
        parser.error("expected a language code such as en-us")
    os.umask(0o077)
    try:
        prepare(args)
    except subprocess.CalledProcessError as exc:
        sys.exit(f"{Path(exc.cmd[0]).name} stopped with exit code {exc.returncode}")
    except (ValueError, OSError) as exc:
        sys.exit(str(exc))


if __name__ == "__main__":
    main()
