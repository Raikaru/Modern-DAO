"""Validate paired game timing logs, write aggregate CSV and compare the two renderers."""
import argparse
from collections import Counter, defaultdict
import csv
from dataclasses import dataclass
import json
import math
from pathlib import Path
import re
from statistics import fmean, geometric_mean, median

BUILDS = ("direct", "dxvk")
REVISIONS = ("direct", "baseline")
WORKLOADS = ("idle", "inventory", "turn")
CASES = (
    ("forest", "1280x800"),
    ("indoor", "1920x1080"),
    ("forest", "1920x1080"),
    ("indoor", "1280x800"),
)
# Each condition occupies each time slot once. Reverse the renderer order
# within each condition on the two middle passes.
ORDERS = ((0, 1, 2, 3), (1, 3, 0, 2), (2, 0, 3, 1), (3, 2, 1, 0))


UHD_CASES = (("forest", "3840x2160"), ("indoor", "3840x2160"))
TWO_AREA_ORDERS = ((0, 1), (1, 0), (0, 1), (1, 0))
MOVEMENT_CASES = (("forest", "1920x1080"), ("indoor", "1920x1080"))
INVENTORY_CASES = (("indoor", "1920x1080"), ("forest", "1920x1080"))
INVENTORY_ORDERS = ((0, 1), (1, 0))
EXTRA_CYCLES = 5
SUSTAINED_SECONDS = 60
FRAME_RATES = (300, 240, 144, 120, 60, 30)


def schedule(uhd=False, inventory_check=False, movement=False, baseline=False, *, sustained=False):
    require(sum((uhd, inventory_check, movement, sustained)) <= 1, "Choose a single experiment")
    cases, orders = (UHD_CASES, TWO_AREA_ORDERS) if uhd else (CASES, ORDERS)
    prefix = "k" if uhd else "r"
    builds = REVISIONS if baseline else BUILDS
    if baseline and not uhd:
        cases, orders, prefix = MOVEMENT_CASES, TWO_AREA_ORDERS, "v"
    if inventory_check:
        cases, orders, prefix = INVENTORY_CASES, INVENTORY_ORDERS, "i"
    if movement:
        cases, orders, prefix = MOVEMENT_CASES, TWO_AREA_ORDERS, "m"
    if sustained:
        cases, orders, prefix = MOVEMENT_CASES, TWO_AREA_ORDERS[:2], "s"
    for run, order in enumerate(orders, 1):
        for slot, case in enumerate(order, 1):
            area, resolution = cases[case]
            reverse = (run in (2, 3)) != (case in (1, 2))
            if inventory_check:
                reverse = (run == 2) != (case == 0)
            pair = f"{prefix}{run}p{slot}"
            for suffix, backend in zip("ab", reversed(builds) if reverse else builds):
                yield dict(tag=pair + suffix, backend=backend, area=area, resolution=resolution)


def require(predicate, message):
    if not predicate:
        raise ValueError(message)


@dataclass(frozen=True, slots=True)
class Frame:
    frame: int
    host_ns: int
    gpu_ns: int
    width: int
    height: int
    capture: int


def read_frames(path, resolution):
    with path.open(encoding="ascii", newline="") as stream:
        reader = csv.DictReader(stream)
        require(reader.fieldnames == list(Frame.__annotations__), f"{path} has the wrong header")
        rows = [Frame(**{k: int(v) for k, v in record.items()}) for record in reader]
    # Readback frames are retired immediately. Ordinary frames retire two
    # frames later, so the physical order of the log can differ from present order.
    rows.sort(key=lambda item: item.frame)
    require(len(rows) > 1, f"{path} is empty")
    size = tuple(map(int, resolution.split("x")))
    for number, row in enumerate(rows, 1):
        require(row.frame == number, f"{path} has a missing or duplicate frame near {number}")
        require((row.width, row.height) == size, f"{path} resolution changed")
        require(row.capture in (0, 1), f"{path} invalid capture flag")
        if number > 1:
            prev = rows[number - 2]
            require(row.host_ns > prev.host_ns and row.gpu_ns > prev.gpu_ns,
                    f"{path} timestamps out of order at {number}")
    return rows


