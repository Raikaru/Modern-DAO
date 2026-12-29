"""Build a fixed-scope Windows x64 kit from two previously signed local QA jobs."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import re
import subprocess
import tempfile
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED


source = Path(__file__).resolve().parent
bridge = source.parent / "bridge"


def require(ok, message):
    if not ok:
        raise ValueError(message)


def sha(data):
    return sha256(data).hexdigest()


def go(*args, env=None):
    completed = subprocess.run(["go", *args], cwd=bridge, env=env,
                               stdout=subprocess.PIPE, text=True)
    if completed.returncode:
        raise RuntimeError(completed.stdout.strip() or f"Go {args[0]} failed")
    return completed.stdout.strip()


def read_job(path):
    match = re.fullmatch(r"qa-([a-f0-9]{32})\.daq", path.name)
    require(match and path.is_file() and path.stat().st_size <= 8 << 20, "Expected a signed job")
    return match.group(1), path.read_bytes()


def build(args, tmp):
    require(args.public.stat().st_size in (64, 65, 66), "Expected the public hex key")
    pub = args.public.read_text(encoding="ascii").strip()
    require(re.fullmatch(r"[0-9a-f]{64}", pub) and int(pub, 16), "Expected the public hex key")
    a, first = read_job(args.baseline)
    b, second = read_job(args.update)
    module = args.module.read_bytes()
    require(4096 < len(module) <= 1 << 20 and module[:4] == b"SCE\0" and
            int.from_bytes(module[128:136], "little") == 0x2f00000000000002 and
            module.count(bytes.fromhex(pub)) == 1, "Unexpected module or publisher")
    pieces = {"baseline.daq": first, "update-test.daq": second, "trailcompanion.suprx": module}
    for name, data in pieces.items():
        (tmp / name).write_bytes(data)
    pins = (f"-X main.publisherHex={pub} -X main.baseID={a} -X main.probeID={b} "
            f"-X main.companionSHA={sha(module)}")
    flags = ("-tags=lab", "-modfile=lab.mod", "-mod=readonly", "-buildvcs=false", "-trimpath")
    # Use the same Windows verifier on the host, with no network or device.
    env = dict(os.environ, TRAIL_LAB_KIT=str(tmp), CGO_ENABLED="0")
    test_pins = pins.replace("main.", "dao.local/vita/bridge.")
    go("test", *flags, "-count=1", "-run=^TestLabReleaseKit$", "-ldflags", test_pins, ".", env=env)
    exe = tmp / "DAO Trail Lab.exe"
    env.update(GOOS="windows", GOARCH="amd64", GOAMD64="v1")
    go("build", *flags, "-ldflags", "-s -w -H windowsgui " + pins,
       "-o", str(exe), ".", env=env)
    data = exe.read_bytes()
    off = int.from_bytes(data[60:64], "little")
    require(data[:2] == b"MZ" and data[off:off+6] == b"PE\0\0d\x86" and
            all(value.encode("ascii") in data for value in (pub, a, b, sha(module))),
            "Missing Windows x64 engine or release pins")
    pieces[exe.name] = data
    pieces["Start-Here.txt"] = (source / "Start-Here.txt").read_text(encoding="utf-8").replace(
        "\n", "\r\n").encode("utf-8")
    licenses = {
        "Go.txt": Path(go("env", "GOROOT")) / "LICENSE",
        "Monocypher.txt": args.monocypher / "LICENCE.md",
        "VitaCompanion.txt": source / "VitaCompanion-LICENSE",
    }
    for dep in ("crypto", "sys"):
        root = go("list", "-modfile=lab.mod", "-mod=readonly", "-m", "-f", "{{.Dir}}",
                  f"golang.org/x/{dep}")
        require(root, f"Go dependency {dep} missing")
        licenses[f"Go-x-{dep}.txt"] = Path(root) / "LICENSE"
    for name in ("gcc-gpl", "gcc-exception", "vita-headers"):
        licenses[name+".txt"] = source.parent / "licenses" / (name+".txt")
    for name, path in licenses.items():
        pieces["Notices/"+name] = path.read_bytes()
    pieces["Checksums.txt"] = "".join(
        f"{sha(data)}  {name}\r\n" for name, data in sorted(pieces.items())).encode("ascii")
    return pieces


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for item in ("public", "baseline", "update", "module", "monocypher", "output"):
        parser.add_argument("--"+item, type=Path, required=True)
    args = parser.parse_args()
    require(args.output.suffix == ".zip", "Expected a new ZIP file")
    with tempfile.TemporaryDirectory() as temp:
        pieces = build(args, Path(temp).resolve())
    with ZipFile(args.output, "x") as archive:
        for name, data in sorted(pieces.items()):
            info = ZipInfo("DAO Trail Lab/"+name, date_time=(2025, 1, 1, 0, 0, 0))
            info.compress_type = ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            archive.writestr(info, data)
    with ZipFile(args.output) as archive:
        require(archive.testzip() is None and len(archive.namelist()) == len(pieces), "ZIP error")
        for name, data in pieces.items():
            require(archive.read("DAO Trail Lab/"+name) == data, "ZIP mismatch")
    print(sha(args.output.read_bytes()), args.output.name)


if __name__ == "__main__":
    main()
