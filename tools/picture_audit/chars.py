# usage: chars.py <run dir>   brightness and colour strength ON THE RACERS (mask picture) against "base", per frozen frame
import sys, glob, os
import numpy as np
from PIL import Image
d = sys.argv[1] + '/build/audit'
pts = sorted({os.path.basename(f).split('_')[0] for f in glob.glob(d + '/*_mask.png')}, key=int)
names = [os.path.basename(f)[len(pts[0]) + 1:-4] for f in sorted(glob.glob(f'{d}/{pts[0]}_*.png'), key=os.path.getmtime)]
w = np.array([0.299, 0.587, 0.114])
def stats(im, m):
    px = im[m]; l = px @ w
    return l.mean(), (px.max(axis=1) - px.min(axis=1)).mean()
print('racers: brightness % of base / colour strength % of base'); print('config'.ljust(15) + ''.join(p.rjust(14) for p in pts))
for n in names:
    if n == 'mask': continue
    s = n.ljust(15)
    for p in pts:
        bi = np.asarray(Image.open(f'{d}/{p}_base.png').convert('RGB')).astype(float)
        mi = np.asarray(Image.open(f'{d}/{p}_mask.png').convert('RGB')).astype(float)
        m = (mi.min(axis=2) > 200) & (np.abs(bi - mi).max(axis=2) > 12)   # white in the mask picture and not HUD
        if m.sum() < 500: s += 'no racer'.rjust(14); continue
        b = stats(bi, m)
        c = stats(np.asarray(Image.open(f'{d}/{p}_{n}.png').convert('RGB')).astype(float), m)
        s += ('%4.0f%% /%4.0f%%' % (100 * c[0] / b[0], 100 * c[1] / b[1])).rjust(14)
    print(s)
#print('racer pixels:', [int((np.asarray(Image.open(f'{d}/{p}_mask.png').convert('L')) > 200).sum()) for p in pts])