def frame_stats(frames, window, *, refresh_counts=True):
    """Use identical frame boundaries on the two clocks. Never subtract across clocks."""
    start, end = window["start"], window["end"]
    require(start < end, "Invalid timing window")
    selected = [f for f in frames if start <= f.host_ns <= end]
    require(len(selected) >= 2, "Too few completed frames")
    require(not any(f.capture for f in selected), "Readback during a timed interval")
    require(selected[-1].frame - selected[0].frame == len(selected) - 1, "Lost frames")
    ms = sorted((b.gpu_ns - a.gpu_ns) / 1e6 for a, b in zip(selected, selected[1:]))
    n = len(ms)
    require(ms[0] > 0, "GPU timestamps are not increasing")
    host_seconds = (selected[-1].host_ns - selected[0].host_ns) / 1e9
    gpu_seconds = (selected[-1].gpu_ns - selected[0].gpu_ns) / 1e9
    require(host_seconds > 0, "Bad host time")
    # A missing first or last half of a test must not look like a successful run.
    require(host_seconds >= (end - start) * 0.98e-9, "Incomplete timing window")
    # The low is the inverse mean of the longest frame intervals. The p99
    # order statistic is a different quantity, published in milliseconds.
    stats = dict(
        intervals=n, gpu_seconds=gpu_seconds, fps=n / gpu_seconds, host_fps=n / host_seconds,
        p50_ms=median(ms), p99_ms=ms[math.ceil(0.99 * n) - 1],
        low1_fps=1000 / fmean(ms[-math.ceil(n / 100):]),
        low01_fps=1000 / fmean(ms[-math.ceil(n / 1000):]),
        worst_ms=ms[-1],
    )
    if not refresh_counts:
        return stats
    # Count completed intervals in consecutive whole seconds of GPU time.
    # A completion exactly on a boundary belongs to the second it closes.
    second = 1_000_000_000
    origin = selected[0].gpu_ns
    whole = (selected[-1].gpu_ns - origin) // second
    bins = Counter((f.gpu_ns - origin - 1) // second for f in selected[1:]
                   if f.gpu_ns - origin <= whole * second)
    minimum = min(bins.values()) if whole and len(bins) == whole else 0
    return dict(
        **stats,
        **{f"over_{hz}hz_budget": sum(x > 1000 / hz for x in ms) for hz in FRAME_RATES},
        whole_seconds=whole, seconds_at_300=sum(v >= 300 for v in bins.values()),
        min_1s_fps=minimum if whole else "",
    )


def telemetry(window):
    samples = window.get("samples", [])

    def avg(key):
        return fmean(s[key] for s in samples) if samples else ""

    seconds = (window["end"] - window["start"]) / 1e9
    return dict(cpu_cores=window["process_seconds"] / seconds, gpu_busy_pct=avg("busy"),
                gpu_mhz=avg("clock"), vram_busy_pct=avg("mem_busy"), board_w=avg("power"))


def device_profile(folder, trial):
    """Verify the actual driver path and image format without publishing device logs."""
    log = (folder / "game.log").read_text(encoding="utf-8", errors="replace")
    name = trial["tag"]
    require(("DXVK: v" in log) == (trial["backend"] == "dxvk"), f"{name} wrong game build")
    devices = re.findall(r"bench: device=(.+?) family=\d+ timestamp=([\d.]+) bits=(\d+)", log)
    chains = re.findall(r"bench: chain (\d+x\d+) format=(\d+) images=(\d+)", log)
    require(len(devices) == 1 and len(chains) == 1, f"{name} expected one device and one image chain")
    size, fmt, count = chains[0]
    require(size == trial["resolution"] and count == "3", f"{name} unexpected image chain")
    return devices[0], fmt, count


