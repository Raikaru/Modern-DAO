"""Validate DAO Trail presentation telemetry and export anonymous block statistics."""
import argparse
import csv
import math
from pathlib import Path
import re
import struct
import sys
import zlib

if __package__:
    from .recordings import parse_plan
else:
    from recordings import parse_plan

TEXT = set("run_id platform source box3d_revision area kernel mode block status".split())
REAL = set("""mean_us median_us p95_us p99_us worst_us fps low1_fps process_us process_p99_us work_us
movement_us simulation_us prepare_us submit_us wait_us pace_us gpu_us draws triangles distance
player_draws companion_distance companion_draws ready_us ready_p95_us presented_us display_us
display_p99_us full_pct fragmentation_pct residents resident_draws contacts_drawn""".split())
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
TRIAL = "plan_crc display_pacer actor_limit residents resident_draws resident_updates contacts_drawn revision".split()
TOUR = FIELDS[:-1] + TRIAL + ["status"]
TRIAL_KEYS = ("plan_crc", "display_pacer", "actor_limit", "revision")


def check(valid, reason):
    if not valid:
        raise ValueError(reason)


def validate_refresh(rows, legacy_wrap):
    # Version 1.01 widened a 16-bit counter to uint32 before subtraction.
    # Diagnose the impossible aggregate independently of the CSV status.
    # A 60 Hz interval must have both a plausible time and pulse count.
    adjustment = 2**32 - 2**16
    for r in rows:
        r["counter_wrap"] = 0
        if r["source"] != "display":
            continue
        pulses, excess = r["vblanks"], r["lost_vblanks"]
        expected = r["display_us"]*r["intervals"]*60/1.001e6
        if pulses >= adjustment:
            check(legacy_wrap and "revision" not in r and excess >= adjustment,
                  "impossible refresh count, check 1.01 counter rollover")
            pulses -= adjustment
            check(0 <= excess-adjustment <= pulses and abs(pulses-expected) <= 1.1,
                  "not a single 16-bit counter rollover")
            r["vblanks"] = pulses
            # One or two pulses can straddle that boundary. The aggregate
            # lacks the actual interval, so its positive excess is unknown.
            r["lost_vblanks"] = -1
            r["counter_wrap"] = 1
            print("1.01 counter rollover in",r["area"],"block",r["block"],
                  "- corrected refresh total, left excess unavailable",file=sys.stderr)
        else:
            check(0 <= excess <= pulses and abs(pulses-expected) <= 2.5,
                  "refresh counts inconsistent with callback times")
    for key in ("vblanks", "counter_wrap"):
        check(rows[-1][key] == sum(r[key] for r in rows[1:-1]), "counter total mismatch")


def validate_plan(folder, row, source):
    area, run = row["area"], row["run_id"]
    request = folder/f"area-request-{run}-{area}-tour.txt"
    check(request.is_file() and not request.is_symlink() and request.stat().st_size < 1536, "missing tour input")
    data = request.read_bytes()
    prefix = f"DAOV1 {run} {area}-tour ".encode("ascii")
    check(data.startswith(prefix) and data.endswith(b"\n"), "tour ID mismatch")
    plan = data[len(prefix):-1]
    if area == "campaign":
        # trail-results reconstructs the complete command from the signed
        # batch. Trial::parse receives only the controls after the data ID.
        release, space, plan = plan.partition(b" ")
        check(space and re.fullmatch(b"[a-f0-9]{32}", release) and release != b"0"*32,
              "invalid campaign data ID")
        row["release"] = release
    check(zlib.crc32(plan) == row["plan_crc"], "changed tour input")
    width, pool, kernel, cadence, limit, ticks = parse_plan(plan)
    if area == "campaign":
        check(cadence or ticks <= 900, "input exceeds campaign tour")
    check(row["budget_bytes"] == pool << 20 or (row["platform"] == "host" and row["budget_bytes"] == 0),
          "wrong texture budget")
    check((width,cadence,limit) == (row["width"],row["display_pacer"],row["actor_limit"]),
          "wrong tour options")
    check(row["kernel"] == ("neon" if kernel and source!="desktop" else "scalar"), "wrong tour kernel")


