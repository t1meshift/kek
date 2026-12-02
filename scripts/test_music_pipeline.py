#!/usr/bin/env python3
"""Unit tests for scripts/mod_to_kmu.py, on a module built here."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mod_to_kmu as m2k  # noqa: E402


def mod_cell(period, sample, fx, prm):
    return bytes([(sample & 0xF0) | (period >> 8), period & 0xFF, ((sample & 0x0F) << 4) | fx, prm])


def build_mod(channels=4, tag=b"M.K.", orders=(0, 2, 0), restart=127, patterns=None, samples=None):
    """A module: patterns is {number: {(row, channel): (period, sample, fx, prm)}};
    samples is {slot (1-based): dict(data, finetune, volume, loop_start, loop_length)},
    lengths and loops in bytes (even)."""
    patterns = patterns or {}
    samples = samples or {}
    out = bytearray(b"test song".ljust(20, b"\0"))
    for slot in range(1, 32):
        s = samples.get(slot)
        if s is None:
            out += b"\0" * 22 + struct.pack(">HBBHH", 0, 0, 0, 0, 1)
            continue
        out += (b"smp%d" % slot).ljust(22, b"\0")
        out += struct.pack(">HBBHH", len(s["data"]) // 2, s.get("finetune", 0) & 15, s.get("volume", 64),
                           s.get("loop_start", 0) // 2, max(1, s.get("loop_length", 0) // 2))
    out += bytes([len(orders), restart])
    out += bytes(list(orders) + [0] * (128 - len(orders)))
    out += tag
    for p in range(max(orders) + 1):
        cells = patterns.get(p, {})
        for r in range(64):
            for c in range(channels):
                out += mod_cell(*cells.get((r, c), (0, 0, 0, 0)))
    for slot in range(1, 32):
        if slot in samples:
            out += samples[slot]["data"]
    return bytes(out)


def read_kmu(blob):
    magic, version, channels, scount, ocount, restart, pcount, dsize, reserved = struct.unpack_from(
        m2k.KMU_HEADER_STRUCT, blob, 0)
    pos = struct.calcsize(m2k.KMU_HEADER_STRUCT)
    samples = []
    for _ in range(scount):
        name, ft, vol, off, length, ls, ll = struct.unpack_from(m2k.KMU_SAMPLE_STRUCT, blob, pos)
        samples.append(dict(name=name.rstrip(b"\0"), finetune=ft, volume=vol, offset=off, length=length,
                            loop_start=ls, loop_length=ll))
        pos += struct.calcsize(m2k.KMU_SAMPLE_STRUCT)
    orders = list(blob[pos:pos + 128])[:ocount]
    pos += 128
    cells = blob[pos:pos + pcount * 64 * channels * 4]
    pos += len(cells)
    data = blob[pos:pos + dsize]
    return dict(magic=magic, version=version, channels=channels, restart=restart, patterns=pcount, reserved=reserved,
                samples=samples, orders=orders, cells=cells, data=data, size=len(blob),
                expected=pos + dsize)


def cell(kmu, pattern, row, channel):
    base = ((pattern * 64 + row) * kmu["channels"] + channel) * 4
    return tuple(kmu["cells"][base:base + 4])


class TestMusicPipeline(unittest.TestCase):
    def setUp(self):
        self.saw = bytes((i * 8 - 128) & 0xFF for i in range(32))
        self.mod = build_mod(
            patterns={
                0: {(0, 0): (428, 1, 0xC, 0x20), (1, 1): (214, 0, 0xE, 0x93), (2, 2): (0, 0, 0xE, 0x01),
                    (3, 3): (0, 0, 0xE, 0xF2), (4, 0): (431, 2, 0xF, 0x06)},
                2: {(0, 0): (113, 1, 0, 0x37), (63, 3): (856, 1, 0xB, 0)},
            },
            samples={
                1: dict(data=self.saw * 4, finetune=-3, volume=48, loop_start=32, loop_length=64),
                2: dict(data=bytes(range(10)), volume=70),
            })

    def test_header_tables_and_counts(self):
        blob = m2k.convert(self.mod)
        k = read_kmu(blob)
        self.assertEqual(k["magic"], b"KMUS")
        self.assertEqual(k["version"], 1)
        self.assertEqual(k["channels"], 4)
        self.assertEqual(k["reserved"], 0)
        self.assertEqual(k["size"], k["expected"])
        # Orders 0,2,0 use two patterns; 2 becomes 1.
        self.assertEqual(k["patterns"], 2)
        self.assertEqual(k["orders"], [0, 1, 0])
        # Restart 127 is out of range, so 0.
        self.assertEqual(k["restart"], 0)
        # The last slot referenced or with data is 2.
        self.assertEqual(len(k["samples"]), 2)

    def test_samples_trimmed_to_loop_and_clamped(self):
        k = read_kmu(m2k.convert(self.mod))
        s1, s2 = k["samples"]
        self.assertEqual(s1["finetune"], -3)
        self.assertEqual(s1["volume"], 48)
        self.assertEqual((s1["loop_start"], s1["loop_length"]), (32, 64))
        self.assertEqual(s1["length"], 96)  # nothing after the loop is kept
        self.assertEqual(k["data"][s1["offset"]:s1["offset"] + 96], (self.saw * 4)[:96])
        self.assertEqual(s2["volume"], 64)  # 70 clamped
        self.assertEqual((s2["loop_start"], s2["loop_length"]), (0, 0))
        self.assertEqual(s2["length"], 10)
        self.assertEqual(k["data"][s2["offset"]:s2["offset"] + 10], bytes(range(10)))

    def test_cells_notes_effects_and_removed_commands(self):
        k = read_kmu(m2k.convert(self.mod))
        self.assertEqual(cell(k, 0, 0, 0), (13, 1, 0xC, 0x20))        # 428 = C-2
        self.assertEqual(cell(k, 0, 1, 1), (25, 0, 0xE, 0x93))        # 214 = C-3; E9 kept
        self.assertEqual(cell(k, 0, 2, 2), (0, 0, 0, 0))              # E01: filter removed
        self.assertEqual(cell(k, 0, 3, 3), (0, 0, 0, 0))              # EF2: invert loop removed
        self.assertEqual(cell(k, 0, 4, 0), (13, 2, 0xF, 0x06))        # 431 -> nearest, 428
        self.assertEqual(cell(k, 1, 0, 0), (36, 1, 0, 0x37))          # 113 = B-3
        self.assertEqual(cell(k, 1, 63, 3), (1, 1, 0xB, 0))           # 856 = C-1
        self.assertEqual(cell(k, 0, 5, 0), (0, 0, 0, 0))

    def test_channel_counts(self):
        for tag, n in ((b"4CHN", 4), (b"6CHN", 6), (b"8CHN", 8), (b"M!K!", 4), (b"FLT4", 4)):
            k = read_kmu(m2k.convert(build_mod(channels=n, tag=tag, orders=(0,), restart=0,
                                               samples={1: dict(data=self.saw)})))
            self.assertEqual(k["channels"], n, tag)
            self.assertEqual(len(k["cells"]), 64 * n * 4)

    def test_refusals(self):
        with self.assertRaises(m2k.ModError):
            m2k.convert(build_mod(tag=b"FLT8"))
        with self.assertRaises(m2k.ModError):
            m2k.convert(build_mod(tag=b"XXXX"))
        with self.assertRaises(m2k.ModError):
            m2k.convert(b"\0" * 600)  # a 15-sample module is this short
        with self.assertRaises(m2k.ModError):
            m2k.convert(self.mod[:-100 - 4 * 64 * 4 * 3])  # cut inside the patterns
        zero_length = bytearray(self.mod)
        zero_length[950] = 0
        with self.assertRaises(m2k.ModError):
            m2k.convert(bytes(zero_length))

    def test_too_many_patterns(self):
        orders = tuple(range(65))
        with self.assertRaises(m2k.ModError):
            m2k.convert(build_mod(orders=orders, restart=0))
        # 64 distinct patterns still fit.
        k = read_kmu(m2k.convert(build_mod(orders=tuple(range(64)), restart=0)))
        self.assertEqual(k["patterns"], 64)

    def test_unused_pattern_dropped_and_restart_kept(self):
        k = read_kmu(m2k.convert(build_mod(orders=(0, 1, 2, 1), restart=1,
                                           patterns={2: {(0, 0): (428, 1, 0, 0)}},
                                           samples={1: dict(data=self.saw)})))
        self.assertEqual(k["orders"], [0, 1, 2, 1])
        self.assertEqual(k["restart"], 1)

    def test_command_line_writes_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "a.mod"
            dst = Path(tmp) / "a.kmu"
            src.write_bytes(self.mod)
            self.assertEqual(m2k.main([str(src), str(dst)]), 0)
            self.assertEqual(dst.read_bytes(), m2k.convert(self.mod))
            src.write_bytes(b"nope")
            self.assertEqual(m2k.main([str(src), str(dst)]), 1)


if __name__ == "__main__":
    unittest.main()
