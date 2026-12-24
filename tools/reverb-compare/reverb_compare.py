"""Compares reverbs by their sound alone.

  python reverb_compare.py make test.wav            writes the test sound (about 3 minutes, 48 kHz, 24 bit)
  python reverb_compare.py measure a.wav b.wav ...  measures recordings of it, side by side

Play the test sound through a reverb with Mix 100 % and export from the very start of the test sound to its end. Every test
comes several times: a reverb moves all the time, and some trial versions fade out now and then. Parts with a fade
are found and left out. Needs NumPy.
"""
import struct
import sys

import numpy as np

RATE = 48000
OCTAVES = [125, 250, 500, 1000, 2000, 4000, 8000, 12000]


def schedule():
    """(kind, start in s, length in s until the next test)"""
    # from quiet to loud: the tail of a loud test would hide a click that comes after it
    order = 6 * ["click"] + 3 * ["left"] + 2 * ["soft"] + 3 * ["note"] + 2 * ["tone"] + 2 * ["noise"] + ["phrase"]
    length = {"click": 9.0, "left": 7.0, "tone": 13.0, "noise": 10.0, "note": 8.0, "soft": 7.0, "phrase": 14.0}
    out, at = [], 1.0
    for kind in order:
        out.append((kind, at, length[kind]))
        at += length[kind]
    return out, at


def pink(n):
    rng = np.random.default_rng(5)
    f = np.fft.rfftfreq(n, 1 / RATE)
    shape = np.where(f > 20, 1 / np.sqrt(np.maximum(f, 20)), 0)
    x = np.fft.irfft(np.fft.rfft(rng.standard_normal(n)) * shape, n)
    return x / np.sqrt(np.mean(x * x))


def soft_ends(x, seconds=0.1):
    n = int(seconds * RATE)
    w = 0.5 - 0.5 * np.cos(np.pi * np.arange(n) / n)
    x[:n] *= w
    x[-n:] *= w[::-1]
    return x


def test_sound():
    plan, total = schedule()
    x = np.zeros((int(total * RATE), 2))
    for kind, at, _ in plan:
        i = int(at * RATE)
        if kind == "click":
            x[i] = 0.9
        elif kind == "left":
            x[i, 0] = 0.9
        elif kind == "tone":      # held, for the movement
            y = soft_ends(0.25 * np.sin(2 * np.pi * 1000 * np.arange(8 * RATE) / RATE))
            x[i:i + len(y)] += y[:, None]
        elif kind in ("note", "soft"):   # one second, for the grain in its tail; soft: 24 dB quieter
            y = soft_ends((0.4 if kind == "note" else 0.4 * 10 ** (-24 / 20)) * np.sin(2 * np.pi * 500 * np.arange(RATE) / RATE))
            x[i:i + len(y)] += y[:, None]
        elif kind == "noise":
            y = soft_ends(0.1 * pink(5 * RATE))
            x[i:i + len(y)] += y[:, None]
        else:                     # a few plucked notes and a chord, only for listening
            for start, chord in [(0, [110]), (0.5, [165]), (1, [220]), (1.5, [277]), (2, [330]), (3, [110, 165, 220, 277, 330])]:
                j = i + int(start * RATE)
                t = np.arange(5 * RATE) / RATE
                for f0 in chord:
                    for h in range(1, 12):
                        y = 0.16 / h / len(chord) ** 0.5 * np.exp(-t * (1.2 + 0.7 * h)) * np.sin(2 * np.pi * f0 * h * t)
                        x[j:j + len(y)] += y[:, None]
    return x


def write_wav(path, x):
    data = np.clip(np.round(x * 8388607), -8388608, 8388607).astype("<i4")
    raw = data.reshape(-1, 1).view(np.uint8).reshape(-1, 4)[:, :3].tobytes()
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(raw)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 2, RATE, RATE * 6, 6, 24)
                + b"data" + struct.pack("<I", len(raw)) + raw)


