"""Build a fixed-scope Windows x64 kit from two previously signed local QA jobs."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED


source = Path(__file__).resolve().parent
bridge = source.parent / "bridge"
provider_sha = "d1f00fb63cb8879252dee67c14a8db9aaa59f00003d1c5d3150de52c2992d00e"
stock_sha = "88380752e712321000166c47a33d18dfadca68acf570a1443d996359b385a4a5"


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


def check_module(path, pub):
    module = path.read_bytes()
    require(4096 < len(module) <= 1 << 20 and module[:4] == b"SCE\0" and
            int.from_bytes(module[128:136], "little") == 0x2f00000000000002 and
            module.count(bytes.fromhex(pub)) == 1, "Unexpected module or publisher")
    return module


def build(args, tmp):
    require(args.public.stat().st_size in (64, 65, 66), "Expected the public hex key")
    pub = args.public.read_text(encoding="ascii").strip()
    require(re.fullmatch(r"[0-9a-f]{64}", pub) and int(pub, 16), "Expected the public hex key")
    stock = args.previous_job is not None
    if stock:
        require(args.usb_provider and args.previous_eboot and not args.link_check_from and
                not args.wifi_first and not args.wifi_diagnostic, "Use the original signed USB kit for migration")
        module = args.module.read_bytes()
        require(sha(module) == stock_sha, "Use the original VitaCompanion 1.13 user module")
    else:
        require(not args.previous_eboot, "Supply the original signed release job")
        module = check_module(args.module, pub)
    usb = args.usb_provider is not None
    require(stock or usb == (b"DAO-USB-01 " in module), "Use the matching USB or Wi-Fi user module")
    require(not (usb and args.link_check_from), "Use drive staging for USB")
    require(bool(args.wifi_first) == bool(args.wifi_diagnostic) and (usb or not args.wifi_first),
            "For USB migration, supply both previous Wi-Fi modules")
    if args.link_check_from:
        require(not args.baseline and not args.update, "Do not include apps with the link checker")
        previous = check_module(args.link_check_from, pub)
        require(previous != module and b"DAO-LINK-02 " in module, "A diagnostic update is required")
        pieces = {}
        pins = f"-X main.priorCompanionSHA={sha(previous)} -X main.companionSHA={sha(module)}"
        flags = ("-tags=lab,linkcheck", "-modfile=lab.mod", "-mod=readonly", "-buildvcs=false", "-trimpath")
        go("test", *flags, "-count=1", "-run=^TestLabCheck", ".")
        # Make the complete checker usable from one EXE. Verify the
        # embedded bytes too, independent of paths used by the toolchain.
        candidate = tmp / "candidate.suprx"
        candidate.write_bytes(module)
        overlay = tmp / "link-overlay.json"
        overlay.write_text(json.dumps({"Replace": {str(bridge / "checked-module.suprx"): str(candidate)}}))
        flags = ("-tags=lab,linkcheck,linkbundle", f"-overlay={overlay}", *flags[1:])
        title = "DAO Trail Link Check"
        windows(tmp, title, flags, pins, (sha(previous), sha(module)), pieces)
        require(pieces[title+".exe"].count(module) == 1, "Missing embedded diagnostic module")
        return finish(args, pieces, "Link-Check.txt")
    require(args.baseline and args.update, "Both signed startup jobs are required")
    a, first = read_job(args.baseline)
    b, second = read_job(args.update)
    pieces = {"baseline.daq": first, "update-test.daq": second,
              ("vitacompanion.suprx" if stock else "trailcompanion.suprx"): module}
    if usb:
        provider = args.usb_provider.read_bytes()
        require(sha(provider) == provider_sha, "Expected the unmodified VitaCompanion 1.13 USB provider")
        if not stock:
            pieces["vitacompanion_kernel.skprx"] = provider
    for name, data in pieces.items():
        (tmp / name).write_bytes(data)
    pins = f"-X main.publisherHex={pub} -X main.baseID={a} -X main.probeID={b}"
    values = [pub, a, b, sha(module)]
    if stock:
        prior = sha(args.previous_eboot.read_bytes())
        pins += f" -X main.vcInitialSelfSHA={prior}"
        values.append(prior)
    else:
        pins += f" -X main.companionSHA={sha(module)}"
    if usb:
        values.append(provider_sha)
    if args.wifi_first:
        old = check_module(args.wifi_first, pub)
        diagnostic = check_module(args.wifi_diagnostic, pub)
        require(b"DAO-LINK-02 " in diagnostic and b"DAO-LINK-02 " not in old and
                b"DAO-USB-01 " not in old and old != diagnostic, "Expected two previous Wi-Fi modules")
        pins += f" -X main.wifiReleaseSHA={sha(old)} -X main.wifiDiagnosticSHA={sha(diagnostic)}"
        values.extend((sha(old), sha(diagnostic)))
    tags = "lab,vcusb" if stock else "lab,labusb" if usb else "lab"
    flags = ("-tags="+tags, "-modfile=lab.mod", "-mod=readonly", "-buildvcs=false", "-trimpath")
    # Use the same Windows verifier on the host, with no network or device.
    env = dict(os.environ, TRAIL_LAB_KIT=str(tmp), CGO_ENABLED="0")
    if stock:
        env.update(TRAIL_LAB_PREVIOUS_JOB=str(args.previous_job.resolve()),
                   TRAIL_LAB_PREVIOUS_DRIVER=str(args.usb_provider.resolve()))
    test_pins = pins.replace("main.", "dao.local/vita/bridge.")
    go("test", *flags, "-count=1", "-run=^TestLabReleaseKit$", "-ldflags", test_pins, ".", env=env)
    if stock:
        windows(tmp, "DAO Trail Offline USB", flags, pins, values, pieces)
        return finish(args, pieces, "Offline-USB.txt")
    windows(tmp, "DAO Trail USB" if usb else "DAO Trail Lab", flags, pins, values, pieces)
    return finish(args, pieces, "USB-Start.txt" if usb else "Start-Here.txt")


def windows(tmp, title, flags, pins, values, pieces):
    exe = tmp / (title + ".exe")
    env = dict(os.environ, CGO_ENABLED="0", GOOS="windows", GOARCH="amd64", GOAMD64="v1")
    go("build", *flags, "-ldflags", "-s -w -H windowsgui " + pins,
       "-o", str(exe), ".", env=env)
    data = exe.read_bytes()
    off = int.from_bytes(data[60:64], "little")
    require(data[:2] == b"MZ" and data[off:off+6] == b"PE\0\0d\x86" and
            all(value.encode("ascii") in data for value in values),
            "Missing Windows x64 engine or release pins")
    pieces[exe.name] = data


def finish(args, pieces, guide):
    pieces[guide] = (source / guide).read_text(encoding="utf-8").replace(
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
    for item in ("public", "module", "monocypher", "output"):
        parser.add_argument("--"+item, type=Path, required=True)
    for item in ("baseline", "update", "link-check-from", "usb-provider", "wifi-first", "wifi-diagnostic",
                 "previous-job", "previous-eboot"):
        parser.add_argument("--"+item, type=Path)
    args = parser.parse_args()
    require(args.output.suffix == ".zip", "Expected a new ZIP file")
    with tempfile.TemporaryDirectory() as temp:
        pieces = build(args, Path(temp).resolve())
    folder = "DAO Trail Link Check/" if args.link_check_from else "DAO Trail Lab/"
    if args.usb_provider:
        folder = "DAO Trail Offline USB/" if args.previous_job else "DAO Trail USB/"
    with ZipFile(args.output, "x") as archive:
        for name, data in sorted(pieces.items()):
            info = ZipInfo(folder+name, date_time=(2025, 1, 1, 0, 0, 0))
            info.compress_type = ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            archive.writestr(info, data)
    with ZipFile(args.output) as archive:
        require(archive.testzip() is None and len(archive.namelist()) == len(pieces), "ZIP error")
        for name, data in pieces.items():
            require(archive.read(folder+name) == data, "ZIP mismatch")
    print(sha(args.output.read_bytes()), args.output.name)


if __name__ == "__main__":
    main()
