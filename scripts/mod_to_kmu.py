#!/usr/bin/env python3
"""Converts a ProTracker .mod into kek's .kmu song (docs/formats.md, KMU).

    python3 scripts/mod_to_kmu.py song.mod assets/music.kmu

Reads the 31-sample formats with 4, 6 or 8 channels (tags M.K., M!K!, FLT4,
4CHN, 6CHN, 8CHN). 15-sample Soundtracker modules and FLT8 (whose patterns are
stored in pairs) are refused. Standard library only.

What it does to the module:
- Patterns are unpacked into 4-byte cells, a note as an index 1..36 of
  ProTracker's period table (C-1 .. B-3) instead of a period; a period that is
  not in the table becomes the nearest note.
- Patterns the order list does not use are dropped and the rest renumbered in
  order of first use; the order list is cut at the song length.
- Sample data stops where its loop does (nothing beyond is ever played), and
  a sample of one word or less is an empty slot.
- E0x (the Amiga filter) and EFx (invert loop), which the player does not
  play, are removed.
- At most 64 patterns remain after dropping.
"""
import argparse
import struct
import sys
from pathlib import Path

KMU_MAGIC = b"KMUS"
KMU_VERSION = 1
KMU_HEADER_STRUCT = "<4sHBBBBHII"  # magic, version, channels, samples, orders, restart, patterns, data_size, reserved
KMU_SAMPLE_STRUCT = "<22sbBIIII"   # name, finetune, volume, data_offset, length, loop_start, loop_length
KMU_ROWS = 64
KMU_ORDERS_MAX = 128
KMU_PATTERNS_MAX = 64
KMU_SAMPLES_MAX = 31

# ProTracker's finetune-0 periods, C-1 .. B-3. The same row is the player's.
PERIODS = [
    856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453,
    428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,
    214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113,
]

TAGS = {
    b"M.K.": 4, b"M!K!": 4, b"FLT4": 4, b"4CHN": 4, b"6CHN": 6, b"8CHN": 8,
}

MOD_SAMPLES_AT = 20
MOD_SAMPLE_SIZE = 30
MOD_ORDERS_AT = 952
MOD_TAG_AT = 1080
MOD_PATTERNS_AT = 1084


class ModError(ValueError):
    pass


def period_to_note(period):
    """0 for no note, else the 1-based index of the nearest table period."""
    if period == 0:
        return 0
    best = min(range(len(PERIODS)), key=lambda i: abs(PERIODS[i] - period))
    return best + 1


def parse_mod(data):
    """Returns a dict: channels, samples (31 dicts), orders (cut), patterns
    (list of rows of cells, as used by the order list, original numbering)."""
    if len(data) < MOD_PATTERNS_AT:
        raise ModError("file too short for a 31-sample module")
    tag = bytes(data[MOD_TAG_AT:MOD_TAG_AT + 4])
    if tag == b"FLT8":
        raise ModError("FLT8 modules are not supported")
    if tag not in TAGS:
        raise ModError("unsupported module: tag %r is not M.K., M!K!, FLT4, 4CHN, 6CHN or 8CHN "
                       "(15-sample Soundtracker modules are not supported)" % tag)
    channels = TAGS[tag]

    song_length = data[MOD_ORDERS_AT - 2]
    restart = data[MOD_ORDERS_AT - 1]
    if song_length < 1 or song_length > KMU_ORDERS_MAX:
        raise ModError("song length %d is outside 1..128" % song_length)
    table = list(data[MOD_ORDERS_AT:MOD_ORDERS_AT + KMU_ORDERS_MAX])
    # ProTracker counts patterns from the whole table, not just the song length.
    pattern_count = max(table) + 1
    pattern_size = KMU_ROWS * channels * 4
    samples_at = MOD_PATTERNS_AT + pattern_count * pattern_size
    if len(data) < samples_at:
        raise ModError("file ends inside the patterns")

    samples = []
    for i in range(KMU_SAMPLES_MAX):
        off = MOD_SAMPLES_AT + i * MOD_SAMPLE_SIZE
        name = bytes(data[off:off + 22]).split(b"\0", 1)[0]
        length, finetune, volume, loop_start, loop_length = struct.unpack(">HBBHH", data[off + 22:off + 30])
        finetune &= 15
        if finetune > 7:
            finetune -= 16
        samples.append({
            "name": name, "length": length * 2, "finetune": finetune,
            "volume": min(volume, 64), "loop_start": loop_start * 2,
            "loop_length": loop_length * 2, "data": b"",
        })
    pos = samples_at
    for s in samples:
        s["data"] = bytes(data[pos:pos + s["length"]])
        # A module cut short has its last sample cut short.
        s["length"] = len(s["data"])
        pos += len(s["data"])

    patterns = []
    for p in range(pattern_count):
        base = MOD_PATTERNS_AT + p * pattern_size
        rows = []
        for r in range(KMU_ROWS):
            cells = []
            for c in range(channels):
                b0, b1, b2, b3 = data[base + (r * channels + c) * 4:base + (r * channels + c) * 4 + 4]
                period = ((b0 & 0x0F) << 8) | b1
                sample = (b0 & 0xF0) | (b2 >> 4)
                if sample > KMU_SAMPLES_MAX:
                    raise ModError("pattern %d row %d channel %d names sample %d" % (p, r, c, sample))
                cells.append([period_to_note(period), sample, b2 & 0x0F, b3])
            rows.append(cells)
        patterns.append(rows)

    return {
        "channels": channels, "samples": samples, "patterns": patterns,
        "orders": table[:song_length], "restart": restart,
    }


