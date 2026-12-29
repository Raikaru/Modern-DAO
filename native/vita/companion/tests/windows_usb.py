"""Rehearse DAO USB with an isolated Wine COM71 pseudo-terminal and ARM Linux pipes."""
import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import pty
import select
import subprocess
import threading
import time
import tty

from windows_arm import background, prepare, require, run, wait


def send_all(fd, data):
    while data:
        count = os.write(fd, data)
        require(count > 0, "short simulated cable write")
        data = data[count:]


@contextmanager
def usb_cable(out, arm):
    # This never maps a physical device. Require a new name in a private
    # Wine prefix and verify the target before launching the test client.
    com = Path(os.environ["WINEPREFIX"]).resolve() / "dosdevices" / "com71"
    require(com.parent.is_dir() and not os.path.lexists(com), "choose an isolated Wine prefix")
    master, slave = pty.openpty()
    target = os.ttyname(slave)
    require(target.startswith("/dev/pts/") and target[9:].isdecimal(), "expected local pseudo-terminal")
    timer = threading.Event()
    problems = []
    counts = [0, 0]
    unplug = threading.Event()
    dropped = threading.Event()

    def forward():
        try:
            while not timer.is_set():
                for fd in select.select([master, arm.stdout.fileno()], [], [], 0.1)[0]:
                    data = os.read(fd, 8192)
                    if not data:
                        return
                    if fd == master:
                        counts[0] += len(data)
                        send_all(arm.stdin.fileno(), data)
                    elif unplug.is_set():
                        # Drop the response once after the first launch.
                        # No network socket is involved in either direction.
                        dropped.set()
                    else:
                        counts[1] += len(data)
                        send_all(master, data)
        except Exception as exc:
            problems.append(exc)

    worker = threading.Thread(target=forward, daemon=True)
    try:
        tty.setraw(slave)
        com.symlink_to(target)
        require(com.resolve() == Path(target), "unexpected test mapping")
        worker.start()
        yield unplug, dropped
        require(not problems and all(counts) and counts[0] % 512 == 0, "incomplete serial transfer")
        print(f"Serial simulation transferred {counts[0]} outbound and {counts[1]} inbound bytes.", flush=True)
    finally:
        timer.set()
        if worker.is_alive():
            worker.join(timeout=3)
        if com.is_symlink() and os.readlink(com) == target:
            com.unlink()
        os.close(slave)
        os.close(master)


def exercise(root, out, packs, jobs, images, pub, children, cable, lengths, *, stock=False):
    mailbox = out / "ux0:data/dao-trail-qa"
    mount = out / "mount"
    first = jobs[0].stem
    unplug, dropped = cable
    wait(lambda: (out/"observed-absence").exists(), children, 35)
    transport = "vcusb" if stock else "usb"
    receipt = mount / f"{first}-{transport}-waiting-device.json"
    wait(receipt.exists, children, 10)
    pending = json.loads(receipt.read_text())
    expected = dict(platform="host", step="waiting", reason="device", transport=transport)
    if stock:
        expected["card_config"] = "absent"
    require(pending == expected, "unexpected pending receipt")
    area = json.loads((mount / (first + "-usb-area-checked.json")).read_text())
    require(area == dict(platform="host", step="area-checked", transport="usb"),
            "missing area check from the prepared test profile")
    require(not (mount/(first+"-linked.json")).exists(), "absence counted as a paired link")
    label = (out/"test-label.bin").read_bytes()
    if stock:
        (mailbox/"vitacompanion_usb.txt").write_bytes(label)
        (out/"drop-launch-reply").touch()
    else:
        (mailbox/"pair.bin").write_bytes(label)
        (mailbox/"usb-enabled.txt").write_bytes(b"DAO Trail USB 1\n")
        wait(lambda: (out/"usb-started").exists(), children, 6)
    run("rclone", "--config", os.devnull, "copyto", jobs[2], mount/jobs[2].name)
    (out/"port-attached").touch()
    print("Admitted simulated USB serial port with signed follow-up waiting.", flush=True)
    launches = 0
    for n, (job, variant, count) in enumerate(zip(jobs, ["a","b","a"], lengths)):
        summary = mount/(job.stem+"-summary.json")
        for _ in range(count):
            wait(lambda: (out/"launch").exists() or summary.exists(), children, 145)
            require(not summary.exists() and (out/"in-use").exists(), "unexpected launch")
            require((out/"ux0:app/DAOQA0001/eboot.bin").read_bytes() == images[variant],
                    "unexpected installed build")
            if not launches and not stock:
                # The simulated shell committed the first launch. Its next
                # serial reply will not reach the Windows worker.
                unplug.set()
            run(root/(variant+"-host/dao_area_host"), packs, "--qa", mailbox, cwd=out, timeout=180)
            require((mailbox/"done.txt").exists(), "app returned no receipt")
            (out/"launch").unlink()
            (out/"in-use").unlink()
            if not launches:
                def interrupted():
                    lost = not (out/"drop-launch-reply").exists() if stock else dropped.is_set()
                    return lost and (out/"observed-interruption").exists()
                wait(interrupted, children, 32)
                unplug.clear()
                print("Dropped a reply and let the worker reopen the simulated cable.", flush=True)
            launches += 1
        wait(summary.exists, children, 60)
        wait(lambda: not any((out/"profile/out").iterdir()), children, 15)
        require(not (out/"launch").exists(), "duplicated test after reconnect")
        print(f"USB batch {n+1} completed {count} launches.", flush=True)
    reports = out/"verified-copy"
    run("rclone", "--config", os.devnull, "copy", mount, reports)
    common = ["-pub", pub, "-platform", "host", "-reports", reports]
    verifier = out/"results"
    run(verifier, "setup", "-"+transport, "-baseline", jobs[0], "-update", jobs[1], *common)
    run(verifier, "-job", jobs[2], "-id", jobs[2].stem[3:], "-plans", out/"plans", *common)
    require(launches == sum(lengths), "unexpected launch count")
    link = reports/(first+("-linked.json" if stock else "-usb-linked.json"))
    require(json.loads(link.read_text())["transport"] == transport,
            "missing USB contact receipt")
    if stock:
        require(not (reports/(first+"-usb-linked.json")).exists(), "false pairing claim")
        require(not (mailbox/"pair.bin").exists(), "unexpected key")
    (out/"verified-results").touch()


