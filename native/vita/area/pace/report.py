"""Validate DAO Trail presentation telemetry and export anonymous block statistics."""
import argparse
import csv
import math
from pathlib import Path
import re
import struct
import sys
import zlib

TEXT = set("run_id platform source box3d_revision area kernel mode block status".split())
REAL = set("""mean_us median_us p95_us p99_us worst_us fps low1_fps process_us process_p99_us work_us
movement_us simulation_us prepare_us submit_us wait_us pace_us gpu_us draws triangles distance
player_draws companion_distance companion_draws ready_us ready_p95_us presented_us display_us
display_p99_us full_pct fragmentation_pct""".split())
COUNT = """samples elapsed_us over_33333 moves blocked companion_moves companion_blocked neon_calls
presentations intervals missing dropped vblanks lost_vblanks visible full read_bytes loads evictions
errors""".split()
CONSTANTS = """run_id platform box3d_revision area collision_crc dav_bytes kernel mode width height
companion budget_bytes pool_bytes tail_bytes worker_bytes geometry_bytes texture_bytes target_bytes
staging_bytes instance_bytes""".split()
CLOCKS = ("arm_mhz", "gpu_mhz", "bus_mhz", "xbar_mhz")
SCENES = ("forest", "ruins", "denerim")
# Read the checked-in schema, never input-supplied field names.
HEADER = Path(__file__).with_name("pace.h").read_text(encoding="utf-8").split("columns[] =", 1)[1]
FIELDS = "".join(re.findall(r'"([a-z0-9_,]+)"', HEADER.split(";", 1)[0])).split(",")
assert len(FIELDS) == len(set(FIELDS)) == 97


def check(valid, reason):
    if not valid:
        raise ValueError(reason)


def read(path, source, packs=None):
    check(not path.is_symlink() and path.is_file() and 0 < path.stat().st_size <= 65536, "bad size")
    with path.open(encoding="ascii", newline="") as stream:
        reader = csv.DictReader(stream)
        check(reader.fieldnames == FIELDS, "wrong telemetry schema")
        rows = list(reader)
    check(len(rows) == 12 and all(None not in r and None not in r.values() for r in rows), "partial series")
    row = rows[0]
    area, run = row["area"], row["run_id"]
    check(area in SCENES and re.fullmatch("[a-f0-9]{32}", run), "wrong area or ID")
    check(re.fullmatch("[a-f0-9]{40}|unversioned", row["box3d_revision"]), "unknown build")
    if path.name.startswith("area-result-"):
        check(path.name == f"area-result-{run}-{area}-pace.csv" and run != "0"*32, "request mismatch")
    handheld = source in ("vita", "vita-emulator")
    check(row["platform"] == ("vita" if handheld else "host"), "incorrect platform")
    check(row["kernel"] == ("scalar" if source == "desktop" else "neon"), "incorrect kernel")
    check(row["mode"] == "paced", "unpaced session")
    for r in rows:
        for key in FIELDS:
            if key in TEXT:
                continue
            r[key] = float(r[key]) if key in REAL else int(r[key])
            check(math.isfinite(r[key]) and r[key] >= -1, "invalid " + key)
    if packs:
        check(zlib.crc32((packs / (area+".bin")).read_bytes()) == row["collision_crc"], "wrong collision")
        scene = packs / (area+".dav")
        with scene.open("rb") as f:
            sig, version = struct.unpack("<8sI", f.read(12))
        check(sig == b"DAOVITA\0" and version in (2, 3) and row["companion"] == int(version == 3)
              and scene.stat().st_size == row["dav_bytes"], "wrong scene")
    for i, r in enumerate(rows):
        label, frames = ("warmup", 60) if not i else ("total", 1800) if i == 11 else (str(i), 180)
        check(all(r[k] == row[k] for k in CONSTANTS), "scene changed during run")
        check(r["block"] == label and r["samples"] == frames, "wrong block order or length")
        check(r["width"] == 960 and r["height"] == 544 and r["companion"] in (0, 1), "unexpected settings")
        check(r["source"] in ("process", "display"), "unknown clock source")
        check(r["status"] == "PASS" and r["errors"] == 0, "device failed block " + label)
        check(0 <= r["median_us"] <= r["p95_us"] <= r["p99_us"] <= r["worst_us"] and
              0 < r["mean_us"] <= r["worst_us"] and 0 <= r["over_33333"] <= frames, "invalid distribution")
        check(0 < r["low1_fps"] <= r["fps"]+.002 and
              abs(1e6/r["mean_us"]-r["fps"]) < .01, "inconsistent FPS")
        check(abs(r["elapsed_us"]/frames-r["process_us"]) < .001, "process time mismatch")
        check(0 <= r["movement_us"] <= r["simulation_us"]+.002 and
              r["work_us"] <= r["process_us"]+.002 and r["work_us"] > 0, "invalid CPU components")
        check(r["draws"] > 0 and r["triangles"] > 0, "empty scene")
        check(r["pool_bytes"] <= r["budget_bytes"] and 0 <= r["tail_bytes"] <= r["pool_bytes"],
              "texture pool limit")
        check(0 <= r["full"] <= r["visible"] and r["visible"] > 0 and
              abs(r["full_pct"]-100*r["full"]/r["visible"]) < .001, "invalid mip coverage")
        check(r["presentations"] + r["missing"] == frames, "invalid callback counts")
        check(0 <= r["blocked"] <= r["moves"] and 0 <= r["companion_blocked"] <= r["companion_moves"],
              "invalid movement")
        if r["source"] == "display":
            check(r["presentations"] == frames and r["intervals"] == frames - int(i == 0) and
                  not r["missing"] and not r["dropped"], "incomplete presentation series")
            check(r["vblanks"] > 0 and r["display_us"] == r["mean_us"] and
                  r["display_p99_us"] == r["p99_us"] and 0 <= r["ready_us"] <= r["presented_us"],
                  "bad presentation latency")
        else:
            check(not handheld and not r["presentations"] and r["mean_us"] == r["process_us"],
                  "missing device presentation records")
        if not r["companion"]:
            check(not any(r[k] for k in ("companion_distance", "companion_moves", "companion_draws")),
                  "unexpected companion")
        check(r["peak_heap"] >= r["heap_used"] and r["largest_free"] <= r["heap_free"], "heap bounds")
        if r["largest_free"] >= 0 and r["heap_free"] > 0:
            check(abs(100*(1-r["largest_free"]/r["heap_free"]) - r["fragmentation_pct"]) < .001,
                  "heap fragmentation mismatch")
        for key in CLOCKS:
            for name in (key, "end_"+key):
                check(r[name] == -1 or 0 < r[name] < 2000, "bad frequency")
    total, parts = rows[-1], rows[1:-1]
    check(total["distance"] > .25 and total["moves"] > 0, "no leader traversal")
    if total["companion"]:
        check(total["companion_distance"] > .25 and total["companion_draws"] > 0, "no party traversal")
    for key in COUNT:
        check(total[key] == sum(r[key] for r in parts), "wrong total for " + key)
    for key in ("distance", "companion_distance"):
        check(abs(total[key]-sum(r[key] for r in parts)) < .01, "wrong total for " + key)
    for key in ("mean_us", "process_us", "simulation_us", "prepare_us", "submit_us", "wait_us"):
        check(abs(total[key]-sum(r[key] for r in parts)/len(parts)) < .002, "wrong mean for " + key)
    check(total["worst_us"] == max(r["worst_us"] for r in parts), "wrong worst interval")
    return rows


