"""Run with unittest from this directory. No game files or GPU required."""
from collections import Counter
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from denerim import (SCENES, activity, cpu_layout, motion_stats, party_visible, schedule,
                     scheduler_stats, training_plan)
from report import Frame
from city_report import paired_changes, verify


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
