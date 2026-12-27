#!/usr/bin/env python3
"""Super Sonic's sounds and aura picture from Kewels' "Super/Hyper Sonic Ultimate DX" (Sonic Frontiers mod):
    python effects.py <folder with w<stream>.wav> <ef_a01_com_ss_undulation01.dds> <out folder>      (numpy, Pillow)
The WAVs are streams of open_super/raw/sound/sonic_sound/se_rangers_player_sonic.acb decoded with vgmstream (-i -s N)."""
import struct, sys, wave
import numpy as np
from PIL import Image
RATE = 32000
SOUNDS = {"gather": 21, "change": 233, "aura": 232, "boost-start": 245, "boost-boom": 256, "boost-loop": 239, "guard": 235}
src, sheet, out = sys.argv[1:]
for name, n in SOUNDS.items():
    w = wave.open(f"{src}/w{n}.wav"); r = w.getframerate()
    a = np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, w.getnchannels()).mean(1)
    f = np.fft.rfft(a); f[np.fft.rfftfreq(len(a), 1 / r) > RATE * 0.48] = 0; a = np.fft.irfft(f, len(a))   # nothing above the new rate's half
    b = np.interp(np.arange(int(len(a) * RATE / r)) * r / RATE, np.arange(len(a)), a).clip(-32768, 32767).astype("<i2")
    o = wave.open(f"{out}/{name}.wav", "wb"); o.setnchannels(1); o.setsampwidth(2); o.setframerate(RATE); o.writeframes(b.tobytes()); o.close()
    print(name, round(len(b) / RATE, 3))
im = np.asarray(Image.open(sheet).convert("RGBA").resize((1024, 1024), Image.BOX), float)
g = (im[..., :3].max(2) * im[..., 3] / 255 * 1.5).clip(0, 255).astype("u1")      # 8 x 8 pictures of golden wisps: brightness only
open(f"{out}/aura.rrsheet", "wb").write(b"RSH1" + struct.pack("<4I", 1024, 1024, 8, 8) + g.tobytes())
print("aura", g.mean(), g.max())
