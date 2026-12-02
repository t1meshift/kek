#!/usr/bin/env python3
import argparse
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from kek_palette import (  # noqa: E402
    DEFAULT_PALETTE_666,
    DEFAULT_PALETTE_888,
    build_exact_palette_lookup_first_match,
    load_palette,
    nearest_palette_index,
    palette666_to_888,
    rgb666_to_rgb888,
)

KIF_MAGIC = b"KIMG"
KIF_VERSION = 1
KIF_ENCODING_RAW = 0

BMP_FILE_HEADER_STRUCT = struct.Struct("<2sIHHI")
BMP_INFO_HEADER_SIZE_STRUCT = struct.Struct("<I")
BMP_INFO_HEADER_STRUCT = struct.Struct("<IiiHHIIiiII")
BMP_PALETTE_ENTRY_STRUCT = struct.Struct("<BBBB")  # B, G, R, reserved

KIF_HEADER_STRUCT = struct.Struct("<4sHHHB5x")
# magic[4], version(u16), width(u16), height(u16), encoding(u8), reserved[5]

# Re-exported from kek_palette.py (single source of truth in kek/kek_palette.c)
# for callers importing ENGINE_PALETTE_666 / ENGINE_PALETTE_888 directly.
ENGINE_PALETTE_666 = DEFAULT_PALETTE_666
ENGINE_PALETTE_888 = DEFAULT_PALETTE_888


class ConversionError(Exception):
    pass


def read_exact(f, n: int) -> bytes:
    data = f.read(n)
    if len(data) != n:
        raise ConversionError(f"Unexpected EOF while reading {n} bytes")
    return data


def print_unique_remap_info(
    bmp_palette: list[tuple[int, int, int]],
    remap_table: list[int],
    target_palette_888: list[tuple[int, int, int]],
) -> None:
    groups: dict[tuple[tuple[int, int, int], int], list[int]] = {}

    for bmp_index, bmp_rgb in enumerate(bmp_palette):
        engine_index = remap_table[bmp_index]
        key = (bmp_rgb, engine_index)
        groups.setdefault(key, []).append(bmp_index)

    print("Unique palette remaps:")
    for (bmp_rgb, engine_index), bmp_indices in groups.items():
        engine_rgb = target_palette_888[engine_index]
        print(
            f"  BMP {bmp_rgb} at indices {bmp_indices} -> "
            f"palette[{engine_index}] {engine_rgb}"
        )


