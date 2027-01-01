# Code map

Build/run commands: [notes/build-and-test.md](notes/build-and-test.md) "Quick commands". Doc index: [REFERENCE.md](REFERENCE.md).

Where things live, so a change starts with `grep -n '<name>' <file>` instead of reading whole files. Names are
functions or macros (line numbers drift). Sizes are approximate line counts.

## Runtime core (`runtime/src/`)

| Topic | File | Look for |
|---|---|---|
| Boot, threads, main loop | main.c (150) | `main` |
| Guest memory, address helpers | runtime.h, `runtime/include/ppc.h` | `ld32`, `mem_phys` |
| Game addresses (modes, players, gear table) | game_addrs.h | `GAME_*` |
| Frame pacing, 30/60/Auto, RAM hash/dump tools | frame_pacing.c (490) | `ram_hash`, `set_steps`, `pacing_hand_over` (30 fps mode off as an online session starts), `SR_RAMDUMPAT` |
| Thread scheduler (guest threads) | sched.c (620) | |
| GX FIFO parse, draw decode | gx_fifo.c (760), gx_render.c (870) | `decode_vertex`, `gx_draw` |
| Textures | gx_texture.c (410) | `gx_texture_get` |
| Shader keys | gx_shader_key.c | |
| Audio (AX / DSP) | ax.c (470), dsp.c (440), audio_out.c | |
| Disc / DVD | di.c, disc.c | |
| Memory card, RTC | exi.c (430) | |
| Controllers into the game | si.c; scripted input input_script.c (`SR_INPUT`) | |
| Settings file | settings.c / settings.h | `g_settings`, `settings_apply` |
| Auto spin (#23, Gameplay option) | auto_spin.c, hooks in si.c `get_pad` and netplay.c `net_frame` / `netplay_latch` | `auto_spin_pad`, `spinning_racer` |
| Turbulence with Y (option) | turb_button.c (`turb_button_gate`, `turb_button_prompt`), patches.txt 818616B8 / 8185CD20 / 8185F4A4; gx_turb_prompt.h + gx_render.c `charge_gauge_frame` (the Y button); settings.c `settings_turb_button` / `settings_fix_turb_button`; netplay.c WELCOME byte 7 bit 6 + `REC_TURB_BUTTON`; docs/notes/turbulence.md |
| One-tap grind (option) | one_tap_grind.c (`one_tap_grind_gate`, `one_tap_grind_reach`), patches.txt 818161B0 / 8187C820; settings.c `settings_one_tap_grind` (a mask of racers); netplay.c HELLO / WELCOME byte 80, recordings' ports word; docs/notes/one-tap-grind.md | |
| Computer racers (option Original / Hard / Expert) | cpu_racers.c (`k_skill`, `cpu_racer_step`, `cpu_racer_air`, `boost_ok`, `cpu_racer_route`, `cpu_racer_gear_pick`), last block of patches.txt; settings.c `settings_cpu_level` / `settings_fix_cpu_level`; the menu button: cpu_menu.c, gx_cpu_menu.h, patches 81938F50 / 81939384 / 819140F4; netplay.c HELLO bit 32, WELCOME byte 81 bits 3-4, recording word 12 bits 17-18; tools/test_cpu_racers.py |
| Hold to boost (Riders Rebuilt feature) | boost_hold.c, patches.txt 81896CC0; settings.c `settings_boost_hold` / `settings_fix_boost_hold`; netplay.c welcome + recording flag; menu.cpp "Riders Rebuilt features" | `boost_hold_tick`, `hold_speed`; Super spin fuel `lv_super_spin_turn` (game_levels.c, 818A78EC) |
| Settings menu (ImGui) | menu.cpp (760) | `tab_display`, `tab_controls`, `quit_row`, `close_menu`, `overlay_input`, `overlay_pointer`, `overlay_image` |
| Menu software rasterizer | menu_raster.cpp | |
| Mods | mods.c, mods_data.c, game_mods.c | |
| Telekinesis (Silver's Shoes: Power-type objects caught, held, thrown) | silver_tk.c, gx_render.c, char_slots.c; docs/notes/silver-telekinesis.md | `silver_tk_frame`, `silver_tk_update`, `silver_tk_reach`, `silver_tk_views`, `tk_outline`, `tk_held_draw`, `char_slots_telekinesis` |
| Running Shoes (every character: table, files, switch) | running_shoes.c/.h, shoes_gear.c, rr_run.c (run style), rr_anim.c (air style); docs/notes/running-shoes.md | `k_rs`, `rs_path`, `rs_enabled`, `rel_moves_linked`, `rs_racer_row`, `tab_running_shoes` |
| Import save | save_import.c (card logic; `save_import_boot`: saves/import at start, called by exi.c `exi_init`), menu.cpp `tab_saves`, launcher.cpp `import_save_section` (Play page, Switch installer), android `SaveImportActivity.java` | save_import.c header |
| Custom music | music.c (categories, picks, music.ini), music_convert.c (MP3/OGG/FLAC/WAV -> ADX), mods.c (music slots), menu.cpp `tab_music`, launcher.cpp `page_music`, android `MusicActivity.java` | docs/notes/music.md |
| Texture packs (Dolphin names, PNG/DDS, Switch 512 cap) | texpack.c, called from gx_texture.c on a cache miss | `texpack_load`, `load_dds`, `texpack_name` |
| Add texture pack (launcher + Switch installer) | launcher/launcher.cpp | `texpack_install`, `texpack_ui` |
| Asset Explorer (separate app: takes a disc image apart) | asset_explorer/core (disc.cpp ISO / RVZ / WIA, formats.cpp, ninja.cpp + glb.cpp models, data.cpp tables, movie.cpp, extract.cpp plan + index), app/main_win.cpp, app/cli.cpp (tests); tools/build_asset_explorer.py | docs/notes/disc-formats.md, docs/ASSET-EXPLORER.md; `AE_*` variables in main_win.cpp |
| Add Silver and Blaze (launcher; from the player's own Zero Gravity disc) | launcher/launcher.cpp `zg_ui`, `zg_start`; setup/add_characters.ps1; tools/zg_build_characters.py; tools/zg_templates/ | docs/notes/custom-characters.md "Launcher: Add Silver and Blaze"; `SR_LAUNCHER_ZG` |
| Gear Lv. 4 / 5 (999 rings, Super Sonic) | game_levels.c, config/GXEE8P/patches.txt, frame_pacing.c | `lv_racer_update`, `lv_racer_reset`, `lv_race_reset`, `lv_super_air_cap`, `lv_super_player_update`, `lv_racers_frame`, `lv_hud_cell`, `lv_texture_decoded` |
| Chaos Emerald balance: 25-ring boost, 60-ring start, Limit Break and its four parts | super_tuning.h (numbers, `super_boost_cost_rings`, `super_*_tune`), settings.c (`settings_super_opts`, `settings_limit_break`, `SUPER_OPT_*` in settings.h), game_levels.c (`racer_uses_super_tuning`, `write_level`, `lv_starting_fuel`), boost_hold.c, netplay.c (WELCOME byte 7, `rec_super_opts`), menu.cpp (`limit_break_parts`), launcher.cpp (`page_game`) | tests: `tests/test_game_levels.c`, `tools/test_emerald_boost.py` (offline cases; `--online` = two self-driving copies in a room) |
| Local split-screen edge HUD | gx_render.c `local_hud_frame` (`hud_viewport`, `hud_owner`, `hud_join`) | `SR_LOCALHUDLOG`; tests/test_gameplay_hud.py |
| Online / lockstep | netplay.c (600) | `SR_NET` |
| Online state sync (research prototype) | statesync.inc (in netplay.c: `ss_step` from `netplay_latch`, `ss_handle` from `net_handle`; finish `ss_lap_gate` / `ss_finish_tick` / `ss_places`; back to lockstep `ss_hold` / `ss_resume`; bumps `ss_bump` / `ss_bump_tick`; item boxes and rings `ss_pick_gate` / `ss_pick_force`; data `ss_send_racer`; rooms of 3-8: `ss_flush` -> `send_seats` in netplay.c, a seat leaving `ss_watch` / `ss_seat_gone`, the host leaving `ss_host_gone`, the return `ss_resume`; end-of-race screens with player 1 gone: netplay.c `end_lead` / `native_end_menu` / `online_rules`), tools/test_state_sync.py, docs/notes/state-sync.md | `SR_SS`, `SR_SS_EXTRAP`, `SR_SS_CLOCK`, `SR_SS_SHOT`, `SR_SS_FINISH`, `SR_AUTO_LASTLAP` |
| Online LAN lobby / pre-game screen | lan_lobby.c, online_boot.c, menu.cpp | `lan_lobby_poll`, `online_boot_wait`, `lobby_window`, `loading_screen` |
| Deterministic DVD read-ahead | disc_cache.c, di.c | `disc_read_cached`, `dma_from_disc` |
| Online lobby (launcher) | launcher/lobby.cpp (protocol), launcher.cpp `page_online`, `online_poll` | `SR_NET_NAME`, `SR_NET_PEER` |
| Online own view (full-screen split view) | gx_render.c `ownview_frame` (`ov_viewport`, `ov_bbox`) | `SR_OWNVIEW`, `SR_OVLOG`, `SR_VIEW` |
| Online racer visibility / Player Entry models | patches.txt scene 8180ED78, solo reference 8180F738, preview 81941020; gx_fifo.c and gx_render.c | docs/notes/online-beta.md, docs/notes/ultrawide-fov.md |
| Four-player online solo HUD | patches.txt HUD registration; netplay.c `online_hud_register`, `online_hud_begin`; gx_render.c `solo_camera_frame` | `SR_HUDTRACE`, tools/test_online_room.py --mixed --finish |
| Perf test | perftest.c | `SCENE_KEY` |

## Platforms (`runtime/src/platform/`)

| Topic | File | Look for |
|---|---|---|
| PC + Android input (SDL pads, keyboard, triggers) | host/input_sdl.c (260) | `stick8`, `trigger`, `read_gamepad`, `input_pump` |
| Windows display and city skies | host/graphics/pc_display.cpp, host/pc_display.h, host/render_gl.c, texpack.c, tools/pc_display_probe.cpp | Optional DXGI presenter, NVAPI pacing, HDR output and local sky files. See [setup](notes/remaster-look.md). |
| PC picture comparisons | tools/compare_pc_picture.py, tools/compare_pc_motion.py, tests/test_pc_motion.py | Compare matched offline captures and track moving details. See [motion checks](notes/remaster-look.md#compare-consecutive-frames). |
| PC temporal rendering | host/render_gl.c, host/pc_graphics.h, host/graphics/{pc_graphics.cpp,ray_query.inl,contact.comp} | Frame matching, GL history, optional Windows Vulkan interop, DLSS, FSR 3.1 and ray queries. See [build and tests](notes/remaster-look.md). |
| PC renderer (GL) | host/render_gl.c | `efb_config`/`rescale_copies` (resolution, MSAA), `post_process` (bloom, grading), `fsr_present` (FSR 1 EASU + RCAS at present; shaders in host/fsr1_gl.h, AMD MIT), `sync_fullscreen` (also the background-controller hint), `execute`; frame rate presets: `ip_round`, `ip_match` (in-between pictures), menu.cpp `pc_frame_rate`, launcher `fps_selector` |
| PC/Android platform glue | host/platform_host.c | |
| Android renderer (Vulkan) | android/render_vk.c (1720) | `vk_setup`, `execute`, `spec_bits` (specialized shaders), `pipe_get`, `pcache_save`, `draw_overlay_and_touch`, `picture_rect`, `shot_request`, `pump`, `render_thread` |
| Android shutdown / owned exit handlers | shutdown.c; android/render_vk.c | `rt_atexit`, `rt_exit`, `renderer_shutdown`, `prewarm_stop`; SDL audio close in host/audio_sdl.c |
| Android touch controls | android/touch_android.c (660) | `layout` (positions), `code_make` / `code_read` (shared layouts), `edit_drag`, `touch_layout_*` (menu.cpp Controls page, `touch_bar`), `stick_home`, `stick_value` (dead zones), `game_in_race`, `touch_event`, `touch_apply`, `touch_shapes` |
| iOS glue | ios/ios_scene.m (35); tools/ios_build.py, tools/ios_run.py | `ios_attach_window` (UIScene, iOS 27); Xcode project, Info.plist, `flatten_png` (icon); devices/install/run/pull |
| iOS player setup / release | tools/setup_mac.py; tools/make_release.py (`--flavor ios`, `IOS_COMMAND`, `readme_ios`) | 7-step Mac setup; `ios_build.find_team` (cert, else Xcode account), unsigned .ipa; main.c `ios_message` (disc missing / incomplete) |
| Mac launcher (iOS builder) | launcher/mac/SonicRidersLauncher.swift, launcher/mac/START_HERE.html; tools/build_mac_launcher.py; make_release.py `build_mac_launcher` | pages `ReadyPage` (`Model.recheck`), `BuildPage` (`Model.build`, `Model.line` progress), `InstallPage`, `RenewPage`; `findRoot`/`originalURL` (translocation); icon: ios_build.py `square_png`, `flatten_png`, `make_icon`; setup_mac.py `prepare_icon` |
| Touch control drawing (shader) | `runtime/shaders/vk_touch.frag` | `icon()` (per-button strokes) |
| Android Java activity | `android/java/net/srnative/sonicriders/SonicRidersActivity.java` | `onCreate` (crash report before SDL starts) |
| Android crash report (next launch) | `android/java/.../CrashReport.java` | `collect` (exit record + crash.txt + log → Download/SonicRiders), `show`, `share` |
| Native crash handler (Android, Linux) | host/platform_host.c | `crash_signal` (crash.txt, logcat, log), `crash_install` |
| Android manifest template | `android/AndroidManifest.xml.in` | `@ICON@` |
| Switch input | switch/input_hid.c | |
| Switch renderer (deko3d) | switch/render_deko.c (1100) | |
| Switch platform | switch/platform_switch.c | |

## Shaders (`runtime/shaders/`)

gx.vert / gx.frag / gx_common.glsl: the shared GX shader (CLAUDE.md GLSL rules apply). overlay.*: menu image.
gx_light.glsl: the lighting functions, pasted into gx.vert (`//@gx_light`) and, for PC only (PERPIXEL_LIGHT),
into gx.frag (per-pixel lighting); tools/embed_shaders.py `source()`.
vk_*.frag / vk_quad.vert: Vulkan helpers (copies, fills, touch controls).

## Build and tools (`tools/`, root)

Illustrated console booklets: `tools/console_guide_data.py` (player text),
`tools/make_console_guides.py` (`build`, `artwork`, shared Claude-style layout),
`tools/check_console_guides.py` (links, privacy, image and platform checks).
Outputs: `docs/install-switch{,2}.{html,md}`, `docs/index.{html,md}` and
`docs/images/installation/`. Evidence and picture provenance: `docs/guide-verification.md`.

| Topic | File |
|---|---|
| Build file generator (all targets) | configure.py (`--target host/switch/android`, `--icon`) |
| Android APK steps (no Gradle), icon into resources | tools/android_build.py (`step_apk`, `add_apk`) |
| Android app icon | tools/android_icon.py |
| Phone test runs over adb | tools/android_run.py |
| Local Switch2 USB/FTP deployment | tools/switch2_deploy.py (`backup`, `probe`, `deploy`); tools/switch2_wpd.cpp (`Wpd`); tools/build_switch2_wpd.ps1 |
| Program icons (default `setup/icon.png`; PC .ico made in configure.py `default_pc_icon`) | configure.py, tools/android_icon.py, tools/make_icon.py (.ico/.png writers) |
| Touch pictures into a header | tools/embed_icons.py (`decode_png`) |
| Recompiler | tools/recomp/gcrecomp.py, ppc2c.py |
| Game-data guard | tools/check_no_game_data.py (`OWN_ART`) |
| Setup (Windows) | setup/setup.ps1, setup/toolchain.json |
| Windows installer layout/DPI/completion | launcher/installer_layout.h; launcher/launcher.cpp | `draw_ui`, `wndproc`, `install_progress`, `installer_output_folder`; tools/test_installer_ui.py |
| Setup build folder kept between updates (sync changed files, skip dtk) | tools/build_workdir.py (`sync`, `dtk`); used by setup.ps1 and tools/setup_linux.py; folder `<tools>/build` |
| Perf test compare | tools/perf_test.py |
| Game config | config/GXEE8P/hle.txt, patches.txt |
