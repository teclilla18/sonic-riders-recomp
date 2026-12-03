# Android, no PC needed (beta)

[Join the public Race Room chat](https://teclilla18.github.io/sonic-riders-recomp/race-room.html#race-public-title) to find other players, then follow the [online play guide](MULTIPLAYER.md) to join their race.

Install **Riders Rebuilt** on an Android phone without a computer. The phone builds the game itself from your
own disc image. This is a beta: it has been tested on a Galaxy S23 Ultra so far.

## What you need

- A **64-bit** Android phone with **Vulkan 1.1** (most phones from 2019 on), Android 11 or newer.
- About **2 GB** of free space (the disc image is copied into the app).
- Your own **Sonic Riders (USA)** disc image (`GXEE8P`, a full `.iso`) on the phone.

## Install

1. Download [`RidersRebuilt-Android-NoPC-64bit-v0.12.0.zip`](https://github.com/teclilla18/sonic-riders-recomp/releases/download/v0.12.0/RidersRebuilt-Android-NoPC-64bit-v0.12.0.zip)
   and open it. Inside is the app (`.apk`) and its source code (`-source.zip`, you don't need it to play).
2. Tap the `.apk` and allow the install (Android asks once to allow installs from your browser or file app).
3. Open **Riders Rebuilt**, tap **Choose an ISO** and pick your disc image. The app checks that it is the right game.
4. Tap **Build game**. Keep the app open: the phone builds the game in about **5 minutes**.
5. Tap **PLAY**.

## Updating

Install the new `.apk` over the old one. Your disc image, saves, settings and mods stay. If the update
changes the game, the app shows **Prepare this version**: tap **Build update** (a few minutes) before you play.

## If something goes wrong

- **The build stopped** (the app was closed or the phone ran out of battery): open the app again: it shows
  **Continue installation**; tap **Continue**. Your disc image is kept.
- **"Not enough space"**: free up space and try again.
- **"Requires a 64-bit ARM device" / "Vulkan 1.1"**: the 64-bit standalone app needs both. The [v0.10.2 assets](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.10.2) also include a 32-bit test build. Some PowerVR phones freeze when a stage loads ([#45](https://github.com/teclilla18/sonic-riders-recomp/issues/45)).
- Anything else: in the app, copy the **diagnostic report** and paste it into a
  [bug report](https://github.com/teclilla18/sonic-riders-recomp/issues/new/choose).

## Playing online

In the game, open **Settings → Online → Open Online**. Use the same version on every device in the room. The v0.12.0 No-PC build can play with other v0.12.0 devices. For v0.12.1 crossplay, use the PC-assisted Android setup.
See the [online play guide](MULTIPLAYER.md) for room codes, open rooms, and crossplay.
The [older v0.10.2 downloads](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.10.2) are still available for players who need that build.
