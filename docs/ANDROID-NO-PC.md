# Android, no PC needed (beta)

[Join the public Race Room chat](https://teclilla18.github.io/sonic-riders-recomp/race-room.html#race-public-title) to find other players, then follow the [online play guide](MULTIPLAYER.md) to join their race.

Install **Sonic Riders** on an Android phone without a computer. The phone builds the game itself from your
own disc image. This is a beta: it has been tested on a Galaxy S23 Ultra so far.

## What you need

- An Android 11 or newer phone with **Vulkan 1.1** and the APK for your device's ARM architecture.
- About **2 GB** of free space. If the file provider cannot seek in a compressed image, setup also needs room for a temporary copy of that image.
- Your own clean **Sonic Riders (USA)** GameCube disc image (`GXEE8P`, revision 0) on the phone. Builds with **Choose disc image** accept ISO, RVZ and WIA. Use a lossless image with Dolphin's **Remove Junk Data** option off.

## Install

1. Download [`RidersRebuilt-Android-NoPC-64bit-v0.16.10.zip`](https://github.com/teclilla18/sonic-riders-recomp/releases/download/v0.16.10/RidersRebuilt-Android-NoPC-64bit-v0.16.10.zip)
   (older 32-bit phones: [`RidersRebuilt-Android-NoPC-32bit-v0.16.10.zip`](https://github.com/teclilla18/sonic-riders-recomp/releases/download/v0.16.10/RidersRebuilt-Android-NoPC-32bit-v0.16.10.zip))
   and open it. Inside is the app (`.apk`) and its source code (`-source.zip`, you don't need it to play).
2. Tap the `.apk` and allow the install (Android asks once to allow installs from your browser or file app).
3. Open **Sonic Riders** and tap **Choose disc image**. Select your own Sonic Riders USA revision 0 ISO, RVZ or WIA. If your app shows **Choose an ISO** (v0.13.5 or earlier), select an ISO.
4. Tap **Build game**. Keep the app open: the phone builds the game in about **5 minutes**.
5. Tap **PLAY**.

## Updating

**By itself:** open the app on Wi-Fi. When a new version is out, it is downloaded and installed behind the logo screen
("Updating..." with a bar). The first time, your phone needs your OK once: tap **Allow**, turn the switch on, go back. Some
phones also ask for one tap (**Install** or **Update**) each time. Android then closes the app: **open it again**, it builds
the new version (a few minutes) and starts the game. Off: **Updates > Turn off**. On mobile data: **Updates > Look now**.

**By hand:**

Download the new zip and install its `.apk` over the old one. Your disc image, saves, settings and mods stay. If the update
changes the game, the app shows **Prepare this version**: tap **Build update** (a few minutes) before you play.

## If something goes wrong

- **Import stopped**: reopen the app and select the original disc image again. If import had already finished, tap **Continue** to build from the verified ISO.
- **"Not enough space"**: free up space and try again.
- **"Requires a 64-bit ARM device" / "Vulkan 1.1"**: the 64-bit standalone app needs both. On an older 32-bit phone, try the 32-bit zip from the same [v0.16.10 release](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.16.10). Some PowerVR phones freeze when a stage loads ([#45](https://github.com/teclilla18/sonic-riders-recomp/issues/45)).
- Anything else: in the app, copy the **diagnostic report** and paste it into a
  [bug report](https://github.com/teclilla18/sonic-riders-recomp/issues/new/choose).

## Silver and Blaze

The two added racers are built on your phone from your own *Sonic Riders: Zero Gravity* disc image (Wii, North
American version; ISO, WBFS, RVZ and other usual formats):

1. Open the app (the setup screen, before **PLAY**) and press **Add Silver and Blaze**.
2. Press **Choose disc image** and pick the file. Keep about 9 GB free: the space is given back when it is done.
3. Wait about a minute. The app says *Silver and Blaze are in*.

They are on the third row of Player Entry. You can do this at any time, also long after installing. Online they
can be picked in rooms where every player has them. Without the disc image everything else in the game works.

## Playing online

In the game, choose **Mode Select → Online**. Up to eight players can race in one room. Rooms of more than four
players are still a **beta**: bugs still exist. Everyone in the room needs **v0.16.10** (online version 88); the No-PC app, the PC-built Android app, PC, Linux / Steam Deck,
Mac, iPhone and iPad can all join the same rooms. The original Switch can play online again, in rooms of up to four players. Switch 2 is offline only.
See the [online play guide](MULTIPLAYER.md) for room codes, open rooms, and crossplay.
