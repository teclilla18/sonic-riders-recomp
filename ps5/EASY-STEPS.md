# Sonic Riders on PS5: the easy steps

Nothing here has run on a real PS5 yet: expect the first try to need a fix or two. When something stops, send
the last screen of the build, or `klog/latest.txt` and the logs `python3 ps5/tools/collect.py` fetches.

## 1. The PC (once)

If you build the Brawl Recompiled PS5 port, you already have almost everything.

1. **WSL Ubuntu** with LLVM 22 first on `PATH`, and `PS5_Vulkan`, `PS5_Mesa` and `PS5_PayloadSDK` side by side
   (your Brawl setup).
2. **This game's source, beside them, at the version the kit is made for:**

   ```sh
   cd ~
   git clone https://github.com/teclilla18/sonic-riders-recomp
   cd sonic-riders-recomp
   ```

   Your folders should now be:

   ```text
   ~/PS5_Vulkan/  ~/PS5_Mesa/  ~/PS5_PayloadSDK/  ~/sonic-riders-recomp/ (with ps5/ in it)
   ```

   If yours live elsewhere, set `PS5_VULKAN_DIR`, `PS5_MESA_DIR` and `PS5_PAYLOAD_SDK_FORK`.
3. **A shader compiler and FTP:** `sudo apt install glslang-tools lftp`.
4. **Check:** `bash ps5/tools/doctor.sh`, and fix what it lists until it says Ready.
   To reuse the Brawl port's SDK instead of installing it again:
   `export PS5_PAYLOAD_SDK=~/BrawlRecompiled/.deps/native/ps5-payload-sdk`.

## 2. Build (one command)

Your disc image must be the clean Sonic Riders (USA) `.iso` (the same one the PC setup accepts):

```sh
bash ps5/tools/build-ps5.sh /mnt/c/riders-discs/SonicRiders.iso
```

The first build translates the game and compiles all of it: allow a long while. Later builds redo only what
changed. At the end: `dist/PPSA99280/`.

## 3. Put it on the PS5

```sh
bash ps5/tools/upload.sh 192.168.1.20 --iso /mnt/c/riders-discs/SonicRiders.iso
```

This uploads the title folder and your disc image (once) to `/data/homebrew/PPSA99280/` with ftpsrv on port
2121, and sets `eboot.bin` and `libc.prx` to 777. Then start **Sonic Riders** from the home screen.

## 4. When something goes wrong

- Load klogsrv on the console as you do for Brawl, then `bash ps5/tools/klog.sh 192.168.1.20` before starting
  the game: it saves the console's log in `klog/` and shows the game's lines.
- `python3 ps5/tools/collect.py 192.168.1.20` fetches `sonicriders.log` (and the run before).
- After a crash: `bash ps5/tools/symbolize.sh` names the functions in the last backtrace.
