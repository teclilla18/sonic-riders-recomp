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
u = t(.18); out("drop", tone(np.geomspace(420, 150, len(u)), .18, 16, (1, .5, .3)) + .35 * hiss(.18, 2600, 700) * np.exp(-26 * u), .6)
u = t(.5); out("spikes", lay([(0, .8 * hiss(.5, 7000, 1500) * np.exp(-14 * u)), (0, tone(2350, .5, 9, (1, .6, 0, .5))), (.02, .7 * tone(3130, .45, 11, (1, .4))), (0, 1.2 * tone(np.geomspace(260, 90, len(u)), .5, 14, (1, .4)))], .55))
u = t(.75); wob = 1 + .16 * np.sin(2 * np.pi * (17 * u - 7 * u * u)) * np.exp(-2.5 * u); out("spring", tone(np.geomspace(230, 760, len(u)) * wob, .75, 4.2, (1, .55, .35, .18)) * np.minimum(1, u / .004))
# plain stand-ins; a player's folder may hold other recordings under the same names
u = t(1.6); out("lightning", (hiss(1.6, 6000, 300) * np.exp(-2.6 * u) + 1.4 * tone(np.geomspace(90, 40, len(u)), 1.6, 2.2, (1, .6, .3))) * np.minimum(1, u / .003))
u = t(4.2); out("rocket", hiss(4.2, 500, 3200) * np.minimum(1, u / .25) * (.8 + .2 * np.sin(2 * np.pi * 31 * u)) + .5 * tone(np.geomspace(70, 210, len(u)), 4.2, .2, (1, .5, .3)))
u = t(1.5); out("boom", hiss(1.5, 2500, 120) * np.exp(-3.2 * u) + 1.5 * tone(np.geomspace(110, 35, len(u)), 1.5, 3.2, (1, .5)))
u = t(1.4); out("ghost", tone(np.geomspace(300, 900, len(u)) * (1 + .03 * np.sin(2 * np.pi * 6 * u)), 1.4, 1.6, (1, .2, .35)) * np.minimum(1, u / .2), .45)
out("wisp", lay([(0, tone(np.geomspace(900, 1500, int(R * .12)), .12, 10, (1, .3))), (.11, tone(np.geomspace(1300, 1900, int(R * .2)), .2, 9, (1, .3)))], .4), .4)
out("roll", lay([(k * .052, tone(1050 + 90 * (k % 4), .05, 40, (1, .3))) for k in range(13)], .7), .35)  # the slot spins: 40 steps
