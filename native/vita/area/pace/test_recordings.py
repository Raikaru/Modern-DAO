"""Local validation of tour requests, responses and refresh counters."""
from pathlib import Path
import struct
import tempfile
import unittest
import zlib

from recordings import compile_batch, parse_plan
from report import campaign_start, party_size, validate_refresh, validate_plan


class Recordings(unittest.TestCase):
    def test_scene_party_size(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)/"party.dav"
            for version, count in [(2, 1), (3, 2), (4, 1), (5, 2), (6, 1), (6, 4), (7, 3), (7, 5)]:
                data = bytearray(136)
                struct.pack_into("<8sI", data, 0, b"DAOVITA\0", version)
                struct.pack_into("<I", data, 44, 64)
                if version in (3, 5, 6, 7):
                    data += bytes(32)
                if version >= 6:
                    data += struct.pack("<I", count) + bytes(736)
                if version in (4, 5, 7):
                    data += bytes(436)
                path.write_bytes(data + bytes(64))
                if count > 4:
                    with self.assertRaises(ValueError):
                        party_size(path)
                else:
                    self.assertEqual(party_size(path), count)

    def test_original_build(self):
        lines = ["status"] + [area + "-" + test for area in ("forest", "ruins", "denerim")
                              for test in ("physics", "render", "shot", "walk", "pace")]
        batch = compile_batch(lines * 2, "1.01")
        self.assertEqual(len(set(name for name, _ in batch)), 32)
        self.assertEqual(sorted(batch), batch)
        for (name, data), preset in zip(batch, lines * 2):
            _, token, command = data.decode().split()
            self.assertEqual(command, preset)
            self.assertRegex(token, "^[0-9a-f]{32}$")
            self.assertEqual(name, f"area-request-{token}-{preset}.txt")
            self.assertEqual(data, f"DAOV1 {token} {preset}\n".encode())
        with self.assertRaises(ValueError):
            compile_batch(lines * 2 + ["status"], "1.01")

    def test_limits(self):
        limit = b"960 16 1 1 12 1800,-1000,1000,1000,-1000,0"
        self.assertEqual(parse_plan(limit).ticks, 1800)
        self.assertEqual(parse_plan(b"480 0 0 0 0" + 32*b" 1,0,0,0,0,0").ticks, 32)
        self.assertEqual(len(compile_batch(["# recorded", "", "forest-photo " + limit.decode()], "1.02")), 1)
        for bad in (b"", b"720 8 0 1 1", limit + b" 1,0,0,0,0,0", limit.replace(b"12 ", b"13 "),
                    limit.replace(b"960", b"961"), limit.replace(b"16 ", b"2 "), limit.replace(b"1 1", b"0 2"),
                    limit.replace(b"1800", b"0001"), limit.replace(b"1800", b"0"),
                    limit.replace(b"1000", b"1001"), limit + b",0", limit + b"\r",
                    b"720 8 1 1 0" + 33*b" 1,0,0,0,0,0", limit[:-1] + b"-0", limit[:-1] + b"+1"):
            with self.subTest(data=bad), self.assertRaises(ValueError):
                parse_plan(bad)
        for bad in ([], ["status "], ["forest-pace 960"], ["park-shot"], ["denerim-tour " + limit.decode()]):
            with self.subTest(commands=bad), self.assertRaises(ValueError):
                compile_batch(bad, "1.01")

    def test_binding(self):
        plan = "720 4 0 1 0 45,0,900,0,0,0"
        [(name, data)] = compile_batch(["forest-tour " + plan], "1.02")
        row = dict(area="forest", run_id=data.decode().split()[1], platform="vita", width=720,
                   budget_bytes=4 << 20, kernel="scalar", display_pacer=1, actor_limit=0,
                   plan_crc=zlib.crc32(plan.encode()))
        with tempfile.TemporaryDirectory() as tmp:
            target = Path(tmp)/name
            target.write_bytes(data)
            validate_plan(target.parent, row, "vita")
            for key, value in (("plan_crc", 0), ("budget_bytes", 0), ("width", 960), ("actor_limit", 1),
                               ("display_pacer", 0), ("kernel", "neon")):
                with self.subTest(key=key), self.assertRaises(ValueError):
                    validate_plan(target.parent, {**row, key: value}, "vita")
            target.write_bytes(data.replace(b"900,", b"901,"))
            with self.assertRaisesRegex(ValueError, "changed tour input"):
                validate_plan(target.parent, row, "vita")

    def test_campaign_controls_and_release(self):
        run, release = "b"*32, b"a"*32
        plan = b"960 8 1 0 12 900,0,500,0,0,0"
        row = dict(area="campaign", run_id=run, platform="vita", kernel="neon", width=960,
                   display_pacer=0, actor_limit=12, budget_bytes=8 << 20, plan_crc=zlib.crc32(plan))
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            request = folder/f"area-request-{run}-campaign-tour.txt"
            prefix = f"DAOV1 {run} campaign-tour ".encode()
            request.write_bytes(prefix+release+b" "+plan+b"\n")
            validate_plan(folder, row, "vita")
            self.assertEqual(row["release"], release)
            for bad in (plan, b"0"*32 + b" " + plan, b"G"*32 + b" " + plan,
                        release + b" " + plan.replace(b"500,", b"501,")):
                request.write_bytes(prefix+bad+b"\n")
                with self.assertRaises(ValueError):
                    validate_plan(folder, row.copy(), "vita")
            long_plan = plan.replace(b"900,", b"901,")
            request.write_bytes(prefix+release+b" "+long_plan+b"\n")
            with self.assertRaisesRegex(ValueError, "exceeds campaign"):
                validate_plan(folder, {**row, "plan_crc": zlib.crc32(long_plan)}, "vita")

    def test_campaign_start(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root/"scenes").mkdir()
            start = root/"start.txt"
            valid = "DAO-START-1 area_1-a wp 2 0 1 2 3 placed-actors\n"
            start.write_text(valid, encoding="ascii")
            self.assertEqual(campaign_start(root), (root/"scenes", "area_1-a"))
            for bad in ("", valid.replace("area_1-a", "../bad"), valid.replace("area_1-a", "x"*33),
                        valid.replace("0 1 2 3", "0 0 0 0"), valid+"more", valid*20):
                start.write_text(bad, encoding="ascii")
                with self.assertRaises(ValueError):
                    campaign_start(root)

    def test_refresh_lengths(self):
        trial = "forest-tour 960 8 1 0 1 901,0,500,0,0,0"
        self.assertEqual(len(compile_batch([trial], "1.02")), 1)
        with self.assertRaisesRegex(ValueError, "900 simulation ticks"):
            compile_batch([trial], "1.03")
        for allowed in (trial.replace("901,", "900,"), trial.replace(" 0 1 ", " 1 1 "),
                        trial.replace("tour", "photo")):
            self.assertEqual(len(compile_batch([allowed], "1.03")), 1)

    def test_wrap(self):
        correction = (1 << 32) - (1 << 16)
        def series():
            def row(k, pulses, lost):
                return dict(source="display", area="forest", block="example", display_us=100100/3, intervals=k,
                            vblanks=pulses, lost_vblanks=lost)
            return [row(59,118,0), row(180,360,4), row(180,correction+360,correction+2),
                    row(360,correction+720,correction+6)]
        with self.assertRaisesRegex(ValueError, "rollover"):
            validate_refresh(series(), False)
        rows = series()
        validate_refresh(rows, True)
        self.assertEqual([r["counter_wrap"] for r in rows], [0,0,1,1])
        self.assertEqual([r["vblanks"] for r in rows], [118,360,360,720])
        self.assertEqual([r["lost_vblanks"] for r in rows], [0,4,-1,-1])
        for key, value in (("revision", 102), ("display_us", 40000.), ("lost_vblanks", 0)):
            rows = series()
            rows[2][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate_refresh(rows, True)


if __name__ == "__main__":
    unittest.main()
