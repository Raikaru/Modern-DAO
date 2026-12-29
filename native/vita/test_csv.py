"""Exercise the real host executable and the CSV contract used by the Vita collector."""
import csv
import subprocess
import sys
import tempfile
from pathlib import Path


HEADER = ("run_id,pass,platform,box3d_revision,disable_simd,workload,iterations,"
          "items_per_iteration,finite,correct,elapsed_us,status").split(",")
WORKLOADS = (("rays", 1024, 1), ("sweeps", 384, 1), ("walking", 384, 1),
             ("active", 120, 32), ("sleeping", 120, 32), ("cloth", 90, 64))
TOKEN = b"0123456789abcdef" * 2


def check_results(path, token, revision, scalar, preset="standard"):
    with path.open(newline="", encoding="ascii") as stream:
        reader = csv.reader(stream)
        assert next(reader) == HEADER
        rows = list(reader)
    assert len(rows) == 3 * len(WORKLOADS)
    for i, row in enumerate(rows):
        workload, count, items = WORKLOADS[i % len(WORKLOADS)]
        if preset == "queries" and workload in ("rays", "sweeps", "walking"):
            count *= 4
        if preset == "crowd" and workload in ("active", "sleeping"):
            items = 128
        if preset == "cloth" and workload == "cloth":
            items = 256
        expected = [token, str(1 + i // len(WORKLOADS)), "host", revision, scalar,
                    workload, str(count), str(items), str(count), str(count)]
        assert row[:10] == expected, (expected, row)
        assert len(row) == 12 and int(row[10]) > 0 and row[11] == "PASS", row


def main(executable, revision, scalar):
    legal = (TOKEN, TOKEN + b"\n", TOKEN + b"\r\n")
    invalid = (None, b"", TOKEN + b"\r", TOKEN + b"\n\n", TOKEN + b"0", TOKEN.upper(),
               b"g"*32, TOKEN[:-1], TOKEN + b"\0", TOKEN + b"\nextra")
    with tempfile.TemporaryDirectory() as folder:
        output = Path(folder) / "results.csv"
        marker = Path(folder) / "run.txt"
        for data in invalid + legal:
            if data is not None:
                marker.write_bytes(data)
            result = subprocess.run([executable, output, marker], capture_output=True)
            assert result.returncode == 0, (data, result.stdout, result.stderr)
            check_results(output, TOKEN.decode() if data in legal else "manual", revision, scalar)
            assert not output.with_suffix(".csv.tmp").exists()

        # A failed publication must be distinguishable from a successful run.
        result = subprocess.run([executable, output / "child.csv"], capture_output=True)
        assert result.returncode == 2 and b"Could not write" in result.stderr
        check_results(output, TOKEN.decode(), revision, scalar)


if __name__ == "__main__":
    main(*sys.argv[1:])
