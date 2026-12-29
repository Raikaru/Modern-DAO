"""Compare Denerim GPU frame intervals or inspect unscored campaign physics CPU traces."""
import argparse
import json
import math
from pathlib import Path
from statistics import fmean, median

from city_report import verify
from denerim import SCENES, activity, gather
from report import read_frames, require, save_csv
from update_trace import read_updates


PROVIDERS = {"baseline": "PHYSX", "direct": "BOX3D"}


def provider_and_memory(meta, window, expected=None):
    """Check the build marker against the modules observed by the trial worker."""
    provider = meta.get("provider")
    require(provider in PROVIDERS.values() and (expected is None or provider == expected),
            f"Missing or unexpected campaign physics provider, expected {expected or 'PHYSX or BOX3D'}")
    modules = meta.get("physics_modules")
    require(isinstance(modules, list) and all(
        isinstance(name, str) and "/" not in name and
        name.startswith(("libPhysX", "libNxCharacter", "libNxCooking")) for name in modules),
        "Missing or malformed physics module sample")
    if provider == "PHYSX":
        require(any(name.startswith("libPhysXCore") for name in modules), "Missing PhysX core")
    else:
        require(not modules, "Box3D process loaded a PhysX module")

    samples = window.get("resident_kib")
    peak = window.get("peak_kib")
    require(isinstance(samples, list) and samples and all(type(n) is int and n > 0 for n in samples)
            and type(peak) is int and peak >= max(samples), "Missing or inconsistent process memory samples")
    return dict(provider=provider, resident_mib=median(samples) / 1024, peak_mib=peak / 1024)


def absolute_gaps(folder, row, window):
    # Use the same inclusive host boundaries as frame_stats. Take differences
    # only between GPU timestamps, before rounding to milliseconds.
    frames = read_frames(folder / "frames.csv", row["resolution"])
    stamps = [f.gpu_ns for f in frames if window["start"] <= f.host_ns <= window["end"]]
    require(len(stamps) == row["intervals"] + 1, "Timed interval count changed")
    delays = [b - a for a, b in zip(stamps, stamps[1:])]
    return dict(over_60hz_budget=sum(d * 60 > 1_000_000_000 for d in delays),
                over_25_ms=sum(d > 25_000_000 for d in delays),
                over_50_ms=sum(d > 50_000_000 for d in delays))


def runs(root):
    launches = list(gather(root))
    verify(launches)
    renderers = set()
    for row in launches:
        folder = root / (row["pair"] + row["order"])
        meta = json.loads((folder / "trial.json").read_text(encoding="utf-8"))
        # gather already checks executable and renderer identities per build.
        renderers.add(meta["binary_sha256"][1])
        require(len(renderers) == 1, "Campaign builds use different renderer binaries")
        window = meta["windows"][row["area"]]
        row.update(provider_and_memory(meta, window, PROVIDERS[row["backend"]]))
        row.update(absolute_gaps(folder, row, window))
        require(math.isfinite(row["cpu_cores"]) and row["cpu_cores"] > 0, "Invalid process CPU time")

    medians = ("fps", "low1_fps", "low01_fps", "p50_ms", "p99_ms", "cpu_cores", "resident_mib", "peak_mib")
    totals = ("intervals", "gaps_over_double_median", "over_60hz_budget", "over_25_ms", "over_50_ms")
    result = []
    for area in SCENES:
        for provider in PROVIDERS.values():
            group = [row for row in launches if row["area"] == area and row["provider"] == provider]
            result.append(dict(
                area=area, provider=provider, resolution=group[0]["resolution"], launches=len(group),
                **{k: median(row[k] for row in group) for k in medians},
                worst_ms=max(row["worst_ms"] for row in group),
                max_peak_mib=max(row["peak_mib"] for row in group),
                **{k: sum(row[k] for row in group) for k in totals}))
    return result


def solver_cpu(log, window, meta):
    """Measure completed Box3D steps independently of game update boundaries."""
    integrated, finished, per_body = [], [], []
    seen = set()
    for line in log.splitlines():
        if not line.startswith("scene solver_cpu "):
            continue
        require(meta["provider"] == "BOX3D", "Unexpected Box3D timings in a reference trace")
        values = line.split()[2:]
        require(len(values) == 5 and all(x.isascii() and x.isdecimal() for x in values),
                "Malformed Box3D CPU timings")
        start, end, step, finish, moving = map(int, values)
        require(start < end and start not in seen, "Invalid or duplicate Box3D step")
        seen.add(start)
        if start < window["start"] or end > window["end"]:
            continue
        integrated.append(step / 1e6)
        finished.append(finish / 1e6)
        if moving:
            per_body.append(finish / moving)
    require(not meta.get("solver_cpu") or integrated, "Missing complete Box3D CPU timings")
    result = dict(solver_steps=len(integrated), steps_with_moving_bodies=len(per_body))
    for name, unit, samples in (("integration", "ms", integrated), ("post_step", "ms", finished),
                                ("post_step_per_body", "ns", per_body)):
        samples.sort()
        result[f"{name}_median_{unit}"] = median(samples) if samples else ""
        result[f"{name}_p99_{unit}"] = samples[math.ceil(.99 * len(samples)) - 1] if samples else ""
    return result


