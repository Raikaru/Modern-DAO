"""Report a paired benchmark. Sum the matching areas within each trial before
dividing by workload, so a small scene does not get the weight of a large one.
"""
import argparse
from collections import defaultdict
import csv
import math
from pathlib import Path
from statistics import median, quantiles

ENGINES = ("PhysX", "Box3D")
LABELS = {
    "load": ("Load all areas", "ms", 1e6),
    "ray": ("Downward ray", "µs", 1000),
    "reset_move": ("Reset and move", "µs", 1000),
    "walk": ("Continuous walk update", "µs", 1000),
    "active": ("Active step", "µs", 1000),
    "idle": ("Settled step", "µs", 1000),
}


def read(path):
    pairs = defaultdict(dict)
    with path.open(encoding="ascii", newline="") as stream:
        for row in csv.DictReader(stream):
            key = row["task"], row["scene"], int(row["trial"])
            backend = row["backend"]
            if backend not in ENGINES or backend in pairs[key]:
                raise ValueError(f"Unexpected row {backend} {key}")
            ns, count = int(row["nanoseconds"]), int(row["operations"])
            if min(ns, count) <= 0 or not math.isfinite(float(row["checksum"])):
                raise ValueError(f"Invalid measurement {key}")
            pairs[key][backend] = (ns, count, int(row["first"]), float(row["checksum"]))
    if not pairs:
        raise ValueError("Empty benchmark")
    return pairs


def statistics(pairs, split=False):
    groups = defaultdict(lambda: defaultdict(dict))
    for (task, scene, trial), pair in pairs.items():
        if set(pair) != set(ENGINES):
            raise ValueError(f"Missing paired measurement for {task} {scene}")
        a, b = (pair[e] for e in ENGINES)
        if a[1] != b[1] or {a[2], b[2]} != {0, 1}:
            raise ValueError("Unequal workload or order")
        if task == "load" and a[3] != b[3]:
            raise ValueError("Different shape counts")
        key = task, scene if split or task in {"active", "idle"} else ""
        groups[key][trial][scene] = a, b
    n = max(len(trials) for trials in groups.values())
    if n < 2 or n % 2:
        raise ValueError("Expected an even number of trial pairs")
    for (task, scene), trials in groups.items():
        label, unit, scale = LABELS[task]
        if len(trials) != n or any(set(trials[i]) != set(trials[0]) for i in range(n)):
            raise ValueError("Incomplete trials")
        for name in trials[0]:
            if sum(t[name][0][2] for t in trials.values()) != n // 2:
                raise ValueError(f"Unbalanced order for {name}")
        samples = [[], []]
        operations = sum(a[1] for a, _ in trials[0].values())
        for row in trials.values():
            if sum(a[1] for a, _ in row.values()) != operations:
                raise ValueError("Operation count changed")
            for i in (0, 1):
                ns = sum(pair[i][0] for pair in row.values())
                samples[i].append(ns / scale / (1 if task == "load" else operations))
        left, right = map(median, samples)
        ratios = [b/a for a, b in zip(*samples)]
        q1, _, q3 = quantiles(ratios, n=4, method="inclusive")
        yield (label, scene, n, operations, unit, left, right, right/left, q1, q3,
               sum(v < 1 for v in ratios))


def report(path, split):
    print("Task / scene | Pairs | Operations per trial | Unit | PhysX | Box3D | Box3D time / PhysX time | Paired IQR | Box3D wins")
    print("---|---:|---:|---|---:|---:|---:|---:|---:")
    for label, scene, n, count, unit, a, b, ratio, q1, q3, wins in statistics(read(path), split):
        print(f"{label} {scene} | {n} | {count:,} | {unit} | {a:.3f} | {b:.3f} | "
              f"{ratio:.3f} | {q1:.3f}–{q3:.3f} | {wins}/{n}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path)
    parser.add_argument("--split", action="store_true", help="show individual scene medians")
    args = parser.parse_args()
    report(args.csv, args.split)
