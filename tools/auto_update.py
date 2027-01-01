#!/usr/bin/env python3
"""Updates that install themselves on Linux and the Mac (the maintainer, 2026-12-30: "Fully automatic"). Started by the game (runtime/src/update_check.c),
never by hand; the player sees the game's logo screen with "Updating..." and a bar meanwhile (menu.cpp update_window).

    auto_update.py --data <the game's folder> --version <vX.Y.Z> --pid <the game> [--app "<...>/Riders Rebuilt.app"] [--notice]

A finished game holds code made from the player's disc, so a release is only our files: the new version is unpacked and built beside the old one, with its
own installer (RidersRebuilt.sh --prepare), tried once, and only then put in its place. Until that moment nothing of the installed game has changed; a
download that is damaged or a build that fails leaves the old version as it was, and is not tried again by itself. The version before is kept.

In <data>/build/update/: progress.txt "<n> <what> <a> <b>", n goes up at least once a second:
    F found (found.txt: its tag, then its notes); the game answers with go.txt (now) or later.txt (when the game is closed)
    U nothing newer (or no internet)   T tried before and it did not work   D downloading a of b bytes   I putting in place   B building a of b
    Y the new version is there         N it did not work out (log.txt says why)
SR_UPDATE_TESTDIR=<folder> (tests): latest.json and the zips there stand for GitHub; a file "slow" there: 4 MB a second.
"""
import argparse
import fcntl
import hashlib
import hmac
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
import zipfile

LATEST = "https://api.github.com/repos/teclilla18/sonic-riders-recomp/releases/latest"
MAC = sys.platform == "darwin"
HOME = os.path.expanduser("~")
STAGE = os.path.join(HOME, ".local", "share", "SonicRidersSetup", "update")
NEVER = ("saves/", "mods/", "baserom/", "build/")   # the player's own folders: never written by an update
TEST = os.environ.get("SR_UPDATE_TESTDIR", "")
TEST_SERVER = "129.158.207.246:8080"   # the relay's status port, as update_core.h
FREE = 3 << 30


class Stop(Exception):
    pass


class Progress:
    """progress.txt, written again every half second also when nothing moves: the game goes on by itself when it hears nothing for a minute"""

    def __init__(self, folder):
        self.path, self.n, self.now, self.lock, self.end = os.path.join(folder, "progress.txt"), 0, None, threading.Lock(), False
        threading.Thread(target=self.beat, daemon=True).start()

    def write(self):
        with self.lock:
            if not self.now:
                return
            self.n += 1
            with open(self.path + ".new", "w") as f:
                f.write("%d %s %d %d\n" % ((self.n,) + self.now))
            os.replace(self.path + ".new", self.path)

    def beat(self):
        while not self.end:
            time.sleep(0.5)
            if not self.end:
                self.write()

    def set(self, what, a=0, b=0, last=False):
        self.end = self.end or last
        self.now = (what, int(a), int(b))
        self.write()


def number(tag):
    """full releases (v0.16.8) and the test channel's builds (v0.16.8-test1, below their release); as update_core.h's update_is_newer"""
    m = re.match(r"^v?(\d{1,3})\.(\d{1,3})\.(\d{1,3})(?:-test([1-9]\d{0,4}))?$", tag.split(" ")[0].strip())
    return tuple(int(x) for x in m.groups()[:3]) + (int(m.group(4)) if m.group(4) else 1 << 20,) if m else None


def test_release(data, log):
    """the test channel (docs/notes/test-channel.md): with a key file in the game's folder, the project's server is asked too. Its latest.json
    counts only with the right latest.sig (HMAC-SHA256 with the key): the connection is plain HTTP."""
    try:
        with open(os.path.join(data, "testchannel.txt"), encoding="utf-8") as f:
            words = f.read().split()
    except (OSError, ValueError):
        return None
    if TEST or not words or not 16 <= len(words[0]) <= 100:
        return None
    key = words[0].encode("utf-8")
    server = words[1] if len(words) > 1 and re.match(r"^[A-Za-z0-9.\-]{1,90}:\d{1,5}$", words[1]) else TEST_SERVER
    base = "http://%s/t/%s/" % (server, hashlib.sha256(b"riders-test-channel:" + key).hexdigest()[:32])
    try:
        with fetch(base + "latest.json", "") as r:
            body = r.read(1 << 20)
        with fetch(base + "latest.sig", "") as r:
            sig = r.read(200).decode("ascii", "replace").strip()
        if not hmac.compare_digest(hmac.new(key, body, hashlib.sha256).hexdigest(), sig[:64]):
            log("the test channel's answer is not signed with this key: left out")
            return None
        release = json.loads(body.decode("utf-8"))
        return release if (number(release.get("tag_name", "")) or (0, 0, 0, 1 << 20))[3] < 1 << 20 else None
    except (OSError, ValueError) as e:
        log("could not ask the test channel: %s" % e)
        return None