def trace(folder):
    """Use whole updates, including work performed on updates with zero steps."""
    require((folder / "verified").is_file(), "Unverified diagnostic launch")
    meta = json.loads((folder / "trial.json").read_text(encoding="utf-8"))
    area = meta["area"]
    require(meta.get("audit") is True and meta.get("complete") is True and meta.get("exit") == 0
            and not meta.get("training") and area in SCENES and set(meta["windows"]) == {area},
            "Expected one completed diagnostic campaign scene")
    window = meta["windows"][area]
    require(window["end"] > window["start"], "Invalid diagnostic interval")
    details = provider_and_memory(meta, window)
    log = (folder / "game.log").read_text(encoding="utf-8", errors="replace")
    activity(log, area, window)
    updates = read_updates(log, window)
    steps = sum(row["physics_steps"] for row in updates)
    require(steps > 0, "No physics steps in complete updates")
    single = sorted(row["physics_cpu_ms"] for row in updates if row["physics_steps"] == 1)
    cost = math.fsum(row["physics_cpu_ms"] for row in updates)
    return dict(area=area, resolution=meta["resolution"], **details, updates=len(updates), steps=steps,
                cpu_ms_per_step=cost / steps, one_step_updates=len(single),
                one_step_mean_ms=fmean(single) if single else "",
                one_step_median_ms=median(single) if single else "",
                one_step_p99_ms=single[math.ceil(.99 * len(single)) - 1] if single else "",
                **solver_cpu(log, window, meta))


def print_runs(rows):
    print("GPU frame intervals. Launch medians except for the longest interval.")
    print("Area             Provider   FPS   1% low  0.1% low   p50 ms   p99 ms  Worst ms")
    for r in rows:
        print(f"{r['area']:16} {r['provider']:6} {r['fps']:7.1f} {r['low1_fps']:8.1f}"
              f" {r['low01_fps']:9.1f} {r['p50_ms']:8.2f} {r['p99_ms']:8.2f} {r['worst_ms']:9.2f}")
    print("\nGPU gaps above twice each launch median and above fixed budgets, summed across launches.")
    print("Median CPU cores, sampled RSS and peak memory in MiB, plus highest peak.")
    print("Area             Provider Intervals  >2x p50    >1/60s  >25ms  >50ms   Cores      RSS     Peak  Max peak")
    for r in rows:
        print(f"{r['area']:16} {r['provider']:6} {r['intervals']:11} {r['gaps_over_double_median']:8}"
              f" {r['over_60hz_budget']:9} {r['over_25_ms']:6} {r['over_50_ms']:6} {r['cpu_cores']:7.2f}"
              f" {r['resident_mib']:8.1f} {r['peak_mib']:8.1f} {r['max_peak_mib']:9.1f}")


def print_traces(rows):
    print("Diagnostic campaign physics CPU in ms. Amortized cost includes every complete update.")
    print("Area             Provider Resolution    Steps  ms/step  One-step n     Mean   Median      p99  RSS MiB  Peak MiB")
    for r in rows:
        single = " ".join(f"{r[k]:8.5f}" if r[k] != "" else "       -"
                          for k in ("one_step_mean_ms", "one_step_median_ms", "one_step_p99_ms"))
        print(f"{r['area']:16} {r['provider']:6} {r['resolution']:>12} {r['steps']:8} {r['cpu_ms_per_step']:8.5f}"
              f" {r['one_step_updates']:11} {single} {r['resident_mib']:8.1f} {r['peak_mib']:9.1f}")

    if any(r["solver_steps"] for r in rows):
        print("Box3D thread CPU per solver step, in ms. Last column uses only steps with moving bodies.")
        print("Area             Steps  Integration median / p99   Post-step median / p99   Median ns/body")
        for r in rows:
            if r["solver_steps"]:
                body = r["post_step_per_body_median_ns"]
                per_body = f"{body:.2f}" if body != "" else "-"
                print(f"{r['area']:16} {r['solver_steps']:5} {r['integration_median_ms']:11.5f}"
                      f" {r['integration_p99_ms']:12.5f} {r['post_step_median_ms']:11.5f}"
                      f" {r['post_step_p99_ms']:11.5f} {per_body:16}")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--runs", type=Path, help="Complete Denerim runs directory from --check-physics")
    source.add_argument("--trace", type=Path, nargs="+", action="extend",
                        help="One or more unscored trial directories containing trial.json. Repeatable.")
    parser.add_argument("--export", type=Path, help="Write a new aggregate CSV")
    args = parser.parse_args(argv)
    rows = runs(args.runs) if args.runs else [trace(folder) for folder in args.trace]
    if args.export:
        save_csv(rows, args.export)
    if args.runs:
        print_runs(rows)
    else:
        print_traces(rows)


if __name__ == "__main__":
    main()
