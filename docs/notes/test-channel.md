# Test channel: test builds that update themselves

Implemented 2027-01-01 on `claude/test-channel`. **Tested on the PC against a local relay only; not on the live server, and no real install
has updated itself through it yet.** Android, Switch, iOS and PS5 have no updater of their own, so they are not covered.

## What it is

A released game asks GitHub for the newest release and installs it by itself (update_core.h, update_check.c, the launcher,
tools/auto_update.py). A **tester's** game has one more file beside it, `testchannel.txt`, and then asks the project's relay server too. The
newer of the two answers wins, so a tester gets test builds as they come and the release when it is out. Without the file nothing changes.

A test build is the same kind of zip as a release (`tools/make_release.py --version <tag>`): our files only, built on the tester's computer
from their own disc. Nothing made from the game is put on the server.

## Names

A test build's tag is the **next** version with `-test<n>`: `v0.16.11-test1`, `-test2`, ... Order (`update_is_newer`, `number()` in
auto_update.py): `v0.16.10` < `v0.16.11-test1` < `v0.16.11-test2` < `v0.16.11`. A test build counts as a published version
(`update_is_release`), so it is replaced by itself; builds with a git suffix (`v0.16.11-3-gabc`) still are not. Each test build needs its own
online number (`NET_COMPAT`), as every build that changes the game does.

## The key and what is checked

- `testchannel.txt` (the game's folder, where the launcher lies): line 1 the key (16 to 100 characters), optional line 2 `<server>:<port>`
  (default: the relay's status port). An update never touches this file. The key is never in git and never in a zip on the server.
- Folder on the server: the first 32 hex digits of SHA-256(`riders-test-channel:` + key). Address: `http://<server>/t/<folder>/<name>`.
- `latest.json` is shaped as GitHub's answer for a release (`tag_name`, `body`, `assets` with `name`, `digest`, `browser_download_url`), so
  one reader serves both. It counts only when `latest.sig` equals HMAC-SHA256(key, latest.json), and only with a `-test<n>` tag.
- The connection is plain HTTP (the server has no certificate). So: the folder's name can be seen by someone on the path, who could then
  download the zips (our source, unreleased); they cannot make a game install anything, because that needs the key, which is never sent. The
  zip is checked against the SHA-256 in the signed file before it is unpacked, as GitHub's zips are.

## Server

`server/relay/files.go`: the relay's status port also answers `GET /t/<folder>/<name>` from the folder given with `-files` (default off). No
listing, no writing, names of letters, digits, `.`, `-`, `_` only, four downloads at a time (others get 503), 30 minutes per download.
Go tests: `files_test.go`. The unit file starts the relay with `-files /opt/riders-test`.

## Publishing (the maintainer's PC)

1. Once: `python tools/publish_test_build.py --new-key <key file outside git>`; give testers that file's line as `testchannel.txt`.
2. Make the zips: `python tools/make_release.py --version v0.16.11-test1 --flavor pc` (and `linux`, `mac`).
3. `python tools/publish_test_build.py --key <key file> --tag v0.16.11-test1 --notes "what to try" <zips> --ssh <user>@<server> --ssh-key <file>`:
   copies the zips, then `latest.json` and `latest.sig`, and removes older test zips on the server.

## Checks done (PC, 2027-01-01)

- Version order, key file reading, SHA-256 / HMAC against Python's: a small program over update_core.h, all equal.
- A local relay with `-files` and a dummy zip: without a key file GitHub's release is found as before; with it the test build is found and
  its zip downloaded with the right checksum; a changed `latest.json`, a wrong key and a stopped server each fall back to GitHub's release.
- The game and the Windows launcher compile. Not done: a real install updating itself, Linux and Mac runs, the live server.
