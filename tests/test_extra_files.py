#!/usr/bin/env python3
"""setup.ps1 (SD card, Android) and tools/extra_files.py (Mac, iOS, PS5) must copy the same optional files: two were
missing from setup.ps1 from v0.15.0 to v0.15.7. Run: python tests/test_extra_files.py"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import embed_content  # noqa: E402
from extra_files import EXTRA_DIRS, LOOSE  # noqa: E402

ps1 = open(os.path.join(ROOT, "setup", "setup.ps1"), encoding="utf-8-sig").read()
ends = set(re.findall(r'"([^"]+)"', re.search(r"\$LooseEnds = @\((.*?)\)", ps1, re.S).group(1)))
folders = set(re.findall(r'"([^"]+)"', re.search(r"foreach \(\$folder in @\((.*?)\)\)", ps1, re.S).group(1)))
if not (ends == set(LOOSE) == set(embed_content.LOOSE)):
    sys.exit("the loose files' endings differ: %s" % sorted((ends ^ set(LOOSE)) | (ends ^ set(embed_content.LOOSE))))
if folders != set(EXTRA_DIRS) or not set(embed_content.FOLDERS) <= folders:
    sys.exit("the folders differ: %s" % sorted(folders ^ set(EXTRA_DIRS)))
conf = re.findall(r'"configure\.py", "--target", "(\w+)"[^\n]*', ps1)
for line in re.findall(r'"configure\.py", "--target"[^\n]*', ps1):
    if '"--content", $Root' not in line:
        sys.exit("a program is built without its own copy of the files: " + line[:90])
print("ok: %d endings, %d folders, %d programs with their own copy" % (len(ends), len(folders), len(conf)))