def read_wav(path):
    with open(path, "rb") as f:
        b = f.read()
    if b[:4] != b"RIFF" or b[8:12] != b"WAVE":
        raise SystemExit(f"{path}: not a WAV file")
    at, fmt, raw = 12, None, None
    while at + 8 <= len(b):
        name, size = b[at:at + 4], struct.unpack("<I", b[at + 4:at + 8])[0]
        body = b[at + 8:at + 8 + size]
        if name == b"fmt ":
            fmt = struct.unpack("<HHIIHH", body[:16])
            if fmt[0] == 0xFFFE:
                fmt = (struct.unpack("<H", body[24:26])[0],) + fmt[1:]
        elif name == b"data":
            raw = body
        at += 8 + size + (size & 1)
    if fmt is None or raw is None:
        raise SystemExit(f"{path}: damaged WAV file")
    kind, channels, rate, _, _, bits = fmt
    raw = raw[:len(raw) // (channels * bits // 8) * (channels * bits // 8)]
    if kind == 3:
        x = np.frombuffer(raw, "<f4" if bits == 32 else "<f8").astype(float)
    elif bits == 24:
        u = np.frombuffer(raw, np.uint8).reshape(-1, 3).astype(np.int32)
        x = ((u[:, 0] << 8 | u[:, 1] << 16 | u[:, 2] << 24) >> 8) / 8388608.0
    elif bits in (16, 32):
        x = np.frombuffer(raw, f"<i{bits // 8}") / 2.0 ** (bits - 1)
    else:
        raise SystemExit(f"{path}: {bits} bits are not supported")
    x = x.reshape(-1, channels)
    return rate, np.repeat(x, 2, axis=1) if channels == 1 else x[:, :2]


def db(power):
    return 10 * np.log10(np.maximum(power, 1e-30))


def band(x, fs, low, high):
    """Steep filter, both ways in time at once (no delay)."""
    n = len(x)
    size = 1 << int(np.ceil(np.log2(2 * n)))
    f = np.fft.rfftfreq(size, 1 / fs)
    shape = np.ones(len(f))
    if low:
        shape /= np.sqrt(1 + (low / np.maximum(f, 1e-3)) ** 16)
    if high:
        shape /= np.sqrt(1 + (f / high) ** 16)
    return np.fft.irfft(np.fft.rfft(x, size, axis=0) * shape[:, None], size, axis=0)[:n]


def without_fades(takes, fs, drop):
    """Leaves out takes in which the sound is missing for a while: drop dB or more under the loudest other take."""
    step = int(0.1 * fs)
    n = min(len(t) for t in takes) // step
    level = np.array([db(np.mean(t[:n * step].reshape(n, -1) ** 2, axis=1)) for t in takes])
    best = level.max(axis=0)
    heard = best > best.max() - 45   # below that there is only the end of the tail
    missing = [(((best - own) > drop) & heard) for own in level]
    bad = [max((len(run) for run in "".join("x" if m else " " for m in miss).split()), default=0) >= 2 for miss in missing]
    good = [t for t, b in zip(takes, bad) if not b]
    return (good or takes), len(takes) - len(good)


def decay_time(power, fs, top=-8, bottom=-35):
    curve = db(np.cumsum(power[::-1])[::-1])
    curve -= curve[0]
    use = (curve < top) & (curve > bottom)
    if use.sum() < 50 or curve[-1] > bottom - 5:
        return np.nan
    return -60 / np.polyfit(np.nonzero(use)[0] / fs, curve[use], 1)[0]


def density(x, fs, at):
    n = int(0.02 * fs)
    y = x[int(at * fs):int(at * fs) + n]
    return np.mean(np.abs(y) > np.sqrt(np.mean(y * y) + 1e-30)) / 0.3173


def measure(path):
    fs, x = read_wav(path)
    plan, total = schedule()
    if len(x) / fs < total - 14.5:
        raise SystemExit(f"{path}: {len(x) / fs:.0f} s long, the test sound has {total:.0f} s. Export all of it.")
    takes = {}
    for kind, at, length in plan:
        takes.setdefault(kind, []).append(x[int(at * fs):int((at + length) * fs) - int(0.05 * fs)])
    dropped = 0
    for kind in takes:
        if kind != "phrase":
            # a single tone goes up and down by itself in a moving reverb; clicks and noise hardly do
            takes[kind], bad = without_fades(takes[kind], fs, 18 if kind in ("tone", "note", "soft") else 6)
            dropped += bad
    r = {}
    clicks = takes["click"]

    mono = [np.abs(c).max(axis=1) for c in clicks]
    start = min(int(np.argmax(m > 0.02 * m.max())) for m in mono)
    r["Starts after, ms"] = 1000 * start / fs
    clicks = [c[start:] for c in clicks]
    for f in OCTAVES:
        if f * 1.42 < 0.5 * fs:
            power = np.mean([np.sum(band(c, fs, f / 1.41, f * 1.41) ** 2, axis=1) for c in clicks], axis=0)
            r[f"Rings at {f} Hz, s"] = decay_time(power, fs)
    power = np.mean([np.sum(c ** 2, axis=1) for c in clicks], axis=0)
    longest = max((v for k, v in r.items() if k.startswith("Rings") and np.isfinite(v)), default=0)
    if longest > 7:
        print(f"{path}: rings {longest:.0f} s. The gaps in the test sound are too short for that; use a shorter setting.")
    r["First 80 ms against the rest, dB"] = db(power[:int(0.08 * fs)].sum()) - db(power[int(0.08 * fs):].sum())
    r["Loudest after, ms"] = 1000 * (np.argmax(np.convolve(power, np.ones(int(0.02 * fs)), "valid")) / fs + 0.01)
    for at in (0.02, 0.05, 0.1):
        r[f"Density at {1000 * at:.0f} ms (noise 1.0)"] = np.mean([density(c[:, ch], fs, at) for c in clicks for ch in (0, 1)])
    ringing = []
    n, t1k = 32768, r["Rings at 1000 Hz, s"]
    if np.isfinite(t1k):
        for c in clicks:
            for ch in (0, 1):
                y = c[int(0.12 * fs):int(0.12 * fs) + n, ch] * 10 ** (3 * np.arange(n) / fs / t1k) * np.hanning(n)
                p = np.abs(np.fft.rfft(y)) ** 2
                local = np.convolve(p, np.ones(401) / 401, "same")
                ringing.append(np.std(db(p / local)[int(300 * n / fs):int(3000 * n / fs)]))
    r["Ringing, dB (noise 5.6)"] = np.mean(ringing) if ringing else np.nan

    noise = [t[int(1.5 * fs):int(4.8 * fs)] for t in takes["noise"]]
    dry = test_sound()
    at = next(a for k, a, _ in plan if k == "noise")
    source = dry[int((at + 1.5) * RATE):int((at + 4.8) * RATE)]

    def level(y, rate, f):
        p = np.abs(np.fft.rfft(y, axis=0)) ** 2 / len(y) ** 2
        hz = np.fft.rfftfreq(len(y), 1 / rate)
        return db(p[(hz > f / 1.41) & (hz < f * 1.41)].sum())
    tone = {f: np.mean([level(y, fs, f) for y in noise]) - level(source, RATE, f) for f in [63] + OCTAVES}
    for f in tone:
        if f != 1000:
            r[f"Tone at {f} Hz, dB against 1 kHz"] = tone[f] - tone[1000]
    size = 8192
    spectrum = np.mean([np.mean(np.abs(np.fft.rfft(y[i:i + size] * np.hanning(size)[:, None], axis=0)) ** 2, axis=1)
                        for y in noise for i in range(0, len(y) - size, size)], axis=0)
    wet = np.convolve(spectrum * np.maximum(np.arange(len(spectrum)), 1), np.ones(25) / 25, "same")   # pink: make it flat
    hz = np.arange(len(wet)) * fs / size
    ref = np.median(wet[(hz > 2000) & (hz < 5000)])
    above = np.nonzero((db(wet / ref) > -20) & (hz < 0.49 * fs))[0]
    r["Highs reach, kHz (-20 dB)"] = hz[above[-1]] / 1000
    both = np.concatenate(noise)
    r["Left and right alike (1 = mono)"] = np.sum(both[:, 0] * both[:, 1]) / np.sqrt(np.sum(both[:, 0] ** 2) * np.sum(both[:, 1] ** 2))
    left = np.mean([np.sum(t ** 2, axis=0) for t in takes["left"]], axis=0)
    r["Left click heard right, dB"] = db(left[1]) - db(left[0])

    # movement: the held 1 kHz tone, turned down to 0 Hz; how fast that wanders is the change of pitch
    spread, regular = [], []
    for t in takes["tone"]:
        for ch in (0, 1):
            y = t[int(2.5 * fs):int(7.5 * fs), ch]
            hop = int(0.01 * fs)
            z = y * np.exp(-2j * np.pi * 1000 * np.arange(len(y)) / fs)
            z = z[:len(z) // hop * hop].reshape(-1, hop).mean(axis=1)
            speed = np.sqrt(np.sum(np.abs(np.diff(z)) ** 2) / np.sum(np.abs(z) ** 2)) / (2 * np.pi * 0.01)
            spread.append(1200 * np.log2(1 + speed / 1000))
    r["Pitch movement, cents"] = np.mean(spread)

    def grain(t):
        tail = slice(int(1.5 * fs), int(2.5 * fs))
        return db(np.mean(band(t, fs, 2000, None)[tail] ** 2)) - db(np.mean(t[tail] ** 2))
    r["Grain under a loud note, dB"] = np.mean([grain(t) for t in takes["note"]])
    r["Grain under a soft note, dB"] = np.mean([grain(t) for t in takes["soft"]])
    loud = np.mean([db(np.mean(t[int(0.5 * fs):int(1.0 * fs)] ** 2)) for t in takes["note"]])
    soft = np.mean([db(np.mean(t[int(0.5 * fs):int(1.0 * fs)] ** 2)) for t in takes["soft"]])
    r["Squeezes loud notes, dB"] = 24 - (loud - soft)
    r["Tests left out (fades)"] = dropped
    return r


def main():
    if len(sys.argv) >= 3 and sys.argv[1] == "make":
        x = test_sound()
        write_wav(sys.argv[2], x)
        print(f"{sys.argv[2]}: {len(x) / RATE:.0f} s, peak {np.abs(x).max():.2f}")
    elif len(sys.argv) >= 3 and sys.argv[1] == "measure":
        names = [p.replace("\\", "/").split("/")[-1][:-4][:16] for p in sys.argv[2:]]
        results = [measure(p) for p in sys.argv[2:]]
        print(" " * 36 + "".join(f"{n:>18}" for n in names))
        for key in results[0]:
            print(f"{key:<36}" + "".join(f"{r.get(key, np.nan):18.2f}" for r in results))
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main()
