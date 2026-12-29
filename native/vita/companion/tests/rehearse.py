"""Rehearse the paired or stock USB workflow with a disposable publisher on Linux."""
import argparse
from hashlib import sha256
from pathlib import Path
import os
import secrets
import shlex
import shutil
import subprocess
import sys


source = Path(__file__).resolve().parents[1]
area, bridge = source.parent / "area", source.parent / "bridge"


def run(*args, cwd=None, env=None, **options):
    return subprocess.run([str(a) for a in args], cwd=cwd, env=env, check=True, **options)


def cmake(config, build, options):
    run("cmake", "-S", config, "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", *options)
    run("cmake", "--build", build, "--parallel", "4")


def shell_adapter(opt, root, companion):
    # Use actual Vita SDK declarations against simulated ARM Linux services.
    # Only this local test launcher can invoke QEMU. Never launch an inbox file.
    build = root / "shell"
    cmake(source, build, companion + ["-DTRAIL_ARM_SHELL_TEST=ON",
                                     f"-DCMAKE_TOOLCHAIN_FILE={opt.arm_shell.resolve()}"])
    command = [opt.qemu, "-cpu", "cortex-a9", "-L", opt.arm_runtime.resolve(),
               build / "trailcompanion"]
    launcher = root / "vc-host" / "trailcompanion"
    launcher.parent.mkdir()
    launcher.write_text("#!/bin/sh\nexec " + shlex.join(list(map(str, command))) + "\n")
    launcher.chmod(0o700)


