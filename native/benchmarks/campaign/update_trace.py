"""Link game-thread stages to render commands and unscored Vulkan intervals."""
from bisect import bisect_left
from math import ceil
from statistics import fmean, median

from report import require, save_csv

STAGES = ("other", "game", "detail", "visibility", "animation", "transforms",
          "physics", "render_wait", "streaming", "render")


def read_updates(log, window):
    start, end = window["start"], window["end"]
    rows = []
    first = last = None
    for line in log.splitlines():
        if not line.startswith("scene timing "):
            continue
        values = list(map(int, line.split()[2:]))
        require(len(values) == 7 + 2 * len(STAGES), "Invalid update trace")
        begin, finish, steps, swaps, ready, command, queued, *pairs = values
        require(min(begin, finish, steps, swaps, command, queued, *pairs) >= 0 and ready >= -1,
                "Invalid time or counter")
        require((not command and not queued) or begin <= queued <= finish, "Present outside update")
        require(finish > begin and (last is None or begin >= last), "Overlapping updates")
        require(sum(pairs[::2]) == finish - begin, "Incomplete stage accounting")
        if first is None:
            first = begin
        last = finish
        if begin < start or finish > end:
            continue
        cpu = sum(pairs[1::2])
        row = dict(start_ms=(begin - start) / 1e6, wall_ms=(finish - begin) / 1e6,
                   cpu_ms=cpu / 1e6, off_cpu_ms=max(0, finish - begin - cpu) / 1e6,
                   runnable_wait_ms=ready / 1e6 if ready >= 0 else "",
                   physics_steps=steps, model_swaps=swaps, command=command,
                   queued_ms=(queued - start) / 1e6 if command else "")
        for i, stage in enumerate(STAGES):
            row[stage + "_ms"] = pairs[2 * i] / 1e6
            row[stage + "_cpu_ms"] = pairs[2 * i + 1] / 1e6
        rows.append(row)
    require(rows and first <= start and last >= end,
            "Missing or short trace. Build with DAO_CAMPAIGN_TRACE=ON.")
    return rows


def present_intervals(log, window, updates, frames):
    """Match the exact packet across both threads, then bracket the Vulkan host timestamp.

    GPU time has a different origin. Only take differences within the same clock.
    Never assign a frame to the nearest update or bridge a missing observation.
    """
    packets = {}
    for line in log.splitlines():
        if not line.startswith("scene present "):
            continue
        command, thread, begin, end, cpu, done = map(int, line.split()[2:])
        require(command > 0 and command not in packets and 0 < begin <= end and 0 <= cpu <= done,
                "Duplicate or invalid render command")
        packets[command] = thread, begin, end, cpu, done
    start = window["start"]
    hosts = [f.host_ns for f in frames]
    rows = []
    previous = None
    for update in updates:
        cmd = update["command"]
        if not cmd:
            previous = None
            continue
        require(cmd in packets, "Missing render command")
        thread, begin, end, cpu, done = packets[cmd]
        at = bisect_left(hosts, begin)
        require(at < len(frames) and hosts[at] <= end and (at + 1 == len(frames) or hosts[at + 1] > end),
                "Render command must contain exactly one presentation")
        frame = frames[at]
        if frame.host_ns > window["end"]:
            break
        require(not frame.capture, "Readback during a traced interval")
        wait_ms = (begin - start) / 1e6 - update["queued_ms"]
        require(wait_ms >= 0, "Render command ran before it was submitted")
        if previous is not None:
            prev, prev_frame, prev_thread, prev_begin, prev_cpu = previous
            require(cmd > prev["command"] and frame.frame > prev_frame.frame, "Out of order presentation")
            if frame.frame == prev_frame.frame + 1:
                worker_cpu = ""
                if thread == prev_thread:
                    require(cpu >= prev_cpu, "Render CPU clock went backwards")
                    worker_cpu = (cpu - prev_cpu) / 1e6
                rows.append(dict(frame=frame.frame, command=cmd, start_ms=update["start_ms"],
                                 update_ms=update["wall_ms"], update_cpu_ms=update["cpu_ms"],
                                 physics_steps=update["physics_steps"], model_swaps=update["model_swaps"],
                                 submit_gap_ms=update["queued_ms"] - prev["queued_ms"],
                                 queued_to_render_ms=wait_ms, render_gap_ms=(begin - prev_begin) / 1e6,
                                 render_thread_cpu_ms=worker_cpu, present_ms=(end - begin) / 1e6,
                                 present_cpu_ms=(done - cpu) / 1e6,
                                 host_gap_ms=(frame.host_ns - prev_frame.host_ns) / 1e6,
                                 gpu_gap_ms=(frame.gpu_ns - prev_frame.gpu_ns) / 1e6))
        previous = update, frame, thread, begin, cpu
    require(rows, "No consecutive traced presentations")
    return rows


