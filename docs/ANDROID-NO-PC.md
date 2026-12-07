# Android, no PC needed (beta)

[Join the public Race Room chat](https://teclilla18.github.io/sonic-riders-recomp/race-room.html#race-public-title) to find other players, then follow the [online play guide](MULTIPLAYER.md) to join their race.

Install **Sonic Riders** on an Android phone without a computer. The phone builds the game itself from your
own disc image. This is a beta: it has been tested on a Galaxy S23 Ultra so far.

## What you need

- A **64-bit** Android phone with **Vulkan 1.1** (most phones from 2019 on), Android 11 or newer.
- About **2 GB** of free space (the disc image is copied into the app).
- Your own **Sonic Riders (USA)** disc image (`GXEE8P`, a full `.iso`) on the phone.

## Install

1. Download [`RidersRebuilt-Android-NoPC-64bit-v0.12.1.zip`](https://github.com/teclilla18/sonic-riders-recomp/releases/download/v0.12.1/RidersRebuilt-Android-NoPC-64bit-v0.12.1.zip)
   (the v0.13.0 no-PC download was taken down for a bug fix and will be back soon)
   and open it. Inside is the app (`.apk`) and its source code (`-source.zip`, you don't need it to play).
2. Tap the `.apk` and allow the install (Android asks once to allow installs from your browser or file app).
3. Open **Sonic Riders**, tap **Choose an ISO** and pick your disc image. The app checks that it is the right game.
4. Tap **Build game**. Keep the app open: the phone builds the game in about **5 minutes**.
5. Tap **PLAY**.

## Updating

Install the new `.apk` over the old one. Your disc image, saves, settings and mods stay. If the update
changes the game, the app shows **Prepare this version**: tap **Build update** (a few minutes) before you play.

## Sonic's Shoes and Super Shadow (v0.13.0)

These are **built into v0.13.0**. There is no separate mod or file to install.

> ⚠️ **Not on no-PC yet:** the v0.13.0 no-PC download was taken down because Sonic's Shoes didn't show up in it.
> It will be released again with the fix. Windows, Switch and PC-assisted Android builds are not affected.

1. Make sure you have **v0.13.0**: install the v0.13.0 `.apk` over your old app, then tap **Build update**.
2. Start an **offline** race (Free Race, Time Attack or Story). Online races don't have them yet.
3. **Sonic's Shoes:** pick **Sonic**, then scroll his gear list to **Sonic's Shoes**. Sonic waits in his start
   stance until GO, then press boost to sprint off. Hold **L** or **R** in a turn to drift.
4. **Super Shadow:** open **Settings → Gameplay** and turn on **Chaos Emerald gear in the Shop for 0
   rings**. Buy the Chaos Emerald in the Shop, then pick **Shadow** with it.

On Android the Shoes use the game's own boost glow. The extra aura models are on PC only.

## If something goes wrong

- **The build stopped** (the app was closed or the phone ran out of battery): open the app again: it shows
  **Continue installation**; tap **Continue**. Your disc image is kept.
- **"Not enough space"**: free up space and try again.
- **"Requires a 64-bit ARM device" / "Vulkan 1.1"**: the 64-bit standalone app needs both. The [v0.10.2 assets](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.10.2) also include a 32-bit test build. Some PowerVR phones freeze when a stage loads ([#45](https://github.com/teclilla18/sonic-riders-recomp/issues/45)).
- Anything else: in the app, copy the **diagnostic report** and paste it into a
  [bug report](https://github.com/teclilla18/sonic-riders-recomp/issues/new/choose).

## Playing online

In the game, open **Settings → Online → Open Online**. Use the same version on every device in the room. Until the fixed v0.13.0 no-PC download is out, the no-PC app is on v0.12.1, so race with v0.12.1 players.
See the [online play guide](MULTIPLAYER.md) for room codes, open rooms, and crossplay.
The [older v0.10.2 downloads](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.10.2) are still available for players who need that build.
