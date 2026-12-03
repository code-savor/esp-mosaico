#!/usr/bin/env python3
"""Generate procedural dice rolling SFX and 1-6 result jingles for dice_game.

Outputs 24 kHz 16-bit mono PCM WAV files into assets_src/ for both Host browser
audio (/sfx/<name>.wav) and ESP32-S31 embedded .sound assets.
"""
from __future__ import annotations

import math
import random
import struct
import wave
from pathlib import Path

RATE = 24000
ROOT = Path(__file__).resolve().parent


def save_wav(name: str, samples: list[float]) -> None:
    peak = max((abs(s) for s in samples), default=1.0)
    scale = 0.88 / peak if peak > 0.88 else 1.0
    pcm = b"".join(
        struct.pack("<h", max(-32767, min(32767, int(v * scale * 32767.0))))
        for v in samples
    )
    with wave.open(str(ROOT / name), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(RATE)
        out.writeframes(pcm)


def mix_tone(
    buf: list[float],
    start_s: float,
    dur_s: float,
    freq: float,
    gain: float,
    decay: float,
    wave_type: str = "tri",
    glide: float = 0.0,
    vibrato_hz: float = 0.0,
) -> None:
    start_i = max(0, int(start_s * RATE))
    end_i = min(len(buf), start_i + int(dur_s * RATE))
    phase = 0.0
    for i in range(start_i, end_i):
        t = (i - start_i) / RATE
        attack = min(1.0, t / 0.004)
        env = attack * math.exp(-t * decay)
        f = freq + glide * t
        if vibrato_hz > 0.0:
            f *= 1.0 + 0.015 * math.sin(2.0 * math.pi * vibrato_hz * t)
        phase += 2.0 * math.pi * f / RATE
        if wave_type == "square":
            raw = 1.0 if math.sin(phase) >= 0.0 else -1.0
            sig = 0.55 * raw + 0.45 * math.sin(phase)
        elif wave_type == "tri":
            frac = (phase / (2.0 * math.pi)) % 1.0
            tri = 4.0 * abs(frac - 0.5) - 1.0
            sig = 0.65 * tri + 0.35 * math.sin(phase)
        else:
            sig = math.sin(phase) + 0.25 * math.sin(2.0 * phase)
        buf[i] += gain * env * sig


def mix_wood_click(buf: list[float], start_s: float, freq: float, gain: float, seed: int) -> None:
    rng = random.Random(seed)
    start_i = max(0, int(start_s * RATE))
    end_i = min(len(buf), start_i + int(0.055 * RATE))
    low = 0.0
    for i in range(start_i, end_i):
        t = (i - start_i) / RATE
        noise = rng.uniform(-1.0, 1.0)
        low = low * 0.65 + noise * 0.35
        knock = math.sin(2.0 * math.pi * freq * t) * math.exp(-t * 85.0)
        overtone = math.sin(2.0 * math.pi * (freq * 2.15) * t) * math.exp(-t * 120.0)
        tap = low * math.exp(-t * 110.0)
        buf[i] += gain * (0.55 * knock + 0.28 * overtone + 0.35 * tap)


def sfx_select() -> list[float]:
    buf = [0.0] * int(RATE * 0.09)
    mix_tone(buf, 0.0, 0.08, 660.0, 0.40, 32.0, wave_type="tri", glide=1100.0)
    return buf


def sfx_shake(variant: int) -> list[float]:
    buf = [0.0] * int(RATE * 0.16)
    base_f = 580.0 + variant * 85.0
    offsets = [(0.000, 1.0), (0.042, 0.78), (0.086, 0.92), (0.118, 0.60)]
    for idx, (off, amp) in enumerate(offsets):
        mix_wood_click(buf, off, base_f + idx * 95.0, 0.52 * amp, 100 + variant * 17 + idx)
    return buf


def sfx_roll(variant: int) -> list[float]:
    buf = [0.0] * int(RATE * 0.22)
    base_f = 520.0 if variant == 1 else 440.0
    hits = [(0.00, 0.95), (0.055, 0.80), (0.125, 0.65)] if variant == 1 else [
        (0.00, 0.85), (0.085, 0.62), (0.165, 0.45)
    ]
    for idx, (off, amp) in enumerate(hits):
        mix_wood_click(buf, off, base_f + idx * 55.0, 0.56 * amp, 300 + variant * 31 + idx)
    return buf


def sfx_land() -> list[float]:
    buf = [0.0] * int(RATE * 0.12)
    mix_wood_click(buf, 0.0, 340.0, 0.68, 777)
    mix_wood_click(buf, 0.045, 420.0, 0.30, 778)
    return buf


def sfx_face_1() -> list[float]:
    """Playful 'uh-oh' descending retro trombone for rolling 1."""
    buf = [0.0] * int(RATE * 0.64)
    notes = [(0.00, 0.15, 293.66, -15.0), (0.14, 0.15, 277.18, -15.0),
             (0.28, 0.15, 261.63, -20.0), (0.42, 0.22, 246.94, -55.0)]
    for st, dur, freq, glide in notes:
        mix_tone(buf, st, dur, freq, 0.40, 6.0, wave_type="square", glide=glide, vibrato_hz=5.5)
    return buf


def sfx_face_2() -> list[float]:
    """Quirky low two-step chiptune cadence for rolling 2."""
    buf = [0.0] * int(RATE * 0.42)
    mix_tone(buf, 0.00, 0.14, 329.63, 0.38, 12.0, wave_type="tri")
    mix_tone(buf, 0.12, 0.14, 293.66, 0.36, 12.0, wave_type="tri")
    mix_tone(buf, 0.24, 0.18, 261.63, 0.34, 9.0, wave_type="tri")
    return buf


def sfx_face_3() -> list[float]:
    """Bouncy balanced triad chime for rolling 3."""
    buf = [0.0] * int(RATE * 0.42)
    for st, freq in ((0.00, 392.00), (0.10, 440.00), (0.20, 493.88)):
        mix_tone(buf, st, 0.18, freq, 0.38, 11.0, wave_type="tri")
    return buf


def sfx_face_4() -> list[float]:
    """Upbeat bright 4-note major pop for rolling 4."""
    buf = [0.0] * int(RATE * 0.48)
    for st, freq in ((0.00, 440.00), (0.08, 554.37), (0.16, 659.25), (0.24, 880.00)):
        mix_tone(buf, st, 0.20, freq, 0.36, 10.0, wave_type="tri")
    return buf


def sfx_face_5() -> list[float]:
    """Exciting rising arpeggio for rolling 5."""
    buf = [0.0] * int(RATE * 0.56)
    notes = [(0.00, 523.25), (0.075, 659.25), (0.15, 783.99), (0.225, 987.77), (0.30, 1046.50)]
    for st, freq in notes:
        mix_tone(buf, st, 0.22, freq, 0.36, 9.0, wave_type="square")
    return buf


def sfx_face_6() -> list[float]:
    """Sparkling jackpot 8-bit fanfare for rolling 6!"""
    buf = [0.0] * int(RATE * 0.78)
    notes = [
        (0.00, 0.13, 523.25, 0.36),
        (0.08, 0.13, 659.25, 0.36),
        (0.16, 0.13, 783.99, 0.38),
        (0.24, 0.20, 1046.50, 0.44),
        (0.38, 0.12, 783.99, 0.34),
        (0.47, 0.30, 1046.50, 0.48),
    ]
    for st, dur, freq, gain in notes:
        mix_tone(buf, st, dur, freq, gain, 6.8, wave_type="square")
        mix_tone(buf, st, dur, freq * 2.0, gain * 0.25, 10.5, wave_type="sine")
    return buf


def sfx_winner() -> list[float]:
    """Grand celebratory victory melody for match winner screen."""
    buf = [0.0] * int(RATE * 0.96)
    melody = [
        (0.00, 0.13, 523.25, 0.34),
        (0.10, 0.13, 523.25, 0.34),
        (0.20, 0.13, 523.25, 0.34),
        (0.30, 0.22, 659.25, 0.40),
        (0.46, 0.16, 587.33, 0.36),
        (0.58, 0.16, 659.25, 0.38),
        (0.70, 0.26, 783.99, 0.46),
    ]
    for st, dur, freq, gain in melody:
        mix_tone(buf, st, dur, freq, gain, 6.2, wave_type="square")
        mix_tone(buf, st, dur, freq * 0.5, gain * 0.30, 7.0, wave_type="tri")
    return buf


def main() -> None:
    save_wav("select.wav", sfx_select())
    save_wav("shake_1.wav", sfx_shake(0))
    save_wav("shake_2.wav", sfx_shake(1))
    save_wav("shake_3.wav", sfx_shake(2))
    save_wav("roll_1.wav", sfx_roll(1))
    save_wav("roll_2.wav", sfx_roll(2))
    save_wav("land.wav", sfx_land())
    save_wav("face_1.wav", sfx_face_1())
    save_wav("face_2.wav", sfx_face_2())
    save_wav("face_3.wav", sfx_face_3())
    save_wav("face_4.wav", sfx_face_4())
    save_wav("face_5.wav", sfx_face_5())
    save_wav("face_6.wav", sfx_face_6())
    save_wav("winner.wav", sfx_winner())


if __name__ == "__main__":
    main()
