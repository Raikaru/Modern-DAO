"""Campaign job evidence uses the signed data ID and both traversed links."""
from pathlib import Path
import tempfile
import unittest

from check import COLUMNS, fields, read


class RoundTrip(unittest.TestCase):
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

    def test_phases(self):
        for schema in (fields()[:-1], fields()+[("render", 30)], fields()[::-1]):
            self.save(schema)
            with self.assertRaises(ValueError):
                read(self.report, self.root, "vita")
        self.save(fields()[:35]+[("error", 10)])
        with self.assertRaisesRegex(ValueError, "outbound movement"):
            read(self.report, self.root, "vita")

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
