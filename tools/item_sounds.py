"""The items' sounds (items/<name>.wav, 32 kHz mono), made of numbers only:   python item_sounds.py <items folder>"""
import sys, wave
import numpy as np
R = 32000; rng = np.random.default_rng(5); t = lambda s: np.arange(int(R * s)) / R
def out(name, x, peak=.7):
    x = x / np.abs(x).max() * peak; n = min(len(x), 200); x[-n:] *= np.linspace(1, 0, n); w = wave.open(f"{sys.argv[1]}/{name}.wav", "wb"); w.setparams((1, 2, R, 0, "NONE", "")); w.writeframes((x * 32767).astype("<i2").tobytes()); w.close()
def tone(f, s, k=8., h=(1, .4, .2)): u = t(s); p = 2 * np.pi * np.cumsum(np.broadcast_to(f, u.shape)) / R; return sum(a * np.sin(p * (i + 1)) for i, a in enumerate(h)) * np.exp(-k * u)
def lay(parts, s):
    o = np.zeros(int(R * s))
    for at, x in parts: i = int(at * R); x = x[:len(o) - i]; o[i:i + len(x)] += x
    return o
def hiss(s, lo, hi):  # noise whose middle goes from lo to hi Hz
    u = t(s); n = rng.standard_normal(len(u)); y = np.zeros(len(u)); a = b = 0.
    for i, f in enumerate(np.geomspace(lo, hi, len(u))): g = 2 * np.sin(np.pi * f / R); a += g * b; c = n[i] - a - .5 * b; b += g * c; y[i] = b
    return y
out("get", lay([(0, tone(880, .25)), (.07, tone(1175, .25)), (.14, tone(1760, .45, 6))], .6), .5)
u = t(.7); out("flame", hiss(.7, 300, 2600) * np.minimum(1, u / .08) * np.exp(-3.2 * u) + .5 * tone(np.geomspace(120, 320, len(u)), .7, 3))
u = t(.7); z = np.sign(np.sin(2 * np.pi * 95 * u + 4 * np.sin(2 * np.pi * 37 * u))) * (rng.random(len(u)) > .35); out("thunder", (z * .5 + .6 * hiss(.7, 3800, 1200)) * np.exp(-3.4 * u) * (.6 + .4 * np.sin(2 * np.pi * 21 * u)) + .6 * tone(np.geomspace(1500, 380, len(u)), .7, 6))
out("aqua", lay([(k * .085, tone(np.geomspace(f, f * 1.9, int(R * .16)), .16, 14, (1, .15))) for k, f in enumerate((420, 560, 480, 700, 620))], .7))
u = t(.55); out("block", lay([(0, tone(np.geomspace(1900, 1250, len(u)), .55, 7, (1, .7, .5, .3))), (0, hiss(.2, 5000, 900) * np.exp(-18 * t(.2)))], .55))
out("end", tone(np.geomspace(700, 260, int(R * .35)), .35, 7, (1, .3)), .45)
u = t(.6); out("sneakers", hiss(.6, 500, 5200) * np.minimum(1, u / .05) * np.exp(-3.5 * u) + .55 * tone(np.geomspace(300, 1300, len(u)), .6, 3, (1, .5, .25)))
# the stars' tune, a loop of our own: two bars of quick broken chords over a bass that walks, 160 beats a minute
Q = 60 / 160; hz = lambda n: 440 * 2 ** ((n - 69) / 12); song = []
for bar, (root, chord) in enumerate(((60, (0, 4, 7, 12)), (65, (0, 4, 7, 12)), (67, (0, 4, 7, 10)), (60, (0, 4, 7, 12)))):
    for k in range(16): n = root + 12 + chord[(k * 3 + k // 4) % 4] + (12 if k % 8 == 6 else 0); song.append((Q * (4 * bar + k / 4), .5 * tone(hz(n), Q * .5, 13, (1, .55, .35, .2))))
    for k in range(8): song.append((Q * (4 * bar + k / 2), .8 * tone(hz(root - 24 + (0, 0, 7, 0, 12, 7, 0, 7)[k]), Q * .45, 7, (1, .6, .3))))
    for k in range(8): song.append((Q * (4 * bar + k / 2 + .25), .10 * hiss(.05, 7000, 6000) * np.exp(-60 * t(.05))))
x = lay(song, Q * 16); x = x / np.abs(x).max() * .55; w = wave.open(f"{sys.argv[1]}/stars.wav", "wb"); w.setparams((1, 2, R, 0, "NONE", "")); w.writeframes((x * 32767).astype("<i2").tobytes()); w.close(); print("stars loop", len(x) / R)
