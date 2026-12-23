#!/usr/bin/env python3
"""Sonic Riders for the PlayStation 5 - fetch the game's logs from the console (FTP).

    python3 ps5/tools/collect.py [PS5_IP]

Saves sonicriders.log and sonicriders.prev.log (the run before), env.txt and the FPS drop reports from
/data/homebrew/PPSA99280/ into klog/console-<date>/. Port 2121 (PS5_FTP_PORT changes it); the address is the
first argument, PS5_HOST, or PS5_Vulkan/.env's PS5_HOST.
SPDX-License-Identifier: MIT
"""
import ftplib
import json
import os
import re
import sys
import time
from pathlib import Path

PS5 = Path(__file__).resolve().parent.parent
ROOT = PS5.parent


def host():
    if len(sys.argv) > 1:
        return sys.argv[1]
    if os.environ.get("PS5_HOST"):
        return os.environ["PS5_HOST"]
    env = Path(os.environ.get("PS5_VULKAN_DIR") or ROOT.parent / "PS5_Vulkan") / ".env"
    if env.is_file():
        m = re.search(r"^PS5_HOST=\"?([^\"\r\n]+)", env.read_text(), re.M)
        if m:
            return m.group(1)
    sys.exit("collect.py: give the PS5's IP address (or set PS5_HOST)")


def main():
    title = json.loads((PS5 / "sce_sys/param.json").read_text())["titleId"]
    remote = "/data/homebrew/" + title
    out = ROOT / "klog" / time.strftime("console-%Y%m%d-%H%M%S")
    out.mkdir(parents=True, exist_ok=True)
    ftp = ftplib.FTP()
    ftp.connect(host(), int(os.environ.get("PS5_FTP_PORT", "2121")), timeout=20)
    ftp.login()
    got = 0
    names = ["sonicriders.log", "sonicriders.prev.log", "env.txt"]
    try:
        names += ["fps-drop-reports/" + n.split("/")[-1] for n in ftp.nlst(remote + "/fps-drop-reports") if n.endswith(".txt")]
    except ftplib.all_errors:
        pass
    for name in names:
        name = name.split(remote + "/")[-1]
        target = out / name.replace("/", "_")
        try:
            with open(target, "wb") as f:
                ftp.retrbinary("RETR %s/%s" % (remote, name), f.write)
            got += 1
        except ftplib.all_errors:
            target.unlink(missing_ok=True)
    ftp.quit()
    print("collect.py: %d file(s) in %s" % (got, out))


if __name__ == "__main__":
    main()
