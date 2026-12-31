# Sonic Riders for PlayStation 5

**Just want to play? Follow [EASY-STEPS.md](EASY-STEPS.md).** The rest of this file is the detail.

A PS5 homebrew port of [teclilla18/sonic-riders-recomp](https://github.com/teclilla18/sonic-riders-recomp) (the
static recompilation of Sonic Riders, GameCube, USA), made with the same console stack as the Brawl Recompiled
PS5 port: Mesa's RADV on the PS5 (Mihawk's PS5_Vulkan), the PS5 payload SDK fork, kstuff and ShadowMountPlus.
The upstream project's own notes scoped this route (`docs/notes/ps4-ps5-research.md`): its Vulkan renderer,
`render_vk.c` (Android, iPhone/iPad, Switch 2), with a `VK_KHR_display` swapchain and the console's own pad,
sound and files.

**Status: never run on a console.** Checked without one, in a Linux sandbox with LLVM 22.1.8 and the SDK pin:

- every runtime source, `render_vk.c`, the console layer and Dear ImGui compile for the PS5 target
  (x86_64-sie-ps5, Zen 2), with the patch applied;
- the whole link runs with PS5_Vulkan's recipe: the import check (no call a title cannot import), the native
  tool's ELF conversion and the fake-SELF signing all pass, and the title folder is assembled. That run used a
  placeholder in place of RADV and stand-ins for the translated game, which are made from your disc on your PC.

## What is in the kit

