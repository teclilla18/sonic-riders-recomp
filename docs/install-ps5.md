# Installing Sonic Riders on a PlayStation 5

[← Back to the install guide](INSTALL.md)

The PS5 version is built on your PC from your own disc image, like every other version, and copied to the console
by hand or over your home network. It runs as a homebrew title (`PPSA99280`) through ShadowMountPlus, with the
game's own Vulkan renderer on the console's GPU (Mihawk-99's RADV port, PS5_Vulkan). Nothing from the game is
downloaded or shipped.

## What you need

**The PS5**: jailbroken (kstuff or etaHEN; tested on firmware 10.20 with kstuff), running **ShadowMountPlus**, which
lists the folders in `/data/homebrew` on the home screen. To send the game from the PC you also need an **FTP
server** on it (ftpsrv, port 2121); to watch the game's log, **klogsrv**.

**The PC**: 64-bit Windows 10 or 11, internet, and about 8 GB free the first time. No Linux, WSL or Visual Studio:
the installer downloads its tools (checked by SHA-256) as the other installers do. A Linux PC works too (below).

**Your disc image**: Sonic Riders (USA), GXEE8P, revision 0: a clean full .iso, or Dolphin's .rvz / .wia.

## Install with the Windows installer

1. Download the PS5 setup ZIP (`SonicRiders-PS5-Setup-…zip`) from the [releases](../../../releases) and extract the
   whole ZIP (right-click > Extract All) to a folder you'll keep, for example `C:\SonicRidersPS5`. Don't run it
   from inside the ZIP.
2. Double-click **Install Sonic Riders (PS5).exe** (if Windows warns: More info > Run anyway). Its page has the
   same steps as the Switch 2 installer's:
   - **1. Your disc image**: Select disc...
   - **2. Output folder**: where the game's `PPSA99280` folder goes, laid out as on the console. The default is
     `build\ps5\data\homebrew` in the installer's folder; **Choose folder...** picks another (a USB drive, say).
   - **3. Send to your PS5 (optional)**: tick **Also send it to my PS5 over the network** to install it on the
     console as well: pick it in the list (**Find** looks for consoles running an FTP server on port 2121) or type
     its IP address. Leave it unticked to only build. It then asks the console whether your disc image is already
     there: if it is, only the game is sent (**Send the disc image again** replaces the console's copy, say a
     damaged one); if not, the disc image goes too (1.4 GB, once).
   - **4. Shader compiler license**: tick it. The PS5 graphics shaders are compiled with the Android NDK's shader
     compiler, as the Switch 2 version's are (a 1 GB download, shared with the Switch 2 and Android builds).
     **PS5 build kit** says where the game-independent PS5 parts come from (next section).

   Then press **BUILD AND INSTALL**. The first build takes 10 to 40 minutes; updates rebuild only what changed.
3. If you sent it, start **Sonic Riders** from the PS5's home screen. Otherwise copy the `PPSA99280` folder from
   the output folder to `/data/homebrew/` on the PS5 first (with your disc image in it as `SonicRiders.iso`: it is
   linked in for you when the disc image is on the same drive as the output folder). Copy the whole folder: the Running
   Gear files, boost effects and achievement pictures in it are read from there.

The same setup in a command window:

```bat
"Install Sonic Riders (PS5) - command line.bat" -Iso "D:\Games\Sonic Riders (USA).iso" -AcceptAndroidSdkLicense [-Out "E:\"] [-Ps5Ip 192.168.1.20 [-Ps5ReuploadIso]] [-Ps5BuildKit sonicriders-ps5-buildkit-….zip]
```

## The icon

The title's icon is the fan-made Sonic Riders icon the other versions use (`setup\icon.png`, by cedry2kio, credited in
the README). To use your own picture instead:

- **5. Icon (optional)** on the installer page: **Use my own picture**, then **Pick picture...** (remembered for
  later builds), or `-Icon <picture>` on the command line; or
- make it your default without choosing it each time: save it in the installer's folder as `setup\ps5-icon.png`.
  `.gitignore` keeps that file out of the repository, so it stays yours.

Any picture works (PNG, JPEG, BMP, ICO): it is cropped to its middle square and scaled to the 512 x 512 PNG the PS5
shows. An update sends the new icon; if the home screen keeps the old one, the console has it cached until the title
is registered again.

