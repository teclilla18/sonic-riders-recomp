#!/usr/bin/env python3
"""tools/content_history.py tells an older version of a content file from a player's own. Run: python tests/test_content_history.py"""
import os
import sys
import tempfile
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tools"))
import content_history as h  # noqa: E402

with tempfile.TemporaryDirectory() as d:
    os.makedirs(d + "/root/running-shoes")
    h.LIST = d + "/list.txt"
    name, old, new = "running-shoes/a b.ini", b"old", b"new!"
    with open(d + "/list.txt", "w") as f:
        for b in (old, new):
            f.write("%d %08x %s\n" % (len(b), zlib.crc32(b), name))
        f.write("3 00000001 running-shoes/gone.ini\n")
    with open(d + "/root/" + name, "wb") as f:
        f.write(new)
    h.load.__defaults__ = (h.LIST,)
    assert h.older(d + "/root") == [(name, 3, zlib.crc32(old))], h.older(d + "/root")
    assert not h.of_folder(d + "/root") - h.load()
print("ok")
