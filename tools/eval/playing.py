"""Measure expressive playing and write listening examples using a built tp_render.

python tools/eval/playing.py build/Release/tools/render/tp_render.exe build/quality/current
"""
import argparse
from pathlib import Path
import subprocess
import sys
from tempfile import NamedTemporaryFile

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "reference"))
from double_tests import FS, played, scenarios
from metrics import spec_distance
from synth import partial_freqs
from wavio import read_wav, write_wav


def render(engine, value, x):
    # Close the file handles before the external renderer reopens them on Windows.
    with NamedTemporaryFile(dir=folder, suffix=".wav", delete_on_close=False) as src, \
            NamedTemporaryFile(dir=folder, suffix=".wav", delete_on_close=False) as dst:
        src.close()
        dst.close()
        write_wav(src.name, np.pad(x, (0, FS if engine == "double-studio" else 2048)), FS)
        msg = subprocess.check_output([exe, engine, str(value), src.name, dst.name, "64"], text=True)
        stats = dict(line.split() for line in msg.splitlines())
        latency = int(stats["latency"])
        y, rate = read_wav(dst.name)
    if rate != FS or len(y) < latency + len(x) or not np.isfinite(y).all() or not y.any():
        raise ValueError(f"Invalid {engine} render")
    return y[latency:latency+len(x)], stats


def save(name, parts):
    samples = np.concatenate(parts)
    gain = min(0.115 / np.sqrt(np.mean(samples**2)), 0.98 / np.abs(samples).max())
    write_wav(folder / (name + ".wav"), gain * samples, FS)


def phrase(f0, bend, depth, speed, shift):
    # Pick, hold, bend, vibrato, release. Integrate the *same* finger motion at both tunings.
    t = np.arange(2 * FS) / FS
    curve = np.interp(t, [0, .22, .48, 1.26, 1.52, 2], [0, 0, bend, bend, 0, 0])
    curve += depth * np.sin(2*np.pi*speed*t) * np.clip((t - .35) * 10, 0, 1)
    phase = 2*np.pi*np.cumsum(2**(curve/1200)) / FS
    envelope = np.clip((t-.04)*500, 0, 1) * np.clip((1.95-t)*20, 0, 1)
    x, target = np.zeros_like(t), np.zeros_like(t)
    ratio = 2**(shift/12)
    rng = np.random.default_rng(18)
    for h, f in enumerate(partial_freqs(f0), 1):
        amp = .32 * envelope * np.exp(-t*(.28 + h*.12)) / h
        phi = rng.uniform(0, 2*np.pi)
        x += amp * np.cos(f*phase + phi)
        target += amp * np.cos(ratio*f*phase + phi)
    return x, target, ratio * partial_freqs(f0)[0] * phase


def pitch_error(y, phase):
    # Demodulate the fundamental against the known bend, follow the phase error every 5 ms.
    n = int(.032 * FS)
    idx = np.arange(int(.16*FS), int(1.86*FS), int(.005*FS))
    frames = idx[:, None] + np.arange(n)
    z = ((y * np.exp(-1j*phase))[frames] * np.hanning(n)).sum(axis=1)
    cents = 1200*np.log2(1 + np.angle(z[1:]*z[:-1].conj()) / np.diff(phase[idx+n//2]))
    return np.percentile(np.abs(cents), 95)


def similarity(stereo):
    # Strongest match after allowing either take to lead by up to 12 ms. A delayed copy scores near 1.
    n = 4096
    w = np.hanning(n)
    band = np.fft.rfftfreq(n, 1/FS)
    keep = (band >= 400) & (band < 6000)
    matches = []
    for start in range(0, len(stereo)-n, n//2):
        left, right = np.fft.rfft(stereo[start:start+n].T * w) * keep
        power = np.sqrt(np.sum(abs(left)**2) * np.sum(abs(right)**2))
        if power < .1:
            continue
        corr = np.fft.irfft(left*right.conj()) * n / (2*power)
        m = int(.012*FS)
        matches.append(np.abs(np.r_[corr[-m:], corr[:m+1]]).max())
    return np.mean(matches)


def transpose():
    parts, scores = [], []
    for f0, bend, depth, speed, shift in [(146.83, 100, 25, 4, -2), (220, 0, 35, 5, -2),
                                         (329.63, 200, 50, 6, -5), (440, 200, 40, 6, -2),
                                         (659.25, 300, 55, 7, 2), (987.77, 100, 35, 5, -7)]:
        x, target, phase = phrase(f0, bend, depth, speed, shift)
        y = render("live", shift, x)[0][:, 0]
        parts.append(y)
        scores.append([pitch_error(y, phase), spec_distance(y, target, FS)])
        print(f"{f0:6.1f} Hz {shift:+} st, pitch p95 {scores[-1][0]:6.2f} cents, spectral error {scores[-1][1]:.3f} dB")
    print("Mean of six cases", np.mean(scores, axis=0))
    save("transpose", parts)


def double():
    for engine in ("double", "double-studio"):
        parts = []
        for name, notes, duration, opt in scenarios():
            x = played(notes, duration, opt, 7, np.random.default_rng(3))
            # A hard cut to the latency padding sounds like one more pick to the detectors.
            x[-FS//50:] *= np.linspace(1.0, 0.0, FS//50)
            results = []
            for seed in (1, 7, 19):
                y, stats = render(engine, seed, x)
                left, right = y.T
                mono = 10*np.log10(np.sum((left+right)**2)/np.sum(y**2))
                balance = 10*np.log10(np.sum(left**2)/np.sum(right**2))
                results.append([similarity(y), mono, abs(balance)])
                if seed == 1:
                    parts.append(y)
            sim, mono, balance = np.mean(results, axis=0)
            expected = len({t for _, t, _ in notes})
            print(f"{engine:13} {name:6} picks {stats['picks']}/{expected}, similarity {sim:.3f}, "
                  f"mono {mono:+.2f} dB, imbalance {balance:.2f} dB")
        save(engine, parts)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("renderer", type=Path)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--only", choices=["transpose", "double"])
    args = parser.parse_args()
    exe = args.renderer.resolve()
    folder = args.folder
    folder.mkdir(exist_ok=True, parents=True)
    if args.only != "double":
        transpose()
    if args.only != "transpose":
        double()
