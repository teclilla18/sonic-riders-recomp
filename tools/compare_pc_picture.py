#!/usr/bin/env python3
"""Compare two local PC race runs with matching inputs. Requires Pillow and NumPy.

Usage: py -3 tools/compare_pc_picture.py build/runs/off build/runs/on 5451 7001
Only use identical presentation rates. A comparison does not prove visual quality.
"""

import argparse
import re
from pathlib import Path

import numpy as np
from PIL import Image


def hashes(folder):
    result = {}
    with (folder / "error.txt").open("rb") as stream:
        for line in stream:
            # Another thread can log between a message and its newline.
            for record in re.finditer(rb"\[hash\] ([0-9]+)([^\[\r\n]*)", line):
                step, payload = int(record[1]), record[2].strip()
                if step in result:
                    raise SystemExit(f"Duplicate RAMHASH at {step}")
                if not re.fullmatch(rb"(?:key=\d+ )?[0-9a-f]{8}(?: [0-9a-f]{8}){27}", payload):
                    raise SystemExit(f"Expected all 28 RAMHASH blocks at {step}")
                result[step] = payload
    return result


def measure(before, after):
    a, b = (np.asarray(im, dtype=np.float32) for im in (before, after))
    edges = []
    for rgb in (a, b):
        grey = rgb.mean(axis=2)
        edges.append(np.mean([np.abs(np.diff(grey, axis=i)).mean() for i in (0, 1)]))
    return f"edges {edges[0]:.2f} -> {edges[1]:.2f}   mean absolute change {np.abs(a-b).mean():.2f}"


def compare(args):
    runs = (args.before, args.after)
    a, b = map(hashes, runs)
    if not a or not b:
        raise SystemExit("Missing SR_RAMHASH output")
    last = min(max(a), max(b))
    for step in range(last + 1):
        if step not in a or step not in b or a[step] != b[step]:
            raise SystemExit(f"Missing or unequal RAMHASH at step {step}")
    print(f"All {last + 1} shared RAMHASH steps equal (logs end at {max(a)} and {max(b)})")
    output = Path("build/picture-comparisons")
    output.mkdir(parents=True, exist_ok=True)
    for frame in args.frames:
        if frame > last:
            raise SystemExit(f"Frame {frame} is outside the common check range")
        images = [Image.open(run / "build" / f"shot_{frame}.png").convert("RGB") for run in runs]
        w, h = images[0].size
        if images[1].size != (w, h):
            raise SystemExit("Use the same window dimensions for both runs")
        print(frame, measure(*images))
        if args.preview:
            width = min(960, w)
            height = round(h * width / w)
            preview = Image.new("RGB", (width * 2 + 4, height), "#102033")
            for side, src in enumerate(images):
                preview.paste(src.resize((width, height), Image.Resampling.LANCZOS), (side * (width + 4), 0))
            preview.save(output / f"{args.before.name}-{args.after.name}-{frame}.png")
        boxes = args.crop or [(w//4, h//3, w//5, h//6), (2*w//5, h//2, w//5, h//3)]
        for index, (x, y, cw, ch) in enumerate(boxes):
            if min(x, y) < 0 or min(cw, ch) < 2 or x+cw > w or y+ch > h:
                raise SystemExit("Crop outside the image or smaller than 2 pixels")
            crops = [im.crop((x, y, x+cw, y+ch)) for im in images]
            print(f"  crop {x},{y} {cw}x{ch}", measure(*crops))
            pair = Image.new("RGB", (2*cw, ch))
            for side, crop in enumerate(crops):
                pair.paste(crop, (side*cw, 0))
            name = f"{args.before.name}-{args.after.name}-{frame}-{index}.png"
            pair.resize((4*cw, 2*ch), Image.Resampling.NEAREST).save(output / name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("frames", nargs="+", type=int)
    parser.add_argument("--crop", type=int, nargs=4, action="append", metavar=("X", "Y", "W", "H"))
    parser.add_argument("--preview", action="store_true", help="Also save a side-by-side view of both full frames")
    compare(parser.parse_args())
