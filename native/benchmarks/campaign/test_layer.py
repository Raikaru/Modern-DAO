"""Exercise acquisition, final blits, readback, resize and teardown with no game files."""
import collections
import csv
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile


def check(app, layer, mode=""):
    with tempfile.TemporaryDirectory(prefix="dao-offscreen-") as path:
        folder = Path(path)
        env = os.environ.copy()
        env["DAO_BENCH_DIR"] = str(folder)
        env["VK_LAYER_PATH"] = os.pathsep.join(filter(None, [layer, env.get("VK_LAYER_PATH")]))
        layers = ["VK_LAYER_DAO_benchmark", env.get("VK_INSTANCE_LAYERS")]
        env["VK_INSTANCE_LAYERS"] = os.pathsep.join(filter(None, layers))
        if mode == "intervals":
            run = subprocess.run([app], env=env, stderr=subprocess.PIPE, text=True, timeout=80)
            sys.stderr.write(run.stderr)
            run.check_returncode()
            modes = re.findall(r"bench: chain .* mode=(\d+)", run.stderr)
            # The synthetic surface advertises immediate (0) and FIFO (2).
            if modes != ["0", "2", "0", "2"]:
                raise ValueError(f"Lost the VSync setting across creation or reset {modes}")
            with (folder / "frames.csv").open(encoding="ascii", newline="") as stream:
                if sorted(int(r["frame"]) for r in csv.DictReader(stream)) != list(range(1, 21)):
                    raise ValueError("Lost presents across VSync changes")
            return
        expect_calls = mode == "counts"
        (folder / "capture").touch()
        subprocess.run([app], env=env, check=True, timeout=80)

        data = (folder / "frame.raw").read_bytes()
        w, h, fmt, idx = struct.unpack_from("=4Q", data)
        if (w, h, idx) != (512, 320, 1) or len(data) != 32 + w * h * 4:
            raise ValueError("Missing offscreen pixels or wrong frame")
        start = 32 + 4 * (h // 2 * w + w // 2)
        pixel = data[start:start + 4]
        if fmt in (44, 50):  # B8G8R8A8
            pixel = bytes((pixel[2], pixel[1], pixel[0], pixel[3]))
        if pixel != bytes((94, 171, 204, 255)):
            raise ValueError(f"Incorrect center pixel {tuple(pixel)}")

        with (folder / "frames.csv").open(encoding="ascii", newline="") as stream:
            rows = sorted(csv.DictReader(stream), key=lambda row: int(row["frame"]))
        shapes = collections.Counter((int(row["width"]), int(row["height"])) for row in rows)
        if shapes != {(512, 320): 25, (820, 512): 25, (640, 400): 25}:
            raise ValueError(f"Unexpected sizes or dropped queries after resize {shapes}")
        if [int(row["frame"]) for row in rows] != list(range(1, 76)):
            raise ValueError("Nonconsecutive frames")
        if [row["frame"] for row in rows if row["capture"] == "1"] != ["1"]:
            raise ValueError("Unexpected staging copies")
        if (folder / "calls.csv").exists() != bool(expect_calls):
            raise ValueError("Counter and timing layers must be distinct")
        if expect_calls:
            with (folder / "calls.csv").open(encoding="ascii", newline="") as stream:
                counts = list(csv.DictReader(stream))
            if len(counts) != 75 or any(r["CmdDrawIndexed"] != "1" for r in counts):
                raise ValueError("Expected exactly one indexed draw per present")
            # The extra acquire signal and query submission belong to the
            # layer. An ordinary test frame has just one game submission.
            if any(r["QueueSubmit"] != "1" for r in counts[1:]):
                raise ValueError("Unexpected submission count")
        for key in ("host_ns", "gpu_ns"):
            times = [int(row[key]) for row in rows]
            if not all(b > a for a, b in zip(times, times[1:])):
                raise ValueError(f"Non-monotonic {key}")


if __name__ == "__main__":
    check(*sys.argv[1:])
