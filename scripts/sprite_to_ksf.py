#!/usr/bin/env python3
"""Sprites from PNGs to a .ksf and the KIF atlas it names (docs/formats.md).

    sprite_to_ksf.py sprites.json out/dust.ksf [--atlas out/dust_atlas.kif]
                     [--nearest] [--palette FILE]

Needs Python 3 and Pillow. The JSON, whose paths are relative to its own
directory, describes one or more sprites; every frame is cut from a PNG, laid
out in one atlas, and quantised to the engine's palette exactly as
bmp_to_kif.py does it (its table and its lookup, so a colour that is not in
the palette is refused unless --nearest).

    {
      "atlas": "dust_atlas.kif",   how the game names the atlas: a path under
                                   its assets, written into the .ksf
      "atlas_size": [64, 32],      optional: the atlas's size, powers of two;
                                   else the smallest that holds the frames
      "transparent": 255,          the palette index that is not drawn;
                                   transparent pixels of the PNGs (alpha under
                                   128) become it. Default 255
      "sprites": [{
        "name": "puff",            at most 15 characters
        "orientation": "facing",   or "upright" (default): see kek_sprite.h
        "ppm": 32,                 pixels of art to a metre in the world
        "pivot": "center",         "feet" (bottom middle, the default of an
                                   upright sprite), "center" (the default of a
                                   facing one) or [x, y] in frame pixels: for
                                   the frames that give none
        "frames": [
          {"image": "puff0.png"},                       one PNG, one frame
          {"image": "sheet.png", "rect": [0, 0, 16, 16], "pivot": [8, 16]},
          {"image": "strip.png", "cell": [16, 16], "count": 4},
                                                         a strip of cells, left
                                                         to right, one frame each
          {"same_as": 3, "mirror": true}                 another frame's pixels
                                                         (an index in this
                                                         list), turned round:
                                                         Doom's right sides
        ],
        "clips": [
          {"name": "puff", "first": 0, "steps": 4, "fps": 10, "loop": false,
           "directions": 1,        1 or 8; 8 wants 8 frames a step, the
                                   views front, front-left, left, back-left,
                                   back, back-right, right, front-right
           "events": [{"name": "pop", "step": 2}]}
        ]
      }]
    }

A frame's rectangle is padded to a multiple of 4 on the right and below with
the transparent index (the loader wants every rectangle on a 4-pixel grid, so
that a later atlas of half the size can halve them), and the pivot stays
where it was in the PNG. "same_as" keeps its source's pixels, pivot and size;
the atlas holds them once. Clips are the first frame, steps and views:
the frame for step s and view d is first + s * views + d.

Pass --palette FILE (.kpf, .json, .png, or .bmp) to quantise against a game's
own palette instead of the engine's default.
"""
import argparse
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from bmp_to_kif import (  # noqa: E402  the one copy of the palette and its lookups
    ENGINE_PALETTE_888,
    ConversionError,
    build_exact_palette_lookup_first_match,
    nearest_palette_index,
    save_kif,
)
from kek_palette import PaletteError, load_palette as kek_load_palette  # noqa: E402

try:
    from PIL import Image
except ImportError:  # pragma: no cover
    print("sprite_to_ksf.py needs Pillow (pip install pillow)", file=sys.stderr)
    raise

KSF_MAGIC = b"KSPR"
KSF_VERSION = 1
KSF_HEADER_STRUCT = struct.Struct("<4sHHHHBB2x")
# magic[4], version, sprites_count, atlas_width, atlas_height, transparent,
# atlas_name_size, reserved[2]
KSF_SPRITE_STRUCT = struct.Struct("<16sfBxHHH4x")
# name[16], pixels_per_metre, flags, reserved, frames, clips, events, reserved[4]
KSF_FRAME_STRUCT = struct.Struct("<HHHHhhBx2x")
# x, y, w, h, pivot_x, pivot_y, flags, reserved, reserved(u16)
KSF_CLIP_STRUCT = struct.Struct("<16sHHfBBHH2x")
# name[16], first_frame, frames_count, fps, flags, directions, first_event,
# events_count, reserved(u16)
KSF_EVENT_STRUCT = struct.Struct("<16sH2x")
# name[16], frame, reserved(u16)

for _s, _n in ((KSF_HEADER_STRUCT, 16), (KSF_SPRITE_STRUCT, 32), (KSF_FRAME_STRUCT, 16),
               (KSF_CLIP_STRUCT, 32), (KSF_EVENT_STRUCT, 20)):
    assert _s.size == _n, (_s.format, _s.size, _n)

