# Debug variables (SR_*) and recompiler switches (RECOMP_*)

**Reference.** Moved from docs/REFERENCE.md on 2026-11-03 (content unchanged). Index: [REFERENCE.md](../REFERENCE.md).

Android/iOS Vulkan compatibility: `SR_VK_FORCE_LEGACY=1` forces traditional render passes (ARM Mali GPUs use them by default since v0.10.2, #42; `SR_VK_FORCE_LEGACY=0` tries dynamic rendering there);
`SR_VK_NODUALSRC=1` tests single-source colour/separate alpha writes. Both are diagnostic only;
see [vulkan-legacy.md](vulkan-legacy.md) for path selection, cache handling and validation.

`SR_DETCLOCK=1` intentionally bypasses adaptive frame pacing for deterministic captures/replays.
Leave it off when measuring normal simulation speed or Auto; use `SR_FRAMERATE=1` for Auto.

Legend: **[confirmed]** = verified directly; **[likely]** = strong evidence, not proven; **[uncertain]** = guess / needs work.

## Debug variables (SR_*): full list

Set them in the environment on PC; on the Switch put `KEY=VALUE` lines in `env.txt` in the game's SD folder (lines up
to 8 KB). "PC" = desktop build only. Details: grep the variable in this file and in HISTORY.md.

**Running and capturing**
- `SR_MINIMIZED=1` (PC): window stays in the background. Use for every test run (the user may be using the PC).
- `SR_FPS=<0|45|61..360|-1>` (PC): picture rate with in-between pictures for this run (setting `pc_fps`,
  -1 = unlimited; 30/60 are `framerate`/0). Log: `[gl] in-between pictures: target, measured /s, draws paired`.
- `SR_SCALE=<1-4>` / `SR_MSAA=<1|2|4|8>` (PC): internal resolution and anti-aliasing for this run (settings
  `pc_scale` / `msaa`, F1 > Display); the log's `[gl] EFB` line shows what is in use.
- `SR_PC_PRESET=1..6` applies Original, Performance, Balanced, High, Ultra or Cinematic.
  `SR_PC_PRESET_AT=5150:1,5550:2,7650:0` changes presets at numbered game steps, with zero for undo.
  `SR_FPS_AT=5400:117,6100:120,6800:144,7500:180,8200:0` switches caps for a fixed offline timing run.
- `SR_QUALITY_LOG=1` prints measured GPU windows. `SR_QUALITY_LEVEL=0..3` forces a reduction during races
  only if allowed by `pc_adapt`, output scale and reconstruction mode. `SR_NO_PREWARM=1` skips PC picture
  shader preparation on startup. These tests check for presence except the numbered overrides.
- `SR_AUDIT=<file>` + `SR_AUDIT_AT=<picture>[,...]` (PC, offline race): at those shown pictures the game is held and the same frame is drawn again with every line of the file (`name key=value,...`; keys are settings.ini names of picture options, `preset=N`, `group<N>=<level>`, `neon_all`, `chr_view=1` = show the racer mask; the line `base` is applied before every other line), 40 times each, saved as `build/audit/<picture>_<name>.png` with `[audit] ... gpu ms` in the log. Start the run with `sun_rays=1,speed_blur=1,pc_effects=1` in settings.ini, or the frame holds no sun and speed data. Tools and how to read the result: `tools/picture_audit/`, docs/notes/picture-presets.md.
- `SR_NO_RACER_MASK=1` (PC): sun shadows and ambient occlusion also shade the racers, as before 2026-12-22. `SR_CHRLOG=1`: how many racer draws the mask holds.
- `SR_PHOTO_TEST=7601` takes a clean photo on that presented picture during an offline race and resumes.
- Windows defaults to `pc_sky=100` when the profile has no saved value. See [sky files](remaster-look.md).
- `SR_HDR_PROBE=1` with `SR_MINIMIZED` tests hidden FP16 presentation and logs peak and above-white sample counts at frames 600, 5451 and 7601. No monitor mode changes.
- `SR_DISPLAY_CHECK=1` with `SR_MINIMIZED` samples the optional display module at those frames. SDR writes raw RGBA8 to `build/display_<frame>.rgba` at window size. Requires a running DXGI presenter.
- `SR_PC_BALANCED=1` (PC) applies the Balanced 60 FPS preset at startup. Later overrides such as `SR_FPS` still apply.
- `SR_PACE_TRACE=1` (Windows) logs video clock lateness every 120 fields and separate work and frame-end times for game steps over 22 ms. The frame end includes any waits, checksums and other work done there.
- `SR_VI_COARSE=1` (Windows) tests the old video timer and polling without direct idle wake-ups. Unset to restore normal play.
- `SR_PRESENT_TIMES=1` (PC) logs host intervals in microseconds after race swaps. Exclude records marked `capture` from pacing measurements. Unset after use.
- `SR_TAA=<0-4>` (PC) selects off, native TAA, temporal upscale, DLSS or FSR 3.1, respectively.
  See [Windows module setup and tests](remaster-look.md) for the last two modes.
- `SR_TAALOG=1` logs motion pairing and geometry counts. `SR_MV_VIEW=1` shows motion as colour in the GL pass.
- `SR_NO_VK=1` (Windows) disables the graphics module for fallback tests. `SR_VK_TEST=1` exercises the interop path with GL temporal AA. Unset the variables after testing.
- `SR_SHARPNESS=<0-100>` (PC, Android): FSR 1 sharpening for this run (setting `sharpness`; above 0 also EASU upscaling
  when the window is bigger than the picture). Log line `[gl] FSR 1 (EASU + RCAS) on the presented picture` / `[vk] FSR 1 ...`.
