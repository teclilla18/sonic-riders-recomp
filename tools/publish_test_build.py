#!/usr/bin/env python3
"""Puts a test build where testers' games find it by themselves (docs/notes/test-channel.md).

    publish_test_build.py --new-key <key file>                                  once: the channel's key (keep it out of git)
    publish_test_build.py --key <key file> --tag v0.16.11-test1 --notes "what to try" <setup zips...>
                          [--out <folder>] [--server <host>:<port>] [--ssh <user>@<host> --ssh-key <file> [--remote /opt/riders-test]]

The zips are the ones tools/make_release.py makes with --version <the tag> (SonicRiders-PC-Setup-v0.16.11-test1.zip, ...): our files only, built on
the tester's computer from their own disc as every release is. A tag is the NEXT version with -test<n>: its test builds replace one another in
order and the release replaces the last of them.

Written to <out>/<channel>/: the zips, latest.json (shaped as GitHub's answer for a release, so the games read both with one reader) and
latest.sig = HMAC-SHA256(key, latest.json). With --ssh they are copied to the server (zips first, the signed pair last) and zips of older
test builds are removed there. The key itself is never sent anywhere: a tester gets it as the file testchannel.txt beside their game.
"""
import argparse
import hashlib
import hmac
import json
import os
import re
import secrets
import shutil
import subprocess
import sys

SERVER = "129.158.207.246:8080"


def channel(key):
    return hashlib.sha256(b"riders-test-channel:" + key).hexdigest()[:32]


def read_key(path):
    with open(path, encoding="utf-8") as f:
        words = f.read().split()
    if not words or not 16 <= len(words[0]) <= 100:
        sys.exit("%s holds no key (16 to 100 characters)" % path)
    return words[0].encode("utf-8")


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for part in iter(lambda: f.read(1 << 20), b""):
            h.update(part)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--new-key")
    ap.add_argument("--key")
    ap.add_argument("--tag")
    ap.add_argument("--notes", default="")
    ap.add_argument("--out", default=os.path.join("build", "test-channel"))
    ap.add_argument("--server", default=SERVER, help="where the games download from (default: the relay)")
    ap.add_argument("--ssh")
    ap.add_argument("--ssh-key")
    ap.add_argument("--remote", default="/opt/riders-test")
    ap.add_argument("zips", nargs="*")
    a = ap.parse_args()
    if a.new_key:
        if os.path.exists(a.new_key):
            sys.exit("%s is there already: testers' games hold that key" % a.new_key)
        with open(a.new_key, "w", encoding="utf-8", newline="\n") as f:
            f.write(secrets.token_urlsafe(32) + "\n")
        print("key written to %s; its channel is %s" % (a.new_key, channel(read_key(a.new_key))))
        return
    if not a.key or not a.tag or not a.zips:
        ap.error("--key, --tag and at least one zip")
    if not re.match(r"^v\d{1,3}\.\d{1,3}\.\d{1,3}-test[1-9]\d{0,4}$", a.tag):
        sys.exit("a tag looks like v0.16.11-test1 (the next version, then -test and a number)")
    key = read_key(a.key)
    folder = os.path.join(a.out, channel(key))
    os.makedirs(folder, exist_ok=True)
    assets = []
    for z in a.zips:
        name = os.path.basename(z)
        if not re.match(r"^[A-Za-z0-9][A-Za-z0-9._-]{0,119}$", name) or not name.endswith("-" + a.tag + ".zip"):
            sys.exit("%s: a zip's name ends with -%s.zip (tools/make_release.py --version %s)" % (name, a.tag, a.tag))
        dst = os.path.join(folder, name)
        if os.path.abspath(z) != os.path.abspath(dst):
            shutil.copyfile(z, dst)
        assets.append({"name": name, "size": os.path.getsize(dst), "digest": "sha256:" + sha256(dst),
                       "browser_download_url": "http://%s/t/%s/%s" % (a.server, channel(key), name)})
    body = json.dumps({"tag_name": a.tag, "body": a.notes, "assets": assets}, separators=(",", ":")).encode("utf-8")
    with open(os.path.join(folder, "latest.json"), "wb") as f:
        f.write(body)
    with open(os.path.join(folder, "latest.sig"), "w", encoding="ascii", newline="\n") as f:
        f.write(hmac.new(key, body, hashlib.sha256).hexdigest() + "\n")
    for old in os.listdir(folder):
        if old.endswith(".zip") and old not in [x["name"] for x in assets]:
            os.remove(os.path.join(folder, old))
    print("%s: %d zip(s) in %s" % (a.tag, len(assets), folder))
    if a.ssh:
        ssh = ["-i", a.ssh_key] if a.ssh_key else []
        where = "%s/%s" % (a.remote.rstrip("/"), channel(key))
        keep = " ".join("! -name '%s'" % x["name"] for x in assets)
        steps = [["ssh"] + ssh + [a.ssh, "mkdir -p '%s'" % where],
                 ["scp"] + ssh + [os.path.join(folder, x["name"]) for x in assets] + ["%s:%s/" % (a.ssh, where)],
                 ["scp"] + ssh + [os.path.join(folder, "latest.json"), os.path.join(folder, "latest.sig"), "%s:%s/" % (a.ssh, where)],
                 ["ssh"] + ssh + [a.ssh, "chmod -R a+rX '%s' && find '%s' -maxdepth 1 -name '*.zip' %s -delete" % (where, where, keep)]]
        for step in steps:
            subprocess.run(step, check=True)
        print("on the server: http://%s/t/<channel>/latest.json" % a.server)


if __name__ == "__main__":
    main()