def summarize(rows):
    # Rank whole updates once. All stage averages refer to the same slow updates.
    tail = sorted(rows, key=lambda r: -r["wall_ms"])[:ceil(len(rows) / 100)]
    summary = []
    for stage in ("total", *STAGES):
        wall, cpu = ("wall_ms", "cpu_ms") if stage == "total" else (stage + "_ms", stage + "_cpu_ms")
        summary.append(dict(stage=stage, mean_ms=fmean(r[wall] for r in rows),
                            mean_cpu_ms=fmean(r[cpu] for r in rows),
                            slow_1pct_ms=fmean(r[wall] for r in tail),
                            slow_1pct_cpu_ms=fmean(r[cpu] for r in tail)))
    return tail, summary


def presentation_tail(updates, intervals):
    """Link the slowest GPU completions back to the update issuing each present."""
    by_command = {u["command"]: u for u in updates if u["command"]}
    require(len(by_command) == sum(bool(u["command"]) for u in updates), "Repeated game command")
    require(intervals and all(i["command"] in by_command for i in intervals), "Unmatched presentation")
    # Keep later observations on a tie at the 1% cutoff. A missing packet
    # ends a run of consecutive long intervals, even when both neighbors lag.
    tail = sorted(intervals, key=lambda i: i["gpu_gap_ms"])[-ceil(len(intervals) / 100):]
    threshold = 2 * median(i["gpu_gap_ms"] for i in intervals)
    previous, streak, longest, count, stepped = 0, 0, 0, 0, 0
    for row in intervals:
        require(row["frame"] > previous, "Unordered trace intervals")
        if row["frame"] != previous + 1:
            streak = 0
        previous = row["frame"]
        if row["gpu_gap_ms"] <= threshold:
            streak = 0
            continue
        count += 1
        stepped += row["physics_steps"] > 0
        streak += 1
        longest = max(streak, longest)
    source = [by_command[i["command"]] for i in tail]
    waited = [u["runnable_wait_ms"] for u in source if u["runnable_wait_ms"] != ""]
    worst = max(intervals, key=lambda i: i["gpu_gap_ms"])
    return dict(matched=len(intervals), tail=len(tail), tail_steps=sum(i["physics_steps"] > 0 for i in tail),
                double_median=count, double_steps=stepped, longest_streak=longest,
                tail_runnable_samples=len(waited), tail_runnable_gt_1ms=sum(t > 1 for t in waited),
                tail_off_cpu_gt_1ms=sum(u["off_cpu_ms"] > 1 for u in source),
                worst_gpu_ms=worst["gpu_gap_ms"], same_host_ms=worst["host_gap_ms"],
                same_render_cpu_ms=worst["render_thread_cpu_ms"], same_queued_ms=worst["queued_to_render_ms"],
                same_submit_ms=worst["submit_gap_ms"], same_physics_steps=worst["physics_steps"],
                same_model_swaps=worst["model_swaps"])


def write_trace(log, window, output, frames):
    rows = read_updates(log, window)
    tail, summary = summarize(rows)
    save_csv(rows, output / "updates.csv")
    save_csv(summary, output / "stages.csv")
    steps = sum(r["physics_steps"] > 0 for r in tail)
    swaps = sum(r["model_swaps"] > 0 for r in tail)
    print(f"Unscored trace of {len(rows)} updates. The slowest {len(tail)} averaged "
          f"{summary[0]['slow_1pct_ms']:.2f} ms elapsed and {summary[0]['slow_1pct_cpu_ms']:.2f} ms on CPU.")
    print(f"{steps} of those updates had physics steps and {swaps} had model swaps.")
    if all(r["runnable_wait_ms"] != "" for r in tail):
        print(f"Mean runnable wait in the slowest 1% was {fmean(r['runnable_wait_ms'] for r in tail):.3f} ms.")
    for stage in sorted(summary[1:], key=lambda r: r["mean_ms"] - r["slow_1pct_ms"])[:3]:
        print(f"{stage['stage']} averaged {stage['mean_ms']:.2f} ms overall and "
              f"{stage['slow_1pct_ms']:.2f} ms in the slowest 1%.")
    intervals = present_intervals(log, window, rows, frames)
    save_csv(intervals, output / "presents.csv")
    pacing = presentation_tail(rows, intervals)
    save_csv([pacing], output / "present-tail.csv")
    print(f"Matched {len(intervals)} presentation intervals. {pacing['double_median']} exceeded twice "
          f"the median GPU gap. {pacing['double_steps']} of those coincided with a physics step.")
    return rows
