"""Compare the two private provider test folders and export compact, asset-free evidence."""

from collections import Counter
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
import re
import statistics


def check(ok, reason):
    if not ok:
        raise ValueError(reason)


def number(x):
    value = float(x)
    check(math.isfinite(value), "Non-finite measurement")
    return value


def rows(p):
    with p.open(encoding="ascii", newline="") as stream:
        items = list(csv.DictReader(stream))
    check(items and all(None not in row and None not in row.values() for row in items), "Check " + str(p))
    return items


def match(p, pattern):
    result = re.search(pattern, p.read_text(encoding="ascii", errors="replace"))
    check(result, "Unexpected log format or failed test in " + str(p))
    return result.groups()


def table(dest, records):
    with dest.open("w", newline="", encoding="ascii") as f:
        writer = csv.DictWriter(f, fieldnames=list(records[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(records)


def pairs(left, right, msg):
    check(len(left) == len(right) > 0, msg)
    return zip(left, right)


def same(a, b, name):
    check((a / name).read_bytes() == (b / name).read_bytes(), "Different " + name)
    return rows(a / name)


def trees(x86, x64, data):
    models = same(x86, x64, "trees.csv")
    wind = same(x86, x64, "wind.csv")
    forest = same(x86, x64, "forest.csv")
    check(forest == rows(x64 / "forest-control.csv"), "Changed forest draw lists")
    check([int(r["frame"]) for r in forest] == list(range(10)), "Missing forest frame")
    check(all(int(r["instances"]) == 13 * len(models) for r in forest), "Small forest")
    check([int(r["id"]) for r in models] == list(range(len(data["trees"]))), "Missing model")
    check([int(r["profile"]) for r in wind] == list(range(len(data["wind"]))), "Missing wind preset")
    check(all((r["frames"], r["matrices"], r["angles"]) == ("120", "6", "8") for r in wind),
          "Unexpected wind parameters")
    counts = {}
    for field in ("vertices", "indices", "levels", "leaves", "cards", "mesh_leaves", "billboards",
                  "colliders", "unused_nonfinite_positions"):
        counts[field] = sum(int(t[field]) for t in models)
    count, allocated, released = map(int, match(x64 / "trees.log",
        r"Trees (\d+), pointer 8, native view allocations (\d+) releases (\d+)"))
    check(count == len(models) and allocated == released and allocated, "Tree view lifetime")
    match(x86 / "trees.log", rf"Trees {count}, pointer 4,")
    lod = rows(x64 / "lod.csv")
    check([int(r["instances"]) for r in lod] == [1, 64, 256, 1024, 4097], "Missing LOD group")
    for r in lod:
        check(int(r["checked"]) == int(r["instances"]) * int(r["rounds"]) and
              number(r["batch_median_ms"]) > 0 and number(r["scalar_median_ms"]) > 0,
              "Incomplete LOD measurement")
    return dict(trees=count, **counts, released_views=released, scalar_lods=count * 33,
                forest_frames=len(forest), forest_groups=int(forest[0]["groups"]),
                forest_instances=int(forest[0]["instances"]),
                forest_active_updates=sum(int(r["active"]) for r in forest),
                batched_lods=sum(int(r["checked"]) for r in lod), wind_profiles=len(wind),
                wind_frames=sum(int(r["frames"]) for r in wind)), lod


def meshes(x86, x64, data):
    for base in (x86, x64):
        check((base / "meshes.csv").read_bytes() == (base / "game-meshes.csv").read_bytes(),
              "Game stream mismatch")
        for name in ("meshes", "game-meshes"):
            match(base / (name + ".log"), r"Streams \d+ failed 0 vertices \d+ triangles \d+ SDK messages 0")
    a, b = [rows(p / "meshes.csv") for p in (x86, x64)]
    check(len(a) == len(data["cooked"]), "Mesh record count")
    for i, (s, t) in enumerate(pairs(a, b, "Mesh count mismatch")):
        sample = data["cooked"][i]
        check(int(s["id"]) == i and s["type"] == sample["kind"] and
              int(s["bytes"]) == sample["size"], f"Unexpected mesh {i}")
        # The legacy cloth path reads the geometry prefix directly. It never
        # passes the old solver stream to the 2.8.4 reader.
        check(s.pop("read") == s["bytes"] and t.pop("read") ==
              ("0" if s["type"] == "CLTH" else s["bytes"]), f"Unexpected stream position {i}")
        check(s == t, f"Geometry mismatch {i}")
    totals = {}
    for kind in sorted(set(r["type"] for r in a)):
        group = [r for r in a if r["type"] == kind]
        totals[kind] = dict(records=len(group), distinct=len({r["sha256"] for r in data["cooked"]
                            if r["kind"] == kind}), vertices=sum(int(r["vertices"]) for r in group),
                            triangles=sum(int(r["triangles"]) for r in group))
    return totals, [r for r in a if r["type"] == "CLTH"]


def cloth(x86, x64, expected):
    configs = {"x86_281": x86 / "cloth.csv", "x86_281_recooked": x86 / "recook.csv",
               "x64_284": x64 / "cloth.csv"}
    if (x86 / "control284").exists():
        configs["x86_284"] = x86 / "control284/cloth.csv"
    motion = {}
    for config, path in configs.items():
        samples = rows(path)
        match(path.with_suffix(".log"), rf"Simulated {len(expected)} cloths for {len(expected)*60} steps, 0 SDK messages")
        for r, mesh in pairs(samples, expected, "Cloth count mismatch"):
            check(r["id"] == mesh["id"] and r["vertices"] == mesh["vertices"] and
                  int(r["indices"]) == 3 * int(mesh["triangles"]) and int(r["steps"]) == 60,
                  "Wrong simulation inputs")
            check(number(r["anchor_drift"]) == number(r["buffer_delta"]) == 0 and
                  number(r["max_motion"]) > 0, "Cloth drift or stationary cloth")
        motion[config] = [number(r["max_motion"]) for r in samples]

    def delta(left, right):
        diff = [abs(u-v) for u, v in zip(motion[left], motion[right])]
        return dict(changed=sum(v != 0 for v in diff), mean=round(statistics.mean(diff), 10),
                    maximum=round(max(diff), 10))

    result = dict(records=len(expected), steps_per_configuration=len(expected)*60,
                  anchor_drift=0, output_buffer_delta=0,
                  recook_281=delta("x86_281", "x86_281_recooked"),
                  port=delta("x86_281", "x64_284"))
    if "x86_284" in configs:
        result.update(solver_x86=delta("x86_281_recooked", "x86_284"),
                      architecture_284=delta("x86_284", "x64_284"))
    return result


def areas(x86, x64, data):
    results = []
    for i, info in enumerate(data["areas"]):
        name = f"area{i:04d}"
        records = []
        for base, sdk in ((x86, 281), (x64, 284)):
            log = base / (name + ".log")
            match(log, rf"SDK {sdk}, pointer {'4' if sdk == 281 else '8'} bytes")
            match(log, rf"source {info['sdk']} actors {info['actors']} shapes {info['shapes']}")
            match(log, r"SDK writer bytes [1-9]\d* readable 1")
            match(log, r"NXU warnings 0")
            scene = list(map(int, match(log, r"instantiated 1, actors (\d+) shapes (\d+) records (\d+)/(\d+) "
                                            r"meshes (\d+) out-of-order 0 failures 0")))
            check(scene[2:4] == [info["actors"], info["shapes"]], f"Missing metadata in {name}")
            records.append(scene)
        check(records[0] == records[1], f"Different actor/shape/mesh counts in {name}")
        a, b = [rows(p / (name + ".csv")) for p in (x86, x64)]
        check(len(a) == 1024, f"Incomplete ray grid in {name}")
        differences = []
        hits = 0
        for s, t in pairs(a, b, "Ray count mismatch"):
            check(all(number(s[k]) == number(t[k]) for k in ("x", "y", "z", "hit", "type")),
                  f"Ray origin or contact mismatch in {name}")
            check(s["hit"] in ("0", "1"), "Invalid hit flag")
            hits += int(s["hit"])
            differences.append(abs(number(s["distance"]) - number(t["distance"])))
        results.append(dict(area=i, sdk=info["sdk"], actors=scene[0], shapes=scene[1], meshes=scene[4],
                            rays=len(a), hits=hits, changed_distances=sum(v != 0 for v in differences),
                            max_distance_delta=round(max(differences), 10)))
    check(results, "No area tests")
    summary = {k:sum(r[k] for r in results) for k in
               ("actors", "shapes", "meshes", "rays", "hits", "changed_distances")}
    summary.update(count=len(results), sources=dict(Counter(r["sdk"] for r in results)),
                   max_distance_delta=max(r["max_distance_delta"] for r in results))
    return summary, results


def motion(x86, x64, colliders):
    result = []
    for folder in (x86, x64):
        log = folder / "motion.log"
        z, x, height, ground = match(log,
            r"180 steps, body z (\S+), controller x (\S+) z (\S+), ground contacts (\d+)")
        hits, spheres, capsules, boxes, dist = match(log,
            r"Tree contacts (\d+), spheres (\d+) capsules (\d+) boxes (\d+), aggregate ray distance (\S+)")
        check(int(hits) == colliders == int(spheres) + int(capsules) + int(boxes), "Tree contact mismatch")
        result.append(dict(steps=180, body_z=number(z), controller_x=number(x), controller_z=number(height),
                           grounded_steps=int(ground), contacts=int(hits), spheres=int(spheres),
                           capsules=int(capsules), boxes=int(boxes), distance_sum=number(dist)))
    check(all(result[0][key] == result[1][key] for key in result[0] if key != "distance_sum"),
          "Body, character or collider result differs")
    return dict(x86=result[0], x64=result[1])


def workers(base, arch, cloth_count, area_count, trial):
    samples = rows(base / (trial + ".csv"))
    mask = match(base / (trial + ".log"), r"Test process affinity (0x[0-9a-fA-F]+)")[0]
    processors = int(mask, 16).bit_count()
    check(processors and (trial != "two-cpus" or processors == 2), "Unexpected CPU count")
    config = {"one": (1, 0, 0), "eight": (8, 0, 0), "all": (cloth_count, 0, 0),
              "mixed": (8, area_count, 128)}
    check(len(samples) == len(config) * 25, "Incomplete worker timing results")
    results = []
    for name, expected in config.items():
        for w in range(5):
            group = [r for r in samples if r["case"] == name and int(r["workers"]) == w]
            check(sorted(int(r["round"]) for r in group) == list(range(5)), "Missing worker round")
            for r in group:
                check(tuple(int(r[k]) for k in ("cloths", "static_actors", "boxes")) == expected and
                      int(r["steps"]) == 90 and int(r["scalar_samples"]) > 0 and
                      0 <= int(r["changed"]) <= int(r["scalar_samples"]), "Unexpected workload")
                check(0 < number(r["median_us"]) <= number(r["p95_us"]) and number(r["mean_us"]) > 0,
                      "Bad timing")
                if w == 0 and int(r["round"]) == 0:
                    check(not int(r["changed"]) and number(r["max_abs_delta"]) == 0, "Bad control")
            def median(key):
                return statistics.median(number(r[key]) for r in group)
            results.append(dict(target=arch, processors=processors, case=name, workers=w, rounds=len(group),
                                steps=int(group[0]["steps"]), median_us=median("median_us"),
                                median_p95_us=median("p95_us"), median_mean_us=median("mean_us"),
                                max_changed=max(int(r["changed"]) for r in group),
                                max_delta=max(number(r["max_abs_delta"]) for r in group)))
    return results


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    for arg in ("x86", "x64", "fixtures", "out"):
        cli.add_argument("--" + arg, type=Path, required=True)
    cli.add_argument("--trees-only", action="store_true")
    args = cli.parse_args()
    a, b = args.x86, args.x64
    manifest = (args.fixtures / "manifest.json").read_bytes()
    data = json.loads(manifest)
    for folder in (a, b):
        check((folder / "inputs.sha256").read_text().strip() == hashlib.sha256(manifest).hexdigest(),
              "Compared different fixture sets")
    tree, lod = trees(a, b, data)
    summary = dict(speedtree=tree)
    reports = {"lod.csv": lod}
    if not args.trees_only:
        summary["geometry"], expected = meshes(a, b, data)
        summary["cloth_peak_displacement_deltas"] = cloth(a, b, expected)
        summary["areas"], reports["areas.csv"] = areas(a, b, data)
        summary["motion"] = motion(a, b, tree["colliders"])
        for bench in ("workers", "two-cpus"):
            name = bench + ".csv"
            if (a / name).is_file() or (b / name).is_file():
                reports[name] = []
                for folder, arch in ((a, "x86"), (b, "x64")):
                    reports[name].extend(workers(folder, arch, len(expected),
                                                 max(t["actors"] for t in data["areas"]), bench))
    check(not args.out.exists() or not any(args.out.iterdir()), "Use a fresh summary folder")
    args.out.mkdir(parents=True, exist_ok=True)
    text = json.dumps(summary, indent=2, allow_nan=False) + "\n"
    (args.out / "measurements.json").write_bytes(text.encode("ascii"))
    for name, records in reports.items():
        table(args.out / name, records)
    print(text, end="")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, OSError) as exc:
        raise SystemExit(str(exc)) from exc
