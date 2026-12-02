#!/usr/bin/env python3
"""Converts WAV files and procedural sfxr presets into a .ksb (KSND) sound bank.

    wav_to_ksb.py sounds.json out/sounds.ksb [--dump-wav DIR]

Python 3 standard library only (no Pillow or numpy). Manifest format:

    {
      "rate": 11025,
      "codec": "adpcm",
      "sounds": [
        {"name": "pickup", "sfxr": {"preset": "pickup"}},
        {"name": "hit", "wav": "hit.wav", "rate": 11025, "codec": "pcm8", "loop": false}
      ]
    }

Paths in "wav" resolve relative to the JSON manifest's directory.
"""
import argparse
import json
import math
import os
import random
import struct
import sys
import wave
from pathlib import Path

KSB_MAGIC = b"KSND"
KSB_VERSION = 1
KSB_HEADER_STRUCT = struct.Struct("<4sHHII")
KSB_ENTRY_STRUCT = struct.Struct("<16sIIIHBB")

assert KSB_HEADER_STRUCT.size == 16
assert KSB_ENTRY_STRUCT.size == 32

BANK_MAX = 64
NAME_MAX = 15
RATE_MIN = 4000
RATE_MAX = 48000

CODEC_PCM8 = 0
CODEC_PCM16 = 1
CODEC_IMA_ADPCM = 2
CODEC_MAP = {
    "pcm8": CODEC_PCM8,
    "pcm16": CODEC_PCM16,
    "adpcm": CODEC_IMA_ADPCM,
    "ima_adpcm": CODEC_IMA_ADPCM,
}

FLAG_LOOP = 1

IMA_INDEX_TABLE = (
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8,
)

IMA_STEP_TABLE = (
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
    19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
)


class ConversionError(Exception):
    pass


SFXR_PRESETS = {
    "pickup": {
        "wave": "square",
        "freq": 660.0,
        "duty": 0.5,
        "attack": 0.002,
        "sustain": 0.055,
        "decay": 0.14,
        "punch": 0.35,
        "arp_mult": 1.498,
        "arp_time": 0.05,
        "gain": 0.65,
    },
    "laser": {
        "wave": "sawtooth",
        "freq": 920.0,
        "min_freq": 140.0,
        "slide": -2800.0,
        "delta_slide": -1200.0,
        "attack": 0.002,
        "sustain": 0.04,
        "decay": 0.12,
        "punch": 0.25,
        "hp_cutoff": 0.05,
        "gain": 0.6,
    },
    "explosion": {
        "wave": "noise",
        "freq": 240.0,
        "slide": -320.0,
        "attack": 0.004,
        "sustain": 0.12,
        "decay": 0.32,
        "punch": 0.55,
        "lp_cutoff": 0.35,
        "gain": 0.8,
    },
    "powerup": {
        "wave": "square",
        "freq": 360.0,
        "duty": 0.4,
        "slide": 950.0,
        "vibrato_depth": 0.08,
        "vibrato_speed": 18.0,
        "attack": 0.005,
        "sustain": 0.14,
        "decay": 0.20,
        "punch": 0.2,
        "arp_mult": 1.25,
        "arp_time": 0.11,
        "gain": 0.65,
    },
    "hit": {
        "wave": "noise",
        "freq": 420.0,
        "slide": -1400.0,
        "attack": 0.001,
        "sustain": 0.03,
        "decay": 0.11,
        "punch": 0.6,
        "lp_cutoff": 0.55,
        "gain": 0.8,
    },
    "jump": {
        "wave": "square",
        "freq": 260.0,
        "duty": 0.45,
        "slide": 980.0,
        "attack": 0.002,
        "sustain": 0.06,
        "decay": 0.11,
        "punch": 0.2,
        "gain": 0.6,
    },
    "blip": {
        "wave": "square",
        "freq": 540.0,
        "duty": 0.5,
        "attack": 0.001,
        "sustain": 0.025,
        "decay": 0.045,
        "punch": 0.15,
        "gain": 0.55,
    },
    "step": {
        "wave": "noise",
        "freq": 180.0,
        "slide": -450.0,
        "attack": 0.002,
        "sustain": 0.015,
        "decay": 0.065,
        "punch": 0.3,
        "lp_cutoff": 0.22,
        "gain": 0.6,
    },
    "death": {
        "wave": "sawtooth",
        "freq": 340.0,
        "min_freq": 65.0,
        "slide": -520.0,
        "delta_slide": -180.0,
        "vibrato_depth": 0.1,
        "vibrato_speed": 14.0,
        "attack": 0.005,
        "sustain": 0.16,
        "decay": 0.28,
        "punch": 0.35,
        "lp_cutoff": 0.5,
        "gain": 0.75,
    },
}


