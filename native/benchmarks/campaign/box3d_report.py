"""Summarize matched static ray queries without retaining ray coordinates."""
import math
import re
from collections import Counter

from report import require

COUNTS = ("compared", "truncated", "both_hit", "different_hit", "different_kind",
          "different_distance", "different_metadata", "errors")
QUERIES = ("all", "filtered")


def check_lifecycle(log):
    """Every decoded collection needs a matching set of live actors and a clean teardown."""
    live = Counter()
    opened = 0
    for line in log.splitlines():
        if line.startswith("box3d open "):
            match = re.fullmatch(r"box3d open actors=(\d+) live=(\d+) shapes=(\d+) meshes=\d+", line)
            require(match, "Invalid Box3D scene load")
            actors, attached, shapes = map(int, match.groups())
            require(actors == attached and actors > 0 and shapes > 0, "Incomplete Box3D mirror")
            live[shapes] += 1
            opened += 1
        elif line.startswith("box3d close "):
            match = re.fullmatch(r"box3d close shapes=(\d+) partial_unload=0", line)
            require(match, "Incomplete Box3D scene unload")
            shapes = int(match.group(1))
            require(live[shapes] > 0, "Unmatched Box3D scene unload")
            live[shapes] -= 1
    require(opened and not any(live.values()), "Incomplete Box3D scene lifecycle")


def summarize(log, area, window, *, paired=False):
    """Keep only complete slices inside the same gameplay window as the HUD checks."""
    queries = ("previous_all", "previous_filtered") + QUERIES if paired else QUERIES
    start, end = window["start"], window["end"]
    require("box3d unsupported" not in log and "partial_unload=1" not in log,
            "Incomplete static world coverage")
    check_lifecycle(log)
    slices = {}
    for line in log.splitlines():
        if not line.startswith("box3d rays "):
            continue
        _, _, query, *pairs = line.split()
        fields = dict(field.split("=", 1) for field in pairs)
        key = int(fields["start"]), int(fields["end"])
        require(key[0] <= key[1] and query in queries, "Invalid ray slice")
        if key[0] < start or key[1] > end:
            continue
        batch = slices.setdefault(key, {})
        require(query not in batch, "Duplicate ray counters")
        values = {k: int(fields[k]) for k in COUNTS}
        hit, n = values["both_hit"], values["compared"]
        require(min(values.values()) >= 0 and values["errors"] == 0 and values["truncated"] <= n and
                hit + values["different_hit"] <= n and
                all(values[k] <= hit for k in ("different_kind", "different_distance", "different_metadata")),
                "Inconsistent ray counts or failed queries")
        peak = float(fields["max_error"])
        require(math.isfinite(peak) and peak >= 0 and (hit or peak == 0), "Invalid ray error")
        batch[query] = (values, peak)
    require(slices, "No Box3D samples in the gameplay window")
    counts = {k: Counter() for k in queries}
    worst = dict.fromkeys(queries, 0.)
    last = start
    for (a, b), batch in sorted(slices.items()):
        require(a >= last and set(batch) == set(queries), "Missing or overlapping ray slices")
        last = b
        for k in ("compared", "truncated"):
            require(len({values[k] for values, _ in batch.values()}) == 1, "Ray inputs differ")
        for key, (values, peak) in batch.items():
            counts[key].update(values)
            worst[key] = max(worst[key], peak)
    require(counts["all"]["compared"] > 0, "No comparisons")
    rows = []
    for key in queries:
        row = dict(area=area, query=key.removeprefix("previous_"), slices=len(slices),
                   **counts[key], max_error=worst[key])
        if paired:
            row = dict(version="before" if key.startswith("previous_") else "after", **row)
        rows.append(row)
    return rows
