"""Synthetic campaign trials. No GPU, game files or physics libraries needed."""
from contextlib import redirect_stdout
import csv
from io import StringIO
import json
from pathlib import Path
from statistics import median
from tempfile import TemporaryDirectory
import unittest

from denerim import SCENES, schedule, warm_seconds
from physics_report import main, provider_and_memory, runs, trace
from update_trace import STAGES


SECOND = 1_000_000_000
START = 10 * SECOND
SETTINGS = dict(FullScreen="0", ResolutionWidth="1920", ResolutionHeight="1080", UseVSync="0",
                TexturePack="1", GraphicsDetailLevel="3", ShowTutorials="0", SoundDisabled="1",
                AntialiasingLevel="0", EnableFrameBufferEffects="1", UseTrilinearFiltering="0")


def game_log(area):
    scene = area.removesuffix("_stress")
    lines = ["bench: device=Synthetic family=0 timestamp=1.0 bits=64",
             "bench: chain 1920x1080 format=43 images=3",
             f"scene transition {scene} 1", f"scene entered {scene} 100"]
    if area != scene:
        lines.append("scene protection 4")
    for i in range(SCENES[area] + 1):
        mode = int(area != "market")
        lines.append(f"scene sample {START + SECOND*i} {mode} 0 80 20 15 28 11 0 {500-i} 90 {i*2} 0")
    return lines


def prepare(folder, trial, provider, index=1):
    folder.mkdir()
    area = trial["area"]
    seconds = SCENES[area]
    window = dict(start=START, end=START + seconds*SECOND, process_seconds=seconds * (1 + index/10),
                  resident_kib=[(v+index)*1024 for v in (90, 100, 123)], peak_kib=(125+index)*1024)
    physx = provider == "PHYSX"
    meta = dict(trial, complete=True, exit=0, provider=provider, settings=SETTINGS,
                binary_sha256=[("a" if physx else "b") * 64, "c" * 64],
                physics_modules=["libPhysXCore.so.1"] if physx else [],
                seconds=seconds, warm=warm_seconds(area), windows={area: window})
    (folder / "verified").touch()
    return meta, window


def write_scored(folder, trial):
    provider = "PHYSX" if trial["backend"] == "baseline" else "BOX3D"
    index = int(trial["tag"][1])
    meta, window = prepare(folder, trial, provider, index)
    # Deliberately separate the clocks. GPU intervals straddle the exact
    # budget by a nanosecond. Host stamps span the scenario's full duration.
    gaps = [5_000_000]*193 + [10_000_000, 16_666_666, 16_666_667, 25_000_000,
                             25_000_001, 50_000_000, (50 + index)*1_000_000]
    frames = [(SECOND, 1, 1), (2*SECOND, 2, 1), (START, 3, 0)]
    for i, gap in enumerate(gaps, 1):
        stamp = START + i * (window["end"] - START) // len(gaps)
        frames.append((stamp, frames[-1][1] + gap, 0))
    frames.append((window["end"] + SECOND, frames[-1][1] + SECOND, 1))
    with (folder / "frames.csv").open("w", newline="") as file:
        file.write("frame,host_ns,gpu_ns,width,height,capture\n")
        for n, (host, gpu, capture) in enumerate(frames, 1):
            file.write(f"{n},{host},{gpu},1920,1080,{capture}\n")
    meta["snapshots"] = {k: dict(frame=f, portrait=100, spread=34)
                         for k, f in (("menu", 1), ("before", 2), ("after", len(frames)))}
    meta["movement"] = dict(held=["w", "a"], start=SECOND, end=window["end"]+2*SECOND)
    (folder / "trial.json").write_text(json.dumps(meta))
    (folder / "game.log").write_text("\n".join(game_log(trial["area"])))
    return len(gaps) * SECOND / sum(gaps)


def write_trace(folder, provider, steps=(0, 1, 2, 1, 1), costs=(.5, 1, .25, 3, 9)):
    trial = dict(tag="trace", area="gates", resolution="1280x720", backend="direct")
    meta, _ = prepare(folder, trial, provider)
    meta["audit"] = True
    (folder / "trial.json").write_text(json.dumps(meta))
    lines = game_log("gates")
    width = SCENES["gates"] * SECOND // len(costs)
    for i, cpu in enumerate(costs):
        start = START + i * width
        fields = [start, start + width, steps[i], 0, -1, 0, 0]
        for stage in STAGES:
            fields.extend([width, int(cpu * 1e6)] if stage == "physics" else [0, 0])
        lines.append("scene timing " + " ".join(map(str, fields)))
    (folder / "game.log").write_text("\n".join(lines))