SPRITES_MAX = 16
FRAMES_MAX = 256
CLIPS_MAX = 64
EVENTS_MAX = 64
NAME_MAX = 15
PPM_MAX = 4096.0
GRID = 4

FLAG_FACING = 1
FRAME_MIRROR = 1
CLIP_LOOP = 1


def load_palette(path):
    """Load a 256-entry RGB888 palette (.kpf, .json, .png, or .bmp)."""
    try:
        return kek_load_palette(path)
    except (OSError, ValueError, PaletteError) as e:
        raise ConversionError(str(e)) from e


def name_bytes(name, what):
    raw = name.encode("ascii")
    if not raw or len(raw) > NAME_MAX:
        raise ConversionError(f"{what} name {name!r} must be 1 to {NAME_MAX} ASCII characters")
    return raw.ljust(16, b"\0")


def round_up(v, n):
    return (v + n - 1) // n * n


class Quantiser:
    """An RGBA image to palette indices, with bmp_to_kif.py's exact lookup and,
    with nearest, its nearest-colour fallback."""

    def __init__(self, transparent, nearest, palette):
        self.transparent = transparent
        self.nearest = nearest
        self.palette = palette
        self.exact = build_exact_palette_lookup_first_match(palette)
        self.cache = {}

    def index(self, rgb, where):
        if rgb in self.cache:
            return self.cache[rgb]
        if rgb in self.exact:
            i = self.exact[rgb]
        elif self.nearest:
            i = nearest_palette_index(rgb, self.palette)
        else:
            raise ConversionError(
                f"{where}: colour {rgb} is not in the target palette exactly; use --nearest to allow approximate remapping")
        if i == self.transparent:
            raise ConversionError(
                f"{where}: colour {rgb} is palette index {i}, which is this set's transparent index; "
                f"choose another \"transparent\"")
        self.cache[rgb] = i
        return i

    def pixels(self, image, where):
        """image: Pillow RGBA. Returns (w, h, bytearray of indices)."""
        w, h = image.size
        out = bytearray(w * h)
        raw = image.tobytes()
        for n in range(w * h):
            r, g, b, a = raw[n * 4:n * 4 + 4]
            out[n] = self.transparent if a < 128 else self.index((r, g, b), where)
        return w, h, out


class Frame:
    """One picture to put in the atlas, or another frame's, mirrored."""

    def __init__(self):
        self.w = self.h = 0
        self.pixels = None          # bytearray w * h, already padded to the grid
        self.pivot = (0, 0)
        self.mirror = False
        self.source = None          # a Frame whose atlas rectangle this one uses
        self.x = self.y = 0         # in the atlas, set by the packer


