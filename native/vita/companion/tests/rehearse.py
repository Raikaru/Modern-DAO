"""Rehearse the paired workflow with a disposable publisher on Linux."""
import argparse
from pathlib import Path
import os
import secrets
import subprocess
import sys


source = Path(__file__).resolve().parents[1]
area, bridge = source.parent / "area", source.parent / "bridge"


def run(*args, cwd=None, env=None, **options):
    return subprocess.run([str(a) for a in args], cwd=cwd, env=env, check=True, **options)


def cmake(config, build, options):
    run("cmake", "-S", config, "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", *options)
    run("cmake", "--build", build, "--parallel", "4")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--box3d", type=Path, required=True)
    p.add_argument("--monocypher", type=Path, required=True)
    p.add_argument("--packs", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True, help="new private directory outside git")
    p.add_argument("--long", action="store_true", help="include two real-time host walks")
    p.add_argument("--rclone", action="store_true", help="round trip using only local directories")
    opt = p.parse_args()
    if sys.platform != "linux" or "VITASDK" not in os.environ:
        p.error("set VITASDK on a Linux development PC")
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
    companion = [f"-DMONOCYPHER_ROOT={opt.monocypher.resolve()}", f"-DTRAIL_PUBLISHER={pub}"]
    vita = [f"-DCMAKE_TOOLCHAIN_FILE={toolchain}"]
    cmake(source, root/"vc-host", companion)
    cmake(source, root/"vc-vita", companion+vita)
    for variant, pool in [("a", 8), ("b", 4)]:
        options = [f"-DDAO_BOX3D_ROOT={opt.box3d.resolve()}",
                   f"-DDAO_AREA_TEXTURE_MIB={pool}", f"-DDAO_AREA_QA_BUILD={secrets.token_hex(16)}"]
        cmake(area, root/(variant+"-vita"), options+vita)
        host = root/(variant+"-host")
        cmake(area, host, options+[f"-DDAO_AREA_PACKS={opt.packs.resolve()}",
                                   "-DDAO_AREA_SIMD_TESTS=ON", "-DDAO_AREA_SKINNING_TESTS=ON"])
        run("ctest", "--test-dir", host, "--output-on-failure", "--parallel", "2")
    env = dict(os.environ, TRAIL_LAB_FIXTURES=str(root), TRAIL_LAB_PACKS=str(opt.packs.resolve()),
               TRAIL_LAB_RCLONE=str(int(opt.rclone)), TRAIL_LAB_LONG=str(int(opt.long)),
               DAO_QA_TEST_VPK=str(root/"a-vita/dao-qa.vpk"))
    env.pop("TRAIL_LAB_KIT", None)
    flags = ["-tags=lab", "-modfile=lab.mod", "-mod=readonly"]
    run("go", "test", "-count=1", "-timeout=10m", "-v", *flags, "./...", cwd=bridge, env=env)
    run("go", "vet", *flags, "./...", cwd=bridge, env=env)
    env.update(GOOS="windows", GOARCH="amd64", CGO_ENABLED="0")
    run("go", "vet", *flags, "./...", cwd=bridge, env=env)
    run("go", "test", "-c", *flags, "-o", root/"windows-checks.exe", ".", cwd=bridge, env=env)
    print("Local rehearsal passed. Discard this directory after testing. Never deploy the test key.")


if __name__ == "__main__":
    main()