class PhysicsReportTests(unittest.TestCase):
    def setUp(self):
        temporary = TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def export(self, *arguments):
        destination = self.root / "summary.csv"
        output = StringIO()
        with redirect_stdout(output):
            main([*map(str, arguments), "--export", str(destination)])
        with destination.open(newline="") as file:
            return output.getvalue(), list(csv.DictReader(file))

    def test_scored_schedule_and_exact_gpu_thresholds(self):
        rates = [write_scored(self.root / trial["tag"], trial) for trial in schedule()]
        _, rows = self.export("--runs", self.root)
        self.assertEqual(len(rows), 2*len(SCENES))
        self.assertEqual({r["provider"] for r in rows}, {"PHYSX", "BOX3D"})
        for row in rows:
            self.assertEqual((row["launches"], row["intervals"]), ("4", "800"))
            self.assertEqual([int(row[k]) for k in ("gaps_over_double_median", "over_60hz_budget",
                                                     "over_25_ms", "over_50_ms")], [24, 20, 12, 4])
            self.assertAlmostEqual(float(row["fps"]), median(rates), places=5)
            self.assertAlmostEqual(float(row["low1_fps"]), median(2000/(100+i) for i in range(1, 5)), places=5)
            self.assertAlmostEqual(float(row["low01_fps"]), median(1000/(50+i) for i in range(1, 5)), places=5)
            self.assertEqual([float(row[k]) for k in ("p50_ms", "p99_ms", "worst_ms")], [5, 25, 54])
            self.assertEqual([float(row[k]) for k in ("cpu_cores", "resident_mib", "peak_mib", "max_peak_mib")],
                             [1.25, 102.5, 127.5, 129])
            self.assertNotIn("binary_sha256", row)

    def test_wrong_build_marker_or_renderer(self):
        for trial in schedule():
            write_scored(self.root / trial["tag"], trial)
        for trial in schedule():
            if trial["backend"] == "direct":
                file = self.root / trial["tag"] / "trial.json"
                meta = json.loads(file.read_text())
                meta["binary_sha256"][1] = "d"*64
                file.write_text(json.dumps(meta))
        with self.assertRaisesRegex(ValueError, "renderer"):
            runs(self.root)
        file = self.root / "d1p1a/trial.json"
        meta = json.loads(file.read_text())
        meta.update(provider="BOX3D", physics_modules=[])
        file.write_text(json.dumps(meta))
        with self.assertRaisesRegex(ValueError, "provider"):
            runs(self.root)

    def test_provider_and_memory_required(self):
        good = dict(provider="BOX3D", physics_modules=[])
        window = dict(resident_kib=[1024, 2048], peak_kib=2048)
        for meta in ({}, dict(provider="BOX3D"), dict(provider="PHYSX", physics_modules=[]),
                     dict(good, physics_modules=["libNxCooking.so"]),
                     dict(provider="PHYSX", physics_modules=["libPhysXLoader.so"])):
            with self.assertRaises(ValueError):
                provider_and_memory(meta, window)
        for bad in ({}, dict(window, resident_kib=[]), dict(window, resident_kib=[0]),
                    dict(window, resident_kib=[float("nan")]), dict(window, peak_kib=1024)):
            with self.assertRaises(ValueError):
                provider_and_memory(good, bad)

    def test_trace_cpu_counts_and_unscored_export(self):
        first, second = self.root / "p", self.root / "b"
        write_trace(first, "PHYSX")
        write_trace(second, "BOX3D")
        output, rows = self.export("--trace", first, "--trace", second)
        self.assertNotIn("fps", output.lower())
        self.assertEqual([r["provider"] for r in rows], ["PHYSX", "BOX3D"])
        for row in rows:
            self.assertFalse(any("fps" in key or "gpu" in key for key in row))
            self.assertEqual((row["steps"], row["updates"], row["one_step_updates"]), ("5", "5", "3"))
            self.assertEqual(float(row["cpu_ms_per_step"]), 2.75)
            self.assertAlmostEqual(float(row["one_step_mean_ms"]), 13/3, places=5)
            self.assertEqual(float(row["one_step_median_ms"]), 3)
            self.assertEqual(float(row["one_step_p99_ms"]), 9)

    def test_solver_cpu_complete_steps_and_old_trace(self):
        folder = self.root / "box"
        write_trace(folder, "BOX3D")
        old = trace(folder)
        self.assertEqual((old["solver_steps"], old["post_step_median_ms"]), (0, ""))
        end = SCENES["gates"]
        with (folder / "game.log").open("a") as log:
            print(file=log)
            # Exclude partial intervals at both boundaries. A step with
            # zero movers still contributes to the whole-step distribution.
            for begin, integration, finish, moving in ((-.5, 100, 100, 2), (0, 1, 2, 0),
                                                        (1, 2, 4, 200), (2, 3, 5, 100),
                                                        (end - .5, 100, 100, 1)):
                at = START + int(begin * SECOND)
                print("scene solver_cpu", at, at + SECOND, integration * 10**6, finish * 10**6, moving, file=log)
        result = trace(folder)
        self.assertEqual((result["solver_steps"], result["steps_with_moving_bodies"]), (3, 2))
        self.assertEqual((result["integration_median_ms"], result["integration_p99_ms"]), (2, 3))
        self.assertEqual((result["post_step_median_ms"], result["post_step_p99_ms"]), (4, 5))
        self.assertEqual(result["post_step_per_body_median_ns"], 35000)
        output, rows = self.export("--trace", folder)
        self.assertIn("Box3D thread CPU", output)
        self.assertEqual(float(rows[0]["post_step_per_body_p99_ns"]), 50000)

    def test_solver_cpu_cannot_be_scored(self):
        for trial in schedule():
            write_scored(self.root / trial["tag"], trial)
        with (self.root / "d1p1a/game.log").open("a") as log:
            print(f"\nscene solver_cpu {START} {START+1} 1 2 3", file=log)
        with self.assertRaisesRegex(ValueError, "cannot be scored"):
            runs(self.root)

    def test_solver_cpu_rejects_invalid_traces(self):
        folder = self.root / "box"
        write_trace(folder, "BOX3D")
        meta = json.loads((folder / "trial.json").read_text())
        meta["solver_cpu"] = True
        (folder / "trial.json").write_text(json.dumps(meta))
        log = folder / "game.log"
        original = log.read_text()
        for extra in ("", "1 2 0 1 0", "1 2 3", "1 2 3 4 X", "1 2 -2 4 5", "2 1 3 4 5",
                      f"{START} {START+1} 1 2 3\nscene solver_cpu {START} {START+1} 1 2 3"):
            log.write_text(original + ("\nscene solver_cpu " + extra if extra else ""))
            with self.assertRaisesRegex(ValueError, "Box3D"):
                trace(folder)
        ref = self.root / "physx"
        write_trace(ref, "PHYSX")
        with (ref / "game.log").open("a") as log:
            print(f"\nscene solver_cpu {START} {START+1} 1 2 3", file=log)
        with self.assertRaisesRegex(ValueError, "reference trace"):
            trace(ref)

    def test_trace_requires_valid_activity_and_verified_diagnostic(self):
        folder = self.root / "trial"
        write_trace(folder, "BOX3D")
        text = (folder / "game.log").read_text()
        for bad in (text.replace("scene sample ", "ignored "), text.replace("scene timing ", "ignored ")):
            (folder / "game.log").write_text(bad)
            with self.assertRaises(ValueError):
                trace(folder)
        (folder / "game.log").write_text(text)
        meta = json.loads((folder / "trial.json").read_text())
        for wrong in (dict(audit=False), dict(complete=False), dict(exit=1), dict(physics_modules=None)):
            (folder / "trial.json").write_text(json.dumps(dict(meta, **wrong)))
            with self.assertRaises(ValueError):
                trace(folder)
        (folder / "trial.json").write_text(json.dumps(meta))
        (folder / "verified").unlink()
        with self.assertRaises(ValueError):
            trace(folder)

    def test_one_step_tail_uses_nearest_rank(self):
        folder = self.root / "tail"
        write_trace(folder, "BOX3D", [1]*100, [4]*98 + [10, 50])
        result = trace(folder)
        self.assertEqual(result["one_step_p99_ms"], 10)
        self.assertEqual(result["one_step_median_ms"], 4)

    def test_only_multistep_updates(self):
        folder = self.root / "multi"
        write_trace(folder, "PHYSX", (2,)*5)
        result = trace(folder)
        self.assertEqual((result["steps"], result["one_step_updates"], result["one_step_p99_ms"]), (10, 0, ""))
        folder = self.root / "none"
        write_trace(folder, "PHYSX", (0,)*5)
        with self.assertRaisesRegex(ValueError, "No physics steps"):
            trace(folder)


if __name__ == "__main__":
    unittest.main()