def pivot_of(spec, w, h, default):
    p = spec if spec is not None else default
    if p == "feet":
        return (w // 2, h)
    if p == "center":
        return (w // 2, h // 2)
    if isinstance(p, list) and len(p) == 2 and all(isinstance(v, int) for v in p):
        return (p[0], p[1])
    raise ConversionError(f"pivot {p!r} is not \"feet\", \"center\" or [x, y]")


def crop_pad(image, rect, quant, transparent, where):
    """The rectangle of the image as indices, padded on the right and below to
    the grid with the transparent index. Returns (w, h, pixels) padded, and the
    unpadded size."""
    x, y, w, h = rect
    iw, ih = image.size
    if w <= 0 or h <= 0 or x < 0 or y < 0 or x + w > iw or y + h > ih:
        raise ConversionError(f"{where}: rectangle {rect} is not inside the {iw}x{ih} image")
    _, _, px = quant.pixels(image.crop((x, y, x + w, y + h)), where)
    pw, ph = round_up(w, GRID), round_up(h, GRID)
    out = bytearray([transparent]) * (pw * ph)
    for j in range(h):
        out[j * pw:j * pw + w] = px[j * w:(j + 1) * w]
    return pw, ph, out, (w, h)


def build_frames(sprite, base, quant, transparent, images):
    default_pivot = sprite.get("pivot", "center" if sprite.get("orientation") == "facing" else "feet")
    frames = []

    def open_image(name):
        if name not in images:
            path = base / name
            try:
                images[name] = Image.open(path).convert("RGBA")
            except OSError as e:
                raise ConversionError(f"cannot read {path}: {e}")
        return images[name]

    for n, spec in enumerate(sprite["frames"]):
        where = f"sprite {sprite['name']!r} frame {n}"
        if "same_as" in spec:
            k = spec["same_as"]
            if not isinstance(k, int) or not 0 <= k < len(frames):
                raise ConversionError(f"{where}: same_as {k!r} is not an earlier frame")
            src = frames[k]
            f = Frame()
            f.source = src.source or src
            f.w, f.h = src.w, src.h
            f.pivot = pivot_of(spec.get("pivot"), f.w, f.h, src.pivot) if "pivot" in spec else src.pivot
            f.mirror = bool(spec.get("mirror", False)) != src.mirror
            frames.append(f)
            continue
        image = open_image(spec["image"])
        if "cell" in spec:
            cw, ch = spec["cell"]
            count = spec.get("count", 1)
            ox, oy = spec.get("start", [0, 0])
            rects = [(ox + i * cw, oy, cw, ch) for i in range(count)]
        elif "rect" in spec:
            rects = [tuple(spec["rect"])]
        else:
            rects = [(0, 0) + image.size]
        for rect in rects:
            f = Frame()
            f.w, f.h, f.pixels, (w, h) = crop_pad(image, rect, quant, transparent, where)
            f.pivot = pivot_of(spec.get("pivot"), w, h, default_pivot)
            f.mirror = bool(spec.get("mirror", False))
            frames.append(f)
    for n, f in enumerate(frames):
        px, py = f.pivot
        if not (0 <= px <= f.w and 0 <= py <= f.h):
            raise ConversionError(
                f"sprite {sprite['name']!r} frame {n}: pivot {f.pivot} is outside its {f.w}x{f.h} rectangle")
    return frames


def pack(unique, size):
    """Shelf-packs the frames' rectangles into size = (w, h); True if they fit."""
    aw, ah = size
    x = y = shelf = 0
    for f in sorted(unique, key=lambda f: (-f.h, -f.w)):
        if f.w > aw or f.h > ah:
            return False
        if x + f.w > aw:
            x, y, shelf = 0, y + shelf, 0
        if y + f.h > ah:
            return False
        f.x, f.y = x, y
        x += f.w
        shelf = max(shelf, f.h)
    return True


def choose_atlas(unique, forced):
    if forced:
        if not pack(unique, forced):
            raise ConversionError(f"the frames do not fit in an atlas of {forced[0]}x{forced[1]}")
        return forced
    sizes = sorted(((1 << a, 1 << b) for a in range(2, 11) for b in range(2, 11)),
                   key=lambda s: (s[0] * s[1], abs(s[0] - s[1])))
    area = sum(f.w * f.h for f in unique)
    for s in sizes:
        if s[0] * s[1] >= area and pack(unique, s):
            return s
    raise ConversionError("the frames do not fit in a 1024x1024 atlas")


def is_pow2(v):
    return GRID <= v <= 1024 and v & (v - 1) == 0


def convert(spec_path, ksf_path, atlas_path, nearest=False, palette_path=None):
    palette = ENGINE_PALETTE_888
    if palette_path is not None:
        palette = load_palette(palette_path)
    with open(spec_path) as f:
        spec = json.load(f)
    base = Path(spec_path).resolve().parent
    transparent = spec.get("transparent", 255)
    if not (isinstance(transparent, int) and 0 <= transparent <= 255):
        raise ConversionError("transparent must be a palette index, 0 to 255")
    atlas_name = spec.get("atlas")
    if not isinstance(atlas_name, str) or not atlas_name or len(atlas_name.encode("ascii")) > 254:
        raise ConversionError("\"atlas\" must be the atlas's path, as the game loads it")
    sprites = spec.get("sprites", [])
    if not 1 <= len(sprites) <= SPRITES_MAX:
        raise ConversionError(f"a set has 1 to {SPRITES_MAX} sprites, not {len(sprites)}")

    quant = Quantiser(transparent, nearest, palette)
    images = {}
    names = set()
    built = []
    for sprite in sprites:
        name_bytes(sprite["name"], "sprite")
        if sprite["name"] in names:
            raise ConversionError(f"sprite name {sprite['name']!r} is used twice")
        names.add(sprite["name"])
        if sprite.get("orientation", "upright") not in ("upright", "facing"):
            raise ConversionError(f"sprite {sprite['name']!r}: orientation is \"upright\" or \"facing\"")
        ppm = float(sprite["ppm"])
        if not 0 < ppm <= PPM_MAX:
            raise ConversionError(f"sprite {sprite['name']!r}: ppm must be above 0 and at most {PPM_MAX:g}")
        frames = build_frames(sprite, base, quant, transparent, images)
        if not frames:
            raise ConversionError(f"sprite {sprite['name']!r} has no frames")
        built.append((sprite, frames))

    unique = [f for _, frames in built for f in frames if f.source is None]
    total_frames = sum(len(frames) for _, frames in built)
    if total_frames > FRAMES_MAX:
        raise ConversionError(f"{total_frames} frames in all; a set holds {FRAMES_MAX}")
    forced = spec.get("atlas_size")
    if forced is not None:
        forced = tuple(forced)
        if len(forced) != 2 or not all(is_pow2(v) for v in forced):
            raise ConversionError("atlas_size must be [w, h], powers of two from 4 to 1024")
    aw, ah = choose_atlas(unique, forced)
    for _, frames in built:
        for f in frames:
            if f.source is not None:
                f.x, f.y = f.source.x, f.source.y

    atlas = bytearray([transparent]) * (aw * ah)
    for f in unique:
        for j in range(f.h):
            atlas[(f.y + j) * aw + f.x:(f.y + j) * aw + f.x + f.w] = f.pixels[j * f.w:(j + 1) * f.w]

    body = bytearray()
    clips_total = events_total = 0
    for sprite, frames in built:
        clips = sprite.get("clips", [])
        events = [(clip, ev) for clip in clips for ev in clip.get("events", [])]
        clips_total += len(clips)
        events_total += len(events)
        flags = FLAG_FACING if sprite.get("orientation", "upright") == "facing" else 0
        body += KSF_SPRITE_STRUCT.pack(name_bytes(sprite["name"], "sprite"), float(sprite["ppm"]), flags,
                                       len(frames), len(clips), len(events))
        for f in frames:
            body += KSF_FRAME_STRUCT.pack(f.x, f.y, f.w, f.h, f.pivot[0], f.pivot[1],
                                          FRAME_MIRROR if f.mirror else 0)
        first_event = 0
        for clip in clips:
            where = f"sprite {sprite['name']!r} clip {clip.get('name')!r}"
            steps, views = int(clip["steps"]), int(clip.get("directions", 1))
            first = int(clip["first"])
            fps = float(clip["fps"])
            evs = clip.get("events", [])
            if steps < 1 or views not in (1, 8) or first < 0 or first + steps * views > len(frames):
                raise ConversionError(f"{where}: frames {first}..{first + steps * views - 1} "
                                      f"are not among the sprite's {len(frames)}")
            if not 0 < fps <= 1000:
                raise ConversionError(f"{where}: fps must be above 0 and at most 1000")
            for ev in evs:
                if not 0 <= int(ev["step"]) < steps:
                    raise ConversionError(f"{where}: event {ev['name']!r} is on step {ev['step']}, "
                                          f"which the clip does not have")
            body += KSF_CLIP_STRUCT.pack(name_bytes(clip["name"], "clip"), first, steps, fps,
                                         CLIP_LOOP if clip.get("loop", False) else 0, views,
                                         first_event, len(evs))
            first_event += len(evs)
        for _, ev in events:
            body += KSF_EVENT_STRUCT.pack(name_bytes(ev["name"], "event"), int(ev["step"]))
    if clips_total > CLIPS_MAX or events_total > EVENTS_MAX:
        raise ConversionError(f"{clips_total} clips and {events_total} events in all; "
                              f"a set holds {CLIPS_MAX} and {EVENTS_MAX}")

    name = atlas_name.encode("ascii") + b"\0"
    header = KSF_HEADER_STRUCT.pack(KSF_MAGIC, KSF_VERSION, len(built), aw, ah, transparent, len(name))
    Path(ksf_path).write_bytes(header + name + bytes(body))
    save_kif(Path(atlas_path), aw, ah, atlas)
    return aw, ah, total_frames


def main():
    ap = argparse.ArgumentParser(description="PNG frames and a JSON description to a .ksf and its KIF atlas")
    ap.add_argument("spec", help="the JSON description")
    ap.add_argument("ksf", help="the .ksf to write")
    ap.add_argument("--atlas", help="where to write the atlas KIF (default: the atlas's name, next to the .ksf)")
    ap.add_argument("--nearest", action="store_true", help="remap colours that are not in the palette to the nearest")
    ap.add_argument("--palette", help="Target palette file (.kpf, .json, .png, or .bmp)")
    args = ap.parse_args()
    try:
        atlas_path = args.atlas
        if atlas_path is None:
            with open(args.spec) as f:
                atlas_path = Path(args.ksf).parent / Path(json.load(f)["atlas"]).name
        aw, ah, n = convert(args.spec, args.ksf, atlas_path, nearest=args.nearest, palette_path=args.palette)
    except (ConversionError, KeyError, ValueError, TypeError) as e:
        print(f"Error: {e!r}" if not isinstance(e, ConversionError) else f"Error: {e}", file=sys.stderr)
        return 1
    print(f"Converted {args.spec} -> {args.ksf}, {atlas_path} ({aw}x{ah}, {n} frames)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
