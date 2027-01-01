#!/usr/bin/env python3
"""Build source/src and source/include from the upstream decomp and our patches.

    python scripts/prepare_source.py          write source/ (refuses to lose edits)
    python scripts/prepare_source.py save     turn your edits in source/ into patches
    python scripts/prepare_source.py check    say whether source/ matches the patches

--force lets the first form overwrite edits.
"""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
UPSTREAM = ROOT / "external" / "DAODecomp"
PATCHES = ROOT / "patches"
SOURCE = ROOT / "source"
FOLDERS = ("src", "include")
# Keep every byte as it is, whatever the machine's line-ending settings are.
GIT = ["git", "-c", "core.autocrlf=false", "-c", "core.eol=lf", "-c", "core.safecrlf=false"]


def git(where, *args):
    done = subprocess.run(GIT + list(args), cwd=where, capture_output=True)
    if done.returncode:
        sys.exit("git %s failed:\n%s" % (" ".join(args[:3]), done.stderr.decode(errors="replace")))
    return done.stdout


def files(base):
    found = {}
    for folder in FOLDERS:
        for path in (base / folder).rglob("*"):
            if path.is_file():
                found[path.relative_to(base).as_posix()] = path
    return found


def upstream(into):
    """A scratch repository holding the untouched upstream folders."""
    if not (UPSTREAM / "src").is_dir():
        sys.exit("Fetch the upstream code first: git submodule update --init")
    archive = into / "upstream.tar"
    git(UPSTREAM, "archive", "-o", str(archive), "HEAD", *FOLDERS)
    tree = into / "tree"
    tree.mkdir()
    with tarfile.open(archive) as tar:
        tar.extractall(tree)
    git(tree, "init", "-q")
    (tree / ".git" / "info" / "attributes").write_text("* -text\n")
    git(tree, "add", "-A", "-f")
    return tree


def patched(into):
    tree = upstream(into)
    failed = []
    for patch in sorted(PATCHES.rglob("*.patch")):
        done = subprocess.run(GIT + ["apply", "--whitespace=nowarn", str(patch)], cwd=tree, capture_output=True)
        if done.returncode:
            failed.append(patch.relative_to(ROOT).as_posix())
    if failed:
        sys.exit("These patches no longer apply to upstream:\n  " + "\n  ".join(failed))
    return tree


def differences(tree):
    wanted, present = files(tree), files(SOURCE)
    return sorted(name for name in wanted.keys() | present.keys()
                  if name not in wanted or name not in present
                  or wanted[name].read_bytes() != present[name].read_bytes())


def save(into):
    tree = upstream(into)
    pristine = git(tree, "write-tree").decode().strip()
    for folder in FOLDERS:
        if not (SOURCE / folder).is_dir():
            sys.exit("source/%s is missing; nothing was saved" % folder)
        shutil.rmtree(tree / folder)
        shutil.copytree(SOURCE / folder, tree / folder)
    git(tree, "add", "-A", "-f")
    compare = ("diff", "--cached", "--no-renames", pristine)
    names = git(tree, *compare, "--name-only", "-z").decode().split("\0")
    if PATCHES.exists():
        shutil.rmtree(PATCHES)
    for name in filter(None, names):
        out = PATCHES / (name + ".patch")
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_bytes(git(tree, *compare, "--binary", "--full-index", "--", name))
    print("Saved %d patches" % len(list(PATCHES.rglob("*.patch"))))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("command", nargs="?", default="apply", choices=("apply", "save", "check"))
    parser.add_argument("--force", action="store_true")
    options = parser.parse_args()
    stamp = SOURCE / ".prepared"
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as scratch:
        into = pathlib.Path(scratch)
        if options.command == "save":
            save(into)
            return
        tree = patched(into)
        changed = differences(tree)
        if options.command == "check":
            if changed:
                sys.exit("source/ differs from the patches in %d files:\n  %s" % (len(changed), "\n  ".join(changed[:20])))
            print("source/ matches the patches")
            return
        present = files(SOURCE)
        # Files that are as the last run left them are safe to replace.
        last = {}
        if stamp.exists():
            last = dict(line.split(" ", 1)[::-1] for line in stamp.read_text().splitlines())
        edited = [name for name in changed if name in present
                  and last.get(name) != git(tree, "hash-object", "--no-filters", str(present[name])).decode().strip()]
        if edited and not options.force:
            sys.exit("Not overwriting your edits (save them, or pass --force):\n  " + "\n  ".join(edited[:20]))
        wanted = files(tree)
        for name in changed:
            target = SOURCE / name
            if name in wanted:
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(wanted[name], target)
            else:
                target.unlink()
        SOURCE.mkdir(exist_ok=True)
        stamp.write_text("".join("%s %s\n" % (git(tree, "hash-object", "--no-filters", str(path)).decode().strip(), name)
                                 for name, path in sorted(wanted.items())))
        print("source/ is ready: %d files updated" % len(changed))


if __name__ == "__main__":
    main()