- `SR_BLOOM=<0-100>` / `SR_GRADE=<brightness>,<contrast>,<saturation>,<warmth>` (PC, Android; read in settings.c): bloom
  and colour grading for this run (settings `bloom`, `grade_*`; neutral = `0,100,100,0`). Android logs `[vk] picture options`.
- `SR_RES=<0-2>` (Switch, Android): resolution 1x / 1.5x / 2x for this run (setting `resolution`).
- `SR_CHARLIGHT=1` (PC): per-pixel lighting for this run (setting `char_light`).
- `SR_SCALE_AT=<frame>:<scale>[:<msaa>]` (PC): change resolution / MSAA at that presented frame, as the F1 menu does.
- `SR_HEADLESS=1` (PC): no window. `SR_NOVSYNC=1` (PC): present without vsync.
- Launcher: `SR_LAUNCHER_FAKE_VERSION=<v>` (pretend to be that version), `SR_LAUNCHER_UPDATE_TEST=1` (download and
  install the newest release, build\update_test.txt), `SR_INSTALLER=switch|android` (installer mode); notes/launcher.md.
- `RECOMPLAUNCHER=1` (PC, set by RecompLauncher): the launcher and the game skip their update checks (no Update page, no banner); F1 > About says RecompLauncher keeps the port up to date.
- `SR_NOUPDATECHECK=1` (PC): no update check at start-up (also off with `update_check=0` in settings.ini and in
  `SR_INPUT` / `SR_PERFTEST` runs); `SR_UPDATECHECK=1`: check even in those runs (update_check.c, update_core.h).
