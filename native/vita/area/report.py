"""Check complete DAO Trail reports. Export aggregate data without run IDs."""
import argparse
import csv
import itertools
import math
from pathlib import Path
import re
import statistics
import sys
import zlib

AREAS = ("forest", "ruins", "denerim")
COUNTS = (1, 4, 16, 32, 64)
SIZES = ((960, 544), (720, 408), (480, 272))
TEXT = ("run_id", "platform", "box3d_revision", "area", "workload", "kernel", "status")
FIELDS = """run_id platform box3d_revision area collision_crc dav_bytes workload kernel controllers
width height samples mean_us median_us p95_us p99_us worst_us fps low1_fps over_33333
movement_us rays_us rigid_us cloth_us simulation_us prepare_us submit_us wait_us gpu_us
draws triangles actors shapes bodies particles moves grounded blocked rays hits contacts triggers
finite correct digest neon_calls elapsed_us thread_ticks arm_mhz gpu_mhz bus_mhz xbar_mhz dram_mhz
battery_centi_c battery_pct end_arm_mhz end_gpu_mhz end_bus_mhz end_xbar_mhz end_battery_centi_c
end_battery_pct peak_heap heap_used heap_free free_blocks largest_free fragmentation_pct user_free
cdram_free phycont_free allocations requested_bytes geometry_bytes texture_bytes target_bytes
staging_bytes instance_bytes status""".split()
CLOCKS = ("arm_mhz", "gpu_mhz", "bus_mhz", "xbar_mhz")
PASSED = ("digest", "moves", "grounded", "blocked", "rays", "hits", "contacts", "triggers")
FLOATS = set("mean_us median_us p95_us p99_us worst_us fps low1_fps movement_us rays_us rigid_us "
             "cloth_us simulation_us prepare_us submit_us wait_us gpu_us draws triangles fragmentation_pct".split())
TIMING = "mean_us median_us p95_us p99_us worst_us fps low1_fps over_33333 movement_us rays_us rigid_us cloth_us simulation_us prepare_us submit_us wait_us gpu_us draws triangles".split()
MEMORY = "peak_heap heap_used heap_free free_blocks largest_free fragmentation_pct user_free cdram_free phycont_free allocations requested_bytes geometry_bytes texture_bytes target_bytes staging_bytes instance_bytes".split()


def require(test, message):
    if not test:
        raise ValueError(message)


def read(path, source, packs=None):
    """A platform string alone cannot identify hardware. Require provenance from the caller."""
    require(not path.is_symlink() and path.is_file() and 0 < path.stat().st_size <= 65536, "bad file size")
    with path.open(encoding="ascii", newline="") as stream:
        reader = csv.DictReader(stream)
        require(reader.fieldnames == FIELDS, "unexpected header")
        rows = list(reader)
    require(rows and all(None not in r and None not in r.values() for r in rows), "truncated report")
    row = rows[0]
    area = row["area"]
    task = "render" if row["workload"] == "render" else "physics"
    run = row["run_id"]
    require(area in AREAS and re.fullmatch("[0-9a-f]{32}", run), "unexpected area or run ID")
    require(re.fullmatch("[0-9a-f]{40}|unversioned", row["box3d_revision"]), "unexpected revision")
    if path.name.startswith("area-result-"):
        require(path.name == f"area-result-{run}-{area}-{task}.csv", "wrong request or area")
        require(run != "0"*32, "linked response contains a manual run ID")
    platform = "vita" if source in ("vita", "vita-emulator") else "host"
    variant = ("scalar", "neon") if source != "desktop" else ("scalar",)
    require(row["platform"] == platform, "incorrect platform")
    expected = ([("render", variant[-1], 1, w, h, 180) for w, h in SIZES] if task == "render" else
                [(mode, kernel, count, 0, 0, 96) for mode, count, kernel in
                 itertools.product(("motion", "mixed"), COUNTS, variant)])
    require(len(rows) == len(expected), "wrong number of workloads")
    invariant = (*FIELDS[:6], "actors", "shapes")
    for r in rows:
        for name in FIELDS:
            if name not in TEXT:
                r[name] = float(r[name]) if name in FLOATS else int(r[name])
                require(math.isfinite(r[name]) and r[name] >= -1, "invalid number in "+name)
    if packs:
        require(row["collision_crc"] == zlib.crc32((packs/(area+".bin")).read_bytes()), "collision mismatch")
        require(row["dav_bytes"] == (packs/(area+".dav")).stat().st_size, "scene size mismatch")
    controls = {}
    for r, goal in zip(rows, expected):
        require(all(r[k] == row[k] for k in invariant), "inconsistent scene or build")
        require(tuple(r[k] for k in FIELDS[6:12]) == goal, "wrong workload or order")
        n = r["samples"]
        require(r["status"] == "PASS" and r["finite"] == r["correct"] == n, "device check failed")
        require(r["actors"] > 0 and r["shapes"] >= r["actors"], "empty scene")
        require(0 <= r["median_us"] <= r["p95_us"] <= r["p99_us"] <= r["worst_us"] and
                0 < r["mean_us"] <= r["worst_us"], "invalid duration distribution")
        require(0 <= r["over_33333"] <= n and r["elapsed_us"] >= n*(r["mean_us"]-.001),
                "inconsistent total time")
        require(r["peak_heap"] >= r["heap_used"] and r["largest_free"] <= r["heap_free"], "heap bounds")
        if r["largest_free"] >= 0 and r["heap_free"] > 0:
            require(abs(100*(1-r["largest_free"]/r["heap_free"]) - r["fragmentation_pct"]) < .001,
                    "fragmentation mismatch")
        else:
            require(r["fragmentation_pct"] == -1, "inferred fragmentation without a largest span")
        if source == "vita":
            for key in CLOCKS:
                require(all(r[x] == -1 or 0 < r[x] < 2000 for x in (key, "end_"+key)), "implausible clock")
        if task == "render":
            require(r["moves"] > 0 and r["draws"] > 0 and r["triangles"] > 0, "empty graphics workload")
            require(r["low1_fps"] > 0 and r["low1_fps"] <= r["fps"]+.01 and
                    abs(r["fps"] - 1e6/r["mean_us"]) < .01, "inconsistent frame rate")
            require(r["simulation_us"] + .01 >= r["movement_us"], "simulation time mismatch")
            continue
        key = (r["workload"], r["controllers"])
        mixed = key[0] == "mixed"
        require(r["moves"] == r["rays"] == n*key[1] and 0 < r["hits"] <= r["rays"] and
                0 < r["grounded"] <= r["moves"] and 0 <= r["blocked"] <= r["moves"], "bad route counts")
        require((r["bodies"], r["particles"]) == ((8, 64) if mixed else (0, 0)), "bad mixed scene")
        require((r["triggers"] > 0) == mixed, "missing or unexpected triggers")
        require(abs(r["mean_us"] - sum(r[x] for x in ("movement_us", "rays_us", "rigid_us", "cloth_us")))
                < .003, "phase total mismatch")
        if r["kernel"] == "scalar":
            controls[key] = r
            require(r["neon_calls"] == 0, "NEON active in scalar run")
        else:
            require(all(r[name] == controls[key][name] for name in PASSED), "scalar/NEON mismatch")
            require(not mixed or r["neon_calls"] > 0, "NEON contact path not exercised")
    return rows


