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

from templates import write_templates


LODS = (0, 2, 3)
TEXTURE_SIZES = (64, 128, 256, 512, 1024, 2048)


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


def actor_previews(values, route):
    """Identify a traveling model by the original placement, never by a live ID."""
    areas = {area for area, _ in route}
    result = {}
    for key in values:
        area, separator, record = key.partition(":")
        if area not in areas or not separator or not re.fullmatch("0|[1-9][0-9]{0,9}", record):
            raise ValueError("each traveler needs a route area and an unsigned record number")
        rows = result.setdefault(area, [])
        if int(record) >= 2**32-1 or record in rows:
            raise ValueError("invalid or duplicate traveler record")
        rows.append(record)
    return result


def placement_limits(values, placements, choices, default, flag):
    """Resolve optional global and per-area settings for placed actors only."""
    selected = {}
    for value in values:
        area, separator, limit = value.rpartition(":")
        if not placements or (separator and area not in placements):
            raise ValueError(f"{flag} requires a matching --placed-preview")
        if area in selected or limit not in {str(n) for n in choices}:
            raise ValueError(f"duplicate or invalid {flag}, expected one of {choices}")
        selected[area] = int(limit)
    return {area: selected.get(area, selected.get("", default)) for area in placements}


def actor_motion_options(values, route):
    """Select extra full-body animations by original actor placement."""
    areas = {area for area, _ in route}
    selected = {}
    result = {}
    for value in values:
        area, sep, pair = value.partition(":")
        record, _, row = pair.partition(":")
        if (not sep or area not in areas or not re.fullmatch("0|[1-9][0-9]{0,4}", record)
                or not re.fullmatch("[1-9][0-9]{0,9}", row)
                or int(record) >= 65536 or int(row) >= 2**32-1):
            raise ValueError("expected a route area, creature record and animation row")
        actors = selected.setdefault(area, {})
        rows = actors.setdefault(record, set())
        if len(actors) > 64 or len(rows) == 32 or row in rows:
            raise ValueError("duplicate or excessive actor motions")
        rows.add(row)
        result.setdefault(area, []).extend(("--actor-motion", pair))
    return result


def paired_options(hero, records, appearances, fps=None):
    """Only send sync trees to converters that requested a receiving rig."""
    result = ["--paired-motions"] if hero else []
    for record in records:
        result.extend(("--paired-actor", record))
    if result:
        for row in appearances:
            result.extend(("--sync-appearance", str(row)))
        if fps:
            result.extend(("--paired-motion-fps", str(fps)))
    return result


def check_file(name):
    if not name.is_file() or name.is_symlink() or not name.stat().st_size:
        raise ValueError(f"missing generated data {name.name}")


