#!/usr/bin/env python3
"""Make the boost sound file the game plays (boost-sound.rrsnd) from a WAV whose pitch rises all the way through.

Default (--mode hold, described below): the rise plays once and its top pitch is held by a steady loop. In the
game this is what the user chose (2026-12-10). --mode overlap leaves the source unaltered and starts it again every
P seconds under its own fading top; in the game that was heard as the sound restarting during a held boost.

The source rises in pitch from start to end, so no part of it can be repeated as it is: the jump back in pitch would be
heard on every repeat. The rise is a change of playback speed, so it can be undone: the stretch after the rise-in is
read back at a counter speed that holds the pitch it has at --hold seconds. That gives a steady texture, which loops
with an equal-power cross-fade. The file is: the rise as authored up to --hold, cross-faded into the steady texture,
then the loop. The game plays it straight through and jumps from loop end to loop start.

File (little endian): "RSND", version 1, rate, frames, loop_start, loop_end, then mono PCM16.
Needs numpy. The sound file is the player's / maintainer's own; it is never committed.

  python tools/make_boost_sound.py source.wav boost-sound.rrsnd
"""
import argparse, struct, sys, wave
import numpy as np

def pitch_track(m, sr):
    """the strongest tone between 1.5 and 7 kHz per 100 ms, as a smooth curve (quadratic fit)"""
    ts, fs = [], []
    step = int(sr * 0.1)
    for i in range(0, len(m) - step, step // 2):
        s = m[i:i + step] * np.hanning(step)
        f = np.abs(np.fft.rfft(s, 8 * step))
        lo, hi = int(1500 * 8 * step / sr), int(7000 * 8 * step / sr)
        ts.append((i + step / 2) / sr); fs.append((lo + np.argmax(f[lo:hi])) * sr / (8 * step))
    ts, fs = np.array(ts), np.array(fs)
    c = np.polyfit(ts, fs, 2)
    for _ in range(3):  # drop outliers (noise peaks), fit again
        keep = np.abs(fs - np.polyval(c, ts)) < 250
        c = np.polyfit(ts[keep], fs[keep], 2)
    return c

def resample(x, sr, to):
    n = int(round(len(x) * to / sr))
    X = np.fft.rfft(x)
    Y = np.zeros(n // 2 + 1, dtype=complex)
    k = min(len(X), len(Y))
    Y[:k] = X[:k]
    return np.fft.irfft(Y, n) * (n / len(x))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("source"); ap.add_argument("out")
    ap.add_argument("--hold", type=float, default=5.1,
                    help="seconds: the rise plays to here unchanged, then its pitch holds (the source's top pitch at full "
                         "loudness; after it the source fades out)")
    ap.add_argument("--steady", type=float, nargs=2, default=[2.2, 5.1], help="seconds: the stretch of even loudness")
    ap.add_argument("--fade", type=float, default=0.35, help="seconds: loop cross-fade")
    ap.add_argument("--join", type=float, default=0.25, help="seconds: cross-fade from the rise into the texture")
    ap.add_argument("--rate", type=int, default=32000)
    ap.add_argument("--mode", choices=["overlap", "hold"], default="hold",
                    help="overlap: the whole source plays; while its top pitch fades away, the source starts "
                         "again from the beginning underneath, and so on (the source is not altered at all). "
                         "hold: the pitch reached at --hold is held by a steady loop.")
    ap.add_argument("--period", type=float, default=0.0,
                    help="overlap: seconds between starts (0 = the value with the most even loudness)")
    ap.add_argument("--preview", default="", help="also write a WAV: the rise and three turns of the loop")
    a = ap.parse_args()
    w = wave.open(a.source)
    sr = w.getframerate()
    d = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").reshape(-1, w.getnchannels()).astype(float).mean(axis=1)
    if a.mode == "overlap":
        # y(t) = the sum of the source started every P seconds. The source swells in over its first seconds and fades
        # over its last ones, so with the right P the fading top and the new start add up to an even loudness.
        x = resample(d, sr, a.rate)
        def body(P):
            n = int(P * a.rate)
            b = x[:n].copy()
            tail = x[n:2 * n]
            b[: len(tail)] += tail
            return b
        def spread(P):
            b = body(P)
            k = a.rate // 10
            r = np.array([np.sqrt((b[i:i + k] ** 2).mean()) for i in range(0, len(b) - k, k // 2)])
            return 20 * np.log10(r.max() / r.min())
        if a.period > 0: P = a.period
        else:
            lo = max(len(x) / a.rate / 2 + 0.05, 3.0)
            P = min(np.arange(lo, len(x) / a.rate - 1.0, 0.02), key=spread)
        n = int(P * a.rate)
        pcm = np.concatenate([x[:n], body(P)])
        loop_start, loop_end = n, 2 * n
        pcm = np.clip(pcm * (30000.0 / np.abs(pcm).max()), -32767, 32767)
        for i in range(min(64, len(pcm))): pcm[i] *= i / 64.0
        data = pcm.astype("<i2")
        with open(a.out, "wb") as o:
            o.write(struct.pack("<4s5I", b"RSND", 1, a.rate, len(data), loop_start, loop_end))
            o.write(data.tobytes())
        print(f"{a.out}: starts every {P:.2f} s, loudness of a turn within {spread(P):.1f} dB; "
              f"{len(data) / a.rate:.2f} s, loop {loop_start / a.rate:.2f}..{loop_end / a.rate:.2f} s")
        if a.preview:
            turn = data[loop_start:loop_end]
            end = turn[: a.rate // 5].astype(float) * np.linspace(1, 0, a.rate // 5)
            p = wave.open(a.preview, "wb"); p.setnchannels(1); p.setsampwidth(2); p.setframerate(a.rate)
            p.writeframes(np.concatenate([data, turn, turn, end.astype("<i2")]).tobytes()); p.close()
        return
    c = pitch_track(d, sr)
    f = lambda t: np.polyval(c, t)
    print(f"pitch: {f(0):.0f} Hz at 0 s, {f(a.hold):.0f} Hz at {a.hold} s, {f(a.steady[1]):.0f} Hz at {a.steady[1]} s")
    # steady texture: read the stretch at speed f(hold) / f(t), so every part sounds at the pitch of --hold
    t0, t1 = a.steady
    pos, out = t0 * sr, []
    xs = np.arange(len(d))
    while pos < t1 * sr - 2:
        out.append(pos)
        pos += f(a.hold) / f(pos / sr)
    tex = np.interp(np.array(out), xs, d)
    # even loudness over the texture (the source swells a little): 50 ms RMS, smoothed, to the mean
    win = int(sr * 0.2)
    rms = np.sqrt(np.convolve(tex ** 2, np.ones(win) / win, mode="same"))
    tex *= rms[win:-win].mean() / np.maximum(rms, rms.mean() * 0.5)
    rise = d[: int(a.hold * sr)].copy()
    # the texture as loud as the rise is where they meet
    tail = rise[-int(sr * 0.3):]
    tex *= np.sqrt((tail ** 2).mean()) / np.sqrt((tex ** 2).mean())
    rise, tex = resample(rise, sr, a.rate), resample(tex, sr, a.rate)
    X, J = int(a.fade * a.rate), int(a.join * a.rate)
    N = len(tex) - J - X          # P = tex[:J], S = tex[J:], loop turn = N samples
    if N < 4 * X: sys.exit("the steady stretch is too short for this fade")
    P, S = tex[:J], tex[J:]
    up, down = np.sin(np.linspace(0, np.pi / 2, X)), np.cos(np.linspace(0, np.pi / 2, X))
    ju, jd = np.sin(np.linspace(0, np.pi / 2, J)), np.cos(np.linspace(0, np.pi / 2, J))
    head = rise.copy()
    head[-J:] = head[-J:] * jd + P * ju
    body = np.concatenate([S[X:N], S[N:N + X] * down + S[:X] * up])
    pcm = np.concatenate([head, S[:X], body])
    loop_start, loop_end = len(head) + X, len(pcm)
    peak = np.abs(pcm).max()
    pcm = np.clip(pcm * (30000.0 / peak), -32767, 32767)
    for i in range(min(64, len(pcm))): pcm[i] *= i / 64.0   # no click at the very start
    data = pcm.astype("<i2")
    with open(a.out, "wb") as o:
        o.write(struct.pack("<4s5I", b"RSND", 1, a.rate, len(data), loop_start, loop_end))
        o.write(data.tobytes())
    print(f"{a.out}: {len(data) / a.rate:.2f} s at {a.rate} Hz, loop {loop_start / a.rate:.2f}..{loop_end / a.rate:.2f} s")
    if a.preview:
        turn = data[loop_start:loop_end]
        end = turn[: a.rate // 5].astype(float) * np.linspace(1, 0, a.rate // 5)
        p = wave.open(a.preview, "wb"); p.setnchannels(1); p.setsampwidth(2); p.setframerate(a.rate)
        p.writeframes(np.concatenate([data, turn, turn, end.astype("<i2")]).tobytes()); p.close()

if __name__ == "__main__":
    main()
