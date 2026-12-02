#!/usr/bin/env python3
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from kek_palette import (  # noqa: E402
    DEFAULT_PALETTE_666,
    PaletteError,
    load_palette_666,
    write_palette_bmp_256x1,
)

OUT_FILE = "palette_256x1.bmp"


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Write a 256x1 BMP strip from the engine default palette or a custom palette file."
    )
    parser.add_argument("output", nargs="?", type=Path, help=f"Output BMP path (default: {OUT_FILE})")
    parser.add_argument("-o", "--out", type=Path, dest="out_opt", help=f"Output BMP path (default: {OUT_FILE})")
    parser.add_argument("--palette", type=Path, help="Palette file (.kpf, .json, .png, or .bmp)")
    args = parser.parse_args()

    out_path = args.out_opt or args.output or Path(OUT_FILE)
    try:
        palette = load_palette_666(args.palette) if args.palette is not None else DEFAULT_PALETTE_666
        write_palette_bmp_256x1(out_path, palette)
    except (OSError, ValueError, PaletteError) as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1

    print(f"Wrote {out_path} (256x1)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
