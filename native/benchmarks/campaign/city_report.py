"""Audit the complete Denerim comparison and summarize gameplay frame pacing."""
import argparse
import csv
import math
from pathlib import Path
from statistics import median

from denerim import LOOKUP_TESTS, SCENES, check_allocation, check_lookup_fields, gather, schedule
from report import check_pacing, require, save_csv


def verify(rows, rounds=4, *, lookup_test=None):
    expected = {test["tag"]: test for test in schedule(rounds)}
    require(len(rows) == len(expected), "Expected one row per scheduled run")
    layouts = set()
    for row in rows:
        check_allocation(layouts, row)
        tag = row["pair"] + row["order"]
        test = expected.pop(tag, None)
        require(test and all(test[k] == row[k] for k in ("area", "backend", "resolution")),
                f"Missing, duplicate or misordered case {tag}")
        check_lookup_fields(row, lookup_test, test["backend"])
        check_pacing(row)
        stress = row["area"].endswith("_stress")
        require((int(row["protected_actors"]) > 0) == stress, f"Protection changed in {tag}")
        total = int(row["intervals"])
        duration = float(row["gpu_seconds"])
        fps = float(row["fps"])
        low = float(row["low1_fps"])
        require(total > 0 and 0 < low <= fps < math.inf and 0 < duration < math.inf,
                f"Invalid timing values in {tag}")
        require(abs(fps * duration - total) <= .0000051 * (duration + fps),
                f"Inconsistent interval count in {tag}")
        count = int(row["gaps_over_double_median"])
        longest = int(row["longest_double_median_streak"])
        require((0 < longest <= count <= total // 2) or longest == count == 0,
                f"Incorrect relative gap streak in {tag}")
        # A CSV rounded to five decimals can hide a tie within 15 ns.
        difference = float(row["worst_ms"]) - 2 * float(row["p50_ms"])
        require(abs(difference) <= .0000151 or bool(count) == (difference > 0),
                f"Peak frame time disagrees with relative gaps in {tag}")
    require(not expected, "Incomplete comparison")


def paired_changes(rows, area, metric):
    """Keep the two launches of each pair together, regardless of launch order."""
    pairs = {}
    for r in rows:
        if r["area"] == area:
            pairs.setdefault(r["pair"], {})[r["backend"]] = float(r[metric])
    return [100 * (v["direct"] / v["baseline"] - 1) for v in pairs.values()]


def summarize(rows):
    print("Medians by launch, maximum gap and median change within adjacent pairs")
    print("Scene            Build        FPS   1% low   p99 ms  Worst ms   Δ low     Δ p99")
    for area in SCENES:
        for build in ("baseline", "direct"):
            group = [r for r in rows if r["area"] == area and r["backend"] == build]
            fps, low, p99 = (median(float(r[k]) for r in group)
                             for k in ("fps", "low1_fps", "p99_ms"))
            worst = max(float(r["worst_ms"]) for r in group)
            change = ""
            if build == "direct":
                a, b = (median(paired_changes(rows, area, k)) for k in ("low1_fps", "p99_ms"))
                change = f" {a:+7.1f}%  {b:+7.1f}%"
            print(f"{area:16} {build:8} {fps:7.1f} {low:8.1f} {p99:8.2f} {worst:9.2f}{change}")


def main():
    args = argparse.ArgumentParser(description=__doc__)
    source = args.add_mutually_exclusive_group(required=True)
    source.add_argument("--csv", type=Path, help="Summarize previously exported rows")
    source.add_argument("--runs", type=Path, help="Recompute from a complete private runs directory")
    args.add_argument("--export", type=Path, help="Write a new aggregate file after a raw audit")
    args.add_argument("--lookup-test", choices=LOOKUP_TESTS, help="Audit a paired switch comparison")
    options = args.parse_args()
    if options.runs:
        rows = list(gather(options.runs, lookup_test=options.lookup_test))
    else:
        require(not options.export, "Use --runs to regenerate the aggregate file")
        with options.csv.open(encoding="ascii", newline="") as source_file:
            rows = list(csv.DictReader(source_file))
    verify(rows, lookup_test=options.lookup_test)
    if options.lookup_test:
        print(f"Same build, baseline disabled {', '.join(sorted(LOOKUP_TESTS[options.lookup_test]))}")
    if options.export:
        save_csv(rows, options.export)
    summarize(rows)


if __name__ == "__main__":
    main()