- `SR_NAMELOG=1`: added gears' names in the game's lettering: which of the game's name pictures were usable and which letter was missing (shoes_gear.c `shoes_name_lettering`).
- `SR_NOAUDIO=1`: silent host output. `SR_AUDIO=0`: mixer off. `SR_WAVOUT=<file>`: record the mixed output.
- Audio buffer (audio_sdl.c, PC + Android): `SR_AUDIO_LOG=1` one line per second (buffer range, playback speed, gaps, drops); `SR_AUDIO_MS=<10-200>` buffer target (default 40, Android 60); `SR_AUDIO_OLD=1` plays like the old SDL queue (no speed nudge, cleared above 120 ms) with the same counters, for comparisons. Test: `build/audio-race.ps1` (local).
- `SR_AIR_SHOE_DIAG=1` (Player Entry): red marks the native ankle, green the posed ankle, blue the posed forefoot and toe, and gold the replacement socket and heel jet. Logs compare the final ankle palette to view × posed world × inverse bind. Used to diagnose the Shadow gear's model/projection alignment.
- `SR_SCREENSHOT=<frame>[,...]` / `list` (PC): `build/shot_<frame>.png`, up to 512 frames. `SR_SHOTSTEP`: capture by frame end (from 1).
- `SR_SCREEN=0..3` (4:3, 16:9, 2 = 16:9 (old stretched mode, removed), fit window); `SR_ANCHORLOG=<frame>`: that frame's 2D draws and their wide-screen anchors (notes/ultrawide-fov.md), `SR_FOV=80..130`, `SR_HUDSTRETCH=0/1`: screen settings for one run, not saved (notes/ultrawide-fov.md). `SR_WINDOW=WxH` (PC): the window's first size (wide captures, e.g. 3440x1440). `SR_BORDERLESS_EXACT=1` (Windows): borderless fullscreen exactly the display size (normally one pixel taller, so OpenGL drivers do not turn it into exclusive fullscreen, #106). `SR_DPI_UNAWARE=1` (Windows): the old DPI-unaware window (Windows stretches it on scaled displays).
- `SR_IDSITES=1`: each code site that reads an added character id is logged once (char_slots.c), to find the reads a screen uses.
- `SR_SCREEN=0..3` (4:3, 16:9, 2 = 16:9 (old stretched mode, removed), fit window); `SR_ANCHORLOG=<frame>`: that frame's 2D draws and their wide-screen anchors (notes/ultrawide-fov.md), `SR_FOV=80..130`, `SR_HUDSTRETCH=0/1`: screen settings for one run, not saved (notes/ultrawide-fov.md). `SR_WINDOW=WxH` (PC): the window's first size (wide captures, e.g. 3440x1440).
- `SR_LOCALHUDLOG=<frame>`: final local split HUD ownership, source bounds, projection moves and whole-view
  effects. `SR_ANCHORLOG` precedes this completed-frame pass. No output at original 4:3 or online own-view.
- `SR_SPINLOG=1`: Auto spin research (auto_spin.c spin_log): a `[spinlog]` line per racer (CPU racers too) whenever its spin flag (+0x624), movement state (+0x1034) or section (+0x628) changes in a race, with progress (+0x626), the turn counter (+0xA20) and the CPU flag (+0xBC).
- `SR_BOOSTLOG=1`: Hold to boost: a line per held boost (button, level, cost, air) and why it ended (released, out of air, boost over) with frames added; Super Sonic spin-turn fuel lines (`[boost]`, `[spin]`).
- `SR_SHOES_OBSLOG=1`: Sonic's Shoes obstacle checks: one `[shoes-obs]` line per hook site and frame (racer, its ability bits, active boost), from the seven Power-bit reads in patches.txt. A racer touching a car logs site 8188A844.
- `SR_LEVELLOG=1`: bounded per-racer/style/extended-level HUD cell diagnostics and Super's feedback consume
  event (native level, fuel, refill). Intended for checking #29 separately from renderer positioning.
- `SR_SHOTS=1` or `SR_SHOTS=a,b,c` (Switch): `shot_<frame>.png` at 300 … 7200, or those frames. Off by default.
- Android only: `SR_TOUCH=0` hides the touch controls (picture compares); `SR_TOUCH_DPI=<n>` another screen density for the touch buttons' size; `SR_VK_TINYSCISSOR=1` (1-pixel scissor: GPU cost without pixels) and `SR_VK_FULLAREA=0/1` (whole-EFB render area; on by default on PowerVR, #33) and `SR_VK_QUADCLEAR=0/1` (colour clears drawn as quads, not vkCmdClearAttachments; on by default on PowerVR) and `SR_VK_EXACTEFB=0/1` (EFB image no larger than this start needs; on with FULLAREA) override the GPU choice; the scissor one is a GPU cost test; `SR_VK_NOPUSH=1` no push descriptors; `SR_VK_ASYNC=0/1` missing pipelines built on a helper thread, their draws left out meanwhile, and `SR_VK_SHIPLIST=0/1` the shipped pipeline list built at the first start (both on by default on PowerVR, #45); `SR_VK_PIPEDELAY=<ms>` (test) makes each new pipeline take that much longer. PC: `SR_PIPE_STATES=<file>` records the graphics states a run draws (tools/make_pipe_list.py). Safe mode (ARM Mali, notes/android.md "Weak phones"): `SR_VK_SAFE=<list>` switches exactly these fast paths off (`dualsrc,push,spec,cache,prewarm`; `none` = all on) and skips the self-test; `SR_VK_MALI_SAFE=1/0` all off / none off on any GPU; `SR_VK_MALI_TRIAL=1` runs the Mali self-test on another GPU and `SR_VK_TRIALCRASH=<n>` crashes at its n-th race frame (tests). `SR_VK_NOMERGE=1` one Vulkan draw per game draw (as before 2026-12-11). `SR_PERF_AUTO=0/1` never / always make the weak-chip picture choice; `SR_RES=4/5` = 0.75x / 0.5x. Device-lost tools (2026-11-06): `SR_VK_FAKELOST=<frame>[,...]` acts as if the device were lost after those frames (tests the rebuild); `SR_VK_DRAWS=lo-hi` sends only those draws of each frame; `SR_VK_ONEPIPE=1` keeps each pass's first pipeline; `SR_VK_FORCE=cull,depth,dtest,dwrite,dalways,blend` fixes those pipeline fields (wrong picture); `SR_VK_SWAPIMAGES=<n>` swapchain length; `SR_VK_PRETRANSFORM=1` renders pre-rotated to the panel (swapchain transform = current).
- Android only (Mali checks): `SR_VK_REDYN=1/0` sends viewport and scissor again after every pipeline bind (default: on for ARM Mali only); `SR_VK_NOSETCACHE=1` makes a new texture descriptor set for every change instead of reusing the frame's sets (only matters without push descriptors, e.g. with `SR_VK_NOPUSH=1`).
- `SR_INPUT="1500:START,1510:-START,7300:2.START,4000:SX=50,..."`: scripted buttons/stick at VI field counts, port prefix `N.`; up to 1024 steps; PC and Switch (input_script.c). Prefix `M.` = the settings menu's buttons
  (MENU UP DOWN LEFT RIGHT ACCEPT BACK TABL TABR; MENU held 0.5 s opens it), e.g. `600:M.MENU,660:-M.MENU`.
- `SR_BUGREPORT=1` (PC/Linux): write the menu's bug-report zip at start-up (test).
- `SR_NOGAMEPADS=1` (PC): never open real gamepads, so scripted tests send no rumble to the player's controller and read none of its buttons.
- `SR_PADS=N`: connect ports 1..N without gamepads (PC). `SR_CARD=<path>`: memory card image (both targets).
- `SR_TEST_NOLEADFIX=1` (comparison runs): the end-of-race screens with player 1 gone as before 2026-12-22 (the seat that answers for them is silenced; the room sits on the save notice). `SR_TEST_NOROTATE=1`: lockstep re-sends only the oldest waiting inputs, as before 2026-12-22. `SR_AUTO_LASTLAP=2` (self-driving online tests, every machine): 5 s after each race's start every racer is on the lap count itself, so the first crossing of the line is the finish (`=1`: on lap 2, a race of about a minute for racers the game's CPU drives; the `SR_AUTO_DRIVE` players do not get round a lap).
- `SR_TEST_NOPACEFIX=1` (comparison runs): a game that enters an online session with the game's 30 fps mode on keeps it, as before 2026-12-23, and stands still in the session's second frame (frame_pacing.c `pacing_hand_over`; freeze on demand: that seat with `SR_FRAMERATE=2`, or `SR_TEST_GAME_LOAD_MS=20` for about one start in six). Every such session start logs `[pace] game time takes over with the game's 30 fps mode on`.
- `SR_TEST_MENU=1` / `<tab>` / `mods`: start with the settings menu open on that tab.
- `SR_FRAMERATE=0/1/2`: 60 fps / Auto / 30 fps for tests (settings.c). `SR_TEST_GAME_LOAD_MS=DRAW[:LOGIC]`: busy-wait on the game thread to imitate a slow console.
- `SR_HANDHELD_GPU=0` (Switch): don't apply the 384 MHz handheld GPU profile.

