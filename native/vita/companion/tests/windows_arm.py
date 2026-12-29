"""Exercise the Windows client and simulated ARM shell together with private local fixtures."""
import argparse
from contextlib import contextmanager
from hashlib import sha256
import os
from pathlib import Path
import select
import subprocess
import time
from zipfile import ZipFile

source = Path(__file__).resolve().parents[1]
bridge = source.parent / "bridge"


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def run(*argv, cwd=None, env=None, timeout=120):
    return subprocess.run(list(map(str, argv)), env=env, cwd=cwd, check=True, timeout=timeout,
                          stdout=subprocess.PIPE, text=True).stdout


def prepare(root, out, *, usb=False, stock=False):
    key = root / "fixtures/debug.seed"
    pub = (root / "fixtures/debug.pub").read_text().strip()
    issuer = root / "trail-release"
    kit = out / "local-kit"
    kit.mkdir()
    samples = [("baseline", "a", "status\nforest-physics\nforest-walk\n"),
               ("update-test", "b", "status\ndenerim-physics\nruins-walk\n"),
               ("new-job", "a", "status\ndenerim-walk\n")]
    jobs, images = [], {}
    for name, variant, commands in samples:
        batch = out / name
        batch.mkdir()
        (batch / "inputs.txt").write_text(commands)
        vpk = root / (variant + "-vita") / "dao-qa.vpk"
        run(issuer, "sign", "-key", key, "-vpk", vpk, "-commands", batch / "inputs.txt",
            "-out", batch, "-ttl", "1h")
        job, = batch.glob("qa-*.daq")
        jobs.append(job)
        if name != "new-job":
            (kit / (name + ".daq")).write_bytes(job.read_bytes())
        with ZipFile(vpk) as package:
            images[variant] = package.read("eboot.bin")
            if name == "baseline":
                title = out / "ux0:app/DAOQA0001"
                (title / "sce_sys").mkdir(parents=True)
                (title / "eboot.bin").write_bytes(images[variant])
                (title / "sce_sys/param.sfo").write_bytes(package.read("sce_sys/param.sfo"))
    require(images["a"] != images["b"], "expected distinct builds")
    module_name = "vitacompanion.suprx" if stock else "trailcompanion.suprx"
    module = (root / "vc-vita" / module_name).read_bytes()
    (kit / module_name).write_bytes(module)
    pins = {"publisherHex": pub, "baseID": jobs[0].stem[3:], "probeID": jobs[1].stem[3:],
            "companionSHA": sha256(module).hexdigest()}
    tags = "lab,labusb" if usb else "lab"
    if stock:
        original = (root / "original/eboot.bin").read_bytes()
        require(original not in images.values(), "use a distinct previous QA program")
        pins["vcInitialSelfSHA"] = sha256(original).hexdigest()
        (out / "ux0:app/DAOQA0001/eboot.bin").write_bytes(original)
        tags = "lab,vcusb"
    flags = ["-modfile=lab.mod", f"-tags={tags}", "-mod=readonly", "-trimpath", "-buildvcs=false"]
    ld = " ".join(f"-X dao.local/vita/bridge.{k}={v}" for k, v in pins.items())
    run("go", "test", "-c", *flags, "-ldflags", ld, "-o", out / "worker.exe", ".", cwd=bridge,
        env=dict(os.environ, GOOS="windows", GOARCH="amd64", CGO_ENABLED="0"))
    run("go", "build", *flags, "-o", out / "results", ".", cwd=bridge)
    return jobs, images, pub


@contextmanager
def background(args, cwd, **kwargs):
    with subprocess.Popen(args, cwd=cwd, **kwargs) as child:
        try:
            yield child
        finally:
            if child.poll() is None:
                child.terminate()
                try:
                    child.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    child.kill()
                    child.wait()


def wait(condition, children, seconds):
    deadline = time.monotonic() + seconds
    while not condition():
        require(time.monotonic() < deadline, "timed out waiting for the local test")
        require(all(c.poll() is None for c in children), "local test stopped early")
        time.sleep(0.05)


