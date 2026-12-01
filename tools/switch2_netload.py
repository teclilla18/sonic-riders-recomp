"""Send a Switch 2 build to the console over Wi-Fi with nxlink and show its log live (no FTP copy, no SD log fetch).

On the Switch 2: open the Homebrew Menu (hbmenu) and press Y (NetLoader). Then on the PC:
    py -3 tools/switch2_netload.py --ip <console IP> [--online] [--save log.txt]
The build goes to the same place the installed app uses (the game data stays in /switch/sonicriders-switch2), the
game starts, and its log streams to this terminal (and to --save) until the game quits or Ctrl+C.
"""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def nxlink_exe():
    for c in (os.environ.get("NXLINK", ""), shutil.which("nxlink") or "",
              os.path.join(os.environ.get("DEVKITPRO", r"C:\devkitPro"), "tools", "bin", "nxlink.exe"),
              r"C:\devkitPro\tools\bin\nxlink.exe", "/opt/devkitpro/tools/bin/nxlink"):
        if c and os.path.isfile(c):
            return c
    sys.exit("nxlink not found: install devkitPro's switch-tools, or set NXLINK=<path to nxlink>")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ip", required=True, help="the Switch 2's address (Settings > Internet)")
    ap.add_argument("--online", action="store_true", help="send the Online app (opens the online lobby)")
    ap.add_argument("--nro", help="another NRO than build/switch2/sonicriders-switch2[-online].nro")
    ap.add_argument("--save", help="also write the streamed log to this file")
    a = ap.parse_args()
    name = "sonicriders-switch2-online" if a.online else "sonicriders-switch2"
    nro = Path(a.nro) if a.nro else ROOT / "build/switch2" / (name + ".nro")
    if not nro.is_file():
        sys.exit(f"{nro} not found: build first (ninja)")
    # -p: where hbmenu stores it; a path with "online" in it opens the lobby (online_boot.c), like the installed app
    cmd = [nxlink_exe(), "-a", a.ip, "-p", f"{name}/{name}.nro", "-s", str(nro)]
    print("sending", nro.name, "to", a.ip, "(press Y in hbmenu first)", flush=True)
    out = open(a.save, "ab") if a.save else None
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        for line in proc.stdout:
            sys.stdout.buffer.write(line); sys.stdout.flush()
            if out: out.write(line); out.flush()
    except KeyboardInterrupt:
        proc.terminate()
    return proc.wait()


if __name__ == "__main__":
    sys.exit(main())
