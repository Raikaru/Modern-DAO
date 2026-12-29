"""Reject incomplete or mismatched campaign ray diagnostics."""
import unittest

from box3d_report import check_lifecycle, summarize

OPEN = "box3d open actors=4 live=4 shapes=7 meshes=1"
CLOSE = "box3d close shapes=7 partial_unload=0"


def pair(start, end, delta=0.0):
    return "\n".join(f"box3d rays {kind} start={start} end={end} compared=10 truncated=3 both_hit=7 "
                     f"different_hit=1 different_kind=1 different_distance=0 max_error={delta} "
                     "different_metadata=0 errors=0" for kind in ("all", "filtered"))


class RayAudit(unittest.TestCase):
    window = {"start": 100, "end": 400}

    def test_filter_loading_and_partial_slices(self):
        rows = summarize("\n".join([OPEN, pair(50, 150), pair(150, 200, .0009), pair(250, 400, .0007),
                                    pair(401, 420), CLOSE]), "market", self.window)
        self.assertEqual([r["query"] for r in rows], ["all", "filtered"])
        for row in rows:
            self.assertEqual((row["compared"], row["both_hit"], row["truncated"]), (20, 14, 6))
            self.assertEqual(row["max_error"], .0009)
            self.assertEqual(row["different_hit"], 2)

    def test_correction_uses_identical_rays(self):
        after = pair(120, 230)
        before = after.replace("rays ", "rays previous_").replace("different_hit=1", "different_hit=2")
        def compare(previous):
            log = "\n".join([OPEN, after, previous, CLOSE])
            return summarize(log, "market", self.window, paired=True)

        rows = compare(before)
        self.assertEqual([(r["version"], r["query"], r["different_hit"]) for r in rows],
                         [("before", "all", 2), ("before", "filtered", 2),
                          ("after", "all", 1), ("after", "filtered", 1)])
        for bad in ("", before.replace("start=120", "start=121"),
                    before.replace("compared=10", "compared=11"),
                    before.replace("truncated=3", "truncated=2")):
            with self.assertRaises(ValueError):
                compare(bad)

    def test_missing_or_unreliable(self):
        good = pair(110, 230)
        for invalid in ("", pair(80, 99), good.splitlines()[0], good + "\n" + pair(210, 300),
                        good + "\n" + good, good + "\nbox3d close shapes=7 partial_unload=1",
                        good + "\nbox3d unsupported static collection", good.replace("errors=0", "errors=1"),
                        good.replace("both_hit=7", "both_hit=10"), good.replace("compared=10", "compared=11", 1),
                        good.replace("truncated=3", "truncated=4", 1), pair(100, 400, float("nan"))):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                summarize("\n".join([OPEN, invalid, CLOSE]), "market", self.window)

    def test_missing_mirror_or_unload(self):
        check_lifecycle("\n".join([OPEN, OPEN, CLOSE, CLOSE]))
        for invalid in ("", OPEN, CLOSE, CLOSE + "\n" + OPEN, OPEN.replace("live=4", "live=3") + "\n" + CLOSE,
                        OPEN + "\n" + CLOSE.replace("shapes=7", "shapes=6")):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                check_lifecycle(invalid)


if __name__ == "__main__":
    unittest.main()
