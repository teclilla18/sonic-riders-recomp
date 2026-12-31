#!/usr/bin/env python3
"""The engine of gear/Dark Rider/ from Cmart94's "Motorcycle Engines in Km/h" (freesound.org/people/Cmart94/packs/29170, CC BY 4.0: one motorcycle
recorded at rest and at steady speeds):    python bike_engine.py <folder of the pack> <gear folder>        (numpy)
Writes engine-<n>.wav, long loops at 32 kHz, and engine.txt: file, the engine's turns a second (one turn = all its strokes), samples a turn.
In every loop the note is drawn level, one turn has the same whole number of samples all the way, and the loudness is the same: bike_gear.c runs
them side by side on one crank and fades from one to the next as the engine speeds up."""
import glob, sys, wave
import numpy as np
RATE, SECONDS, LEVEL = 32000, 9.0, 0.15
TAKES = (("_0km", 9.7), ("_30km", 21.2), ("_40km", 28.5), ("_50kmh", 37.7), ("_60kmh", 45.5), ("_80kmh", 57.5))   # turns a second, measured

def read(path):
    w = wave.open(path); b = np.frombuffer(w.readframes(w.getnframes()), "u1").reshape(-1, w.getsampwidth()).astype(np.int64); assert w.getsampwidth() == 3 and w.getnchannels() == 1
    v = b[:, 0] | b[:, 1] << 8 | b[:, 2] << 16; return np.where(v >= 1 << 23, v - (1 << 24), v) / 8388608.0, w.getframerate()

def turns(x, rate, f0):
    """how far the engine has turned at every sample: its note followed by the harmonics it has"""
    N, at, f = 16384, [], []; grid = f0 * np.linspace(.93, 1.07, 141); fr = np.fft.rfftfreq(65536, 1 / rate)
    for i in range(0, len(x) - N, N // 8):
        s = np.abs(np.fft.rfft(x[i:i + N] * np.hanning(N), 65536)); at.append(i + N // 2); f.append(grid[np.argmax(sum(np.log(np.interp(grid * m, fr, s) + 1e-6) for m in range(2, 17)))])
    f = np.array([np.median(f[max(0, k - 3):k + 4]) for k in range(len(f))]); f = np.convolve(np.pad(f, 3, "edge"), np.ones(7) / 7, "valid"); return np.cumsum(np.interp(np.arange(len(x)), at, f)) / rate, f

def loop(x, rate, f0, steady):
    X = np.fft.rfft(x); fr = np.fft.rfftfreq(len(x), 1 / rate); X *= 1 / (1 + np.exp(-(fr - 32) / 5)) / (1 + np.exp((fr - 14500) / 300)); x = np.fft.irfft(X, len(x))      # wind and rumble below, nothing above the new rate
    P = round(RATE / f0); t, f = (np.arange(len(x)) * f0 / rate, np.array([f0])) if steady else turns(x, rate, f0)
    y = np.interp(np.interp(np.arange(int(t[-1] * P)) / P, t, np.arange(len(x))), np.arange(len(x)), x)
    k = max(1, 3200 // P) * 2 * P; w = np.hanning(k + 1); w /= w.sum(); y /= np.sqrt(np.convolve(np.pad(y * y, k, "reflect"), w, "same")[k:-k] + 1e-9)          # no swells
    rng = np.random.default_rng(5); F = max(2, 2600 // P) * P; N = round(SECONDS * RATE / P) * P; out = np.zeros(N + F); pos, last = 0, -9 * RATE; up = np.sin(np.linspace(0, np.pi / 2, F)) ** 1.5
    while pos < N:
        L = int(rng.uniform(.7, 1.7) * RATE / P) * P; L = N - pos if N - pos - L < RATE // 2 // P * P else L; s = [q for q in range(0, len(y) - L - F, P) if abs(q - last) > RATE] or [0]
        if pos: tail = out[pos:pos + F] * up; s = sorted(s, key=lambda q: -float(tail @ y[q:q + F]))[:4]        # joined where the strokes fall together
        q = int(rng.choice(s)); g = y[q:q + L + F].copy(); g[:F] *= up; g[-F:] *= up[::-1]; out[pos:pos + len(g)] += g; pos += L; last = q
    out[:F] += out[N:N + F]; out = out[:N]; out *= LEVEL / out.std(); return 0.95 * np.tanh(out / 0.95), P, f

def main(pack, out):
    lines = ["# engine loops: file, turns a second, samples a turn (tools/bike_engine.py; recordings by Cmart94, CC BY 4.0)"]
    for n, (name, f0) in enumerate(TAKES):
        x, rate = read(glob.glob(f"{pack}/*{name}.wav")[0]); y, P, f = loop(x, rate, f0, n == 0)
        with wave.open(f"{out}/engine-{n}.wav", "wb") as w: w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE); w.writeframes((y * 32767).astype("<i2").tobytes())
        lines.append(f"engine-{n}.wav {RATE / P:.3f} {P}"); print(name, "%.1f s, %d turns of %d, its note %.1f to %.1f, peak %.2f" % (len(y) / RATE, len(y) // P, P, f.min(), f.max(), np.abs(y).max()))
    open(out + "/engine.txt", "w", newline="\n").write("\n".join(lines) + "\n")
if __name__ == "__main__":
    if len(sys.argv) != 3: raise SystemExit(__doc__)
    main(*sys.argv[1:])
