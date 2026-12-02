#!/usr/bin/env python3
"""Build a .kpf (KPAL) palette file from a ramp JSON spec or the engine default palette.

Usage:
    make_palette.py spec.json [out.kpf] [--shading-levels N | --no-shading]
                    [--ramp-shading] [--bmp out.bmp] [--png swatch.png]
    make_palette.py --default [out.kpf] [--shading-levels N | --no-shading]
                    [--bmp out.bmp] [--png swatch.png]
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from kek_palette import (  # noqa: E402
    DEFAULT_PALETTE_666,
    KPF_SHADING_LEVELS_MAX,
    PaletteError,
    build_palette_from_spec,
    compute_shading_table,
    palette666_to_888,
    save_kpf,
    write_palette_bmp_256x1,
)

try:
    from PIL import Image
except ImportError:
    Image = None


def write_swatch_png(
    path: Path,
    palette666: list[tuple[int, int, int]],
    shading_table: bytes | None,
) -> None:
    if Image is None:
        raise PaletteError("Pillow is required to write --png swatch images (pip install pillow)")

    pal888 = palette666_to_888(palette666)
    cell = 16
    grid_w = 16 * cell
    grid_h = 16 * cell
    levels = len(shading_table) // 256 if shading_table else 0
    strip_row_h = 12
    gap = 8 if levels > 0 else 0
    total_h = grid_h + gap + levels * strip_row_h

    img = Image.new("RGB", (grid_w, total_h), (0, 0, 0))
    px = img.load()

    for idx in range(256):
        gx = (idx % 16) * cell
        gy = (idx // 16) * cell
        col = pal888[idx]
        for yy in range(gy, gy + cell):
            for xx in range(gx, gx + cell):
                px[xx, yy] = col

    if levels > 0 and shading_table is not None:
        top = grid_h + gap
        for lvl in range(levels):
            y0 = top + lvl * strip_row_h
            row_off = lvl * 256
            for idx in range(256):
                col = pal888[shading_table[row_off + idx]]
                for yy in range(y0, y0 + strip_row_h):
                    px[idx, yy] = col

    img.save(path, format="PNG")


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Build a .kpf (KPAL) palette file from a ramp JSON spec or the engine default palette."
    )
    parser.add_argument("spec", nargs="?", type=Path, help="Input ramp JSON spec")
    parser.add_argument("output", nargs="?", type=Path, help="Output .kpf path")
    parser.add_argument("-o", "--out", type=Path, dest="out_opt", help="Output .kpf path")
    parser.add_argument(
        "--default",
        action="store_true",
        help="Use the engine's built-in 256-color default palette instead of a JSON spec",
    )
    parser.add_argument(
        "--shading-levels",
        type=int,
        default=None,
        help=f"Shading levels to precompute (0..{KPF_SHADING_LEVELS_MAX}, default 4)",
    )
    parser.add_argument(
        "--no-shading",
        action="store_true",
        help="Do not store a precomputed shading table (shading_levels = 0)",
    )
    parser.add_argument(
        "--ramp-shading",
        action="store_true",
        help="Shade each ramp strictly within its own indices",
    )
    parser.add_argument("--bmp", type=Path, help="Also write a 256x1 BMP palette strip")
    parser.add_argument("--png", type=Path, help="Also write a 16x16 swatch PNG (+ shading rows)")
    return parser


def main() -> int:
    parser = build_arg_parser()
    args = parser.parse_args()

    if args.no_shading and args.shading_levels is not None:
        parser.error("--no-shading and --shading-levels cannot be used together")
    if args.default and args.spec is not None and args.output is not None:
        parser.error("Too many positional arguments with --default")
    if not args.default and args.spec is None:
        parser.error("Provide a ramp JSON spec or --default")

    shading_override = 0 if args.no_shading else args.shading_levels

    try:
        if args.default:
            # With --default, a single positional argument is the output .kpf path.
            out_path = args.out_opt or args.spec or Path("palette.kpf")
            levels = 4 if shading_override is None else shading_override
            palette666 = list(DEFAULT_PALETTE_666)
            shading = compute_shading_table(palette666, levels) if levels > 0 else None
        else:
            spec_path = args.spec
            out_path = args.out_opt or args.output or spec_path.with_suffix(".kpf")
            spec = json.loads(spec_path.read_text(encoding="utf-8"))
            palette666, shading = build_palette_from_spec(
                spec,
                shading_levels_override=shading_override,
                force_ramp_shading=args.ramp_shading,
            )

        out_path.parent.mkdir(parents=True, exist_ok=True)
        save_kpf(out_path, palette666, shading)

        if args.bmp is not None:
            args.bmp.parent.mkdir(parents=True, exist_ok=True)
            write_palette_bmp_256x1(args.bmp, palette666)

        if args.png is not None:
            args.png.parent.mkdir(parents=True, exist_ok=True)
            write_swatch_png(args.png, palette666, shading)
    except (OSError, ValueError, KeyError, PaletteError) as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1

    levels_written = len(shading) // 256 if shading else 0
    print(f"Wrote {out_path} (256 colors, shading_levels={levels_written})")
    if args.bmp is not None:
        print(f"Wrote {args.bmp} (256x1 BMP)")
    if args.png is not None:
        print(f"Wrote {args.png} (swatch PNG)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
