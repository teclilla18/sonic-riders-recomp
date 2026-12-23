# usage: score.py <run dir> [ref name]   per config, per frozen frame: mean difference from the reference (0-255) / mean brightness change; then GPU ms
import sys, glob, os, re
import numpy as np
from PIL import Image
run = sys.argv[1]; ref = sys.argv[2] if len(sys.argv) > 2 else 'base'
d = run + '/build/audit'
pts = sorted({os.path.basename(f).split('_')[0] for f in glob.glob(f'{d}/*_{ref}.png')}, key=int)
names = [os.path.basename(f)[len(pts[0]) + 1:-4] for f in sorted(glob.glob(f'{d}/{pts[0]}_*.png'), key=os.path.getmtime)]
gpu = {}
for m in re.finditer(r'\[audit\] (\d+) (\S+) gpu ([0-9.]+)', open(run + '/error.txt', errors='ignore').read()):
    gpu.setdefault(m.group(2), []).append(float(m.group(3)))
w = np.array([0.299, 0.587, 0.114])
print('config'.ljust(15) + ''.join(p.rjust(12) for p in pts) + '   gpu ms')
for n in names:
    s = n.ljust(15)
    for p in pts:
        base = np.asarray(Image.open(f'{d}/{p}_{ref}.png').convert('RGB')).astype(np.int16)
        im = np.asarray(Image.open(f'{d}/{p}_{n}.png').convert('RGB')).astype(np.int16)
        s += ('%5.1f/%+5.1f' % (np.abs(im - base).max(axis=2).mean(), ((im - base) @ w).mean())).rjust(12)
    print(s + '   %.2f' % (sum(gpu.get(n, [0])) / max(1, len(gpu.get(n, [0])))))
