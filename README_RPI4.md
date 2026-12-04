# Sonic Riders Recomp — Raspberry Pi 4 (V3DV Vulkan 1.3 + Cortex-A72)

Performance-focused Linux Vulkan (`V3DV`) and ARM64 (`Cortex-A72`) optimization fork/patch for **Raspberry Pi 4B** built on top of [teclilla18/sonic-riders-recomp](https://github.com/teclilla18/sonic-riders-recomp) (based on commit `57b9c8d`).

> **Legal Notice:** This repository/patch contains **source code changes only** — no recompiled binaries, disc images, ROMs, or game assets are included. You must supply your own legally obtained copy of *Sonic Riders* (GameCube, USA `GXEE8P` rev 0) to build locally.

## Key Optimizations
1. **Linux Vulkan 1.3 Backend (`--vulkan` / `SR_LINUX_VK`)**:
   - Direct fullscreen HDMI presentation via `VK_KHR_display` (ideal for RetroPie / EmulationStation without X11 or Wayland), plus windowed SDL (`VK_MODE_SDL`) and headless (`SR_VK_HEADLESS=1`) modes.
   - Tailored for the Broadcom **V3D 4.2** TBDR architecture: 64-px tile-aligned EFB, deferred `LOAD_OP_CLEAR`, `STORE_OP_DONT_CARE` for depth, `VK_COMPONENT_SWIZZLE_ONE` (eliminates extra RGB565 alpha-fill pass), texblit hoisting (`4 → 2` EFB passes/frame in races), and contiguous draw coalescing (`~4,873 → ~295 vkCmdDrawIndexed/frame`).
2. **V3D 4.2 Specialized SPIR-V Shaders (Zero Register Spills)**:
   - 7 Vertex Shader variants with aligned `uvec4` loads, CPU-precomputed FOV/projection, and runtime `GX_PTIDENTITY` detection.
   - 32+ specialized Fragment Shader variants (`no-fog`, `single-src`, `lin-fog`) using `mediump` (FP16) TEV math and CPU pre-unpacking — **93% of race draws** execute in `28–56` QPU instructions, 4 parallel threads, `0` spills, and `0` SFU stalls.
   - Persistent Vulkan pipeline cache (`1–3 ms` prewarm after the first run).
3. **ARM64 Cortex-A72 Tuning (`--rpi4`) & Linux CPU Pinning**:
   - `-mcpu=cortex-a72 -mtune=cortex-a72 -O3 -ffixed-x28 -DPPC_FIXED_X28 -DPPC_BASE_X28` (keeps the guest memory base in `x28`, while preserving `-ffp-contract=off`).
   - Dedicated Linux CPU affinity (`sched_setaffinity`): `Game (PPC) → CPU 2`, `Render/DSP → CPU 3`, `FIFO/IO → CPU 1`, `Watchdog/OS → CPU 0` (set `SR_NOPIN=1` to disable).

## Measured Performance (Raspberry Pi 4B 8GB, Mesa 26.2 V3DV)
- **Baseline OpenGL 3.3:** `~4.8 fps` (`200+ ms/frame`, 35 s shader compile stall)
- **With these optimizations (`arm=2100`, `v3d=750`, `core=750 MHz`):**
  - **720p (`1.5x` internal):** `~31 fps` (`speed 59.95` = 99.9% full speed)
  - **480p (`1.0x` internal):** `~42 fps` (`speed 59.95` = 100% full speed)
  - **CPU (`game ms/step`):** `8.0–12.5 ms` median, `1–3 ms` pipeline prewarm, `26 MB` binary.

## Building on Raspberry Pi 4 (64-bit / aarch64)

### 1. Prerequisites (Debian / Raspberry Pi OS 64-bit)
```bash
sudo apt install git clang ninja-build python3 libsdl2-dev libvulkan-dev mesa-vulkan-drivers
```
You will also need:
- `glslc` (shaderc) for `aarch64`
- `dtk` (`decomp-toolkit` for `linux-aarch64`) to extract `main.dol` and `_Main.rel` from your disc image
- Dear ImGui `v1.92.9b` extracted to `build/ext/imgui-1.92.9b`

### 2. Clone (or apply patch)
If cloning this fork directly:
```bash
git clone <YOUR_FORK_URL>
cd sonic-riders-recomp
```
*(Or, if applying the standalone patch to upstream `teclilla18/sonic-riders-recomp` at commit `57b9c8d`: `git apply sonic-riders-rpi4-v3dv.patch`)*

### 3. Prepare Your Disc Image & Build
Place your Redump-verified *Sonic Riders* (USA `GXEE8P`) ISO at `baserom/SonicRiders_USA.iso` and extract `main.dol` and `_Main.rel` into `baserom/`. Then configure and build:

```bash
python3 configure.py \
  --target host \
  --toolchain linux \
  --vulkan \
  --rpi4 \
  --glslc /path/to/glslc \
  --imgui build/ext/imgui-1.92.9b

# Use -j3 on Pi 4 to avoid OOM/thermal spikes (~12 min full build)
ninja -j3
```

### 4. RetroPie / EmulationStation (`Ports`) Launcher Example
Create `Sonic Riders.sh` in your `RetroPie/roms/ports/` folder:
```bash
#!/bin/bash
cd /path/to/sonic-riders-recomp || exit 1
unset DISPLAY WAYLAND_DISPLAY
export SR_VK_WIDTH=1920
export SR_VK_HEIGHT=1080
./build/host-linux/sonicriders 2> last_run.log
clear
exit 0
```
- **Controllers & In-Game Menu:** Native SDL2 `GameController` support for up to 4 players. Hold **Select / Back** on Controller 1 (or press **F1** on a keyboard) to open the settings overlay — switch internal resolution live (`1x` / `1.25x` / `1.5x` / `2x`), lock **`30 fps (full speed)`** for flat frame pacing, adjust aspect ratio, and remap buttons. Press **Select + Start** anytime to cleanly exit back to EmulationStation / RetroPie.
- **Recommended Pi 4 Settings:** **`1.25x`** internal resolution (4:3, bilinear output to 1080p) with Sharpness (FSR 1.0) at **`0%`** offers the best balance of crispness and smooth gameplay on Raspberry Pi 4 (`EASU + RCAS` adds `~23 ms` on V3D 4.2, so keep FSR off).
- **Optional Overclock Tip (requires active cooling):** In `/boot/firmware/config.txt`, `arm_freq=2100`, `v3d_freq=750`, and `core_freq=750` (avoid raising `gpu_freq` so H.264 stays at stock clocks) yields +30–36% GPU throughput on V3D 4.2.
