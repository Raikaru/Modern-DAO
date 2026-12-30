"""Check the save-free object catalog before packing it with a campaign."""
from pathlib import Path
import struct
import tempfile
import unittest
import zlib

from templates import write_templates
from prepare import (LODS, TEXTURE_SIZES, actor_motion_options, actor_previews,
                     paired_options, placement_limits, read_route)


class Templates(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        root = Path(folder.name)
        self.output = root / "rules.dvo"
        self.actor = root / "area.dvt"
        self.hero = root / "hero.dvh"
        self.hero.write_bytes(b"DVH1" + bytes(4))
        self.actor.write_bytes(b"DVT1" + bytes(8))

    def test_named_spans(self):
        write_templates(self.output, self.hero, [("second", self.actor), ("first", self.actor)])
        data = self.output.read_bytes()
        self.assertEqual(struct.unpack_from("<4sIII", data), (b"DVO1", 0, 1, 3))
        offset = 16 + 3*40
        for i, name in enumerate((b"", b"first", b"second")):
            key, size, crc = struct.unpack_from("<32sII", data, 16+i*40)
            self.assertEqual(key.rstrip(b"\0"), name)
            raw = data[offset:offset+size]
            self.assertEqual(raw, (self.actor if i else self.hero).read_bytes())
            self.assertEqual(crc, zlib.crc32(raw))
            offset += size
        self.assertEqual(offset, len(data))
        with self.assertRaises(FileExistsError):
            write_templates(self.output, self.hero, [("other", self.actor)])
        self.assertEqual(data, self.output.read_bytes())

    def test_invalid_types_and_names(self):
        for rows in ([], [("a", self.actor), ("a", self.actor)], [("a", self.hero)],
                     [("", self.actor)], [("x"*33, self.actor)], [("../x", self.actor)]):
            with self.assertRaises(ValueError):
                write_templates(self.output, self.hero, rows)
            self.assertFalse(self.output.exists())

    def test_travelers(self):
        route = read_route(["cave entrance", "camp gate"])
        self.assertEqual(actor_previews(["camp:4", "cave:13", "camp:7"], route),
                         {"camp": ["4", "7"], "cave": ["13"]})
        for values in (["camp"], ["camp:0", "camp:0"], ["other:2"], ["camp:-1"],
                       ["camp:4294967295"], ["camp:01"], ["cave:1.5"]):
            with self.assertRaises(ValueError):
                actor_previews(values, route)

    def test_placed_asset_quality(self):
        placements = {"camp": ["7", "12"], "cave": ["16"]}

        def lod(*values):
            return placement_limits(values, placements, LODS, 2, "--placed-lod")

        self.assertEqual(lod(), {"camp": 2, "cave": 2})
        self.assertEqual(lod("camp:3"), {"camp": 3, "cave": 2})
        self.assertEqual(lod("cave:0", "3"), {"camp": 3, "cave": 0})
        self.assertEqual(placement_limits(["camp:128"], placements, TEXTURE_SIZES, 256,
                                          "--placed-max-texture"), {"camp": 128, "cave": 256})
        for values in (["1"], ["-1"], ["camp:1"], ["2", "3"], ["camp:2", "camp:0"],
                       ["camp:7:3"], ["other:3"], [":0"], ["camp:"]):
            with self.assertRaises(ValueError):
                lod(*values)
        with self.assertRaises(ValueError):
            placement_limits(["128"], {}, TEXTURE_SIZES, 256, "--placed-max-texture")

    def test_paired_motion_selection(self):
        trees = ["--sync-appearance", "0", "--sync-appearance", "91"]
        self.assertEqual(paired_options(False, [], [0, 91]), [])
        self.assertEqual(paired_options(False, [], [0, 91], 15), [])
        self.assertEqual(paired_options(True, [], []), ["--paired-motions"])
        self.assertEqual(paired_options(True, [], [0, 91]), ["--paired-motions", *trees])
        actors = ["--paired-actor", "3", "--paired-actor", "16"]
        self.assertEqual(paired_options(False, ["3", "16"], [0, 91]), [*actors, *trees])
        self.assertEqual(paired_options(True, ["3", "16"], [0, 91]),
                         ["--paired-motions", *actors, *trees])
        self.assertEqual(paired_options(False, ["3", "16"], [0, 91], 15),
                         [*actors, *trees, "--paired-motion-fps", "15"])

    def test_actor_clips(self):
        route = read_route(["cave entrance", "camp gate"])
        self.assertEqual(actor_motion_options(["cave:0:3", "camp:12:200", "cave:0:6"], route),
                         {"cave": ["--actor-motion", "0:3", "--actor-motion", "0:6"],
                          "camp": ["--actor-motion", "12:200"]})
        for values in (["cave"], ["camp:0:-1"], ["camp:0:0"], ["other:1:2"], ["camp:1:2:3"],
                       ["camp:0:4294967295"], ["camp:01:3"], ["camp:65536:3"], ["cave:1:2"] * 2,
                       [f"cave:1:{i}" for i in range(1, 34)]):
            with self.assertRaises(ValueError):
                actor_motion_options(values, route)


if __name__ == "__main__":
    unittest.main()
