#!/usr/bin/env python3
"""End-to-end tests for kek_palette, make_palette, and --palette across converters."""

from __future__ import annotations

import json
import py_compile
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPTS_DIR = Path(__file__).resolve().parent.parent / "scripts"
REPO_ROOT = SCRIPTS_DIR.parent
sys.path.insert(0, str(SCRIPTS_DIR))

import bmp_to_kif  # noqa: E402
import kek_palette  # noqa: E402
import make_palette  # noqa: E402
import obj_to_kmf  # noqa: E402

try:
    from PIL import Image
    import sprite_to_ksf  # noqa: E402
except ImportError:
    Image = None
    sprite_to_ksf = None


def reference_c_shading(palette666: list[tuple[int, int, int]], levels: int = 4) -> bytes:
    """Independent reference matching kek/kek_palette.c line-for-line."""
    out = bytearray(levels * 256)
    for j in range(256):
        out[j] = j
    for i in range(1, levels):
        num = levels - i
        den = levels
        for j in range(256):
            cr = (palette666[j][0] * num) // den
            cg = (palette666[j][1] * num) // den
            cb = (palette666[j][2] * num) // den
            dm = None
            best = 0
            for k in range(256):
                dr = cr - palette666[k][0]
                dg = cg - palette666[k][1]
                db = cb - palette666[k][2]
                d = 3 * dr * dr + 4 * dg * dg + 2 * db * db
                if dm is None or d < dm:
                    dm = d
                    best = k
            out[256 * i + j] = best
    return bytes(out)


