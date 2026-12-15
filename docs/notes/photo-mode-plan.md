# Photo Mode: engineering design and roadmap

Status: **plan only** (2026-12-14). No code changed. Research behind it:
[photo-mode-research.md](photo-mode-research.md).

Goal: a native, extensible Photo Mode for Riders Rebuilt on every platform. Original design, our own code
and art, nothing taken from another game. It must never change game state, and it is off in online races.

**Claim labels** used on every point below:

| Label | Meaning |
|---|---|
| **[V]** Verified technical finding | Read in our code on main e33b762, or proven by a logged test (HISTORY) |
| **[O]** Observable behaviour | Public sources or footage of other games (research note), or behaviour we have seen in our game |
| **[I]** Engineering inference | Follows from the facts, but not tested |
| **[P]** Proposed original implementation | Our design choice for this project |

## 1. Code map: what Photo Mode builds on

| Area | File : function / symbol | Role for Photo Mode |
|---|---|---|
| Existing prototype state | `runtime/src/pc_picture.h` `PcPhoto`, `render_pc_photo()` | **[V]** active, capture, result, x/y/z, yaw, pitch, exposure, focus, blur. PC only |
| Existing prototype loop | `platform/host/render_gl.c` `photo_loop()` (called from `render_submit()` and the interpolation path) | **[V]** `rt_host_pause(1)`, then `ip_pump()` + `execute(f)` on the last `GxFrame` at `IP_GAME_NS` (59.94 Hz) until closed; resets `g_ip_next`, `g_hist_valid` on exit |
| Existing prototype UI | `runtime/src/menu.cpp` `tab_display()` ("Photo mode" button, sliders), photo block near line 530 | **[V]** ImGui sliders inside the F1 window; the F1 window must stay open (`overlay_menu_open()`) |
| Test hook | `SR_PHOTO_TEST=<picture>` in `photo_loop()` | **[V]** one automatic photo at a fixed offset, then resume |
| Game thread hold | `runtime/src/frame_pacing.c` `rt_host_pause()`, `hle_frame_end()` (`while (g_host_pause) sleep`) | **[V]** the guest thread parks at its next frame end; no guest instruction runs |
| Guest time | `runtime/src/cpu.c` `rt_clock_hold()`; `SR_DETCLOCK` deterministic clock (`DET_TICKS_PER_STEP`, moved on by `hle_frame_end`) | **[V]** the time base stops during the hold and resumes without a gap; the deterministic clock only moves on at frame ends, so a hold changes nothing in it |
| Proof of no state change | `SR_RAMHASH`, `SR_RAMHASH_REF` (docs/notes/build-and-test.md) | **[V]** HISTORY 2026-12-13: 300 photo renders mid-race, all 8,130 steps equal to a run without photo mode |
| Frame record | `runtime/src/gx_render.h` `GxFrame` (cmds, verts, idx, unis, xchunks, xtabs, `wide_k`, `in_race`, `stage`, sun, sky basis) | **[V]** a full, replayable draw list of one game picture, filled by `gx_render.c`, handed over in `render_submit()` |
| Frame hand-off | `runtime/src/gx_render.c` end of frame: `pe_models_frame`, `local_hud_frame`, `ownview_frame`, then `render_submit(g_frame)` | **[V]** last point where the whole frame exists on the game side |
| Replay per renderer | `render_gl.c` `execute()`, `platform/android/render_vk.c` `execute()`, `platform/switch/render_deko.c` `execute()` | **[V]** all three renderers can draw a `GxFrame` again |
| Camera in shader | `runtime/shaders/gx.vert` `u_camera` (eye-space offset + enable), `u_angles` (yaw, pitch); skipped when `XR(0x26)` is set | **[V]** only inside `#ifdef PERPIXEL_LIGHT`, which `tools/embed_shaders.py` defines for the GL programs only |
| 2D / HUD test | `render_gl.c` `execute()` GXC_DRAW: `g_photo_draw && ipost && cur->xfr[0x26]` drops the draw | **[V]** XF register 0x26 = projection type (orthographic = 2D); HUD and menus drop out after the post pass |
| Sky follows camera | `render_gl.c` `u_skyx` / `u_skyy` carry `g_photo.yaw/pitch` | **[V]** custom skies turn with the photo camera (remaster-look.md) |
| Post chain (PC) | `render_gl.c` `post_process()`, `pp_pass()`, `pp_target()`, composite shader (`u_focus`, `u_dofb`, `u_dep`, `u_dz`, `u_grade`) | **[V]** depth is linearised from `u_dz`; `u_focus` > 0 turns the far blur into a focus band; exposure passes in with `g_photo.exposure` |
| Post chain (Switch) | `render_deko.c` `post_process()`, `pp_quad()`, `pp_img()` | **[V]** bloom / grading; **no depth blur** there today |
| Post chain (Vulkan) | `render_vk.c` `post_process()`, `picture_rect()` | **[V]** no depth blur today |
| Screenshot (PC) | `render_gl.c` present path: `overlay_take_screenshot_request()`, `SR_SCREENSHOT=N[,N]`, `save_png()` | **[V]** PNG written on the render thread |
| Screenshot (Switch, Vulkan) | `render_deko.c` `shot_request()`, `shot_thread()`, `shot_write()`; `render_vk.c` `shot_wanted()`, `shot_request()`, `shot_thread()` | **[V]** readback + writer thread already exist |
| F9 Mark a problem | `render_gl.c` `tester_mark`, `SR_MARK_AT`, `platform_host.c` (newest 8 kept) | **[V]** on branch `claude/presets-proof` d5fef2b, **not on main** yet |
| Overlay / menu | `menu.cpp` `kPages[]`, `overlay_menu_open()`, `overlay_input()`, `overlay_pointer()`, `overlay_take_quit_request()`, `close_menu()` | **[V]** ImGui overlay, controller + mouse + touch input, page list |
| Host input | `platform/host/input_sdl.c` `input_pump()`, `read_gamepad()`, overlay mapping (`OV_*` bits; left stick drives menus while `overlay_menu_open()`) | **[V]** SDL pads + keyboard on Windows/Linux/Android |
| Switch input | `platform/switch/input_hid.c` | **[V]** HID pads, touch; also used by Switch 2 (`tools/switch2_build.py`) |
| Game pad path | `runtime/src/si.c` `get_pad()`, `si_camera_pad()` (deterministic latch when `ppc_detclock()`) | **[V]** game input is read by the guest; while held, nothing is read |
| Right-stick look | `runtime/src/cam_presets.c` `cam_look_view()` via `patches.txt` 818B5A40 / 81802904; view matrices at 0x81A0583C + vp*0x30 | **[V]** writes the view matrix in guest RAM; part of the online simulation (`netplay_in_session()` forces it on) |
| Racer position | racer record + 0x1E4 (`cam_presets.c` `RACER_POS`, `racer_of_port()`) | **[V]** read-only use is enough for limits and autofocus |
| Picture settings | `runtime/src/settings.c` `g_settings`, `settings_pc_preset()`, `preset_values()`, `settings_apply()` (calls `save_file()`), `settings_save()` | **[V]** applying a setting writes settings.ini |
| Aspect | `settings.c` `g_wide_k`, `settings_display_aspect()`; `GxFrame.wide_k` | **[V]** 4:3, 16:9 and Fit to screen widen the EFB by k |
| Online | `runtime/src/netplay.c` `netplay_in_session()`; no pause in online races | **[V]** |
| Platforms | host GL (Windows, Linux); `render_vk.c` on Android, iOS (MoltenVK) and Switch 2 (OunceVK, `tools/switch2_build.py`); `render_deko.c` on Switch | **[V]** macOS has no game build today (launcher only, ios.md) **[V]** |

