# usage: sheet.py <run dir> <point> <out.jpg> <full|x0,y0,x1,y1> <cols> <tile width> name...
import sys
from PIL import Image, ImageDraw
run, pt, out, box, cols, tw = sys.argv[1:7]; names = sys.argv[7:]; cols = int(cols); tw = int(tw)
tiles = []
for n in names:
    im = Image.open(f'{run}/build/audit/{pt}_{n}.png').convert('RGB')
    if box != 'full': im = im.crop(tuple(int(v) for v in box.split(',')))
    im = im.resize((tw, round(tw * im.height / im.width)), Image.LANCZOS)
    d = ImageDraw.Draw(im); d.rectangle((0, 0, 9 * len(n) + 8, 16), fill=(0, 0, 0)); d.text((4, 2), n, fill=(255, 255, 0))
    tiles.append(im)
rows = (len(tiles) + cols - 1) // cols; th = tiles[0].height
sheet = Image.new('RGB', (cols * tw, rows * th))
for i, t in enumerate(tiles): sheet.paste(t, ((i % cols) * tw, (i // cols) * th))
sheet.save(out, quality=85)