**Hangs, crashes, timing**
- `SR_WATCHDOG=<s>`: function trace + device accesses + guest threads dumped when time runs out. `SR_WATCHDOG_NOTRACE=1`: dump without the trace. On the Switch its exit ends in a system error screen.
- `SR_LOGSYNC=1`: flush every log line. `SR_DVDLOG=1`: every disc read by file name, completions, ARAM DMAs.
- `SR_DVD_ATEND=1`: old disc model (data only at completion; test). `SR_DVD_MBPS=<n>`: modelled disc speed.
- `SR_TRACE_MIN=<hex>` (PC, with `SR_WATCHDOG`): record only functions at or above that address (81800000 = the game's REL code) and dump the whole 4096-entry trace.
- `SR_WATCH=ADDR,VALUE` / `ADDR,~VALUE` / `ADDR,*[,A2,A3,A4]` (PC): watch guest memory, sample host threads.
- `SR_TRACE_LOADS=LO,LEN[,STRIDE]` (hex; only in a `configure.py --trace-loads` build): every guest load from the
  range is counted per (last function entered, its return address, offset, size) and written every 5 s to
  `SR_TRACE_LOADS_FILE`. `SR_TRACE_LOADS_FN=ADDR[-END]` keeps only loads by that function / code range;
  `SR_TRACE_LOADS_NAMES=1` (with `_FN=80012EA8`, the SDK's path lookup) logs every file name the game opens.
  Details and how to read the results: notes/roster.md "Tools".
- `SR_SEATS=<5-8>` (testing, seats.c): logical controllers 5-8 on; their pads come from `SR_INPUT` ports `5.`-`8.` and racers 5-8 become human during races (notes/eight-players.md C2).
- `SR_CAMTARGET=<racer 1-8>` (testing, seats.c): viewport 1's own chase camera follows that racer (camera work +0x249).
- `SR_ROOM_SEATS=<2-8>` (testing, lan_lobby.c): rooms made on this machine (LAN, relay) admit that many players (default 4).
- `SR_PEEK`, `SR_POKE` (per present, one byte), `SR_POKEAT=<frame>:<addr>:<hex>[,...]` (deterministic), `SR_DUMPRAM` (PC).
- `SR_CAMFOLLOW=<racer 1-8>[,<from step>]` (testing, eight-players E3): viewport 0's view is moved to centre on that racer from that runtime step (cam_presets.c `cam_follow_view`); camera vs simulation tests only, never in play.
- `SR_GPTL=<field>`: timeline of game idle / PE finish / tokens / retraces. `SR_GPSLOW=<factor>`: slower GP thread (imitates the Switch).
- `SR_GX_SYNC=1`: no GP thread (old path). `SR_DSP_SYNC=1`: AX mixing on the game thread (old path). `SR_DECODE_HELPER=0`: no vertex-decode helper thread.
- `SR_DECODECHECK=1`: run old and new vertex decoders and compare. `SR_NOTLUTSNAP=1`: no palette snapshot at issue time.
- `SR_AXLOG=1`: dump AX parameter blocks every 400 lists. `SR_ARAMDUMP=<file>`: dump ARAM after 3000 lists.

**Profiling and performance**
- `SR_PROFILE=1`: PC sampling profiler (`tools/profile_report.py`); Switch `[profile]` lines every 10 s ("last function entered": a caller's work after a call is charged to the callee). `SR_PROFILE_WINDOW=FROM,TO`, `SR_PROFILE_OUT=<path>` (PC).
- `SR_PERFTEST=1` (+ `SR_PERFTEST_OUT=<path>`): the standard performance test, see docs/PERF.md.
- Android: `SR_NOPIN=1` (no fast-core placement / nice values), `SR_NOHINT=1` (no ADPF performance hint session).
- `SR_DET_SLOWREAD=<ms>` (SR_DETCLOCK, testing): every disc read takes that long, like a slow SD card.
- `SR_GPU_AB=1` (Switch): GPU timestamps and shader counters, alternating XF paths per frame. `=2`: per frame normal /
  no bloom / no grading / no FSR / no picture options; `=3`: normal / vertex shader without lighting / without texgen /
  tiled cache on / no picture options; `=4`: picture-option passes new vs old (same picture). `[gpu-ab]` lines every
  600 frames. `SR_GPU_AB_FIX=<mode>`: that mode only (picture comparisons, with SR_DETCLOCK).
- `SR_SWAP_IMAGES=2` (Switch): two swapchain images as before 2026-11-14 (default three).

**Graphics debugging**
- `SR_GXDEBUG=<frame>` (+ `SR_GXDEBUG_ALL`): that frame's viewport/scissor/copies/draws.
- `SR_TEVDEBUG=<view>|cycle|cycle:a,b,...` (PC): debug views (1 lit colour 0, 2 stage-1 texture, 3 stage 0 only, 6 stage-1 coordinates, 7 old specular direction, 8 lit colour 1, 9 no fog, 10 fog amount, 11 fog inputs). `SR_DK_DEBUG_TEV=<view>`: build-time, bakes a view into the deko3d shaders (tools/embed_shaders.py).
- `SR_HUDLIST=<frame>,...`: writes every flat piece of those pictures (texture size, part of it, place on 640 x 480, colour) as `[hudlist]`.
- `SR_DRAWFROM=<frame>` (PC): the frames before it are not drawn: a scripted run gets to its pictures quickly while the graphics card is busy.
- `SR_SKIPSAME=<frame>,<n>[,<first>]` (PC): redraw a frame without each block of n draws (`build/same_<frame>_<k>.png`). `SR_SKIPSCAN=<frame>,<step>` (PC): related scan mode in render_gl.c.
- `SR_DFF=<frame>[,<count>]`: record frames as a Dolphin FIFO log (record with `SR_GX_SYNC=1`).
- `SR_DUMPTEX`, `SR_TEXWATCH=<hex addr>`, `SR_GLTEXDUMP=<hex addr>` (PC): textures, palette slots, the bound GL texture.
- `SR_NOALPHABLEND`, `SR_SHOWALPHA` (PC): alpha investigations. `SR_NOSPEC=1`: ubershader only (no specialized shaders).
- `SR_SHADER_KEYS=<file>`: log new specialized-shader keys (Switch writes `shader_keys.txt` on cache misses).

**Determinism and online play** (details in docs/ONLINE.md)
- `SR_DETCLOCK=1`: deterministic mode. `SR_DETTRACE=1`: log every interrupt/disc command with frame and location.
- `SR_RAMHASH`, `SR_RAMHASH_BLOCKS=<from>-<to>|none`, `SR_RAMHASH_SUB=<block>`, `SR_RAMHASH_REF=<log>` (+ `SR_RAMHASH_REF_DUMPS`), `SR_RAMHASH_KEY=<addr>` (adds e.g. the scene frame 8021BB64), `SR_RAMDUMPAT`, `SR_RAMDUMPKEY[_AFTER]`.
- `SR_RAMSAMPLE=<file>` (needs `SR_RAMHASH=<steps>`): hex addresses, one per line (up to 4096); logs `[ramsample] step N addr old new` on every change. Use it to keep only the candidates of a RAM-dump diff that never flip (found `GAME_RACE_PHASE`, 2026-11-07).
- `SR_ONLINE_RULES=1` (the online rules offline: menus by player 1, no pause in races; docs/ONLINE.md "Online rules").
- `SR_RELAY=<host>:<port>`: the online relay server (server/relay, docs/notes/online-relay.md); shows the Online
  tab in the lobby. `SR_RELAYLOG=1`: relay data counters and the lobby's mode every 2-5 s. Test hooks
  `SR_LOBBY_TEST=relay-host|relay-public|relay-join:<10 digits>|relay-quick|relay-browse`
  (`tools/test_online_room.py --mode relay --relay-join code|quick|browse` starts a local server).
- `SR_AUTO_MENUWAIT=<session frames>` (self-driving online tests): stay on Mode Select that long at the start of a room, the cursor two rows down and back.
- `SR_NOVOTE=1`: no stage vote at Track Select in an online session; the host's controller drives it (scripted
  menu tests). `SR_MENULOG=1`: logs each menu screen change with the menu work address (`[menu] frame N: screen XX`).
- `SR_UPDATE_TESTDIR=<folder>` (Windows, game and launcher): its latest.json and zips stand for GitHub (docs/notes/launcher.md). `SR_FROM_LAUNCHER=1`: the game leaves updates to the launcher.
- `SR_TEST_DEADVOICE=1`: a story movie's voice track never plays on this machine (as with no streamed music); `=2`: the same with the wait of v0.16.7 (desync at the skip).
- `SR_OTHER_SOUNDS=1`: online the other players' sounds are heard, as up to v0.16.7 (other_sounds.c).
- `SR_TEST_GATEHOLD=<frames>` (the same in every copy), `SR_TEST_OLDGATE=1`, `SR_TEST_SLOWLOAD=<steps>`: the load gate opens later / waits without end as before v0.16.7 / this copy loads slower (netplay.c `load_gate_block`).
- `SR_TEST_LIGHTMODEL=1` / `0`: racer models from `character-light.glb` (weak chips) / never, whatever the chip.
- `SR_STORY_PICK=<character>[,<gear id>]` (hex): Story Mode races with that racer and gear, no menu (story_pick.c). `SR_STORY_CHOOSE=1` / `0`: the "Choose story character" option on / off whatever the settings say (Player Entry before each story race, #102).
- `SR_NET_NAME=<name>`, `SR_NET_PEER=<name>` (set by the launcher's lobby: this and the other player's names, for the banners and the log).
- `SR_OWNVIEW=0|1|2` (online own view: half picture / full screen with more above and below, default / zoomed), `SR_OVLOG=<frame>[,<frame>...]` (those frames' own-view 2D moves; with `SR_HUDTASK=1` also the task that drew each), `SR_REARSHOT=<n>` (up to n pictures of frames in which this machine's view draws a rear-view icon, with a `[rear]` line of its place; online, and offline in a wide screen mode), `SR_TEST_NOREARFIX=1` (comparison runs: rear-view icons as before 2026-12-25, not flagged); docs/ONLINE.md "Own view".
- `SR_RECORD=<file>`, `SR_REPLAY=<file>`, `SR_NET=host:[<addr>:]<port>` / `join:<addr>:<port>`, `SR_NET_PLAYERS=<2-8>` (direct test host), `SR_NET_DELAY`, `SR_NET_TIMEOUT`, `SR_NET_TEST_DESYNC=<frame>`, `SR_ONLINE_SAVE=1`, `SR_VIEW=<1-4> (viewport) or SR_VIEW=<5-8> (extra seat in an online replay)`. `SR_DET_SKIP=1` (with `SR_DETCLOCK`): the game's own 30 fps mode on every frame (testing; ONLINE.md 2026-11-15).
- `SR_VK_PIPECRASH=<n>` (Android): crash while building this run's n-th specialized pipeline (test of `vk_bad_pipelines.txt`).
- `SR_SS_TEST_TIE=<n>` (state sync tests): all of a machine's CPU racers finish on one race frame, n frames after its own player's racer (with `SR_SS_TEST_FINISH=400,1` and `SR_AUTO_LASTLAP=2`: the host's four CPUs in a tie). `SR_TEST_OLDFINCOUNT=1`: CPU finishers count as players in rooms of four and more, as up to v0.16.1.
- `SR_SS` (docs/notes/state-sync.md): on this branch a room's races run on state sync by default; `SR_SS=0` on the **host** makes the room's races lockstep (classic) for everyone, a joiner's own value is ignored. `SR_SS_SLOWPACE=0`: a machine that leaves pictures out keeps its spare frame behind its own clock (to compare). `SR_SS_EXTRAP=1` position prediction, `SR_SS_CLOCK=0` no race-clock catch-up, `SR_SS_SHOT=<race frames>`, `SR_SS_LOG=<n>`, `SR_SS_SKIP` / `SR_SS_ONLY=<hex from>-<to>,...`. Hits: `SR_SS_HITS=0` (no hit messages), `SR_SS_TEST_ATTACK=<race frame>[,<attacker seat>]` (scripted attack), `SR_SS_TEST_DROP=<n>` (the first n hit messages are lost). Data size: `SR_SS_DELTA=0` (everything that ever changed, every send), `SR_SS_WINDOW=<sends>` (3), `SR_SS_REFRESH=<sends>` (60), `SR_SS_RATE=<n>` / `SR_SS_CPU_RATE=<n>` (a player's racer / each CPU racer every n frames; 1 / 3), `SR_SS_HIST=1` (which words change in most sends), `SR_SS_TEST_LOSS=<percent>` (received racer packets thrown away). Bumps: `SR_SS_BUMPS=0` (pushes between racers worked out by every machine for itself, as at first), `SR_SS_TEST_BUMP=<race frame>[,<seat>]` (that seat's racer runs into the other player's). Pickups: `SR_SS_PICKUPS=0` (item boxes and rings taken by every machine for itself, as at first), `SR_SS_EVLOG=1` (every pickup, catch and knock logged; the test compares the machines). Finish: `SR_SS_FINISH=0` (the owner-decides finish rule off), `SR_SS_TEST_FINISH=<race frame>[,<seat>]` (the own player's racer finishes then); `SR_AUTO_LASTLAP=2` (self-driving rooms, lockstep too, every machine): the first pass of the line is the finish, a race lasts ~20 s (`=1`: last lap, about a minute with racers that can drive). Test: `tools/test_state_sync.py` (links the Running Gear files into every seat's folder). `SR_SS_FAN=0` one packet per seat instead of one for the room (the server copies it); `SR_SS_QUIET=<seconds>` (8) how long a seat may be silent in a race before the host takes its racer over (guests give a silent host 2 s more). `SR_SS_GOTONLY=1` a copy takes only the words its owner sent (before 2026-12-22). Tests: `SR_SS_TEST_ATTACK=<race frame>,<attacking seat>[,<attacked seat>]`, `SR_SS_TEST_DIE=1` (this game stops the moment its player finishes). `SR_SS_PACE=0`: the race pace as before 2026-12-24 (slower when drawing is late, 80-retrace catch-up); `SR_SS_NOSTARTWAIT=1`: no start line. `SR_SS_BUF=0`: no playout buffer (other racers' packets used as they come). `SR_TEST_GAME_LOAD_MS=<draw>:<logic>:<until field>:<from field>` now also works in online sessions (a slow-drawing copy). `SR_AUTO_BACK=<session frame>` with `SR_AUTO_MENUWAIT`: Back is pressed on Mode Select (leaves the room).

**Render-only animation and camera (rr-anim, docs/notes/speed-shoes.md)**
- `SR_FLYCLIP=1`: Super Sonic on the Chaos Emerald flies with the new clips; `SR_FLYFEET=<width>`: ankle distance (docs/notes/super-sonic-flight.md).
- `SR_RRANIM=1`: the first racer drawn with our pose (render only). `SR_RRRUN=0` game pose + test edits only;
  `SR_RRRUN_SPEED=<km/h>`, `SR_RRRUN_YAW=<deg>` (side views), `SR_RRRUN_SPEEDS="frame:kmh,..."` (speed keyframes on presented frames, linear) and `SR_RRRUN_YAWS="frame:deg,..."` (held) for one-run gait sweeps, `SR_RRRUN_LOG=1` (=2: racer 0's state / animation changes); `SR_RRRUN_MENULOG=1` (Player Entry turn); `SR_RRRUN_MENUREADY=1` (the start stance in Player Entry);
  `SR_SHOES_NAME_W=<40-94>` (columns of the Player Entry name cell the Shoes name may use, default 84);
  `SR_RRANIM_HIDE=<node>` (that subtree drawn at zero size), `SR_RRANIM_GAMENODES=a-b,c[:tqs]` (those nodes take the
  game's local translation / rotation / scale: find which part of our pose causes a defect); `SR_RRANIM_ROT="node:x,y,z;..."`,
  `SR_RRANIM_HIDE="a,b"`; `SR_RRANIM_STATS=1` (replaced-matrix counters), `SR_RRANIM_CHECK=1` (self-test),
  `SR_RRANIM_DUMP=1` (node list, local only).
- Right-stick look during the offline race and countdown is on by default (v0.13.0); `SR_CAMERA=off` turns it off. The camera eases back when the stick is released. The stage intro keeps the scripted view. `SR_CAMERA_TRACE=1` logs active look angles by scene step.

## Recompiler switches (RECOMP_*)

Environment variables read by `tools/recomp/gcrecomp.py` when generating code (all on by default unless noted):
- `RECOMP_CALLEE_SAVED=0`: don't keep callee-saved registers in locals across calls.
- `RECOMP_SINGLE=0`: no single-precision tracking (singleflow.py); `RECOMP_SINGLE_CHECK=1`: checking build.
- `RECOMP_STACKRAM=0`: r1/r13-based accesses keep the device test.
- `RECOMP_HOT=0`: don't emit `config/GXEE8P/hot_functions.txt` functions first.
- `RECOMP_SUMMARY=0`: no register summaries at calls; `RECOMP_SUMMARY_CHECK=1`: checking build.
- `RECOMP_FLOAT=1` (off by default) / `RECOMP_FLOAT_CHECK=1`: single-precision ops computed in float (no gain).
- `configure.py --no-base-reg`: Switch without the x28 guest-memory base register.
- After editing `config/GXEE8P/patches.txt`, run `python tools/recomp/gcrecomp.py config/GXEE8P baserom build/gen`
  if ninja says there is nothing to do [uncertain].

- `SR_SHUTDOWN_DELAY_MS=1..5000` (Android): diagnostic hold after explicit Vulkan/SDL cleanup and owned exit handlers, before direct process termination; verifies delayed shutdown faults. Normal quits have no delay.
- `SR_SUPERDIAG=1`: logs racer 0's (Chaos Emerald gear) rarely changing bytes each race (game_levels.c super_diag). `SR_BOOSTSOUND=1`: the held Super boost muffle/clip sound (off by default). With `SR_BOOSTLOG=1`, `[reward]` / `[trick]` lines show each Super Sonic reward by source.
- Boost sound and volumes (2026-12-10, boost_sfx.c, ax.c): `SR_BOOSTSFX=off`, `SR_BOOSTSFX_LOG=1` (starts / ends / resumes), `SR_BOOSTSFX_SOLO=1` (only the custom sound reaches the output and `SR_WAVOUT`), `SR_SELOG=1` also logs the game's boost sound request and the voice it starts. `SR_NOTIP=1`: no start-up tip screen. `SR_TEST_MENU=-1`: menu open on Home. `SR_JUMPLOG=1`: the charge jump's speed.
- Custom music (2026-12-10, music.c, docs/notes/music.md): `SR_MUSIC=0` off; `SR_MUSIC_SEED=<n>` the same shuffle picks every run; `SR_MUSIC_SIM=<category 1-19>:<picks>` logs `[music-sim]` shares against the shown chances at start-up; `SR_MUSIC_FOLDERS=1` (Windows) makes the `mods/My Music/music/` folders as other devices do; `SR_TEST_MUSIC=<category>[:step]` with `SR_TEST_MENU=10` opens that stage on the Music page. Launcher: `SR_LAUNCHER_MUSIC_CAT / _ADD / _SET / _PLAY / _SIM` with `SR_LAUNCHER_PAGE=5 SR_LAUNCHER_SHOT`.
- `SR_ACHLOG=1`: our achievements log player 1's racer states. `SR_ACHTEST=1`: a race the AI drives from the start counts too.
- `SR_TESTSPEED=<n>`: with `SR_DETCLOCK=1`, offline: a scripted run goes up to n times faster (add `SR_NOVSYNC=1`).
- `SR_SHOES_STATS=0`: Running Gear with the skate gear's own stats and air use (without the category's bonus), to compare. The log's `[shoes] stats` lines print the numbers at each race start.

- Tests of 2026-12-28: `SR_TEST_HEADLABELS=1` 5P-8P over racers 5-8 in any room; `SR_TEST_BADTRICK=<n>[,<byte>]` the n-th trick look-up points past its list (`-<n>`: nothing repaired, crashes with byte 21); `SR_TEST_BOSSLAPS=1` laps on the boss stage without fighting it, `SR_TEST_NOBOSSFIX=1` a decided finish can be refused there, as up to v0.16.5.
- Room tests through the game (2026-12-25): `SR_AUTO_PICK=random` presses R (Random) on Player Entry and logs what it gave; `SR_AUTO_ONLINE=browse` logs and pictures the room list while no room is open to it; `SR_AUTO_VOTE=all[,<first>]` the self-driving players vote for track 1 (or `<first>`), 2, ... 16 in turn, one race after the other (with `SR_AUTO_LASTLAP=2` about two minutes a race); `SR_AUTO_STORY=<rows>` the host takes the room from Mode Select into the mode that many rows down (1 Story Mode, 2 Tag Mode, 3 Survival); `SR_AUTO_SUB=<rows>` the host goes down that many rows on the Normal Race menu (2 = World Grand Prix) or the Survival menu (1 = Battle Stage); `SR_SS_KINDS=all` every race kind switches to state sync (Survival does not by default); `SR_TAGLOG=1` each racer's and each pair's air every half second of a Tag race; `SR_NO_RESTORE=1` the PC program does not put missing content files back; `SR_SHOES_CAP=<percent>` the ground-speed ceiling of Running Gear as a share of its boost speed (120; 0 = none; `SR_MOMENTUMLOG=1` logs each hold); `SR_SS_TEST_FALL=<race frame>[,<every n>]` this machine's own racer is put far below the track there (the game brings it back with its fade); `SR_AUTO_STARTKEY=<n>` that player presses START every n frames while no menu is up (trying to skip a story scene). `SR_SPIN_TEST_HANDBACK=<state>`: a racer the game's CPU drives is the player's again once it is in that movement state with the spin flag at 1 (trying Auto spin in a spin part deep in a lap; 18 = Babylon Garden's rail part); `SR_SPINLOG=1` works in offline races too. `SR_TEST_STALECOUNTS=1`: this machine enters a room with 8 racers and no humans left in the game's counts (with `SR_TEST_STALE=1` the room then ends with DESYNC at frame 1, as before the fix). `SR_TURB_TEST_CPU=1`: Turbulence with Y treats computer racers as players who never press Y (an offline race then shows which streams are a choice: `[turb] ... kept out` for a racer's, `the track's own: the game goes on` for a track's).
- `SR_GRAB_LOG=1`: rails (one_tap_grind.c): `[rail]` every point of the stage's rails; `[grab]` lines for every change of a racer's state with the place, the game's own A, and every rail caught (one-tap or original rule).
- Computer racers (cpu_racers.c, notes/cpu-racers.md): `SR_CPULOG=1` a `[cpulog]` line per racer and lap (boosts, air, speed, help by the gap, trick rewards, rails, flights, falls) and what the track's path holds; `=2` also a line a second and every change of state; `=3` also every path node. `SR_CPU_LEVEL=<0-3>` this machine's level instead of the setting; `SR_CPU_TUNE="boost=1,route=0,tornado=0,pit=0,rings=0,bend=0,..."` parts of it; `SR_CPU_TESTGAP=<1/100 s>` as if the player were that far ahead (< 0: behind); `SR_CPU_ADDEDGEAR=1` always an added gear when the character may ride one; `SR_CPU_RUNON=1` the race goes on until all eight are over the line. `python tools/test_cpu_racers.py` plays and sums up whole races.
- `SR_TURB_LOG=1`: Turbulence with Y logs every decision (`[turb] step N racer R ... kept out | enters`). `SR_TURB_SHOW=1`: the Y button in every view (layout checks). `SR_AUTO_Y=1`: a self-driving online player (`SR_AUTO_DRIVE`) holds Y five seconds in every ten. docs/notes/turbulence.md.
- Added characters and the launcher (2026-12-25): `SR_GEARLOG=1` prints every gear's rider mask and kind ten seconds in, and
  each gear the cycler refuses an added character; `SR_CHARSLOT=<racer>:<Name>@<frame>` with `SR_POKEAT=<frame>:81A0D7FB:<gear>`
  puts an added character on a chosen gear without the menus (docs/notes/custom-characters.md). Launcher:
  `SR_INSTALLER_SD=<folder>` (installers: a folder in place of the SD card), `SR_LAUNCHER_ZG_ASK=auto|1|2|decline` (the one-time Silver and Blaze question; never shown in picture or scripted runs
  without it), `SR_LAUNCHER_ZG=<image or folder>` starts the build. A guest logs `[net] ... frames behind the room` every
  ten seconds while it is behind; `SR_GPSLOW=<n>` makes a PC copy's GP thread n times slower (a slow device in a room).
- `SR_SS_TEST_STALL=<race frame>:<ms>`: this machine stands still once in a state-sync race. `SR_SS_OLDBUF=1`: the playout buffer as in v0.16.2 (to compare).
- `SR_CR_NOSHARE=1`: our own figures (gx_custom_racer.h) send every corner as a point of its own, as in v0.16.2. `SR_NOPREFETCH=1`: vertex decode without reading ahead (gx_render.c decode_run). `SR_DYNRES=0` (Switch): a race always at the chosen resolution (render_deko.c race_scale). All to compare.
- Turbulence tests (with `SR_TURB_TEST_CPU=1`): `SR_TURB_TEST_TAP=1` a refused computer racer taps Y for 6 steps; `SR_TURB_TEST_HAND=1` racer 0 is handed to player 1 in the stream; `SR_TURB_TEST_FAST=<km/h>` racer 0 on Running Gear enters at that speed, just boosted; `SR_TURB_OLD=1` v0.16.2's behaviour.
- `SR_DROP_TEST=1`: a slowdown report every ten seconds of racing (drop_report.c), to check that saving one is not heard.
- Tests of flight ramps and full pictures: `SR_RAMPLOG=1` (every racer's take-off and landing), `SR_RAMPTOW=<racer>:<from>:<to>` (racer 1 follows that racer's line), `SR_VERTLOG=1` (points per picture), `SR_VERTROOM=<points>` (a small room on Vulkan / deko3d), `SR_TEST_ASKLOST=1` (the first of each request to the online server is lost).
- `SR_PICTEST=<1-4>` (Vulkan): the picture tests of runtime/src/pictest.h. `SR_VK_PLAIN=0/1`: the race picture not kept compressed by the chip
  (default on Adreno 610-619). `SR_VK_SHINE=0-4`: how the shiny second layer is placed (gx.vert `SHINE_WAY`; default 2 on Adreno 610-619, else 0).
- `SR_RAILTEST=<step>[,<rail>]`: the first racer is dropped on every rail of the stage in turn (or near the end of one); `[railtest]` lines. `SR_SKELDUMP=1`: the joints of each racer's model.
- `SR_GRAVSCEN="z=<z>,kmh=<speed>,x=<x>|0:Z|120:Z,100,0|300:-"`: one recorded case of the original, played here and logged every step as `[gs]` (docs/notes/zg-tracks.md). `SR_OLDDIVE=1`: the dive along the ride, not the dive line.
- `SR_GRAVTEST`: `d` dive, `e` / `g` / `f` dive steered left / right / up; `SR_WALKAI=1`: our cameras also while the game drives player 1. `SR_TEST_HEAVY=1`: undrawn steps on heavy stages also with SR_TESTSPEED.
- `SR_PADLOG=1`: what gravity.c sees of player 1's controller, four times a second, with a dive's steering. `SR_CAMLOG=1`: the first view's eye and direction each step (converted stages).