def loop(root, out, packs, jobs, images, pub, children):
    mailbox = out / "ux0:data/dao-trail-qa"
    mount = out / "mount"
    launches = 0
    for n, (job, variant, expected) in enumerate(zip(jobs, ["a", "b", "a"], [3, 3, 2])):
        if n == 2:
            # Both sides of each rclone operation are absolute local paths.
            run("rclone", "--config", os.devnull, "copyto", job, mount / job.name)
        done = mount / (job.stem + "-summary.json")
        for _ in range(expected):
            wait(lambda: (out / "launch").exists() or done.exists(), children, 45)
            require(not done.exists(), "unexpected early completion")
            require((out / "in-use").exists(), "missing busy marker")
            require((out / "ux0:app/DAOQA0001/eboot.bin").read_bytes() == images[variant],
                    "wrong executable bytes")
            if launches == 0:
                # Complete the first test while its result cannot be collected.
                (out / "first-launch").touch()
                (out / "wifi-off").touch()
                wait(lambda: " WIFI " in (mailbox / "link-state.txt").read_text(), children, 5)
            # Only run the local, precompiled host fixture for the expected
            # variant. Never execute the file received by the simulated device.
            run(root / (variant + "-host/dao_area_host"), packs, "--qa", mailbox, cwd=out)
            require((mailbox / "done.txt").exists(), "missing test completion")
            (out / "launch").unlink()
            (out / "in-use").unlink()
            if launches == 0:
                wait(lambda: (out / "observed-interruption").exists(), children, 20)
                (out / "wifi-off").unlink()
                print("Resumed after the first test completed offline.", flush=True)
            launches += 1
        wait(done.exists, children, 30)
        wait(lambda: not any((out / "profile/out").iterdir()), children, 15)
        require(not (out / "launch").exists(), "duplicate launch")
        print(f"Windows completed local batch {n+1} with {expected} launches", flush=True)
    reports = out / "verified-copy"
    run("rclone", "--config", os.devnull, "copy", mount, reports)
    common = ["-pub", pub, "-platform", "host", "-reports", reports]
    verifier = out / "results"
    run(verifier, "setup", "-baseline", jobs[0], "-update", jobs[1], *common)
    run(verifier, "-job", jobs[2], "-id", jobs[2].stem[3:], *common)
    require(launches == 8, "unexpected launch count")
    (out / "verified-results").touch()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True, help="fresh --arm-shell rehearsal output")
    parser.add_argument("--packs", type=Path, required=True, help="private local area packs")
    parser.add_argument("--out", type=Path, required=True, help="new private directory outside git")
    parser.add_argument("--wine", type=Path, required=True, help="Wine executable")
    opt = parser.parse_args()
    root, packs, out = opt.root.resolve(), opt.packs.resolve(), opt.out.resolve()
    if not (root / "shell/trailcompanion").is_file() or not (root / "fixtures/debug.seed").is_file():
        parser.error("start with a local rehearsal made with --arm-shell and a disposable key")
    if out.exists() or any((p / ".git/HEAD").is_file() or (p / ".git").is_file() for p in out.parents):
        parser.error("choose a new private output path outside source control")
    if not os.environ.get("WINEPREFIX"):
        parser.error("set WINEPREFIX to an isolated test profile")
    os.umask(0o077)
    out.mkdir(parents=True)
    jobs, images, pub = prepare(root, out)
    mailbox = out / "ux0:data/dao-trail-qa"
    mailbox.mkdir(parents=True)
    # The simulated service checks file sizes only. The actual host QA
    # application receives real, private data from the --packs directory.
    for name in ("forest", "ruins", "denerim"):
        for suffix in ("dav", "bin"):
            require((packs / f"{name}.{suffix}").stat().st_size > 16, "missing area file")
    (out / "ux0:data/dao-area").symlink_to(packs, target_is_directory=True)
    (out / "loopback-only").write_text("DAO Trail local test\n")
    (mailbox / "pair.bin").write_bytes(bytes(32))
    with background([root / "vc-host/trailcompanion"], out, stdout=subprocess.PIPE, text=True) as arm:
        require(select.select([arm.stdout], [], [], 15)[0], "ARM listener did not start")
        port = int(arm.stdout.readline().strip())
        require(1024 <= port <= 65535, "expected an ephemeral loopback port")
        (out / "wifi-off").touch()
        note = mailbox / "link-state.txt"
        wait(lambda: note.is_file() and " WIFI " in note.read_text(), [arm], 5)
        env = dict(os.environ, TRAIL_LAB_WINDOWS_FIXTURE="Z:" + str(out).replace("/", "\\"),
                   TRAIL_LAB_WINDOWS_ENDPOINT=f"127.0.0.1:{port}")
        env.pop("TRAIL_LAB_KIT", None)
        with background([opt.wine.resolve(), out / "worker.exe", "-test.v", "-test.timeout=4m",
                         "-test.run=^TestLabWindowsPolling$"], out, env=env) as worker:
            children = [worker, arm]
            wait(lambda: (out / "observed-refusal").exists(), children, 35)
            require((out / "test-key.bin").stat().st_size == 32, "missing local test pairing")
            (mailbox / "pair.bin").write_bytes((out / "test-key.bin").read_bytes())
            (out / "wifi-off").unlink()
            print("Observed refusal. Restored simulated Wi-Fi without restarting the worker.", flush=True)
            loop(root, out, packs, jobs, images, pub, children)
            require(worker.wait(timeout=15) == 0, "the Windows worker failed")
        (out / "stop-worker").touch()
        require(arm.wait(timeout=8) == 0, "the ARM test services did not stop")
    print("Simulation passed. Keep the disposable fixtures private.")


if __name__ == "__main__":
    main()