| | |
| --- | --- |
| the shared runtime (`runtime/src`) | the console's changes are in the runtime itself, only behind `SR_PS5`: `render_vk.c` (the display surface, no SDL), `memory.c`, `log.c` (a log file; a fatal error shows a notification and closes the game cleanly), `menu.cpp` (no SDL, the Vulkan renderer's picture options, a PS5 Controls page), `inet.c`, `lan_lobby.c`, `netplay.c`, `relay.c` (FreeBSD sockets). |
| `src/` | the console's side: `platform_ps5.c` (paths, time, threads, guest memory in direct memory, the log), `input_ps5.c` (DualSense), `keyboard_ps5.c` (the system keyboard for online names), `net_ps5.c` (online sockets that never wait), `audio_ps5.c` (32 kHz to the console's 48 kHz), `c11threads.c` (C11 threads: the SDK has FreeBSD's header and no module a title loads has the functions; Mesa's archive has its own, with other constants, so `sr_ps5_threads.h` renames the runtime's calls to these), `paths.c` (relative paths start in the title folder), and the console layer from the Brawl kit (VENDORED.md) |
| `tools/` | `build-ps5.sh` (one command), `doctor.sh`, `setup-deps.sh`, `configure_ps5.py`, `link-title.sh`, `gen_vk_trampolines.py`, `upload.sh`, `saves.sh` (save backups), `klog.sh`, `collect.py`, `symbolize.sh` |
| `sce_sys/` | `param.json` (PPSA99280, "Sonic Riders") and a placeholder icon |

## Building

Players: the Windows installer (`SonicRiders-PS5-Setup-<version>.zip`, `setup\setup.ps1 -Target ps5`) builds on
Windows itself, with no Linux or WSL: llvm-mingw's clang for the PS5, the NDK's glslc, and the **PS5 build kit**, the
game-independent parts only Linux builds (the payload SDK, RADV, PS5_Vulkan's host tool and libc.prx), made once
with `python3 ps5/tools/make_buildkit.py --zip` and pinned in `setup/toolchain.json`. That build is
`build_ps5.py --kit`: `cc_init_array.py` and `link_title.py` are the Python of
`cc-init-array.sh` and `link-title.sh`, and `upload.py` sends over FTP without lftp.
[docs/install-ps5.md](../docs/install-ps5.md) is the guide.

On a fresh Ubuntu 24.04 (WSL or a PC), `sudo bash ps5/tools/bootstrap.sh` installs everything once: LLVM 22 from
apt.llvm.org, the LLVM/SPIR-V translator, Mihawk's PS5_PayloadSDK, PS5_Vulkan and PS5_Mesa at their pins (in
`~/.local/share/SonicRidersSetup/ps5`), the payload SDK and RADV's release archive; `build-ps5.sh` reads the
`env.sh` it writes. With the Brawl port's setup instead: `PS5_Vulkan` (its RADV release build), `PS5_Mesa` and
`PS5_PayloadSDK` beside this repository, LLVM 22 first on `PATH`, ninja, python3, and `glslc` or
`glslang-tools`. `bash ps5/tools/doctor.sh` checks all of it.

```sh
bash ps5/tools/build-ps5.sh /path/to/SonicRiders.iso [--jobs N] [--native-tls]
```

What it does (`tools/build_ps5.py`):

1. Installs the SDK pin (`setup-deps.sh`; or set `PS5_PAYLOAD_SDK` to an installed one, such as the Brawl port's).
2. Copies the build's inputs into the work folder (`~/sonicriders-ps5`, or `--work`), only what changed, with the
   repository's own `tools/build_workdir.py`.
3. Checks your disc (game ID GXEE8P, revision 0, the Redump dump's SHA-1), then runs the Linux setup's own steps:
   extract `main.dol` and `_Main.rel`, decomp-toolkit's analysis, and the translation to C
   (`tools/recomp/gcrecomp.py`). decomp-toolkit and Dear ImGui are the Linux setup's pinned downloads, checked by
   SHA-256 and kept in `~/.local/share/SonicRidersSetup/tools`.
4. Writes `build/ps5/build.ninja` (`configure_ps5.py`) and builds: the SPIR-V shaders, the RADV entry points the
   renderer calls (`gen_vk_trampolines.py`), every source with the SDK's `prospero-clang` for Zen 2, then the link,
   the signing and the title folder (`link-title.sh`) in `dist/PPSA99280/`.

The work folder and `dist/` hold game code translated from your disc. They stay on your machine: never share them.

## Playing

`ps5/tools/upload.sh <PS5 IP> --iso <your .iso>` puts `dist/PPSA99280/` and the disc image in
`/data/homebrew/PPSA99280/` (ftpsrv, port 2121), with the optional files of `tools/extra_files.py` (Running Shoes, effects, achievement pictures)
when this folder has them. Or by hand: copy the folder there, those files and the disc image (as `SonicRiders.iso`) into it, and set `eboot.bin` and `sce_module/libc.prx` to 777 (otherwise CE-107750-0).

- **Controls**: Cross / Circle / Square / Triangle = A / B / X / Y, Options = START, L2 / R2 = L / R (analog,
  a full press clicks), R1 = Z, sticks and D-pad as on a GameCube. The PC build's PlayStation layout.
- **Settings menu**: click the touch pad (player 1). L1 / R1 change its tabs.
- **More players**: each signed-in user's controller is the next player, up to 4.
- **The title folder** holds the saves (`saves/card_a.raw`), `settings.ini`, the logs (`sonicriders.log`,
  `sonicriders.prev.log`) and the pipeline cache. `env.txt` there takes the runtime's debug switches as
  `KEY=VALUE` lines (`SR_WATCHDOG`, `SR_LOGSYNC`, ... in upstream's NOTES.md). `card_a.raw` is the same file the
  PC, Linux and Switch versions keep in their `saves/`, so a card moves between them.
  `bash ps5/tools/saves.sh backup <IP>` copies the card and settings to `~/sonicriders-ps5/save-backups/<date>/`;
  `saves.sh restore <folder or card_a.raw> <IP>` puts one back (game closed; it backs up what it replaces first).
- **Picture** (Display tab): resolution 1x to 4x (3x and 4x are PS5-only: the Vulkan renderer's frame buffer is
  allocated at 4x here, at 2x on phones and the Switch), FSR 1 sharpening, bloom and the colour presets. These
  are what upstream's Vulkan renderer (`render_vk.c`, shared with Android, iPhone and Switch 2) does; the PC's
  OpenGL renderer has more (MSAA, ambient occlusion, character lighting, texture filtering, TAA and the visual
  pack: Remaster look, wet streets, neon nights, light bounce, rain), which upstream has not ported to Vulkan.
- **Online** (Mode Select > Online, as on every platform): names and the lobby's text rows open the PS5's own
  keyboard (`src/keyboard_ps5.c`, the IME dialog, loaded when first needed; if it cannot open, the log says why
  and `online_name=` in settings.ini still works). The relay token's random bytes come from the platform's
  `arc4random_buf`. The online code's socket reads and sends go through `src/net_ps5.c`, which adds
  `MSG_DONTWAIT` (the console's sockets still waited after upstream's `fcntl(O_NONBLOCK)`, freezing the first
  lobby poll) and logs the first call of each kind, errors and slow calls as `[ps5] net:`. Name lookup is the kit's own too: the platform layer's `getaddrinfo`
  always fails, even for a numeric address like the relay's, so `tools/link-title.sh` binds it to
  `net_ps5.c`'s (numbers as they are; names through the console's resolver, or DNS queries of its own). Players on other versions of the game cannot join: online needs the same online
  version (this kit: 86, v0.16.8 and v0.16.9).

Not available on the PS5 build: opening web pages, leaderboard uploads (HTTPS), the custom sky panoramas.

## When something goes wrong

- **The console's log** is klog: load klogsrv as for Brawl, then `bash ps5/tools/klog.sh <IP>`. The game's lines
  start with `[Sonic Riders]`. `python3 ps5/tools/collect.py <IP>` fetches the game's own log files.
- **A crash or abort** prints a backtrace; `bash ps5/tools/symbolize.sh` names its functions (from
  `build/ps5-last-game.elf`, which the link keeps).
- **A fatal error** (no disc image, a renderer failure) shows a notification and closes the game; the message is
  in both logs.
- **"imports that no module a title loads exports"** at the link: a new libc call in upstream's code. It needs
  an `SR_PS5` guard or a `ps5dl_` shim (`src/shims.c`).

## Performance notes

The game is translated ahead of time; there is no interpreter (Brawl's PS5 bottleneck was its interpreter running
REX's changed code). On the Switch the limits were the CPU (game and GX threads) and, in some stages, the GPU,
both far weaker than the PS5's. The open question is thread-locals: the SDK compiles them as emulated TLS (a call
per access), and the scheduler uses a few. `--native-tls` builds them as the CPU's own; try it once the default
build runs.

## Credits

- sonic-riders-recomp by teclilla18 (MPL-2.0), and the projects it credits.
- PS5_Vulkan, PS5_Mesa, PS5_PayloadSDK and the PS5 Vulkan Template by Mihawk; PS5_Dusklight by griches.
- The ps5-payload-dev SDK by John Törnblom. Mesa/RADV. Dear ImGui. decomp-toolkit by Luke Street.
