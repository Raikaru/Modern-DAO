"""Sample guest CPU steal time alongside an unscored Denerim update trace."""
from bisect import bisect_left
from contextlib import contextmanager
import os
from threading import Event, Thread
import time

from report import save_csv


def steal_ticks(lines, allowed):
    """Return the cumulative lost ticks for the allowed virtual CPUs only."""
    found = {}
    for line in lines:
        if not line.startswith("cpu"):
            break
        label, *values = line.split()
        if label in allowed:
            if len(values) < 8 or label in found:
                return None
            found[label] = int(values[7])
    return sum(found.values()) if found.keys() == allowed else None


@contextmanager
def sample_vm():
    # Sampling /proc/stat on the game thread can itself create a hitch.
    # Keep only the sum and the number of CPUs. Reopen on every sample.
    samples = []
    stop = Event()

    def collect():
        try:
            allowed = {f"cpu{i}" for i in os.sched_getaffinity(0)}
            hz = os.sysconf("SC_CLK_TCK")
            while allowed and hz > 0:
                with open("/proc/stat", encoding="ascii") as source:
                    ticks = steal_ticks(source, allowed)
                if ticks is None:
                    return
                samples.append((time.monotonic_ns(), ticks / (len(allowed) * hz)))
                if stop.wait(.1):
                    return
        except (OSError, ValueError):
            return

    worker = Thread(target=collect)
    worker.start()
    try:
        yield samples
    finally:
        stop.set()
        worker.join()


def vm_windows(samples, window, updates):
    start, end = window["start"], window["end"]
    midpoints = [u["start_ms"] + u["wall_ms"] / 2 for u in updates]
    rows = []
    for (a, before), (b, after) in zip(samples, samples[1:]):
        if not start <= a < b <= end or after < before:
            continue
        lo, hi = (a - start) / 1e6, (b - start) / 1e6
        group = updates[bisect_left(midpoints, lo):bisect_left(midpoints, hi)]
        rows.append(dict(start_ms=lo, duration_ms=hi - lo, steal_pct=(after - before) * 1e11 / (b - a),
                         updates=len(group), max_update_ms=max((u["wall_ms"] for u in group), default=""),
                         max_cpu_ms=max((u["cpu_ms"] for u in group), default="")))
    return rows


def write_vm_trace(samples, window, updates, output):
    rows = vm_windows(samples, window, updates)
    if rows:
        save_csv(rows, output / "host.csv")
    else:
        print("No usable Linux CPU steal samples. Skipping host.csv.")