## 2. Engineering topics, tied to our engine

### 2.1 Freezing the game while the camera keeps drawing
- **[V]** We already have the cleanest possible freeze: `rt_host_pause(1)` parks the guest thread inside
  `hle_frame_end()`, and `rt_clock_hold()` stops guest time. Guest RAM, the deterministic clock, input
  latches and the frame counter (`g_game_frames_done`) cannot move. This is stronger than an engine's
  "time scale 0": no game code runs at all.
- **[V]** The renderer keeps the last `GxFrame` and replays it. Replay is cheap: no GX decoding, only our
  draw calls.
- **[O]** Spider-Man 2 separates "game paused" from "effects playing" (research note). **[I]** We cannot
  animate effects of a frozen guest, but our own PC effects driven by `picture_tick` (rain, ripples,
  speed trails, sky clouds) can keep moving. **[P]** Offer "Effects: Frozen / Moving" for host-side effects
  only; Frozen is the default so captures are repeatable.
- **[I]** Audio: with the guest parked, the DSP gets no new commands. Check in Phase 0 whether the mixer
  goes silent or repeats a buffer. **[P]** Fade our output to silence on entry, restore on exit.

### 2.2 Free camera from position and rotation
- **[V]** We only see eye-space positions in replay (the game's view is already folded into each draw's
  position matrix). The prototype therefore offsets in eye space and rotates by yaw/pitch.
