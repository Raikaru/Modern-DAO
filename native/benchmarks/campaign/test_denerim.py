"""Run with unittest from this directory. No game files or GPU required."""
from collections import Counter
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from denerim import (SCENES, activity, check_trial_build, cpu_layout, lookup_settings,
                     motion_stats, party_visible, schedule, scheduler_stats, training_plan)
from report import Frame
from city_report import paired_changes, verify
from update_trace import STAGES, present_intervals, presentation_tail, read_updates, summarize
from vm_trace import steal_ticks, vm_windows


def timing(start, wall, cpu, steps=0, swaps=0, stage="physics", ready=-1, command=0, queued=0):
    parts = [start, start + wall, steps, swaps, ready, command, queued]
    for name in STAGES:
        parts.extend((wall, cpu) if name == stage else (0, 0))
    return "scene timing " + " ".join(map(str, parts))


class VmTimeChecks(unittest.TestCase):
    def test_select_allowed_cpu_counters(self):
        lines = ["cpu 1 2 3 4 5 6 7 100 1 2", "cpu0 1 2 3 4 5 6 7 9 8 9",
                 "cpu1 1 2 3 4 5 6 7 400", "cpu2 1 2 3 4 5 6 7 14", "intr 999"]
        allowed = {"cpu0", "cpu2"}
        self.assertEqual(steal_ticks(lines, allowed), 23)
        self.assertIsNone(steal_ticks(lines[:3], allowed))
        self.assertIsNone(steal_ticks(["cpu0 1 2 3"], {"cpu0"}))

    def test_midpoints_and_counter_resets(self):
        samples = [(ms * 1000000, lost) for ms, lost in
                   ((0, 6.0), (100, 6.0), (200, 6.005), (300, 6.005), (400, .2), (500, .3))]
        window = dict(start=50000000, end=425000000)
        updates = [dict(start_ms=135, wall_ms=30, cpu_ms=11), dict(start_ms=182, wall_ms=12, cpu_ms=12)]
        rows = vm_windows(samples, window, updates)
        self.assertEqual(len(rows), 2)
        self.assertAlmostEqual(rows[0]["steal_pct"], 5)
        self.assertEqual(rows[0]["max_update_ms"], "")
        self.assertEqual(rows[1]["updates"], 2)
        self.assertEqual((rows[1]["max_update_ms"], rows[1]["max_cpu_ms"]), (30, 12))
        self.assertFalse(vm_windows([], window, updates))


