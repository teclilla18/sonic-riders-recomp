#!/usr/bin/env python3
"""setup.ps1 (SD card, Android) and tools/extra_files.py (Mac, iOS, PS5) must copy the same optional files: two were
missing from setup.ps1 from v0.15.0 to v0.15.7. Run: python tests/test_extra_files.py"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from extra_files import EXTRAS, EXTRA_DIRS  # noqa: E402

ps1 = open(os.path.join(ROOT, "setup", "setup.ps1"), encoding="utf-8-sig").read()
block = re.search(r"\$Extras = @\(@\((.*?)\)", ps1, re.S).group(1)
dirs = re.search(r"foreach \(\$folder in @\((.*?)\)\)", ps1, re.S).group(1)
names, folders = set(re.findall(r'"([^"]+)"', block)), set(re.findall(r'"([^"]+)"', dirs))
if names != set(EXTRAS) or folders != set(EXTRA_DIRS):
    sys.exit("the lists differ: %s" % sorted((names ^ set(EXTRAS)) | (folders ^ set(EXTRA_DIRS))))
print("ok: %d files, %d folders" % (len(names), len(folders)))
