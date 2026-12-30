"""The item pictures cut from the maintainer's sheets of item monitors:   python item_icons.py <sheet> <items folder>          (numpy, Pillow)
<name>.png: the whole thing, 256 x 256, the sheet's own colour behind it made see-through (what flies in); <name>-slot.png: the monitor's screen alone (the slot)."""
import sys
import numpy as np
from PIL import Image
A = np.asarray(Image.open(sys.argv[1]).convert("RGB")).astype(int)
MONITOR = {"ring": (320, 0), "sneakers": (564, 0), "aqua": (808, 0), "flame": (320, 244), "thunder": (564, 244), "stars": (808, 244)}
CUT = {**{n: (x, y, x + 213, y + 243) for n, (x, y) in MONITOR.items()}, "spikes": (1036, 0, 1273, 244), "spring": (1036, 244, 1279, 364)}
def paper(p):                                # what reaches the edge in the sheet's own colour (or the black line between two pictures) is not the thing
    back = np.abs(p - np.array([16, 112, 130])).sum(2) < 60; seen = np.zeros(back.shape, bool); h, w = back.shape; todo = [(j, i) for j in range(h) for i in (0, w - 1)] + [(j, i) for j in (0, h - 1) for i in range(w)]
    while todo:
        j, i = todo.pop()
        if 0 <= j < h and 0 <= i < w and back[j, i] and not seen[j, i]: seen[j, i] = True; todo += [(j + 1, i), (j - 1, i), (j, i + 1), (j, i - 1)]
    return seen
def save(p, gone, name):
    im = Image.fromarray(np.dstack([p, np.where(gone, 0, 255)]).astype(np.uint8), "RGBA"); k = 250 / max(im.size); im = im.resize((round(im.width * k), round(im.height * k)), Image.NEAREST if k > 1 else Image.LANCZOS)
    c = Image.new("RGBA", (256, 256), (0, 0, 0, 0)); c.paste(im, ((256 - im.width) // 2, (256 - im.height) // 2)); c.save(f"{sys.argv[2]}/{name}.png", optimize=True)
for n, (x0, y0, x1, y1) in CUT.items():
    p = A[y0:y1, x0:x1]; save(p, paper(p), n)
    if n in MONITOR: s = p[22:144, 38:175]; save(s, np.zeros(s.shape[:2], bool), n + "-slot")
    else: save(p, paper(p), n + "-slot")
    print(n)