def clamp_i16(val):
    if val < -32768:
        return -32768
    if val > 32767:
        return 32767
    return int(val)


def load_wav_mono(path, target_rate):
    """Loads an 8-bit or 16-bit mono/stereo WAV file and resamples to target_rate."""
    try:
        with wave.open(str(path), "rb") as wf:
            channels = wf.getnchannels()
            width = wf.getsampwidth()
            src_rate = wf.getframerate()
            nframes = wf.getnframes()
            raw = wf.readframes(nframes)
    except (OSError, wave.Error) as exc:
        raise ConversionError(f"cannot read WAV {path}: {exc}") from exc

    if channels not in (1, 2):
        raise ConversionError(f"{path}: unsupported channel count {channels} (expected 1 or 2)")
    if width not in (1, 2):
        raise ConversionError(f"{path}: unsupported sample width {width * 8}-bit (expected 8 or 16)")
    if nframes <= 0 or src_rate <= 0:
        raise ConversionError(f"{path}: empty WAV")

    if width == 1:
        raw_samples = [(b - 128) * 256 for b in raw]
    else:
        count = len(raw) // 2
        raw_samples = list(struct.unpack(f"<{count}h", raw[:count * 2]))

    if channels == 2:
        mono = [(raw_samples[i * 2] + raw_samples[i * 2 + 1]) // 2 for i in range(len(raw_samples) // 2)]
    else:
        mono = raw_samples

    if not mono:
        raise ConversionError(f"{path}: no samples decoded")

    if src_rate == target_rate:
        return [clamp_i16(s) for s in mono]

    out_count = max(1, int(round(len(mono) * float(target_rate) / float(src_rate))))
    out = []
    scale = float(src_rate) / float(target_rate)
    last_idx = len(mono) - 1
    for i in range(out_count):
        pos = i * scale
        idx = int(pos)
        if idx >= last_idx:
            out.append(clamp_i16(mono[last_idx]))
        else:
            frac = pos - idx
            s = mono[idx] + (mono[idx + 1] - mono[idx]) * frac
            out.append(clamp_i16(round(s)))
    return out


def synthesize_sfxr(spec, rate, default_seed=0):
    """Deterministic procedural retro sound synthesizer."""
    if not isinstance(spec, dict):
        raise ConversionError("sfxr spec must be a JSON object")

    params = {
        "wave": "square",
        "freq": 440.0,
        "min_freq": 20.0,
        "duty": 0.5,
        "duty_ramp": 0.0,
        "slide": 0.0,
        "delta_slide": 0.0,
        "vibrato_depth": 0.0,
        "vibrato_speed": 0.0,
        "arp_mult": 1.0,
        "arp_time": 0.0,
        "attack": 0.002,
        "sustain": 0.06,
        "decay": 0.12,
        "punch": 0.0,
        "lp_cutoff": 1.0,
        "hp_cutoff": 0.0,
        "gain": 0.65,
        "seed": default_seed,
    }

    preset_name = spec.get("preset")
    if preset_name is not None:
        if preset_name not in SFXR_PRESETS:
            raise ConversionError(f"unknown sfxr preset '{preset_name}'")
        params.update(SFXR_PRESETS[preset_name])

    for k, v in spec.items():
        if k != "preset":
            params[k] = v

    wave_type = str(params["wave"]).lower()
    if wave_type not in ("square", "sawtooth", "sine", "triangle", "noise"):
        raise ConversionError(f"unknown sfxr wave '{wave_type}'")

    attack_s = max(0.0, float(params["attack"]))
    sustain_s = max(0.0, float(params["sustain"]))
    decay_s = max(0.001, float(params["decay"]))
    total_s = attack_s + sustain_s + decay_s
    total_samples = max(1, int(round(total_s * rate)))

    attack_n = int(round(attack_s * rate))
    sustain_n = int(round(sustain_s * rate))
    decay_n = max(1, total_samples - attack_n - sustain_n)

    rng = random.Random(int(params["seed"]))
    noise_val = rng.uniform(-1.0, 1.0)

    freq = max(1.0, float(params["freq"]))
    min_freq = max(0.0, float(params["min_freq"]))
    slide = float(params["slide"])
    delta_slide = float(params["delta_slide"])
    duty = max(0.05, min(0.95, float(params["duty"])))
    duty_ramp = float(params["duty_ramp"])
    vib_depth = float(params["vibrato_depth"])
    vib_speed = float(params["vibrato_speed"])
    arp_mult = float(params["arp_mult"])
    arp_sample = int(round(float(params["arp_time"]) * rate))
    punch = max(0.0, float(params["punch"]))
    lp_alpha = max(0.01, min(1.0, float(params["lp_cutoff"])))
    hp_alpha = max(0.0, min(0.99, float(params["hp_cutoff"])))
    gain = max(0.0, min(1.0, float(params["gain"])))

    dt = 1.0 / float(rate)
    phase = 0.0
    vib_phase = 0.0
    arp_applied = False
    lp_state = 0.0
    hp_state = 0.0
    prev_raw = 0.0
    out = []

    for i in range(total_samples):
        if arp_mult != 1.0 and not arp_applied and arp_sample > 0 and i >= arp_sample:
            freq *= arp_mult
            arp_applied = True

        slide += delta_slide * dt
        freq += slide * dt
        if freq < min_freq:
            freq = min_freq

        duty = max(0.05, min(0.95, duty + duty_ramp * dt))

        inst_freq = freq
        if vib_depth > 0.0 and vib_speed > 0.0:
            vib_phase += vib_speed * dt * 2.0 * math.pi
            inst_freq *= 1.0 + vib_depth * math.sin(vib_phase)
        inst_freq = max(1.0, min(rate * 0.49, inst_freq))

        if i < attack_n:
            env = (i + 1) / float(max(1, attack_n))
        elif i < attack_n + sustain_n:
            t_sus = (i - attack_n) / float(max(1, sustain_n))
            env = 1.0 + punch * (1.0 - t_sus)
        else:
            t_dec = (i - attack_n - sustain_n) / float(decay_n)
            env = max(0.0, 1.0 - t_dec)

        phase_inc = inst_freq * dt
        phase += phase_inc
        if phase >= 1.0:
            phase -= math.floor(phase)
            if wave_type == "noise":
                noise_val = rng.uniform(-1.0, 1.0)

        if wave_type == "square":
            raw = 1.0 if phase < duty else -1.0
        elif wave_type == "sawtooth":
            raw = 2.0 * phase - 1.0
        elif wave_type == "sine":
            raw = math.sin(phase * 2.0 * math.pi)
        elif wave_type == "triangle":
            raw = 1.0 - 4.0 * abs(phase - 0.5)
        else:
            raw = noise_val

        lp_state += lp_alpha * (raw - lp_state)
        filtered = lp_state
        if hp_alpha > 0.0:
            hp_state = (1.0 - hp_alpha) * (hp_state + filtered - prev_raw)
            prev_raw = filtered
            filtered = hp_state

        val = filtered * env * gain * 32767.0
        out.append(clamp_i16(round(val)))

    return out


def encode_pcm8(samples):
    return bytes(max(0, min(255, 128 + ((s + 128) >> 8))) for s in samples)


def encode_pcm16(samples):
    return struct.pack(f"<{len(samples)}h", *samples)


def encode_ima_adpcm(samples):
    """Encodes signed 16-bit mono samples into KEK's 4-byte-header IMA-ADPCM stream."""
    if not samples:
        raise ConversionError("cannot encode empty sample buffer")

    pred = clamp_i16(samples[0])
    step_idx = 0
    if len(samples) > 1:
        first_diff = abs(samples[1] - pred)
        best_idx = 0
        best_err = abs(IMA_STEP_TABLE[0] - first_diff)
        for i, st in enumerate(IMA_STEP_TABLE):
            err = abs(st - first_diff)
            if err < best_err:
                best_err = err
                best_idx = i
        step_idx = best_idx

    header = struct.pack("<hBB", pred, step_idx, 0)
    nibbles = []

    for s in samples[1:]:
        diff = clamp_i16(s) - pred
        sign = 8 if diff < 0 else 0
        if diff < 0:
            diff = -diff

        step = IMA_STEP_TABLE[step_idx]
        nib = sign
        vpdiff = step >> 3

        if diff >= step:
            nib |= 4
            diff -= step
            vpdiff += step
        step >>= 1
        if diff >= step:
            nib |= 2
            diff -= step
            vpdiff += step
        step >>= 1
        if diff >= step:
            nib |= 1
            vpdiff += step

        if sign:
            pred -= vpdiff
        else:
            pred += vpdiff
        pred = clamp_i16(pred)

        step_idx += IMA_INDEX_TABLE[nib]
        if step_idx < 0:
            step_idx = 0
        elif step_idx > 88:
            step_idx = 88

        nibbles.append(nib & 0x0F)

    packed = bytearray()
    for i in range(0, len(nibbles), 2):
        lo = nibbles[i]
        hi = nibbles[i + 1] if (i + 1) < len(nibbles) else 0
        packed.append(lo | (hi << 4))

    payload = header + bytes(packed)
    expected = 4 + (len(samples) // 2)
    assert len(payload) == expected, (len(payload), expected)
    return payload


def decode_ima_adpcm(payload, sample_count):
    """Reference decoder matching kek_audio.c (used by tests and verification)."""
    if len(payload) < 4 + (sample_count // 2) or sample_count < 1:
        raise ConversionError("invalid IMA-ADPCM payload")
    pred, step_idx, reserved = struct.unpack("<hBB", payload[:4])
    if step_idx > 88 or reserved != 0:
        raise ConversionError("invalid IMA-ADPCM header")

    out = [pred]
    for k in range(1, sample_count):
        nib_idx = k - 1
        b = payload[4 + (nib_idx >> 1)]
        nib = (b >> 4) if (nib_idx & 1) else (b & 0x0F)
        step = IMA_STEP_TABLE[step_idx]
        diff = step >> 3
        if nib & 4:
            diff += step
        if nib & 2:
            diff += step >> 1
        if nib & 1:
            diff += step >> 2
        if nib & 8:
            pred -= diff
        else:
            pred += diff
        pred = clamp_i16(pred)
        step_idx = max(0, min(88, step_idx + IMA_INDEX_TABLE[nib]))
        out.append(pred)
    return out


def encode_sound(samples, codec_name):
    codec = CODEC_MAP.get(codec_name)
    if codec is None:
        raise ConversionError(f"unknown codec '{codec_name}'")
    if codec == CODEC_PCM8:
        return codec, encode_pcm8(samples)
    if codec == CODEC_PCM16:
        return codec, encode_pcm16(samples)
    return codec, encode_ima_adpcm(samples)


def write_wav_mono_i16(path, samples, rate):
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        wf.writeframes(encode_pcm16(samples))


def build_ksb(manifest_path, out_path, dump_wav_dir=None):
    manifest_path = Path(manifest_path)
    base_dir = manifest_path.parent
    try:
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise ConversionError(f"cannot parse manifest {manifest_path}: {exc}") from exc

    sounds_spec = manifest.get("sounds")
    if not isinstance(sounds_spec, list) or len(sounds_spec) == 0:
        raise ConversionError("manifest must contain a non-empty 'sounds' list")
    if len(sounds_spec) > BANK_MAX:
        raise ConversionError(f"too many sounds ({len(sounds_spec)} > {BANK_MAX})")

    default_rate = int(manifest.get("rate", 11025))
    default_codec = str(manifest.get("codec", "adpcm")).lower()

    seen_names = set()
    entries = []
    payload = bytearray()

    for idx, item in enumerate(sounds_spec):
        if not isinstance(item, dict):
            raise ConversionError(f"sound entry #{idx} must be an object")

        name = item.get("name", "")
        if not isinstance(name, str) or not name:
            raise ConversionError(f"sound entry #{idx} has empty name")
        name_bytes = name.encode("utf-8")
        if len(name_bytes) > NAME_MAX:
            raise ConversionError(f"sound name '{name}' exceeds {NAME_MAX} bytes")
        if name in seen_names:
            raise ConversionError(f"duplicate sound name '{name}'")
        seen_names.add(name)

        rate = int(item.get("rate", default_rate))
        if rate < RATE_MIN or rate > RATE_MAX:
            raise ConversionError(f"sound '{name}' rate {rate} outside {RATE_MIN}..{RATE_MAX}")

        codec_name = str(item.get("codec", default_codec)).lower()
        if codec_name not in CODEC_MAP:
            raise ConversionError(f"sound '{name}' has unknown codec '{codec_name}'")

        loop = bool(item.get("loop", False))
        flags = FLAG_LOOP if loop else 0

        has_wav = "wav" in item
        has_sfxr = "sfxr" in item
        if has_wav == has_sfxr:
            raise ConversionError(f"sound '{name}' must specify exactly one of 'wav' or 'sfxr'")

        if has_wav:
            wav_path = Path(item["wav"])
            if not wav_path.is_absolute():
                wav_path = base_dir / wav_path
            samples = load_wav_mono(wav_path, rate)
        else:
            seed = sum((i + 1) * b for i, b in enumerate(name_bytes))
            samples = synthesize_sfxr(item["sfxr"], rate, default_seed=seed)

        if dump_wav_dir is not None:
            write_wav_mono_i16(Path(dump_wav_dir) / f"{name}.wav", samples, rate)

        codec_id, encoded = encode_sound(samples, codec_name)
        offset = len(payload)
        payload.extend(encoded)

        padded_name = name_bytes + b"\x00" * (16 - len(name_bytes))
        entries.append((padded_name, offset, len(encoded), len(samples), rate, codec_id, flags))

    out_path = Path(out_path)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    header = KSB_HEADER_STRUCT.pack(KSB_MAGIC, KSB_VERSION, len(entries), len(payload), 0)
    table = b"".join(KSB_ENTRY_STRUCT.pack(*e) for e in entries)
    out_path.write_bytes(header + table + bytes(payload))
    return len(entries), len(payload)


def main():
    ap = argparse.ArgumentParser(description="Convert WAV/sfxr manifest into a .ksb sound bank.")
    ap.add_argument("manifest", help="Path to sounds.json")
    ap.add_argument("output", help="Output .ksb path")
    ap.add_argument("--dump-wav", help="Optional directory to write audition mono 16-bit WAVs")
    args = ap.parse_args()

    try:
        count, payload_size = build_ksb(args.manifest, args.output, args.dump_wav)
    except ConversionError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    total = Path(args.output).stat().st_size
    print(f"wrote {args.output}: {count} sounds, payload {payload_size} B, total {total} B")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
