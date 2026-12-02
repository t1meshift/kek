#!/usr/bin/env python3
"""Shared palette loading, conversion, shading, and .kpf (KPAL) I/O for kek scripts."""

from __future__ import annotations

import json
import re
import struct
from pathlib import Path

try:
    from PIL import Image
except ImportError:
    Image = None

KPF_MAGIC = b"KPAL"
KPF_VERSION = 1
KPF_SHADING_LEVELS_MAX = 64
KPF_HEADER_STRUCT = struct.Struct("<4sHHI")
assert KPF_HEADER_STRUCT.size == 12

_DEFAULT_PALETTE_C_PATH = Path(__file__).resolve().parent.parent / "kek" / "kek_palette.c"


class PaletteError(Exception):
    pass


def rgb666_to_rgb888(v: int) -> int:
    return round(v * 255 / 63)


def rgb888_to_rgb666(v: int) -> int:
    return max(0, min(63, round(v * 63 / 255)))


def palette666_to_888(palette666: list[tuple[int, int, int]]) -> list[tuple[int, int, int]]:
    return [
        (rgb666_to_rgb888(r), rgb666_to_rgb888(g), rgb666_to_rgb888(b))
        for r, g, b in palette666
    ]


def palette888_to_666(palette888: list[tuple[int, int, int]]) -> list[tuple[int, int, int]]:
    return [
        (rgb888_to_rgb666(r), rgb888_to_rgb666(g), rgb888_to_rgb666(b))
        for r, g, b in palette888
    ]


def validate_palette666(palette666: list[tuple[int, int, int]]) -> list[tuple[int, int, int]]:
    if len(palette666) != 256:
        raise PaletteError(f"Expected 256 palette entries, got {len(palette666)}")
    out: list[tuple[int, int, int]] = []
    for i, entry in enumerate(palette666):
        if len(entry) != 3:
            raise PaletteError(f"Palette entry {i} must have 3 channels, got {entry!r}")
        r, g, b = int(entry[0]), int(entry[1]), int(entry[2])
        if not (0 <= r <= 63 and 0 <= g <= 63 and 0 <= b <= 63):
            raise PaletteError(f"Palette entry {i} = {(r, g, b)} is outside 0..63 VGA DAC range")
        out.append((r, g, b))
    return out


def load_default_palette_from_c(c_path: Path = _DEFAULT_PALETTE_C_PATH) -> list[tuple[int, int, int]]:
    text = c_path.read_text(encoding="utf-8")
    marker = "KEK_DEFAULT_PALETTE[256]"
    pos = text.find(marker)
    if pos < 0:
        raise PaletteError(f"Could not find {marker} in {c_path}")
    end = text.find("};", pos)
    if end < 0:
        raise PaletteError(f"Could not find end of {marker} in {c_path}")
    block = text[pos:end]
    matches = re.findall(r"\{\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\}", block)
    entries = [(int(r), int(g), int(b)) for r, g, b in matches]
    return validate_palette666(entries)


DEFAULT_PALETTE_666 = load_default_palette_from_c()
DEFAULT_PALETTE_888 = palette666_to_888(DEFAULT_PALETTE_666)


def build_exact_palette_lookup_first_match(
    palette888: list[tuple[int, int, int]]
) -> dict[tuple[int, int, int], int]:
    lookup: dict[tuple[int, int, int], int] = {}
    for i, rgb in enumerate(palette888):
        lookup.setdefault(rgb, i)
    return lookup


def nearest_palette_index(
    rgb: tuple[int, int, int],
    palette888: list[tuple[int, int, int]],
) -> int:
    r, g, b = rgb
    best_index = 0
    best_dist = None
    for i, (pr, pg, pb) in enumerate(palette888):
        dr = r - pr
        dg = g - pg
        db = b - pb
        dist = dr * dr + dg * dg + db * db
        if best_dist is None or dist < best_dist:
            best_dist = dist
            best_index = i
    return best_index


def nearest_palette_index_666(
    rgb666: tuple[int, int, int],
    palette666: list[tuple[int, int, int]],
    candidates: list[int] | None = None,
) -> int:
    """Exact match to kek_palette_nearest_color() in kek/kek_palette.c."""
    r, g, b = rgb666
    best_index = 0 if candidates is None else candidates[0]
    best_dist = None
    indices = range(256) if candidates is None else candidates
    for i in indices:
        pr, pg, pb = palette666[i]
        dr = r - pr
        dg = g - pg
        db = b - pb
        dist = 3 * dr * dr + 4 * dg * dg + 2 * db * db
        if best_dist is None or dist < best_dist:
            best_dist = dist
            best_index = i
    return best_index


