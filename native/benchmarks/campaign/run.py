"""Run paired offline game trials on independent private Xvfb displays."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from report import check_revision, compare, device_profile, require, save_csv, schedule, trial_rows


def plan(args):
    if args.collect_profile:
        require(not (args.uhd or args.inventory_check or args.movement or args.sustained
                     or args.pair or args.counts or args.smoke),
                "Profile collection uses its own unscored schedule")
        return [dict(tag="t" + str(index), backend="direct", area=area, resolution="1920x1080")
                for index, area in enumerate(("forest", "indoor"), 1)]
    trials = list(schedule(args.uhd, args.inventory_check, args.movement,
                           args.baseline is not None, sustained=args.sustained))
    if args.pair:
        trials = [trial for trial in trials if trial["tag"][:-1] == args.pair]
        require(len(trials) == 2, "Unknown pair for the selected experiment")
    elif args.smoke:
        trials = trials[:2]
    elif args.counts:
        require(not args.uhd, "Call diagnostics use 1080p")
        trials = [trial for trial in trials[:8] if trial["resolution"] == "1920x1080"]
    return trials


def check_profiles(folder):
    raw = list((folder / "profiles").glob("*.profraw"))
    require(raw and all(path.stat().st_size > 0 for path in raw),
            f"{folder.name} missing profile data. Use a Clang -fprofile-generate build")


def run(args):
    os.umask(0o077)
    trials = plan(args)
    xvfb = shutil.which("xvfb-run")
    require(xvfb and shutil.which("xauth"), "Install Xvfb and xauth")
    output = args.output.resolve()
    layer = args.layer.resolve()
    require((layer / "VkLayer_DAO_benchmark.json").is_file() and (layer / "libbench.so").is_file(),
            "Specify the folder containing the compiled layer and manifest")
    reference = args.baseline or args.dxvk
    baseline = args.baseline is not None
    sources = (args.indoor, args.forest, args.direct, reference, args.game, args.trees,
               Path(__file__).resolve().parents[3])
    require(not any(output.is_relative_to(p.resolve()) for p in sources if p is not None),
            "Use a new private results directory outside your game, saves, builds and checkout")
    if reference is not None:
        require(args.direct.resolve() != reference.resolve(), "Specify two separate release builds")
    output.mkdir(mode=0o700, parents=True)
    worker = Path(__file__).with_name("trial.py")
    env = dict(os.environ, DAO_PRIVATE_XVFB="1")
    records = []
    profiles = set()
    revisions = {}
    for i, trial in enumerate(trials, 1):
        folder = output / "runs" / trial["tag"]
        folder.mkdir(mode=0o700, parents=True)
        size = trial["resolution"]
        build = getattr(args, trial["backend"])
        source = getattr(args, trial["area"])
        config = dict(trial, game=str(args.game.resolve()), trees=str(args.trees.resolve()),
                      layer=str(layer), build=str(build.resolve()), saves=str(source.resolve()),
                      quick=args.smoke or args.counts, counts=args.counts,
                      compare_revisions=baseline or args.collect_profile, training=args.collect_profile,
                      inventory_check=args.inventory_check, movement=args.movement or args.sustained,
                      sustained=args.sustained, nvml=args.nvml)
        flags = f"-screen 0 {size}x24 -nolisten tcp +extension XTEST -noreset"
        print(f"{i}/{len(trials)} {trial['tag']} {trial['backend']} {trial['area']} {size}", flush=True)
        subprocess.run([xvfb, "-a", "-s", flags, sys.executable, "-B", str(worker), str(folder)],
                       env=env, input=json.dumps(config), text=True, check=True)
        profiles.add(device_profile(folder, trial))
        if baseline or args.collect_profile:
            check_revision(folder, trial["backend"], revisions)
        require(len(profiles) == 1, "Device, timestamp properties or output format changed")
        if args.collect_profile:
            check_profiles(folder)
        elif args.counts:
            require((folder / "calls.csv").is_file(), "Pass the calls subdirectory as --layer for --counts")
        elif not args.smoke:
            for row in trial_rows(folder, trial):
                print(f"  {row['workload']} {row['fps']:.1f} FPS, 1% low {row['low1_fps']:.1f}", flush=True)
                records.append(row)
    if records and not args.pair:
        compare(records, args.uhd, args.inventory_check, args.movement, baseline, sustained=args.sustained)
        save_csv(records, output / "timings.csv")
    print(f"Review the private captures in {output / 'runs'} before using any results")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--direct", type=Path, required=True, help="Direct game CMake build directory")
    reference = parser.add_mutually_exclusive_group(required=True)
    reference.add_argument("--dxvk", type=Path, help="DXVK Native game CMake build directory")
    reference.add_argument("--baseline", type=Path, help="Earlier direct Vulkan game build directory")
    reference.add_argument("--collect-profile", action="store_true",
                           help="Collect private Clang profiles from two unscored direct game launches")
    parser.add_argument("--layer", type=Path, required=True, help="Built benchmark layer directory")
    parser.add_argument("--game", type=Path, required=True, help="PC game installation")
    parser.add_argument("--trees", type=Path, required=True, help="Converted tree cache")
    parser.add_argument("--indoor", type=Path, required=True, help="Characters folder with one Elven Ruins save")
    parser.add_argument("--forest", type=Path, required=True, help="Characters folder with one Forest Clearing save")
    parser.add_argument("--output", type=Path, required=True, help="New private results directory")
    parser.add_argument("--nvml", action="store_true", help="Sample the first NVIDIA GPU at 2 Hz")
    experiment = parser.add_mutually_exclusive_group()
    experiment.add_argument("--uhd", action="store_true", help="Run a separate 16-trial 4K comparison")
    experiment.add_argument("--inventory-check", action="store_true",
                            help="Eight 1080p trials with repeated inventory transitions after timing")
    experiment.add_argument("--movement", action="store_true",
                            help="Measure running while turning at 1080p in 16 separate launches")
    experiment.add_argument("--sustained", action="store_true",
                            help="Run eight 60-second movement windows at 1080p")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--counts", action="store_true", help="Four 1080p diagnostics, no scored timings")
    mode.add_argument("--smoke", action="store_true", help="Only check two short forest trials, no aggregate CSV")
    mode.add_argument("--pair", help="Repeat an entire pair in the original order, e.g. r4p3, in a new directory")
    try:
        options = parser.parse_args()
        if options.baseline and options.counts:
            parser.error("The call-count experiment requires --dxvk")
        if (options.inventory_check or options.movement or options.sustained) and (options.smoke or options.counts):
            parser.error("Inventory and movement experiments cannot be combined with --smoke or --counts")
        run(options)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        sys.exit(str(exc))
