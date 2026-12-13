#!/usr/bin/env python3
"""Compare consecutive PC race captures. Requires NumPy and Pillow.

Track each crop from its position in the first frame. All runs share a
translation estimated from their average image. This is an integer-pixel
approximation. Scaling, rotation, occlusion and genuine changes also affect
the residual. Check crops and edge energy before interpreting a reduction.
"""

import argparse
from pathlib import Path

import numpy as np
from PIL import Image

from compare_pc_picture import hashes


def shift(previous, current, x, y, radius):
    """Find a shared translation, preferring smaller steps on flat patches."""
    h, w = previous.shape
    height, width = current.shape
    x0, x1 = max(0, x-radius), min(width-w, x+radius)
    y0, y1 = max(0, y-radius), min(height-h, y+radius)
    # Score every integer offset on a sparse grid. One row of offsets
    # at a time bounds memory even when tracking a wide sign.
    stride = max(1, min(w, h)//24, max(w, h)//96)
    reference = previous[::stride, ::stride]
    best = (float("inf"), 0, 0, 0)
    for j in range(y0, y1+1):
        strip = current[j:j+h:stride, x0:x1+w]
        windows = np.lib.stride_tricks.sliding_window_view(strip, w, axis=1)
        errors = np.abs(windows[:, :, ::stride] - reference[:, None, :]).mean(axis=(0, 2))
        dy = j-y
        for dx, error in enumerate(errors, x0-x):
            best = min(best, (error, dx*dx+dy*dy, dx, dy))
    return best[2:]


def compare(args):
    runs = [args.before, args.after, *args.also]
    a = hashes(runs[0])
    if not a or len(a) != max(a)+1 or args.end > max(a):
        raise SystemExit("Require a complete RAMHASH range covering the captures")
    for run in runs[1:]:
        if hashes(run) != a:
            raise SystemExit(f"RAMHASH mismatch in {run}")
    if not 0 <= args.start < args.end or not 1 <= args.radius <= 64:
        raise SystemExit("Supply consecutive frames and a radius from 1 to 64")
    print(f"{len(a)} RAMHASH steps equal, frames {args.start} to {args.end}")
    print("Run order:", " -> ".join(run.name for run in runs))
    boxes = [list(box) for box in args.crop]
    previous = [None] * len(boxes)
    errors = [[] for _ in boxes]
    edges = [[] for _ in boxes]
    limits = [0] * len(boxes)
    size = None
    for frame in range(args.start, args.end+1):
        images = []
        for run in runs:
            with Image.open(run / "build" / f"shot_{frame}.png") as im:
                if size and size != im.size:
                    raise SystemExit("Frame dimensions changed")
                size = im.size
                images.append(np.asarray(im.convert("L"), dtype=np.float32))
        mean = sum(images) / len(images)
        for k, (x, y, w, h) in enumerate(boxes):
            if min(x, y) < 0 or min(w, h) < 8 or x+w > size[0] or y+h > size[1]:
                raise SystemExit("Crop must fit the image and be at least 8 by 8")
            if previous[k] is not None:
                dx, dy = shift(previous[k].mean(axis=0), mean, x, y, args.radius)
                limits[k] += max(abs(dx), abs(dy)) == args.radius
                x, y = x+dx, y+dy
                boxes[k][:2] = x, y
            crop = np.stack([image[y:y+h, x:x+w] for image in images])
            edges[k].append(sum(np.abs(np.diff(crop, axis=d)).mean(axis=(1, 2)) for d in (1, 2)) / 2)
            if previous[k] is not None:
                errors[k].append(np.abs(crop - previous[k]).mean(axis=(1, 2)))
            previous[k] = crop
    for k, box in enumerate(boxes):
        e, r = np.mean(edges[k], axis=0), np.mean(errors[k], axis=0)
        edge_text = " -> ".join(f"{v:.2f}" for v in e)
        residual_text = " -> ".join(f"{v:.2f}" for v in r)
        print(f"{args.crop[k]} ends at {box[:2]}, search limit hit {limits[k]} times, "
              f"luma edges {edge_text}, residual {residual_text}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("start", type=int)
    parser.add_argument("end", type=int)
    parser.add_argument("--also", type=Path, action="append", default=[],
                        help="Include another run on the same crop path (repeatable)")
    parser.add_argument("--crop", type=int, nargs=4, action="append", required=True)
    parser.add_argument("--radius", type=int, default=24)
    compare(parser.parse_args())