def compute_shading_table(palette666: list[tuple[int, int, int]], levels: int = 4) -> bytes:
    """Exact match to kek_palette_calculate_shading() in kek/kek_palette.c."""
    pal = validate_palette666(palette666)
    if not (0 <= levels <= KPF_SHADING_LEVELS_MAX):
        raise PaletteError(f"shading levels must be 0..{KPF_SHADING_LEVELS_MAX}, got {levels}")
    if levels == 0:
        return b""

    table = bytearray(256 * levels)
    table[0:256] = bytes(range(256))
    for i in range(1, levels):
        num = levels - i
        den = levels
        base = 256 * i
        for j in range(256):
            r, g, b = pal[j]
            target = ((r * num) // den, (g * num) // den, (b * num) // den)
            table[base + j] = nearest_palette_index_666(target, pal)
    return bytes(table)


def save_kpf(
    path: str | Path,
    palette666: list[tuple[int, int, int]],
    shading_table: bytes | bytearray | None = None,
) -> None:
    pal = validate_palette666(palette666)
    if shading_table is None or len(shading_table) == 0:
        shading_levels = 0
        shading_bytes = b""
    else:
        shading_bytes = bytes(shading_table)
        if len(shading_bytes) % 256 != 0:
            raise PaletteError(
                f"shading_table length must be a multiple of 256, got {len(shading_bytes)}"
            )
        shading_levels = len(shading_bytes) // 256
        if not (1 <= shading_levels <= KPF_SHADING_LEVELS_MAX):
            raise PaletteError(
                f"shading_levels must be 1..{KPF_SHADING_LEVELS_MAX}, got {shading_levels}"
            )

    header = KPF_HEADER_STRUCT.pack(KPF_MAGIC, KPF_VERSION, shading_levels, 0)
    palette_bytes = bytes(c for r, g, b in pal for c in (r, g, b))
    Path(path).write_bytes(header + palette_bytes + shading_bytes)


def load_kpf(path: str | Path) -> tuple[list[tuple[int, int, int]], bytes | None]:
    data = Path(path).read_bytes()
    if len(data) < KPF_HEADER_STRUCT.size + 768:
        raise PaletteError(f"{path}: file too short for KPF header and palette ({len(data)} bytes)")
    magic, version, shading_levels, _reserved = KPF_HEADER_STRUCT.unpack_from(data, 0)
    if magic != KPF_MAGIC:
        raise PaletteError(f"{path}: bad magic {magic!r}, expected {KPF_MAGIC!r}")
    if version != KPF_VERSION:
        raise PaletteError(f"{path}: unsupported version {version}, expected {KPF_VERSION}")
    if shading_levels > KPF_SHADING_LEVELS_MAX:
        raise PaletteError(
            f"{path}: shading_levels {shading_levels} exceeds {KPF_SHADING_LEVELS_MAX}"
        )
    expected_size = KPF_HEADER_STRUCT.size + 768 + shading_levels * 256
    if len(data) != expected_size:
        raise PaletteError(f"{path}: expected {expected_size} bytes, got {len(data)}")

    offset = KPF_HEADER_STRUCT.size
    palette666: list[tuple[int, int, int]] = []
    for i in range(256):
        r = data[offset + i * 3 + 0]
        g = data[offset + i * 3 + 1]
        b = data[offset + i * 3 + 2]
        palette666.append((r, g, b))
    palette666 = validate_palette666(palette666)
    shading = data[offset + 768:] if shading_levels > 0 else None
    return palette666, shading


def _parse_color_to_666(color: object, *, is_6bit: bool = False) -> tuple[int, int, int]:
    if isinstance(color, str):
        s = color.strip()
        if s.startswith("#"):
            s = s[1:]
        if len(s) == 6:
            r8 = int(s[0:2], 16)
            g8 = int(s[2:4], 16)
            b8 = int(s[4:6], 16)
        elif len(s) == 3:
            r8 = int(s[0] * 2, 16)
            g8 = int(s[1] * 2, 16)
            b8 = int(s[2] * 2, 16)
        else:
            raise PaletteError(f"Invalid hex color {color!r}")
        if is_6bit:
            raise PaletteError(f"Hex color {color!r} cannot be used with 6-bit channel mode")
        return (rgb888_to_rgb666(r8), rgb888_to_rgb666(g8), rgb888_to_rgb666(b8))

    if isinstance(color, (list, tuple)) and len(color) == 3:
        r, g, b = (int(color[0]), int(color[1]), int(color[2]))
        if is_6bit:
            if not (0 <= r <= 63 and 0 <= g <= 63 and 0 <= b <= 63):
                raise PaletteError(f"6-bit color {color!r} must be in 0..63")
            return (r, g, b)
        if not (0 <= r <= 255 and 0 <= g <= 255 and 0 <= b <= 255):
            raise PaletteError(f"8-bit color {color!r} must be in 0..255")
        return (rgb888_to_rgb666(r), rgb888_to_rgb666(g), rgb888_to_rgb666(b))

    raise PaletteError(f"Color must be [r, g, b] or '#RRGGBB', got {color!r}")


def _interpolate_ramp_666(keyframes: list[tuple[int, int, int]], count: int) -> list[tuple[int, int, int]]:
    if count < 1:
        raise PaletteError(f"Ramp count must be >= 1, got {count}")
    if not keyframes:
        raise PaletteError("Ramp must define at least 1 keyframe color")
    if len(keyframes) == 1 or count == 1:
        return [keyframes[0]] * count

    out: list[tuple[int, int, int]] = []
    segs = len(keyframes) - 1
    for i in range(count):
        t = i / (count - 1)
        pos = t * segs
        k = min(int(pos), segs - 1)
        frac = pos - k
        c0 = keyframes[k]
        c1 = keyframes[k + 1]
        out.append((
            max(0, min(63, round(c0[0] + (c1[0] - c0[0]) * frac))),
            max(0, min(63, round(c0[1] + (c1[1] - c0[1]) * frac))),
            max(0, min(63, round(c0[2] + (c1[2] - c0[2]) * frac))),
        ))
    return out


def build_palette_from_spec(
    spec: dict,
    *,
    shading_levels_override: int | None = None,
    force_ramp_shading: bool = False,
) -> tuple[list[tuple[int, int, int]], bytes | None]:
    if not isinstance(spec, dict):
        raise PaletteError("Palette JSON spec must be an object")

    color_range = spec.get("range", "8bit")
    if color_range not in ("8bit", "6bit"):
        raise PaletteError(f"Unsupported range {color_range!r}; expected '8bit' or '6bit'")
    is_6bit = color_range == "6bit"

    palette: list[tuple[int, int, int]] = [(0, 0, 0)] * 256
    allocated = [False] * 256

    def assign(idx: int, color666: tuple[int, int, int], owner: str) -> None:
        if not (0 <= idx <= 255):
            raise PaletteError(f"{owner}: index {idx} is out of 0..255")
        if allocated[idx]:
            raise PaletteError(f"{owner}: palette index {idx} is already allocated")
        allocated[idx] = True
        palette[idx] = color666

    fixed = spec.get("fixed", {})
    if isinstance(fixed, dict):
        for k, val in fixed.items():
            idx = int(k)
            assign(idx, _parse_color_to_666(val, is_6bit=is_6bit), f"fixed[{k!r}]")
    elif isinstance(fixed, list):
        for item in fixed:
            if not isinstance(item, dict) or "index" not in item or "color" not in item:
                raise PaletteError(f"fixed list item must have 'index' and 'color': {item!r}")
            idx = int(item["index"])
            assign(idx, _parse_color_to_666(item["color"], is_6bit=is_6bit), f"fixed[{idx}]")
    elif fixed is not None:
        raise PaletteError("'fixed' must be an object or list")

    ramps_raw = spec.get("ramps", [])
    if not isinstance(ramps_raw, list):
        raise PaletteError("'ramps' must be a list")

    placed_ramps: list[tuple[dict, list[int]]] = []
    deferred_ramps: list[dict] = []

    for i, ramp in enumerate(ramps_raw):
        if not isinstance(ramp, dict):
            raise PaletteError(f"ramps[{i}] must be an object")
        if "start" in ramp and ramp["start"] is not None:
            name = ramp.get("name", f"ramps[{i}]")
            start = int(ramp["start"])
            count = int(ramp["count"])
            keyframes = [_parse_color_to_666(c, is_6bit=is_6bit) for c in ramp["colors"]]
            colors = _interpolate_ramp_666(keyframes, count)
            indices = list(range(start, start + count))
            for idx, col in zip(indices, colors):
                assign(idx, col, f"ramp {name!r}")
            placed_ramps.append((ramp, indices))
        else:
            deferred_ramps.append(ramp)

    cursor = 0
    for i, ramp in enumerate(deferred_ramps):
        name = ramp.get("name", f"ramp_{i}")
        count = int(ramp["count"])
        keyframes = [_parse_color_to_666(c, is_6bit=is_6bit) for c in ramp["colors"]]
        colors = _interpolate_ramp_666(keyframes, count)
        start = None
        while cursor + count <= 256:
            if not any(allocated[cursor:cursor + count]):
                start = cursor
                cursor += count
                break
            cursor += 1
        if start is None:
            raise PaletteError(f"ramp {name!r} of size {count} does not fit in remaining palette slots")
        indices = list(range(start, start + count))
        for idx, col in zip(indices, colors):
            assign(idx, col, f"ramp {name!r}")
        placed_ramps.append((ramp, indices))

    levels = spec.get("shading_levels", 4) if shading_levels_override is None else shading_levels_override
    levels = int(levels)
    if not (0 <= levels <= KPF_SHADING_LEVELS_MAX):
        raise PaletteError(f"shading_levels must be 0..{KPF_SHADING_LEVELS_MAX}, got {levels}")

    if levels == 0:
        return palette, None

    table = bytearray(compute_shading_table(palette, levels))

    for ramp, indices in placed_ramps:
        shade_mode = ramp.get("shade")
        use_ramp_shading = force_ramp_shading or shade_mode == "ramp" or bool(ramp.get("self_shade", False))
        if not use_ramp_shading:
            continue
        candidates = list(indices)
        if "shade_to" in ramp and ramp["shade_to"] is not None:
            extra = int(ramp["shade_to"])
            if not (0 <= extra <= 255):
                raise PaletteError(f"shade_to index {extra} out of 0..255")
            if extra not in candidates:
                candidates.append(extra)
        for lvl in range(1, levels):
            num = levels - lvl
            den = levels
            row_off = 256 * lvl
            for idx in indices:
                r, g, b = palette[idx]
                target = ((r * num) // den, (g * num) // den, (b * num) // den)
                table[row_off + idx] = nearest_palette_index_666(target, palette, candidates)

    overrides = spec.get("shading_overrides")
    if overrides:
        if not isinstance(overrides, dict):
            raise PaletteError("'shading_overrides' must be an object")
        for key, value in overrides.items():
            if ":" in str(key):
                idx_s, lvl_s = str(key).split(":", 1)
                idx, lvl = int(idx_s), int(lvl_s)
                target_idx = int(value)
                if not (0 <= idx <= 255 and 0 <= lvl < levels and 0 <= target_idx <= 255):
                    raise PaletteError(f"Invalid shading override {key!r}: {value!r}")
                table[256 * lvl + idx] = target_idx
            else:
                idx = int(key)
                if not (0 <= idx <= 255) or not isinstance(value, list):
                    raise PaletteError(f"Invalid shading override {key!r}: {value!r}")
                if len(value) == levels:
                    for lvl, target_idx in enumerate(value):
                        t = int(target_idx)
                        if not (0 <= t <= 255):
                            raise PaletteError(f"Invalid target index {t} in shading override {key!r}")
                        table[256 * lvl + idx] = t
                elif len(value) == levels - 1:
                    for offset_lvl, target_idx in enumerate(value, start=1):
                        t = int(target_idx)
                        if not (0 <= t <= 255):
                            raise PaletteError(f"Invalid target index {t} in shading override {key!r}")
                        table[256 * offset_lvl + idx] = t
                else:
                    raise PaletteError(
                        f"shading_overrides[{key!r}] must have {levels} or {levels - 1} entries, got {len(value)}"
                    )

    return palette, bytes(table)


def _load_palette_from_bmp_fallback(path: Path) -> list[tuple[int, int, int]]:
    data = path.read_bytes()
    if len(data) < 54 or data[:2] != b"BM":
        raise PaletteError(f"{path}: not a BMP file")
    bf_off_bits = struct.unpack_from("<I", data, 10)[0]
    dib_size = struct.unpack_from("<I", data, 14)[0]
    if dib_size != 40:
        raise PaletteError(f"{path}: unsupported BMP DIB header size {dib_size}")
    width, height_signed, _planes, bpp, compression, _img_size, _xppm, _yppm, clr_used, _clr_imp = struct.unpack_from(
        "<iiHHIIiiII", data, 18
    )
    if compression != 0:
        raise PaletteError(f"{path}: compressed BMP is not supported without Pillow")
    height = abs(height_signed)
    if bpp == 8:
        entries = clr_used if clr_used != 0 else 256
        pal_off = 14 + dib_size
        pal = []
        for i in range(min(entries, 256)):
            b, g, r, _ = struct.unpack_from("<BBBB", data, pal_off + i * 4)
            pal.append((rgb888_to_rgb666(r), rgb888_to_rgb666(g), rgb888_to_rgb666(b)))
        while len(pal) < 256:
            pal.append((0, 0, 0))
        return pal
    if bpp == 24 and width * height == 256:
        stride = ((width * 3 + 3) // 4) * 4
        rows: list[list[tuple[int, int, int]]] = []
        for y in range(height):
            row_off = bf_off_bits + y * stride
            row = []
            for x in range(width):
                b, g, r = data[row_off + x * 3:row_off + x * 3 + 3]
                row.append((rgb888_to_rgb666(r), rgb888_to_rgb666(g), rgb888_to_rgb666(b)))
            rows.append(row)
        if height_signed > 0:
            rows.reverse()
        return [px for row in rows for px in row]
    raise PaletteError(f"{path}: Pillow is required to read this BMP format")


def _load_palette_from_image(path: Path) -> list[tuple[int, int, int]]:
    if Image is None:
        if path.suffix.lower() == ".bmp":
            return _load_palette_from_bmp_fallback(path)
        raise PaletteError("Pillow is required to read PNG/BMP palettes (pip install pillow)")

    with Image.open(path) as img:
        if img.mode == "P":
            raw_pal = img.getpalette() or []
            entries: list[tuple[int, int, int]] = []
            for i in range(0, min(len(raw_pal), 256 * 3), 3):
                r, g, b = raw_pal[i:i + 3]
                entries.append((rgb888_to_rgb666(r), rgb888_to_rgb666(g), rgb888_to_rgb666(b)))
            while len(entries) < 256:
                entries.append((0, 0, 0))
            return validate_palette666(entries)

        w, h = img.size
        if w * h == 256:
            rgb_img = img.convert("RGB")
            pixels = rgb_img.get_flattened_data() if hasattr(rgb_img, "get_flattened_data") else rgb_img.getdata()
            entries = [
                (rgb888_to_rgb666(r), rgb888_to_rgb666(g), rgb888_to_rgb666(b))
                for (r, g, b) in pixels
            ]
            return validate_palette666(entries)

    raise PaletteError(
        f"{path}: expected an indexed PNG/BMP or a 256-pixel palette strip/grid, got {w}x{h} {img.mode}"
    )


def load_palette_666(path: str | Path) -> list[tuple[int, int, int]]:
    p = Path(path)
    suffix = p.suffix.lower()
    if suffix == ".kpf":
        palette666, _ = load_kpf(p)
        return palette666
    if suffix == ".json":
        spec = json.loads(p.read_text(encoding="utf-8"))
        palette666, _ = build_palette_from_spec(spec, shading_levels_override=0)
        return palette666
    if suffix in (".png", ".bmp"):
        return _load_palette_from_image(p)
    raise PaletteError(f"{path}: unsupported palette format {suffix!r} (expected .kpf, .json, .png, or .bmp)")


def load_palette(path: str | Path) -> list[tuple[int, int, int]]:
    """Load a 256-entry RGB888 palette (quantized to 6-bit VGA DAC) from .kpf, .json, .png, or .bmp."""
    return palette666_to_888(load_palette_666(path))


def write_palette_bmp_256x1(path: str | Path, palette666: list[tuple[int, int, int]]) -> None:
    pal = validate_palette666(palette666)
    width = 256
    height = 1
    row = bytearray()
    for r6, g6, b6 in pal:
        row.extend((rgb666_to_rgb888(b6), rgb666_to_rgb888(g6), rgb666_to_rgb888(r6)))
    while len(row) % 4 != 0:
        row.append(0)

    file_header_size = 14
    dib_header_size = 40
    pixel_offset = file_header_size + dib_header_size
    file_size = pixel_offset + len(row)

    with Path(path).open("wb") as f:
        f.write(b"BM")
        f.write(struct.pack("<I", file_size))
        f.write(struct.pack("<HH", 0, 0))
        f.write(struct.pack("<I", pixel_offset))
        f.write(struct.pack("<I", dib_header_size))
        f.write(struct.pack("<i", width))
        f.write(struct.pack("<i", height))
        f.write(struct.pack("<H", 1))
        f.write(struct.pack("<H", 24))
        f.write(struct.pack("<I", 0))
        f.write(struct.pack("<I", len(row)))
        f.write(struct.pack("<i", 2835))
        f.write(struct.pack("<i", 2835))
        f.write(struct.pack("<I", 0))
        f.write(struct.pack("<I", 0))
        f.write(row)
