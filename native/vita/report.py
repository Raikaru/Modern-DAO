"""Verify complete linked Vita sessions and print aggregate timings without run IDs."""
import argparse
import csv
import re
import sys
from pathlib import Path
from statistics import median

PRESETS = ("standard", "queries", "crowd", "cloth")
WORKLOADS = (("rays", 1024, 1), ("sweeps", 384, 1), ("walking", 384, 1),
             ("active", 120, 32), ("sleeping", 120, 32), ("cloth", 90, 64))
HEADER = ("run_id,pass,platform,box3d_revision,disable_simd,workload,iterations,"
          "items_per_iteration,finite,correct,elapsed_us,status")


def workload(preset, index):
    name, iterations, items = WORKLOADS[index % len(WORKLOADS)]
    if preset == "queries" and name in ("rays", "sweeps", "walking"):
        iterations *= 4
    elif preset == "crowd" and name in ("active", "sleeping"):
        items = 128
    elif preset == "cloth" and name == "cloth":
        items = 256
    return name, iterations, items


def read(path, limit):
    if path.is_symlink() or not path.is_file():
        raise ValueError("Expected a regular request or result file")
    with path.open("rb") as stream:
        body = stream.read(limit + 1)
    if len(body) > limit:
        raise ValueError("Unexpected linked file size")
    return body.decode("ascii")


def samples(folder, platform="vita", expected=None):
    """Reject partial sessions and mixed providers before producing any timings."""
    counters = {p: 0 for p in PRESETS}
    data = {}
    pending = {}
    revision = None
    for request in folder.glob("request-*.txt"):
        match = re.fullmatch(r"request-([a-f0-9]{32})-([a-z]+)\.txt", request.name)
        if not match:
            raise ValueError("Invalid request filename")
        token, preset = match.groups()
        if (token in pending or preset not in counters or
                read(request, 96).strip() != f"DAOB1 {token} {preset}"):
            raise ValueError("Invalid or duplicate request")
        pending[token] = preset
    for path in folder.glob("result-*.csv"):
        match = re.fullmatch(r"result-([a-f0-9]{32})-([a-z]+)\.csv", path.name)
        if not match:
            raise ValueError("Invalid result filename")
        token, preset = match.groups()
        if pending.pop(token, None) != preset:
            raise ValueError("Result does not match an outstanding request")
        lines = read(path, 65536).splitlines()
        if len(lines) != 19 or lines[0] != HEADER:
            raise ValueError("Missing or incomplete linked report")
        for index, line in enumerate(lines[1:]):
            fields = line.split(",")
            if (len(fields) != 12 or not re.fullmatch("[a-f0-9]{40}", fields[3])
                    or fields[4] not in ("0", "1")):
                raise ValueError("Invalid or unversioned physics build")
            if revision is None:
                revision = fields[3:5]
            name, count, items = workload(preset, index)
            correct = [token, str(1 + index // len(WORKLOADS)), platform, *revision,
                       name, str(count), str(items), str(count), str(count)]
            if (fields[:10] != correct or fields[-1] != "PASS"
                    or not re.fullmatch("[1-9][0-9]{0,14}", fields[10])):
                raise ValueError(f"Failed or inconsistent check for {preset} {name}")
            data.setdefault((preset, name), []).append(int(fields[10]) / count)
        counters[preset] += 1
    if pending or any(not n or (expected is not None and n != expected) for n in counters.values()):
        raise ValueError("Missing results or unexpected number of requests per preset")
    return revision, data


def report(folder, out, platform="vita", expected=None):
    build, data = samples(folder, platform, expected)
    writer = csv.writer(out, lineterminator="\n")
    writer.writerow(("platform", "box3d_revision", "disable_simd", "preset", "workload",
                     "iterations_per_pass", "items_per_iteration", "passes",
                     "min_us", "median_us", "max_us"))
    for preset in PRESETS:
        for i in range(len(WORKLOADS)):
            name, count, items = workload(preset, i)
            values = data[preset, name]
            writer.writerow((platform, *build, preset, name, count, items, len(values),
                             *(f"{f(values):.3f}" for f in (min, median, max))))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--platform", choices=["vita", "host"], default="vita")
    parser.add_argument("--runs-per-preset", type=int)
    args = parser.parse_args()
    try:
        report(args.folder, sys.stdout, args.platform, args.runs_per_preset)
    except (OSError, ValueError) as error:
        parser.error(str(error))
