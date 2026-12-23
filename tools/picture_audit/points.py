# usage: points.py <run dir> <out.jpg> [name]   one tile per audit point
import glob, os, sys
from PIL import Image, ImageDraw
n = sys.argv[3] if len(sys.argv) > 3 else 'base'
fs = sorted(glob.glob(f'{sys.argv[1]}/build/audit/*_{n}.png'), key=lambda f: int(os.path.basename(f).split('_')[0]))
tw, th, cols = 384, 216, 5
sh = Image.new('RGB', (cols * tw, ((len(fs) + cols - 1) // cols) * th))
for i, f in enumerate(fs):
    im = Image.open(f).convert('RGB').resize((tw, th)); d = ImageDraw.Draw(im)
    d.rectangle((0, 0, 60, 14), fill=(0, 0, 0)); d.text((3, 1), os.path.basename(f).split('_')[0], fill=(255, 255, 0))
    sh.paste(im, ((i % cols) * tw, (i // cols) * th))
sh.save(sys.argv[2], quality=85)
