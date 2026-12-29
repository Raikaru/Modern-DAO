"""Use upstream's Python implementation as a second USB client, without devices."""
from hashlib import sha256
import importlib.util
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def check(build):
    script = build / "source/vcusb.py"
    require(sha256(script.read_bytes()).hexdigest() ==
            "2f3e6a19ff0c3887f6b1d845c78790e6f05bd018a62393be114c207f390b1337", "unexpected client")
    spec = importlib.util.spec_from_file_location("vcusb", script)
    vcusb = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(vcusb)

    class Pipe:
        def __init__(self, name):
            require(name == "test-pipes", "only pipes are available")
            self.worker = subprocess.Popen([build/"start"], stdin=subprocess.PIPE,
                                           stdout=subprocess.PIPE, bufsize=0)

        def read(self, n):
            if not select.select([self.worker.stdout], [], [], 2)[0]:
                return b""
            return self.worker.stdout.read(n)

        def write(self, data):
            remaining = memoryview(data)
            while remaining:
                n = self.worker.stdin.write(remaining)
                require(n > 0, "short pipe write")
                remaining = remaining[n:]

        def close(self):
            self.worker.stdin.close()
            try:
                require(self.worker.wait(8) == 0, "unexpected reference exit")
            finally:
                if self.worker.poll() is None:
                    self.worker.kill()
                    self.worker.wait()
                self.worker.stdout.close()

    vcusb.UnixPort = vcusb.WindowsPort = Pipe
    previous = Path.cwd()
    with tempfile.TemporaryDirectory(dir=build) as work:
        try:
            os.chdir(work)
            Path("loopback-only").touch()
            box = Path("ux0:data/dao-trail-qa")
            box.mkdir(parents=True)
            with vcusb.Vita("test-pipes") as usb:
                require(usb.command("version") == "vitacompanion 1.13\n", "version")
                require(usb.command("usb status") == "USB on, connected, starts at boot.\n", "USB state")
                for n in (1, 511, 512, 513, 5120, 10240, 61440, 65536, 65537, 2050176):
                    data = os.urandom(n)
                    (box/"result.bin").write_bytes(data)
                    usb.get(str(box/"result.bin"), "answer")
                    require(Path("answer").read_bytes() == data, "get mismatch")
                    usb.put("answer", str(box/"request.txt"))
                    require((box/"request.txt").read_bytes() == data, "put mismatch")
        finally:
            os.chdir(previous)
    print("Upstream client and simulated USB loop passed ten bidirectional transfers.")


if __name__ == "__main__":
    if len(sys.argv) != 2 or sys.platform != "linux":
        raise SystemExit("provide the local ARM Linux reference build directory")
    check(Path(sys.argv[1]).resolve())