def trial_rows(folder, trial):
    name = trial["tag"]
    movement = name.startswith(("m", "s"))
    seconds = SUSTAINED_SECONDS if name.startswith("s") else 16
    views = ("running",) if movement else WORKLOADS
    require((folder / "verified").is_file(), f"{name} did not finish")
    meta = json.loads((folder / "trial.json").read_text(encoding="utf-8"))
    require(all(meta[k] == v for k, v in trial.items()), f"Unexpected conditions for {name}")
    require(not meta.get("quick") and not meta.get("audit") and not meta.get("training")
            and not (folder / "calls.csv").exists(),
            f"{name} is a diagnostic run")
    require(meta["complete"] and meta["exit"] == 0, f"{name} failed")
    require(meta["seconds"] == seconds and meta["warm"] == (7 if movement else 5), f"{name} timing changed")
    w, h = meta["resolution"].split("x")
    settings = dict(FullScreen="0", ResolutionWidth=w, ResolutionHeight=h, UseVSync="0",
                    TexturePack="1", GraphicsDetailLevel="3", ShowTutorials="0", SoundDisabled="1",
                    AntialiasingLevel="0", EnableFrameBufferEffects="1", UseTrilinearFiltering="0")
    require(all(meta["settings"].get(k) == v for k, v in settings.items()), f"{name} settings changed")
    require(set(meta["windows"]) == set(views), f"{name} has incomplete workloads")
    rows = read_frames(folder / "frames.csv", trial["resolution"])
    if name.startswith("i"):
        check_transitions(meta, rows)
    if movement:
        check_movement(meta, rows)
    last_end = 0
    for mode in views:
        window = meta["windows"][mode]
        start, end = window["start"], window["end"]
        require(end - start >= seconds * 1_000_000_000 and start >= last_end,
                f"{name} {mode} truncated or overlapping")
        last_end = end
        for key, before in ((mode, True), (mode + "_end", False)):
            idx = meta["snapshots"][key]["frame"]
            require(1 <= idx <= len(rows) and rows[idx - 1].capture, f"{name} missing {key} capture")
            mark = rows[idx - 1].host_ns
            if before:
                warm_ns = (7 if mode in ("turn", "running") else 5) * 1_000_000_000
                require(start - mark >= warm_ns, f"{name} {key} did not warm up")
            else:
                require(mark > end, f"{name} no post-run check for {key}")
        yield dict(pair=name[:-1], order=name[-1], area=trial["area"], resolution=trial["resolution"],
                   workload=mode, backend=trial["backend"], **frame_stats(rows, window), **telemetry(window))


def check_movement(meta, frames):
    """The same continuous input must span both running captures and the entire timed window."""
    keys = meta.get("movement", {})
    require(keys.get("held") == ["w", "a"], "Missing running inputs")
    marks = []
    previous = 0
    for name in ("menu", "rest", "running", "running_end", "stopped"):
        index = meta["snapshots"].get(name, {}).get("frame", 0)
        require(previous < index <= len(frames) and frames[index - 1].capture, f"Missing {name} capture")
        previous = index
        marks.append(frames[index - 1].host_ns)
    require(marks[1] < keys.get("start", 0) < marks[2] and marks[3] < keys.get("end", 0) < marks[4],
            "Movement input did not bracket the running captures")


def check_transitions(meta, frames):
    """Verify the extra inputs were checked after the last measured view."""
    events = meta.get("inventory_checks", [])
    require(len(events) == EXTRA_CYCLES * 2, "Incomplete inventory check")
    previous = meta["snapshots"]["turn_end"]["frame"]
    for n, event in enumerate(events):
        require(event["view"] == ("inventory" if n % 2 == 0 else "game"), "Wrong inventory state")
        index = event["frame"]
        require(previous < index <= len(frames) and frames[index - 1].capture,
                "Missing or misplaced inventory verification")
        previous = index


def check_revision(folder, backend, revisions):
    meta = json.loads((folder / "trial.json").read_text(encoding="utf-8"))
    digests = meta.get("binary_sha256")
    require(isinstance(digests, list) and len(digests) == 2 and
            all(isinstance(value, str) and re.fullmatch("[a-f0-9]{64}", value) for value in digests),
            f"{folder.name} missing build identity")
    identity = tuple(digests)
    require(revisions.setdefault(backend, identity) == identity, f"{backend} build changed between trials")
    require(len(set(revisions.values())) == len(revisions), "The two builds are identical")


def gather(root, uhd=False, inventory_check=False, movement=False, baseline=False, *, sustained=False):
    profiles = set()
    revisions = {}
    for trial in schedule(uhd, inventory_check, movement, baseline, sustained=sustained):
        folder = root / trial["tag"]
        if baseline:
            check_revision(folder, trial["backend"], revisions)
        profiles.add(device_profile(folder, trial))
        require(len(profiles) == 1, "Device, timestamp properties or output format changed")
        yield from trial_rows(folder, trial)


def save_csv(rows, path):
    with path.open("x", encoding="ascii", newline="") as out:
        writer = csv.DictWriter(out, fieldnames=list(rows[0]), lineterminator="\n")
        writer.writeheader()
        for row in rows:
            writer.writerow({k: f"{v:.5f}" if isinstance(v, float) else v for k, v in row.items()})