def summarize(files, source, packs=None):
    jobs = set()
    groups = {}
    identities = {}
    for path in files:
        rows = read(path, source, packs)
        row = rows[0]
        task = "render" if row["width"] else "physics"
        job = (row["run_id"], row["area"], task)
        require(job not in jobs, "duplicate test")
        jobs.add(job)
        # The graphics scene can add stationary character capsules. The
        # physics matrix builds only the static collection and its own actors.
        ident = tuple(row[k] for k in ("box3d_revision", "collision_crc", "dav_bytes"))
        require(identities.setdefault(row["area"], ident) == ident, "multiple area versions")
        geometry = (row["actors"], row["shapes"])
        require(identities.setdefault((row["area"],task),geometry) == geometry, "different collision sets")
        for r in rows:
            key = tuple(r[k] for k in ("area", "workload", "kernel", "controllers", "width", "height"))
            groups.setdefault(key, []).append(r)
    require(groups, "no reports supplied")
    out = []
    for group in groups.values():
        first = group[0]
        item = dict(source=source, area=first["area"], workload=first["workload"], kernel=first["kernel"],
                    controllers=first["controllers"], width=first["width"], height=first["height"],
                    runs=len(group), samples=sum(r["samples"] for r in group))
        for key in ("actors", "shapes"):
            item[key] = first[key]
        for key in ("moves", "blocked", "rays", "hits", "contacts", "triggers", "neon_calls"):
            item[key] = sum(r[key] for r in group)
        if first["workload"] != "render":
            require(all(r["digest"] == first["digest"] for r in group), "movement changed between repetitions")
        # Emulation establishes correctness only. Do not publish host latency as device speed.
        if source == "vita":
            for k in TIMING+MEMORY:
                values = [r[k] for r in group]
                if k in ("worst_us", "peak_heap"):
                    item[k] = max(values)
                elif k == "over_33333":
                    item[k] = sum(values)
                elif min(values) >= 0:
                    item[k] = round(statistics.median(values), 3)
                else:
                    item[k] = -1
            for k in (*CLOCKS, "battery_centi_c"):
                readings = [r[name] for r in group for name in (k, "end_"+k)]
                item["min_"+k] = min(readings)
                item["max_"+k] = max(readings)
        out.append(item)
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path)
    parser.add_argument("--source", required=True, choices=("vita", "vita-emulator", "arm-qemu", "desktop"))
    parser.add_argument("--packs", type=Path, help="verify sizes and collision CRCs against the private input packs")
    parser.add_argument("--export", type=Path)
    args = parser.parse_args()
    try:
        rows = summarize(args.files, args.source, args.packs)
        for r in rows:
            label = f"{r['width']}x{r['height']}" if r["width"] else f"{r['controllers']} controllers"
            message = f"{r['area']:8s} {r['workload']:7s} {r['kernel']:6s} {label:16s} {r['samples']:5d} samples"
            if args.source == "vita":
                message += f"  mean {r['mean_us']/1000:7.3f} ms  p99 {r['p99_us']/1000:7.3f} ms"
                if r["width"]:
                    message += f"  {r['fps']:.2f} fps  1% low {r['low1_fps']:.2f}"
            print(message)
        if args.export:
            with args.export.open("w", encoding="ascii", newline="") as stream:
                writer = csv.DictWriter(stream, fieldnames=list(rows[0]), lineterminator="\n")
                writer.writeheader()
                writer.writerows(rows)
        print("Verified", args.source, len(rows), "workloads")
    except (ValueError, OSError, csv.Error) as error:
        sys.exit(f"Cannot score these reports. {error}")


if __name__ == "__main__":
    main()
