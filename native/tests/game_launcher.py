"""Private, synthetic fixtures for the native launcher's profile contract."""

import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


LAUNCHER = Path(__file__).resolve().parents[1] / "tools" / "play_linux.py"


class GameLauncher(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="dao profile ")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.game = self.root / "game install"
        self.build = self.root / "build"
        self.trees = self.root / "trees"
        self.profile = self.root / "Linux profile"
        self.user = self.profile / "UserData/BioWare/Dragon Age"
        self.saves = self.root / "old/Characters"
        self.physics = self.build / "physics/profile"
        for folder in (self.game / "modules", self.game / "packages/core", self.physics,
                       self.trees, self.build / "engine", self.saves):
            folder.mkdir(parents=True)
        (self.trees / "test.tree").touch()
        (self.physics / ".PhysX.conf").touch()
        engine = self.build / "engine/dao_game"
        engine.write_text('#!/bin/sh\nprintf "%s\\n" "$PWD" "$HOME" "$DAO_TREE_CACHE"\n')
        engine.chmod(0o700)

    def launch(self, *extra, profile=None, ok=True):
        result = subprocess.run([sys.executable, "-B", LAUNCHER, "--build", self.build,
                                 "--game", self.game, "--trees", self.trees,
                                 "--profile", profile or self.profile, *extra],
                                capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0 if ok else 1, result.stderr)
        return result.stdout.splitlines()

    def test_dedicated_profile_and_environment(self):
        self.assertEqual(self.launch(), [str(self.profile), str(self.physics), str(self.trees)])
        self.assertTrue((self.profile / "modules").samefile(self.game / "modules"))
        self.assertFalse((self.game / "UserData").exists())
        ini = self.user / "Settings/DragonAge.ini"
        self.assertIn("EnableOnlineFeatures=0", ini.read_text())
        self.assertIn("SubtitlesLevel=2", ini.read_text())
        ini.write_text("custom setting")
        self.launch("--prepare-only")
        self.assertEqual(ini.read_text(), "custom setting")

    def test_box3d_uses_its_own_home_without_legacy_configuration(self):
        (self.physics / ".PhysX.conf").unlink()
        self.physics.rmdir()
        self.physics.parent.rmdir()
        marker = self.build / "engine/campaign-physics.txt"
        marker.write_text("BOX3D\n")
        self.assertEqual(self.launch(), [str(self.profile), str(self.profile), str(self.trees)])
        self.assertFalse(self.physics.parent.exists())
        self.assertFalse((self.profile / ".PhysX.conf").exists())

    def test_unknown_provider_and_incomplete_reference_fail_before_import(self):
        (self.physics / ".PhysX.conf").unlink()
        marker = self.build / "engine/campaign-physics.txt"
        for value in ("", "UNKNOWN", "PHYSX"):
            marker.write_text(value)
            self.launch("--import-saves", self.saves, ok=False)
            self.assertFalse(self.profile.exists())

    def test_import_once(self):
        slot = Path("Player/Saves/QuickSave_1/savegame.das")
        original = self.saves / slot
        original.parent.mkdir(parents=True)
        original.write_bytes(b"imported")
        os.utime(original, (10, 10))
        self.launch("--import-saves", self.saves, "--prepare-only")
        copied = self.user / "Characters" / slot
        self.assertEqual(copied.read_bytes(), b"imported")
        self.assertEqual(copied.stat().st_mtime_ns, original.stat().st_mtime_ns)
        copied.write_bytes(b"local save")
        self.launch("--import-saves", self.saves, ok=False)
        self.assertEqual(copied.read_bytes(), b"local save")
        self.assertEqual(original.read_bytes(), b"imported")

    def test_redirects_and_overlaps(self):
        for base in (self.game, self.build, self.saves):
            self.launch("--import-saves", self.saves, profile=base / "profile", ok=False)
            self.assertFalse((base / "profile").exists())
        (self.saves / "external").symlink_to(self.game)
        self.launch("--import-saves", self.saves, ok=False)
        self.assertFalse((self.user / "Characters").exists())
        (self.user / "Characters").symlink_to(self.saves)
        self.launch(ok=False)
        (self.user / "Characters").unlink()
        (self.profile / "modules").unlink()
        (self.profile / "modules").symlink_to(self.build)
        self.launch(ok=False)


if __name__ == "__main__":
    unittest.main()