- **[P]** Replace `u_camera`/`u_angles` with one 3x4 matrix `u_photo` = `R(roll) * R(pitch) * R(yaw) * T(-t)`,
  built on the CPU in double precision, applied to positions and normals of every draw whose `XR(0x26)` is
  perspective. Same uniform in GL, Vulkan (push constant) and deko3d (uniform buffer). Move it out of the
  `PERPIXEL_LIGHT`-only block so every renderer and variant has it. Keep the "photo off" path a single
  `if (u_photo_on)` so the specialised-shader keys do not change (Switch rule: no new key bits).
- **[P]** Two camera types (our wording): **Orbit** around the rider (yaw/pitch/distance around the racer's
  eye-space position) and **Free** (fly from the game camera's position). Orbit is the default.
- **[P]** Smoothing: critically damped spring per value (position, yaw, pitch, roll, FOV), half-life about
  0.08 s, 0.25 s in **Precision** mode. Uses real elapsed time per presented picture, so 60, 120 and 144 Hz
  give the same motion. Stick curve: squared magnitude for fine aim near the centre.
- **[P]** Speed: Precision 0.25x, normal 1x, fast 3x.

### 2.3 Limits and collision
- **[V]** We cannot call the game's collision code: running guest functions changes guest state and
  breaks the "no guest code runs" guarantee.
- **[P]** Leash: sphere around the racer position (racer + 0x1E4, read once on entry, moved into eye space
  with the frame's view; the view is recoverable from the camera block, see cam_presets.c). Default radius
  ~15 game units, tuned by eye; speed falls off over the last 20 %. Pitch +-85 deg, roll +-180 deg with wrap,
  FOV 20-110 deg.
- **[P]** Depth probe instead of collision: every photo picture already writes a depth buffer. Read a
  small block (for example 16 x 16 at the screen centre and in the move direction) back one picture late
  (PBO on GL, a small copy on Vulkan/deko3d). If the nearest surface along the move direction is closer
  than a margin, stop that motion component. No game code, works on every renderer.
- **[I]** The real limit is **culling**: the game drew only what its own camera saw (section 2.9).

### 2.4 Field of view, zoom and roll
- **[V]** Projection terms come per draw from XF registers 0x20-0x25 (`P0..P5` in gx.vert).
- **[P]** Zoom by scaling P0 and P2 (x) and P1 and P3 (y) by `1 / tan(fov_new / 2) * tan(fov_game / 2)`,
  only for perspective draws. Show the value as an equivalent focal length (e.g. 15-200 mm). Keep `wide_k`
  untouched so 4:3, 16:9 and Fit to screen stay correct.
- **[P]** Roll is part of `u_photo`; the sky shader gets the full rotation (extend `u_skyx/u_skyy`).

### 2.5 Depth of field, aperture, exposure, grading
- **[V]** PC already has linear depth (`u_dz`) and a blurred copy (`u_dofb`) in the composite pass; the
  prototype mixes them by a focus band. It is a blur, not a lens.
- **[P]** Thin-lens circle of confusion per pixel: `coc = A * f * |d - s| / (d * (s - f))` with focal
  length f from the FOV, aperture A = f / N (N = f-number 1.4-22), focus distance s. Scale to pixels by the
  sensor height we pretend to have. Near and far fields kept apart so foreground blur does not bleed.
- **[P]** PC: gather bokeh at half resolution with a ring kernel, near-field dilation, full-res composite.
  Switch and Vulkan: two-pass separable blur on half resolution weighted by CoC (cheap, no bokeh shapes).
- **[P]** Autofocus on the rider: project the racer position, focus distance = its eye depth. Modes:
  Rider, Centre (depth under the screen centre), Manual.
- **[P]** Exposure in EV stops (-3 to +3) multiplied before grading; contrast, saturation,
  temperature/tint, vignette, grain (frozen pattern for stills), sharpen (reuse RCAS where present).
  Filters = our own named parameter sets, no third-party LUTs.

### 2.6 Freezing animation and stepping one frame
- **[V]** While held, animation is frozen by construction (the guest does not run).
- **[P]** **Step one frame** (offline only, labelled "moves the race one step"): an `rt_host_step()` that
  lets exactly one `hle_frame_end()` pass, then holds again; the renderer gets one new `GxFrame` and the
  photo camera stays where it is. This changes game state by design, like playing 1/60 s. Disabled when
  a recording or a Time Attack upload run is active, and never online.
- **[I]** Stepping backwards needs save states, which we do not have. Out of scope.

### 2.7 Pictures larger than the screen
- **[P]** Offscreen render target at scale S (2x, 4x on PC) using the existing EFB scale path
  (`efb_config()` / `rescale_copies()` on GL); replay the frozen frame once into it.
- **[P]** Above the GPU texture limit: tile. Split the projection into N x N sub-frusta by offsetting and
  scaling the projection (the same P-term override as zoom), render each tile, stitch on the CPU.
- **[I]** Screen-position effects (vignette, bloom, sun rays, screen-space reflections, the frame
  border) break across tiles. **[P]** For tiled shots: render 3D + depth-based effects per tile, then run
  the screen-space effects once on the stitched image at the end, or limit tiled shots to "no
  screen-space effects".
- **[P]** Writer: background thread (Switch and Vulkan already have one; PC `save_png()` moves to a worker).

### 2.8 Temporary picture overrides
- **[V]** `settings_apply()` saves settings.ini (`save_file()`), so anything that goes through the normal
  settings path is persisted.
- **[P]** A separate `PhotoLook` struct overlays the renderer's inputs while photo mode is active (the
  renderer reads `photo_look_or(g_settings.x)`), and a copy of `g_settings` is taken on entry and compared
  on exit as a safety check. Photo-mode values go to their own small file (`photo.ini`) only if the user
  picks "Keep these photo settings". Entering photo mode can also force the best quality the GPU can do
  for a still (TAA off, max scale), like a fidelity switch, without touching settings.ini.

### 2.9 Scenery outside the original view
- **[V]** Replay only has what the game drew; the game culled to its own camera
  (remaster-look.md: "moving too far can reveal missing scenery"). **[O]** Dolphin's free look has the same
  limit (research note).
- **[P] research option**: a guest-assisted redraw. Keep the game in its **own** pause, release the host
  hold, and turn the view matrix through the existing 818B5A40 hook (`cam_look_view()` style), so the
  game's own culling uses the photo camera. This writes guest RAM (the view matrix, which the game rebuilds
  every frame). Needs: proof that the game keeps drawing the 3D world while paused (Phase 0), RAMHASH
  equal from the first step after leaving, and checks that stage-section loading and sound do not change.