class UpdateTimingChecks(unittest.TestCase):
    def test_rank_presentations_on_gpu_clock_and_break_missing_frame_streaks(self):
        updates = [dict(command=i, runnable_wait_ms="" if i == 100 else 2,
                        off_cpu_ms=3 if i == 101 else 0) for i in range(1, 102)]
        intervals = [dict(command=i, frame=i + (i >= 101), physics_steps=int(i == 100),
                          gpu_gap_ms=8 if i >= 99 else 3, host_gap_ms=4, model_swaps=0,
                          render_thread_cpu_ms="", queued_to_render_ms=1, submit_gap_ms=3)
                     for i in range(1, 102)]
        row = presentation_tail(updates, intervals)
        self.assertEqual((row["tail"], row["tail_steps"], row["double_median"]), (2, 1, 3))
        self.assertEqual((row["double_steps"], row["longest_streak"]), (1, 2))
        self.assertEqual((row["tail_runnable_samples"], row["tail_runnable_gt_1ms"]), (1, 1))
        self.assertEqual((row["tail_off_cpu_gt_1ms"], row["same_render_cpu_ms"]), (1, ""))
        for broken in (updates[:-1], updates + [updates[0]]):
            with self.assertRaises(ValueError):
                presentation_tail(broken, intervals)

    def test_only_whole_updates_and_exclusive_stages(self):
        text = "\n".join([timing(0, 20, 10), timing(30, 50, 20, 2, 3, ready=10), timing(100, 40, 30)])
        rows = read_updates(text, dict(start=10, end=110))
        self.assertEqual(len(rows), 1)
        self.assertEqual((rows[0]["physics_steps"], rows[0]["model_swaps"]), (2, 3))
        self.assertAlmostEqual(rows[0]["physics_ms"], 50 / 1e6)
        self.assertAlmostEqual(rows[0]["off_cpu_ms"], 30 / 1e6)
        self.assertAlmostEqual(rows[0]["runnable_wait_ms"], 10 / 1e6)
        self.assertEqual(rows[0]["detail_ms"], 0)

    def test_rank_whole_updates_by_elapsed_time(self):
        lines = [timing(i * 1000, 20, 20, stage="detail") for i in range(99)]
        lines += [timing(99000, 200, 100, 1), timing(100000, 300, 10, 0, 1, "render_wait")]
        rows = read_updates("\n".join(lines), dict(start=0, end=100300))
        slow, summary = summarize(rows)
        self.assertEqual([r["model_swaps"] for r in slow], [1, 0])
        self.assertEqual(slow[0]["runnable_wait_ms"], "")
        by_name = {item["stage"]: item for item in summary}
        self.assertAlmostEqual(by_name["total"]["slow_1pct_ms"], 250 / 1e6)
        self.assertAlmostEqual(by_name["total"]["slow_1pct_cpu_ms"], 55 / 1e6)
        self.assertEqual(by_name["detail"]["slow_1pct_ms"], 0)
        self.assertAlmostEqual(by_name["physics"]["slow_1pct_ms"], 100 / 1e6)

    def test_reject_missing_partial_or_overlapping_traces(self):
        record = timing(0, 100, 50)
        for bad in ("", record[:-2], record.replace("timing 0 100", "timing 0 101"),
                    timing(0, 99, 10), timing(0, 100, 50, command=10, queued=101),
                    record + "\n" + timing(90, 40, 20)):
            with self.assertRaises(ValueError):
                read_updates(bad, dict(start=0, end=100))

    def test_match_present_across_threads_and_independent_clocks(self):
        window = dict(start=100, end=500)
        updates = read_updates("\n".join(timing(t, 100, 80, command=i, queued=t + 65)
                                          for i, t in zip((7, 15, 29, 45), range(100, 500, 100))), window)
        # The first presentation arrives while the next update is running.
        # The worker changes before the last interval. Do not mix CPU clocks.
        packets = ["scene present 7 3 175 230 35 54", "scene present 15 3 289 335 110 145",
                   "scene present 29 3 380 410 182 203", "scene present 45 8 479 499 7 17"]
        frames = [Frame(i, t, 90000000 + i * 157, 800, 600, 0)
                  for i, t in enumerate((212, 323, 390, 489), 1)]
        rows = present_intervals("\n".join(reversed(packets)), window, updates, frames)
        self.assertEqual([(r["frame"], r["command"]) for r in rows], [(2, 15), (3, 29), (4, 45)])
        for key, ns in (("submit_gap_ms", 100), ("queued_to_render_ms", 24), ("render_gap_ms", 114),
                        ("render_thread_cpu_ms", 75), ("present_ms", 46), ("present_cpu_ms", 35),
                        ("host_gap_ms", 111), ("gpu_gap_ms", 157)):
            self.assertAlmostEqual(rows[0][key], ns / 1e6)
        self.assertEqual(rows[-1]["render_thread_cpu_ms"], "")
        skipped = present_intervals("\n".join(packets), window, updates[:1] + updates[2:], frames)
        self.assertEqual([r["frame"] for r in skipped], [4])

    def test_no_guessing_on_missing_or_ambiguous_presents(self):
        window = dict(start=0, end=200)
        updates = read_updates(timing(0, 100, 40, command=1, queued=50) + "\n" +
                               timing(100, 100, 50, command=2, queued=150), window)
        good = "scene present 1 8 55 80 10 25\nscene present 2 8 155 180 50 74"
        frames = [Frame(i, i * 100 - 35, i * 75, 800, 600, 0) for i in (1, 2)]
        for bad in ("", good + "\n" + good, good.replace("55 80", "55 167"),
                    good.replace("55 80", "51 60"), good.replace("55 80", "45 80"),
                    good.replace("50 74", "5 26")):
            with self.assertRaises(ValueError):
                present_intervals(bad, window, updates, frames)


