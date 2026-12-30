"""Psycho Smash's pictures, 128 x 128: ability-card.png for the gear card (66 across), hud.png beside the bar; name.png, its words (chaos_name.py's way):
    python psycho_icon.py <font.ttf> <folder>       (numpy, Pillow)       made of numbers only: a bubble of teal light that breaks open round a bright heart"""
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont
font, out = sys.argv[1:3]; N = 512; CARD = 66; yy, xx = np.mgrid[0:N, 0:N].astype(float); X, Y = (xx - N / 2) / (N / 2), (yy - N / 2) / (N / 2); R = np.hypot(X, Y); A = np.arctan2(Y, X)
sm = lambda a, b, x: np.clip((x - a) / (b - a), 0, 1) ** 2 * (3 - 2 * np.clip((x - a) / (b - a), 0, 1)); tint = lambda m, c: m[..., None] * np.array(c)
def blur(m, r): return np.asarray(Image.fromarray((np.clip(m, 0, 1) * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(r)), float) / 255
disc = 1 - sm(.93, .99, R); rgb = tint(disc, (.01, .10, .15)) + tint(np.exp(-(R / .60) ** 2) * .75, (.05, .75, .72))
for r0, w, k in ((.40, .035, .9), (.60, .045, 1.), (.79, .030, .6)): ring = np.exp(-((R - r0) / w) ** 2) * (.72 + .28 * np.sin(3 * A + 9 * r0)); rgb += tint((ring * k + blur(ring, 12) * .6) * disc, (.25, 1, .92))
rng = np.random.default_rng(3); im = Image.new("L", (N, N)); d = ImageDraw.Draw(im)
for i in range(16):
    a = 2 * np.pi * (i + rng.uniform(-.25, .25)) / 16; r0, r1 = rng.uniform(.24, .34), rng.uniform(.62, .88); p = lambda r, s: (N / 2 * (1 + r * np.cos(a) - s * np.sin(a)), N / 2 * (1 + r * np.sin(a) + s * np.cos(a))); w = rng.uniform(.018, .032); d.polygon([p(r0, 0), p(.5 * (r0 + r1), w), p(r1, 0), p(.5 * (r0 + r1), -w)], fill=255)
ray = np.asarray(im, float) / 255; rgb += tint(blur(ray, 10) * .7 * disc, (.2, 1, .9)); rgb = rgb * (1 - ray[..., None]) + tint(ray, (.90, 1, .99)); heart = np.exp(-(R / .19) ** 2) * 1.25; rgb += tint(heart, (.95, 1, 1))
rim = sm(.86, .90, R) * disc; rgb = rgb * (1 - rim[..., None]) + tint(rim, (.20, .92, .85)); im = Image.fromarray((np.dstack([np.clip(rgb, 0, 1), disc]) * 255).astype(np.uint8), "RGBA")
im.resize((128, 128), Image.LANCZOS).save(out + "/hud.png", optimize=True); c = Image.new("RGBA", (128, 128), (255, 255, 255, 0)); c.paste(im.resize((CARD, CARD), Image.LANCZOS), ((128 - CARD) // 2, (128 - CARD) // 2 - 1)); c.save(out + "/ability-card.png", optimize=True)
Z = 4; H = 32; f = ImageFont.truetype(font, 27 * Z)
try: f.set_variation_by_axes([700, 88])
except Exception: pass
t = Image.new("L", (256 * Z, H * Z)); d = ImageDraw.Draw(t); at = 6 * Z
for ch in "PSYCHO SMASH": d.text((at, H * Z * .5), ch, font=f, fill=255, anchor="lm", stroke_width=1); at += d.textlength(ch, font=f) + 1.5 * Z
t = t.transform(t.size, Image.AFFINE, (1, .22, -.11 * H * Z, 0, 1, 0), Image.BICUBIC).resize((256, H), Image.LANCZOS); n = Image.new("RGBA", t.size, (255, 255, 255, 0)); n.putalpha(t); n.save(out + "/name.png", optimize=True); print("width", at / Z)
