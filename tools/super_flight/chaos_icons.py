"""The pictures of Shadow's three Chaos abilities, 128 x 128: card-*.png for the gear card (66 across, more covers its words), hud-*.png beside the bar:
    python chaos_icons.py <chaos folder with blast.rrblast> <swirl.dds> <emerald.png>       (numpy, Pillow)
card-control.png  his green emerald in a ring of whirling light (swirl.dds: uiMILLER_ingame_18 of SONIC X SHADOW GENERATIONS, ui_gamemodestage.pac)
card-spear.png    the golden bolt with its lightning     card-blast.png  the red sphere that breaks, with the lightning of Shadow the Hedgehog (2005)"""
import struct, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter
out, swirl, gem = sys.argv[1:4]; N = 512; CARD = 66; rng = np.random.default_rng(5)
b = open(out + "/blast.rrblast", "rb").read(); PIC = [np.frombuffer(b, np.uint8, 16384, 8 + 16384 * i).reshape(64, 64, 4)[:, :, :3] / 255.0 for i in range(6)]
yy, xx = np.mgrid[0:N, 0:N].astype(float); X, Y = (xx - N / 2) / (N / 2), (yy - N / 2) / (N / 2); R = np.hypot(X, Y); A = np.arctan2(Y, X)
sm = lambda a, b, x: np.clip((x - a) / (b - a), 0, 1) ** 2 * (3 - 2 * np.clip((x - a) / (b - a), 0, 1))
def blur(m, r): return np.asarray(Image.fromarray((np.clip(m, 0, 1) * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(r)), float) / 255
def bolt(p, q, bend, parts, wide, seed):  # a jagged line, bright in the middle
    r = np.random.default_rng(seed); p, q = np.array(p, float), np.array(q, float); n = np.array([-(q - p)[1], (q - p)[0]]); t = np.linspace(0, 1, parts)
    pts = [tuple((p + (q - p) * k + n * (r.uniform(-bend, bend) if 0 < k < 1 else 0)) * N / 2 + N / 2) for k in t]
    im = Image.new("L", (N, N)); ImageDraw.Draw(im).line(pts, fill=255, width=wide, joint="curve"); return np.asarray(im, float) / 255
def tint(m, c): return m[..., None] * np.array(c)
def save(rgb, alpha, name):
    # light on a dark edge, so that it reads on the white card
    a = np.clip(alpha, 0, 1); im = Image.fromarray((np.dstack([np.clip(rgb, 0, 1), a]) * 255).astype(np.uint8), "RGBA"); im.resize((128, 128), Image.LANCZOS).save(f"{out}/{name.replace('card', 'hud')}.png", optimize=True)
    c = Image.new("RGBA", (128, 128), (255, 255, 255, 0)); c.paste(im.resize((CARD, CARD), Image.LANCZOS), ((128 - CARD) // 2, (128 - CARD) // 2 - 1)); c.save(f"{out}/{name}.png", optimize=True)

# Chaos Control
s = Image.open(swirl).convert("L"); w = s.width // 3; s = np.asarray(s.crop((0, 0, w, s.height // 2)).resize((N, N), Image.LANCZOS), float) / 255
s = np.clip((s - s.min()) / (np.percentile(s, 99.5) - s.min()), 0, 1); disc = 1 - sm(.93, .99, R); ring = np.clip(s, 0, 1) ** 1.5
rgb = tint(disc, (.02, .16, .10)) + tint(ring * disc, (.30, 1, .58)) + tint(blur(ring * disc, 14) * .5, (.05, .8, .4)) + tint(np.exp(-(R / .55) ** 2) * .7, (.3, 1, .6))
rim = sm(.86, .90, R) * disc; rgb = rgb * (1 - rim[..., None]) + tint(rim, (.30, .95, .55))
g = Image.open(gem).convert("RGBA").resize((int(N * .96),) * 2, Image.LANCZOS); G = Image.new("RGBA", (N, N)); G.paste(g, (int(N * .02), int(N * .02)), g); G = np.asarray(G, float) / 255
rgb = rgb * (1 - G[..., 3:]) + G[..., :3] * G[..., 3:]; save(rgb, np.maximum(disc, G[..., 3]), "card-control")

# Chaos Spear: from the lower left to the upper right
u, v = (X - Y) / np.sqrt(2), (X + Y) / np.sqrt(2)  # along, across
half = np.where(u > .30, .30 * np.clip((.98 - u) / .68, 0, 1), .30 * np.clip((u + .98) / 1.28, 0, 1) ** 1.5); core = (1 - sm(.62, 1.0, np.abs(v) / np.maximum(half, 1e-3))) * (half > .012); inner = 1 - sm(.10, .60, np.abs(v) / np.maximum(half, 1e-3))
zap = np.zeros((N, N))
for k in (-1, 1): zap = np.maximum(zap, bolt((-.55 + .16 * k, .55 + .16 * k), (.42 + .20 * k, -.42 + .20 * k), .10, 7, 11, 13 + k))
disc = 1 - sm(.93, .99, R); rgb = tint(disc, (.20, .13, .02)) + tint(np.exp(-(v / .42) ** 2) * disc * .75, (1, .62, .05)) + tint(blur(zap, 10) * .9, (1, .8, .1)) + tint(zap, (1, .97, .55))
rgb = rgb * (1 - core[..., None]) + tint(core, (1, .80, .10)); rgb = rgb * (1 - inner[..., None]) + tint(inner, (1, 1, .88))
rim = sm(.86, .90, R) * disc; rgb = rgb * (1 - (rim * (1 - core))[..., None]) + tint(rim * (1 - core), (1, .78, .12)); save(rgb, np.maximum(disc, core), "card-spear")

# Chaos Blast
def ball(pic, turns, shift):  # a picture laid round a sphere
    z = np.sqrt(np.clip(1 - (R / .62) ** 2, 0, 1)); la = np.arcsin(np.clip(Y / .62, -1, 1)); lo = np.arctan2(X / .62, z + 1e-6); a = ((lo / np.pi * turns) % 1 * 63).astype(int); c = ((la / np.pi + .5 + shift) % 1 * 63).astype(int); return pic[c, a] * (R < .62)[..., None], z
fire, z = ball(PIC[1], 1.5, 0); disc = 1 - sm(.93, .99, R); spikes = np.clip(1.25 - R / (.62 + .30 * np.abs(np.sin(A * 6.5)) ** 3), 0, 1)
rgb = tint(disc, (.20, .01, .02)) + tint(sm(0, .35, spikes) * disc, (1, .30, .04)) + tint(np.exp(-(R / .75) ** 2), (.9, .12, .02))
inside = 1 - sm(.59, .63, R); rgb = rgb * (1 - inside[..., None]) + (fire * .85 + tint((1 - z) * .55 + .1, (1, .05, .03)) + tint(np.exp(-(R / .27) ** 2) * 1.1, (1, .95, .75))) * inside[..., None]
zap = np.zeros((N, N))
for k in range(6):
    a = 2 * np.pi * k / 6 + .35; zap = np.maximum(zap, bolt((.40 * np.cos(a), .40 * np.sin(a)), (.90 * np.cos(a + .25), .90 * np.sin(a + .25)), .22, 6, 10, 40 + k))
rgb = rgb + tint(blur(zap, 9), (.45, .55, 1)); rgb = rgb * (1 - zap[..., None]) + tint(zap, (.93, .96, 1)); rim = sm(.86, .90, R) * disc; rgb = rgb * (1 - rim[..., None]) + tint(rim, (1, .22, .12)); save(rgb, disc, "card-blast")