def log(case="gates", alive=34, nearby=14, stationary=False):
    area = case.removesuffix("_stress")
    market = area == "market"
    lines = [f"scene transition {area} 1", f"scene entered {area} 500000000"]
    if case.endswith("_stress"):
        lines.append("scene protection 2")
    for i in range(8):
        ns = 1_000_000_000 + i * 250_000_000
        x = 0 if stationary or not market else i
        lines.append(f"scene sample {ns} {int(not market)} 0 {alive} 20 16 30 {nearby} 3 {500 - i} 10 {x} 4")
    return "\n".join(lines)


class LookupChecks(unittest.TestCase):
    def test_switch_groups(self):
        enabled = dict(object_lookup="1", archive_sweep="1", material_plan="1")
        for mode, expected in (("both", dict(enabled, object_lookup="0", archive_sweep="0")),
                               ("objects", dict(enabled, object_lookup="0")),
                               ("archives", dict(enabled, archive_sweep="0")),
                               ("materials", dict(enabled, material_plan="0"))):
            self.assertEqual(lookup_settings(mode, "baseline"), expected)
            self.assertEqual(lookup_settings(mode, "direct"), enabled)
        with self.assertRaises(ValueError):
            lookup_settings("other", "baseline")

    def test_one_binary_and_verified_settings_required(self):
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            log = folder / "game.log"
            meta = folder / "trial.json"
            hashes = ["a" * 64, "b" * 64]
            revisions = {}
            for backend, value in (("baseline", "0"), ("direct", "1")):
                test = dict(backend=backend)
                settings = lookup_settings("both", backend)
                trial = dict(binary_sha256=hashes, lookup_test="both", **settings)
                meta.write_text(json.dumps(trial))
                marker = f"bench: object_lookup={value} archive_sweep={value} material_plan=1\n"
                for bad in ("", marker * 2, marker.replace("material_plan=1", "material_plan=0")):
                    log.write_text(bad)
                    with self.assertRaises(ValueError):
                        check_trial_build(folder, test, revisions, "both")
                log.write_text("bench: submission_order=1 view_planes=1\n" + marker)
                self.assertEqual(check_trial_build(folder, test, revisions, "both"), settings)
                for wrong in (None, "objects"):
                    with self.assertRaises(ValueError):
                        check_trial_build(folder, test, revisions, wrong)
                for bad in (dict(trial, material_plan="0"), dict(trial, binary_sha256=["c" * 64, hashes[1]]),
                            dict(trial, binary_sha256=[hashes[0], "d" * 64])):
                    meta.write_text(json.dumps(bad))
                    with self.assertRaises(ValueError):
                        check_trial_build(folder, test, revisions, "both")
            revisions = {}
            meta.write_text(json.dumps(dict(binary_sha256=hashes)))
            check_trial_build(folder, dict(backend="baseline"), revisions)
            with self.assertRaises(ValueError):
                check_trial_build(folder, dict(backend="direct"), revisions)