### 2.10 Menu, controller and keyboard, live preview
- **[V]** The prototype puts sliders inside the full F1 window, which covers the picture.
- **[P]** Our own compact panel drawn by the overlay (menu.cpp), docked to one side, half transparent,
  with tabs **Camera / Lens / Look / Light / Capture**; one button hides it for a clear view; every change
  shows live because the frame is redrawn each picture anyway. Photo input is read on the host
  (`input_sdl.c` / `input_hid.c`), never through `si.c`.

| Input | Controller | Keyboard + mouse |
|---|---|---|
| Move (flat, camera-relative) | Left stick | W A S D |
| Look | Right stick | Hold right mouse |
| Down / up | Left / right trigger (analogue) | Q / E |
| Roll / zoom | Hold L or R + right stick | Z / C, mouse wheel |
| Precision / fast | Click left stick | Shift / Ctrl |
| Reset camera | Click right stick | R |
| Take photo | X (Switch Y) | Space or F12 |
| Hide panel | Y (Switch X) | H |
| Panel tab / row / value | L / R, D-pad | Tab, arrows, Enter, mouse |
| Leave | B at top level, Start | Esc |

Touch (Android, Switch handheld): one-finger drag looks, two fingers move and zoom, buttons for photo,
hide and leave. **[P]** Entry: F1 > Picture > Photo mode (exists) and a shortcut (Select/Minus + click
right stick; F8 on keyboard, F9 is taken by Mark a problem).