def check_pacing(row):
    """Check the counts that distinguish average throughput from steady delivery."""
    name = row["pair"] + row["order"]
    total = int(row["intervals"])
    require("worst_ms" in row and "p50_ms" in row, f"Missing frame times for {name}")
    require(float(row["low01_fps"]) <= float(row["low1_fps"]) <= float(row["fps"]),
            f"Inconsistent FPS lows for {name}")
    worst = float(row["worst_ms"])
    require(0 < float(row["p50_ms"]) <= float(row["p99_ms"]) <= worst < math.inf,
            f"Inconsistent frame times for {name}")
    fields = [f"over_{hz}hz_budget" for hz in FRAME_RATES]
    seconds = ("whole_seconds", "seconds_at_300", "min_1s_fps")
    present = [k for k in fields if k in row]
    # Historical rows have only the 60 and 30 Hz counts, or all budgets
    # without per-second statistics. Never infer the missing measurements.
    require(present in ([], fields[-2:], fields), f"Missing budget counts for {name}")
    previous = total
    for key, hz in zip(fields, FRAME_RATES):
        if key not in row:
            continue
        require(str(row[key]).isdecimal(), f"Invalid {key} for {name}")
        count = int(row[key])
        require(count <= previous, f"Inconsistent {key} for {name}")
        # A rounded CSV value right at the boundary can be on either side.
        if abs(worst - 1000 / hz) > 0.0000051:
            require(bool(count) == (worst > 1000 / hz), f"Peak frame time disagrees with {key} for {name}")
        previous = count
    if not any(k in row for k in seconds):
        return
    require(present == fields and all(str(row.get(k)).isdecimal() for k in seconds),
            f"Missing frame pacing counts for {name}")
    whole, reached, minimum = (int(row[k]) for k in seconds)
    # CSV durations are rounded to five decimals and can land on a boundary.
    require(0 < whole <= float(row["gpu_seconds"]) <= whole + 1 and reached <= whole and
            (minimum >= 300) == (reached == whole) and
            whole * minimum + reached * max(0, 300 - minimum) <= total,
            f"Inconsistent one-second counts for {name}")


def compare(records, uhd=False, inventory_check=False, movement=False, baseline=False, *, sustained=False):
    """Pair by adjacent launches. Never combine unrelated scenes by pooling frames."""
    builds = REVISIONS if baseline else BUILDS
    plan = {trial["tag"]: trial for trial in schedule(uhd, inventory_check, movement, baseline, sustained=sustained)}
    views = ("running",) if movement or sustained else WORKLOADS
    by_case = defaultdict(lambda: defaultdict(dict))
    for row in records:
        condition = (row["area"], row["resolution"], row["workload"])
        name, order, build = row["pair"], row["order"], row["backend"]
        expected = plan.get(name + order)
        require(expected and order in ("a", "b") and row["workload"] in views
                and all(row[k] == expected[k] for k in ("area", "resolution", "backend")),
                f"Unexpected pair or order at {name} {order}")
        pair = by_case[condition][name]
        require(build not in pair, f"Duplicate record for {name} {build}")
        for k in ("fps", "host_fps", "p99_ms", "low1_fps", "low01_fps", "gpu_seconds", "intervals"):
            require(math.isfinite(float(row[k])) and float(row[k]) > 0, f"Invalid {k} for {name}")
        rate = int(row["intervals"]) / float(row["gpu_seconds"])
        require(math.isclose(float(row["fps"]), rate, rel_tol=1e-5), f"Inconsistent FPS for {name}")
        seconds = SUSTAINED_SECONDS if sustained else 16
        require(math.isclose(float(row["gpu_seconds"]), seconds, rel_tol=0.02), f"Unexpected duration for {name}")
        check_pacing(row)
        pair[build] = row

    results = {}
    conditions = {(t["area"], t["resolution"]) for t in plan.values()}
    repeats = len(plan) // (2 * len(conditions))
    for area, res in sorted(conditions):
        for mode in views:
            case = area, res, mode
            pairs = by_case[case]
            require(len(pairs) == repeats and all(set(p) == set(builds) for p in pairs.values()),
                    f"Incomplete pairs for {case}")
            a, b = builds
            ratios = [float(p[a]["fps"]) / float(p[b]["fps"]) for p in pairs.values()]
            stats = {}
            for build in builds:
                stats[build] = {
                    key: median(float(p[build][key]) for p in pairs.values())
                    for key in ("fps", "low1_fps", "low01_fps", "p99_ms")
                }
            stats["ratio"] = geometric_mean(ratios)
            stats["low_ratio"] = geometric_mean(float(p[a]["low1_fps"]) / float(p[b]["low1_fps"])
                                                for p in pairs.values())
            stats["wins"] = sum(r > 1 for r in ratios)
            stats["pairs"] = len(ratios)
            results[case] = stats
    return results


