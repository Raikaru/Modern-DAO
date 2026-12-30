"""Check option reporting and the moving scene's command stream."""

import itertools
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main(executable):
    reference = None
    names = ("DAO_SUBMISSION_ORDER", "DAO_VIEW_PLANES")
    clean = {name: value for name, value in os.environ.items() if name not in names}
    with tempfile.TemporaryDirectory() as folder:
        for index, pair in enumerate(itertools.product((None, "0", "1"), repeat=2)):
            env = clean.copy()
            env.update((k, v) for k, v in zip(names, pair) if v is not None)
            path = Path(folder) / f"{index}.csv"
            run = subprocess.run([executable, path], env=env, check=True, capture_output=True)
            messages = [line for line in run.stderr.splitlines() if line.startswith(b"bench: submission_order=")]
            expected = []
            if None not in pair:
                expected.append(f"bench: submission_order={pair[0]} view_planes={pair[1]}".encode())
            if messages != expected:
                raise RuntimeError(f"Unexpected visibility options for {pair}: {messages}")
            commands = path.read_bytes()
            if not commands or (reference is not None and commands != reference):
                raise RuntimeError(f"Command stream differs for {pair}")
            reference = commands


if __name__ == "__main__":
    main(sys.argv[1])
