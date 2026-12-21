# What the PS5 port takes from elsewhere

From the Brawl Recompiled PS5 kit, which took them from
[griches/PS5_Dusklight](https://github.com/griches/PS5_Dusklight) at `72d6885` and Mihawk's PS5 Vulkan Template
(MIT or Zlib, per PS5_Dusklight's LICENSING.md):

| Here | Changes |
| --- | --- |
| `src/platform.c`, `src/platform.h` (the console layer: klog, the pad, sound, the exit) | `platform_init` renamed `ps5_console_init` and `say` renamed `ps5_say` (the runtime has its own `platform_init`); `ps5_title_notify` declared |
| `src/shims.c` (libc names a title cannot import; exit, stat and abort wraps; memory log; operator new) | none |
| `tools/cc-init-array.sh` | none |
| `tools/mirror.py` | its first line |
| `tools/link-title.sh` | Sonic Riders' title folder; relative-path wraps; objects from a list file |
| `tools/symbolize.sh` | default paths |

Written for this port: `src/platform_ps5.c`, `src/input_ps5.c`, `src/audio_ps5.c`, `src/c11threads.c`,
`src/paths.c`, `src/startup.c` (after the Brawl kit's), `src/sr_ps5.h`, `src/sr_ps5_threads.h`, `src/keyboard_ps5.c`, `src/net_ps5.c`, `tools/saves.sh`, `tools/bootstrap.sh`, `tools/make_buildkit.py`, `tools/link_title.py`, `tools/cc_init_array.py`, `tools/apply_patch.py`, `tools/upload.py`, `tools/build_ps5.py`,
`tools/configure_ps5.py`, `tools/gen_vk_trampolines.py`, `tools/glslc-compat.sh`, `tools/doctor.sh`,
`tools/setup-deps.sh`, `tools/upload.sh`, `tools/klog.sh`, `tools/collect.py`, and the `SR_PS5` parts of the shared runtime (`runtime/src`).

Used at build time, not copied:

- [PS5_Vulkan](https://github.com/mihawk-99/PS5_Vulkan): the RADV release archive, the link recipe
  (`tools/radv-link.sh`), the CRT, `ps5-native-tool` and `libc.prx`.
- [PS5_Mesa](https://github.com/mihawk-99/PS5_Mesa): RADV, and the Vulkan headers it was built with.
- [PS5_PayloadSDK](https://github.com/mihawk-99/PS5_PayloadSDK) at `611893f`: the SDK and its platform layer.
- This repository's own tools: `tools/build_workdir.py`, `tools/setup_linux.py` (disc check, verified downloads of
  decomp-toolkit and Dear ImGui), `tools/extract_iso.py`, `tools/recomp/`, `tools/embed_shaders.py`,
  `tools/gen_shaders.py`.

A built title links GPL-3.0 code (PS5_Vulkan's recipe and the SDK's platform layer) with the runtime (MPL-2.0);
`tools/link-title.sh` puts the licences in the title folder. The title's icon is the repository's own fan-made `setup/icon.png` (by cedry2kio, credited in the README),
copied in as `sce_sys/icon0.png` by `tools/link-title.sh`.