def campaign_start(root):
    path = root/"start.txt"
    check(not path.is_symlink() and path.is_file() and 0 < path.stat().st_size <= 512,
          "missing campaign start")
    words = path.read_text(encoding="ascii").split()
    check(len(words) in (8, 9) and words[0] == "DAO-START-1" and
          re.fullmatch("[a-z0-9_-]{1,32}", words[1]) and len(words[2]) <= 128 and
          all(s.isdecimal() and int(s) < 2**32 for s in words[3:8]) and
          any(map(int, words[4:8])) and (len(words) == 8 or words[8] == "placed-actors"),
          "invalid campaign start")
    folder = root/"scenes"
    check(not folder.is_symlink() and folder.is_dir(), "missing campaign scenes")
    return folder, words[1]


def party_size(scene):
    with scene.open("rb") as stream:
        header = stream.read(136)
        check(len(header) == 136, "short scene header")
        sig, version = struct.unpack_from("<8sI", header)
        check(sig == b"DAOVITA\0" and 2 <= version <= 7, "wrong scene")
        if version <= 5:
            return 2 if version in (3, 5) else 1
        # The roster precedes the optional resident table and texture bytes.
        pixels, = struct.unpack_from("<I", header, 44)
        start = scene.stat().st_size - pixels - (436 if version == 7 else 0) - 740
        check(start >= 136 + 32, "missing party roster")
        stream.seek(start)
        size, = struct.unpack("<I", stream.read(4))
        check(1 <= size <= 4, "invalid party roster")
        return size


def read(path, source, packs=None, legacy_wrap=False, requests=None):
    check(not path.is_symlink() and path.is_file() and 0 < path.stat().st_size <= 65536, "bad size")
    with path.open(encoding="ascii", newline="") as stream:
        reader = csv.DictReader(stream)
        tour = reader.fieldnames == TOUR
        fields = TOUR if tour else FIELDS
        check(reader.fieldnames == fields, "wrong telemetry schema")
        rows = list(reader)
    check(len(rows) == 12 and all(None not in r and None not in r.values() for r in rows), "partial series")
    row = rows[0]
    area, run = row["area"], row["run_id"]
    check((area in SCENES or (tour and area == "campaign")) and
          re.fullmatch("[a-f0-9]{32}", run), "wrong area or ID")
    if area == "campaign":
        check(packs is not None, "campaign tour requires --packs with the original conversion")
    check(re.fullmatch("[a-f0-9]{40}|unversioned", row["box3d_revision"]), "unknown build")
    if path.name.startswith(("area-result-", "qa-result-")):
        name = "tour" if tour else "pace"
        prefix = path.name.split("-", 1)[0]
        check(path.name == f"{prefix}-result-{run}-{area}-{name}.csv" and run != "0"*32, "request mismatch")
    handheld = source in ("vita", "vita-emulator")
    check(row["platform"] == ("vita" if handheld else "host"), "incorrect platform")
    check(row["kernel"] == ("scalar" if source == "desktop" else "neon") or
          (tour and row["kernel"] == "scalar"), "incorrect kernel")
    check(row["mode"] == "paced", "unpaced session")
    for r in rows:
        for key in fields:
            if key in TEXT:
                continue
            r[key] = float(r[key]) if key in REAL else int(r[key])
            check(math.isfinite(r[key]) and r[key] >= -1, "invalid " + key)
    if tour:
        validate_plan(requests or path.parent,row,source)
    if packs:
        root, name = campaign_start(packs) if area == "campaign" else (packs, area)
        collision, scene = (root/(name+ext) for ext in (".bin", ".dav"))
        check(not collision.is_symlink() and not scene.is_symlink() and
              collision.is_file() and scene.is_file(), "missing scene pair")
        check(zlib.crc32(collision.read_bytes()) == row["collision_crc"], "wrong collision")
        party = party_size(scene) > 1 and row.get("actor_limit",1)>0
        check(row["companion"] == int(party) and scene.stat().st_size == row["dav_bytes"], "wrong scene")
    for i, r in enumerate(rows):
        label, frames = ("warmup", 60) if not i else ("total", 1800) if i == 11 else (str(i), 180)
        check(all(r[k] == row[k] for k in CONSTANTS), "scene changed during run")
        check(r["block"] == label and r["samples"] == frames, "wrong block order or length")
        resolutions = [(960,544),(720,408),(480,272)] if tour else [(960,544)]
        check((r["width"],r["height"]) in resolutions and r["companion"] in (0, 1), "unexpected settings")
        if tour:
            check(all(r[k] == row[k] for k in TRIAL_KEYS) and r["display_pacer"] in (0,1)
                  and r["revision"] == 102 and 0 <= r["actor_limit"] <= 12, "invalid trial fields")
            check(0 <= r["residents"] <= r["actor_limit"] and r["resident_draws"] >= r["residents"]
                  and 0 <= r["resident_updates"] <= frames and 0 <= r["contacts_drawn"] <= 16,
                  "invalid resident counters")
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
    if tour:
        check(total["resident_updates"] == sum(r["resident_updates"] for r in parts),
              "incorrect resident update count")
        for key in ("residents","resident_draws","contacts_drawn"):
            check(abs(total[key]-sum(r[key] for r in parts)/len(parts)) < .002, "bad mean " + key)
    else:
        check(total["distance"] > .25 and total["moves"] > 0, "no leader traversal")
    if total["companion"] and not tour:
        check(total["companion_distance"] > .25 and total["companion_draws"] > 0, "no party traversal")
    for key in COUNT:
        check(total[key] == sum(r[key] for r in parts), "wrong total for " + key)
    for key in ("distance", "companion_distance"):
        check(abs(total[key]-sum(r[key] for r in parts)) < .01, "wrong total for " + key)
    for key in ("mean_us", "process_us", "simulation_us", "prepare_us", "submit_us", "wait_us"):
        check(abs(total[key]-sum(r[key] for r in parts)/len(parts)) < .002, "wrong mean for " + key)
    check(total["worst_us"] == max(r["worst_us"] for r in parts), "wrong worst interval")
    validate_refresh(rows,legacy_wrap)
    return rows


