"""Compare the desync page hashes in two players' sonicriders.log files (netplay.c log_pages).

py -3 tools/compare_desync_logs.py <log A> <log B>
Prints the 4 KiB pages of the checked memory block that differ between the two machines at the desync frame.
"""
import re
import sys


def pages(path):
    text = open(path, encoding="utf-8", errors="replace").read()
    head = re.search(r"page hashes of block (\d+) \(([0-9A-F]{8})-[0-9A-F]{8}\) at frame (\d+)", text)
    if not head:
        sys.exit(f"{path}: no desync page hashes (made by v0.13.8 or newer when a desync happens)")
    rows = re.findall(r"^\[net\]   ([0-9A-F]{2}):((?: [0-9A-F]{8}){16})", text[head.end():], re.M)[:16]
    return int(head[3]), int(head[2], 16), [h for _, row in rows for h in row.split()]


def main():
    (fa, base, a), (fb, _, b) = pages(sys.argv[1]), pages(sys.argv[2])
    if fa != fb:
        sys.exit(f"different desync frames: {fa} and {fb}")
    diff = [base + i * 4096 for i in range(min(len(a), len(b))) if a[i] != b[i]]
    print(f"frame {fa}: {len(diff)} of {len(a)} pages differ" + "".join(f"\n  {d:08X}-{d + 4095:08X}" for d in diff))


if __name__ == "__main__":
    main()