def fetch(url, name):
    if TEST:
        return open(os.path.join(TEST, name), "rb")
    return urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "sonic-riders-recomp-update"}), timeout=20)


def plain(text):
    text = re.sub(r"<[^>]+>|\r", "", text)
    text = re.sub(r"!?\[([^\]]*)\]\([^)]*\)", r"\1", text)
    return re.sub(r"\n{3,}", "\n\n", re.sub(r"[*`#>]+ ?", "", text)).strip()


def alive(pid):
    try:
        os.kill(pid, 0)
        return True
    except OSError:
        return False


def clean_env():
    """the player's own environment: not Steam's libraries, not another launcher's folders, not this game's switches"""
    return {k: v for k, v in os.environ.items() if not k.startswith(("SR_", "RECOMPLAUNCHER", "PYTHON")) and k not in ("LD_PRELOAD", "LD_LIBRARY_PATH")}


def download(asset, path, progress):
    name, size, digest = asset["name"], int(asset.get("size") or 0), asset.get("digest") or ""
    if not re.match(r"^sha256:[0-9a-f]{64}$", digest):
        raise Stop("GitHub gives no checksum for " + name)
    slow, got, sha = bool(TEST) and os.path.exists(os.path.join(TEST, "slow")), 0, hashlib.sha256()
    progress.set("D", 0, size)
    with fetch(asset["browser_download_url"], name) as r, open(path, "wb") as f:
        while True:
            part = r.read(1 << 17)
            if not part:
                break
            f.write(part)
            sha.update(part)
            got += len(part)
            progress.now = ("D", got, max(size, got))
            if slow:
                time.sleep(0.031)
    if "sha256:" + sha.hexdigest() != digest:
        raise Stop("the download was damaged")


def unpack(path, folder):
    """the zip's top folder as `folder`, with the files' modes; returns the names inside"""
    names = []
    with zipfile.ZipFile(path) as z:
        for i in z.infolist():
            if i.is_dir() or "/" not in i.filename:
                continue
            name = i.filename.split("/", 1)[1]
            to = os.path.normpath(os.path.join(folder, name))
            if not to.startswith(folder + os.sep):
                raise Stop("a file outside the folder in the download: " + i.filename)
            os.makedirs(os.path.dirname(to), exist_ok=True)
            with z.open(i) as r, open(to, "wb") as f:
                shutil.copyfileobj(r, f)
            os.chmod(to, 0o755 if (i.external_attr >> 16) & 0o111 else 0o644)
            names.append(name)
    return names


