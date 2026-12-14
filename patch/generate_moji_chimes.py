#!/usr/bin/env python3
"""Generate small, original Moji Wellness chimes as mono OGG/Opus assets.

Only Python's standard library and ffmpeg are required. The generated assets are
copied into XiaoZhi main/assets/common by apply_moji_smart_display.py.
"""
from __future__ import annotations

import argparse
import math
import shutil
import struct
import subprocess
import tempfile
import wave
from pathlib import Path

SAMPLE_RATE = 48_000
CHIMES = {
    "moji_wellness_break": [
        (0.00, 0.72, 659.25, 0.13, 2.0),
        (0.22, 0.90, 987.77, 0.105, 2.5),
    ],
    "moji_wellness_water": [
        (0.00, 0.28, 1174.66, 0.12, 7.0),
        (0.17, 0.52, 880.00, 0.11, 4.0),
        (0.39, 0.55, 1318.51, 0.085, 4.2),
    ],
    "moji_wellness_eyes": [
        (0.00, 0.90, 523.25, 0.12, 1.8),
        (0.34, 1.05, 783.99, 0.09, 2.2),
    ],
    "moji_wellness_move": [
        (0.00, 0.42, 440.00, 0.11, 3.0),
        (0.16, 0.48, 587.33, 0.11, 3.0),
        (0.34, 0.78, 659.25, 0.10, 2.3),
    ],
    "moji_wellness_breathing": [
        (0.00, 1.15, 392.00, 0.10, 1.0),
        (0.38, 1.15, 523.25, 0.075, 1.1),
    ],
    "moji_wellness_focus": [
        (0.00, 0.48, 587.33, 0.10, 3.5),
        (0.24, 0.62, 739.99, 0.095, 3.0),
    ],
    "moji_wellness_pomodoro": [
        (0.00, 0.44, 659.25, 0.11, 3.5),
        (0.24, 0.52, 783.99, 0.11, 3.0),
        (0.50, 0.94, 987.77, 0.10, 2.3),
    ],
}


def render_note(freq: float, duration: float, gain: float, decay: float) -> list[float]:
    count = int(SAMPLE_RATE * duration)
    result: list[float] = []
    harmonics = (1.0, 0.22, 0.07)
    for index in range(count):
        t = index / SAMPLE_RATE
        envelope = (1.0 - math.exp(-t * 75.0)) * math.exp(-decay * t)
        sample = 0.0
        for harmonic, level in enumerate(harmonics, start=1):
            sample += level * math.sin(2.0 * math.pi * freq * harmonic * t) / (harmonic ** 0.25)
        result.append(gain * envelope * sample)
    return result


def render_chime(events: list[tuple[float, float, float, float, float]]) -> list[float]:
    end_seconds = max(start + duration for start, duration, *_ in events) + 0.25
    output = [0.0] * int(end_seconds * SAMPLE_RATE)
    for start, duration, freq, gain, decay in events:
        note = render_note(freq, duration, gain, decay)
        offset = int(start * SAMPLE_RATE)
        for index, sample in enumerate(note):
            output[offset + index] += sample
    peak = max((abs(sample) for sample in output), default=1.0)
    # Normalize each chime to a consistent but still gentle peak level.
    scale = min(8.0, 0.72 / max(peak, 1e-9))
    return [max(-0.98, min(0.98, sample * scale)) for sample in output]


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    args = parser.parse_args()
    ffmpeg = shutil.which(args.ffmpeg)
    if not ffmpeg:
        raise SystemExit(f"ffmpeg not found: {args.ffmpeg}")
    args.output_dir.mkdir(parents=True, exist_ok=True)

    for name, events in CHIMES.items():
        samples = render_chime(events)
        with tempfile.NamedTemporaryFile(suffix=".wav", dir=args.output_dir, delete=False) as tmp:
            wav_path = Path(tmp.name)
        ogg_path = args.output_dir / f"{name}.ogg"
        try:
            with wave.open(str(wav_path), "wb") as stream:
                stream.setnchannels(1)
                stream.setsampwidth(2)
                stream.setframerate(SAMPLE_RATE)
                pcm = b"".join(struct.pack("<h", int(sample * 32767)) for sample in samples)
                stream.writeframes(pcm)
            subprocess.run(
                [
                    ffmpeg, "-hide_banner", "-loglevel", "error", "-y",
                    "-i", str(wav_path), "-c:a", "libopus", "-b:a", "24k",
                    "-vbr", "on", "-compression_level", "10",
                    "-frame_duration", "20", "-application", "audio",
                    str(ogg_path),
                ],
                check=True,
            )
        finally:
            wav_path.unlink(missing_ok=True)
        print(f"[audio] {ogg_path.name}: {ogg_path.stat().st_size} bytes")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
