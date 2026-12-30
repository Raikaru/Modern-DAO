"""Run or audit the staged Linux campaign workloads. Never modify the original profile."""
import argparse
from contextlib import ExitStack
from dataclasses import dataclass
import json
import math
import os
from pathlib import Path
from statistics import fmean, median
import subprocess
import sys
import time

from report import (check_revision, device_profile, frame_stats, read_frames, require,
                    save_csv, telemetry)
from run import check_profiles
from trial import Trial

# The short runs stop before a low-level party is usually overwhelmed.
# Longer combat samples are a separate workload with a party health floor.
SCENES = {"market": 60, "gates": 5, "palace": 5, "gates_stress": 24, "palace_stress": 24}
RESOLUTION = "1920x1080"

# Disable only the named work in the baseline. Launches share the exact
# same executable, renderer library and compiler profile.
LOOKUP_SETTINGS = ("object_lookup", "archive_sweep", "material_plan")
LOOKUP_TESTS = {
    "objects": {"object_lookup"},
    "archives": {"archive_sweep"},
    "materials": {"material_plan"},
    "both": {"object_lookup", "archive_sweep"},
}


def lookup_settings(mode, backend):
    require(mode in LOOKUP_TESTS and backend in ("baseline", "direct"), "Unknown lookup comparison")
    disabled = LOOKUP_TESTS[mode] if backend == "baseline" else ()
    return {key: "0" if key in disabled else "1" for key in LOOKUP_SETTINGS}


def check_lookup_fields(row, mode, backend):
    if mode is None:
        require("lookup_test" not in row and all(key not in row for key in LOOKUP_SETTINGS),
                "Use --lookup-test for comparisons within one build")
        return {}
    settings = lookup_settings(mode, backend)
    require(row.get("lookup_test") == mode and all(row.get(k) == v for k, v in settings.items()),
            "Unexpected lookup comparison settings")
    return settings


def check_trial_build(folder, test, revisions, lookup_test=None):
    """Keep two-build checks strict. A switch comparison must use one build throughout."""
    meta = json.loads((folder / "trial.json").read_text(encoding="utf-8"))
    settings = check_lookup_fields(meta, lookup_test, test["backend"])
    if settings:
        expected = "bench: " + " ".join(f"{k}={v}" for k, v in settings.items())
        with (folder / "game.log").open(errors="replace") as log:
            markers = [line.rstrip() for line in log if line.startswith("bench: object_lookup=")]
        require(markers == [expected], f"{folder.name} expected one matching lookup marker")
        check_revision(folder, "shared", revisions)
    else:
        check_revision(folder, test["backend"], revisions)
    return settings


def warm_seconds(area):
    return 7 if area == "market" else 3 if area.endswith("_stress") else 1


def party_visible(status):
    return status["spread"] > 20 and status["portrait"] >= 80


@dataclass(frozen=True, slots=True)
class Sample:
    ns: int
    mode: int
    paused: int
    alive: int
    hostile: int
    fighting: int
    nearby: int
    close_fighting: int
    dead: int
    health: int
    player_hp: int
    x: float
    y: float


def samples(log):
    for line in log.splitlines():
        if line.startswith("scene sample "):
            fields = line.split()[2:]
            require(len(fields) == 13, "Incomplete scenario sample")
            yield Sample(*map(int, fields[:11]), *map(float, fields[11:]))


