"""Local protocol checks against our own loopback-only simulator."""
from pathlib import Path
from io import StringIO
import secrets
import socket
import subprocess
import sys
import tempfile
import time

from test_csv import check_results
from report import report


def exchange(data, split=False):
    with socket.create_connection(("127.0.0.1", 32187), timeout=15) as stream:
        if split:
            stream.sendall(data[:25])
            time.sleep(0.025)
            data = data[25:]
        stream.sendall(data)
        reply = bytearray()
        while True:
            try:
                part = stream.recv(4096)
            except ConnectionResetError:
                assert not reply
                return b""
            if not part:
                return bytes(reply)
            reply.extend(part)
            assert len(reply) <= 8192


def main(executable, revision, scalar):
    with tempfile.TemporaryDirectory() as folder:
        data = Path(folder)
        cmd = [executable, "--link", data]
        marker, results = data / "link.txt", data / "results.csv"
        pairing = secrets.token_hex(16).encode()
        for value in (None, b"X"*32, pairing + b"\n"):
            if value is not None:
                marker.write_bytes(value)
            attempt = subprocess.run(cmd, capture_output=True, timeout=5)
            assert attempt.returncode == 2 and pairing not in attempt.stdout + attempt.stderr
        marker.write_bytes(pairing)
        app = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        try:
            assert app.stdout.readline() == b"Listening on 127.0.0.1:32187\n"
            assert not marker.exists() and not results.exists()
            prefix = b"DAOB1 " + pairing + b" "
            ping = prefix + b"0"*32 + b" ping\n"
            ready = b"READY DAOB1\n"
            assert exchange(ping, split=True) == ready
            for invalid in (b"bad\n", b"DAOB1 " + b"Z"*32 + b" " + b"0"*32 + b" ping\n",
                            prefix + b"A"*32 + b" ping\n", prefix + pairing + b" standard\n",
                            ping[:-1] + b"\r\n", ping[:-1] + b" extra\n", ping[:-5] + b"unknown\n",
                            ping[:-5] + b"ping\0\n", b"a"*82):
                assert exchange(invalid) == b""
            assert not results.exists()

            # A disconnected client must not keep the sole active slot.
            with socket.create_connection(("127.0.0.1", 32187), timeout=5) as partial:
                partial.sendall(ping[:11])
            assert exchange(ping) == ready

            # The server should recover from a client that never finishes a line.
            start = time.monotonic()
            assert exchange(b"DAOB1 ") == b""
            assert 2.5 <= time.monotonic()-start < 7
            assert exchange(ping) == ready
            for preset in ("standard", "crowd", "cloth", "queries"):
                token = secrets.token_hex(16)
                request = prefix + token.encode() + b" " + preset.encode() + b"\n"
                reply = exchange(request, split=True)
                assert reply and reply == results.read_bytes() and pairing not in reply
                check_results(results, token, revision, scalar, preset)
                assert exchange(ping) == ready and results.read_bytes() == reply
                (data / f"request-{token}-{preset}.txt").write_text(f"DAOB1 {token} {preset}\n")
                saved = data / f"result-{token}-{preset}.csv"
                saved.write_bytes(reply)

            if revision != "unversioned":
                summary = StringIO()
                report(data, summary, "host", 1)
                lines = summary.getvalue().splitlines()
                assert len(lines) == 25 and token not in summary.getvalue()
                assert any(",crowd,active,120,128,3," in row for row in lines)
                def rejected(platform="host", count=1):
                    output = StringIO()
                    try:
                        report(data, output, platform, count)
                    except ValueError:
                        assert not output.getvalue()
                        return
                    raise AssertionError("accepted invalid session")

                rejected("vita")
                rejected(count=2)
                for bad in (reply[:-60], reply.replace(b"PASS", b"FAIL", 1),
                            reply.replace(token.encode(), b"0"*32, 1),
                            reply.replace(b",rays,", b",walking,", 1),
                            reply.replace(revision.encode(), b"f"*40, 1)):
                    saved.write_bytes(bad)
                    rejected()
                saved.unlink()
                rejected()
        finally:
            app.terminate()
            stdout, stderr = app.communicate(timeout=5)
            assert pairing not in stdout + stderr
        assert app.returncode == 0
        assert subprocess.run(cmd, capture_output=True, timeout=5).returncode == 2


if __name__ == "__main__":
    main(*sys.argv[1:])
