"""Test stage64's input checks without game assets, SDKs or Windows."""
import argparse
import json
import zipfile
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import stage64
import package64


class StageChecks(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def test_unavailable_destinations(self):
        (self.root / "PreviousBuild").mkdir()
        for name in ("", "../elsewhere", "A/B", "Bin_Ship", "PACKAGES", "A.B",
                     "COM1", "lpt4", "NuL", "A" * 49, "PreviousBuild"):
            with self.subTest(name=name):
                with self.assertRaisesRegex(ValueError, "folder|exists"):
                    stage64.stage(argparse.Namespace(game=self.root, folder=name))
        self.assertEqual(len(list(self.root.iterdir())), 1)

    def test_movies(self):
        folder = self.root / "packages/core/data/movies"
        self.assertEqual(set(stage64.check_movies(self.root)), set(stage64.STARTUP_MOVIES))
        folder.mkdir(parents=True)
        for name in stage64.STARTUP_MOVIES:
            (folder / name.upper()).write_bytes(struct.pack("<4sII", b"BIKi", 16, 3) + bytes(12))
        self.assertEqual(stage64.check_movies(self.root), {})
        movie = folder / "GAME_INTRODUCTION.BIK"
        movie.write_bytes(b"not video")
        self.assertEqual(stage64.check_movies(self.root), {"game_introduction.bik": "missing Bink header"})
        movie.write_bytes(struct.pack("<4sII", b"BIKi", 512, 99))
        self.assertEqual(stage64.check_movies(self.root), {"game_introduction.bik": "incomplete Bink file"})

    def test_texture_packs(self):
        textures = self.root / "packages/core/textures"
        low = textures / "medium/texturepack.ERF"
        high = textures / "high/texturepack.erf"
        self.assertEqual(stage64.texture_packs(self.root), set())
        low.parent.mkdir(parents=True)
        high.parent.mkdir()
        (high.parent / "assets.erf").mkdir()
        high.write_bytes(bytes(31))
        low.write_bytes(bytes(32))
        self.assertEqual(stage64.texture_packs(self.root), {"medium"})
        high.write_bytes(bytes(32))
        self.assertEqual(stage64.texture_packs(self.root), {"medium", "high"})
        low.unlink()
        self.assertEqual(stage64.texture_packs(self.root), {"high"})

    def test_pe_bitness(self):
        image = self.root / "test.exe"
        image.write_bytes(b"")
        with self.assertRaises(ValueError):
            stage64.check_pe(image, stage64.X86)
        for machine in (stage64.X86, stage64.AMD64):
            self.fake_pe(image, machine)
            stage64.check_pe(image, machine)
            other = stage64.X86 if machine == stage64.AMD64 else stage64.AMD64
            with self.assertRaises(ValueError):
                stage64.check_pe(image, other)


    @staticmethod
    def fake_pe(path, machine):
        dos = bytearray(64)
        dos[:2] = b"MZ"
        struct.pack_into("<I", dos, 60, len(dos))
        nt = bytearray(26)
        nt[:4] = b"PE\0\0"
        struct.pack_into("<H", nt, 4, machine)
        struct.pack_into("<H", nt, 24, 0x20b if machine == stage64.AMD64 else 0x10b)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(dos + nt)

    def test_private_kit_contents(self):
        engine, providers, media = (self.root / n for n in ("engine", "providers", "media"))
        out = engine / "out"
        self.fake_pe(out / stage64.ENTRY, stage64.AMD64)
        self.fake_pe(providers / "x86" / stage64.TREE, stage64.X86)
        for name in stage64.MEDIA32:
            self.fake_pe(media / "x86" / name, stage64.X86)
        for name in stage64.MEDIA64:
            self.fake_pe(media / "x64" / name, stage64.AMD64)
        # Extraneous game files, logs and saves next to build products must
        # never enter the kit, even if someone builds directly in a test tree.
        for name in ("savegame.das", "fmodex.dll", "DAOrigins.exe", "DragonAge.ini"):
            (out / name).write_bytes(b"private")
        summary = dict(architecture="AMD64", link_exit=0, distinct_symbols=0, other_link_errors=[], groups={})
        report = out / "link-summary.json"
        report.write_text(json.dumps(summary), encoding="utf8")
        files = package64.manifest(engine, providers, media)
        self.assertEqual(len(files), 12)
        self.assertEqual(len(json.loads(files["payload.json"])), 6)
        self.assertFalse(any(b"private" == data for data in files.values()))
        path = self.root / "kit.zip"
        first = package64.package(files, path)
        second = package64.package(files, self.root / "second.zip")
        self.assertEqual(first, second)
        with zipfile.ZipFile(path) as z:
            self.assertIsNone(z.testzip())
            self.assertEqual(sorted(z.namelist()), sorted(package64.TOP + k for k in files))
        with self.assertRaises(FileExistsError):
            package64.package(files, path)
        summary["distinct_symbols"] = 1
        report.write_text(json.dumps(summary), encoding="utf8")
        with self.assertRaises(ValueError):
            package64.manifest(engine, providers, media)


if __name__ == "__main__":
    unittest.main()