def activity(log, area, window):
    start, end = window["start"], window["end"]
    protected = area.endswith("_stress")
    area = area.removesuffix("_stress")
    floors = [int(line.split()[2]) for line in log.splitlines() if line.startswith("scene protection ")]
    require((len(floors) == 1 and floors[0] >= 1) if protected else not floors,
            "Unexpected party protection settings")
    require(log.count("scene entered ") == 1 and f"scene entered {area} " in log,
            "Missing destination or different scenario")
    require(log.count("scene transition ") == 1 and f"scene transition {area} 1" in log,
            "Expected one successful transition from the starting save")
    active = [s for s in samples(log) if start <= s.ns <= end]
    require(active and all(s.player_hp > 0 for s in active), "Missing or incapacitated player")
    require(all(s.alive >= s.nearby >= s.close_fighting >= 0 and
                s.alive >= s.fighting >= s.close_fighting and 0 <= s.hostile <= s.alive
                for s in active), "Inconsistent creature counts")
    times = [start, *(s.ns for s in active), end]
    require(all(0 <= b - a <= 1_000_000_000 for a, b in zip(times, times[1:])),
            "Missing gameplay samples")
    for line in log.splitlines():
        if line.startswith("scene mode "):
            _, _, ns, mode = line.split()
            require(not start <= int(ns) <= end or int(mode) in (0, 1), "Left gameplay during measurement")
    require(not any(s.paused for s in active), "Game was paused")
    distance = 0.0
    if area == "market":
        distance = sum(math.hypot(b.x - a.x, b.y - a.y) for a, b in zip(active, active[1:]))
        require(all(s.mode == 0 and s.alive >= 60 for s in active), "Expected a crowded marketplace")
        require(distance > (end - start) / 1e9, "Party stationary during market run")
    else:
        require(all(s.mode == 1 and s.hostile > 0 and s.close_fighting > 0 for s in active),
                "Combat was not sustained")
        require(max(s.close_fighting for s in active) >= 10, "Too few nearby combatants")
        require(len({(s.dead, s.health) for s in active}) > 1, "No health or death changes")
    return dict(protected_actors=sum(floors), activity_samples=len(active), market_distance=distance,
                median_alive=median(s.alive for s in active),
                median_nearby=median(s.nearby for s in active), max_hostile=max(s.hostile for s in active),
                median_fighting=median(s.fighting for s in active),
                median_close_fighting=median(s.close_fighting for s in active),
                peak_close_fighting=max(s.close_fighting for s in active),
                health_changes=sum((a.health, a.dead) != (b.health, b.dead) for a, b in zip(active, active[1:])))


def cpu_layout(allowed=None, sysfs=Path("/sys"), cgroup=Path("/proc/self/cgroup")):
    """Record the launcher's allocation without persisting host or cgroup identifiers."""
    result = dict(logical_cpus=None, reported_cores=None, quota_cpus=None)
    try:
        cpus = os.sched_getaffinity(0) if allowed is None else allowed
        result["logical_cpus"] = len(cpus)
        # The sibling list identifies a core even with one sibling excluded
        # by affinity. Do not divide by the machine's advertised SMT width.
        root = sysfs / "devices/system/cpu"
        groups = {(root / f"cpu{i}/topology/thread_siblings_list").read_text().strip() for i in cpus}
        if groups and "" not in groups:
            result["reported_cores"] = len(groups)
    except (AttributeError, OSError):
        pass
    try:
        # A parent may cap the worker even if its own cgroup says 'max'.
        group = next(line[3:] for line in cgroup.read_text().splitlines() if line.startswith("0::/"))
        if ".." in Path(group).parts:
            return result
        root = sysfs / "fs/cgroup"
        current = root.joinpath(group.lstrip("/"))
        limits = []
        seen = False
        while True:
            try:
                quota, period = (current / "cpu.max").read_text().split()
            except FileNotFoundError:
                if current != root:
                    return result
            else:
                seen = True
                if quota != "max":
                    limits.append(int(quota) / int(period))
            if current == root:
                break
            current = current.parent
        if seen:
            result["quota_cpus"] = min(limits) if limits else "max"
    except (OSError, StopIteration, ValueError, ZeroDivisionError):
        pass
    return result


def scheduler_state(pid):
    """Read counters for our own child outside the timed interval."""
    pressure = None
    threads = {}
    try:
        for line in Path("/proc/pressure/cpu").read_text().splitlines():
            if line.startswith("some "):
                pressure = int(line.split("total=")[1])  # microseconds
    except (OSError, ValueError, IndexError):
        pass
    try:
        for path in (Path("/proc") / str(pid) / "task").glob("*/schedstat"):
            try:
                cpu, wait, *_ = map(int, path.read_text().split())
                threads[path.parent.name] = cpu, wait  # nanoseconds
            except (OSError, ValueError):
                pass
    except OSError:
        pass
    return time.monotonic_ns(), pressure, threads


def scheduler_stats(before, after):
    start, first, old = before
    end, last, new = after
    duration = end - start
    result = dict(cpu_pressure_pct="", busiest_cpu_pct="", busiest_runnable_wait_pct="")
    if duration <= 0:
        return result
    if first is not None and last is not None and last >= first:
        result["cpu_pressure_pct"] = (last - first) * 100_000 / duration
    # Threads that started or ended inside the window have incomplete counts.
    # Select by CPU consumption, independently of the amount of waiting.
    common = old.keys() & new.keys()
    costs = [(new[k][0] - old[k][0], new[k][1] - old[k][1]) for k in common]
    if costs:
        cpu, wait = max(costs)
        if cpu > 0 and wait >= 0:
            result.update(busiest_cpu_pct=100 * cpu / duration, busiest_runnable_wait_pct=100 * wait / duration)
    return result


