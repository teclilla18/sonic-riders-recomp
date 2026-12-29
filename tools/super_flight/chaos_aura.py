#!/usr/bin/env python3
"""The pictures of Shadow's thin aura (runtime/src/gx_chaos_aura.h), from the user's own SONIC X SHADOW GENERATIONS:
    python chaos_aura.py <EffectCommon.pac> <chaos folder>       (lz4, numpy, Pillow)
aura.rraura: "RRA1", then two pictures (width, height, RGBA): the smoke of his Doom power aura (ec_sd_dpower_aura_body01_smoke01:
the four swirls of ef_n01_com_fire01 with ef_n01_com_aura06 in them) and that aura's sparks (ef_i01_com_lightning02_anim, 4 x 4)."""
import io, struct, sys
import numpy as np
from PIL import Image
from pac import load
A = load(sys.argv[1])
pic = lambda n, s: np.asarray(Image.open(io.BytesIO(A[(n, "dds")])).convert("RGB").resize((s, s), Image.LANCZOS), float) / 255
swirl, veil, spark = pic("ef_n01_com_fire01", 256)[..., 1], pic("ef_n01_com_aura06", 256)[..., 1], pic("ef_i01_com_lightning02_anim", 512)[..., 1]
out = b"RRA1"
for a in (swirl * (0.45 + 0.9 * veil), spark * 1.3):
    p = np.full(a.shape + (4,), 255, np.uint8); p[..., 3] = np.clip(a * 255, 0, 255)
    out += struct.pack("<2I", a.shape[1], a.shape[0]) + p.tobytes()
open(sys.argv[2] + "/aura.rraura", "wb").write(out)
