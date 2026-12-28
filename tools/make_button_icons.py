#!/usr/bin/env python3
"""The game's added button pictures (GameCube buttons beside the race display and in the added menus) from Zacksly's "GameCube Button
Icons and Controls" (https://zacksly.itch.io/gamecube-button-icons-and-controls, CC BY 3.0, runtime/src/third_party/LICENSE-zacksly-button-icons.txt):
    python tools/make_button_icons.py <unpacked pack folder>        (Pillow)
Taken: Buttons Colored / Soft Edge / 256w (no black outlines: user, 2026-12-28). Changed: the empty border cut off, scaled down, the small B's letter white. One style for all of them (user, 2026-12-28)."""
import os, sys
from PIL import Image
src = os.path.join(sys.argv[1], "Buttons Colored", "Soft Edge", "256w"); out = os.path.join(os.path.dirname(__file__), "..", "runtime", "src")
NOTE = """/* %s: RGBA, rows top to bottom. Made by tools/make_button_icons.py.
 * Based on "GameCube Button Icons and Controls" by Zacksly (Licensed under CC BY 3.0 - https://zacksly.itch.io).
 * Modified: the empty border cut off, scaled down%s. Not from the game's files. */
"""
def white_letter(m):
    """the letter of a round button: what is darker than its disc, inside the rim"""
    w, h = m.size; px = m.load(); disc = max(px[x, h // 2][0] for x in range(w // 6, w - w // 6))
    for y in range(h):
        for x in range(w):
            if ((x + .5) / w - .5) ** 2 + ((y + .5) / h - .5) ** 2 > .33 ** 2: continue
            r, g, b, a = px[x, y]; k = min(1, max(0, (disc * .92 - r) / (disc * .22)))
            px[x, y] = tuple(round(v + (255 - v) * k) for v in (r, g, b)) + (a,)
    return m
def picture(name, height, square=False, white=False):
    m = Image.open(os.path.join(src, name + ".png")).convert("RGBA"); m = m.crop(m.getchannel("A").getbbox())
    if white: m = white_letter(m)
    if square:
        s = max(m.size); q = Image.new("RGBA", (s, s)); q.paste(m, ((s - m.width) // 2, (s - m.height) // 2)); m = q
    p = m.convert("RGBa").resize((round(m.width * height / m.height), height), Image.LANCZOS).convert("RGBA")   # edges without a dark or light seam
    return p.width, p.height, p.tobytes()
def write(file, about, pics):
    path = os.path.join(out, file); t = NOTE % (about, ", the letter white" if any(len(p) > 5 for p in pics) else "")
    for macro, array, name, height, square, *white in pics:
        w, h, b = picture(name, height, square, bool(white))
        t += f"#define {macro}_W {w}\n#define {macro}_H {h}\nstatic const unsigned char {array}[{macro}_W * {macro}_H * 4] = {{\n"
        t += "".join(",".join(map(str, b[i:i + 32])) + ",\n" for i in range(0, len(b), 32)) + "};\n"
        print(file, macro, w, h)
    old = open(path, "rb").read() if os.path.exists(path) else b""
    open(path, "wb").write(t.replace("\n", "\r\n" if b"\r\n" in old else "\n").encode())
write("boost_b_icon.h", "The B button of the Running Gear boost bar (gx_boost_gauge.h)", [("BOOST_B", "k_boost_b_rgba", "B", 120, True, "white")])
write("turb_y_icon.h", 'The Y button of "Turbulence with Y" (gx_turb_prompt.h)', [("TURB_Y", "k_turb_y_rgba", "Y", 81, False)])
write("emerald_z_icon.h", "The Z button of the Running Gear abilities (gx_turb_prompt.h)", [("EMERALD_Z", "k_emerald_z_rgba", "Right Bumper", 72, False)])
write("dpad_icon.h", "The D-pad beside the Chaos bar (gx_chaos_bar.h)", [("DPAD_LR", "k_dpad_lr_rgba", "D-Pad Left-Right", 64, True)])
if os.path.exists(os.path.join(out, "zg_menu.c")):
    write("gc_menu_icons.h", "The buttons of the Course Select screen (zg_menu.c)", [("GC_A", "k_gc_a_rgba", "A", 64, True), ("GC_B", "k_gc_b_rgba", "B", 64, True), ("GC_R", "k_gc_r_rgba", "R Analog", 64, False)])
