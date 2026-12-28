"""Reject unfair pairings or captures that contaminate the timed interval."""
import csv
from dataclasses import replace
import json
from pathlib import Path
from statistics import fmean
import tempfile
from types import SimpleNamespace
import unittest

from counts import draw_samples, draw_summary
from report import (EXTRA_CYCLES, Frame, WORKLOADS, check_movement, check_revision, check_transitions, compare,
                    device_profile, frame_stats, grouped_changes, pacing, read_frames, save_csv, schedule,
                    trial_rows)
from run import check_profiles, plan


class Training(unittest.TestCase):
    def test_unscored_plan(self):
        modes = ("uhd", "inventory_check", "movement", "sustained", "pair", "counts", "smoke")
        args = SimpleNamespace(collect_profile=True, baseline=None, **dict.fromkeys(modes, False))
        self.assertEqual([(t["tag"], t["backend"], t["area"]) for t in plan(args)],
                         [("t1", "direct", "forest"), ("t2", "direct", "indoor")])
        for name in modes:
            with self.subTest(mode=name), self.assertRaisesRegex(ValueError, "unscored"):
                plan(SimpleNamespace(**{**vars(args), name: True}))
        args.collect_profile = False
        self.assertEqual(plan(args), list(schedule()))
        args.baseline = Path("old")
        self.assertEqual(plan(args), list(schedule(baseline=True)))
        args.pair = "v3p1"
        self.assertEqual([t["tag"] for t in plan(args)], ["v3p1a", "v3p1b"])

    def test_profile_files_and_import(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            with self.assertRaisesRegex(ValueError, "missing profile"):
                check_profiles(folder)
            (folder / "profiles").mkdir()
            raw = folder / "profiles/hot-1.profraw"
            raw.touch()
            with self.assertRaisesRegex(ValueError, "missing profile"):
                check_profiles(folder)
            raw.write_bytes(b"nonempty")
            check_profiles(folder)
            trial = next(schedule(baseline=True))
            (folder / "verified").touch()
            (folder / "trial.json").write_text(json.dumps(dict(trial, training=True)), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "diagnostic"):
                list(trial_rows(folder, trial))


class Frames(unittest.TestCase):
    def setUp(self):
        # 198 one-millisecond frames plus one 3 ms and one 7 ms interval.
        self.rows = [Frame(i + 1, i * 1_000_000, 234_000_000_000 + t * 1_000_000,
                           1280, 800, 0) for i, t in enumerate([*range(199), 201, 208])]
        self.window = dict(start=0, end=200_000_000)

    def test_units_and_clocks(self):
        r = frame_stats(self.rows, self.window)
        self.assertEqual(r["intervals"], 200)
        self.assertAlmostEqual(r["fps"], 200 / .208)
        self.assertAlmostEqual(r["host_fps"], 1000)
        self.assertEqual(r["p99_ms"], 1)
        self.assertEqual(r["worst_ms"], 7)
        self.assertEqual([r[f"over_{hz}hz_budget"] for hz in (300, 240, 144, 120, 60, 30)],
                         [1, 1, 1, 0, 0, 0])
        self.assertEqual(r["low1_fps"], 1000 / fmean([7, 3]))
        self.assertAlmostEqual(r["low01_fps"], 1000 / 7)

    def test_complete_seconds(self):
        rates = [300, 299, 310]
        times = [0]
        for i, rate in enumerate(rates):
            times.extend(i * 10**9 + n * 10**9 // rate for n in range(1, rate + 1))
        times.append(3_100_000_000)  # final partial second must not lower the minimum
        rows = [Frame(i, t, t + 12345, 1280, 800, 0) for i, t in enumerate(times, 1)]
        r = frame_stats(rows, dict(start=0, end=times[-1]))
        self.assertEqual((r["whole_seconds"], r["seconds_at_300"], r["min_1s_fps"]), (3, 2, 299))
        self.assertEqual(frame_stats(self.rows, self.window)["min_1s_fps"], "")

    def test_reject_incomplete_capture(self):
        with self.assertRaisesRegex(ValueError, "Incomplete"):
            frame_stats(self.rows[:-20], self.window)
        with self.assertRaisesRegex(ValueError, "Lost"):
            frame_stats(self.rows[:10] + self.rows[11:], self.window)

    def test_reject_readback(self):
        self.rows[42] = replace(self.rows[42], capture=1)
        with self.assertRaisesRegex(ValueError, "Readback"):
            frame_stats(self.rows, self.window)

    def test_inventory_recheck(self):
        events = []
        for n in range(2 * EXTRA_CYCLES):
            i = 10 + n * 4
            self.rows[i - 1] = replace(self.rows[i - 1], capture=1)
            events.append(dict(frame=i, view="game" if n % 2 else "inventory"))
        meta = {"snapshots": {"turn_end": {"frame": 7}}, "inventory_checks": events}
        check_transitions(meta, self.rows)
        for bad in (events[1:], [events[0], *events[:-1]],
                    [dict(events[0], frame=9), *events[1:]], [dict(events[0], view="game"), *events[1:]]):
            with self.assertRaises(ValueError):
                check_transitions(dict(meta, inventory_checks=bad), self.rows)

    def test_run_inputs_and_captures(self):
        names = ("menu", "rest", "running", "running_end", "stopped")
        marks = {name: {"frame": index} for name, index in zip(names, (1, 10, 20, 170, 190))}
        for entry in marks.values():
            i = entry["frame"] - 1
            self.rows[i] = replace(self.rows[i], capture=1)
        event = dict(held=["w", "a"], start=15_000_000, end=180_000_000)
        meta = dict(snapshots=marks, movement=event)
        check_movement(meta, self.rows)
        for bad in (dict(event, held=["a"]), dict(event, start=21_000_000), dict(event, end=166_000_000)):
            with self.assertRaises(ValueError):
                check_movement(dict(meta, movement=bad), self.rows)
        del marks["stopped"]
        with self.assertRaises(ValueError):
            check_movement(meta, self.rows)

    def load(self, sequence):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "frames.csv"
            with path.open("w", encoding="ascii", newline="") as out:
                writer = csv.writer(out)
                writer.writerow(Frame.__annotations__)
                for frame in sequence:
                    writer.writerow([getattr(frame, k) for k in Frame.__annotations__])
            return read_frames(path, "1280x800")

    def test_sorted_retirement_and_invalid_log(self):
        self.assertEqual(self.load(reversed(self.rows)), self.rows)
        with self.assertRaisesRegex(ValueError, "duplicate"):
            self.load(self.rows + [self.rows[-1]])
        with self.assertRaisesRegex(ValueError, "resolution"):
            self.load([replace(self.rows[0], width=1920), *self.rows[1:]])
        with self.assertRaisesRegex(ValueError, "timestamps"):
            self.load([self.rows[0], replace(self.rows[1], gpu_ns=0)])


class Counters(unittest.TestCase):
    def test_sparse_engine_counters(self):
        def line(n):
            return (f"dao-vk frame={n} draws={n + 1} triangles=721 skin=27 instanced=0 "
                    "overlays=83 uploaded=512 passes=9 skipped=0")

        samples = draw_samples("\n".join([line(1), line(60), line(120), "dao-vk total=121 draws=999"]))
        span = [{"frame": str(n)} for n in range(6, 130)]
        data = draw_summary(samples, span)
        self.assertEqual(data["engine_samples"], 2)
        self.assertEqual(data["median_draws"], 91)
        self.assertEqual(data["median_skin"], 27)
        self.assertEqual(draw_summary({}, span)["median_draws"], "")
        with self.assertRaisesRegex(ValueError, "skipped"):
            draw_samples(line(60).replace("skipped=0", "skipped=1"))
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            draw_samples(line(60) + "\n" + line(60))


class Pairs(unittest.TestCase):
    def setUp(self):
        self.rows = []
        for trial in schedule():
            tag = trial["tag"]
            for mode in WORKLOADS:
                self.rows.append(dict(
                    pair=tag[:-1], order=tag[-1], workload=mode, backend=trial["backend"],
                    resolution=trial["resolution"], area=trial["area"],
                    intervals=1760 if trial["backend"] == "direct" else 1600,
                    gpu_seconds=16, host_fps=100, p50_ms=8, p99_ms=18, worst_ms=40,
                    fps=110 if trial["backend"] == "direct" else 100, low1_fps=65, low01_fps=50,
                ))

    def test_balance(self):
        self.assertEqual(len(self.rows), 96)
        for area in ("forest", "indoor"):
            for res in ("1280x800", "1920x1080"):
                first = [r for r in self.rows if r["area"] == area and r["resolution"] == res
                         and r["order"] == "a" and r["workload"] == "turn"]
                self.assertEqual(sum(r["backend"] == "direct" for r in first), 2)
                self.assertEqual({r["pair"][-1] for r in first}, set("1234"))

    def test_wrong_device_or_driver(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            log = root / "game.log"
            trial = next(schedule())
            sample = ("bench: device=Test GPU family=0 timestamp=1.0000 bits=64\n"
                      "bench: chain 1280x800 format=44 images=3 requested=3 mode=2\n")
            log.write_text(sample)
            profile = device_profile(root, trial)
            log.write_text(sample.replace("Test GPU", "Other GPU"))
            self.assertNotEqual(profile, device_profile(root, trial))
            for broken in (sample + "DXVK: v3.1.1", sample + sample,
                           sample.replace("1280x800", "800x600"), sample.replace("images=3", "images=2")):
                log.write_text(broken)
                with self.assertRaises(ValueError):
                    device_profile(root, trial)

    def test_direct_revision_pairing(self):
        for movement in (True, False):
            trials = list(schedule(movement=movement, baseline=True))
            self.assertEqual(len(trials), 16)
            self.assertEqual({t["resolution"] for t in trials}, {"1920x1080"})
            for area in ("forest", "indoor"):
                first = [t["backend"] for t in trials if t["area"] == area and t["tag"].endswith("a")]
                self.assertCountEqual(first, ["direct", "baseline"] * 2)
            views = ("running",) if movement else WORKLOADS
            rows = [dict(self.rows[0], pair=t["tag"][:-1], order=t["tag"][-1], backend=t["backend"],
                         workload=view, resolution=t["resolution"], area=t["area"])
                    for t in trials for view in views]
            summary = compare(rows, movement=movement, baseline=True)
            self.assertEqual(len(summary), 2 * len(views))
            self.assertTrue(all(row["pairs"] == 4 for row in summary.values()))
            with self.assertRaises(ValueError):
                compare(rows, movement=movement)

    def test_direct_revision_identity(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            meta = root / "trial.json"

            def write(exe, renderer):
                meta.write_text(json.dumps(dict(binary_sha256=[exe * 64, renderer * 64])))

            revisions = {}
            for invalid in (None, [], ["a" * 64, 42]):
                meta.write_text(json.dumps(dict(binary_sha256=invalid)))
                with self.assertRaisesRegex(ValueError, "identity"):
                    check_revision(root, "direct", revisions)
            write("a", "b")
            check_revision(root, "direct", revisions)
            with self.assertRaisesRegex(ValueError, "identical"):
                check_revision(root, "baseline", dict(revisions))
            write("a", "c")
            check_revision(root, "baseline", revisions)
            with self.assertRaisesRegex(ValueError, "changed"):
                check_revision(root, "direct", revisions)
            write("a", "")
            with self.assertRaisesRegex(ValueError, "identity"):
                check_revision(root, "baseline", revisions)

    def test_separate_uhd_order(self):
        trials = list(schedule(uhd=True))
        self.assertEqual(len(trials), 16)
        self.assertEqual({t["resolution"] for t in trials}, {"3840x2160"})
        self.assertFalse({t["tag"] for t in trials} & {t["tag"] for t in schedule()})
        for area in ("indoor", "forest"):
            order = [t["backend"] for t in trials if t["area"] == area and t["tag"].endswith("a")]
            self.assertEqual(order.count("direct"), 2)
            self.assertEqual(order.count("dxvk"), 2)
        with self.assertRaises(ValueError):
            compare(self.rows, uhd=True)

    def test_movement_only(self):
        trials = list(schedule(movement=True))
        self.assertEqual(len(trials), 16)
        self.assertEqual({t["resolution"] for t in trials}, {"1920x1080"})
        for area in ("forest", "indoor"):
            first = [t["backend"] for t in trials if t["area"] == area and t["tag"].endswith("a")]
            self.assertCountEqual(first, ["direct", "dxvk"] * 2)
        records = [dict(self.rows[0], pair=t["tag"][:-1], order=t["tag"][-1], backend=t["backend"],
                        workload="running", resolution=t["resolution"], area=t["area"]) for t in trials]
        summary = compare(records, movement=True)
        self.assertEqual(len(summary), 2)
        grouped = list(grouped_changes(summary))
        self.assertEqual([(r[0], r[-1]) for r in grouped], [("Running", 8)])
        with self.assertRaises(ValueError):
            compare(records)
        with self.assertRaises(ValueError):
            compare([dict(records[0], workload="turn"), *records[1:]], movement=True)
        with self.assertRaises(ValueError):
            list(schedule(movement=True, inventory_check=True))

    def test_sustained_movement(self):
        for baseline in (False, True):
            trials = list(schedule(sustained=True, baseline=baseline))
            self.assertEqual(len(trials), 8)
            for area in ("forest", "indoor"):
                first = [t["backend"] for t in trials if t["area"] == area and t["tag"].endswith("a")]
                self.assertCountEqual(first, ["direct", "baseline" if baseline else "dxvk"])
            rows = [dict(self.rows[0], pair=t["tag"][:-1], order=t["tag"][-1], backend=t["backend"],
                         workload="running", resolution=t["resolution"], area=t["area"],
                         gpu_seconds=60, intervals=6600) for t in trials]
            summary = compare(rows, sustained=True, baseline=baseline)
            self.assertTrue(all(stats["pairs"] == 2 for stats in summary.values()))
            with self.assertRaises(ValueError):
                compare(rows, movement=True, baseline=baseline)
            rows[0].update(gpu_seconds=16, intervals=1760)
            with self.assertRaisesRegex(ValueError, "duration"):
                compare(rows, sustained=True, baseline=baseline)
        with self.assertRaises(ValueError):
            list(schedule(movement=True, sustained=True))

    def test_inventory_pairs(self):
        trials = list(schedule(inventory_check=True))
        self.assertEqual(len(trials), 8)
        self.assertEqual({t["resolution"] for t in trials}, {"1920x1080"})
        for area in ("forest", "indoor"):
            first = [t["backend"] for t in trials if t["area"] == area and t["tag"].endswith("a")]
            self.assertCountEqual(first, ["direct", "dxvk"])
        records = [dict(self.rows[0], pair=t["tag"][:-1], order=t["tag"][-1], backend=t["backend"],
                        workload=m, resolution=t["resolution"], area=t["area"])
                   for t in trials for m in WORKLOADS]
        summary = compare(records, inventory_check=True)
        self.assertEqual(len(summary), 6)
        self.assertEqual(list(grouped_changes(summary))[-1][-1], 12)
        with self.assertRaises(ValueError):
            compare(records)
        with self.assertRaises(ValueError):
            list(schedule(uhd=True, inventory_check=True))

    def test_round_trip(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "aggregate.csv"
            save_csv(self.rows, path)
            with path.open(encoding="ascii", newline="") as stream:
                result = compare(csv.DictReader(stream))
            self.assertEqual(len(result), 12)
            for case in result.values():
                self.assertAlmostEqual(case["ratio"], 1.1)
                self.assertEqual(case["wins"], 4)

    def test_pacing_counts(self):
        self.assertFalse(list(pacing(self.rows)))
        budgets = {f"over_{hz}hz_budget": n for hz, n in
                   zip((300, 240, 144, 120, 60, 30), (1200, 1100, 900, 600, 200, 10))}
        rows = [dict(row, **budgets, whole_seconds=16, seconds_at_300=0, min_1s_fps=70)
                for row in self.rows]
        rows[0].update(seconds_at_300=2, min_1s_fps=60)
        compare(rows)
        summary = dict(pacing(rows))
        self.assertEqual(len(summary), 12)
        data = summary["1280x800", "idle", "direct"]
        self.assertEqual((data["above"], data["runs"], data["reached"], data["seconds"], data["minimum"]),
                         (0, 8, 2, 128, 60))
        self.assertAlmostEqual(data["within"], 1 - 1200 / 1760)
        for change in [dict(whole_seconds=17), dict(seconds_at_300=17), dict(seconds_at_300=16),
                       dict(min_1s_fps=300), dict(min_1s_fps=90), dict(over_300hz_budget=1761),
                       dict(over_300hz_budget="2.5"), dict(over_60hz_budget=601),
                       dict(over_30hz_budget=-1), dict(over_240hz_budget=None)]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                compare([dict(rows[0], **change), *rows[1:]])
        for key in ("min_1s_fps", "seconds_at_300", "over_300hz_budget", "p50_ms", "worst_ms"):
            with self.subTest(missing=key), self.assertRaises(ValueError):
                compare([{k: v for k, v in rows[0].items() if k != key}, *rows[1:]])

    def test_hitches_survive_fast_seconds(self):
        # Two fast windows. One still has a long pause. Include that pause in
        # both nested thresholds, even when every whole second reaches 300.
        row = dict(resolution="1920x1080", workload="running", backend="direct",
                   intervals="24000", fps="400", whole_seconds="60", seconds_at_300="60",
                   min_1s_fps="325", over_300hz_budget="1100", low1_fps="144",
                   over_60hz_budget="2", over_30hz_budget="0")
        slower = dict(row, low1_fps="143.99", over_30hz_budget="1", over_60hz_budget="3")
        reference = dict(row, backend="baseline", over_60hz_budget="0")
        groups = dict(pacing([row, slower, reference]))
        data = groups["1920x1080", "running", "direct"]
        self.assertEqual((data["above"], data["reached"], data["low_ok"]), (2, 120, 1))
        self.assertEqual((data["over_60"], data["over_30"]), (5, 1))
        self.assertEqual(groups["1920x1080", "running", "baseline"]["over_60"], 0)

    def test_rounded_peak_and_missed_budgets(self):
        # Older reports only counted the two longest budgets.
        for over in (0, 1):
            row = dict(self.rows[0], worst_ms="33.33333", over_60hz_budget=2, over_30hz_budget=over)
            compare([row, *self.rows[1:]])
        for change in (dict(worst_ms=25), dict(worst_ms="inf"), dict(p50_ms=19), dict(p99_ms=45),
                       dict(low1_fps=111), dict(low01_fps=66), dict(worst_ms=34, over_30hz_budget=0)):
            with self.subTest(change=change), self.assertRaises(ValueError):
                compare([{**row, **change}, *self.rows[1:]])

    def test_equal_weight_and_workload_groups(self):
        for row in self.rows:
            if row["backend"] == "direct" and row["workload"] == "inventory":
                row.update(intervals=800, fps=50, low1_fps=32.5, low01_fps=25)
        results = compare(self.rows)
        changes = {view: (fps, low, wins, total)
                   for view, fps, low, wins, total in grouped_changes(results)}
        self.assertAlmostEqual(changes["Gameplay"][0], .1)
        self.assertEqual(changes["Gameplay"][2:], (32, 32))
        self.assertAlmostEqual(changes["Inventory"][1], -.5)
        self.assertEqual(changes["Inventory"][2:], (0, 16))
        self.assertAlmostEqual(changes["All"][0], (1.1 * 1.1 * .5) ** (1 / 3) - 1)
        self.assertEqual(list(grouped_changes(results, "1920x1080"))[-1][-1], 24)

    def test_bad_input(self):
        for broken in (self.rows[1:], self.rows * 2,
                       [dict(self.rows[0], order="b"), *self.rows[1:]],
                       [dict(self.rows[0], area="indoor"), *self.rows[1:]],
                       [dict(self.rows[0], fps=225), *self.rows[1:]],
                       [dict(self.rows[0], fps="nan"), *self.rows[1:]]):
            with self.assertRaises(ValueError):
                compare(broken)


if __name__ == "__main__":
    unittest.main()
