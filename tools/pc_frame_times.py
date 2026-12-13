#!/usr/bin/env python3
"""Summarize SR_PRESENT_TIMES race logs over an inclusive range of presented pictures.

Use the same resolution, picture rate and race inputs. Run without SR_RAMHASH or
screenshots in the measured range. These are host swap intervals, including any
interpolation, not the simulation rate or physical display timings.
"""

import argparse
import math
import re
import statistics
from pathlib import Path


def intervals(path, first, last):
    times = []
    record = re.compile(rb"\[present\] (\d+) (\d+) us( capture)?")
    with path.open("rb") as stream:
        for line in stream:
            for match in record.finditer(line):
                frame = int(match[1])
                if first <= frame <= last:
                    if match[3]:
                        raise ValueError(f"Screenshot at {frame}. Choose a capture-free range.")
                    if frame != first + len(times):
                        raise ValueError(f"Expected picture {first + len(times)}, found {frame}")
                    times.append(int(match[2]) / 1000)
    if len(times) != last - first + 1:
        raise ValueError(f"Missing picture {first + len(times)}. Check SR_PRESENT_TIMES and the range.")
    return times


def summary(times, first):
    ordered = sorted(times)
    count = len(ordered)
    median = statistics.median(ordered)
    p99 = ordered[math.ceil(0.99 * count) - 1]
    slow = sum(ms > 1000 / 45 for ms in times)
    long_frames = sum(ms > 1000 / 30 for ms in times)
    worst_frame = first + times.index(ordered[-1])
    return (f"{count} pictures, {1000 / statistics.mean(times):.2f} FPS, median {median:.2f} ms, "
            f"p99 {p99:.2f} ms, worst {ordered[-1]:.2f} ms at {worst_frame}, "
            f"{slow} over 1/45 s, {long_frames} over 1/30 s")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("first", type=int)
    parser.add_argument("last", type=int)
    parser.add_argument("logs", nargs="+", type=Path)
    args = parser.parse_args()
    if args.first < 1 or args.first > args.last:
        parser.error("Choose a positive first picture and a last picture at least as large.")
    for path in args.logs:
        try:
            print(path, summary(intervals(path, args.first, args.last), args.first))
        except (OSError, ValueError) as exc:
            parser.error(f"{path} {exc}")
