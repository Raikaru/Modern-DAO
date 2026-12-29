"""Check the offline QA title's one-launch mailbox with the Linux dry renderer."""

import argparse
import binascii
import csv
from pathlib import Path
import resource
import signal
import subprocess
import tempfile
import time


def require(condition, what):
    if not condition:
        raise RuntimeError(what)


def limit_output():
    # Force a short write after the five-byte checkpoint has succeeded.
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (32, 32))


def exercise(args, root):
    qa, empty = root / "qa", root / "packs"
    qa.mkdir()
    empty.mkdir()
    request, result, done = [qa / name for name in ("request.txt", "result.bin", "done.txt")]
    stage, pause = qa / "stage.bin", qa / "paused.txt"
    job = "ab" * 16
    build = args.build
    header = f"DAOQA1 {job} {build} "
    response = f"DAOV1 {job} host "
    status = (header + "status\n").encode("ascii")

    def launch(packs=empty, **options):
        return subprocess.run([args.host, packs, "--qa", qa], timeout=120, **options)

    def run(command, packs=empty):
        request.write_bytes(f"{header}{command}\n".encode("ascii"))
        launch(packs, check=True)
        require(not request.exists(), "request was not consumed")
        data = result.read_bytes()
        receipt = f"{header}host {len(data)}\n".encode("ascii")
        require(data and done.read_bytes() == receipt, "missing or malformed receipt")
        return data

    launch(check=True)
    require(not list(qa.iterdir()), "idle launch started a job")
    payload = run("status")
    require(payload.startswith((response + "status 0 forest 0 ").encode()), "initial status")
    stamp = done.stat().st_mtime_ns
    launch(check=True)
    require(stamp == done.stat().st_mtime_ns and result.read_bytes() == payload, "replayed completion")

    bad_build = ("1" if build[0] == "2" else "2") + build[1:]
    invalid = [
        b"", status[:-1], status + status, status + b"\x00", status.replace(b"\n", b"\r\n"),
        status.replace(b"DAOQA1", b"DAOQA2"), status.replace(b"DAOQA1", b"DAOV1"),
        status.replace(job.encode(), b"0"*32), status.replace(job.encode(), b"A"*32),
        status.replace(job.encode(), b"1"*31), status.replace(b" status", b"  status"),
        status.replace(build.encode(), bad_build.encode()), status.replace(b"status", b"ping"),
        status.replace(b"status", b"forest-physics\x00"), b"A"*1535 + b"\n",
    ]
    for command in ["../status", "CIRCLE", "forest-shot now", "elsewhere-render",
                    "forest-photo", "forest-tour 960 8 1 1 1 1801,0,0,0,0,0",
                    "denerim-photo 720 4 1 1 13 1,0,0,0,0,0",
                    "ruins-tour 480 0 0 0 0 1,0,0,0,0,-0",
                    "forest-photo 960 8 1 1 0" + " 1,0,0,0,0,0"*33]:
        invalid.append((header + command + "\n").encode())
    for line in invalid:
        request.write_bytes(line)
        launch(check=True)
        require(not any(p.exists() for p in (request, result, done)), "accepted malformed input")

    # An interrupted relay upload or a claim left behind after a crash is
    # never considered an instruction, even when it contains a valid line.
    for name in ("request.part", "qa-active.tmp", "qa-result.tmp", "qa-done.tmp"):
        (qa / name).write_bytes(status)
    launch(check=True)
    require(not done.exists() and not result.exists(), "resumed an uncommitted operation")
    request.write_bytes(status)
    require(launch(preexec_fn=limit_output).returncode != 0, "short write succeeded")
    launch(check=True)
    require(not done.exists() and not result.exists() and not request.exists(), "sealed partial output")
    obstruction = qa / "qa-done.tmp"
    obstruction.unlink()
    obstruction.mkdir()
    request.write_bytes(status)
    require(launch().returncode != 0 and result.exists(), "receipt failure fixture")
    obstruction.rmdir()
    launch(check=True)
    require(not done.exists(), "recovered uncommitted result as complete")

    for mode, phase in [("physics", 7), ("render", 8), ("shot", 9)]:
        require(run("ruins-" + mode) == f"{response}failed {phase}\n".encode(), "failure phase")
        require(stage.read_bytes() == bytes((84, 1, 10, 1, phase)), "failure checkpoint")
    require(run("status").startswith((response + "status 10 ruins 9 ").encode()), "lost diagnostics")
    require(not list(empty.iterdir()), "wrote to input packs")

    pause.write_bytes(b"PAUSED\n")
    request.write_bytes(status)
    launch(check=True)
    require(request.exists() and pause.read_bytes() == b"PAUSED\n", "ignored local stop")
    pause.unlink()
    request.unlink()
    print("QA mailbox grammar, status, crash recovery and incomplete writes passed")
    if not args.packs:
        return

    packs = args.packs
    snapshot = {p.name: p.stat().st_mtime_ns for p in packs.iterdir()}
    # SIGINT in the Linux harness is equivalent to Circle in the Vita title.
    stage.unlink()
    request.write_bytes((header + "forest-pace\n").encode())
    child = subprocess.Popen([args.host, packs, "--qa", qa])
    try:
        deadline = time.monotonic() + 10
        while not stage.exists() and child.poll() is None and time.monotonic() < deadline:
            time.sleep(.01)
        require(stage.exists() and not request.exists() and not done.exists(), "active stage")
        child.send_signal(signal.SIGINT)
        require(child.wait(timeout=10) == 0 and pause.read_bytes() == b"PAUSED\n", "stop handling")
        require(not result.exists() and not done.exists(), "sealed interrupted run")
    finally:
        if child.poll() is None:
            child.kill()
            child.wait()
    pause.unlink()
    launch(packs, check=True)
    require(not done.exists(), "replayed stopped job")

    plan = "720 8 0 1 12 60,0,625,0,0,0 60,0,-625,0,0,0 60,0,0,500,-250,0"
    for mode in ("denerim-shot", "forest-walk", "ruins-photo " + plan):
        line, separator, pixels = run(mode, packs).partition(b"\n")
        require(line == (response + mode.split()[0] + " 960 544").encode(), "capture header")
        require(separator and len(pixels) == 960*544*4, "truncated capture")
    reports = [("forest-physics", (10, 20)), ("ruins-render", (3,))]
    if args.paced:
        reports += [("forest-pace", (12,)), ("denerim-tour " + plan, (12,))]
    for mode, counts in reports:
        rows = list(csv.DictReader(run(mode, packs).decode("ascii").splitlines()))
        require(len(rows) in counts and all(
            row["run_id"] == job and row["platform"] == "host" and row["status"] == "PASS"
            for row in rows), "bad report for " + mode.split()[0])
        if len(rows) == 12:
            require(rows[-1]["block"] == "total" and rows[-1]["samples"] == "1800", "missing frames")
        if "-tour" in mode:
            require(all(int(row["plan_crc"]) == binascii.crc32(plan.encode()) and
                        row["revision"] == "102" for row in rows), "different recording")
    require(snapshot == {p.name: p.stat().st_mtime_ns for p in packs.iterdir()}, "changed input files")
    print("QA stop, mock captures and reports passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--host", required=True, type=Path)
    parser.add_argument("--build", required=True)
    parser.add_argument("--packs", type=Path)
    parser.add_argument("--paced", action="store_true", help="also run two one-minute paced trials")
    with tempfile.TemporaryDirectory(prefix="dao-qa-") as directory:
        exercise(parser.parse_args(), Path(directory))