def run_session(root, out, packs, wine, prepared, lengths, *, stock=False):
    jobs, images, pub = prepared
    mailbox = out / "ux0:data/dao-trail-qa"
    mailbox.mkdir(parents=True)
    (out/"ux0:data/dao-area").symlink_to(packs, target_is_directory=True)
    (out/"loopback-only").write_text("DAO Trail isolated USB test\n")
    server = root / ("harness/start" if stock else "vc-host/trailcompanion")
    with background([server], out, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as arm:
        with usb_cable(out, arm) as cable:
            env = dict(os.environ, TRAIL_LAB_WINDOWS_USB="Z:"+str(out).replace("/", "\\"),
                       TRAIL_LAB_WINE_PTY="simulated COM71")
            with background([wine, out/"worker.exe", "-test.v", "-test.timeout=8m",
                             "-test.run=^TestLabWindowsUSB$"], out, env=env) as worker:
                exercise(root, out, packs, jobs, images, pub, [worker,arm], cable, lengths, stock=stock)
                require(worker.wait(timeout=15) == 0, "test worker failed")
        (out/"stop-worker").touch()
        require(arm.wait(timeout=8)==0 and not (out/"usb-started").exists(), "release on shutdown")
    print("Windows and ARM USB simulation passed. No real driver or device was tested.")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stock", action="store_true", help="use an isolated stock 1.13 USB fixture")
    for arg in ("root","packs","wine","out"):
        parser.add_argument("--"+arg,type=Path,required=True)
    opt=parser.parse_args()
    root,out,packs=opt.root.resolve(),opt.out.resolve(),opt.packs.resolve()
    require(os.environ.get("WINEPREFIX"), "set an isolated Wine prefix")
    require(not out.exists() and not any((p/".git").is_file() or (p/".git/HEAD").is_file() for p in out.parents),
            "use a new private output outside git")
    require((root/"fixtures/debug.seed").is_file(), "use disposable fixtures")
    if opt.stock:
        require((root/"harness/start").is_file(), "use the simulated stock USB fixture")
    else:
        require((root/"shell/trailcompanion").is_file()
                and (root/"shell/CMakeCache.txt").read_text().find("TRAIL_USB:BOOL=ON") >= 0,
                "use a local USB rehearsal")
    os.umask(0o077)
    out.mkdir(parents=True)
    run_session(root, out, packs, opt.wine.resolve(), prepare(root, out, usb=True, stock=opt.stock),
                [3, 3, 2], stock=opt.stock)


if __name__ == "__main__":
    main()