### 2.11 Restoring the game exactly on exit
- **[V]** Today's exit path: clear `g_photo`, `g_ip_next = 0`, `g_hist_valid = 0`, `rt_host_pause(0)`.
  RAMHASH proved the race continues bit-identically.
- **[P]** On exit also: restore the `g_settings` snapshot if anything differs (and log it), drop the
  `PhotoLook` overlay, clear held photo buttons so the first game frame does not see a stale press (the
  guest reads pads only when it runs, but the overlay gate `g_gate` pattern in `close_menu()` should cover
  photo buttons too), resume audio.

## 3. Platforms

| Platform | Renderer | Photo Mode scope **[P]** | Notes |
|---|---|---|---|
| Windows | GL (`render_gl.c`) | Everything: bokeh DOF, 4x + tiles, lights, temporal and ray features off in photo | **[V]** prototype lives here |
| Linux / Steam Deck | GL (`render_gl.c`) | Same code as Windows; Deck: 2x max capture, cheaper DOF option | **[I]** Deck GPU is handheld class |
| macOS | none today | Not a target until a desktop build exists; it would use MoltenVK via `render_vk.c` like iOS | **[V]** no game build; **[I]** GL on macOS stops at 4.1 |
| Android | Vulkan (`render_vk.c`) | Camera, two-pass DOF, look, 1x-2x capture, touch controls, save via MediaStore | Weak phones (Mali, PowerVR): DOF off by default |
| iOS | Vulkan on MoltenVK | Same as Android; save to Photos needs a permission string | Not built in early phases |
| Switch | deko3d (`render_deko.c`) | Camera, two-pass DOF, look, 1x capture (2x docked if memory allows), SD card | Handheld GPU 614 MHz: keep the photo loop under its race cost |
| Switch 2 | Vulkan (`render_vk.c`, OunceVK) | Same as Android path | Not testable on hardware every release (Switch 2 notes) |

Aspect ratios: **[V]** the frame carries `wide_k`; **[P]** the photo camera never changes it, so 4:3,
16:9 and Fit to screen photos match the play view; an optional crop guide (rule of thirds, 16:9, 1:1)
is drawn by the panel only.

## 4. Online and determinism rules

1. **[V]** Off in any online session (`netplay_in_session()` refuses and ends it). **[I]** Lockstep: holding
   one machine stalls every machine, and the right-stick look is part of the shared simulation.
2. **[P]** Online lobby and menus outside races: also off (nothing to photograph; avoids edge cases).
3. **[V]/[P]** Read-only guest access. Only the Phase 6 research option and Step one frame change state,
   both explicit, both offline.
4. **[V]** Recordings (`SR_REPLAY`) and Time Attack upload runs: a host hold adds no steps, so they stay
   valid; Step one frame is disabled there **[P]**.
5. **[P]** Photo mode never touches `g_look` (cam_presets.c), so the right-stick look resumes as it was.

## 5. Challenges and risks

| Risk | Why | Mitigation **[P]** |
|---|---|---|
| Holes outside the original view | **[V]** culling by the game | Leash radius, honest note in the panel, Phase 6 research |
| Effects tied to the game camera (sun flare, sky, reflections, speed blur) look wrong when the camera moves | **[V]** some use the frame's sun / sky basis | Rotate host effects with `u_photo`; turn speed blur off in photo (already) |
| Transparent / billboard draws face the old camera | **[I]** billboards were built for the game view | Accept; note it; small leash keeps it subtle |
| Shader key growth on Switch | **[V]** Switch keys must only hold read bits | One uniform switch, no new keys; check `per_warp_scratch 0` |
| GPU memory for 4x / tiles | **[I]** large targets on phones and Switch | Per-platform caps; tiles instead of one huge target |
| Stale input on exit | **[I]** a held button leaks into the race | Gate buttons until released (as `close_menu()` does) |
| Audio artefacts during hold | **[I]** unknown mixer behaviour | Phase 0 check; fade out/in |
| Texture streaming while held | **[I]** HD texture packs decode on a worker; replay may show a texture finishing late | Harmless; captures wait one picture after the last upload |