def summarize(paths, source, packs=None, legacy_wrap=False, requests=None):
    seen, identities, summary = set(), {}, []
    recorded = None
    campaign = None
    for sequence, path in enumerate(paths, 1):
        rows = read(path, source, packs, legacy_wrap, requests)
        total = rows[-1]
        tour = "revision" in total
        check(recorded is None or recorded == tour, "score tours separately from fixed presets")
        recorded = tour
        name = total["area"]
        if name == "campaign":
            check(campaign is None or campaign == rows[0]["release"], "campaign data changed during batch")
            campaign = rows[0]["release"]
        key = (total["run_id"], name)
        check(key not in seen, "duplicate run")
        seen.add(key)
        identity = tuple(total[k] for k in CONSTANTS[1:])
        config = (name,total.get("plan_crc"))
        check(identities.setdefault(config, identity) == identity, "area, build or configuration mismatch")
        print(name, total["samples"], "frames", total["distance"], "m player",
              total["companion_distance"], "m companion")
        if source != "vita":
            continue
        for r in rows:
            item = {"device": source, "sequence": sequence, "counter_wrap": r["counter_wrap"]}
            item.update((k, r[k]) for k in (TOUR if tour else FIELDS) if k not in {
                "run_id", "platform", "box3d_revision", "collision_crc", "thread_ticks",
                "battery_pct", "end_battery_pct"})
            summary.append(item)
        excess = "unknown" if total["lost_vblanks"]<0 else str(total["lost_vblanks"])
        print(f"  {total['fps']:.3f} FPS, 1% low {total['low1_fps']:.3f}, "
              f"{excess} excess vblanks, {total['full_pct']:.1f}% full material observations")
    return summary


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--source", required=True, choices=("vita", "vita-emulator", "desktop", "arm-qemu"))
    ap.add_argument("--packs", type=Path, help="scene directory or campaign conversion containing start.txt")
    ap.add_argument("--requests", type=Path, help="directory containing the matching tour requests")
    ap.add_argument("--export", type=Path)
    ap.add_argument("--legacy-vcount-wrap", action="store_true",
                    help="recover the refresh sum of an affected 1.01 run and suppress its excess count")
    ap.add_argument("files", nargs="+", type=Path)
    args = ap.parse_args()
    if args.export and args.source != "vita":
        ap.error("physical hardware reports only for export")
    try:
        result = summarize(args.files, args.source, args.packs, args.legacy_vcount_wrap, args.requests)
        if args.export:
            with args.export.open("w", encoding="ascii", newline="") as stream:
                writer = csv.DictWriter(stream, list(result[0]), lineterminator="\n")
                writer.writeheader()
                writer.writerows(result)
    except (ValueError, OSError, csv.Error, struct.error) as error:
        sys.exit(f"Cannot score this session. {error}")


if __name__ == "__main__":
    main()
