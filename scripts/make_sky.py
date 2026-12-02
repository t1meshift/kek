#!/usr/bin/env python3
"""Write a sky for kek_3d_draw_sky: six KIF faces of a clear sky with clouds.

    make_sky.py OUT_DIR [--size 128] [--prefix sky] [--seed 1] [--palette FILE]

writes OUT_DIR/sky_px.kif, sky_nx.kif, sky_py.kif, sky_ny.kif, sky_pz.kif and
sky_nz.kif, in the engine's default palette: a gradient from palette index 77
at the horizon, the colour the demo fogs to, through 78 to 79 overhead, and
clouds of 102, 30 and 31 that thin out towards the horizon. Below the
horizon it stays 77, which is what a floor fogged in that colour fades to.
(The template's open room dissolves into the sky instead, KEK_FOG_DISSOLVE,
and has no colour to match.)

Every texel is coloured from the direction it stands for, never from where it
is on its face, which is what makes the faces meet: kek_3d.h says how the
engine lays them out (KEK_Sky), and texel_direction below is that layout run
backwards, so a face's edge texels continue its neighbour's picture. A sky
painted by hand has to keep the same rule. Ordered dither between palette
entries gives the gradient more steps than the palette has; its pattern is
per face, the gradient underneath it is not.

Needs nothing beyond Python 3.
"""
import argparse
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from bmp_to_kif import save_kif  # noqa: E402
from kek_palette import DEFAULT_PALETTE_888, load_palette, nearest_palette_index  # noqa: E402

# Face order and axes as KEK_SkyFace: the axis the face looks along, then its
# right and up as seen from inside the cube.
FACES = [
    ("px", (1, 0, 0), (0, 0, -1), (0, 1, 0)),
    ("nx", (-1, 0, 0), (0, 0, 1), (0, 1, 0)),
    ("py", (0, 1, 0), (1, 0, 0), (0, 0, -1)),
    ("ny", (0, -1, 0), (1, 0, 0), (0, 0, 1)),
    ("pz", (0, 0, 1), (1, 0, 0), (0, 1, 0)),
    ("nz", (0, 0, -1), (-1, 0, 0), (0, 1, 0)),
]

HORIZON = 77
RAMP = [77, 78, 79]          # horizon to zenith, ever deeper blue
CLOUD = [102, 30, 31]        # thin to thick

BAYER4 = [
    [0, 8, 2, 10],
    [12, 4, 14, 6],
    [3, 11, 1, 9],
    [15, 7, 13, 5],
]


def texel_direction(face, size, i, j):
    """The direction through texel (i, j)'s centre, unit length."""
    _, forward, right, up = face
    s = 2.0 * (i + 0.5) / size - 1.0
    t = 1.0 - 2.0 * (j + 0.5) / size
    d = [forward[k] + s * right[k] + t * up[k] for k in range(3)]
    n = math.sqrt(sum(c * c for c in d))
    return [c / n for c in d]


def hash01(x, y, z, seed):
    h = (x * 374761393 + y * 668265263 + z * 2147483647 + seed * 144269504) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0


def value_noise(x, y, seed):
    """Smooth noise over the plane, 0..1."""
    xi, yi = math.floor(x), math.floor(y)
    fx, fy = x - xi, y - yi
    fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    a = hash01(xi, yi, 0, seed)
    b = hash01(xi + 1, yi, 0, seed)
    c = hash01(xi, yi + 1, 0, seed)
    d = hash01(xi + 1, yi + 1, 0, seed)
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy


def clouds(d, seed):
    """How thick the cloud is along d, 0..1. The clouds are a layer overhead,
    so they are noise over the plane y = 1 seen from below: large overhead,
    crowding towards the horizon, where they fade out."""
    if d[1] <= 0.03:
        return 0.0
    px, pz = d[0] / (d[1] + 0.15), d[2] / (d[1] + 0.15)
    total, scale, weight = 0.0, 1.2, 0.5
    for octave in range(4):
        total += weight * value_noise(px * scale + 17.3, pz * scale - 4.1, seed + octave)
        scale *= 2.0
        weight *= 0.5
    thickness = (total - 0.55) / 0.25
    fade = min(1.0, (d[1] - 0.03) / 0.25)
    return max(0.0, min(1.0, thickness)) * fade


def dithered(ramp, position, threshold):
    """ramp[position], position fractional, picked by an ordered dither."""
    position = max(0.0, min(len(ramp) - 1.0, position))
    whole = int(position)
    if whole >= len(ramp) - 1:
        return ramp[-1]
    return ramp[whole + 1] if position - whole > threshold else ramp[whole]


def texel(d, threshold, seed, horizon=HORIZON, ramp=RAMP, cloud=CLOUD):
    if d[1] <= 0.0:
        return horizon
    # The deepest blue from 50 degrees up: a dither magnified a few times
    # over a wide stretch of the top face reads as a pattern, not a shade.
    elevation = math.asin(min(1.0, d[1])) / math.radians(50)
    sky = dithered(ramp, elevation * (len(ramp) - 1), threshold)
    c = clouds(d, seed)
    if c <= 0.0:
        return sky
    # Thin cloud is sky with flecks of its lightest colour, then the cloud
    # ramp; the same dither picks between them.
    if c < 0.2:
        return cloud[0] if c / 0.2 > threshold else sky
    return dithered(cloud, (c - 0.2) / 0.8 * (len(cloud) - 1), threshold)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("out_dir", type=Path)
    parser.add_argument("--size", type=int, default=128, help="face side, a power of two up to 256")
    parser.add_argument("--prefix", default="sky")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--palette", type=Path, help="Target palette file (.kpf, .json, .png, or .bmp)")
    args = parser.parse_args()
    size = args.size
    if size < 1 or size > 256 or size & (size - 1):
        parser.error("--size must be a power of two up to 256")
    horizon = HORIZON
    ramp = RAMP
    cloud = CLOUD
    if args.palette is not None:
        target = load_palette(args.palette)
        horizon = nearest_palette_index(DEFAULT_PALETTE_888[HORIZON], target)
        ramp = [nearest_palette_index(DEFAULT_PALETTE_888[idx], target) for idx in RAMP]
        cloud = [nearest_palette_index(DEFAULT_PALETTE_888[idx], target) for idx in CLOUD]
    args.out_dir.mkdir(parents=True, exist_ok=True)
    for face in FACES:
        pixels = bytearray(size * size)
        for j in range(size):
            for i in range(size):
                threshold = (BAYER4[j & 3][i & 3] + 0.5) / 16.0
                pixels[j * size + i] = texel(
                    texel_direction(face, size, i, j),
                    threshold,
                    args.seed,
                    horizon=horizon,
                    ramp=ramp,
                    cloud=cloud,
                )
        save_kif(args.out_dir / f"{args.prefix}_{face[0]}.kif", size, size, pixels)
    return 0


if __name__ == "__main__":
    sys.exit(main())
