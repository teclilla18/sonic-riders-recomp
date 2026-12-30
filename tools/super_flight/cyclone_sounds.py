"""The Cyclone's sounds from the player's own Sonic Frontiers:   python cyclone_sounds.py <vgmstream-cli> <se_rangers_player_tails.acb> <work folder> <gear folder> <missiles folder>
32 kHz, one channel, 16 bits. Numbers = streams of the bank (vgmstream -m -s <n>)."""
import os, subprocess, sys, wave
import numpy as np
R = 32000
def main(vgm, acb, work, gear, shots):
    for d in (work, gear, shots): os.makedirs(d, exist_ok=True)
    def take(i):
        p = f"{work}/{i}.wav"; subprocess.run([vgm, "-i", "-s", str(i), "-o", p, acb], check=True, stdout=subprocess.DEVNULL); w = wave.open(p); r = w.getframerate()
        x = np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, w.getnchannels()).mean(1) / 32768; n = len(x); f = np.fft.rfft(x); f = f[:int(n * min(r, R) / 2 / r)]; m = int(n * R / r); o = np.zeros(m // 2 + 1, complex); o[:min(len(f), len(o))] = f[:len(o)]; return np.fft.irfft(o, m) * m / n
    def slow(x, k): return np.interp(np.arange(0, len(x) - 1, k), np.arange(len(x)), x)
    def out(d, n, x, peak=.8, fade=400):
        x = x / np.abs(x).max() * peak
        if fade: k = min(fade, len(x)); x[-k:] *= np.linspace(1, 0, k)
        w = wave.open(f"{d}/{n}.wav", "wb"); w.setparams((1, 2, R, 0, "NONE", "")); w.writeframes((x * 32767).astype("<i2").tobytes()); w.close(); print(n, round(len(x) / R, 2), "s")
    def loop(x, k=8000): x = x[2000:len(x) - 2000].copy(); u = np.linspace(0, np.pi / 2, k); x[:k] = x[:k] * np.sin(u) + x[-k:] * np.cos(u); return x[:-k]   # its end runs into its start
    def add(*p): o = np.zeros(max(len(x) for x, _ in p)); [o.__setitem__(slice(len(x)), o[:len(x)] + g * x / np.abs(x).max()) for x, g in p]; return o
    out(gear, "hum", loop(take(3)), .7, 0); out(gear, "start", take(7)); out(gear, "unfold", take(4)); out(gear, "land", slow(take(24), .8)[:int(.7 * R)], .8, 6000)
    u = np.arange(int(.22 * R)) / R; out(gear, "step", add((slow(take(136), .55)[:int(.3 * R)], 1.0), (np.sin(2 * np.pi * (95 * u - 120 * u * u)) * np.exp(-22 * u), .9)), .8, 1500)
    out(shots, "lock", take(18), .5); out(shots, "fire", add((take(17)[:int(1.1 * R)], .8), (take(11), 1.0)), .85, 9000); out(shots, "fly", loop(take(25)[:R * 4]), .6, 0); out(shots, "hit", add((take(10), 1.0), (slow(take(188), .85), .8)), .9)
if __name__ == "__main__":
    if len(sys.argv) != 6: raise SystemExit(__doc__)
    main(*sys.argv[1:])
