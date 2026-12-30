"""Campaign job evidence uses the signed data ID and both traversed links."""
from pathlib import Path
import tempfile
import unittest

from check import COLUMNS, fields, read
from encode_engagement import encode
from encode_route import encode as encode_route


class RoundTrip(unittest.TestCase):
    def test_route_inputs(self):
        header = encode_route(b"0 1000 0\n0 1000 0\nconfirm\n0 0 1\n")
        self.assertIn("ticks=3", header)
        self.assertIn("{0,1000,0,2}", header)
        staged = encode_route(b"0 1000 0\n0 1000 0\nconfirm\n0 0 1\n", b"0 1000 0\n")
        self.assertIn("priorTicks=1,priorSteps=1", staged)
        for prefix in (b"confirm\n", b"0 1000", b"0 1000 0\n0 1000 0\n", b"0 -1000 0\n"):
            with self.assertRaises(ValueError):
                encode_route(b"0 1000 0\n0 1000 0\n", prefix)
        self.assertIn("combat=false", header)
        attack = encode_route(b"attack\n0 0 0\n")
        self.assertIn("combat=true", attack)
        self.assertIn("{0,0,9,1}", attack)
        self.assertNotIn("confirm", header)
        for raw in (b"confirm\n", b"0 0 1", b"warp\n", b"0 0 2\n",
                    b"-1000 500 0\n", b"0 0 0\n0 0 0;\n", b"0 0 0\n"*60001):
            with self.assertRaises(ValueError):
                encode_route(raw)

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.run, self.release = "a"*32, "b"*32
        self.report = self.root/f"qa-result-{self.run}-campaign-check.csv"
        self.plan = self.root/f"area-request-{self.run}-campaign-check.txt"
        self.plan.write_text(f"DAOV1 {self.run} campaign-check {self.release}\n", encoding="ascii")
        self.values = dict.fromkeys(fields(), 1)
        self.values.update({("world", 0): 2, ("world", 2): 0, ("render", 30): 0,
                            ("script", 7): 2, ("script", 4): 0, ("script", 5): 0})

    def save(self, schema=None):
        with self.report.open("w", encoding="ascii", newline="") as out:
            print(*COLUMNS, sep=",", file=out)
            for i, pair in enumerate(fields() if schema is None else schema):
                print(self.run, "vita", self.release, i, *pair, self.values.get(pair, 1),
                      "FAIL" if pair[0] == "error" else "PASS", sep=",", file=out)

    def test_binding(self):
        self.save()
        self.assertEqual(self.values, read(self.report, self.root, "vita"))
        with self.assertRaises(ValueError):
            read(self.report, self.root, "desktop")
        self.release = "c"*32
        self.save()
        with self.assertRaises(ValueError):
            read(self.report, self.root, "vita")

    def test_menus_and_walk_cache(self):
        schema = fields(2)
        self.values.update({("world", 4): 2, ("party", 4): 3, ("party", 5): 2,
                            ("render", 8): 0, ("render", 18): 0})
        self.save(schema)
        self.assertEqual(2, read(self.report, self.root, "vita")["party", 5])
        for pair, value in ((("world", 4), 8), (("party", 3), 0), (("party", 5), 4),
                            (("render", 5), 2), (("render", 18), 1), (("render", 14), 0)):
            previous = self.values.get(pair, 1)
            self.values[pair] = value
            self.save(schema)
            with self.assertRaises(ValueError):
                read(self.report, self.root, "vita")
            self.values[pair] = previous

    def test_phases(self):
        for schema in (fields()[:-1], fields()+[("render", 30)], fields()[::-1]):
            self.save(schema)
            with self.assertRaises(ValueError):
                read(self.report, self.root, "vita")
        self.save(fields()[:35]+[("error", 10)])
        with self.assertRaisesRegex(ValueError, "outbound movement"):
            read(self.report, self.root, "vita")

    def test_new_game(self):
        schema = fields(4)
        self.values.update({("world", 4): 4, ("world", 3): 0, ("party", 1): 0,
                            ("script", 30): 20, ("party", 8): 3})
        self.save(schema)
        self.assertEqual(3, read(self.report, self.root, "vita")["party", 8])
        for pair, value in ((("world", 3), 1), (("world", 7), 501), (("party", 1), 2),
                            (("party", 8), 2), (("party", 12), 0), (("script", 34), 0),
                            (("render", 31), 0), (("script", 31), 2), (("motion", 50), 91)):
            old = self.values.get(pair, 1)
            self.values[pair] = value
            self.save(schema)
            with self.assertRaises(ValueError):
                read(self.report, self.root, "vita")
            self.values[pair] = old

    def test_opening_replies(self):
        schema = fields(5)
        self.values.update({("world", 4): 5, ("world", 3): 0, ("party", 1): 0,
                            ("script", 30): 20, ("party", 15): 2, ("script", 39): 0,
                            ("dialog", 1): 3, ("dialog", 3): 2, ("motion", 50): 15})
        self.save(schema)
        self.assertEqual(2, read(self.report, self.root, "vita")["party", 15])
        for pair, value in ((("dialog", 2), 0), (("dialog", 3), 3), (("dialog", 6), 3),
                            (("party", 15), 1), (("script", 38), 0), (("script", 39), 1),
                            (("script", 40), 0), (("motion", 51), 0), (("script", 2), 0)):
            old = self.values.get(pair, 1)
            self.values[pair] = value
            self.save(schema)
            with self.assertRaises(ValueError):
                read(self.report, self.root, "vita")
            self.values[pair] = old

    def test_local_reload(self):
        schema = fields(6)
        self.values.update({("world", 4): 6, ("world", 3): 0, ("party", 1): 0,
                            ("script", 30): 20, ("party", 15): 2, ("script", 39): 0,
                            ("dialog", 1): 3, ("dialog", 3): 2, ("motion", 50): 15,
                            ("script", 41): 0, ("render", 34): 0, ("motion", 52): 28})
        self.save(schema)
        self.assertEqual(28, read(self.report, self.root, "vita")["motion", 52])
        for pair, value in ((("world", 9), 0), (("motion", 53), 0), (("motion", 54), 0),
                            (("script", 41), 1), (("render", 34), 1), (("clock", 33), 0)):
            old = self.values.get(pair, 1)
            self.values[pair] = value
            self.save(schema)
            with self.assertRaises(ValueError):
                read(self.report, self.root, "vita")
            self.values[pair] = old

    def test_follow_and_resume(self):
        schema = fields(7)
        self.values.update({("world", 4): 7, ("world", 3): 0, ("party", 1): 0,
                            ("script", 30): 20, ("party", 15): 2, ("script", 39): 0,
                            ("party", 16): 2, ("party", 17): 2, ("script", 12): 0,
                            ("dialog", 0): 2, ("dialog", 1): 3, ("motion", 50): 100,
                            ("script", 41): 0, ("render", 34): 0, ("motion", 52): 105})
        self.save(schema)
        self.assertEqual(2, read(self.report, self.root, "vita")["party", 16])
        for pair, value in ((("motion", 40), 2**32), (("motion", 55), 59901),
                            (("motion", 56), 0), (("world", 1), 0), (("party", 17), 1),
                            (("party", 18), 0), (("party", 20), 0), (("script", 12), 1),
                            (("script", 44), 0), (("world", 10), 0), (("world", 11), 0),
                            (("dialog", 0), 1), (("motion", 54), 0), (("render", 35), 0)):
            old = self.values.get(pair, 1)
            self.values[pair] = value
            self.save(schema)
            with self.assertRaises(ValueError):
                read(self.report, self.root, "vita")
            self.values[pair] = old

    def test_completed_battle(self):
        schema = fields(8)
        self.values.update({("world", 4): 8, ("world", 3): 0, ("party", 1): 0,
                            ("script", 30): 20, ("party", 15): 2, ("script", 39): 0,
                            ("party", 16): 2, ("party", 17): 2, ("script", 12): 0,
                            ("dialog", 1): 3, ("motion", 50): 100, ("world", 0): 0,
                            ("script", 41): 0, ("render", 34): 0, ("motion", 52): 105,
                            ("script", 62): 0, ("script", 63): 0, ("script", 58): 54})
        self.save(schema)
        self.assertEqual(54, read(self.report, self.root, "vita")["script", 58])
        for n, value in ((46, 0), (50, 0), (51, 2), (52, 0), (56, 0), (58, 0), (62, 1), (63, 1)):
            key = "script", n
            old = self.values.get(key, 1)
            self.values[key] = value
            self.save(schema)
            with self.assertRaises(ValueError):
                read(self.report, self.root, "vita")
            self.values[key] = old

    def test_staged_journey(self):
        from check import verify_stage_pair, verify_cold_pair
        self.values.update({("world", 4): 11, ("world", 3): 0, ("party", 1): 0,
                            ("script", 30): 20, ("party", 15): 2, ("script", 39): 0,
                            ("party", 16): 2, ("party", 17): 2, ("script", 12): 0,
                            ("dialog", 1): 3, ("dialog", 0): 2, ("motion", 50): 100,
                            ("script", 41): 0, ("motion", 52): 105, ("motion", 57): 60,
                            ("motion", 58): 64, ("script", 62): 0, ("script", 63): 0,
                            ("world", 14): 0, ("motion", 59): 0, ("motion", 60): 0,
                            ("motion", 61): 0, ("motion", 62): 0, ("motion", 63): 70})
        self.save(fields(11))
        first = read(self.report, self.root, "vita")
        self.values.update({("world", 14): 1, ("motion", 59): 1, ("motion", 60): 100,
                            ("motion", 61): 105, ("motion", 62): 30, ("motion", 63): 180,
                            ("motion", 50): 200, ("motion", 52): 218,
                            ("party", 16): 1, ("party", 17): 1, ("party", 18): 0,
                            ("party", 19): 0, ("party", 20): 0, ("script", 65): 1})
        self.save(fields(11))
        second = read(self.report, self.root, "vita")
        verify_stage_pair(first, second)
        for key in (("world", 14), ("motion", 59), ("motion", 60), ("motion", 61), ("motion", 62)):
            with self.assertRaises(ValueError):
                verify_stage_pair(first, {**second, key: second[key]+1})
        self.values["script", 65] = 0
        self.save(fields(11))
        with self.assertRaises(ValueError):
            read(self.report, self.root, "vita")
        self.values.update({("world", 4): 12, ("world", 12): 1, ("dialog", 7): 0, ("motion", 62): 20})
        self.save(fields(12))
        verify_cold_pair(second, read(self.report, self.root, "vita"))
        self.values["motion", 63] = 179
        self.save(fields(12))
        with self.assertRaises(ValueError):
            read(self.report, self.root, "vita")

    def test_split_restore(self):
        from check import read_cold_pair, verify_cold_pair
        self.values.update({("world", 4): 9, ("world", 3): 0, ("party", 1): 0,
                            ("script", 30): 20, ("party", 15): 2, ("script", 39): 0,
                            ("party", 16): 2, ("party", 17): 2, ("script", 12): 0,
                            ("dialog", 1): 3, ("dialog", 0): 2, ("motion", 50): 100,
                            ("script", 41): 0, ("motion", 52): 105, ("motion", 57): 60,
                            ("motion", 58): 64, ("script", 62): 0, ("script", 63): 0})
        self.save(fields(9))
        saved = read(self.report, self.root, "vita")
        original = self.report
        self.run = "d"*32
        self.report = self.root/f"qa-result-{self.run}-campaign-check.csv"
        self.plan = self.root/f"area-request-{self.run}-campaign-check.txt"
        self.plan.write_text(f"DAOV1 {self.run} campaign-check {self.release}\n", encoding="ascii")
        self.assertNotIn(("timing", 8), saved)
        self.values.update({("world", 4): 10, ("world", 12): 1, ("dialog", 7): 0})
        self.save(fields(10))
        manual = read(self.report, self.root, "vita")
        verify_cold_pair(saved, manual)
        self.assertEqual(read_cold_pair(original, self.root, self.report, self.root, "vita"), manual)
        with self.assertRaisesRegex(ValueError, "independent launches"):
            read_cold_pair(original, self.root, original, self.root, "vita")
        self.release = "e"*32
        self.plan.write_text(f"DAOV1 {self.run} campaign-check {self.release}\n", encoding="ascii")
        self.save(fields(10))
        with self.assertRaisesRegex(ValueError, "campaign release"):
            read_cold_pair(original, self.root, self.report, self.root, "vita")
        self.release = "b"*32
        self.plan.write_text(f"DAOV1 {self.run} campaign-check {self.release}\n", encoding="ascii")
        for field in (("motion", 40), ("motion", 52), ("world", 13), ("party", 16)):
            with self.assertRaises(ValueError):
                verify_cold_pair(saved, {**manual, field: manual[field]+1})
        self.values.update({("world", 12): 0, ("motion", 50): 60, ("motion", 52): 64,
                            ("dialog", 7): 1, ("motion", 54): 0})
        self.save(fields(10))
        verify_cold_pair(saved, read(self.report, self.root, "vita"))
        self.values["motion", 54] = 50
        self.save(fields(10))
        with self.assertRaises(ValueError):
            read(self.report, self.root, "vita")

    def test_encounter(self):
        schema = fields(3)
        self.values.update({("world", 4): 3, ("script", 12): 0, ("script", 16): 2,
                            ("motion", 40): 2**32-1, ("motion", 44): 900})
        self.save(schema)
        self.assertEqual(900, read(self.report, self.root, "vita")["motion", 44])
        for pair, value in ((("motion", 40), 2**32), (("motion", 41), 1801), (("motion", 42), 64),
                            (("motion", 44), 899), (("script", 8), 2), (("script", 12), 1),
                            (("script", 16), 1), (("script", 19), 0), (("script", 20), 0),
                            (("script", 23), 0), (("script", 24), 0), (("clock", 23), 2000)):
            old = self.values.get(pair, 1)
            self.values[pair] = value
            self.save(schema)
            with self.assertRaises(ValueError):
                read(self.report, self.root, "vita")
            self.values[pair] = old
        for invalid in (schema[:-1], schema+[("script", 1)], schema[:39]+[("error", 33)]):
            self.save(invalid)
            with self.assertRaises(ValueError):
                read(self.report, self.root, "vita")

    def test_numeric_input(self):
        header = b"DAO-ENGAGEMENT-1 63\n"
        self.assertIn("Stick,2", encode(header+b"0 -1000\n1000 0\n"))
        for raw in (b"", b"DAO-ENGAGEMENT-1 64\n", b"DAO-ENGAGEMENT-1 A\n",
                    header+b"0 0", header+b"-1001 0\n", header+b"0x1 1\n", header+b"0 1 2\n",
                    header+b"0 0\n"*1801):
            with self.assertRaises(ValueError):
                encode(raw)

    def test_contradictions(self):
        for pair, value in ((("world", 11), 0), (("memory", 3), 2), (("motion", 10), 0),
                            (("render", 10), 0), (("script", 5), 1), (("script", 0), -1),
                            (("clock", 11), 0), (("timing", 0), 2**63)):
            with self.subTest(pair=pair):
                old = self.values[pair]
                self.values[pair] = value
                self.save()
                with self.assertRaises(ValueError):
                    read(self.report, self.root, "vita")
                self.values[pair] = old


if __name__ == "__main__":
    unittest.main()