def load_bmp_8bit_and_remap(
    path: Path,
    *,
    nearest: bool = False,
    palette_888: list[tuple[int, int, int]] | None = None,
) -> tuple[int, int, bytearray]:
    target_palette = ENGINE_PALETTE_888 if palette_888 is None else palette_888
    exact_lookup = build_exact_palette_lookup_first_match(target_palette)

    with path.open("rb") as f:
        file_header = read_exact(f, BMP_FILE_HEADER_STRUCT.size)
        bf_type, bf_size, bf_reserved1, bf_reserved2, bf_off_bits = BMP_FILE_HEADER_STRUCT.unpack(file_header)

        if bf_type != b"BM":
            raise ConversionError("Not a BMP file")

        dib_size_data = read_exact(f, BMP_INFO_HEADER_SIZE_STRUCT.size)
        (dib_size,) = BMP_INFO_HEADER_SIZE_STRUCT.unpack(dib_size_data)

        if dib_size != 40:
            raise ConversionError(
                f"Unsupported BMP DIB header size: {dib_size}. "
                "Only BITMAPINFOHEADER (40 bytes) is supported."
            )

        rest = read_exact(f, dib_size - 4)
        dib = dib_size_data + rest

        (
            bi_size,
            bi_width,
            bi_height,
            bi_planes,
            bi_bit_count,
            bi_compression,
            bi_size_image,
            bi_x_pels_per_meter,
            bi_y_pels_per_meter,
            bi_clr_used,
            bi_clr_important,
        ) = BMP_INFO_HEADER_STRUCT.unpack(dib)

        if bi_planes != 1:
            raise ConversionError(f"Unsupported BMP planes count: {bi_planes}")

        if bi_bit_count != 8:
            raise ConversionError(f"Unsupported BMP bit depth: {bi_bit_count}. Expected 8-bit BMP.")

        if bi_compression != 0:
            raise ConversionError(
                f"Unsupported BMP compression: {bi_compression}. "
                "Only uncompressed 8-bit BMP (BI_RGB) is supported."
            )

        width = bi_width
        height_signed = bi_height
        if width <= 0 or height_signed == 0:
            raise ConversionError(f"Invalid BMP dimensions: {width}x{height_signed}")

        top_down = height_signed < 0
        height = abs(height_signed)

        if width > 1024 or height > 1024:
            raise ConversionError(f"BMP dimensions {width}x{height} exceed KIF limit of 1024x1024")

        palette_entries = bi_clr_used if bi_clr_used != 0 else 256
        if palette_entries > 256:
            raise ConversionError(f"Invalid BMP palette size: {palette_entries}")

        bmp_palette: list[tuple[int, int, int]] = []
        for _ in range(palette_entries):
            b, g, r, _reserved = BMP_PALETTE_ENTRY_STRUCT.unpack(
                read_exact(f, BMP_PALETTE_ENTRY_STRUCT.size)
            )
            bmp_palette.append((r, g, b))

        if len(bmp_palette) < 256:
            bmp_palette.extend([(0, 0, 0)] * (256 - len(bmp_palette)))

        remap_table = [0] * 256
        for bmp_index, rgb in enumerate(bmp_palette):
            if rgb in exact_lookup:
                remap_table[bmp_index] = exact_lookup[rgb]
            else:
                if not nearest:
                    raise ConversionError(
                        f"BMP palette color at index {bmp_index} = {rgb} "
                        "does not exist in target palette exactly. "
                        "Use --nearest to allow approximate remapping."
                    )
                remap_table[bmp_index] = nearest_palette_index(rgb, target_palette)

        print_unique_remap_info(bmp_palette, remap_table, target_palette)

        f.seek(bf_off_bits)

        row_stride = ((width + 3) // 4) * 4
        rows: list[bytearray] = []

        for _ in range(height):
            src_row = read_exact(f, row_stride)[:width]
            dst_row = bytearray(remap_table[p] for p in src_row)
            rows.append(dst_row)

        if not top_down:
            rows.reverse()

        pixels = bytearray(width * height)
        for y in range(height):
            start = y * width
            pixels[start:start + width] = rows[y]

        return width, height, pixels


def save_kif(path: Path, width: int, height: int, pixels: bytearray) -> None:
    if not (1 <= width <= 1024 and 1 <= height <= 1024):
        raise ConversionError(f"Invalid KIF size: {width}x{height}")

    if len(pixels) != width * height:
        raise ConversionError(
            f"Pixel buffer size mismatch: got {len(pixels)}, expected {width * height}"
        )

    header = KIF_HEADER_STRUCT.pack(
        KIF_MAGIC,
        KIF_VERSION,
        width,
        height,
        KIF_ENCODING_RAW,
    )

    with path.open("wb") as f:
        f.write(header)
        f.write(pixels)


def convert_bmp_to_kif(
    src_path: Path,
    dst_path: Path,
    *,
    nearest: bool = False,
    palette_888: list[tuple[int, int, int]] | None = None,
    palette_path: Path | str | None = None,
) -> None:
    if palette_888 is None and palette_path is not None:
        palette_888 = load_palette(palette_path)
    width, height, pixels = load_bmp_8bit_and_remap(src_path, nearest=nearest, palette_888=palette_888)
    save_kif(dst_path, width, height, pixels)


def main() -> int:
    parser = argparse.ArgumentParser(description="Convert an 8-bit BMP to KIF.")
    parser.add_argument("input", type=Path, help="Input 8-bit BMP file")
    parser.add_argument("output", type=Path, nargs="?", help="Output .kif file")
    parser.add_argument("--nearest", action="store_true", help="Allow approximate palette remapping")
    parser.add_argument("--palette", type=Path, help="Target palette file (.kpf, .json, .png, or .bmp)")
    args = parser.parse_args()

    src_path = args.input
    dst_path = args.output if args.output is not None else src_path.with_suffix(".kif")

    try:
        convert_bmp_to_kif(src_path, dst_path, nearest=args.nearest, palette_path=args.palette)
    except Exception as e:
        print(f"Error: {e}", file=sys.stderr)
        return 1

    print(f"Converted {src_path} -> {dst_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
