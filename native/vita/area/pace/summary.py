#!/usr/bin/env python3
"""Extract numeric display totals from verified report.py exports for one controlled series."""
import argparse
import csv
import math
from pathlib import Path
import re
import sys

COLUMNS = """width height display_pacer actor_limit companion budget_bytes frames fps low1_fps
mean_us p95_us p99_us worst_us vblanks lost_vblanks movement_us simulation_us prepare_us
submit_us wait_us ready_us presented_us draws triangles player_draws companion_draws distance
companion_distance full_pct evictions arm_mhz gpu_mhz bus_mhz xbar_mhz battery_centi_c
end_battery_centi_c user_free cdram_free peak_heap allocations largest_free fragmentation_pct
geometry_bytes texture_bytes target_bytes staging_bytes""".split()
FIELDS = ["build", "area", *COLUMNS]


def checked(condition, reason):
    if not condition:
        raise ValueError(reason)


def totals(build, stream):
    # Accept only deliberately assigned public build names and numeric values.
    # Never copy filenames, account data, identifiers or free-form columns.
    checked(re.fullmatch("[a-z][a-z0-9-]{0,14}", build), "invalid public build label")
    groups = {}
    for row in csv.DictReader(stream):
        checked(row["device"] == "vita" and row["source"] == "display" and
                row["mode"] == "paced" and row["kernel"] == "neon" and
                row["status"] == "PASS", "expected verified hardware results")
        checked(row["area"] in ("denerim", "forest", "ruins"), "unknown test area")
        groups.setdefault(row["sequence"], []).append(row)
    checked(groups, "no runs in export")
    result = []
    for group in groups.values():
        checked([r["block"] for r in group] == ["warmup", *map(str, range(1, 11)), "total"],
                "incomplete display run")
        row = group[-1]
        for name in ("area", "width", "height", "actor_limit", "display_pacer", "budget_bytes",
                     "companion", "plan_crc", "arm_mhz", "gpu_mhz", "bus_mhz", "xbar_mhz"):
            checked(all(r[name] == row[name] for r in group), "mixed values for " + name)
        for name in ("arm_mhz", "gpu_mhz", "bus_mhz", "xbar_mhz"):
            checked(all(r["end_" + name] == row[name] for r in group), "clock changed")
        checked(all(int(row[col]) == 1800 for col in ("samples", "intervals", "presentations"))
                and int(row["missing"]) == 0 and int(row["dropped"]) == 0
                and int(row["lost_vblanks"]) >= 0, "missing display intervals")
        expected = 1800 * (1 + int(row["display_pacer"]))
        checked(int(row["vblanks"]) == expected + int(row["lost_vblanks"]),
                "wrong cadence or inconsistent refresh counts")
        checked(abs(float(row["fps"]) * float(row["display_us"]) - 1e6) < 40,
                "presentation time and frame rate disagree")
        item = {"build": build, "area": row["area"]}
        for key in COLUMNS:
            raw = row["samples" if key == "frames" else key]
            checked(re.fullmatch(r"-?[0-9]{1,12}(?:\.[0-9]{1,9})?", raw) and math.isfinite(float(raw)),
                    "bad numeric measurement " + key)
            item[key] = raw
        result.append(item)
    return sorted(result, key=lambda r: (r["area"], *[int(r[k]) for k in
                  ("width", "display_pacer", "actor_limit", "budget_bytes")]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exports", nargs="+", metavar="BUILD=EXPORT.csv")
    args = parser.parse_args()
    results = []
    for spec in args.exports:
        build, path = spec.split("=", 1)
        with Path(path).open(encoding="utf-8", newline="") as stream:
            results.extend(totals(build, stream))
    writer = csv.DictWriter(sys.stdout, FIELDS, lineterminator="\n")
    writer.writeheader()
    writer.writerows(results)


if __name__ == "__main__":
    main()
