#!/usr/bin/env python3
"""Generate crisp procedural arcade sound effects for Rock Paper Scissors.

Outputs 24 kHz 16-bit mono PCM WAV files into assets_src/ for the Host simulator
(/sfx/<name>.wav) and native audio pipelines.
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


def mix_note(
    buf: list[float],
    start_s: float,
    dur_s: float,
    freq: float,
    gain: float,
    decay: float,
    harmonic: float = 0.25,
    glide: float = 0.0,
) -> None:
    start_i = max(0, int(start_s * RATE))
    count = int(dur_s * RATE)
    end_i = min(len(buf), start_i + count)
    phase = 0.0
    for i in range(start_i, end_i):
        t = (i - start_i) / RATE
        attack = min(1.0, t / 0.004)
        env = attack * math.exp(-t * decay)
        f = freq + glide * t
        phase += 2.0 * math.pi * f / RATE
        sig = math.sin(phase) + harmonic * math.sin(2.0 * phase)
        buf[i] += gain * env * sig


def sfx_select() -> list[float]:
    buf = [0.0] * int(RATE * 0.09)
    mix_note(buf, 0.0, 0.085, 620.0, 0.42, 34.0, harmonic=0.18, glide=1400.0)
    mix_note(buf, 0.015, 0.06, 980.0, 0.22, 40.0, harmonic=0.1)
    return buf


def sfx_countdown(freq: float, accent: bool = False) -> list[float]:
    dur = 0.19 if accent else 0.15
    buf = [0.0] * int(RATE * dur)
    rng = random.Random(int(freq))
    # Soft wooden knock transient
    for i in range(min(len(buf), int(RATE * 0.025))):
        t = i / RATE
        buf[i] += 0.16 * rng.uniform(-1.0, 1.0) * math.exp(-t * 140.0)
    mix_note(buf, 0.0, dur, freq, 0.52, 16.0 if accent else 20.0, harmonic=0.22)
    if accent:
        mix_note(buf, 0.012, 0.16, freq * 1.5, 0.30, 14.0, harmonic=0.15)
    return buf


def sfx_win() -> list[float]:
    buf = [0.0] * int(RATE * 0.42)
    notes = [(0.00, 523.25), (0.065, 659.25), (0.13, 783.99), (0.195, 1046.50)]
    for start, freq in notes:
        mix_note(buf, start, 0.22, freq, 0.38, 10.5, harmonic=0.28)
    return buf


def sfx_lose() -> list[float]:
    buf = [0.0] * int(RATE * 0.40)
    notes = [(0.00, 349.23, -40.0), (0.11, 293.66, -45.0), (0.22, 220.00, -55.0)]
    for start, freq, glide in notes:
        mix_note(buf, start, 0.18, freq, 0.40, 9.5, harmonic=0.32, glide=glide)
    return buf


def sfx_draw() -> list[float]:
    buf = [0.0] * int(RATE * 0.28)
    mix_note(buf, 0.00, 0.12, 440.0, 0.36, 18.0, harmonic=0.20)
    mix_note(buf, 0.10, 0.16, 440.0, 0.34, 15.0, harmonic=0.25)
    mix_note(buf, 0.10, 0.16, 659.25, 0.18, 16.0, harmonic=0.10)
    return buf


def sfx_match_win() -> list[float]:
    buf = [0.0] * int(RATE * 0.78)
    seq = [
        (0.00, 0.14, 523.25, 0.36),
        (0.09, 0.14, 659.25, 0.36),
        (0.18, 0.14, 783.99, 0.38),
        (0.27, 0.22, 1046.50, 0.44),
        (0.42, 0.12, 783.99, 0.32),
        (0.51, 0.27, 1046.50, 0.48),
    ]
    for start, dur, freq, gain in seq:
        mix_note(buf, start, dur, freq, gain, 7.5, harmonic=0.30)
        mix_note(buf, start, dur, freq * 2.0, gain * 0.22, 11.0, harmonic=0.0)
    return buf


def sfx_match_lose() -> list[float]:
    buf = [0.0] * int(RATE * 0.68)
    seq = [
        (0.00, 0.18, 392.00, -25.0),
        (0.15, 0.18, 349.23, -25.0),
        (0.30, 0.18, 293.66, -30.0),
        (0.45, 0.23, 246.94, -45.0),
    ]
    for start, dur, freq, glide in seq:
        mix_note(buf, start, dur, freq, 0.38, 7.2, harmonic=0.28, glide=glide)
    return buf


def sfx_reset() -> list[float]:
    buf = [0.0] * int(RATE * 0.20)
    mix_note(buf, 0.00, 0.10, 523.25, 0.32, 22.0, harmonic=0.15, glide=-180.0)
    mix_note(buf, 0.07, 0.13, 659.25, 0.34, 18.0, harmonic=0.18, glide=220.0)
    return buf


def main() -> None:
    save_wav("select.wav", sfx_select())
    save_wav("countdown_1.wav", sfx_countdown(392.00, accent=False))
    save_wav("countdown_2.wav", sfx_countdown(493.88, accent=False))
    save_wav("countdown_3.wav", sfx_countdown(587.33, accent=True))
    save_wav("win.wav", sfx_win())
    save_wav("lose.wav", sfx_lose())
    save_wav("draw.wav", sfx_draw())
    save_wav("match_win.wav", sfx_match_win())
    save_wav("match_lose.wav", sfx_match_lose())
    save_wav("reset.wav", sfx_reset())


if __name__ == "__main__":
    main()