def prepare(args):
    route = read_route(args.route.read_text(encoding="ascii").splitlines())
    previews = actor_previews(args.actor_preview, route)
    placements = actor_previews(args.placed_preview, route)
    placed_lods = placement_limits(args.placed_lod, placements, LODS, args.lod, "--placed-lod")
    placed_sizes = placement_limits(args.placed_max_texture, placements, TEXTURE_SIZES,
                                    args.max_texture, "--placed-max-texture")
    paired = actor_previews(args.paired_actor, route)
    extra_clips = actor_motion_options(args.actor_motion, route)
    if any(set(records).intersection(placements.get(name, [])) for name, records in previews.items()):
        raise ValueError("a placed actor and a traveler cannot share the same source record")
    if not args.new_game and not 0 <= args.snapshot < len(args.save):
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
    collectors = ["item", "interaction", "module", "plot", "worksheet", "dialog"]
    if not args.new_game:
        collectors.append("objects")
    if args.templates:
        collectors.append("actor")
    if args.effects:
        collectors.append("effect")
    tools = {name: program(args.scripts, "dao_" + name + "_collect") for name in collectors}
    check = program(args.host, "dao_origin_test" if args.new_game else "dao_route_test") if args.host else None
    if args.new_game:
        hero_tool = program(args.creation or args.scripts, "dao_creation_collect")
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
        run(tools["item"], game, out / "rules.dvi", *(["--new-game"] if args.new_game else args.save))
        run(tools["worksheet"], game, out / "rules.dvg")
        run(tools["interaction"], game, areas, out / "rules.dva",
            *([out / "rules.dvg"] if args.new_game else []))
        run(tools["module"], game, module / "singleplayer.cif", out / "rules.dvm")
        run(tools["plot"], game, out / "rules.dvp", *args.save)
        run(tools["plot"], "--bank", game, out / "rules.dvs")
        if args.templates:
            creature_files = []
            for area, _ in route:
                # Existing standalone save conversions can opt into DVT
                # sidecars. A new campaign stores all template entries in
                # one indexed object file, without any source save.
                actor = (base if args.new_game else areas) / (area + ".dvt")
                run(tools["actor"], game, out / "rules.dvg", areas, actor, area)
                check_file(actor)
                creature_files.append((area, actor))
        if args.new_game:
            hero = base / "rules.dvh"
            run(hero_tool, game, out / "rules.dvg", hero)
            write_templates(out / "rules.dvo", hero, creature_files)
        else:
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
        motions = [arg for key in args.motion for arg in ("--motion", key)]
        if args.alternate_weapons:
            motions.append("--alternate-weapons")
        if args.new_game:
            partner = paired_options(args.paired_motions, (), args.sync_appearance, args.paired_motion_fps)
            run(convert, "--game", game, "--out", out, "--dalish-avatars",
                "--player-lod", str(args.lod), "--max-texture", str(args.max_texture), *motions, *partner)
            classes = ("av1", "av3") if args.alternate_weapons else ("av0",)
            sets = [{p.stem[3:] for p in scenes.glob(prefix + "*.dav")} for prefix in classes]
            if not sets[0] or any(presets != sets[0] for presets in sets):
                raise ValueError("missing or mismatched converted appearances")
            for flag, actors in (("--actor-preview", previews), ("--placed-preview", placements)):
                for source_area, records in actors.items():
                    options = [v for record in records for v in (flag, record)]
                    local = flag == "--placed-preview"
                    if local and args.resident_motion_fps:
                        options.extend(("--resident-motion-fps", str(args.resident_motion_fps)))
                    travel = not local and args.paired_motions
                    marked = [r for r in records if r in paired.get(source_area, ())]
                    options.extend(paired_options(travel, marked, args.sync_appearance, args.paired_motion_fps))
                    options.extend(extra_clips.get(source_area, ()))
                    lod = placed_lods[source_area] if local else args.lod
                    size = placed_sizes[source_area] if local else args.max_texture
                    run(convert, "--game", game, "--out", out, "--resource", source_area, *options,
                        "--player-lod", str(lod), "--max-texture", str(size), *motions)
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
                if args.resident_motion_fps:
                    command.extend(["--resident-motion-fps", str(args.resident_motion_fps)])
            if args.allow_missing_actors:
                command.append("--allow-missing-actors")
            if args.placeables:
                command.append("--placeables")
            if args.combat_motions:
                command.append("--combat-motions")
            if args.avatar_placeholder:
                command.append("--avatar-placeholder")
            # New-game scenes carry a placeholder hero. Give the additional
            # tracks to the installed avatars and selected placements only.
            command.extend(paired_options(args.paired_motions and not args.new_game,
                                          paired.get(area, ()), args.sync_appearance, args.paired_motion_fps))
            command.extend(extra_clips.get(area, ()))
            command.extend(motions)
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
        if check and args.new_game:
            run(check, out)
        elif check:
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
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--save", type=Path, action="append", default=[])
    source.add_argument("--new-game", action="store_true", help="start with character creation and no save")
    parser.add_argument("--creation", type=Path, help="directory containing dao_creation_collect")
    parser.add_argument("--actor-preview", action="append", metavar="AREA:RECORD", default=[],
                        help="pack one placed character for travel with the party, repeatable")
    parser.add_argument("--placed-preview", action="append", metavar="AREA:RECORD", default=[],
                        help="include a local actor by placement, even with a duplicate tag")
    parser.add_argument("--placed-lod", action="append", metavar="[AREA:]LOD", default=[],
                        help="override --lod for local actor previews, globally or for one area")
    parser.add_argument("--placed-max-texture", action="append", metavar="[AREA:]PIXELS", default=[],
                        help="override --max-texture for local actor previews, globally or for one area")
    parser.add_argument("--templates", action="store_true", help="include installed area gear and abilities")
    parser.add_argument("--snapshot", type=int, default=0)
    parser.add_argument("--language", default="en-us")
    parser.add_argument("--host", type=Path, help="directory containing dao_route_test and dao_origin_test")
    parser.add_argument("--test-doors", action="store_true", help="require reciprocal walk and recovery tests")
    parser.add_argument("--lod", type=int, choices=LODS, default=2)
    parser.add_argument("--max-texture", type=int, choices=TEXTURE_SIZES, default=128)
    parser.add_argument("--keep-geometry", action="store_true", help="disable geometric simplification")
    parser.add_argument("--saved-player", action="store_true", help="read character art from the selected save")
    parser.add_argument("--saved-position", action="store_true",
                        help="start the first area at the saved player position instead of the listed waypoint")
    parser.add_argument("--combat-motions", action="store_true", help="pack weapon actions and hit reactions")
    parser.add_argument("--avatar-placeholder", action="store_true",
                        help="omit redundant action clips for the new-game area's temporary player")
    parser.add_argument("--paired-motions", action="store_true",
                        help="pack deathblows and Overwhelm on heroes and travelling actor previews")
    parser.add_argument("--paired-actor", action="append", default=[], metavar="AREA:RECORD",
                        help="include paired actions for this resident or placed preview")
    parser.add_argument("--sync-appearance", action="append", type=int, default=[], metavar="APR",
                        help="add partner-specific reaction tracks from an appearance's sync tree")
    parser.add_argument("--paired-motion-fps", type=int, choices=range(10,31), metavar="10..30",
                        help="cap paired pose sampling only; new campaigns default to 15")
    parser.add_argument("--alternate-weapons", action="store_true",
                        help="pack both weapon sets for new heroes and placed creatures")
    parser.add_argument("--motion", action="append", default=[], help="additional animation row, node or resource")
    parser.add_argument("--actor-motion", action="append", default=[], metavar="AREA:RECORD:ROW",
                        help="add an animation row to a single placed creature template")
    parser.add_argument("--with-companion", action="store_true")
    parser.add_argument("--full-party", action="store_true",
                        help="include all active saved party rigs, equipment IDs and inventory")
    parser.add_argument("--area-actors", type=int, choices=range(1,13))
    parser.add_argument("--actor-instances", type=int, choices=range(1,53), metavar="1..52",
                        help="place up to this many extra actors that share an existing rig")
    parser.add_argument("--resident-lod", type=int, choices=LODS, default=3)
    parser.add_argument("--resident-motion-fps", type=int, choices=range(10, 31), metavar="10..30")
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
    if args.avatar_placeholder and not args.new_game:
        parser.error("--avatar-placeholder requires --new-game")
    if args.new_game:
        if any((args.full_party, args.with_companion, args.saved_player, args.saved_position, args.inventory,
                args.effects, args.snapshot, args.test_doors)):
            parser.error("save import and saved door checks are incompatible with --new-game")
        args.templates = args.combat_motions = args.inactive_actors = args.placeables = True
        args.area_actors = args.area_actors or 12
        args.actor_instances = args.actor_instances or 52
        if args.paired_motions or args.paired_actor:
            args.paired_motion_fps = args.paired_motion_fps or 15
        if args.alternate_weapons and not args.resident_motion_fps:
            # Leave room in the 4 MiB area motion file for the second
            # weapon tree. Hero and travel previews keep 30 Hz sampling.
            args.resident_motion_fps = 10
        if not args.motion:
            # Installed gait and weapon transition rows. The converter
            # resolves authored clips separately for each actor.
            args.motion = "56 70 100 101 108 109 110 111 177 178".split()
            if args.alternate_weapons:
                args.motion.extend(("250", "3", "2021"))
    elif args.alternate_weapons:
        parser.error("--alternate-weapons requires --new-game")
    elif args.creation or args.actor_preview or args.placed_preview:
        parser.error("--creation, --actor-preview and --placed-preview require --new-game")
    if args.full_party:
        args.saved_player = args.with_companion = args.inventory = True
    if (args.paired_actor or args.actor_motion) and not args.area_actors:
        parser.error("actor-specific clips require --area-actors or --new-game")
    if (args.sync_appearance or args.paired_motion_fps) and not (args.paired_motions or args.paired_actor):
        parser.error("paired animation options require --paired-motions or --paired-actor")
    if len(set(args.sync_appearance)) != len(args.sync_appearance) or len(args.sync_appearance) > 16 or any(
            not 0 <= row < 65535 for row in args.sync_appearance):
        parser.error("expected up to 16 different sync appearance IDs between 0 and 65534")
    if args.test_doors and not args.host:
        parser.error("--test-doors requires --host")
    if args.templates and not args.new_game and not args.inventory:
        parser.error("--templates requires --inventory or --new-game")
    has_motions = args.motion or args.combat_motions or args.paired_motions or args.paired_actor or args.actor_motion
    if args.resident_motion_fps and not (args.area_actors and has_motions):
        parser.error("--resident-motion-fps requires placed actors and motion clips")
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
