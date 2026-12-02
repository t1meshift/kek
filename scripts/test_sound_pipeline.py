#!/usr/bin/env python3
"""Unit tests for scripts/wav_to_ksb.py."""
import json
import math
import struct
import sys
import tempfile
import unittest
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import wav_to_ksb as wtk  # noqa: E402


def write_test_wav(path, samples, rate=22050, channels=1, width=2):
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(channels)
        wf.setsampwidth(width)
        wf.setframerate(rate)
        if width == 1:
            data = bytes(max(0, min(255, int(s))) for s in samples)
        else:
            data = struct.pack(f"<{len(samples)}h", *[int(s) for s in samples])
        wf.writeframes(data)


class TestSoundPipeline(unittest.TestCase):
    def test_wav_8bit_and_16bit_mono_stereo_resample(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = Path(tmp)
            # 8-bit unsigned mono: silence(128), +peak(255), -peak(0)
            wav8 = tmp_dir / "u8.wav"
            write_test_wav(wav8, [128, 255, 0, 128], rate=11025, channels=1, width=1)
            s8 = wtk.load_wav_mono(wav8, 11025)
            self.assertEqual(s8, [0, 32512, -32768, 0])

            # 16-bit stereo: L=+20000, R=-10000 -> mono +5000
            wav16_stereo = tmp_dir / "s16_st.wav"
            write_test_wav(wav16_stereo, [20000, -10000, -20000, 20000] * 10, rate=22050, channels=2, width=2)
            s16 = wtk.load_wav_mono(wav16_stereo, 11025)
            self.assertEqual(len(s16), 10)
            self.assertTrue(all(abs(v) <= 32767 for v in s16))

    def test_sfxr_presets_deterministic_and_audible(self):
        for name in wtk.SFXR_PRESETS:
            a = wtk.synthesize_sfxr({"preset": name}, 11025, default_seed=42)
            b = wtk.synthesize_sfxr({"preset": name}, 11025, default_seed=42)
            self.assertEqual(a, b, name)
            self.assertGreater(len(a), 100, name)
            peak = max(abs(x) for x in a)
            self.assertGreater(peak, 1000, f"preset {name} too quiet: {peak}")

    def test_ima_adpcm_round_trip_and_size(self):
        for n in (1, 2, 3, 255, 256, 513):
            samples = [int(round(16000.0 * math.sin(2.0 * math.pi * 440.0 * i / 11025.0))) for i in range(n)]
            enc = wtk.encode_ima_adpcm(samples)
            self.assertEqual(len(enc), 4 + (n // 2))
            dec = wtk.decode_ima_adpcm(enc, n)
            self.assertEqual(len(dec), n)
            self.assertEqual(dec[0], samples[0])
            if n >= 64:
                sig = sum(x * x for x in samples)
                err = sum((x - y) * (x - y) for x, y in zip(samples, dec))
                snr_db = 10.0 * math.log10(sig / max(1, err))
                self.assertGreater(snr_db, 20.0)

    def test_ksb_binary_layout_and_dump_wav(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = Path(tmp)
            manifest = tmp_dir / "sounds.json"
            out_ksb = tmp_dir / "bank.ksb"
            dump_dir = tmp_dir / "wavs"
            wav_in = tmp_dir / "tone.wav"
            write_test_wav(wav_in, [0, 10000, -10000, 0] * 32, rate=11025, channels=1, width=2)

            manifest.write_text(json.dumps({
                "rate": 11025,
                "codec": "adpcm",
                "sounds": [
                    {"name": "tone", "wav": "tone.wav", "codec": "pcm16", "loop": True},
                    {"name": "zap", "sfxr": {"preset": "laser"}},
                    {"name": "tick", "sfxr": {"preset": "blip"}, "codec": "pcm8"},
                ],
            }), encoding="utf-8")

            count, payload_size = wtk.build_ksb(manifest, out_ksb, dump_dir)
            self.assertEqual(count, 3)
            raw = out_ksb.read_bytes()
            magic, ver, scount, dsize, reserved = wtk.KSB_HEADER_STRUCT.unpack_from(raw, 0)
            self.assertEqual(magic, b"KSND")
            self.assertEqual(ver, 1)
            self.assertEqual(scount, 3)
            self.assertEqual(dsize, payload_size)
            self.assertEqual(reserved, 0)
            self.assertEqual(len(raw), 16 + 3 * 32 + payload_size)

            e0 = wtk.KSB_ENTRY_STRUCT.unpack_from(raw, 16)
            self.assertEqual(e0[0].rstrip(b"\x00"), b"tone")
            self.assertEqual(e0[4], 11025)
            self.assertEqual(e0[5], wtk.CODEC_PCM16)
            self.assertEqual(e0[6], wtk.FLAG_LOOP)
            self.assertEqual(e0[2], e0[3] * 2)

            e1 = wtk.KSB_ENTRY_STRUCT.unpack_from(raw, 16 + 32)
            self.assertEqual(e1[5], wtk.CODEC_IMA_ADPCM)
            self.assertEqual(e1[2], 4 + (e1[3] // 2))

            e2 = wtk.KSB_ENTRY_STRUCT.unpack_from(raw, 16 + 64)
            self.assertEqual(e2[5], wtk.CODEC_PCM8)
            self.assertEqual(e2[2], e2[3])

            self.assertTrue((dump_dir / "tone.wav").exists())
            self.assertTrue((dump_dir / "zap.wav").exists())
            self.assertTrue((dump_dir / "tick.wav").exists())

    def test_refuses_bad_manifests(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = Path(tmp)
            cases = [
                {"sounds": []},
                {"sounds": [{"name": "", "sfxr": {"preset": "blip"}}]},
                {"sounds": [{"name": "a" * 16, "sfxr": {"preset": "blip"}}]},
                {"sounds": [{"name": "dup", "sfxr": {"preset": "blip"}}, {"name": "dup", "sfxr": {"preset": "hit"}}]},
                {"sounds": [{"name": "bad_rate", "rate": 2000, "sfxr": {"preset": "blip"}}]},
                {"sounds": [{"name": "bad_codec", "codec": "ogg", "sfxr": {"preset": "blip"}}]},
                {"sounds": [{"name": "bad_src"}]},
                {"sounds": [{"name": "bad_preset", "sfxr": {"preset": "nope"}}]},
            ]
            for idx, data in enumerate(cases):
                m = tmp_dir / f"bad_{idx}.json"
                m.write_text(json.dumps(data), encoding="utf-8")
                with self.assertRaises(wtk.ConversionError):
                    wtk.build_ksb(m, tmp_dir / f"bad_{idx}.ksb")


if __name__ == "__main__":
    unittest.main()
