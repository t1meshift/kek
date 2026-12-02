#!/usr/bin/env python3
"""Draws the template's sprite art and converts it: dust puffs and a potion.

    python3 art/make_sprites.py [--kek DIR]

Writes the frame strips art/sprites/dust.png and art/sprites/potion.png, which
a person may repaint by hand (every pixel a colour of kek's palette, alpha 0
for nothing), then runs kek's scripts/sprite_to_ksf.py over art/sprites.json,
which says how the strips are cut into frames and played, to produce
assets/sprites.ksf and assets/sprite_atlas.kif. DIR is kek's source tree, with
scripts/ in it; the default is the one this directory sits in, as in kek's own
tree, or $KEK_DIR.

The palette is the engine's default (ART_DIRECTION.md has the roles): the dust
is the pale tan of the level's floors in a lit ramp, the potion green glass.
Needs Python 3 and Pillow.
"""
import argparse
import os
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent


def kek_scripts(arg):
    for d in (arg, os.environ.get("KEK_DIR"), HERE.parent.parent):
        if d and (Path(d) / "scripts" / "sprite_to_ksf.py").exists():
            return Path(d) / "scripts"
    raise SystemExit("cannot find kek's scripts/: pass --kek DIR or set KEK_DIR")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kek", help="kek's source tree")
    args = ap.parse_args()
    scripts = kek_scripts(args.kek)
    sys.path.insert(0, str(scripts))
    from bmp_to_kif import ENGINE_PALETTE_888 as PALETTE   # the one copy of the palette

    def rgba(index):
        return PALETTE[index] + (255,)

    # Palette indices by role.
    DUST_LIGHT, DUST, DUST_SHADE, DUST_EDGE = 91, 90, 162, 163
    GLASS, GLASS_LIGHT, LIQUID, LIQUID_LIGHT, LIQUID_DARK = 27, 30, 49, 50, 120
    CORK, CORK_LIGHT, SPARK = 114, 138, 15

    out = HERE / "sprites"
    out.mkdir(exist_ok=True)

    # Dust: six 16 x 16 frames of a puff that swells from the pivot, middle of
    # the cell, and thins as it goes, by dropping the pixels of a checkerboard
    # and then of a sparser pattern: dithered at 50% on top of that by the game.
    cell = 16
    dust = Image.new("RGBA", (cell * 6, cell), (0, 0, 0, 0))
    lobes = [(0, 0, 1.0), (-2, 1, 0.75), (2, 1, 0.8), (0, -2, 0.7)]
    radii = [2.5, 4.0, 5.5, 6.5, 7.0, 7.4]
    for i, r in enumerate(radii):
        tile = Image.new("RGBA", (cell, cell), (0, 0, 0, 0))
        d = ImageDraw.Draw(tile)
        spread = 0.25 + 0.15 * i
        for dx, dy, k in lobes:
            lr = r * k * 0.75
            cx, cy = 7.5 + dx * spread * 1.4, 7.5 + dy * spread * 1.2
            d.ellipse((cx - lr, cy - lr, cx + lr, cy + lr), fill=rgba(DUST))
        px = tile.load()
        for y in range(cell):
            for x in range(cell):
                if px[x, y][3] == 0:
                    continue
                # Lit from above left: a highlight, the body, a shaded lower
                # right, and an outline of the dusty edge.
                lit = (x - 7.5) * -0.6 + (y - 7.5) * -0.8
                tone = DUST_LIGHT if lit > r * 0.35 else DUST_SHADE if lit < -r * 0.35 else DUST
                nb = [tile.getpixel((x + a, y + b))[3] if 0 <= x + a < cell and 0 <= y + b < cell else 0
                      for a, b in ((1, 0), (-1, 0), (0, 1), (0, -1))]
                if min(nb) == 0:
                    tone = DUST_EDGE
                px[x, y] = rgba(tone)
        # Thin it: more of the puff gone each frame, from frame 3 on.
        for y in range(cell):
            for x in range(cell):
                gone = (i >= 3 and (x + y) % 2 == 0 and (x * 3 + y) % 5 < i - 2) or (i >= 5 and (x % 2 == 0 and y % 2 == 0))
                if gone:
                    px[x, y] = (0, 0, 0, 0)
        dust.paste(tile, (cell * i, 0))
    dust.save(out / "dust.png")

    # The potion: 16 x 24, feet at the bottom of the cell, four frames of a
    # glint travelling across the glass.
    w, h = 16, 24
    potion = Image.new("RGBA", (w * 4, h), (0, 0, 0, 0))
    glints = [(4, 15), (5, 17), (4, 19), (10, 14)]
    for i, (gx, gy) in enumerate(glints):
        tile = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        d = ImageDraw.Draw(tile)
        d.rectangle((6, 2, 9, 4), fill=rgba(CORK))                     # cork
        d.line((6, 2, 9, 2), fill=rgba(CORK_LIGHT))
        d.rectangle((5, 5, 10, 5), fill=rgba(GLASS))                   # lip
        d.rectangle((6, 6, 9, 11), fill=rgba(GLASS))                   # neck
        d.rounded_rectangle((2, 12, 13, 23), radius=4, fill=rgba(GLASS))
        d.rectangle((7, 6, 8, 11), fill=rgba(GLASS_LIGHT))
        d.rounded_rectangle((3, 14, 12, 22), radius=3, fill=rgba(LIQUID))
        d.rectangle((9, 15, 12, 22), fill=rgba(LIQUID_DARK))
        d.rectangle((3, 14, 12, 14), fill=rgba(LIQUID_LIGHT))
        d.line((3, 16, 3, 20), fill=rgba(GLASS_LIGHT))                 # the glass's lit side
        tile.putpixel((gx, gy), rgba(SPARK))                           # the glint
        for a, b in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            if 0 <= gx + a < w and 0 <= gy + b < h and tile.getpixel((gx + a, gy + b))[3]:
                tile.putpixel((gx + a, gy + b), rgba(GLASS_LIGHT))
        potion.paste(tile, (w * i, 0))
    potion.save(out / "potion.png")

    assets = HERE.parent / "assets"
    subprocess.run([sys.executable, str(scripts / "sprite_to_ksf.py"), str(HERE / "sprites.json"),
                    str(assets / "sprites.ksf"), "--atlas", str(assets / "sprite_atlas.kif")], check=True)


if __name__ == "__main__":
    main()
