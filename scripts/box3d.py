"""Box3D physics for the Windows x64 build. Mirrors the choice in native/engine/CMakeLists.txt."""

import hashlib
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
NATIVE_ROOT = ROOT / "native"
API = NATIVE_ROOT / "engine/box/api"
ADAPTERS = [NATIVE_ROOT / "engine/box" / (n + ".cpp") for n in (
    "actors cloth constraints controllers emitters events geometry manager opf "
    "scene scene_queries").split()]
COLLISION = [NATIVE_ROOT / "physics" / (n + ".cpp") for n in (
    "area mesh world controller queries bodies joints cloth debug").split()]
# Game units that only implement the PhysX provider. The .phy reader, prototypes,
# world tick and trigger consumers stay.
PHYSX_ONLY = re.compile(
    r"/ThirdParty_PhysX/|/Physics/(Physics(Actor|Cloth|ContactReport|ControllerBox|Manager|Nx.*|"
    r"ParticleActor|Scene|Trigger|UserRecord)|Memory(Read|Write)Stream|Joint)[.]cpp$")


def uses_physx(source):
    return bool(PHYSX_ONLY.search("/" + Path(source).as_posix()))


def check(root):
    if not (root / "include/box3d/box3d.h").is_file():
        raise SystemExit("Missing include/box3d/box3d.h in the Box3D checkout")
    if not sorted((root / "src").glob("*.c")):
        raise SystemExit("Missing Box3D sources")


def digest(root):
    """Hash every input that the PhysX build does not already fingerprint."""
    result = hashlib.sha256()
    for base, folder in ((ROOT, NATIVE_ROOT / "physics"), (ROOT, NATIVE_ROOT / "engine"),
                         (root, root / "src"), (root, root / "include")):
        for p in sorted(folder.rglob("*")):
            if p.is_file() and p.suffix in {".c", ".cpp", ".h", ".inl"}:
                result.update(p.relative_to(base).as_posix().encode() + b"\0")
                result.update(hashlib.sha256(p.read_bytes()).digest())
    return result.hexdigest()
