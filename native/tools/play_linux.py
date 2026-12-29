"""Run the Linux game with its own profile, optional save imports and private SDK settings."""

import argparse
import os
import shutil
import sys
from pathlib import Path

SETTINGS = """[GameOptions]
SkipWelcomeMessage=1
SubtitlesLevel=2
[OnlineOptions]
EnableOnlineAutoLogin=0
EnableOneTimeOnlineAutoLogin=0
EnableOnlineFeatures=0
EnableOnlineTelemetry=0
EnableOnlineStats=0
AutoDownloadOffers=0
[AudioOptions]
SoundDisabled=1
[VideoOptions]
FullScreen=0
ResolutionWidth=1280
ResolutionHeight=800
UseVSync=0
TexturePack=1
GraphicsDetailLevel=3
[Movies]
DisableIntroMovies=0
"""


def require(ok, message):
    if not ok:
        raise ValueError(message)


def link(source, target):
    if target.is_symlink() or target.exists():
        require(target.is_symlink() and target.resolve() == source.resolve(),
                f"Conflicting {target}. Use a separate profile for this installation.")
        return
    target.symlink_to(source, target_is_directory=True)


def import_saves(source, dest):
    """Copy the selected Characters directory once. Never merge or overwrite saves."""
    require(source.is_dir() and source.name.lower() == "characters", "Choose a Characters directory")
    require(not dest.exists() and not dest.is_symlink(), "This profile already has a Characters folder")
    require(not dest.is_relative_to(source), "The profile must be outside the import directory")
    for item in source.rglob("*"):
        require(not item.is_symlink() and (item.is_file() or item.is_dir()), "Only regular save files can be copied")
    # The load menu orders slots by modification time. Keep the timestamps,
    # but give imported files the permissions of the private profile.
    def copy_save(src, dst):
        stamp = os.stat(src)
        shutil.copyfile(src, dst)
        os.utime(dst, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))

    shutil.copytree(source, dest, copy_function=copy_save)


def prepare(build, game, trees, profile, source=None):
    engine = build / "engine" / "dao_game"
    physics = build / "physics" / "profile"
    require(engine.is_file() and os.access(engine, os.X_OK), "Build the dao_game target first")
    marker = engine.with_name("campaign-physics.txt")
    # Builds predating the backend selector use the PhysX reference.
    backend = marker.read_text(encoding="ascii").strip() if marker.is_file() else "PHYSX"
    require(backend in ("PHYSX", "BOX3D"), "Unknown campaign physics backend")
    if backend == "BOX3D":
        physics = profile
    else:
        require((physics / ".PhysX.conf").is_file(), "Missing local PhysX configuration")
    require((game / "modules").is_dir() and (game / "packages/core").is_dir(), "Choose the PC install root")
    require(any(tree.is_file() for tree in trees.glob("*.tree")), "Prepare a tree cache with cache_trees.py first")
    require(not profile.is_relative_to(game) and not profile.is_relative_to(build),
            "Keep your profile outside the game and build directories")
    require(not source or not profile.is_relative_to(source), "Keep the profile outside the import directory")
    profile.mkdir(parents=True, mode=0o700, exist_ok=True)
    user = profile / "UserData" / "BioWare" / "Dragon Age"
    settings = user / "Settings"
    ini = settings / "DragonAge.ini"
    require(ini.resolve() == ini and not (user / "Characters").is_symlink(),
            "Use a profile without redirected settings or saves")
    # Use a separate working directory even for read-only game installations.
    # No need to copy or edit the Windows bin_ship directory.
    for part in ("packages", "modules", "data", "AddIns", "Offers"):
        if (game / part).is_dir():
            link(game / part, profile / part)
    settings.mkdir(parents=True, exist_ok=True)
    if not ini.exists():
        with ini.open("x", encoding="ascii", newline="\r\n") as stream:
            stream.write(SETTINGS)
    if source:
        import_saves(source, user / "Characters")
    return engine, physics


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("build", "game", "trees", "profile"):
        parser.add_argument("--" + arg, type=Path, required=True)
    parser.add_argument("--import-saves", type=Path, help="Copy a Characters folder into a new profile once")
    parser.add_argument("--prepare-only", action="store_true", help="Create the profile without launching")
    args = parser.parse_args()
    os.umask(0o077)
    profile, trees = args.profile.resolve(), args.trees.resolve()
    engine, physics = prepare(args.build.resolve(), args.game.resolve(), trees, profile,
                              args.import_saves.resolve() if args.import_saves else None)
    if args.prepare_only:
        print("Offline profile ready")
        return
    # The legacy Linux SDK reads only $HOME/.PhysX.conf. Keep this setting
    # local to the game process. Retain the desktop session's Xauthority.
    env = os.environ.copy()
    authority = Path.home() / ".Xauthority"
    if authority.is_file():
        env.setdefault("XAUTHORITY", str(authority))
    env.update(HOME=str(physics), DAO_TREE_CACHE=str(trees))
    os.chdir(profile)
    os.execve(engine, [str(engine)], env)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as exc:
        sys.exit(str(exc))