def summarize(paths, source, packs=None):
    seen, identities, summary = set(), {}, []
    for sequence, path in enumerate(paths, 1):
        rows = read(path, source, packs)
        total = rows[-1]
        name = total["area"]
        key = (total["run_id"], name)
        check(key not in seen, "duplicate run")
        seen.add(key)
        identity = tuple(total[k] for k in CONSTANTS[1:])
        check(identities.setdefault(name, identity) == identity, "area, build or configuration mismatch")
        print(name, total["samples"], "frames", total["distance"], "m player",
              total["companion_distance"], "m companion")
        if source != "vita":
            continue
        for r in rows:
            item = {"device": source, "sequence": sequence}
            item.update((k, r[k]) for k in FIELDS if k not in {
                "run_id", "platform", "box3d_revision", "collision_crc", "thread_ticks",
                "battery_pct", "end_battery_pct"})
            summary.append(item)
        print(f"  {total['fps']:.3f} FPS, 1% low {total['low1_fps']:.3f}, "
              f"{total['lost_vblanks']} excess vblanks, {total['full_pct']:.1f}% full material observations")
    return summary


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--source", required=True, choices=("vita", "vita-emulator", "desktop", "arm-qemu"))
    ap.add_argument("--packs", type=Path)
    ap.add_argument("--export", type=Path)
    ap.add_argument("files", nargs="+", type=Path)
    args = ap.parse_args()
    if args.export and args.source != "vita":
        ap.error("physical hardware reports only for export")
    try:
        result = summarize(args.files, args.source, args.packs)
        if args.export:
            with args.export.open("w", encoding="ascii", newline="") as stream:
                writer = csv.DictWriter(stream, list(result[0]), lineterminator="\n")
                writer.writeheader()
                writer.writerows(result)
    except (ValueError, OSError, csv.Error, struct.error) as error:
        sys.exit(f"Cannot score this session. {error}")


if __name__ == "__main__":
    main()
