#!/usr/bin/env bash
# Sonic Riders for the PlayStation 5 - record the console's log (klog) while the game runs.
#
#   bash ps5/tools/klog.sh [PS5_IP]          (Ctrl+C to stop)
#
# Reads klogsrv (port 3232), as for the Brawl Recompiled port: load klogsrv on the console first, the way you do
# for Brawl (send its .elf to the payload loader on port 9021; KLOGSRV_ELF=/path/to/klogsrv.elf makes this script
# send it when nothing answers on 3232). Every line goes to klog/<date>.txt and klog/latest.txt; the game's own
# lines ([Sonic Riders]) show here as they come. ps5/tools/symbolize.sh reads klog/latest.txt after a crash.
# SPDX-License-Identifier: MIT
set -euo pipefail
ps5=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
root=$(dirname "$ps5")
# shellcheck source=/dev/null
source "$ps5/tools/ps5host.sh"
host=${1:-$(ps5_host "$root")}
[[ -n $host ]] || { echo "klog.sh: give the PS5's IP address (or set PS5_HOST)" >&2; exit 2; }
mkdir -p "$root/klog"
out=$root/klog/$(date +%Y%m%d-%H%M%S).txt
ln -sfn "$(basename "$out")" "$root/klog/latest.txt"
exec python3 - "$host" "$out" "${KLOGSRV_ELF:-}" <<'PY'
import socket, sys, time
host, out, elf = sys.argv[1], sys.argv[2], sys.argv[3]
def connect():
    return socket.create_connection((host, 3232), timeout=5)
try:
    s = connect()
except OSError as e:
    if not elf:
        sys.exit("klog.sh: nothing answers on %s:3232 (%s): load klogsrv on the console first (as for Brawl), or "
                 "set KLOGSRV_ELF=/path/to/klogsrv.elf" % (host, e))
    with socket.create_connection((host, 9021), timeout=10) as p:
        p.sendall(open(elf, "rb").read())
    time.sleep(2)
    s = connect()
s.settimeout(None)
print("klog.sh: recording to %s (Ctrl+C stops)" % out, flush=True)
buf = b""
with open(out, "ab") as f:
    try:
        while True:
            d = s.recv(4096)
            if not d:
                break
            f.write(d)
            f.flush()
            buf += d
            *lines, buf = buf.split(b"\n")
            for line in lines:
                if b"[Sonic Riders]" in line:
                    print(line.decode("utf-8", "replace").rstrip("\r"), flush=True)
    except KeyboardInterrupt:
        pass
print("\nklog.sh: saved %s" % out)
PY
