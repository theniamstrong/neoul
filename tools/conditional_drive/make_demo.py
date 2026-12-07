"""Generate labelled synthetic overdrive takes for the train.py example."""

import argparse
import json
from pathlib import Path

import numpy as np
from scipy.io import wavfile
from scipy.signal import lfilter


def excitation(seed, rate):
    rng = np.random.default_rng(seed)
    t = np.arange(rate * 6) / rate
    noise = rng.normal(size=len(t))
    guitar = np.zeros_like(t)
    for pos in range(0, len(t), rate // 3):
        f = rng.choice([82.4, 110, 146.8, 196, 246.9, 329.6])
        s = t[:min(rate // 3, len(t) - pos)]
        note = sum(np.sin(2 * np.pi * f * h * s + rng.uniform(-np.pi, np.pi)) / h
                   for h in range(1, 9))
        guitar[pos:pos + len(s)] = note * np.exp(-7 * s)
    envelope = .06 + .30 * np.sin(2 * np.pi * .47 * t) ** 2
    return np.clip(envelope * (.63 * guitar + .13 * noise), -.85, .85).astype(np.float32)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory", type=Path)
    d = p.parse_args().directory.resolve()
    d.mkdir(parents=True, exist_ok=False)
    fs = 48000
    for key, seed, positions in (
        ("grid", 37, [(g, t) for g in (0, 1.5, 3, 5, 7, 8.5, 10) for t in (0, 5, 10)]),
        ("holdout", 101, [(4, 2.5), (7.5, 7.5)]),
    ):
        x = excitation(seed, fs)
        dry = d / (key + ".wav")
        wavfile.write(dry, fs, x)
        for g, t in positions:
            setting = f"g{g:g}_t{t:g}"
            take = d / setting
            take.mkdir()
            clipped = .4 * np.tanh(x * (1.8 + .85 * g))
            pole = np.exp(-2 * np.pi * (950 * 7 ** (t / 10)) / fs)
            wet = lfilter([1 - pole], [1, -pole], clipped)
            delay = 43
            wavfile.write(take / "output.wav", fs, np.pad(wet[:-delay], (delay, 0)).astype(np.float32))
            meta = {"pedal": "Synthetic Drive Demo", "setting": setting, "inputFile": str(dry),
                    "device": "synthetic", "testLevelDb": 0,
                    "checks": {"passed": True, "latencySamples": delay, "clippedSamples": 0}}
            (take / "capture.json").write_text(json.dumps(meta), encoding="utf-8")


if __name__ == "__main__":
    main()
