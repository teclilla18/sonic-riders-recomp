"""Psycho Smash's pictures, 128 x 128: ability-card.png for the gear card (66 across), hud.png beside the bar; name.png, its words (chaos_name.py's way):
    python psycho_icon.py <font.ttf> <folder>       (numpy, Pillow)       made of numbers only: a bubble of teal light that breaks open round a bright heart.
dash-card / dash-hud / dash-name.png, the Teleport Dash's: three arrow heads, each brighter than the one it left"""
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

def save(rgb, pre, card, words):
    rim = sm(.86, .90, R) * disc; rgb = rgb * (1 - rim[..., None]) + tint(rim, (.20, .92, .85)); im = Image.fromarray((np.dstack([np.clip(rgb, 0, 1), disc]) * 255).astype(np.uint8), "RGBA")
    im.resize((128, 128), Image.LANCZOS).save(f"{out}/{pre}hud.png", optimize=True); c = Image.new("RGBA", (128, 128), (255, 255, 255, 0)); c.paste(im.resize((CARD, CARD), Image.LANCZOS), ((128 - CARD) // 2, (128 - CARD) // 2 - 1)); c.save(f"{out}/{card}.png", optimize=True)
    Z = 4; H = 32; f = ImageFont.truetype(font, 27 * Z)
    try: f.set_variation_by_axes([700, 88])
    except Exception: pass
    t = Image.new("L", (256 * Z, H * Z)); d = ImageDraw.Draw(t); at = 6 * Z
    for ch in words: d.text((at, H * Z * .5), ch, font=f, fill=255, anchor="lm", stroke_width=1); at += d.textlength(ch, font=f) + 1.5 * Z
    t = t.transform(t.size, Image.AFFINE, (1, .22, -.11 * H * Z, 0, 1, 0), Image.BICUBIC).resize((256, H), Image.LANCZOS); n = Image.new("RGBA", t.size, (255, 255, 255, 0)); n.putalpha(t); n.save(f"{out}/{pre}name.png", optimize=True); print("width", at / Z)
save(rgb, "", "ability-card", "PSYCHO SMASH")
rgb = tint(disc, (.01, .10, .15)) + tint(np.exp(-((X - .25) ** 2 + Y ** 2) / .30) * .55 * disc, (.05, .75, .72))
for x0, k in ((-.42, .30), (-.04, .60), (.36, 1.)):
    im = Image.new("L", (N, N)); d = ImageDraw.Draw(im); p = lambda x, y: (N / 2 * (1 + x), N / 2 * (1 + y)); d.polygon([p(x0 - .20, -.46), p(x0 + .02, -.46), p(x0 + .34, 0), p(x0 + .02, .46), p(x0 - .20, .46), p(x0 + .10, 0)], fill=255)
    m = np.asarray(im, float) / 255 * k; rgb += tint(blur(m, 14) * .8 * disc, (.2, 1, .9)); rgb = rgb * (1 - m[..., None]) + tint(m, (.80, 1, .97))
for y0, l in ((-.62, .7), (.60, .85), (-.16, .45), (.20, .5)): rgb += tint(np.exp(-((Y - y0) / .022) ** 2) * sm(-.9, -.9 + l, X) * (1 - sm(-.9 + l, -.8 + l + .3, X)) * .8 * disc, (.3, 1, .92))
save(rgb, "dash-", "dash-card", "TELEPORT DASH")
if len(sys.argv) > 4:                    # python psycho_icon.py <font> <folder> <Blaze's folder> <picture>: her Axel Tornado, the maintainer's fire tornado in a ring
    out = sys.argv[3]; EDGE = (1, .58, .16); teal = (.20, .92, .85); keep = tint; tint = lambda m, c: keep(m, EDGE if tuple(c) == teal else c)
    rgb = tint(disc, (.10, .015, .05)) + tint(np.exp(-((X / .75) ** 2 + ((Y + .1) / .62) ** 2)) * .45 * disc, (.62, .07, .10))
    pic = Image.open(sys.argv[4]).convert("RGBA"); pic = pic.crop(pic.getchannel("A").point(lambda v: 255 * (v > 24)).getbbox()); h = int(N * .80); pic = pic.resize((pic.width * h // pic.height, h), Image.LANCZOS)
    full = Image.new("RGBA", (N, N)); full.paste(pic, ((N - pic.width) // 2, int(N * .105))); P = np.asarray(full, float) / 255; a = P[..., 3] * disc
    rgb += tint(blur(a, 16) * .55 * disc, (1, .36, .05)); lit = np.clip(P[..., :3] ** .80 * 1.18, 0, 1); rgb = rgb * (1 - a[..., None]) + lit * a[..., None]; save(rgb, "", "ability-card", "AXEL TORNADO")