def stock_adapter(opt, root):
    test = source / "tests/stock"
    build = root / "harness"
    cmake(test, build, [f"-DTRAIL_STOCK_TREE={opt.stock_tree.resolve()}",
                        f"-DCMAKE_TOOLCHAIN_FILE={opt.arm_shell.resolve()}"])
    cmd = [opt.qemu, "-cpu", "cortex-a9", "-L", opt.arm_runtime.resolve(), build/"reference"]
    launcher = build / "start"
    launcher.write_text("#!/bin/sh\nexec " + shlex.join(list(map(str, cmd))) + "\n")
    launcher.chmod(0o700)
    run(sys.executable, "-B", test/"check_reference.py", build)
    if opt.stock_module:
        module = opt.stock_module.read_bytes()
        if sha256(module).hexdigest() != "88380752e712321000166c47a33d18dfadca68acf570a1443d996359b385a4a5":
            raise ValueError("use the official VitaCompanion 1.13 user module")
        (root/"vc-vita").mkdir()
        (root/"vc-vita/vitacompanion.suprx").write_bytes(module)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--box3d", type=Path, required=True)
    p.add_argument("--monocypher", type=Path, help="required for the paired modules")
    p.add_argument("--packs", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True, help="new private directory outside git")
    p.add_argument("--long", action="store_true", help="include two real-time host walks")
    p.add_argument("--rclone", action="store_true", help="round trip using only local directories")
    p.add_argument("--arm-shell", type=Path, help="ARMv7 Linux CMake toolchain for simulated Vita services")
    p.add_argument("--arm-runtime", type=Path, help="ARM Linux prefix with lib/ld-linux-armhf.so.3")
    p.add_argument("--qemu", default="qemu-arm", help="QEMU user-mode command for --arm-shell")
    p.add_argument("--usb", action="store_true", help="use the USB user module and simulated serial pipes with --arm-shell")
    p.add_argument("--stock-tree", type=Path, help="local VitaCompanion 1.13 tree for a stock USB rehearsal")
    p.add_argument("--stock-module", type=Path, help="also prepare the optional Windows stock USB fixture")
    opt = p.parse_args()
    if sys.platform != "linux" or "VITASDK" not in os.environ:
        p.error("set VITASDK on a Linux development PC")
    if (opt.stock_tree and opt.usb) or (opt.stock_module and not opt.stock_tree):
        p.error("choose one USB protocol, and use --stock-module only with --stock-tree")
    if not opt.stock_tree and not opt.monocypher:
        p.error("provide --monocypher to build a paired module")
    if (opt.usb or opt.stock_tree) and not opt.arm_shell:
        p.error("USB testing requires the ARM test services")
    if opt.arm_shell or opt.arm_runtime:
        if not (opt.arm_shell and opt.arm_shell.is_file() and opt.arm_runtime and
                (opt.arm_runtime / "lib/ld-linux-armhf.so.3").is_file() and shutil.which(opt.qemu)):
            p.error("the ARM shell needs a toolchain, a Linux runtime and qemu-arm")
        opt.qemu = shutil.which(opt.qemu)
    toolchain = Path(os.environ["VITASDK"]).resolve() / "share/vita.toolchain.cmake"
    root = opt.out.resolve()
    if not toolchain.is_file() or root.exists():
        p.error("check the toolchain and choose a new empty output path")
    if any((d / ".git/HEAD").is_file() or (d / ".git").is_file() for d in root.parents):
        p.error("keep private fixtures outside repositories")
    os.umask(0o077)
    fixtures = root / "fixtures"
    fixtures.mkdir(parents=True)
    issuer = root / "trail-release"
    run("go", "build", "-trimpath", "-buildvcs=false", "-o", issuer, "./cmd/trail-release", cwd=bridge)
    with (fixtures/"debug.pub").open("xb") as public:
        run(issuer, "keygen", "-key", fixtures/"debug.seed", cwd=root, stdout=public)
    pub = (fixtures/"debug.pub").read_text(encoding="ascii").strip()
    vita = [f"-DCMAKE_TOOLCHAIN_FILE={toolchain}"]
    if opt.stock_tree:
        stock_adapter(opt, root)
        if opt.stock_module:
            cmake(area, root/"original", vita + [f"-DDAO_BOX3D_ROOT={opt.box3d.resolve()}",
                  f"-DDAO_AREA_QA_BUILD={secrets.token_hex(16)}"])
    else:
        companion = [f"-DMONOCYPHER_ROOT={opt.monocypher.resolve()}", f"-DTRAIL_PUBLISHER={pub}"]
        if opt.usb:
            companion.append("-DTRAIL_USB=ON")
        if opt.arm_shell:
            shell_adapter(opt, root, companion)
        else:
            cmake(source, root/"vc-host", companion)
        cmake(source, root/"vc-vita", companion+vita)
    for variant, pool in [("a", 8), ("b", 4)]:
        options = [f"-DDAO_BOX3D_ROOT={opt.box3d.resolve()}",
                   f"-DDAO_AREA_TEXTURE_MIB={pool}", f"-DDAO_AREA_QA_BUILD={secrets.token_hex(16)}"]
        if opt.stock_tree:
            options.append("-DDAO_AREA_QA_VCUSB=ON")
        cmake(area, root/(variant+"-vita"), options+vita)
        host = root/(variant+"-host")
        cmake(area, host, options+[f"-DDAO_AREA_PACKS={opt.packs.resolve()}",
                                   "-DDAO_AREA_SIMD_TESTS=ON", "-DDAO_AREA_SKINNING_TESTS=ON"])
        run("ctest", "--test-dir", host, "--output-on-failure", "--parallel", "2")
    env = dict(os.environ, TRAIL_LAB_FIXTURES=str(root), TRAIL_LAB_PACKS=str(opt.packs.resolve()),
               TRAIL_LAB_ARM_SHELL=str(int(bool(opt.arm_shell) and not opt.usb and not opt.stock_tree)),
               TRAIL_LAB_STOCK=str(int(bool(opt.stock_tree))),
               TRAIL_LAB_USB=str(int(opt.usb)),
               TRAIL_LAB_RCLONE=str(int(opt.rclone)), TRAIL_LAB_LONG=str(int(opt.long)),
               DAO_QA_TEST_VPK=str(root/"a-vita/dao-qa.vpk"))
    env.pop("TRAIL_LAB_KIT", None)
    env.pop("TRAIL_LAB_ACCEPTANCE", None)
    variant = "lab,vcusb" if opt.stock_tree else "lab,labusb" if opt.usb else "lab,linkcheck"
    flags = [f"-tags={variant}", "-modfile=lab.mod", "-mod=readonly"]
    filters = []
    if opt.stock_tree:
        # A few older loopback tests use private details of the paired wire format.
        filters = ["-run=^Test(Stock.*|CardConfig.*|Loopback(CrashRecovery|QueueValidation|SetupEvidence|Rclone|Acceptance|Unattended))$"]
        run("go", "test", "-count=1", *flags, "./...", cwd=bridge, env=dict(env, TRAIL_LAB_FIXTURES=""))
    run("go", "test", "-count=1", "-timeout=12m", "-v", *filters, *flags, "./...", cwd=bridge, env=env)
    run("go", "vet", *flags, "./...", cwd=bridge, env=env)
    env.update(GOOS="windows", GOARCH="amd64", CGO_ENABLED="0")
    run("go", "vet", *flags, "./...", cwd=bridge, env=env)
    run("go", "test", "-c", *flags, "-o", root/"windows-checks.exe", ".", cwd=bridge, env=env)
    run("go", "vet", "-tags=lab", "-modfile=lab.mod", "-mod=readonly", "./...", cwd=bridge, env=env)
    print("Local rehearsal passed. Discard this directory after testing. Never deploy the test key.")


if __name__ == "__main__":
    main()