def grouped_changes(summary, resolution=None):
    """Weight views equally, irrespective of the number of frames rendered."""
    cases = [(view, data) for (_, size, view), data in summary.items()
             if resolution is None or size == resolution]
    for name, views in (("Gameplay", ("idle", "turn")), ("Fixed", ("idle",)), ("Turning", ("turn",)),
                        ("Inventory", ("inventory",)), ("All", WORKLOADS), ("Running", ("running",))):
        rows = [data for view, data in cases if view in views]
        if not rows:
            continue
        yield (name, geometric_mean(r["ratio"] for r in rows) - 1,
               geometric_mean(r["low_ratio"] for r in rows) - 1, sum(r["wins"] for r in rows),
               sum(r["pairs"] for r in rows))


def pacing(rows):
    """Pool interval and second counts within the same build, resolution and activity."""
    groups = defaultdict(list)
    for row in rows:
        if "whole_seconds" not in row:
            return
        groups[row["resolution"], row["workload"], row["backend"]].append(row)
    for key, group in sorted(groups.items()):
        def total(field):
            return sum(int(row[field]) for row in group)
        yield key, dict(runs=len(group), above=sum(float(row["fps"]) >= 300 for row in group),
                        seconds=total("whole_seconds"), reached=total("seconds_at_300"),
                        minimum=min(int(row["min_1s_fps"]) for row in group),
                        within=1 - total("over_300hz_budget") / total("intervals"),
                        low_ok=sum(float(row["low1_fps"]) >= 144 for row in group),
                        over_60=total("over_60hz_budget"), over_30=total("over_30hz_budget"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--trials", type=Path, help="Private directory of verified trial folders")
    source.add_argument("--csv", type=Path, help="Read existing aggregate rows")
    parser.add_argument("--write", type=Path, help="Write a new aggregate CSV from private trials")
    parser.add_argument("--baseline", action="store_true", help="Compare two revisions of direct Vulkan")
    experiment = parser.add_mutually_exclusive_group()
    experiment.add_argument("--uhd", action="store_true", help="Read the separate 4K experiment instead")
    experiment.add_argument("--inventory-check", action="store_true", help="Read the separate 1080p retest")
    experiment.add_argument("--movement", action="store_true", help="Read the separate 1080p running test")
    experiment.add_argument("--sustained", action="store_true", help="Read the minute-long movement test")
    args = parser.parse_args()
    options = dict(uhd=args.uhd, inventory_check=args.inventory_check, movement=args.movement,
                   baseline=args.baseline, sustained=args.sustained)
    if args.trials:
        rows = list(gather(args.trials, **options))
    else:
        if args.write:
            parser.error("--write requires --trials")
        with args.csv.open(encoding="ascii", newline="") as stream:
            rows = list(csv.DictReader(stream))
    summary = compare(rows, **options)
    if args.write:
        save_csv(rows, args.write)
    builds = REVISIONS if args.baseline else BUILDS
    reference = "Base" if args.baseline else "DXVK"
    print(f"Area    Resolution Workload    Direct   {reference}  1% low (direct, {reference})  Paired FPS  Wins")
    for (area, res, mode), stats in summary.items():
        a, b = (stats[k] for k in builds)
        print(f"{area:<7} {res:<10} {mode:<10} {a['fps']:6.1f} {b['fps']:6.1f}"
              f"        {a['low1_fps']:5.1f} {b['low1_fps']:5.1f}      "
              f"{stats['ratio'] - 1:+7.1%}     {stats['wins']}/{stats['pairs']}")
    label = "baseline Vulkan" if args.baseline else "DXVK Native"
    print(f"\nDirect Vulkan relative to {label}, geometric means of matched pairs")
    print("Resolution    View          FPS    1% low   Direct wins")
    sizes = sorted({res for _, res, _ in summary})
    if len(sizes) > 1:
        sizes.append(None)
    for res in sizes:
        for name, change, low, wins, n in grouped_changes(summary, res):
            print(f"{res or 'Combined':<14}{name:<11}{change:+7.1%}  {low:+8.1%}    {wins:2}/{n}")
    for i, ((res, mode, build), data) in enumerate(pacing(rows)):
        if i == 0:
            print("\nResolution  View        Build        300+ runs    300+ seconds   Min FPS (1s)"
                  "    Within 3.33 ms   1% low >=144   >16.67 ms   >33.33 ms")
        runs = f"{data['above']}/{data['runs']}"
        seconds = f"{data['reached']}/{data['seconds']}"
        low_ok = f"{data['low_ok']}/{data['runs']}"
        print(f"{res:<12}{mode:<12}{build:<12}{runs:>9}{seconds:>16}{data['minimum']:>15}{data['within']:>17.2%}"
              f"{low_ok:>14}{data['over_60']:>12}{data['over_30']:>12}")


if __name__ == "__main__":
    main()
