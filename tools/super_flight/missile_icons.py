"""python missile_icons.py items <a monitor picture of tools/item_icons.py, items/aqua.png> <items folder>: missile.png, homing.png and their -slot.png
Homing Missiles' pictures, drawn here: ability-card.png, hud.png (128 x 128), name.png (256 x 32):   python missile_icons.py <Saira variable font .ttf> <folder>          (numpy, Pillow)"""
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont
font, out = sys.argv[1:3]; ITEMS = font == "items"; out = sys.argv[3] if ITEMS else out; S = 768; Y, X = np.mgrid[0:S, 0:S].astype(float); L = np.array([-.45, .65, .61]); rng = np.random.default_rng(4)
def missile(img, cx, cy, ang, k):
    """img float RGBA; the nose along ang (degrees, up = 90); k: pixels a unit (the missile is 1.04 long)"""
    a = np.radians(ang); u = ((X - cx) * np.cos(a) - (Y - cy) * np.sin(a)) / k; v = ((X - cx) * np.sin(a) + (Y - cy) * np.cos(a)) / k
    tail = np.zeros((S, S, 4)); t = np.clip((-0.45 - u) / 1.25, 0, 1)                        # fire, then smoke
    for i in range(46):
        q = i / 45; r = .10 + .20 * q; p = -0.5 - 1.25 * q; o = .13 * q * rng.standard_normal(); w = np.clip(1 - np.hypot(u - p, v - o) / r, 0, 1) ** 1.2 * (1 - q) ** .7
        c = np.array([1, .97, .8]) if q < .12 else np.array([1, .75, .2]) if q < .4 else np.array([1, .36, .06]) if q < .72 else np.array([.5, .12, .06])
        w = w[..., None]; tail[..., :3] = tail[..., :3] * (1 - w) + c * w; tail[..., 3:] = 1 - (1 - tail[..., 3:]) * (1 - w)
    w = tail[..., 3:]; img[..., :3] = img[..., :3] * (1 - w) + tail[..., :3] * w; img[..., 3:] = 1 - (1 - img[..., 3:]) * (1 - w)
    fin = (np.abs(v) < np.clip(.11 + (-0.18 - u) * 1.05, 0, .33)) & (u > -.54 + .25 * np.clip(np.abs(v) - .1, 0, 1)) & (u < -.18); R = np.where(u < .2, np.where(u < -.38, .105 + (u + .5) * .2, .135), .135 * np.sqrt(np.clip(1 - ((u - .2) / .36) ** 2, 0, 1)))
    body = (np.abs(v) < R) & (u > -.5) & (u < .56); edge = ((np.abs(v) < R + .03) & (u > -.53) & (u < .60)) | (fin | np.roll(fin, 14, 0) | np.roll(fin, -14, 0) | np.roll(fin, 14, 1) | np.roll(fin, -14, 1))
    img[edge] = [.05, .06, .16, 1]; img[fin] = [.13, .32, .93, 1]; h = np.where(body, v / np.maximum(R, 1e-3), 0); n = np.stack([h * np.sin(a), -h * np.cos(a), np.sqrt(np.clip(1 - h * h, 0, 1))], -1); n[..., 1] *= -1
    d = .42 + .72 * np.clip(n @ (L * [1, -1, 1]), 0, 1); c = np.where((u > .2)[..., None], [.95, .10, .07], np.where(((u > .04) & (u < .14))[..., None], [1, .78, .08], [.95, .95, 1.0])); g = np.clip(n @ (L * [1, -1, 1]), 0, 1)[..., None] ** 24 * .5
    img[body] = np.concatenate([np.clip(c * d[..., None] + g, 0, 1), np.ones((S, S, 1))], -1)[body]
def save(img, name): Image.fromarray((np.clip(img, 0, 1) * 255).astype("u1"), "RGBA").resize((128, 128), Image.LANCZOS).save(f"{out}/{name}.png", optimize=True)
if ITEMS:                                    # as the monitors: pixels, two of the picture's to one
    mon = Image.open(sys.argv[2]).convert("RGBA"); a = np.asarray(mon).astype(float)
    x0, y0, x1, y1 = 57, 26, 198, 151; b = 15                                              # its screen, and the golden frame's width
    for name in ("missile", "homing"):
        i = np.zeros((S, S, 4)); i[..., :3] = [.05, .05, .07]; missile(i, 430, 350, 45, 400); i[..., :3] = i[..., :3] * i[..., 3:] + (1 - i[..., 3:]) * np.array([.06, .06, .08])
        if name == "homing":
            r = np.hypot(X - 384, Y - 384); t = np.degrees(np.arctan2(Y - 384, X - 384)) % 90
            ring = ((np.abs(r - 300) < 26) & (t > 14) & (t < 76)) | ((r > 225) & (r < 350) & ((t < 5) | (t > 85))); i[ring, :3] = [1, .12, .08]
        p = Image.fromarray((np.clip(i[..., :3], 0, 1) * 255).astype("u1")).resize(((x1 - x0 - 2 * b) // 3, (y1 - y0 - 2 * b) // 3), Image.LANCZOS).resize((x1 - x0 - 2 * b, y1 - y0 - 2 * b), Image.NEAREST)
        m = mon.copy(); m.paste(p, (x0 + b, y0 + b)); m.save(f"{out}/{name}.png", optimize=True)
        s = m.crop((x0, y0, x1, y1)); k = 250 / max(s.size); s = s.resize((round(s.width * k), round(s.height * k)), Image.NEAREST); c = Image.new("RGBA", (256, 256), (0, 0, 0, 0)); c.paste(s, ((256 - s.width) // 2, (256 - s.height) // 2)); c.save(f"{out}/{name}-slot.png", optimize=True)
    raise SystemExit
c = np.zeros((S, S, 4)); c[..., :3] = [1, .5, .1]; missile(c, 330, 300, 52, 330); missile(c, 520, 450, 52, 330); save(c, "ability-card")
h = np.zeros((S, S, 4)); r = np.hypot(X - S / 2, Y - S / 2) / (S / 2); m = r < .97; h[m] = np.stack([.05 + .10 * (1 - r), .10 + .16 * (1 - r), .30 + .35 * (1 - r), np.ones_like(r)], -1)[m]
missile(h, 365, 300, 52, 270); missile(h, 500, 440, 52, 270); h[r > .86] = [1, .80, .10, 1]; h[r > .98] = 0; h[(r > .955) & (r <= .98)] = [.05, .06, .16, 1]; save(h, "hud")
Z = 4; f = ImageFont.truetype(font, 27 * Z)
try: f.set_variation_by_axes([700, 88])
except Exception: pass
im = Image.new("L", (400 * Z, 32 * Z)); d = ImageDraw.Draw(im); at = 6 * Z
for ch in "HOMING MISSILES": d.text((at, 16 * Z), ch, font=f, fill=255, anchor="lm", stroke_width=1); at += d.textlength(ch, font=f) + 1.0 * Z
w = max(at / Z + 6, 256); im = im.transform(im.size, Image.AFFINE, (1, .22, -.11 * 32 * Z, 0, 1, 0), Image.BICUBIC).crop((0, 0, int(w * Z), 32 * Z)).resize((256, 32), Image.LANCZOS)
n = Image.new("RGBA", im.size, (255, 255, 255, 0)); n.putalpha(im); n.save(out + "/name.png", optimize=True); print("name", at / Z)
