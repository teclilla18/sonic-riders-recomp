"""Capture Player Entry and race references from a local Windows build.

Use a verified local x64 Mesa release. Pass the directory containing
opengl32.dll and libgallium_wgl.dll.
"""
import argparse
import ctypes
from datetime import datetime
import os
from pathlib import Path
import shutil
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_SHOTS = (3990, 4150)


def stock_route():
    actions = [(frame, "START") for frame in (300, 600, 900, 1200)]
    actions.extend((frame, "A") for frame in range(1500, 4001, 250))
    actions.extend(((4100, "START"), (4500, "A"), (4800, "A"), (5100, "A")))
    return ",".join(f"{frame}:{button},{frame+10}:-{button}" for frame, button in actions)


def run(args, work):
    render_dlls = ("opengl32.dll", "libgallium_wgl.dll")
    for name in render_dlls:
        shutil.copyfile(args.software_gl / name, work / name)
    exe = work / "sonicriders.exe"
    shutil.copyfile(args.exe, exe)
    shutil.copyfile(args.exe.with_name("SDL2.dll"), work / "SDL2.dll")
    shutil.copyfile(args.card, work / "reference.raw")
    (work / "build").mkdir()
    (work / "saves").mkdir()

    env = os.environ.copy()
    for key in ("SR_EXPORT", "SR_MODKIT_QUERY", "SR_HEADLESS", "SR_UPDATECHECK"):
        env.pop(key, None)
    env.update(
        SR_MINIMIZED="1", SR_NOAUDIO="1", SR_NOGAMEPADS="1", SR_PADS="1",
        SR_CARD="reference.raw", SR_DETCLOCK="1", SR_INPUT=stock_route(),
        SR_WINDOW="960x720", SR_SCALE="1", SR_MSAA="1",
        SR_LOGSYNC="1", SR_WATCHDOG=str(args.timeout - 10), SR_WATCHDOG_NOTRACE="1",
        SR_SCREENSHOT=",".join(map(str, args.shots)),
        GALLIUM_DRIVER="llvmpipe", LIBGL_ALWAYS_SOFTWARE="true", LP_NUM_THREADS="8",
    )

    paths = [work / "build" / f"shot_{frame}.png" for frame in args.shots]
    foreground = ctypes.windll.user32
    foreground.GetForegroundWindow.restype = ctypes.c_void_p
    log_path = work / "reference.log"
    with log_path.open("wb") as log:
        proc = subprocess.Popen(
            [str(exe), str(args.disc)], cwd=work, env=env, stdout=log, stderr=subprocess.STDOUT,
            creationflags=subprocess.CREATE_NO_WINDOW,
        )
        try:
            deadline = time.monotonic() + args.timeout
            while proc.poll() is None and time.monotonic() < deadline:
                pid = ctypes.c_ulong()
                hwnd = foreground.GetForegroundWindow()
                if hwnd:
                    foreground.GetWindowThreadProcessId(ctypes.c_void_p(hwnd), ctypes.byref(pid))
                    if pid.value == proc.pid:
                        raise RuntimeError("reference game took the foreground")
                if all(p.is_file() for p in paths):
                    # The file appears when opened. Wait for the game's post-save
                    # log marker before stopping the process.
                    if f"screenshot build/shot_{args.shots[-1]}.png" in log_path.read_text(errors="replace"):
                        break
                time.sleep(0.15)
        finally:
            if proc.poll() is None:
                proc.kill()
            proc.wait()
    recorded = log_path.read_text(errors="replace")
    if any(line.startswith("[input] port") and "gamepad" in line for line in recorded.splitlines()):
        raise RuntimeError("reference game opened a physical gamepad")
    if "llvmpipe" not in recorded:
        raise RuntimeError("reference game did not use the software renderer")
    for path in paths:
        if not path.is_file() or not path.read_bytes().endswith(b"IEND\xaeB`\x82"):
            raise RuntimeError(f"capture did not complete; see {log_path}")
    return paths


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--disc", required=True, type=lambda p: Path(p).resolve())
    parser.add_argument("--card", required=True, type=lambda p: Path(p).resolve(), help="isolated test card to copy")
    parser.add_argument("--software-gl", required=True, type=lambda p: Path(p).resolve())
    parser.add_argument("--exe", default=ROOT / "build/host-mingw/sonicriders.exe",
                        type=lambda p: Path(p).resolve())
    parser.add_argument("--timeout", type=int, default=600)
    parser.add_argument("--shot", dest="shots", action="append", type=int,
                        help="presented frame to capture; repeat for multiple frames")
    args = parser.parse_args()
    if os.name != "nt" or args.timeout < 30:
        parser.error("requires Windows and at least 30 seconds")
    args.shots = sorted(set(args.shots or DEFAULT_SHOTS))
    if not 0 < args.shots[0] or len(args.shots) > 512:
        parser.error("choose up to 512 positive screenshot frames")
    parent = ROOT / "build/modkit-test"
    work = parent / datetime.now().strftime("reference-%Y%m%d-%H%M%S-%f")
    if (ROOT / "build").is_symlink() or parent.is_symlink() or parent.resolve() != parent:
        parser.error("build/modkit-test must be local to the worktree")
    work.mkdir(parents=True)
    try:
        for path in run(args, work):
            print(path)
    except (OSError, RuntimeError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