def write_test_8bit_bmp(path: Path, width: int, height: int, palette888: list[tuple[int, int, int]], indices: list[int]) -> None:
    pal = list(palette888) + [(0, 0, 0)] * (256 - len(palette888))
    stride = ((width + 3) // 4) * 4
    pixel_offset = 14 + 40 + 256 * 4
    img_bytes = bytearray(stride * height)
    # Bottom-up BMP
    for y in range(height):
        src_row = height - 1 - y
        for x in range(width):
            img_bytes[y * stride + x] = indices[src_row * width + x]
    file_size = pixel_offset + len(img_bytes)
    with path.open("wb") as f:
        f.write(struct.pack("<2sIHHI", b"BM", file_size, 0, 0, pixel_offset))
        f.write(struct.pack("<IiiHHIIiiII", 40, width, height, 1, 8, 0, len(img_bytes), 2835, 2835, 256, 256))
        for r, g, b in pal[:256]:
            f.write(struct.pack("<BBBB", b, g, r, 0))
        f.write(img_bytes)


class PalettePipelineTests(unittest.TestCase):
    def test_default_palette_matches_c_source(self) -> None:
        c_src = (REPO_ROOT / "kek" / "kek_palette.c").read_text(encoding="utf-8")
        block = c_src[c_src.index("KEK_DEFAULT_PALETTE[256]"):c_src.index("};", c_src.index("KEK_DEFAULT_PALETTE[256]"))]
        entries = [(int(r), int(g), int(b)) for r, g, b in re.findall(r"\{\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\}", block)]
        self.assertEqual(len(entries), 256)
        for r, g, b in entries:
            self.assertTrue(0 <= r <= 63 and 0 <= g <= 63 and 0 <= b <= 63)
        self.assertEqual(kek_palette.DEFAULT_PALETTE_666, entries)
        self.assertEqual(bmp_to_kif.ENGINE_PALETTE_666, entries)
        self.assertEqual(bmp_to_kif.ENGINE_PALETTE_888, kek_palette.DEFAULT_PALETTE_888)
        for v in range(64):
            self.assertEqual(kek_palette.rgb888_to_rgb666(kek_palette.rgb666_to_rgb888(v)), v)

    def test_compute_shading_table_matches_c_algorithm(self) -> None:
        expected = reference_c_shading(kek_palette.DEFAULT_PALETTE_666, 4)
        actual = kek_palette.compute_shading_table(kek_palette.DEFAULT_PALETTE_666, 4)
        self.assertEqual(actual, expected)
        self.assertEqual(actual[:256], bytes(range(256)))

        # Grey ramp 0..63 verifies integer truncation and tie breaking.
        grey_pal = [(i if i < 64 else 63, i if i < 64 else 63, i if i < 64 else 63) for i in range(256)]
        grey_shade = kek_palette.compute_shading_table(grey_pal, 4)
        for lvl in range(1, 4):
            for j in range(64):
                self.assertEqual(grey_shade[256 * lvl + j], (j * (4 - lvl)) // 4)

    def test_make_palette_json_kpf_roundtrip_and_formats(self) -> None:
        spec = {
            "fixed": {
                "0": [0, 0, 0],
                "15": "#ffffff",
                "255": "#ff00ff",
            },
            "ramps": [
                {
                    "name": "skin",
                    "count": 8,
                    "colors": [[255, 210, 170], [100, 60, 40]],
                    "shade": "ramp",
                },
                {
                    "name": "sky",
                    "start": 32,
                    "count": 4,
                    "colors": [[120, 180, 255], [20, 40, 120]],
                },
            ],
            "shading_levels": 4,
            "shading_overrides": {
                "15:3": 1,
            },
        }
        with tempfile.TemporaryDirectory() as tmp:
            td = Path(tmp)
            spec_path = td / "palette.json"
            kpf_path = td / "palette.kpf"
            bmp_path = td / "palette.bmp"
            png_path = td / "palette.png"
            spec_path.write_text(json.dumps(spec), encoding="utf-8")

            cmd = [
                sys.executable,
                str(SCRIPTS_DIR / "make_palette.py"),
                str(spec_path),
                str(kpf_path),
                "--bmp",
                str(bmp_path),
                "--png",
                str(png_path),
            ]
            res = subprocess.run(cmd, capture_output=True, text=True, check=False)
            if Image is None and res.returncode != 0 and "Pillow" in res.stderr:
                # Re-run without --png when testing under a Python without Pillow.
                subprocess.run(
                    [sys.executable, str(SCRIPTS_DIR / "make_palette.py"), str(spec_path), str(kpf_path), "--bmp", str(bmp_path)],
                    check=True,
                    capture_output=True,
                    text=True,
                )
            else:
                self.assertEqual(res.returncode, 0, res.stderr)
                self.assertTrue(png_path.is_file())

            pal666, shading = kek_palette.load_kpf(kpf_path)
            self.assertEqual(len(pal666), 256)
            self.assertIsNotNone(shading)
            self.assertEqual(len(shading), 4 * 256)
            self.assertEqual(pal666[0], (0, 0, 0))
            self.assertEqual(pal666[15], (63, 63, 63))
            self.assertEqual(pal666[255], (63, 0, 63))
            # Ramp "skin" packed sequentially at 1..8 (skipping fixed index 0!)
            for lvl in range(1, 4):
                for idx in range(1, 9):
                    self.assertIn(shading[256 * lvl + idx], range(1, 9))
            # Override applied
            self.assertEqual(shading[256 * 3 + 15], 1)

            # load_palette works across .kpf, .json, and 256x1 .bmp
            pal888_kpf = kek_palette.load_palette(kpf_path)
            pal888_json = kek_palette.load_palette(spec_path)
            pal888_bmp = kek_palette.load_palette(bmp_path)
            self.assertEqual(pal888_kpf, pal888_json)
            self.assertEqual(pal888_kpf, pal888_bmp)

            # --no-shading writes shading_levels = 0
            kpf_no_shade = td / "noshade.kpf"
            subprocess.run(
                [sys.executable, str(SCRIPTS_DIR / "make_palette.py"), str(spec_path), "-o", str(kpf_no_shade), "--no-shading"],
                check=True,
                capture_output=True,
                text=True,
            )
            _, no_shade = kek_palette.load_kpf(kpf_no_shade)
            self.assertIsNone(no_shade)

            # palette_to_bmp.py --palette round-trips
            bmp2_path = td / "pal2.bmp"
            subprocess.run(
                [sys.executable, str(SCRIPTS_DIR / "palette_to_bmp.py"), "--palette", str(kpf_path), "-o", str(bmp2_path)],
                check=True,
                capture_output=True,
                text=True,
            )
            self.assertEqual(kek_palette.load_palette(bmp2_path), pal888_kpf)

    def test_bmp_to_kif_and_obj_to_kmf_with_custom_palette(self) -> None:
        spec = {
            "fixed": {"0": [0, 0, 0], "1": [200, 100, 50], "2": [40, 180, 90], "15": [255, 255, 255]},
            "ramps": [],
        }
        with tempfile.TemporaryDirectory() as tmp:
            td = Path(tmp)
            kpf_path = td / "custom.kpf"
            pal666, shading = kek_palette.build_palette_from_spec(spec)
            kek_palette.save_kpf(kpf_path, pal666, shading)
            pal888 = kek_palette.palette666_to_888(pal666)

            # Create an 8-bit BMP using custom palette colors at different BMP indices
            bmp_path = td / "tex.bmp"
            kif_path = td / "tex.kif"
            bmp_pal = [(0, 0, 0), pal888[2], pal888[1]]
            write_test_8bit_bmp(bmp_path, 4, 4, bmp_pal, [0, 1, 2, 1] * 4)

            # Exact match succeeds against custom palette
            bmp_to_kif.convert_bmp_to_kif(bmp_path, kif_path, palette_path=kpf_path)
            kif_data = kif_path.read_bytes()
            self.assertEqual(kif_data[:4], b"KIMG")
            self.assertEqual(list(kif_data[16:]), [0, 2, 1, 2] * 4)

            # Without custom palette, BMP color pal888[1] is rejected when --nearest is off
            with self.assertRaises(bmp_to_kif.ConversionError):
                bmp_to_kif.convert_bmp_to_kif(bmp_path, td / "fail.kif", nearest=False)

            # OBJ + MTL with Kd matching custom palette[1] + pal_2 + texture
            mtl_path = td / "tri.mtl"
            mtl_path.write_text(
                f"newmtl warm\nKd {pal888[1][0]/255:.6f} {pal888[1][1]/255:.6f} {pal888[1][2]/255:.6f}\nmap_Kd tex.bmp\n",
                encoding="utf-8",
            )
            obj_path = td / "tri.obj"
            obj_path.write_text(
                "mtllib tri.mtl\n"
                "v 0 0 0\nv 1 0 0\nv 0 1 0\n"
                "vt 0 0\nvt 1 0\nvt 0 1\n"
                "usemtl warm\n"
                "f 1/1 2/2 3/3\n",
                encoding="utf-8",
            )
            kmf_path = td / "tri.kmf"
            obj_to_kmf.convert_obj_to_kmdl(
                obj_path,
                kmf_path,
                texture_override=None,
                texture_name_override=None,
                face_color=None,
                convert_texture=True,
                nearest=False,
                keep_uvs=False,
                right_handed=True,
                palette_path=kpf_path,
            )
            kmf_bytes = kmf_path.read_bytes()
            self.assertEqual(kmf_bytes[:4], b"KMDL")
            # Face color byte at the end of KMF v1 must be palette index 1
            self.assertEqual(kmf_bytes[-1], 1)

    @unittest.skipIf(Image is None or sprite_to_ksf is None, "Pillow is required for sprite_to_ksf tests")
    def test_sprite_to_ksf_and_png_palette(self) -> None:
        spec = {
            "fixed": {"0": [0, 0, 0], "1": [220, 120, 60], "2": [60, 200, 120], "255": [255, 0, 255]},
            "ramps": [],
        }
        with tempfile.TemporaryDirectory() as tmp:
            td = Path(tmp)
            kpf_path = td / "spr.kpf"
            pal666, shading = kek_palette.build_palette_from_spec(spec)
            kek_palette.save_kpf(kpf_path, pal666, shading)
            pal888 = kek_palette.palette666_to_888(pal666)

            # Indexed PNG palette loading
            pal_png = td / "pal_idx.png"
            idx_img = Image.new("P", (8, 8), 0)
            flat = [c for rgb in pal888 for c in rgb]
            idx_img.putpalette(flat)
            idx_img.save(pal_png)
            self.assertEqual(kek_palette.load_palette(pal_png), pal888)

            # Sprite frame PNG using custom palette colors
            frame_png = td / "frame.png"
            spr_img = Image.new("RGBA", (4, 4), (0, 0, 0, 0))
            px = spr_img.load()
            px[0, 0] = pal888[1] + (255,)
            px[1, 0] = pal888[2] + (255,)
            spr_img.save(frame_png)

            spr_json = td / "sprites.json"
            spr_json.write_text(
                json.dumps({
                    "atlas": "atlas.kif",
                    "transparent": 255,
                    "sprites": [{
                        "name": "gem",
                        "orientation": "facing",
                        "ppm": 16,
                        "frames": [{"image": "frame.png"}],
                    }],
                }),
                encoding="utf-8",
            )
            ksf_path = td / "sprites.ksf"
            atlas_path = td / "atlas.kif"
            sprite_to_ksf.convert(str(spr_json), str(ksf_path), str(atlas_path), nearest=False, palette_path=str(kpf_path))
            self.assertEqual(ksf_path.read_bytes()[:4], b"KSPR")
            atlas_bytes = atlas_path.read_bytes()
            self.assertEqual(atlas_bytes[:4], b"KIMG")
            self.assertEqual(atlas_bytes[16], 1)
            self.assertEqual(atlas_bytes[17], 2)
            self.assertEqual(atlas_bytes[18], 255)

    def test_make_sky_default_matches_template_and_custom_palette(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            td = Path(tmp)
            default_dir = td / "default"
            subprocess.run(
                [sys.executable, str(SCRIPTS_DIR / "make_sky.py"), str(default_dir)],
                check=True,
                capture_output=True,
                text=True,
            )
            for face in ("px", "nx", "py", "ny", "pz", "nz"):
                gen = (default_dir / f"sky_{face}.kif").read_bytes()
                ref = (REPO_ROOT / "template" / "assets" / f"sky_{face}.kif").read_bytes()
                self.assertEqual(gen, ref, f"sky_{face}.kif diverged from template/assets")

            # Custom palette maps sky colors only to entries in the custom palette
            kpf_path = td / "sky.kpf"
            spec = {"fixed": {"0": [0, 0, 0], "1": [80, 140, 200], "2": [250, 250, 250]}}
            pal666, _ = kek_palette.build_palette_from_spec(spec, shading_levels_override=0)
            kek_palette.save_kpf(kpf_path, pal666, None)

            custom_dir = td / "custom"
            subprocess.run(
                [sys.executable, str(SCRIPTS_DIR / "make_sky.py"), str(custom_dir), "--size", "16", "--palette", str(kpf_path)],
                check=True,
                capture_output=True,
                text=True,
            )
            px_bytes = (custom_dir / "sky_py.kif").read_bytes()[16:]
            self.assertTrue(set(px_bytes).issubset({1, 2}))

    def test_blender_to_kmf_compiles(self) -> None:
        py_compile.compile(str(SCRIPTS_DIR / "blender_to_kmf.py"), doraise=True)


if __name__ == "__main__":
    unittest.main()