class CampaignChecks(unittest.TestCase):
    window = dict(start=1_000_000_000, end=3_000_000_000)

    def test_cpu_allocation_with_partial_smt_and_parent_quota(self):
        with TemporaryDirectory() as tmp:
            sysfs = Path(tmp)
            for i in range(8):
                topo = sysfs / f"devices/system/cpu/cpu{i}/topology"
                topo.mkdir(parents=True)
                (topo / "thread_siblings_list").write_text(f"{i % 4},{i % 4 + 4}\n")
            group = sysfs / "fs/cgroup/team/job"
            group.mkdir(parents=True)
            (group / "cpu.max").write_text("max 100000")
            (group.parent / "cpu.max").write_text("150000 100000")
            proc = sysfs / "cgroup"
            proc.write_text("0::/team/job")
            self.assertEqual(cpu_layout({0, 1, 4, 7}, sysfs, proc),
                             dict(logical_cpus=4, reported_cores=3, quota_cpus=1.5))
            (group.parent / "cpu.max").write_text("max 100000")
            self.assertEqual(cpu_layout(set(range(8)), sysfs, proc),
                             dict(logical_cpus=8, reported_cores=4, quota_cpus="max"))

    def test_missing_topology_stays_unknown(self):
        with TemporaryDirectory() as tmp:
            sysfs = Path(tmp)
            group = sysfs / "cgroup"
            group.write_text("0::/../unknown")
            self.assertEqual(cpu_layout({3, 6}, sysfs, group),
                             dict(logical_cpus=2, reported_cores=None, quota_cpus=None))

    def test_runnable_wait_is_selected_by_cpu(self):
        a = (10, 300, {"5": (0, 0), "6": (1, 5), "7": (0, 0)})
        b = (1000010, 550, {"5": (50000, 580000), "6": (640001, 70005), "8": (800000, 9000)})
        self.assertEqual(scheduler_stats(a, b), dict(cpu_pressure_pct=25, busiest_cpu_pct=64,
                                                   busiest_runnable_wait_pct=7))
        missing = scheduler_stats((0, None, {}), b)
        self.assertTrue(all(x == "" for x in missing.values()))

    def test_training_is_separate(self):
        plan = training_plan()
        self.assertEqual([t["area"] for t in plan], ["market", "palace_stress", "gates_stress"])
        self.assertEqual({t["backend"] for t in plan}, {"direct"})
        self.assertTrue({t["tag"] for t in plan}.isdisjoint(t["tag"] for t in schedule()))

    def test_balanced_pairs(self):
        plan = list(schedule())
        self.assertEqual(len(set(t["tag"] for t in plan)), 4 * 2 * len(SCENES))
        for area in SCENES:
            a = [t for t in plan if t["area"] == area and t["tag"].endswith("a")]
            self.assertEqual(Counter(t["backend"] for t in a), dict(direct=2, baseline=2))
        for a, b in zip(plan[::2], plan[1::2]):
            self.assertEqual(a["tag"][:-1], b["tag"][:-1])
            self.assertEqual(a["area"], b["area"])
            self.assertNotEqual(a["backend"], b["backend"])

    def test_stress_stays_separate(self):
        for area in ("gates", "palace"):
            stress = area + "_stress"
            self.assertEqual(activity(log(stress), stress, self.window)["protected_actors"], 2)
            self.assertEqual(activity(log(area), area, self.window)["protected_actors"], 0)
            for a, b in ((area, stress), (stress, area)):
                with self.assertRaises(ValueError):
                    activity(log(a), b, self.window)

    def test_reject_incomplete_fights(self):
        for bad in (log("palace"), log(nearby=3), log() + "\nscene mode 1300000000 4",
                    log().replace(" 1 0 34", " 1 1 34"),
                    log().replace(" 16 30 14 ", " 0 30 0 "),
                    "\n".join(log().splitlines()[:4])):
            with self.assertRaises(ValueError):
                activity(bad, "gates", self.window)

    def test_market_needs_a_crowd_and_motion(self):
        self.assertEqual(activity(log("market", 92), "market", self.window)["median_alive"], 92)
        for bad in (log("market", 49), log("market", 92, stationary=True)):
            with self.assertRaises(ValueError):
                activity(bad, "market", self.window)

    def test_slowest_one_percent_and_streaks(self):
        intervals = [5] * 60 + [17, 35, 7] + [5] * 137
        elapsed = 0
        frames = [Frame(1, 0, 0, 1920, 1080, 0)]
        for ms in intervals:
            elapsed += ms * 1_000_000
            frames.append(Frame(len(frames) + 1, elapsed, elapsed, 1920, 1080, 0))
        values = motion_stats(frames, dict(start=0, end=elapsed))
        self.assertEqual(values["gaps_over_double_median"], 2)
        self.assertEqual(values["longest_double_median_streak"], 2)
        self.assertAlmostEqual(values["low1_fps"], 1000 / 26)
        self.assertAlmostEqual(values["host_low1_fps"], 1000 / 26)
        self.assertFalse(any(k.endswith("hz_budget") for k in values))

    def test_relative_streaks_use_the_exact_median(self):
        for intervals in ([4, 5, 5, 10, 11], [4, 4, 5, 6, 11, 12]):
            frames = [Frame(1, 0, 0, 1920, 1080, 0)]
            for ns in intervals:
                stamp = frames[-1].gpu_ns + ns
                frames.append(Frame(len(frames) + 1, stamp, stamp, 1920, 1080, 0))
            stats = motion_stats(frames, dict(start=0, end=stamp))
            self.assertEqual(stats["gaps_over_double_median"], 1)
            self.assertEqual(stats["longest_double_median_streak"], 1)

    def test_pair_order_does_not_flip_the_sign_of_changes(self):
        rows = [dict(pair=pair, backend=build, area="market", fps=fps)
                for pair, build, fps in (("x", "baseline", 80), ("x", "direct", 100),
                                          ("y", "direct", 75), ("y", "baseline", 100))]
        self.assertEqual(paired_changes(rows, "market", "fps"), [25, -25])

    def test_report_rejects_partial_or_mislabeled_pairs(self):
        frames = [Frame(i+1, i*5000000, i*5000000, 1920, 1080, 0) for i in range(241)]
        totals = motion_stats(frames, dict(start=0, end=frames[-1].host_ns))
        rows = [dict(t, **totals, pair=t["tag"][:-1], order=t["tag"][-1],
                     protected_actors=2 if t["area"].endswith("_stress") else 0)
                for t in schedule()]
        verify(rows)
        lookups = [dict(r, lookup_test="objects", **lookup_settings("objects", r["backend"])) for r in rows]
        verify(lookups, lookup_test="objects")
        for mode, invalid in ((None, lookups), ("both", lookups), ("objects", rows),
                              ("objects", [dict(lookups[0], archive_sweep="0"), *lookups[1:]])):
            with self.assertRaises(ValueError):
                verify(invalid, lookup_test=mode)
        verify([dict(r, logical_cpus=8, reported_cores=4, quota_cpus="max") for r in rows])
        for bad in (rows[1:], rows[1:] + [rows[1]], [dict(rows[0], protected_actors=2)] + rows[1:],
                    [dict(rows[0], reported_cores=3)] + rows[1:],
                    [dict(rows[0], quota_cpus=1.5)] + rows[1:],
                    [dict(rows[0], intervals=1)] + rows[1:],
                    [dict(rows[0], low1_fps=0)] + rows[1:],
                    [dict(rows[0], longest_double_median_streak=1)] + rows[1:],
                    [dict(rows[0], gaps_over_double_median=1, longest_double_median_streak=1)] + rows[1:]):
            with self.assertRaises(ValueError):
                verify(bad)

    def test_hud_at_low_health(self):
        self.assertTrue(party_visible(dict(red=0, spread=35, portrait=220)))
        self.assertFalse(party_visible(dict(red=200, spread=10, portrait=220)))
        self.assertFalse(party_visible(dict(red=200, spread=35, portrait=0)))


if __name__ == "__main__":
    unittest.main()