def prepare(mod):
    """Drops what the player cannot use or does not need. Returns the same
    structure with renumbered patterns, trimmed samples and clean effects."""
    orders = mod["orders"]
    used = []
    for o in orders:
        if o not in used:
            used.append(o)
    if len(used) > KMU_PATTERNS_MAX:
        raise ModError("%d patterns are used; the limit is %d" % (len(used), KMU_PATTERNS_MAX))
    remap = {old: new for new, old in enumerate(used)}
    patterns = []
    for old in used:
        rows = []
        for row in mod["patterns"][old]:
            cells = []
            for note, sample, fx, prm in row:
                if fx == 0x0E and (prm >> 4) in (0x0, 0xF):
                    fx, prm = 0, 0
                cells.append((note, sample, fx, prm))
            rows.append(cells)
        patterns.append(rows)

    samples = []
    for s in mod["samples"]:
        s = dict(s)
        length = s["length"]
        loop_start, loop_length = s["loop_start"], s["loop_length"]
        if loop_length <= 2 or loop_start >= length:
            loop_start = loop_length = 0
        elif loop_start + loop_length > length:
            loop_length = length - loop_start
            if loop_length < 2:
                loop_start = loop_length = 0
        if loop_length:
            length = loop_start + loop_length
        if length <= 2:
            length = loop_start = loop_length = 0
        s["data"] = s["data"][:length]
        s["length"] = length
        s["loop_start"], s["loop_length"] = loop_start, loop_length
        samples.append(s)

    referenced = 0
    for rows in patterns:
        for row in rows:
            for _, sample, _, _ in row:
                referenced = max(referenced, sample)
    last_with_data = max([i + 1 for i, s in enumerate(samples) if s["length"]] + [0])
    samples_count = max(1, referenced, last_with_data)

    restart = mod["restart"]
    if restart >= len(orders):
        restart = 0
    return {
        "channels": mod["channels"], "samples": samples[:samples_count],
        "patterns": patterns, "orders": [remap[o] for o in orders], "restart": restart,
    }


def build_kmu(song):
    """song as prepare() returns it; the bytes of the .kmu."""
    samples = song["samples"]
    payload = bytearray()
    entries = bytearray()
    for s in samples:
        offset = len(payload)
        payload += s["data"]
        entries += struct.pack(KMU_SAMPLE_STRUCT, s["name"][:22].ljust(22, b"\0"), s["finetune"], s["volume"],
                               offset if s["length"] else 0, s["length"], s["loop_start"], s["loop_length"])
    order_bytes = bytes(song["orders"]).ljust(KMU_ORDERS_MAX, b"\0")
    cells = bytearray()
    for rows in song["patterns"]:
        for row in rows:
            for note, sample, fx, prm in row:
                cells += bytes((note, sample, fx, prm))
    header = struct.pack(KMU_HEADER_STRUCT, KMU_MAGIC, KMU_VERSION, song["channels"], len(samples),
                         len(song["orders"]), song["restart"], len(song["patterns"]), len(payload), 0)
    return bytes(header + entries + order_bytes + cells + payload)


def convert(mod_bytes):
    return build_kmu(prepare(parse_mod(mod_bytes)))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("mod", help="input .mod")
    ap.add_argument("kmu", help="output .kmu")
    args = ap.parse_args(argv)
    try:
        out = convert(Path(args.mod).read_bytes())
    except ModError as err:
        print("mod_to_kmu: %s: %s" % (args.mod, err), file=sys.stderr)
        return 1
    Path(args.kmu).write_bytes(out)
    print("%s: %d bytes" % (args.kmu, len(out)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
