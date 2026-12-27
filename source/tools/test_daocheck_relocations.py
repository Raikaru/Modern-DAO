"""Synthetic relocation checks; no VC8, SDK, address library or game required.

Run from the repository root: python tools/test_daocheck_relocations.py
"""

import importlib.util
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import daodb
from coff import Coff, Pe, DIR32, DIR32NB, REL32, SECREL


# The checker discovers compiler include paths at import time. These tests do
# not compile anything. Load a private instance so the SDK lookup stub cannot
# affect other tests importing daocheck.
spec = importlib.util.spec_from_file_location(
    "_synthetic_relocation_checker", Path(__file__).with_name("daocheck.py")
)
dc = importlib.util.module_from_spec(spec)
with patch.object(daodb, "third_party_include", return_value=[]):
    spec.loader.exec_module(dc)

IMAGE_BASE = 0x12000000
ADDRESS = IMAGE_BASE + 0x1000
TARGET = IMAGE_BASE + 0x1800
SYMBOL = "_target"


def word(value):
    return struct.pack("<I", value & 0xFFFFFFFF)


def make_coff(path, code, relocs):
    """One i386 COFF text section with one undefined external symbol."""
    raw = 20 + 40
    relptr = raw + len(code)
    symptr = relptr + 10 * len(relocs)
    file_header = struct.pack("<HHIIIHH", 0x14C, 1, 0, symptr, 1, 0, 0)
    section_header = struct.pack(
        "<8sIIIIIIHHI",
        b".text",
        0,
        0,
        len(code),
        raw,
        relptr,
        0,
        len(relocs),
        0,
        0x60000020,
    )
    relocation_table = b"".join(
        struct.pack("<IIH", offset, 0, kind) for offset, kind in relocs
    )
    symbol = struct.pack("<8sIhHBB", SYMBOL.encode(), 0, 0, 0, 2, 0)
    path.write_bytes(
        file_header + section_header + code + relocation_table + symbol + word(4)
    )
    return Coff(path)


def make_image(path, code):
    """Minimal synthetic PE parser fixture, not a runnable executable."""
    pe_offset, optional_size, raw = 0x80, 0xE0, 0x200
    data = bytearray(raw)
    struct.pack_into("<I", data, 0x3C, pe_offset)
    data[pe_offset : pe_offset + 4] = b"PE\0\0"
    struct.pack_into(
        "<HHIIIHH", data, pe_offset + 4, 0x14C, 1, 0, 0, 0, optional_size, 0
    )
    struct.pack_into("<I", data, pe_offset + 24 + 28, IMAGE_BASE)
    struct.pack_into(
        "<8sIIII",
        data,
        pe_offset + 24 + optional_size,
        b".text",
        len(code),
        ADDRESS - IMAGE_BASE,
        len(code),
        raw,
    )
    path.write_bytes(data + code)
    return Pe(path)


class RelocationTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.work = Path(directory.name)

    def compare(
        self, compiled, original, relocs, *, annotated=False, start=0, size=None
    ):
        coff = make_coff(self.work / "unit.obj", compiled, relocs)
        pe = make_image(self.work / "image.bin", original)
        annotations = [(TARGET, (SYMBOL, "", 0))] if annotated else []
        fixed = {} if annotated else {SYMBOL: TARGET}
        checker = dc.Checker(coff, pe, annotations, fixed)
        piece = compiled[start:] if size is None else compiled[start : start + size]
        report = checker.compare(1, ADDRESS + start, piece, "synthetic", start=start)
        self.assertFalse(checker.problems)
        return report

    def test_fixed_and_annotated_relocation_targets(self):
        # REL32 is based on the end of the relocated field; DIR32NB is
        # based on the image base, not the function address.
        for kind, opcode, addend in (
            (REL32, b"\xe9", -4),
            (REL32, b"\xe9", 8),
            (DIR32, b"\x68", 12),
            (DIR32NB, b"\x68", 20),
        ):
            for annotated in (False, True):
                for target_delta in (0, 4):
                    with self.subTest(
                        kind=kind, annotated=annotated, delta=target_delta
                    ):
                        expected = TARGET + addend
                        actual = expected + target_delta
                        bias = (
                            ADDRESS + 5
                            if kind == REL32
                            else IMAGE_BASE
                            if kind == DIR32NB
                            else 0
                        )
                        compiled = opcode + word(addend) + b"\xc3"
                        original = opcode + word(actual - bias) + b"\xc3"
                        result = self.compare(
                            compiled, original, [(1, kind)], annotated=annotated
                        )
                        self.assertEqual(
                            result["relocs"][1], (SYMBOL, expected, actual)
                        )
                        self.assertEqual(
                            result["patched"], opcode + word(expected - bias) + b"\xc3"
                        )
                        self.assertEqual(result["diffs"], [])
                        self.assertEqual(bool(result["errors"]), bool(target_delta))
                        self.assertEqual(
                            result["patched"] == original, target_delta == 0
                        )

    def test_negative_displacement(self):
        # The field itself is deliberately past the target (backward branch).
        prefix = bytes(0x900)
        offset = len(prefix) + 1
        compiled = prefix + b"\xe9" + word(0) + b"\xc3"
        original = prefix + b"\xe9" + word(TARGET - (ADDRESS + offset + 4)) + b"\xc3"
        result = self.compare(compiled, original, [(offset, REL32)], start=len(prefix))
        self.assertFalse(result["errors"])
        self.assertFalse(result["diffs"])
        self.assertEqual(result["patched"], original[len(prefix) :])

    def test_instruction_and_tail_mutations_are_not_ignored(self):
        compiled = b"\x68" + word(0) + b"\xc3"
        linked = b"\x68" + word(TARGET) + b"\xc3"
        for offset, replacement in ((0, 0xB8), (5, 0x90)):
            with self.subTest(offset=offset):
                original = bytearray(linked)
                original[offset] = replacement
                result = self.compare(compiled, original, [(1, DIR32)])
                self.assertIn(offset, result["diffs"])
                self.assertNotEqual(result["patched"], original)
                if offset == 0:
                    self.assertEqual(result["relocs"][1], (SYMBOL, None, None))

    def test_truncated_and_unknown_relocations_are_errors(self):
        for compiled, relocs, message in (
            (b"\x68\x00\x00", [(1, DIR32)], "truncated relocation"),
            (b"\x68" + word(0), [(1, 0x7FFF)], "not handled"),
        ):
            with self.subTest(relocs=relocs):
                result = self.compare(compiled, compiled, relocs)
                self.assertTrue(any(message in error for error in result["errors"]))

    def test_section_relative_binding_consistency(self):
        # One symbol is referenced twice with different addends. Even if no
        # absolute VA is known, the learned section-relative base must agree.
        compiled = b"\x68" + word(4) + b"\x68" + word(12)
        for delta in (0, 4):
            with self.subTest(delta=delta):
                original = b"\x68" + word(0x24) + b"\x68" + word(0x2C + delta)
                result = self.compare(compiled, original, [(1, SECREL), (6, SECREL)])
                self.assertEqual(
                    result["patched"], b"\x68" + word(0x24) + b"\x68" + word(0x2C)
                )
                self.assertEqual(bool(result["errors"]), bool(delta))
                self.assertFalse(result["diffs"])

    def test_relocations_outside_the_compared_piece_are_not_applied(self):
        compiled = b"\x68" + word(0) + b"\x68" + word(2) + b"\x68" + word(0)
        original = b"\x68" + word(0) + b"\x68" + word(TARGET + 2) + b"\x68" + word(0)
        result = self.compare(
            compiled, original, [(1, DIR32), (6, DIR32), (11, DIR32)], start=5, size=5
        )
        self.assertEqual(result["relocs"], {1: (SYMBOL, TARGET + 2, TARGET + 2)})
        self.assertEqual(result["patched"], original[5:10])
        self.assertFalse(result["errors"])
        self.assertFalse(result["diffs"])


if __name__ == "__main__":
    unittest.main()