## The PS5 build kit

Some PS5 parts only build on Linux: the PS5 payload SDK, the RADV graphics driver, PS5_Vulkan's signing tool and
`libc.prx`. They are the same for every player and hold nothing from the game, so they are built once into the
**PS5 build kit** (`sonicriders-ps5-buildkit-<id>.zip`, about 17 MB), and the PS5 setup ZIP includes it, in its
`build` folder: the installer finds it there, and you make nothing yourself. (A kit published with a release and
pinned in `setup\toolchain.json`, `"ps5"` > `"buildkit"`, is downloaded instead; **Use a file...** or
`-Ps5BuildKit` picks any other.)

Maintainers make a kit on Linux, or once in WSL (Ubuntu 24.04), when a pin changes, and put it in the release:

```bash
sudo bash ps5/tools/bootstrap.sh            # the PS5 tools (about 1 to 2 hours, once)
python3 ps5/tools/make_buildkit.py --zip    # build/sonicriders-ps5-buildkit-<id>.zip and its .sha256
python tools/make_release.py --version <version> --flavor ps5 --ps5-buildkit build/sonicriders-ps5-buildkit-<id>.zip
```

`buildkit.json` in the kit lists the pins it was made from (the payload SDK, PS5_Vulkan, PS5_Mesa, LLVM) and every
file's SHA-256; its `licenses` folder has their licences.

## Install on Linux

From the extracted release (or a clone of the repository), on Ubuntu 24.04:

```bash
sudo bash ps5/tools/bootstrap.sh                       # once: the PS5 tools (about 1 to 2 hours)
bash ps5/tools/build-ps5.sh /path/to/SonicRiders.iso    # dist/PPSA99280
python3 ps5/tools/upload.py 192.168.1.20 --iso /path/to/SonicRiders.iso
```

`bootstrap.sh` needs root for its Ubuntu packages but puts the PS5 tools in
`~/.local/share/SonicRidersSetup/ps5` of the user who ran `sudo` (`SR_PS5_DEPS` changes it), where
`build-ps5.sh` finds them. [ps5/README.md](../ps5/README.md) explains the port itself; [ps5/EASY-STEPS.md](../ps5/EASY-STEPS.md)
is a step-by-step for people who already have PS5_Vulkan set up for another port.

## Playing

- **Settings menu**: press the touch pad (resolution up to 4x, sharpening, bloom, colours, controls, online).
- **Controls**: the DualSense maps to the GameCube pad: Cross/Circle/Square/Triangle = A/B/X/Y, Options = START,
  L2/R2 = L/R, R1 = Z.
- **Online** (beta): Mode Select > Online. Names, room codes and addresses are typed with the PS5's own keyboard.
  Everyone in a room needs the same version.
- **Saves**: in the game's folder on the console, `/data/homebrew/PPSA99280/saves/card_a.raw` (the same memory card
  file the PC and Switch versions use), with `settings.ini` next to the game. Updates never touch them.

## Updating

Run the installer of the new version (same folder, or a new one): it rebuilds only what changed and, if you send
it, installs the new game; your saves, settings and disc image on the console stay.

## Troubleshooting

- **"No PS5 build kit"**: the setup ZIP's `build` folder should have `sonicriders-ps5-buildkit-*.zip`; extract the
  whole ZIP again, or pick a kit with **Use a file...**.
- **The game does not appear on the home screen**: ShadowMountPlus must be running (after a PS5 restart, load it again
  with your jailbreak). Check that `/data/homebrew/PPSA99280` has `eboot.bin` and `SonicRiders.iso`.
- **Sending fails**: the FTP server must be running on the PS5, on the same network as the PC (port 2121 unless you
  gave `ADDRESS:PORT`). The folder is ready either way: copy it by hand.
- **The game closes or stops**: load klogsrv and watch its log (`ps5/tools/klog.sh` on Linux); `ps5/tools/collect.py`
  fetches the game's own log files.
- The full setup log is `setup.log` in the installer's folder (no game data in it).

Never share `dist\PPSA99280`, the PS5-ready folder or your disc image: they hold the game.