def build(stage, iso, progress, log):
    """the new version's own installer, quiet, in its own folder"""
    p = subprocess.Popen(["/bin/sh", os.path.join(stage, "RidersRebuilt.sh"), "--prepare", "--iso=" + iso], cwd=stage, env=dict(clean_env(), RIDERS_UPDATE="1"), stdin=subprocess.DEVNULL,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    last = []
    for line in p.stdout:
        m = re.match(r"progress ([\d.]+) ", line)
        if m:
            progress.now = ("B", int(float(m.group(1)) * 1000), 1000)
            continue
        log(line.rstrip())
        last = (last + [line.strip()])[-3:]
    exe = os.path.join(stage, "build", "host-mac" if MAC else "host-linux", "sonicriders")
    if p.wait() or not os.path.isfile(exe):
        raise Stop("the build failed: " + " / ".join(last))
    return exe


def tries(exe, stage, iso, log):
    """starts the new game once, without a window or sound: one that ends or crashes at once never replaces the one that works"""
    folder = os.path.join(stage, "tried")
    os.makedirs(folder, exist_ok=True)
    env = dict(clean_env(), SR_HEADLESS="1", SR_MINIMIZED="1", SR_NOAUDIO="1", SR_NOGAMEPADS="1", SR_NOUPDATECHECK="1", SR_NOVSYNC="1", SR_NOTIP="1", SR_NO_RESTORE="1")
    out = os.path.join(folder, "out.txt")
    with open(out, "wb") as f:
        p = subprocess.Popen([exe, iso], cwd=folder, env=env, stdin=subprocess.DEVNULL, stdout=f, stderr=subprocess.STDOUT)
        booted = 0
        for _ in range(60):
            time.sleep(0.5)
            if p.poll() is not None:
                break
            with open(out, "rb") as r:
                if b"[boot]" in r.read():
                    booted += 1
            if booted >= 10:
                break
        ended = p.poll()
        if ended is None:
            p.kill()
            p.wait()
    if ended is not None:
        with open(out, "rb") as r:
            log(r.read()[-3000:].decode("utf-8", "replace"))
        raise Stop("the new version does not start here (it ended with %s)" % ended)
    log("the new version starts")


def put(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copy2(src, dst + ".new-version")
    os.replace(dst + ".new-version", dst)


def swap_linux(data, stage, exe, names, keep):
    here = os.path.join(data, "build", "host-linux", "sonicriders")
    os.makedirs(keep, exist_ok=True)
    for old, name in ((here, "sonicriders"), (os.path.join(data, "VERSION"), "VERSION")):
        if os.path.isfile(old):
            shutil.copy2(old, os.path.join(keep, name))
    for name in names:
        if name != "VERSION" and not name.startswith(NEVER):
            put(os.path.join(stage, name), os.path.join(data, name))
    put(exe, here)
    put(os.path.join(stage, "VERSION"), os.path.join(data, "VERSION"))      # last: until here the folder still says the old version


def swap_mac(data, stage, exe, app, keep):
    sys.path.insert(0, os.path.join(stage, "tools"))
    from extra_files import extra_files
    made = os.path.join(stage, "made")
    shutil.rmtree(made, ignore_errors=True)
    os.makedirs(made)
    subprocess.run([sys.executable, "-I", os.path.join(stage, "tools", "make_mac_game_app.py"), "--exe", exe, "--out", made,
                    "--data", "~/" + os.path.relpath(data, HOME) if data.startswith(HOME + os.sep) else data], check=True, env=clean_env())
    new = [n for n in os.listdir(made) if n.endswith(".app")]
    if not new:
        raise Stop("the app was not made")
    for rel in extra_files(stage):
        put(os.path.join(stage, rel), os.path.join(data, rel))
    os.makedirs(keep, exist_ok=True)
    old = os.path.join(keep, os.path.basename(app))
    shutil.rmtree(old, ignore_errors=True)
    shutil.move(app, old)
    try:
        shutil.move(os.path.join(made, new[0]), app)
    except OSError:
        shutil.rmtree(app, ignore_errors=True)
        shutil.move(old, app)
        raise


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", required=True)
    ap.add_argument("--version", required=True)
    ap.add_argument("--pid", type=int, required=True)
    ap.add_argument("--app", default="")
    ap.add_argument("--notice", action="store_true", help="only look and tell")
    a = ap.parse_args()
    data = os.path.abspath(a.data)
    folder = os.path.join(data, "build", "update")
    os.makedirs(folder, exist_ok=True)
    guard = open(os.path.join(folder, "lock"), "w")
    try:
        fcntl.flock(guard, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        return                          # one is at work already: the game reads its progress
    log_file = open(os.path.join(folder, "log.txt"), "w", encoding="utf-8")

    def log(text):
        log_file.write(time.strftime("%H:%M:%S ") + text + "\n")
        log_file.flush()
    for name in ("go.txt", "later.txt", "found.txt", "progress.txt"):
        if os.path.exists(os.path.join(folder, name)):
            os.remove(os.path.join(folder, name))
    progress, tag, tried_file = Progress(folder), "", os.path.join(folder, "tried.json")
    stage = os.path.join(STAGE, "stage")
    try:
        release, test = {}, test_release(data, log)
        try:
            with fetch(LATEST, "latest.json") as r:
                release = json.loads(r.read().decode("utf-8"))
        except (OSError, ValueError) as e:
            log("could not ask GitHub: %s" % e)
            if not test:
                return progress.set("U", last=True)
        if test and number(test["tag_name"]) > (number(release.get("tag_name", "")) or (0,)):
            release = test
        tag, new, old = release.get("tag_name", ""), number(release.get("tag_name", "")), number(a.version)
        log("this is %s, the newest release %s" % (a.version, tag))
        if not new or not old or new <= old:
            return progress.set("U", last=True)
        with open(os.path.join(folder, "found.txt"), "w", encoding="utf-8") as f:
            f.write(tag + "\n" + plain(release.get("body") or "")[:20000] + "\n")
        try:
            with open(tried_file) as f:
                tried = json.load(f)
        except (OSError, ValueError):
            tried = {}
        if tried.get("tag") != tag:
            tried = {"tag": tag, "starts": 0, "failed": 0}
        asset = next((x for x in release.get("assets", []) if x.get("name") == "SonicRiders-%s-Setup-%s.zip" % ("Mac" if MAC else "Linux", tag)), None)
        if tried["starts"] >= 3 and time.time() - tried.get("at", 0) > 86400:       # cut off or offline three times: again a day later
            tried["starts"] = 0
        if a.notice or not asset or tried["failed"] or tried["starts"] >= 3:
            log("not installed by itself: %s" % ("switched off" if a.notice else "no download" if not asset else "it did not work before"))
            return progress.set("T", last=True)
        images = os.path.join(data, "" if MAC else "baserom")
        iso = next((os.path.join(images, n) for n in sorted(os.listdir(images)) if n.lower().endswith(".iso")), "") if os.path.isdir(images) else ""
        if not iso or (MAC and not os.path.isdir(a.app)) or not os.access(os.path.dirname(a.app) if MAC else data, os.W_OK):
            log("no disc image here, or the game's place cannot be written")
            return progress.set("T", last=True)
        progress.set("F")
        since = time.time()
        while not os.path.exists(os.path.join(folder, "go.txt")):
            if os.path.exists(os.path.join(folder, "later.txt")):
                while alive(a.pid):
                    time.sleep(1)
                log("the game was closed: installing now")
                break
            if time.time() - since > 60 or not alive(a.pid):
                return progress.set("U", last=True)
            time.sleep(0.05)
        tried["starts"], tried["at"] = tried["starts"] + 1, int(time.time())
        with open(tried_file, "w") as f:
            json.dump(tried, f)
        shutil.rmtree(stage, ignore_errors=True)
        os.makedirs(stage)
        if shutil.disk_usage(stage).free < FREE:
            raise Stop("less than 3 GB free")
        zip_path = os.path.join(STAGE, "download.zip")
        download(asset, zip_path, progress)
        progress.set("I")
        names = unpack(zip_path, stage)
        os.remove(zip_path)
        progress.set("B", 0, 1000)
        exe = build(stage, iso, progress, log)
        tries(exe, stage, iso, log)
        progress.set("I")
        keep = os.path.join(folder, "previous")
        if MAC:
            swap_mac(data, stage, exe, a.app, keep)
        else:
            swap_linux(data, stage, exe, names, keep)
        os.remove(tried_file)
        log("%s is installed" % tag)
        progress.set("Y", last=True)
    except (Stop, OSError, subprocess.SubprocessError, zipfile.BadZipFile, KeyError) as e:
        log("NOT installed: %s" % e)
        if tag:
            passing = isinstance(e, OSError) or "damaged" in str(e) or "free" in str(e)      # the line, the disk: worth another start
            tried = {"tag": tag, "starts": tried.get("starts", 1), "at": int(time.time()), "failed": 0 if passing else 1}
            with open(tried_file, "w") as f:
                json.dump(tried, f)
        progress.set("N", last=True)
    finally:
        shutil.rmtree(stage, ignore_errors=True)


if __name__ == "__main__":
    main()
