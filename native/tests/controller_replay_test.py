"""Exercise a controller replay executable on a generated area and recording."""

import csv
from pathlib import Path
from struct import pack
import subprocess
import sys
import tempfile


def floor(path):
    """One group-5, mask-0x20 box with its top at Z=0, in PC area format."""
    def node(tag, body=b""):
        return pack("<4I", 0xABCDEF, tag, 16 + len(body), 0x1234567) + body

    def pose(z):
        return pack("<16f", 1,0,0,0, 0,1,0,0, 0,0,1,z, 0,0,0,1)

    # StaticPhysicsStream.h describes the NXU 103 record tree.
    empty_names = bytes(8)
    scene_name = pack("<I6sI", 5, b"floor\0", 0)
    mask = node(17, pack("<4I", 32, 0, 0, 0))
    common = node(32, empty_names + pose(-.5) + pack("<IIIfff", 0, 5, 0, 1, -1, -1) + mask + bytes(4))
    box = node(33, pack("<3f", 10, 10, .5) + common)
    actor = node(42, pack("<II4s", 0, 3, b"0,0\0") + bytes(8) + pose(0) + bytes(14) + box + bytes(8))
    scene = node(102, scene_name + bytes(28) + mask*2 + bytes(48) + node(19, bytes(20)) + bytes(92) + actor)
    version = pack("<II", 283, 103)
    collection = node(106, scene_name + version + node(105, bytes(12)) + scene)
    payload = b"NXUSTREAM\0\0" + version + node(0, collection) + node(108)
    size = len(payload)
    path.write_bytes(pack("<II", size + 44, size) + payload + pack("<I16xI12x", 1, 1))


def samples(tag):
    # Centers start 1.25 above the floor. The capsule's lower hemisphere
    # center is .5 below its origin, the box's lower face is .5 below it.
    base = dict(ns=1, scene=1, area=tag, controller=1, provider="box3d", kind=0,
                x=0, y=0, z=1.25, radius=.25, height=1, extentX=0, extentY=0, extentZ=0,
                up=2, skin=.125, step=.5, slope=.5, dx=.5, dy=0, dz=-2,
                groups=32, hasMask=1, mask=32, minDistance=.001, sharpness=1,
                endX=.5, endY=0, endZ=.875, flags=4, dynamicHit=0, controllerHit=0)
    box = dict(base, ns=2, controller=2, provider="physx", kind=1, radius=0, height=0,
               extentX=.25, extentY=.25, extentZ=.5, endZ=.625)
    return [
        base, box,
        dict(base, ns=3, step=0, dynamicHit=1),
        dict(box, ns=4, sharpness=-1, endX=0, endZ=1.25, controllerHit=1),
        dict(base, ns=5, groups=16, endZ=-.75, flags=0),
        dict(box, ns=6, mask=0, endZ=-.75, flags=0),
        dict(base, ns=7, hasMask=0, mask=0, groups=0, endZ=-.75, flags=0),
        dict(base, ns=8, scene=2, dx=.0001, endX=0),
        dict(base, ns=9, area=0),
    ]


def require(test, message):
    if not test:
        raise RuntimeError(message)


def check(executable, directory):
    area = directory / "floor.bin"
    log = directory / "moves.csv"
    report = directory / "details.csv"
    floor(area)
    tag = subprocess.check_output([executable, "--area-id", area], text=True).strip()
    fingerprint = 14695981039346656037
    for byte in area.read_bytes():
        fingerprint = ((fingerprint ^ byte) * 1099511628211) % (1 << 64)
    require(tag == str(fingerprint), "area fingerprint mismatch")
    rows = samples(tag)

    def replay(records, *selection, reject=False, ending="\n"):
        with log.open("w", newline="") as output:
            writer = csv.DictWriter(output, fieldnames=rows[0], lineterminator=ending)
            writer.writeheader()
            writer.writerows(records)
        run = subprocess.run([executable, area, log, report, *selection], capture_output=True, text=True)
        if reject:
            require(run.returncode == 1, "invalid recording or selection accepted")
            return
        require(run.returncode == 0, run.stderr)
        with report.open(newline="") as details:
            return run.stdout, list(csv.DictReader(details))

    summary, first = replay(rows)
    require("other_area=1" in summary and "subset=no_reported_moving_hit n=6 " in summary, summary)
    require(len(first) == 8, summary)
    for result in first:
        for backend in ("box", "ref") if "refFlags" in result else ("box",):
            require(result[backend + "Flags"] == result["flags"], f"flag mismatch {result}")
            require(float(result[backend + "Error"]) < .0001, f"endpoint mismatch {result}")
    _, reverse = replay(reversed(rows), ending="\r\n")
    require(reverse == first[::-1], "one input affected a later call")
    _, subset = replay(rows, "--scene", "1", "--controller", "1", "--from-ns", "3", "--until-ns", "7")
    require([row["ns"] for row in subset] == ["3", "5"], "selection or time boundary")
    replay(rows, "--scene", "99", reject=True)
    for field, value in (("x", "nan"), ("dz", "inf"), ("height", -1), ("minDistance", -.01),
                         ("flags", 8), ("mask", 2**32), ("endZ", "")):
        replay([dict(rows[0], **{field: value})], reject=True)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(f"Usage: {sys.argv[0]} REPLAY_EXECUTABLE")
    with tempfile.TemporaryDirectory() as tmp:
        check(Path(sys.argv[1]).resolve(), Path(tmp))
    print("Controller replay checks passed")
