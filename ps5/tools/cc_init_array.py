#!/usr/bin/env python3
"""Sonic Riders for the PlayStation 5 - compile with .init_array, on every platform (the Python of cc-init-array.sh).

    python3 ps5/tools/cc_init_array.py CLANG ARGS...

clang's PS5 driver always passes -fno-use-init-array (constructors in .ctors, run last to first) and refuses
-fuse-init-array; PS5_Vulkan's CRT runs .init_array, first to last, which is the order the runtime's constructors
need. So for a compile (-c) this asks the driver for its one cc1 job (-###), drops that flag and runs cc1 itself;
anything else runs as it is. No shell, so it works the same on Windows (setup.ps1 -Target ps5).
SPDX-License-Identifier: MIT
"""
import shlex
import subprocess
import sys


def main():
    cmd = sys.argv[1:]
    if "-c" not in cmd:
        return subprocess.call(cmd)
    r = subprocess.run(cmd + ["-###"], capture_output=True, text=True)
    jobs = [line for line in r.stderr.splitlines() if line.startswith(' "')]
    if r.returncode or len(jobs) != 1 or ' "-cc1" ' not in jobs[0]:
        return subprocess.call(cmd)
    job = [a for a in shlex.split(jobs[0], posix=True) if a != "-fno-use-init-array"]
    return subprocess.call(job)


if __name__ == "__main__":
    sys.exit(main())
