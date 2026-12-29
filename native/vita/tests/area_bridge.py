"""Exercise release staging and all linked presets over IPv4 loopback.

Optional integration test. Supply a local Go executable built for the host
with the release VPK's digest. The host captures a test image only.
"""
import argparse
import binascii
import csv
import logging
from pathlib import Path
import secrets
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import warnings

from pyftpdlib.authorizers import DummyAuthorizer
from pyftpdlib.handlers import FTPHandler
from pyftpdlib.servers import FTPServer
from pyftpdlib.log import config_logging


def require(test, label):
    if not test:
        raise RuntimeError(label)


def exercise(args, root):
    config_logging(level=logging.ERROR)
    kit = root / "local kit"
    kit.mkdir()
    exe = kit / "Vita-Link"
    shutil.copy2(args.companion, exe)
    shutil.copyfile(args.package, kit / "dao-area.vpk")
    (kit / "data").mkdir()
    areas = ("forest", "ruins", "denerim")
    files = [name+suffix for name in areas for suffix in (".dav", ".bin")]
    for name in files:
        shutil.copyfile(args.packs / name, kit / "data" / name)
    drive = root / "sync drive"
    drive.mkdir()
    (drive / "DAO-VITA-1.txt").write_text("DAO Physics - private linked benchmark folder. Protocol DAOB1.\n")
    media = root / "storage"
    base = media / "ux0:" / "data"
    base.mkdir(parents=True)
    target = base / "dao-area"
    staged = threading.Event()

    class Monitor(FTPHandler):
        def on_file_received(self, path):
            if Path(path).name == "link.txt":
                staged.set()

    auth = DummyAuthorizer()
    with warnings.catch_warnings():
        warnings.simplefilter("ignore", RuntimeWarning)
        auth.add_anonymous(str(media), perm="elradfmwMT")
    Monitor.authorizer = auth
    server = FTPServer(("127.0.0.1", 0), Monitor)
    endpoint = "ftp://127.0.0.1:" + str(server.socket.getsockname()[1])
    thread = threading.Thread(target=server.serve_forever, kwargs={"timeout": .15, "handle_exit": False}, daemon=True)
    thread.start()
    proc = app = None
    try:
        tests = ["status"] + [a+"-"+p for a in areas for p in ("physics", "render", "shot", "walk", "pace")]
        requests = []
        for index, preset in enumerate(tests):
            token = f"{index:02x}"+secrets.token_hex(15)
            name = f"area-request-{token}-{preset}.txt"
            (drive / name).write_text(f"DAOV1 {token} {preset}\n")
            requests.append((token, preset))
        (drive / f"area-request-{secrets.token_hex(16)}-unknown.txt").write_text("ignored")
        part = drive / f"area-request-{secrets.token_hex(16)}-forest-physics.txt"
        part.write_text("DAOV1")
        proc = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True)
        proc.stdin.write(f'bad path\n"{drive}"\nwrong address\n{endpoint}\n\n\n')
        proc.stdin.flush()
        for _ in range(300):
            if staged.wait(.1) or proc.poll() is not None:
                break
        require(staged.is_set(), "FTP stage failed")
        require(len((target / "link.txt").read_bytes()) == 32, "pairing")
        require((target / "dao-area.vpk").read_bytes() == args.package.read_bytes(), "VPK mismatch")
        for name in files:
            require((target / name).read_bytes() == (args.packs / name).read_bytes(), "data mismatch")
        require(len(list(target.iterdir())) == 8, "unexpected file transfer")
        # The helper reads back the pairing before the app consumes it.
        time.sleep(.25)
        app = subprocess.Popen([args.host, target, "--listen"])
        # Each of the three paced runs lasts at least 62 seconds.
        for _ in range(3600):
            if len(list(drive.glob("area-result-*"))) == len(tests) or proc.poll() is not None:
                break
            time.sleep(.1)
        require(not (target / "link.txt").exists(), "unconsumed pairing")
        require(len(list(drive.glob("area-online-*"))) == 1, "pairing not confirmed")
        require(len(list(drive.glob("area-result-*"))) == len(tests), "missing reports")
        for token, preset in requests:
            files = list(drive.glob(f"area-result-{token}-{preset}.*"))
            require(len(files) == 1, "duplicate result")
            file = files[0]
            if preset == "status":
                require(file.read_text().startswith(f"DAOV1 {token} host status "), "status")
            elif preset.endswith(("-shot", "-walk")):
                header = file.read_bytes()[:33]
                require(header[:8] == b"\x89PNG\r\n\x1a\n" and
                        struct.unpack(">II", header[16:24]) == (960,544) and
                        binascii.crc32(header[12:29]) == struct.unpack(">I", header[29:33])[0], "mock PNG")
            else:
                with file.open() as report:
                    rows = list(csv.DictReader(report))
                expected = {"physics": 10, "render": 3, "pace": 12}
                require(len(rows) == expected[preset.split("-")[1]], "row count")
                require(all(r["run_id"] == token and r["platform"] == "host" and
                            r["status"] == "PASS" for r in rows), "simulation checks")
            print(preset, "OK")
        # Exercise the real CSV reader against the entire linked session.
        # A simulated host cannot stand in for a physical presentation.
        scorer = Path(__file__).resolve().parents[1] / "area" / "pace" / "report.py"
        series = sorted(drive.glob("area-result-*-pace.csv"))
        require(len(series) == 3, "incomplete pacing session")
        validate = [sys.executable, "-B", scorer, "--packs", args.packs, "--source"]
        subprocess.run([*validate, "desktop", *series], check=True)
        for source, paths in (("vita", series), ("desktop", [series[0], series[0]])):
            invalid = subprocess.run([*validate, source, *paths], capture_output=True)
            require(invalid.returncode != 0 and b"Cannot score" in invalid.stderr,
                    "accepted incorrect platform or duplicate")
        incomplete = root / "incomplete.csv"
        incomplete.write_bytes(series[0].read_bytes().split(b"\n", 2)[0] + b"\n")
        invalid = subprocess.run([*validate, "desktop", incomplete], capture_output=True)
        require(invalid.returncode != 0 and b"partial series" in invalid.stderr,
                "accepted incomplete report")
        app.terminate()
        app.wait(timeout=5)
        log = proc.communicate(timeout=30)[0]
        require(proc.returncode == 0 and f"Finished {len(tests)} requests" in log, "helper exit")
        require(len(list(drive.glob("area-closed-*"))) == 1, "close event")
        print("Loopback verified with six private files, sixteen requests and six mock PNGs")
    finally:
        for child in (proc, app):
            if child and child.poll() is None:
                child.terminate()
                child.wait(timeout=5)
        if proc and not proc.stdout.closed:
            print(proc.stdout.read()[-800:])
        server.close_all()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for item in ("companion", "host", "package", "packs"):
        parser.add_argument(item, type=Path)
    with tempfile.TemporaryDirectory(prefix="DAO Trail ") as directory:
        exercise(parser.parse_args(), Path(directory))
