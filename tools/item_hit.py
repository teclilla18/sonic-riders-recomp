"""python item_hit.py <Saira-Italic variable font .ttf> <items folder>: hit.png, "HIT!" in the game's manner (slanted, yellow to red, a white and a dark rim). Pillow, numpy."""
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter
W, H, K = 256, 128, 4
f = ImageFont.truetype(sys.argv[1], 100 * K); f.set_variation_by_axes([900, 125] if len(f.get_variation_axes()) > 1 else [900])
m = Image.new("L", (W * K, H * K)); d = ImageDraw.Draw(m); b = d.textbbox((0, 0), "HIT!", font=f)
d.text(((W * K - b[2] - b[0]) // 2, (H * K - b[3] - b[1]) // 2), "HIT!", font=f, fill=255)
b = m.getbbox(); s = min((W - 44) * K / (b[2] - b[0]), (H - 40) * K / (b[3] - b[1])); w, h = int((b[2] - b[0]) * s), int((b[3] - b[1]) * s)
c = m.crop(b).resize((w, h), Image.LANCZOS); m = Image.new("L", (W * K, H * K)); m.paste(c, ((W * K - w) // 2, (H * K - h) // 2)); m = m.point(lambda v: 255 * (v > 127))
grow = lambda n: np.asarray(m.filter(ImageFilter.GaussianBlur(n * K * .55)).point(lambda v: 255 if v > 12 else 0)).astype(float) / 255
y = (np.mgrid[0:H * K, 0:W * K][0] - (H * K - h) / 2) / h; y = np.clip(y, 0, 1)[..., None]
top, mid, low = (np.array(v) / 255. for v in ((255, 250, 150), (255, 186, 20), (235, 40, 10)))
face = np.where(y < .5, top + (mid - top) * y * 2, mid + (low - mid) * (y * 2 - 1)); shine = np.clip(1 - np.abs(y - .22) / .10, 0, 1) * .55; face = face + (1 - face) * shine
o = np.zeros((H * K, W * K, 4))
for a, rgb in ((np.roll(grow(9), (3 * K, 3 * K), (0, 1)), (.02, .03, .14)), (grow(9), (.04, .06, .26)), (grow(5), (1, 1, 1)), (grow(2), (.30, .03, .02)), (np.asarray(m) / 255., None)):
    a = a[..., None]; o[..., :3] = o[..., :3] * (1 - a) + (face if rgb is None else np.array(rgb)) * a; o[..., 3:] = np.maximum(o[..., 3:], a)
Image.fromarray((np.clip(o, 0, 1) * 255).astype("u1"), "RGBA").resize((W, H), Image.LANCZOS).save(sys.argv[2] + "/hit.png", optimize=True)