## 6. Roadmap (each phase ends with a test)

Test basics for every phase **[V]** (project rules): offline scripted Metal City race, game AI drives
player 1 (`SR_POKEAT=...,5470:81A0D7FC:01,5600:81A0D7FC:01,5900:81A0D7FC:01`), `SR_NOGAMEPADS=1`,
`SR_MINIMIZED=1`, `SR_RAMHASH=8130` compared with `SR_RAMHASH_REF` against the same run without photo
mode. Keep a few small cropped pictures; delete run folders.

**Phase 0: measurements, no feature code.** Hole size at three offsets on three tracks (empty-sky pixel
count in `SR_PHOTO_TEST` captures); does the game draw the 3D world while its own pause menu is open
(draw count per picture with a scripted Start press); audio during a hold; cost of `execute()` replay on
OLED (handheld and docked, clocks stated) and S23. *Test:* numbers written into this file.

**Phase 1: shared core and the free camera (PC).** `runtime/src/photo_mode.c/.h` (state, rules
`photo_allowed()`, input mapping, springs, leash), `PcPhoto` moved there, `u_photo` matrix in gx.vert,
roll and FOV, compact panel, hide panel, shortcut, `SR_PHOTO_SCRIPT=<file>` (timed photo inputs).
*Test:* RAMHASH equal for all 8,130 steps with a 10 s photo session mid-race; two runs of the same
script give identical PNG hashes; the same script at 60 and 144 Hz ends at the same camera (logged).

**Phase 2: lens and look (PC).** Thin-lens DOF with autofocus, EV exposure, grade, vignette, grain, own
filters, `PhotoLook` overlay. *Test:* capture set (focus rider / near / far, f/2 vs f/16) checked by eye
once, then PNG hashes as regression; settings.ini byte-equal before and after; photo picture GPU time logged.

**Phase 3: capture quality (PC).** Offscreen 2x / 4x, tiling above the texture limit, screen-space effects
after stitching, worker-thread PNG, `photos/` folder, PNG text chunk (stage, character, settings).
*Test:* 4x tiled vs 2x single render, max pixel difference at tile seams logged; no photo-loop picture
over 50 ms while writing; RAMHASH equal.

**Phase 4: depth probe, Step one frame, polish.** Depth-buffer limits, Step one frame (offline),
toasts, player guide (plain steps, pictures). *Test:* scripted flight into a wall stops before it on three
tracks; Step one frame advances exactly one step (`g_game_frames_done` +1, RAMHASH of that step equals the
reference run's same step); user playtest (accepted only on the user's word).

**Phase 5: Switch, Android, Switch 2.** `u_photo` and replay loop in `render_deko.c` and `render_vk.c`,
two-pass DOF, HID/touch input, save paths (SD card, MediaStore). *Test:* Eden boot and one capture; OLED
hardware photo loop picture time and SD capture, race resumes (mode and clocks stated); S23 capture shows
in the gallery, RAMHASH equal; every dksh `per_warp_scratch 0`; Switch 2 build compiles.

**Phase 6 (research): full scenery and hiding riders.** Guest-assisted redraw (2.9) behind an
experimental switch; hide riders by tagging racer draws through the racer model hooks already used for
Player Entry (`gx_render.c` `pe_record`, `pe_models_frame`). *Test:* hole count drops vs Phase 0; RAMHASH
equal from the first step after leaving; with/without-rider captures on one track.

**Not planned:** poses, expressions, rewinding, photo mode online, stickers or frames from any other game.

## 7. Open questions for the user

1. Shortcut: Select/Minus + right-stick click (and F8), or only from F1?
2. Allow photos while the game's own pause menu is open (it is filtered out), or live race moments only?
3. Frames and stamps: wanted? Who draws them (art policy: no AI images)?
4. Step one frame: include it (it moves the race by 1/60 s each press)?