class ScenarioTrial(Trial):
    def __init__(self, dst, options):
        super().__init__(dst, options)
        self.area = area = options["area"]
        self.env["DAO_SCENARIO"] = area.removesuffix("_stress")
        if options.get("lookup_test"):
            settings = lookup_settings(options["lookup_test"], options["backend"])
            self.env.update({"DAO_" + k.upper(): v for k, v in settings.items()})
            self.meta.update(lookup_test=options["lookup_test"], **settings)
        if options.get("trace_updates"):
            self.env["DAO_TRACE_UPDATES"] = "1"
            self.meta["audit"] = True
            if options.get("check_physics") == "BOX3D":
                self.env["DAO_TRACE_BOX3D"] = "1"
                if options.get("solver_cpu"):
                    self.env["DAO_TRACE_BOX3D_CPU"] = "1"
                    self.meta["solver_cpu"] = True
            if options.get("record_moves"):
                self.env["DAO_CONTROLLER_RECORD"] = str(dst / "moves.csv")
        if options.get("box3d"):
            self.env["DAO_BOX3D_AUDIT"] = "1"
            self.meta["audit"] = True
        if area.endswith("_stress"):
            self.env["DAO_BENCH_PARTY_FLOOR"] = "1"
        self.meta.update(warm=warm_seconds(area), seconds=SCENES[area], cpu_layout=cpu_layout())
        if options.get("training"):
            self.meta.update(seconds=11)
        elif options["quick"]:
            self.meta.update(warm=2, seconds=5)

    def measure(self, label, seconds):
        before = scheduler_state(self.game.pid)
        if self.options.get("trace_updates"):
            from vm_trace import sample_vm
            with sample_vm() as vm:
                super().measure(label, seconds)
            self.meta["vm_samples"] = vm
        else:
            super().measure(label, seconds)
        after = scheduler_state(self.game.pid)
        self.meta["scheduler"] = scheduler_stats(before, after)

    def assess(self, image):
        # The red health bar vanishes during combat. Count pixels on the
        # gold rim of the first portrait in the fixed-size HUD.
        status = super().assess(image)
        corner = image.crop((0, 0, 128, 112)).resize((48, 42))
        gold = 0
        for y in range(40):
            for x in range(46):
                if 15**2 <= (x - 22)**2 + (y - 19)**2 < 21**2:
                    r, g, b = corner.getpixel((x, y))
                    gold += r >= 150 and g >= 100 and r > g and g > b * 1.25
        return dict(status, portrait=gold)

    def expected_counts(self):
        return 3, 1

    def ready(self):
        log = (self.dst / "game.log").read_text(errors="replace")
        if f"scene entered {self.env['DAO_SCENARIO']} " not in log or not log.endswith("\n"):
            return False
        recent = list(samples(log))
        if not recent or recent[-1].paused:
            return False
        current = recent[-1]
        if self.area == "market":
            return current.mode == 0 and current.alive >= 60
        return current.mode == 1 and current.close_fighting >= 10

    def drive(self):
        self.click_resume()
        self.wait(self.ready, 70, "Check starting save, scene files, battle and DAO_CAMPAIGN_SCENARIOS")
        self.controls.move(110, self.h // 2)
        # Let the arrival fade clear before checking the first HUD. Take no
        # screenshots between the warm-up and the last timed present.
        time.sleep(1.5)
        with ExitStack() as release:
            if self.area == "market":
                for key in ("w", "a"):
                    self.controls.key(key, True)
                    release.callback(self.controls.key, key, False)
                self.meta["movement"] = dict(start=time.monotonic_ns(), held=["w", "a"])
            # The level can become active before the loading screen fades.
            # Repeat the unscored check while the same movement keys are held.
            for _ in range(10):
                if party_visible(self.snapshot("before")):
                    break
                time.sleep(.4)
            else:
                raise ValueError("Missing party HUD before measurement")
            time.sleep(self.meta["warm"])
            self.measure(self.area, self.meta["seconds"])
            require(party_visible(self.snapshot("after")), "Missing party HUD after measurement")
            if self.area == "market":
                self.meta["movement"]["end"] = time.monotonic_ns()
        # Let the game poll the key releases before posting its shutdown event.
        if self.area == "market":
            time.sleep(1.8)


def motion_stats(frames, window):
    totals = frame_stats(frames, window, refresh_counts=False)
    valid = [frame for frame in frames if window["start"] <= frame.host_ns <= window["end"]]
    pairs = list(zip(valid, valid[1:]))
    # CPU present times are an independent check on the GPU completion tail.
    host = sorted((b.host_ns - a.host_ns) * 1e-6 for a, b in pairs)
    delays = [b.gpu_ns - a.gpu_ns for a, b in pairs]
    # Compare each launch with its own median. The sum of the middle
    # elements is exactly twice the median even for an even sample count.
    ordered = sorted(delays)
    n = len(ordered)
    twice_median = ordered[(n - 1) // 2] + ordered[n // 2]
    count = longest = streak = 0
    for delay in delays:
        if delay > twice_median:
            count += 1
            streak += 1
            longest = max(longest, streak)
        else:
            streak = 0
    return dict(**totals, host_low1_fps=1000 / fmean(host[-math.ceil(n / 100):]),
                gaps_over_double_median=count, longest_double_median_streak=longest)


ALLOCATION = ("logical_cpus", "reported_cores", "quota_cpus")


def check_allocation(layouts, result):
    # Accept older data only when all runs have the same missing fields.
    layouts.add(tuple(str(result.get(field, "")) for field in ALLOCATION))
    require(len(layouts) == 1, "CPU allocation changed during the comparison")


def row(folder, trial):
    name = trial["tag"]
    area = trial["area"]
    require((folder / "verified").is_file(), f"Incomplete run {name}")
    meta = json.loads((folder / "trial.json").read_text())
    require(all(meta[k] == v for k, v in trial.items()), "Run or build mismatch")
    require(not any(meta.get(k) for k in ("quick", "training", "audit")) and not (folder / "calls.csv").exists(),
            "Diagnostic run")
    require(meta["complete"] and meta["exit"] == 0 and set(meta["windows"]) == {area}, "Incomplete trial")
    required = dict(FullScreen="0", ResolutionWidth="1920", ResolutionHeight="1080", UseVSync="0",
                    TexturePack="1", GraphicsDetailLevel="3", ShowTutorials="0", SoundDisabled="1",
                    AntialiasingLevel="0", EnableFrameBufferEffects="1", UseTrilinearFiltering="0")
    require(all(meta["settings"].get(k) == v for k, v in required.items()), "Settings changed")
    frames = read_frames(folder / "frames.csv", RESOLUTION)
    window = meta["windows"][area]
    start, end = window["start"], window["end"]
    require(meta["seconds"] == SCENES[area] and end - start >= SCENES[area] * 10**9, "Short trial")
    stamps = []
    for key in ("menu", "before", "after"):
        shot = meta["snapshots"][key]
        index = shot["frame"]
        require(1 <= index <= len(frames) and frames[index - 1].capture, "Missing capture")
        if key != "menu":
            require(party_visible(shot), "Missing HUD")
        stamps.append(frames[index - 1].host_ns)
    warm = warm_seconds(area)
    require(meta["warm"] == warm, "Wrong warm-up duration")
    require(stamps[0] < stamps[1] <= start - warm * 10**9 and end < stamps[2], "Wrong capture or warm-up")
    if area == "market":
        move = meta["movement"]
        require(move["held"] == ["w", "a"] and move["start"] <= stamps[1] and move["end"] >= stamps[2],
                "Movement did not span both captures")
    log = (folder / "game.log").read_text(errors="replace")
    tags = ("scene timing ", "scene solver ", "scene solver_cpu ", "scene physics_fetch ")
    require(not any(tag in log for tag in tags) and not (folder / "moves.csv").exists(),
            "Traced updates cannot be scored")
    return dict(pair=name[:-1], order=name[-1], area=area, resolution=RESOLUTION, backend=trial["backend"],
                **motion_stats(frames, window), **telemetry(window), **activity(log, area, window),
                **{k: meta.get("cpu_layout", {}).get(k, "") for k in ALLOCATION},
                **{k: meta.get("scheduler", {}).get(k, "") for k in
                   ("cpu_pressure_pct", "busiest_cpu_pct", "busiest_runnable_wait_pct")})


def schedule(rounds=4):
    areas = list(SCENES)
    for r in range(rounds):
        for slot, area in enumerate(areas[r % len(areas):] + areas[:r % len(areas)]):
            pair = f"d{r + 1}p{slot + 1}"
            order = ("baseline", "direct") if (r + areas.index(area)) % 2 == 0 else ("direct", "baseline")
            for backend, suffix in zip(order, "ab"):
                yield dict(tag=pair + suffix, area=area, backend=backend, resolution=RESOLUTION)


def training_plan():
    # Neither short, unprotected encounter is part of profile collection.
    return [dict(tag=tag, area=area, backend="direct", resolution=RESOLUTION)
            for tag, area in (("mt", "market"), ("pt", "palace_stress"), ("gt", "gates_stress"))]


def gather(root, rounds=4, *, lookup_test=None):
    devices, revisions, layouts = set(), {}, set()
    for test in schedule(rounds):
        folder = root / test["tag"]
        settings = check_trial_build(folder, test, revisions, lookup_test)
        devices.add(device_profile(folder, test))
        require(len(devices) == 1, "Device, timer, image format or present chain changed")
        result = row(folder, test)
        if settings:
            result.update(lookup_test=lookup_test, **settings)
        check_allocation(layouts, result)
        yield result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_mutually_exclusive_group(required=True)
    modes.add_argument("--baseline", type=Path, help="Baseline build for paired trials")
    modes.add_argument("--lookup-test", choices=LOOKUP_TESTS,
                       help="Use --direct for both launches and disable the named optimization in the baseline")
    modes.add_argument("--box3d-audit", action="store_true", help="Replay static queries in a diagnostic build")
    modes.add_argument("--trace-updates", choices=SCENES, help="Trace one unscored game-thread workload")
    modes.add_argument("--collect-profile", action="store_true", help="Collect three private unscored Clang profiles")
    for key in ("direct", "layer", "game", "trees", "saves", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--nvml", action="store_true")
    parser.add_argument("--smoke", action="store_true")
    parser.add_argument("--trace-resolution", choices=(RESOLUTION, "1280x720", "1024x768"),
                        help="Override the display size for an unscored update trace")
    parser.add_argument("--pair", help="Repeat one complete pair in a fresh output directory")
    parser.add_argument("--check-physics", action="store_true",
                        help="Check loaded modules, sample RSS and verify PhysX baseline versus Box3D direct")
    parser.add_argument("--solver-cpu", action="store_true",
                        help="Time Box3D integration and post-step work in an unscored update trace")
    parser.add_argument("--record-moves", action="store_true",
                        help="Record private controller inputs in a DAO_CONTROLLER_RECORD trace build")
    args = parser.parse_args()
    if args.solver_cpu and not args.trace_updates:
        parser.error("--solver-cpu requires an unscored --trace-updates run")
    if args.record_moves and not args.trace_updates:
        parser.error("--record-moves requires an unscored --trace-updates run")
    if args.check_physics and not (args.baseline or args.trace_updates):
        parser.error("Use --check-physics with --baseline or --trace-updates")
    if args.trace_resolution and not args.trace_updates:
        parser.error("--trace-resolution requires --trace-updates")
    os.umask(0o077)
    output = args.output.resolve()
    inputs = [args.direct, args.layer, args.game, args.trees, args.saves, Path(__file__).resolve().parents[3]]
    if args.trace_updates:
        require(not args.pair, "Trace a single workload without --pair")
        plan = [dict(tag="trace", area=args.trace_updates, backend="direct",
                     resolution=args.trace_resolution or RESOLUTION)]
    elif args.box3d_audit:
        require(not args.pair and not args.smoke, "Ray diagnostics have a separate schedule")
        plan = [dict(tag=f"box{i}", area=area, backend="direct", resolution=RESOLUTION)
                for i, area in enumerate(SCENES, 1)]
    elif args.collect_profile:
        require(not args.smoke and not args.pair, "Training has its own unscored schedule")
        plan = training_plan()
    else:
        if args.baseline:
            inputs.append(args.baseline)
            require(args.direct.resolve() != args.baseline.resolve(), "Use separate build trees")
        plan = [test for test in schedule(1 if args.smoke else 4)
                if not args.pair or args.pair == test["tag"][:-1]]
        require(plan, "Unknown pair")
    require(not any(output.is_relative_to(p.resolve()) for p in inputs), "Use a separate results directory")
    output.mkdir(mode=0o700, parents=True)
    print("CPU allocation", cpu_layout(), flush=True)
    revisions, devices, queries = {}, set(), []
    for test in plan:
        dst = output / "runs" / test["tag"]
        dst.mkdir(mode=0o700, parents=True)
        build = args.direct if args.lookup_test else getattr(args, test["backend"])
        config = dict(test, quick=args.smoke, training=args.collect_profile, box3d=args.box3d_audit,
                      trace_updates=bool(args.trace_updates),
                      compare_revisions=True, nvml=args.nvml,
                      build=str(build.resolve()), lookup_test=args.lookup_test,
                      **{key: str(getattr(args, key).resolve()) for key in ("layer", "game", "trees", "saves")})
        if args.check_physics or args.record_moves or args.solver_cpu:
            provider = (Path(config["build"]) / "engine/campaign-physics.txt").read_text().strip()
            require(provider in ("PHYSX", "BOX3D"), "Invalid physics marker")
            if args.baseline:
                expected = "PHYSX" if test["backend"] == "baseline" else "BOX3D"
                require(provider == expected, f"Expected {expected} for {test['backend']}")
            if args.solver_cpu:
                require(provider == "BOX3D", "--solver-cpu requires a standalone Box3D campaign")
            config.update(check_physics=provider, record_moves=args.record_moves, solver_cpu=args.solver_cpu)
        print(test["tag"], test["backend"], test["area"], flush=True)
        flags = f"-screen 0 {test['resolution']}x24 -nolisten tcp +extension XTEST -noreset"
        subprocess.run(["xvfb-run", "-a", "-s", flags, sys.executable, "-B", __file__, "--worker", str(dst)],
                       input=json.dumps(config), text=True, env=dict(os.environ, DAO_PRIVATE_XVFB="1"), check=True)
        check_trial_build(dst, test, revisions, args.lookup_test)
        devices.add(device_profile(dst, test))
        require(len(devices) == 1, "Changed device or presentation settings")
        if args.trace_updates:
            from update_trace import write_trace
            from vm_trace import write_vm_trace
            meta = json.loads((dst / "trial.json").read_text())
            require(meta["audit"] and meta["exit"] == 0 and meta["complete"], "Incomplete timing run")
            log = (dst / "game.log").read_text(errors="replace")
            window = meta["windows"][args.trace_updates]
            activity(log, args.trace_updates, window)
            if args.solver_cpu:
                require("scene solver_cpu " in log, "Missing Box3D CPU timings. Rebuild with DAO_CAMPAIGN_TRACE=ON.")
            if args.record_moves:
                require((dst / "moves.csv").is_file() and (dst / "moves.csv").stat().st_size > 256,
                        "Missing move capture. Rebuild the engine with DAO_CONTROLLER_RECORD=ON.")
            updates = write_trace(log, window, output, read_frames(dst / "frames.csv", test["resolution"]))
            write_vm_trace(meta.get("vm_samples", []), window, updates, output)
        elif args.box3d_audit:
            from box3d_report import summarize
            meta = json.loads((dst / "trial.json").read_text())
            require(meta["audit"] and meta["exit"] == 0 and meta["complete"], "Incomplete audit")
            log = (dst / "game.log").read_text(errors="replace")
            area = test["area"]
            window = meta["windows"][area]
            activity(log, area, window)
            queries.extend(summarize(log, area, window, paired=True))
        elif args.collect_profile:
            check_profiles(dst)
        elif not args.smoke:
            values = row(dst, test)
            print(f"{values['fps']:.1f} FPS, 1% low {values['low1_fps']:.1f}, max {values['worst_ms']:.2f} ms")
    if args.box3d_audit:
        save_csv(queries, output / "static-rays.csv")
    elif (args.baseline or args.lookup_test) and not args.pair and not args.smoke:
        save_csv(list(gather(output / "runs", lookup_test=args.lookup_test)), output / "timings.csv")
    print("Review the private gameplay captures before accepting these measurements.")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--worker"]:
        require(os.getenv("DAO_PRIVATE_XVFB") == "1", "Use the runner")
        ScenarioTrial(Path(sys.argv[2]).resolve(), json.load(sys.stdin)).execute()
    else:
        main()
