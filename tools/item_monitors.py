"""The item pictures from Xtuart's sheet of item monitors:   python item_monitors.py <sheet .bmp> <items folder>          (Pillow)
<name>.png: the whole monitor (what flies in); <name>-slot.png: its screen alone (the slot). What the sheet has no picture of is drawn below for its empty screen."""
import sys
from PIL import Image
sheet = Image.open(sys.argv[1]).convert("RGB"); PAPER = (0, 128, 128)
at = lambda col, row: (4 + 24 * col, row)
CELL = {"flame": at(2, 52), "thunder": at(3, 52), "aqua": at(4, 52), "spring": at(6, 166), "swap": at(2, 280), "lightning": at(13, 90), "eggman": at(0, 204), "rocket": at(2, 90), "ghost": at(16, 90), "bomb": at(15, 90)}
INK = {"k": (32, 32, 48), "w": (240, 240, 248), "g": (168, 168, 184), "d": (96, 96, 112), "r": (224, 24, 16), "R": (144, 8, 8), "y": (255, 216, 32), "o": (255, 128, 0), "b": (32, 64, 224), "B": (24, 32, 136)}
SPIKES = """
...w.....w.....w..
...w.....w.....w..
..wgd...wgd...wgd.
..wgd...wgd...wgd.
..wgd...wgd...wgd.
.wwgd..wwgd..wwgd.
.wggdd.wggdd.wggdd
.wggdd.wggdd.wggdd
wwggddwwggddwwggdd
wgggddwgggddwgggdd
RrrrrrrrrrrrrrrrrR
RRRRRRRRRRRRRRRRRR"""
MISSILE = """
...........rrrr
.........rrrrrr
........wwrrrrr
.......wwwwrrrR
...bb.wwwwwwrRR
..bbbwwwwwwgRR.
.bbbwwwwwwggR..
.bbwwwwwwggd...
.Bwyywwwggd....
...yyywggdb....
.ooryygggdbb...
.yyorygdd.bbb..
oyyyor.BB.bbb..
yyyyo...Bbbb...
oyyo.....BB....
.oo............"""
HOMING = [(x, y) for x, y in [(1, 0), (2, 0), (3, 0), (0, 1), (0, 2), (0, 3)]]
def screen(name):
    x, y = CELL.get(name) or at(0, 280); p = sheet.crop((x, y, x + 22, y + 22))
    art = {"spikes": SPIKES, "missile": MISSILE, "homing": MISSILE}.get(name)
    if art:
        rows = art.split(); x0, y0 = (22 - len(rows[0])) // 2, (22 - len(rows)) // 2
        if name == "homing":                      # the sight: four corners round it
            for i, j in HOMING:
                for q in ((3 + i, 3 + j), (18 - i, 3 + j), (3 + i, 18 - j), (18 - i, 18 - j)): p.putpixel(q, INK["r"])
        for j, r in enumerate(rows):
            for i, c in enumerate(r):
                if c != ".": p.putpixel((x0 + i, y0 + j), INK[c])
    return p
def save(p, k, name):
    p = p.convert("RGBA"); p.putdata([(*c[:3], 0) if c[:3] == PAPER else c for c in p.getdata()])
    p = p.resize((p.width * k, p.height * k), Image.NEAREST); c = Image.new("RGBA", (256, 256)); c.paste(p, ((256 - p.width) // 2, (256 - p.height) // 2)); c.save(f"{sys.argv[2]}/{name}.png", optimize=True)
for name in ("flame", "thunder", "aqua", "spikes", "spring", "missile", "homing", "swap", "lightning", "eggman", "rocket", "ghost", "bomb"):
    s = screen(name); m = sheet.crop((33, 4, 61, 36)); m.paste(s.crop((2, 2, 20, 20)), (5, 5)); save(m, 8, name); save(s, 11, name + "-slot")
