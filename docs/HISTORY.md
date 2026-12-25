# History

Every dated session and hardware-test note, oldest first (2026-10-16 to 2026-10-25: [archive/history-2026-10-16_to_25.md](archive/history-2026-10-16_to_25.md)). New entries go at
the end. Don't read this file whole: `grep -n '^## ' docs/HISTORY.md` lists the entries; grep a date, an issue
number (`#11`), an address or an `SR_` variable to find the story behind it. Current status: ../STATE.md; durable
facts: REFERENCE.md (index of docs/notes/).

Legend: **[confirmed]** = verified directly; **[likely]** = strong evidence, not proven; **[uncertain]** = guess / needs work.
## 2026-10-26: GPU cost at stock clocks is the vertex shader (XF memory reads)
- **Dynamic resolution did not help [confirmed, hardware]:** at 0.5x internal resolution race frames still took 18-20 ms of GPU time, and the picture was much worse. Removed (with Auto's settle-on-30), see the commit "Remove dynamic resolution".
- **GPU cost test (`SR_GPU_AB=1`, render_deko.c) [confirmed, hardware, stock clocks, 1x, handheld GPU 384 MHz]:** per-frame GPU timestamps plus vertex/fragment shader invocation and primitive counters (`dkCmdBufReportCounter`). Race, ~25-35k vertex shader runs and ~2M fragment shader runs per frame: normal 11.7 ms; vertex shader with positions only (no lighting, no texgen) 5.2 ms; flat-colour fragment shader 10.9 ms; both 3.4 ms; no draws 1.1 ms. So about half the GPU time is the vertex shader's lighting/texgen, not pixels. Eden reports zero for all counters.
- Why [likely]: every XF memory word (matrices, lights) was two dependent loads: the chunk table (uniform buffer) and then the chunk pool in a storage buffer (global memory, long latency), with ~5,000 small draws a frame (a few vertices each), so latency is not hidden.
- **Fix:** each state's vertex shader gets its XF memory as one uniform buffer (`XF_UBO` in gx_common.glsl; `xf_image` copy in render_deko.c): chunks 0-3, 16-17 and 20-25 (0x300 words, 3 KB) packed per chunk table, read through the constant cache; matrix rows are one vector load. The shader is 53 KB instead of 118 KB (same 54 registers). The PC (GL) renderer keeps the chunk table + buffer texture. Picture identical in Eden (demo races, split screen).
- `SR_GPU_AB=1` now alternates every frame between the new shader and the old storage-buffer one (same picture) and logs the GPU time of each every 600 frames. Hardware numbers still to come.
- **Hardware result (hw32, stock clocks, 1x, 384 MHz) [confirmed]:** with `SR_GPU_AB` alternating per frame, races took 9.3-11.6 ms of GPU time with the uniform-buffer shader vs 12.9-15.6 ms with the old one (-27% in every race block); menus unchanged.
- **Next limit at 60 fps: the GP thread [confirmed]:** in the heaviest race views (5,000-6,000 draws, ~47k vertices) it was busy 17.9-19.1 ms per frame on core 2 (vertex decode ~7 ms, the rest of draw processing ~6 ms, command parsing ~6 ms), with game work 12-13 ms on core 0. The render thread's core 1 idles while it waits for the GPU.
- **Vertex decode helper (gx_render.c, `SR_DECODE_HELPER=0` turns it off):** draws' decodes are queued (FastPlan + a copy of the stream bytes) for a helper thread on core 1, below the render thread in priority; the GP thread decodes whatever is not started at draw done/tokens (BP 0x45/0x47/0x48), at the frame's submission and before the vertex array grows, so guest arrays are read no later than before. PC and Eden: same picture; Eden helper share ~30% of the decode, PC ~45%. Hardware numbers still to come (`[perf] draw processing parts: ... (+ X on the helper thread)`).
- **Hardware result with the decode helper (hw33, stock clocks, 1x, 384 MHz) [confirmed]:** the helper does 70-85% of the vertex decode (e.g. 7.4 of 9.2 ms); GP thread busy fell from 18-19 to 8-13 ms per frame in 4,000-5,000-draw views. **30 fps mode: a steady 30.0 in every race block** (GP 6-13 ms, GPU 7-15 ms, game work 10-17.6 ms per drawn frame, i.e. per two steps). **60 fps (original): 60 in views up to ~4,000 draws, 31-47 fps in 5,000-6,400-draw views** (user: "a trainwreck"; that mode also slows the game when late). There the game thread's own work is 13-19 ms per frame (game core samples ~25-30% in the idle loop `8000D460` OSEnableInterrupts from SelectThread, i.e. waiting for the next retrace after missing one; GX FIFO path ~4%), with GP 12-17 ms, GPU 12-15.6 ms, and core 1 (render thread 10-14 ms incl. waits, helper 8-11 ms, audio 1.7 ms) also full. [likely] Holding 60 at stock in the heaviest views needs the game thread's work cut by ~20% (recompiled code), as well as the GP thread and core 1; 30 fps is solid.

## 2026-10-26: register summaries at calls (game-thread CPU)
- Hardware (hw33, stock): in the busiest 60 fps views the game thread's own work is 13-19 ms per frame; the profile is flat (game code; the hottest are the SDK's PSVEC/PSMTX routines at 8004C58C-8004D09C, a few % each).
- Call overhead in the generated code: before a call the caller wrote back every register it had changed, after it re-read every volatile register it uses (e.g. a PSVECNormalize call site stored 14 and reloaded ~40 values).
- **Register summaries** (leaflocal.py `summarize`/`solve_summaries`, gcrecomp.py `compute_summaries`; `RECOMP_SUMMARY=0` off): per function, every GPR/FPR it or anything it calls/jumps/falls into mentions. A call to a summarized function writes back only dirty registers in the summary (the rest stay dirty in locals) and re-reads only volatile ones in it. **r1 is always in a summary**: interrupts delivered at a callee's entry put their frame just below the struct's r1 (sched.c make_irq_cpu). No summary (full sync as before): indirect calls (ppc_dispatch), native replacements, instruction hooks, unknown instructions, rfi/mtmsr/sc/trap, NO_ABI context switches, or any callee without one. Falling through counts only if the last instruction is not b/blr/bctr/rfi. 2,310 of 5,208 functions get one. Safe because each guest thread has its own Cpu and interrupts run on a copy (sched.c).
- Checking build `RECOMP_SUMMARY_CHECK=1` (ppc.h `ppc_sum_poison`/`ppc_sum_check`): around every summarized call, every register outside the summary (but r2/r13) gets garbage in the struct and is checked/restored after. PC: attract demo (title, 1P and split-screen races) and a scripted menu route (menus, loading, a race, pause menu): no reports, pictures correct [confirmed]. Eden (normal build): races correct. Hardware speed not measured yet.
- **More per-access/entry savings (same session):** ppc.h declarations get hidden visibility (`#pragma GCC visibility push(hidden)`): the PIE build read g_ppc_cur_fn / g_ppc_cur_lr / g_ppc_trace / g_core_preempt through the GOT at every function entry (one extra dependent load each). `PPC_IS_MMIO` is now `(ea >> 27) == 0x19` (same range 0xC8000000-0xCFFFFFFF): the old `ea - 0xC8000000 < 0x08000000` needed a 32-bit constant and an add per access. Switch game code text 20.50 -> 19.09 MB. gx_pipe_write has a fast path for plain 4-byte pipe stores (no BP prefix pending, no burst completed): most of the ~50,000 stores a busy frame makes skip three calls. ppc_unimplemented/ppc_trap (rt_fatal) no longer deny a register summary.
- **Measuring these locally does not work [confirmed]:** PC (exact host profiler, busy samples over VI fields 8000-16000 of the attract demo) and Eden (game-core busy share per 10 s, game work per drawn frame) show the same numbers with and without the changes (within ~1%). The PC/JIT costs of extra loads/stores/conversions are small; the Switch's A57 at 1 GHz is the only meaningful measure. The hardware `[profile]` is "last function entered", so a caller's work after a call is charged to the callee: the PSMTX/PSVEC routines (8004C58C PSMTXConcat?, 8004CF6C PSVECNormalize, 8004D00C PSVECCrossProduct, 8004D048 PSVECDistance, 8004CAE0, 8004CFC8 PSVECMag) look like 10-23% of busy race time there but are ~2% on the PC's exact profile. Native versions were considered and left: bit-identical results need the same frsqrte/round25 sequence, so only the call overhead would go (~1%).
- Remaining larger idea (not started, risky): keep FPRs that only ever hold single-precision values as `float` locals (singleflow already knows most operands), removing the double<->float conversions of every single-precision op and load.
- **Single-precision ops in float (singleflow.py `RECOMP_FLOAT=1`, off by default) [confirmed identical, no gain]:** `to_single(A op B)` (+ - * /, both halves known single) as `(double)((float)A op (float)B)` is bit-identical (double > 2*24+2 bits; `RECOMP_FLOAT_CHECK=1` on PC: demo + menu route, 7,379 sites, no differences), but GCC keeps the register locals as doubles: one hot file had 5,328 fcvt vs 5,263 without. Needs float-typed locals to pay off.

## 2026-10-26: specialized shaders stopped matching after the second demo race
- **Hardware (hw34, hw35, stock clocks, handheld 384 MHz) [confirmed]:** GPU time per frame jumped about a minute in (second attract-demo race) and stayed high: the same menu screen (29 draws, ~3M fragment shader runs) took 2.8 ms before and 41.5 ms after; races 9-13 ms before, 37-50 ms after (18-20 fps). Not heat or charging (hw35 was on battery). The `[deko3d]` line showed why: "specialized shaders for 1680 of 1680 states" before, "0 of 45070" after: every state fell back to the ubershader.
- Cause: the specialization key (gx_shader_key.c) included each stage's konst color/alpha selects (BP 0xF6-0xFD) whenever the stage existed. Some material sets stage 0's konst alpha select (0xF6 0x000064 -> 0x003864) and the game never clears it, so every later key differed from the table. Same for indirect references/scales (0x25-0x27) of indirect stages not in use.
- **Fix:** a stage's konst color select counts only if one of its color inputs is KONST (14), the alpha select only if an alpha input is KONST (6); 0x25-0x27 keep only the bits of the first `nind` indirect stages. The shader reads those bits nowhere else, so specialized shaders are unchanged for the states they cover. gen_shaders.py applies the same masks to recorded key files and recomputes the hash (checked: same hashes as gx_frag_key for all 38 old keys), so old key files still work. The 30 new keys hw34/hw35 recorded collapse to 3 new ones (table 38 -> 32 entries).
- **Hardware result (hw36, stock, battery, attract demo past the point where hw35 broke) [confirmed]:** specialized shaders for 2,563,268 of 2,563,268 states; GPU 7-13 ms per race frame for the whole run (hw35: 26-47 ms). In 60 fps mode, the busiest views now sit at 30 because of the game thread: game work 15-21 ms per drawn frame at 5,000-7,000 draws (GP 10-19 ms, GPU 11-17 ms). Game work at matching draw counts is about the same as hw33/v0.3.1, so the register summaries / visibility / MMIO changes show no clear gain on hardware either [likely, few samples].
- [likely] This also hurt the hw33 "60 fps trainwreck" result and any long session since the table was built; earlier per-change hardware comparisons that ran past the first demo race are suspect.

## 2026-10-26 (night): blue tint (#11) investigation, in progress
- Fresh Dolphin reference: `-b -e <iso>` with no input, unthrottled, AVI dump (mpeg4 40 Mbit/s, 1x): the first attract-demo race (Metal City) is at Dolphin frames ~8800-12300 (countdown at ~8800). PC runs are not frame-deterministic (the demo starts at different presented frames between runs), so compare by averages or by timer, not by frame number.
- Average colours over the race [confirmed]: whole scene PC 90/106/121 vs Dolphin 91/106/119 (same); area around the player character PC 98/111/120 vs Dolphin 113/123/133 (PC ~13% darker, slightly bluer). Matched pair (timer ~4.5 s): PC Sonic looks washed out, red shoes pinkish-blue, gloves bluish, as if a see-through cyan layer were drawn over him; Dolphin's are vivid.
- `SR_SKIPSAME=8400,250` (one PC frame): removing draws 3500-3749 removed a translucent cyan/green layer over the lower screen that also hid rings and COM markers behind it (Dolphin shows grey track there). Sonic himself was in draws 4750-4999, the board in 4500-4749. Next: `SR_SKIPSAME=8400,25` with `SR_GXDEBUG=8400` (block cap raised to 400 in render_gl.c) to find the exact draw and its state (blend, z, texture: likely a copy texture or the speed-blur overlay), then compare with Dolphin.
- 2026-10-29: `SR_SKIPSAME=8400,25` (4172 draws that run). Largest change: block 164 (draws 4100-4124), which holds the speed-blur overlay: one 18-vertex draw sampling the half-size RGB565 copy of the previous frame (copy exec 010243, 640x480 -> 320x240 in a 512x256 texture; color = tex x vertex colour, alpha = vertex alpha, SRCALPHA/INVSRCALPHA), followed by the one EFB->texture copy of the frame, then the HUD. Removing it makes the scene sharper and more vivid. The copy texture itself looks right (dumped with `SR_GLTEXDUMP=114C6A0`). Blocks 128-131 (draws 3200-3299) are additive particles (32x32 textures, ONE/ONE and SRCALPHA/ONE); removing them lowers G/B a little (the cyan trail/jet). [likely] the tint is the overlay and/or these particles, not fog: fog-amount view (`SR_TEVDEBUG=10`) shows little fog near the camera. [uncertain]
- Caveat [confirmed]: `SR_SKIPSAME` repeats re-run the frame's EFB copy, so the blur overlay feeds back from repeat to repeat (single-draw skips show a decaying difference 6.6, 3.0, 1.5, ... from the first repeat). Differences after the overlay draw are only meaningful relative to each other. `SR_SKIPSAME=N,STEP,FIRST` now starts at draw FIRST.
- Next: make the repeats restore the copy texture (or skip the copy) so single-draw skips are clean; then check the overlay's vertex alpha over the whole quad strip against Dolphin (Dolphin frame dump, same kind of scene), and the particles' texture format/alpha decode.

## 2026-10-29: #11 at Player Entry; scripted input for Dolphin; Switch driven over Wi-Fi
- **Reference frames from the original game in Dolphin, scripted** [confirmed]: hand-made .dtm movies are ignored by this Dolphin (no error, no input), so `tools/dolphin_dsu_input.py` is a DSU (cemuhook) server that Dolphin's DSU client reads as a controller (timed presses; device `DSUClient/0/Script`; Start = Options, A = Cross; face buttons need the analog bytes too). Route to Player Entry from an empty memory card: Options every 1.5 s for 20 s, then Cross every 2.5 s; Player Entry with Sonic at Dolphin frame ~2590. `GFX.Settings.DumpTextures` via -C dumped nothing (game or FIFO).
- **Player Entry** (PC route: START at 300/600/900/1200, A at 1500..3300 every 250-300 fields; Player Entry from ~3200, timing drifts): every draw is a 6-vertex quad with lighting off (channel ctrl 0x441); Sonic is a CI8 256x512 sprite with an RGB5A3 palette (texture 0xC6A580), not a lit model. Whole screen [confirmed]: Switch (switch-remote screenshot) 119/130/145 vs real game 119/130/146; Sonic's blue areas Switch 33/75/144, PC 35/80/148, real 26/65/135 (~8 lighter), reds equal. Dolphin replaying our frame (`SR_DFF=4000,3`) draws it like we do. So at Player Entry we match the real game within a few percent; the slight lightening of the sprite is unexplained (palette snapshot timing or a pulsing highlight are possible). [uncertain whether this is what the user sees]
- Hardware is now reachable from the PC (switch-remote MCP: buttons, screenshots, FTP); Player Entry screenshot taken that way on the overclocked Switch.
- **Found it [confirmed, hardware]: the tint is the Switch's vertex lighting.** Player Entry, two more A presses ("Are you ready?") shows the lit 3D model: on the Switch white gloves/shoes were cyan and skin olive; PC and the real game (Dolphin, same screen via tools/dolphin_dsu_input.py) were correct. Steps (each a hardware run driven over Wi-Fi with switch-remote; test builds via the new `SR_DK_DEBUG_TEV=<view>` build-time variable of tools/embed_shaders.py, which fixes a SR_TEVDEBUG view on in the deko3d shaders): `SR_NOSPEC=1` still teal (not the specialized shaders); `SR_GPU_AB=1` teal in both XF paths; view 2 (stage-1 texture) black, so not the shine texture; view 1 (lit colour 0): PC grey, Switch teal with r/g ~0.44; temporary views showed the material, ambient and light-colour registers correct on the Switch and the material white, so the error was inside `lights()`; a view returning `vec4(lights(...), flag)` also got a wrong `.a`, i.e. uam mixed vector components there.
- **Fix (gx.vert `lights`):** returns the clamped vec4 sum (callers take `.rgb` / `.a`; no `alpha ? vec3(sum.a) : sum.rgb`), and the loop accumulates only the lights' part in a vec3 + float with no `continue`, the ambient added after the loop. The vec4 return alone was still teal on hardware; the loop change fixed it (so the miscompile involved the vec4 running sum seeded with the ambient and/or the `continue`). [confirmed] on hardware (overclocked): "Are you ready?" Sonic matches Dolphin (white gloves, red shoes, tan skin); race at Metal City: Shadow and Cream correct, 59.9 fps at the countdown. PC unchanged (same screen). GPU cost of the new loop not measured (no visible fps change).
- Rule of thumb added to the uam list: in vertex shaders, avoid loop-carried vec4 accumulators seeded from a parameter, and `continue` in loops that accumulate vectors.
- Other: Switch env.txt lines may be up to 1024 characters (SR_INPUT scripts); SR_INPUT itself is PC-only, so Eden can't follow scripted routes yet. Eden crashes (divide by zero) when started minimized; `-WindowStyle Hidden` works.

## 2026-10-29: setup fails under a non-English Windows user name (GBAtemp report)
- **Report [confirmed from the log]:** the player's Windows user folder has non-English letters (a Turkish dotted capital I and a c-cedilla); the setup reached step 6 and every ninja command failed with `CreateProcess failed: The system cannot find the file specified`, with those letters mangled in the printed tool paths. ninja passes commands to CreateProcessA (the 8-bit ANSI code page), which can't carry such letters; the tools folder defaults to `%LOCALAPPDATA%` (under the user name), and the release folder was under Downloads.
- **Fix:** setup.ps1 uses `%SystemDrive%\SonicRidersTools` when the default tools path has non-ASCII (as it already did for spaces) and stops at the start with a clear message when the release folder's path has non-ASCII (the compilers run there; not tested whether they would cope); configure.py's `cmd_path` prefers ASCII paths (a relative `../../AppData/...` avoids the user name) and configure refuses to write a build.ninja that still has non-ASCII. README-FIRST and docs/INSTALL.md say to extract to e.g. `C:\SonicRiders`. Not tested on a machine with such a user name. Workaround for v0.3.3: extract to `C:\SonicRiders` and run `setup\setup.ps1 -Target switch -ToolsDir C:\SonicRidersTools`.

## 2026-10-29: online play, phase 1 (determinism): SR_DETCLOCK
- Design and constraints (one player per machine; PC-Switch cross-play) in docs/ONLINE.md; its "Determinism: findings" section is the detailed log of this work.
- Sources of run-to-run differences found, in order [confirmed with SR_RAMHASH / SR_RAMDUMPAT two-run diffs]: the host clock read by the game (OS start time, alarms, disc timing); disc completion timing (a REL chunk loaded by frame 2 in one run only); retraces landing mid-frame (the game's frame multiplier 0x8021BBF4 was 3.0 in one run, 1.0 in the other, after slow frames); background loading finishing on different frames; audio running on the host clock (the pre-race intro waits on audio).
- All of these have a deterministic replacement under SR_DETCLOCK=1 (cpu.c, di.c, si.c, input_sdl.c, vi.c, dsp.c, sched.c, frame_pacing.c), off by default; normal play unchanged ([confirmed] PC race at 60 fps; Switch build compiles, not run).
- State: first frames identical; race scene starts within 1 frame between runs; the race diverges later than before but not yet zero. See docs/ONLINE.md "Next".
- Remaining nondeterminism before races: the loading path's frame end busy-waits on the retrace count in the game's 30 fps mode (not an EFB wait, as first written); handled now. Race scene starts on the same frame in both runs; the race itself still differs intermittently. Details in docs/ONLINE.md.
- 2026-10-29 late: SR_DETCLOCK idle ticks (vi.c det_idle_tick) and SR_RAMDUMPKEY_AFTER. Race scene starts within 0-1 frames; race data identical through a whole race in one pair of runs, not reliably. Assessment and the two ways forward in docs/ONLINE.md.

## 2026-10-30: SR_DETCLOCK reaches whole-run determinism on PC
- User chose "make the race deterministic, sync at the race start" (docs/ONLINE.md way (b)). Measuring race state showed the race only differs because loading and the menus do, so the remaining sources were found and removed instead; the whole run is now deterministic.
- [confirmed] PC, scripted route to a 1P Metal City race with steering in the race: two runs give identical SR_RAMHASH checksums of all 28 MB on every one of 7633 frames (boot to race frame ~2400); six runs (two with SR_GPSLOW=4, a 4x slower GP thread) are identical at the race start. Normal mode (SR_DETCLOCK off): PC race 60 fps; Switch build compiles, not run.
- What was still host-timed, and the fix (all only with SR_DETCLOCK=1):
  - Frame pacing (frame_pacing.c): its skips, "30 when busy" switch and late presents follow the host's timing and change the game's step (8021BBF4) -> bypassed; the game's own frame end runs, including its own 30 fps mode while loading.
  - Retrace handover (vi.c det_raise): only at a quiet point (det_quiet): no interrupt handler running (sched.c g_irq_running), and either the OS idles or the running thread sits in a known wait loop. Code patches mark the loops (patches.txt): the frame end's retrace-count loop 800061C8 (g_det_spin) and the REL streaming loader's eleven disc-data loops in 819594F4 (g_det_lspin). Before, a retrace could land while the loader thread (81A93E80) was decompressing, so loading progress per frame (and the heap layout at the race) depended on the host.
  - The main thread can be "current" while already asleep in VIWaitForRetrace (OSThread.state 4 at +0x2C8): counted as asleep.
  - GPU: draw-done/token interrupts AND the PE token/status registers they change are held and applied at a quiet point, or when the game reads a PE register (after the GP drained) (gx_fifo.c gx_det_deliver). Interrupt handlers can write GX commands while the CPU idles: the write-gather buffer is flushed after delivery when idle (sched.c deliver).
  - Idle ticks (game time passing while everything is blocked): exact condition instead of "frames stopped for 3 fields": OS idle, no handler running, nothing ready, no disc read, no GP work or held PE update, no undelivered interrupt. Allowed from boot (det rules no longer wait for the first frame end).
  - Backstops: the retrace backstop stays away while the GPU has queued work (the first frames wait ~300 ms for the GL context) and gives a running main thread 2 s; the alarm (decrementer) host-clock backstop only fires when game time stands still (vi_det_time_moving).
  - Audio: the per-frame AI quota takes the block size from the game's registers, not the host audio thread's copy. AISCNT and the VI beam position (VCT/HCT) follow game time.
  - Controllers: ports are fixed for the run (port 0, or SR_PADS) instead of live hot-plugging; a gamepad found by SDL a moment later changed the OS controller-type detection (`Type`, 80122014) and moved the menus by a frame.
- Tools: SR_RAMHASH_BLOCKS=<from>-<to>[,..] (hash only those MB, "none" = step/key only), SR_RAMDUMPKEY takes a list; [det] logs: backstop details (idle-condition parts, the thread's call chain logged by itself, sched.c g_det_bt_req), "held for thread" samples, threads running at handovers, alarm backstops.
- Build note [uncertain]: after editing config/GXEE8P/patches.txt, `ninja` twice reported nothing to do; running `python tools/recomp/gcrecomp.py config/GXEE8P baserom build/gen` regenerated the code.
- Next: the same check PC vs Switch (cross-play: floating point), then input recording/replay (phase 2).

## 2026-10-30 (later): PC = Switch under SR_DETCLOCK
- [confirmed] Same scripted route (menus, then steering in a 1P Metal City race), SR_DETCLOCK=1, both machines on the same memory card image: all 7700 frames (boot to race frame ~2550) have identical checksums of all 28 MB on PC and on the Switch (overclocked, hashing slows it to ~28 fps, which does not matter in this mode); two Switch runs and two PC runs, all four identical; no backstops. Floating point needed nothing: x86 and ARM gave the same bits for this route. Normal mode unchanged (PC race 60 fps with SR_INPUT through the shared script code).
- What differed, how it was found, the fix:
  - Save data: the game reads its memory card at boot (~frame 102) and the two machines' saves differ -> SR_CARD=<file> (both targets) points both at the same card image. Online play needs the same save on every machine (or a fixed one): an open item for phase 3.
  - GPU speed leaked into the order of interrupts: the retrace/audio handover did not wait for the GPU, so on the slower Switch an audio interrupt came ahead of a draw-done token the PC had delivered (and fast/slow GPUs grouped several token/finish results differently). Now every handover first waits until the GP has done all queued FIFO work and hands its results over (vi.c det_raise; the retrace thread's own delivery also only with the queue empty).
  - The game's idle loop (SelectThread) enables interrupts once and then spins: the idle handover in sched.c ran only on entering idle, and the retrace thread handed things over while idle in its own order. Now, with SR_DETCLOCK, sched.c det_idle stays in the idle loop and hands everything over from the game thread, one kind at a time: GP results (after the queue drained), commands still in the gather buffer, a disc command, then vi_det_idle (audio, the main thread's retrace, idle ticks). The retrace thread only counts due retraces while the CPU idles.
  - The backstop's 10-field limit fired on the Switch's slower boot while a background thread was busy: 12 s while any game thread runs outside the known wait loops.
- Tools: SR_INPUT now works on the Switch (runtime/src/input_script.c, shared; env.txt lines up to 8 KB); RAM dumps go next to the log on the Switch; SR_RAMHASH_SUB=<block> (64 checksums of 16 KB inside one MB); SR_RAMHASH_REF=<other machine's hash log> (compares every frame and dumps RAM where a block first disagrees, SR_RAMHASH_REF_DUMPS, default 3: catches a difference that moves each run); SR_DETTRACE=1 logs every interrupt raised/handed over and every disc command with the game frame and where the game was (two machines' traces show the first event that lands differently; compare the I/D lines).
- Switch notes: the log file is locked while the game runs (FTP read fails) and a read held open at launch made the game skip its log and env.txt; SR_WATCHDOG's exit ends in a system error screen on the Switch (closing from HOME is fine).
- Next: phase 2 (record a session's inputs per frame and replay them; two copies in lockstep on one PC), the save-data rule for online.

## 2026-10-30 (evening): online play phase 2: recording, replay, lockstep on one PC
- New runtime/src/netplay.c: the controllers the game sees each frame (si.c si_det_latch -> netplay_latch) are live, recorded (`SR_RECORD=<file>`), replayed (`SR_REPLAY=<file>`) or exchanged in delay-based lockstep with another copy (`SR_NET=host:[<addr>:]<port>` / `join:<addr>:<port>`, `SR_NET_DELAY` (host, default 4), `SR_NET_TIMEOUT` (default 10 s)). They turn SR_DETCLOCK on (cpu.c ppc_detclock_force). Frames = frame ends (latches), not ppc_detclock_steps(): idle ticks move the step without a frame end. Format, protocol and rules in docs/ONLINE.md.
- Rolling state checksum: each frame end hashes 1 MB block (frame mod 28) (frame_pacing.c ram_block_hash, at the point where SR_RAMHASH hashes). In recordings (replay checks itself) and in every lockstep packet (last 8). Desync -> both machines log it and show a banner (new overlay_set_banner, menu.cpp), session ends, game goes on alone. `SR_NET_TEST_DESYNC=<frame>` flips a byte of DOL code (unused by the recompiled game) to test it.
- Joining checks protocol, build string (g_build_version) and the memory card checksum (exi.c exi_card_hash); in a session card writes stay in memory (exi_card_volatile). Windows: ws2_32 linked (configure.py), SIO_UDP_CONNRESET off; Switch: socketInitializeDefault() only when SR_NET is set (compiles; not run on hardware).
- [confirmed PC] record/replay 7700 frames identical (full SR_RAMHASH), also with SR_GPSLOW=4; lockstep host+joiner on 127.0.0.1 identical all 7700 frames, byte-identical recordings, offline replay of the session identical; desync, connection loss and wrong-save refusal behave.
- [confirmed PC] Determinism fix found by the replays: game memory block 26 (thread stacks) differed for 4-8 frames during loading in about half the runs (whole-RAM checksums of all other blocks equal). SR_DETTRACE showed a PE token handed to the REL loader thread (81A93E80) "just resumed" in one run and in the idle loop in the other. Two causes: (1) host-side hand-overs trusted the loop marks (g_det_lspin / g_det_spin), which stay set while the thread is switched out, so a hand-over could land as the thread came back and left the loop; (2) at a loop, GPU results were handed over only if the GP thread had already drained, so the outcome followed the GP thread's speed. Fix: the loop heads call vi_det_loop_point() (patches.txt) on the game thread, which waits for the GP to drain, then hands over GPU results, or det_raise (disc, audio, retrace); det_quiet() accepts the loop cases only from there (g_det_at_loop). Two parallel recordings (one with SR_GPSLOW=4) identical on all 7700 frames afterwards. The game's results changed from frame 49 on only in block 26 (where handlers' stack frames land), as expected.
- [confirmed Switch] the PC recording (rec of the det route) replayed on the Switch: all 7700 frames' SR_RAMHASH equal to the PC's, replay self-check equal on all 7920 frames, no backstops (so PC = Switch holds with vi_det_loop_point).
- Not done: more than 2 players, a 2P race route for the lockstep test (player 2 is connected but not racing in the current route), own view full screen (phase 3), the save transfer (proposal in docs/ONLINE.md, waiting for the user).

## 2026-10-30 (evening): performance test (SR_PERFTEST, tools/perf_test.py)
- After SwitchWakerHD's perf_test, simpler: `SR_PERFTEST=1` (runtime/src/perftest.c) boots on a fresh card in memory (exi_card_volatile; the player's save untouched), feeds neutral controllers (si.c get_pad) except START at fields 1500-1509 (skips the intro movie), and measures the attract mode's two demo races (found by running with no input: after the title the game plays Metal City 1P, back to the title, then a 2P split-screen race; scene counter 8021BB64 resets per scene), scene frames 240-2039 of each: speed (scene frames/s), steps/s, fps, game-thread ms per step (hle_frame_end exit -> next entry; hle_frame_end now wraps frame_end_body). Writes perftest.json (PC build/, Switch next to the log); PC exits, Switch shows a banner. Normal pacing (not SR_DETCLOCK: its GPU waits would change the numbers).
- tools/perf_test.py run (PC, N runs) / show (perftest.json files, e.g. from the SD card, or records) with --save and --expect (SLOWER when speed/fps -1.0 or game ms +10% and +0.2). docs/PERF.md; records in perf/results/.
- [measured] PC, 3 runs (188 s each): both scenes 59.9 speed/fps, game thread 2.4 ms mean (2.33-2.51 across runs), p95 4.3.
- [measured] Switch (overclocked, frame rate Auto), 1 run via env.txt (switch-remote): demo_1p speed 59.95, fps 58.1, game thread 13.5 ms (p95 16.6, 77 steps > 16.7 ms); demo_2p (Splash Canyon split screen, seen on screen) speed 59.94, fps 56.4, 13.7 ms (p95 18.7, 385 over). Records perf/results/2026-10-30-{pc,switch}.json.

## 2026-10-30 (night): unlock flags; the generated online save
- Save-data rule for online decided by the user (docs/ONLINE.md "Save data for online races"): a generated save with
  everything unlocked, built in memory on every machine, nothing written to anyone's card.
- **The game's save data** [confirmed]: one card file `SONICRIDERS_GAMEDATA_01` (GXEE/8P, 1 block); comment and
  banner/icon first, game data from file offset 0x1440 to 0x1B50. In memory the game keeps it in one struct at
  **81AAD000** (= file offset 0x1460; 0x6F0 bytes; the code forms the address as lis 81AB / addi -0x3000). It lies in
  _Main.rel's data, so its initial values (the new-game defaults) are there from boot (seen at frame 50); on the det
  route the card's copy is applied between frames 1300 and 2000 (after the file screen).
  How found: located the save's bytes in RAM dumps (SR_RAMDUMPAT) before/after the card is read, then a small
  scanner over the recompiled code's instruction comments listed every load/store off 81AAD000, and the readers were
  disassembled (devkitPPC objdump on words rebuilt from build/gen comments). Flag meanings checked by setting them in
  memory at a fixed frame (new SR_POKEAT) and looking at the select screens.
- **Unlock flags** (offsets in the struct at 81AAD000):
  - +0x004..+0x013, 16 bytes: the tracks, 1 = unlocked [confirmed: all 8 track slots and both courses of each
    (e.g. SEGA Carnival / SEGA Illusion) selectable]. A new game has the first five (Metal City .. Sand Ruins).
  - +0x3A0 + c, c = 0..16: the characters, read as "== 1" [confirmed: all 16 Player Entry slots, no "?"]. A new game
    has 0-6 (Sonic, Tails, Knuckles, Amy, Jet, Storm, Wave). 17 entries for 16 slots: the extra one is probably Super
    Sonic [uncertain].
  - +0x348 + i: gear, bit 0 = owned [confirmed by the code (gear selector at 81999080) and by cycling Sonic's gear:
    High Booster, Auto Slider, Powerful Gear, Fastest, Turbo Star, Speed Balancer, Blue Star II, Access, Beginner,
    Accelerator, Trap Gear, Light Board, Slide Booster, Legend]. The selector walks a 54-entry table at 819D55F8 of
    (u16 flag index, s16 character): flag index 0 = a character's own gear, available when that character is
    unlocked; the others use flag indices 1-24, 40-49 and 70-75. Saves also hold the value 2 here (bit 1: unknown,
    perhaps "seen in the shop").
  - +0x002: read as "== 1" for one course in the mode menus (819952E8 and three similar readers) [likely an unlock;
    which one is uncertain]; set too.
  - Not unlock flags: +0x3BA.. time records (0x112C = the 43"96 best lap shown) [likely]; +0x6B8 0x07D0 = 2000,
    perhaps the ring total [uncertain]; missions / story progress (mostly zero in a new game) not mapped.
- **Online save** (netplay.c, exi.c, main.c): `SR_NET`, or `SR_ONLINE_SAVE=1` (offline, with SR_RECORD; the
  recording's flag 2 makes its replay use it), gives slot A a freshly formatted card in memory (`exi_init(NULL)`;
  fixed contents under SR_DETCLOCK: fixed RTC and SRAM) and never opens SR_CARD / the player's card file. The game
  shows its NEW GAME screen and asks to create game data (the det route's A presses answer Yes and still reach Track
  Select at the same frame). `online_unlock()` sets the flags above at every frame end, before the state checksum:
  idempotent with how the game reads them, and it also covers the game resetting the struct on the NEW GAME path.
  The host's memory-card check is gone (protocol 2; exi_card_hash / exi_card_volatile removed; the perf test uses
  `exi_init(NULL)` too).
- New tool: `SR_POKEAT=<frame>:<addr>:<hex bytes>[,...]` writes guest memory at the end of that frame (frame ends
  from 1, as SR_SHOTSTEP); deterministic, unlike SR_POKE (per present, one byte).

## 2026-10-30 (night): phase 3 start: 2P race route, own view, PC vs Switch NaN sign, first PC-Switch session
- **The det route does not reach the race on the online save**: with every track unlocked, Track Select asks for
  the course (Metal City / Night Chase), an extra A, so the old route stops at gear select and its "race" input cycles
  gear. The first lockstep test on the online save (7,700 identical frames) was therefore menus only. New 2P route
  (scratchpad mk2p.py; not in the repo): player 2 joins at Player Entry (2.A), picks Knuckles, both confirm, START at
  4700, race from ~5900; in the race the stick is held forward (SY=100: on foot to the start line, d-pad alone left
  the racers standing) and steers with SX, A taps. [confirmed] lockstep on one PC 8,400 frames identical (~2,400 race
  frames, both players moving), byte-identical recordings, offline replay self-check all 8,580 equal.
- **Own view** (gx_render.c note_split_view / copy[11], render_gl.c, render_deko.c, netplay_view_player, SR_VIEW):
  2P race frame viewports [confirmed SR_GXDEBUG]: 3D in two 640x240 viewports (scale 320/-120, top at y 0, bottom
  at 240, perspective), 2D HUD in full-screen orthographic viewports (the track map straddles the split line). The
  local player's half is shown scaled uniformly (8:3 at a 4:3 display). [confirmed PC screenshot, SR_VIEW=2: menus
  whole, race shows Knuckles' half]. Switch backend compiles, not looked at on hardware yet.
- **PC vs Switch differ by a NaN's sign** [confirmed, RAM dumps at frame 6918 from both]: details in docs/ONLINE.md
  phase 3 status. Tried and reverted: canonicalizing at stf32/stf64/psq stores on x86 (changed real FFF8000000000000
  data at boot: 138 words). Needs the creation-site fix (phase 4). Also seen: x86 vs ARM agree on fctiwz/psq quantize
  of NaN (both 0 / 0x80000000 paths), not verified exhaustively.
- **First PC-Switch session** [confirmed]: Switch `SR_NET=host:7777` (env.txt, with the route's player-1 part in
  SR_INPUT), PC `SR_NET=join:<switch ip>:7777` (player 2). Joined at once; full SR_RAMHASH equal on both for frames
  0-6917; desync found by the Switch at 6919 (block 3, the NaN), session ended on both with the banner; the Switch
  showed player 1's half full width. One `[det] alarm backstop` on the PC at frame ~1743 during a 585 ms PC stall
  outside net_frame (keepalive not called), harmless that time; open item in docs/ONLINE.md.
- Switch-remote notes: HOME tiles wrap (LEFT from the first tile goes to All Software); the game tile asks "Who is
  using the software?" first (A picks the first user); presses can be dropped, so check with a screenshot.

## 2026-11-03: Android port planned (branch `android`); online play paused
- Online work recorded as paused in STATE.md on `main` (phase 3 next steps: PC-PC and Switch-Switch sessions, then
  the phase 4 NaN-sign fix on x86). Branch `android` created from it.
- `.gitignore` and `tools/check_no_game_data.py` refuse Android outputs: `*.apk`, `*.aab`, `*.apks`, `*.idsig`,
  `*.so`, `*.dex`, `*.spv`, keystores (`*.keystore`, `*.jks`), `android/app/build/`, `.gradle/`. [confirmed: guard
  test on sample names]
- docs/ANDROID_PLAN.md from reading the code: SDL2 covers window, audio, input, lifecycle and paths on Android;
  `platform_host.c`'s POSIX branch, `memory.c`'s mmap branch and `netplay.c`'s POSIX sockets carry over
  [confirmed by reading]; `profile_win.c` is Windows only. Recommended renderer: Vulkan ported from `render_deko.c`
  with SPIR-V built from the shared GLSL [likely; to be confirmed by M1's GLES vs Vulkan draw-cost measurement].
  Nothing built or run for Android yet.

## 2026-11-03 (later): Android milestone 1: toolchain, probe APK, GLES vs Vulkan on the S23 Ultra
- Setup `-Target android|all` (`-Abi`, `-Install`, `-AcceptAndroidSdkLicense`; `-Yes` never accepts the license):
  Google's packages straight from dl.google.com (SHA-1 matched Google's manifest, SHA-256 pinned), Temurin JDK 17,
  SDL2 2.32.10 source. `configure.py --target android` hands off to `tools/android_build.py` (no Gradle). The probe
  APK (`tools/android/probe/probe.c`) reports system/CPU/GPU facts, plays a tone, logs input and measures draws.
  [confirmed] setup run end to end; host-mingw and switch still build.
- Emulator (x86_64, headless, WHPX): probe runs; ES 3.2 context refused (EGL_BAD_CONFIG), so the probe falls back
  to 3.1/3.0. [confirmed]
- **S23 Ultra, Android 17** [confirmed, one run]: GLES 8.06 ms vs Vulkan 2.00 ms CPU per frame of 7,000 draws ->
  Vulkan is the renderer. dualSrcBlend, EDS1/2, push descriptors, dynamic rendering present. Swapchain transform
  ROTATE_90 (pre-rotation needed). 120 Hz panel (8.3 ms frames: the port needs setFrameRate(60) or pacing).
  Page size 4 KB on this phone (16 KB alignment kept anyway). No input events were logged (nobody touched it).
- Gotcha: build.ninja is per target; a stale Switch build.ninja failed without DEVKITPRO set. Unproven: the
  probe's audio was not listened to; controllers untested.

## 2026-11-03 (evening): Android milestone 2: the game boots on the phone; memory identical to PC
- `configure.py --target android` builds the game: build/gen + runtime with NDK clang (aarch64/x86_64-linux-android30,
  PIC), platform = `platform/host` (POSIX branch) + new `platform/android/render_android.c` (no picture; frames recycled,
  SDL events pumped). minSdk raised to 30: bionic has C11 `<threads.h>` from API 30. `main.c` uses SDL_main on
  Android and turns KEY=VALUE launch words into environment variables; `platform_host.c` chdirs to the app folder,
  rotates the log, reads env.txt; `rt_log` also writes logcat (tag `sonicriders`). Built first time, 168 MB with debug
  info; the APK step now strips (26 MB). [confirmed]
- S23 Ultra, Android 17: boots from the pushed ISO, 59.9 fps, AX sound through SDL (OpenSL ES, 32 kHz). [confirmed log;
  sound not listened to]
- Det compare phone vs PC first differed at step 2 (settings: PC widescreen + Chaos Emerald "as in the save" vs phone
  defaults; block 26 = REL data the options patch), then at step 1494: the phone got perftest's START a frame earlier.
  Cause: `perftest_pad` timed START by `vi_field_count()`, which is not deterministic during the intro even with
  SR_DETCLOCK (SR_INPUT uses `ppc_detclock_steps()`). Fixed to use the step count under SR_DETCLOCK. After it: phone =
  PC on all 4,000 steps (28 MB each), x86_64 emulator = PC on 1,500. [confirmed] Not compared directly with a Switch run.
- Gotchas: stripped .so files kept a temp name in the APK at first (`libc++_shared.so not found`); a folder created by
  `adb shell mkdir` before the app's first start is unreadable for the app (emulator): the setup starts the app once.

## 2026-11-03 (night): Android milestone 3 started: Vulkan renderer and touch controls; first picture on the phone
- Research for the touch layout: Sonic Riders' controls (sonicriders.org glossary): A jump (hold = charge), B/X boost,
  L/R drift, L+R tornado, START pause; virtual-joystick guidance (floating stick, dead zone, activation zone). Layout
  mockup shown to the user (scratchpad); same numbers in touch_android.c.
- `render_vk.c` (~1,200 lines) and `touch_android.c` built first time; `render_android.c` (M2 stand-in) removed.
  S23 Ultra, Android 17: Adreno 740 Vulkan 1.3.128, dual-source + push descriptors used; intro FMV on screen at
  59.9 fps with the FPS counter and touch controls in the self-capture. [confirmed, one run] First pipelines took
  150-300 ms each (hitches at boot). Not yet seen: title screen, races, EFB copies, touch by hand, resume.
- The user reported the screen going to sleep after 10 minutes: M2 never created a window; now SDL's window +
  SDL_DisableScreenSaver (keep screen on). [likely; not timed]
- Switch dksh all `per_warp_scratch 0` after the gx.vert change (guarded by DEPTH_ZERO_ONE). Host + Switch build.
- Touch icons from the user (zip of 1024 px PNGs: joystick, A, B, R, L+R): cropped to content, slivers of neighbouring
  buttons removed (drift, tornado), the joystick split into a base (knob well filled dark) and a knob, 384 px, in
  `android/touch_icons/` (the user's own art, not from the game; gitignored, since the guard refuses binary files: without
  them the build uses the drawn icons). `tools/embed_icons.py` (stdlib PNG decoder) makes a
  premultiplied atlas header; render_vk.c draws them at 55% (pressed 85%, 7% smaller). Phone self-capture: shown
  over the intro at 60 fps. [confirmed] PAUSE / MENU keep the drawn icons (no pictures given).


## 2026-11-03 (late night): Android M3: picture upside down fixed, pipeline prewarm, resume, GPU-bound races
- **Picture compare** (S23 Ultra, Android 17): `SR_PERFTEST=1 SR_DETCLOCK=1 SR_FRAMERATE=0 SR_SHOTSTEP=<16 game
  frames>` on the PC and the phone (same settings.ini; new `SR_TOUCH=0` hides the touch controls), cropped to the
  16:9 picture and diffed. Every game frame was **upside down** on the phone (overlay right way up), races had
  missing models and smeared blur. Cause: the Vulkan prelude used deko3d's `CLIP_Y -1`; Vulkan's clip -y is row 0,
  as in GL's flipped storage, so it needs +1. That also inverted face culling and made EFB copies read the wrong
  rows. After the fix: mean difference 0.2-3.4 levels on all 16 frames (edges; the title rings differ by one frame
  of animation because the phone saved frame 3300 and the PC 3301). [confirmed]
- **Pipeline hitches**: pipeline keys recorded in `vk_pipeline_keys.bin` (app folder), prebuilt on a helper thread
  at boot and handed to the render thread (`pipe_drain`). Second run: 35 of 35 built in 68 ms, none during play.
  [confirmed] The remaining race-start hitches (~90 ms) are not pipelines: the `[hitch]` line now breaks the render
  thread's frame down (pipelines, GPU wait, images, copy-in, recording, acquire, submit, present) and shows
  vkQueuePresentKHR blocking, i.e. the GPU.
- **GPU-bound 1P races** (new `[vk] GPU x ms/frame` from timestamps): 18-24 ms per 1P race frame at 1x, CPU side ~4 ms;
  1P demo 55 fps, 2P demo 58 fps; game thread ~5 ms/step. EFB render area limited to the used part (A/B with
  `SR_VK_FULLAREA=1`: no change). `SR_VK_TINYSCISSOR=1` (1-pixel scissor): 9-10 ms remain, so per-draw/vertex cost
  (~4.5 KB of uniform blocks per state) is about half. [confirmed numbers, 1 run each] Next: specialized shaders.
- **Background/resume**: HOME for 15 s, then back: the game stays paused (render thread blocked by SDL), swapchain
  remade, frame pacer restarts, 59.9 fps at once, intro continues. [confirmed, 1 run]
- User test by hand: touch works; Xbox Series X pad over Bluetooth works (touch controls hide). Feedback list in
  STATE.md (stick rings off-centre in the knob picture, START icon, overlay touch unreliable and Close not closing,
  hide Fullscreen, controls text, app icon, analog trigger click threshold). Not done yet.
- Scope decision (user): local split screen up to 2 players with pads; 3-4 players only online.
- Touch pictures committed with the user's OK: guard exception `OWN_ART` (exact paths + SHA-1 + PNG signature).
- Later: the user supplied a new joystick cap picture (rings centred). Its "transparency" was a baked-in checkerboard:
  cut out on a circle fitted to 360 edge points of its dark rim (sd 2.8 px), 1.5 px soft edge, 256 px; replaces
  `stick_knob.png` (OWN_ART hash updated), same opacity and stick logic. Installed on the phone. [likely; not seen on
  the phone by the user yet]

## 2026-11-03 (night): Android touch/controller feedback round 2, app icon, trigger calibration
- **Menu "Close" did not close** (user): a touch on Close runs `close_menu()` inside the ImGui frame, so the picture
  made in that frame still showed the menu, and with the FPS counter on (steady 60.0) nothing drew it again. Fix:
  `overlay_image` compares the open state before the frame and redraws once more. Found by reading the code;
  checked on the phone with `adb shell input tap`: Close hides the menu, touch buttons back. [confirmed]
- **Taps on the menu**: a burst of 5 synthetic taps on different tabs landed every one (the last tab ended
  selected); tabs and Close respond. The user's "taps sometimes ignored" was probably the stale picture above
  (tapping a menu that was already closed). [likely; real-finger test by the user pending]
- Android menu: no Fullscreen option; Controls tab explains the touch controls and any Bluetooth/USB pad; hint row
  "Tap to choose. Controller: LB / RB tabs, A choose, B back". [confirmed on the phone]
- **Stick**: home position moved north-east (0.36 H from the left, 0.31 H above the bottom); dead zone now applied in
  `touch_apply` by game mode: 12% in races, 35% with a squared curve in menus (cursor moves from ~64% of the throw
  instead of ~30%). **Game mode variable `8021B8C0`**: found by phone RAM dumps (det route: intro, title, title
  again vs 1P and 2P demo races; 75 candidate words), then checked on a PC menu route: 1 through intro, title and
  Player Entry, 8 from the Free Race intro (step 6825; screenshots). Only mode 1 counts as menus, so unknown modes
  keep the race feel. [confirmed for those screens; story/other modes unchecked]
- **PAUSE**: a circle with START in block letters (vk_touch.frag), radius 0.05 → 0.065 H. Looked at on the phone:
  centred and readable. [confirmed]
- **App icon**: `tools/android_icon.py` (adaptive icon, made at build time) from the save icon in `_Main.rel`, or
  `configure.py --icon` / setup `-Icon` (.ico with PNG or 32-bit BMP images, or .png; also the PC .exe icon). The
  user's `SonicRidersIcon.ico` is the game's box art (SEGA's artwork), so it is a local option only, never
  committed. `aapt2 dump badging` shows `res/mipmap-anydpi-v26/ic_launcher.xml`. [confirmed in the APK; launcher look
  not checked]
- **Triggers**: input_sdl.c learns each pad's deepest trigger press (start 26000), scales the analog value to it and
  clicks the digital L/R from 85% of it; each new deepest press is logged. Replaces the fixed 29000 click that an Xbox
  Series X pad on Android did not always reach. [uncertain: needs the user's pad; read the `[input] ... trigger` lines]
- Builds: Android, Switch and Windows (mingw) all build.
- Session hygiene (user asked how to spend fewer tokens): docs/MAP.md (code map), REFERENCE "Quick commands",
  CLAUDE.md "Token budget", old test outputs moved to `build/old/`.

## 2026-11-03 (late): user test accepted; docs split into notes; working rules from LostOdysseyRecomp
- **User test on the S23 Ultra: accepted** — stick feel, menu taps and Close, START button, triggers in races. Log:
  RT pressed to 32767 (clicked), LT only light presses (5349, 8328: analog, no click), as designed. The APK on the
  phone now uses the user's own icon (local `--icon`, box art, not committed). Right stick → C-stick checked in code:
  stick8 (round 25% dead zone, full ±100, up = higher) into `GcPad.c_x/c_y`, sent unchanged by si.c's poll
  response. [confirmed in code; no in-game C-stick screen checked]
- Docs (ideas from LostOdysseyRecomp's AI_WORKFLOW.md and docs/notes): REFERENCE.md split into `docs/notes/`
  (build-and-test, android, debug-variables, game-addresses, architecture) with REFERENCE.md as an index of
  Reference / Historical notes; recon and the superseded decomp plan to `docs/archive/recon-2026-10.md`; HISTORY
  entries 2026-10-16..25 to `docs/archive/history-2026-10-16_to_25.md` (verbatim). CLAUDE.md: four status words
  (implemented / tested / accepted / released), "partial test ≠ full validation", "not reproduced ≠ fixed", and
  revert-first for release regressions. Local hooks (`.claude/settings.local.json`, not tracked): a session-start
  reminder and an end-of-session checklist before `git commit`.

## 2026-11-03 (late night, user away): Android specialized fragment shaders
- What: the Switch's ahead-of-time specialized fragment shaders, ported to Vulkan: `gen_shaders.py --vk` (glslc,
  same keys from build/shaderkeys/), `spec_bits()` in render_vk.c puts the shader in the pipeline key, misses go to
  `shader_keys.txt` in the app folder, `SR_NOSPEC=1` turns it off.
- Tested on the S23 Ultra (Android 17), same APK, `SR_PERFTEST=1 SR_DETCLOCK=1 SR_FRAMERATE=0 SR_TOUCH=0`, off vs on:
  1P demo 55.13 → 59.29 fps, 2P demo 58.37 → 59.81 fps; GPU per frame title 9.3-11.4 → 1.6-1.8 ms, 1P race
  13.7-18.2 → 11.1-14.1 ms, 2P race 13.0-17.7 → 12.0-13.9 ms. All demo states hit (32 keys). Captures at game frames
  2900, 5300, 10500: identical except the FPS counter's digits (<0.015% of pixels, all in its box). [confirmed, 1
  run each; not accepted by the user yet]
- Not done: the vertex format (160 bytes per vertex) is the next GPU lead; first race frame after a new build
  still builds its new pipelines (178 ms hitch once, then prewarmed).
- Hook fix: the commit checklist hook fired on every Bash call (`if` filter ignored); it now greps the command.
- Later the same night: a packed Vulkan vertex (116 vs 160 bytes) A/B'd on the phone: no change in fps or GPU time,
  identical pictures; reverted (vertex fetch is not the cost). USCALED8 is not a vertex format on Adreno. [confirmed]
- PS4/PS5 research for the user (docs/notes/ps4-ps5-research.md): public PS5 jailbreak to 13.60 (Relapse +
  etaHEN), 14.x not public; an open PS5 Vulkan driver (Mesa RADV port, PS5_Vulkan) is in use by RetroArch,
  Dolphin and recomp ports, so a PS5 build could reuse render_vk.c. PS4 public to 13.52.
- PS Vita research for the user (docs/notes/vita-research.md, research only, no code): HENlo runs HENkaku on
  3.65-3.74, Ensō needs 3.65. Guest memory fits easily; the CPU is the blocker: estimated 50-80 ms per game step
  at 444-500 MHz vs 33 ms needed for the game's 30 fps mode [uncertain, no hardware measurement]. Closest
  precedent, Xita (Xbox → Vita static recomp), reached 12-20 fps and closed. Remote control: vitacompanion (FTP
  1337, commands 1338: launch/press/quit), screen via udcd-uvc over USB. Suggested probe: headless core +
  GXM 7,000-draw microbench on the user's PCH-2000.
- 2026-11-04: **v0.4.0 released with the Android port.** Before it, the user's phone crashed while screen
  recording (VK_ERROR_DEVICE_LOST after ~330 ms frames at the first race frame). Reproduced 4/4 (perf test +
  `adb shell screenrecord`) and once without recording on a warm phone; ruled out EFB rectangle bounds, long
  submissions (split at 1,500 draws), robustBufferAccess, the acquire wait stage, and pixel cost (1-pixel scissor
  still crashes). Cause unknown [uncertain]; shipped as a known issue by the user's decision (docs/notes/android.md).
  PC and Switch built from the merged tree; 390 Switch dksh with per_warp_scratch 0; no hardware run of the merge.
- 2026-11-04: **Vita probe V1a on hardware** (branch `vita`). Fixed in order: pthreads only on its own threads,
  `_Thread_local` shared across threads (GCC emutls single-thread mode until `pthread_cancel` is linked: guest
  handoffs deadlocked), then the perf test ran: CPU 500 (plugin override of 444), game thread 52.1 ms/step 1P /
  43.0 ms 2P, GP thread 42-51 ms [confirmed]. Remote: vitacompanion 1.08 installed, udcd_uvc enabled (USB camera
  "PSVita" read with ffmpeg). docs/notes/vita-research.md.
- 2026-11-04 (d): **Clean-install release test in Windows Sandbox** (`main`). New `tools/sandbox_test.py`: the
  release zip, marked as downloaded (ZoneId=3) and extracted by the Explorer shell, installed by its .bat with
  the unattended flags in a fresh sandbox (8 GB, disc folder read-only, results folder the only writable one).
  Found and fixed, each by a cold rerun: dtk.exe exits 0xC0000135 on a clean Windows (VCRUNTIME140.dll; now
  copied from the embeddable Python); Android-only setups lacked `--imgui`; **every Android build from a release
  zip (v0.4.0 included) failed at the APK step** (VERSION "v0.4.0 (commit)" unquoted in `--version-name`); a
  reset connection in the NDK download ended the setup (5 tries with resume now; the retry path itself has not
  been hit in a test yet [uncertain]); `adb devices` left an adb server running. The .bat now returns setup's
  exit code (`SR_NOPAUSE=1` skips the pause). Final cold runs on commit 174b9811 (zips v0.4.1-rc5): PC and
  Android PASS, each in `C:\SonicRiders` and `C:\Sonic Riders Test` [confirmed]. Not tested: playing (no GPU in
  the sandbox), the Switch zip. Procedure: docs/notes/build-and-test.md.
- 2026-11-04 (f): **v0.4.1 released** (tag c263ebe; PC, Switch and Android zips): the setup fixes of (e). Cold
  sandbox PC + Android PASS on the tagged commit (both folders) before publishing [confirmed]. The v0.4.0 GitHub
  release was deleted at the user's request (its Android download was broken); the v0.4.0 tag remains.

## 2026-11-05: Android setup skipped the install silently (#14)

- Issue #14: the setup built the APK, then step 7 skipped the install without a word because `adb devices` showed
  no authorized phone. Found from the reporter's setup.log. Fix (ceb9502): log why (no phone / not authorized /
  several) and what to do. The v0.4.1 Android zip was rebuilt from ceb9502 and replaced in place; tag unchanged.
  Tested from the refreshed zip: cold Windows Sandbox Android PASS (both folders, 2 min each) [confirmed]; on this PC
  with no device, step 7 prints "no Android phone found" [confirmed]; with the x86_64 emulator (srtest) attached it
  installs (versionName v0.4.1 (ceb95020)) [confirmed]. Not tested: the "not authorized" and "several devices"
  messages (simulated only), a real phone. The arm64 APK was not running 20 s after start on the emulator (arm64
  under translation; earlier emulator runs used an x86_64 build) [uncertain, not the setup].
- #13 closed (reporter: installs, 60 fps on Snapdragon 7 Gen 3).

## 2026-11-05 (b): Android crash reports a player can send without a PC

- Why: a Reddit user wrote that the Android build "keeps crashing on launch", and players had no way to send a log:
  `sonicriders.log` sits in `Android/data/net.srnative.sonicriders/files`, which phone file managers cannot open
  since Android 11, and the POSIX build had no crash handler (only Windows logged `[crash]`).
- Change: native `crash_signal` in platform_host.c (crash.txt + logcat + log, backtrace as lib+offset; chains to
  debuggerd), and `CrashReport.java`: on the next launch, a run that ended badly (Android's exit record or a
  crash.txt) becomes `Download/SonicRiders/sonicriders-crash-<time>.txt` plus a dialog with Share report. Details:
  docs/notes/android.md "Crash reports".
- Tested on the x86_64 emulator (Android 15) [confirmed]: missing disc (`missing.iso` -> rt_fatal -> SIGABRT) gives
  crash.txt with a stack into libmain.so/SDL, and on relaunch a dialog "cannot open the disc image missing.iso", the
  file in Download/SonicRiders, and a working share sheet; `kill -SEGV` while playing gives a report and debuggerd
  still writes its tombstone; a force-stop and a reinstall give no dialog. Not tested: a real phone (arm64 build
  compiled only), a real fault inside recompiled code, a crash on a thread other than the one with the alternate
  signal stack (stack overflow there gets no crash.txt; the exit record still triggers the report) [uncertain].
  Cosmetic: the share sheet shows the MediaStore id instead of the file name [uncertain whether receiving apps do].
- The redditor's cause is unknown; a missing or failed disc push shows exactly as a "crash on launch" [likely].
- 2026-11-05 (c): **v0.4.2 released** (tag b790304; PC, Switch, Android zips). Before publishing: cold Windows
  Sandbox PC and Android PASS, both folders [confirmed]; on the S23 Ultra (arm64, Android 17) the `missing.iso`
  launch logged `[crash] SIGABRT` with a stack through the signal frame into `SDL_main`, the next launch showed the
  dialog and saved the report to Download/SonicRiders, Close kept the game running, and a force-stop + relaunch
  showed no dialog [confirmed]. Not tested on a phone: a fault in recompiled code, Share report to a real app.
- 2026-11-05 (d): the user screen-recorded on the S23 Ultra with v0.4.2 installed (build b790304) and the game did
  not crash. Not reproduced is not fixed: v0.4.2 changed nothing in rendering, and the earlier 4-of-4 repro used
  `SR_PERFTEST=1` + `adb shell screenrecord` [uncertain: recorder, length and scene not known yet]. Known-issue
  note kept; a new crash would now leave a report (Download/SonicRiders).
- 2026-11-05 (e): minutes later the user's v0.4.2 session crashed loading a race (screen recording). The new crash
  report worked end to end on a real crash [confirmed]: next launch wrote the report with
  `FATAL: [vk] vkQueueSubmit ... failed: -4` (device lost), SIGABRT stack through rt_fatal. Same pattern as the
  open issue: 4 frames of 299-339 ms each, all in `present` (297 ms), 2,769 draws/frame (fewer than the ~6,000 seen
  before), then the loss; the window before showed GPU 8.3 ms/frame avg, max 25 ms. So (d) was luck, not a fix.

## 2026-11-06: Android device-loss recovery; screen-recording loss bisected, not fixed

- Issues: no replies on #14 (music stops) or #12, no crash report from the Reddit "crashes on launch" user yet.
- **Recovery** (render_vk.c `device_recover`, `device_setup` / `device_teardown`): VK_ERROR_DEVICE_LOST at submit,
  present, fence waits or acquire drops the frame; the next frame destroys everything on the VkDevice, makes it
  again, reloads the pipeline cache file, waits for this run's pipelines (prewarm) and re-uploads textures; a 4th
  loss within 10 s is fatal as before. `SR_VK_FAKELOST=600,4500` on the S23 Ultra: recovered in 364 / 359 ms,
  captures 2 frames after each are right (intro, 1P race with HUD and blur) [confirmed]. Real losses with
  `screenrecord`: each rebuild worked, but the new device was lost again ~10 frames later, 3 times, then fatal: the
  repro does **not** survive (4 of 4 runs, plus every bisect run below) [confirmed]. Normal perf test, alternating
  A/B (base / new / base / new): 1P 59.74 / 59.43 / 59.68 / 59.65 fps, 2P 59.94 all, race GPU 12.27 / 12.46 /
  12.43 / 12.41 ms: no change [confirmed, S23 Ultra].
- **Bisect with recording** (~90 s per run, details: docs/notes/android.md "Open: device lost"): no draws or ≤1,000
  draws per frame survive; the slow frames' GPU time is ~12 ms while present blocks ~330 ms. Still lost with: 3
  swapchain images, pre-rotation, queue priority low/high, 300-draw parts with idle GPU between, 30 fps, no
  dual-source blending, no push descriptors, fixed UBO offsets, ubershader only, ≤20 pipeline switches, 3 indices
  per draw, dynamic depth write, D32/D32S8 depth, an LRZ-off draw. Survived: one pipeline per pass, depth writes
  forced on; but the forced picture is badly wrong and much lighter on the GPU, so the depth-state lead is
  [uncertain]. A crash found on the way (recording into a command buffer after a lost part submit) was in the
  split experiment only, which was removed.
- Kept as test switches: `SR_VK_FAKELOST`, `SR_VK_DRAWS`, `SR_VK_ONEPIPE`, `SR_VK_FORCE`, `SR_VK_SWAPIMAGES`,
  `SR_VK_PRETRANSFORM` (pre-rotation: renders right per the log, picture not checked on the panel); the rest is in
  `build/old/android-devicelost-experiments-2026-11-06.patch` (local). `[hitch]` lines now give the frame's
  pipeline switches and the last GPU frame time; the 300-frame report gives switches per frame.
- Vita paused by the user (GXM renderer chosen over the fault-handler idea: ~50,000 GX pipe stores per race frame
  go through the device range, so faults there are not an option without recompiler work). iOS: the Mac is not
  updated yet.

## 2026-11-06 (afternoon): Linux / Steam Deck build; issue #14 log; ultrawide/FOV and boost-effect plans

- **#14 (Android music stops):** the reporter pasted a log (Adreno 810 phone, v0.4.2) that ends ~20 s in, before the
  music stops; it shows 70-150 ms game-code hitches every few seconds. Lead: the CRI music stream thread (prio 31)
  starved by those frames [uncertain]. Replied asking for the attached file, the phone model and a 30 fps test.
- **Linux build** (gbatemp request: the .bat can't run on a Deck): `configure.py --toolchain linux`; the runtime
  compiled as is (POSIX paths from Switch/Android). Link: GL 1.1 calls need libGL; SDL2 and GL are linked by the
  full path of the runtime `.so.0`/`.so.1` because SteamOS has no -dev links. Found by running it in WSL:
  (1) exit hung: glibc's `pthread_cond_destroy` (C++ static destructor of menu.cpp's condition variable) waits
  for the helper thread blocked on it; now never destroyed [confirmed]. (2) Then a crash at exit: `SR_PERFTEST`
  called `exit()` on the game thread while the render thread presented, and Mesa's driver was unloaded under it;
  the perf test now quits through the render thread like the menu's Quit (Windows: 59.94 fps both demos, exits
  normally) [confirmed].
- **Setup** `SonicRidersSetup.sh` -> `tools/setup_linux.py` (system python3; dtk, ninja, imgui, SDL2 headers, zig
  0.17.1 pinned in toolchain.json "linux"). A bubblewrap "Deck-like" sandbox (no compiler, linker, headers or
  sdl2-config) found three more bugs: sdl2-config's presence taken for headers; zig's linker rejects `-Map`; the
  wrapper waited for Enter when it had no terminal to open. All fixed; the zip-based run then passed end to end
  [confirmed in WSL]. Not tested: a real Deck, Game Mode, Steam Input, AMD/Mesa drivers [uncertain until a user
  report]. WSL GL is llvmpipe or d3d12-on-iGPU, so no fps conclusions.
- **Ideas:** Discussions #15 (ultrawide + FOV) answered with a plan, docs/notes/ultrawide-fov.md (the FOV input is
  r4 of `fn_800645DC`); the user's 3440x1440 monitor is the target. Boost camera effect (NFS-style, levels 2/3):
  docs/notes/boost-effect.md, Discussions #16. User's order: ultrawide/FOV next, then online play.


## 2026-11-06 (evening): ultrawide without stretching + FOV setting; Android setup counted one phone twice

- **GitHub:** no new replies on #14, #12, Discussions #15/#16; the Linux pre-release has no Deck report yet.
  gbatemp first post drafted for the user (kept locally).
- **Ultrawide (#15):** new "Fit window" mode (window/screen aspect, 4:3..32:9); the 16:9 and fit modes draw a
  wider EFB (640 x k) instead of stretching: k and flags travel in unused XF registers 0x7D-0x7F of each state;
  backends scale viewport/scissor/copies/present X by k; gx.vert keeps orthographic draws at 4:3 in the middle
  except vertices on a screen edge (full-width quads still fill). Option "stretch HUD". Captures on the det route
  at 16:9, 21:9 (3440x1440) and 32:9: race, 2P split and title right, 59.8+ fps [confirmed on PC]; Switch in Eden
  16:9 same as PC [confirmed in Eden]; Android emulator 20:9 fills the screen [confirmed in the emulator]. Not
  on hardware, not seen by the user. Known: seams at the title bands' corners; speed-blur outline at 32:9/FOV 130.
- **FOV:** the plan's hook was wrong: `fn_800645DC` tail-calls a translation-matrix builder (`fn_8004C9E0`), so
  its r4 is not a field of view [confirmed by reading the generated code]. FOV is done in gx.vert instead (scale
  the projection's vertical angle, 80-130 %), render-only.
- **Determinism:** RAM hashes over 6000 det-route steps: FOV and HUD stretch change nothing [confirmed]; the camera
  aspect changes game RAM from the race start (even 1.3333 vs 1.3344) [confirmed], so online sessions need one
  camera aspect for all players (open, ONLINE.md). 16:9 now rounded like the fit mode: 16:9 = fit at 16:9 [confirmed].
- **Android setup:** the user's own v0.4.2 build skipped the install: "3 devices" = the emulator I had running
  plus the S23 Ultra over USB and over wireless debugging. setup.ps1 now counts devices by `ro.serialno`, prefers
  USB and sets ANDROID_SERIAL [likely: the dedupe tested by hand on the two entries, not a full setup run].

## 2026-11-06 (evening): v0.5.0: edge HUD, wide-mode fixes, mouse menu, online groundwork
- **User report** (PC 3440x1440, Fit window; shots in build/old/user-shots-2026-11-06): gradient bottom left in
  menus, a faint copy of the character beside it in every non-4:3 mode; wants the HUD at the edges in Fit window,
  16:9 with 4:3-middle HUD (+ stretch option), no "16:9 stretched" mode.
- **Mirage cause [confirmed]**: the per-vertex 2D rule (vertices at the edge kept, the rest /k) squeezed the inner
  vertices of the 18-vertex speed-blur copy quad (512x256 EFB copy of the last frame) against its texture; the
  gradient was an edge piece of a menu band stretched the same way. **Fix**: per-draw anchors (gx_render.c
  `wide_anchor`, normal's w, gx.vert): full width / bands stretched, others middle, and in Fit window during races
  (GAME_TOP_MODE 8) left/right of a 0.3 dead zone to the edges. Edges in menus were tried and split text lines and
  icon rows, so menus stay in the middle. Text glyphs chained into bands until bands needed 0.1-wide pieces with
  similar heights. [confirmed by captures: PC det route 16:9/21:9/32:9 + 2P, menu route + race pause 21:9, Eden,
  Android emulator 20:9]. Not checked: results screen, story, 3-4P; phones: edge HUD under the touch buttons.
- "16:9 stretched" removed (saved value 2 -> 16:9).
- **PC mouse in the F1 menu** (render_gl.c -> overlay_mouse_*): click, tabs, slider click and drag [confirmed with
  posted WM_ mouse messages]; wheel coded, nothing scrolls at 720p to check; fullscreen cursor untested.
- **Online** (not tested between machines): host camera aspect in the welcome (protocol 3) and recordings;
  backstops off during sessions; x86 NaN creation -> +NaN in the recompiled float ops (ppc_nan2/3). PC perf test
  after the NaN change: 1P 58.6 fps / 2P 59.7, game 1.6 ms/step [likely unchanged; the PC was busy].
- Found: Git Bash `python` and `py` are devkitPro's msys python, which writes forward-slash program paths into
  build.ninja (CreateProcess failed); configure with the Windows Python312 path.
- Steam Deck: first user report on gbatemp (works; fullscreen borderless shows 4:3 borders, "16:9 stretch" did
  not work (now removed), Chaos Emerald gear option did not work) -> next session.
- Released v0.5.0 (PC, Android, Switch, Linux zips) after the cold sandbox tests.

## 2026-11-07: ultrawide fixes after the user pulled v0.5.0; Switch HOME icon in the setup; Deck items

- **User report (3440x1440, Fit window, v0.5.0 PC):** screenshots of Extras/Options menus and Theater movies.
  Every shot also showed the F1 menu: "Save screenshot" captured the frame that drew the menu. Fixed on PC
  (pixels read before the overlay), Switch and Android (request taken before the overlay is drawn, so the next
  frame, menu closed, is saved) [likely; PC path built, button not clicked in a test].
- **Torn text** ("That's reall ... dar signal!", "Check Ex ... obtained."): the race edge rule was gated on
  `GAME_TOP_MODE` 8, which stays on in menus after story mode (user log: mode 8 from frame 22668 to the end).
  Found `GAME_MENU_FLAG` 0x8021C1AC by RAM dumps (det route: Free Race, pause, quit dialog vs title, Player
  Entry, Normal Race, Extras); edges now need mode 8 + flag 0 (8 menu frames to leave; the flag blips in
  races). Also the race's quit dialog was torn (each letter is its own draw): consecutive letters on one row
  now share the line's anchor. Menu bars: thin offset pieces now join bands (35 % shared height for pieces
  < 0.15 high; 35 % for all pieces stretched the round backgrounds, tried and reverted). Checked at 21:9 on PC:
  race HUD, pause, quit dialog, Mode Select, Normal Race, Extras, Gear Gallery [confirmed]. Not seen: story
  cutscenes / Theater story movies (the user's subtitle case), Options, Records, results screen [uncertain].
- **HOME-screen icon (user: same priority as ultrawide):** tools/nsp/make_forwarder.py (own code, stdlib):
  pinned nx-hbloader 82b9512 + hacBrewPack 745b16e downloaded and tree-hashed, patched, loader built with the
  setup's devkitA64/switch-tools, hacBrewPack with llvm-mingw clang, NACP + 256x256 JPEG icon (own JPEG
  writer; game save icon by default), packed with the user's prod.keys. Built here in 15 s; packed NPDM
  byte-identical to the hw16 forwarder that worked on hardware [likely; the new NSP not installed yet].
  setup.ps1 asks after "What to build" (keys from %USERPROFILE%\.switch or a file dialog, optional picture),
  copies to <sd>\NSP\, prints DBI/Goldleaf steps. Setup prompts not run end to end [uncertain].
  build_nsp.ps1 and the .patch file removed (superseded).
- Chaos Emerald option default off (was on), new key `chaos_emerald_shop`, clearer text. Steam Deck: gamescope
  / SteamDeck=1 -> window at display size, first run fullscreen + Fit [untested on a Deck]. "Save a bug
  report" zip (PC/Linux): tested on Windows with SR_BUGREPORT=1 (zip valid, 5 files) [Linux not compiled].
- Research: no public look-back camera code found; plans in docs/notes/plans-2026-11.md (look-back, boost
  toggle, launcher, building on Linux/Android, icons per device). Online play: not worked on this session.

## 2026-11-07 (b): ultrawide checks finished; movies 4:3; results screen; setup icon run; Linux build

- **Reports:** #14 (Android music stops): the reporter attached a log (Nothing Phone 3a, Adreno 810, v0.4.2,
  30 fps mode). 489 hitches; most are 50-150 ms of "game code" even on the title screen (71 draws, normal
  ~2.5 ms), so the game thread is stalled, not slow; audio "mixes started late" up to 20 ms. Lead: Android does
  no thread placement or performance hints at all (platform_host.c `rt_thread_*` are empty there) [uncertain].
  Discussions: nothing new.
- **Ultrawide checks (PC, 21:9 Fit window, det clock, scripted routes from an empty card):** Options, Extra,
  Audio Room, Records, Theater menu, story intro movie + subtitles, a full 3-lap Free Race with results; det
  route at 21:9 / 32:9 / 16:9 widescreen, 2P split [confirmed by frames]. Two bugs found and fixed:
  - Movies were stretched to the screen width (1.75x at 21:9). A movie frame is one screen quad, 1 stage,
    640x480 RGBA8 texture that is not an EFB copy -> now 4:3 with black bars (`is_movie_draw`) [confirmed].
  - The results screen was torn to the edges (the user's v0.5.0 shot): the menu flag is 0 there. RAM search:
    `8021C1B8` and the racer array `801D746C` looked right in sparse dumps but flip during races (seen in the
    `[wide]` log); new `SR_RAMSAMPLE` (log changes of up to 4096 words per step) found `801DFC80`
    (`GAME_RACE_PHASE`): 0xE racing, 0xA from the finish line on, steady for a whole race. Edges now end at
    the finish [confirmed: whole race at the edges, results whole]. Unproven: story/Tag/Survival, 2P with one
    player finished.
- **Setup end to end with the HOME-icon question** (Switch, -NoSd, answers piped: y / y / n): see STATE.
- **Linux build** (WSL Ubuntu 24.04, clang): compiles; runs (llvmpipe); "Save a bug report" zip has its 5
  files on Linux [confirmed in WSL, not on a Deck].
- **Release prep v0.5.1:** zips (Switch/PC/Android/Linux) from 900495f; cold Windows Sandbox: PC PASS (2 + 1
  min), Android PASS (2 + 2 min) [confirmed]. Not published: waits for the user's HOME-icon hardware test.
- User tip: the stage select has race options with the lap count; set 1 lap for quick race tests.
- **v0.5.1 published** (tag v0.5.1 at 900495f, the zips' commit; 4 zips incl. Linux test). User built it from the
  Switch zip on the console: **performance regression** (struggles to hold 30 fps overclocked; resolution and
  screen mode changes don't help). Released anyway at the user's request with a "stay on v0.4.2 for Switch"
  warning; fix next session [cause unknown].
- HOME-screen icon: the user installed the NSP made by the v0.5.1 setup; it opens the game [accepted]. The
  v0.5.0-linux-test pre-release was deleted (tag kept).

## 2026-11-07 (b): Switch "regression" = release builds never had specialized shaders; v0.5.2

- **What was wrong:** the user's v0.5.1 log (built from the release zip) said `[deko3d] 0 specialized fragment
  shaders`, "specialized shaders for 0 of 33520 states": races drew everything with the ubershader, GPU 30-45 ms
  per frame, 20-35 fps; game work only 3-7 ms. The keys came only from `build/shaderkeys/` on the dev PC
  (game-derived, never shipped) and the setup never made any, so **every release build** (v0.4.x and v0.5.x,
  Switch and Android) lacked them [confirmed: the v0.4.2 zip build's gen header says `GX_SPEC_COUNT 0`; a v0.4.2
  build on a second console logged 0 shaders and GPU 32-38 ms; the #14 Android v0.4.2 log says `[vk] 0`]. The
  "v0.4.2 ran at ~60" memory was dev builds. v0.4.2..v0.5.1 per-frame changes (wide_anchor on 2D draws, wide
  EFB 1708 columns in 16:9) are small next to this; gx.frag unchanged.
- **Key coverage:** dev set 32 keys (normalized); the user's v0.5.1 session 30 keys, all in the set; a 6-min
  unattended PC attract run records 21 of them (SR_HEADLESS records none: no rendering).
- **Fix (user's decision):** the key list is tracked at `config/GXEE8P/shader_keys.txt` (CLAUDE.md rule 1 has
  this one exception); configure.py reads it plus local `build/shaderkeys/*.txt`.
- **Tested:** Switch build with only the shipped list: 32 shaders. OLED **handheld** (CPU 1785 / GPU 614 / MEM
  2133) `SR_PERFTEST`, Fit window: demo 1P 59.9 fps, demo 2P 59.9 fps, game 8.4/8.8 ms mean, 0 steps over 16 ms,
  33536 of 33536 states specialized, GPU <= 9.4 ms/frame [confirmed] (`perf/results/2026-11-07-switch-handheld.json`).
- The user's clocks, corrected: handheld 1785 / 614 / 2133, docked 1785 / 1152 / 2133 (older entries said 1152
  for all).
- Side work: fast build + forwarders installed on two more consoles' SD cards (user's request); a .gci save
  imported into a card image (loads on PC). Found: the Switch "Save screenshot" still captured the settings
  menu in v0.5.1 (shot_7748) [uncertain: maybe pressed with the menu staying open].
- **v0.5.2 published** (tag at 8db1dc6; 4 zips; cold sandbox PC PASS 2 min, Android PASS 2 min). At the user's
  request every older release was delisted (tags kept): v0.5.2 is the only release. Clean v0.5.2 build
  (v0.5.2-1-ge471b4e9) on the OLED; S23 updated with the APK (cover-art icon like the OLED's).
- **Track Select torn in Fit window** (user report, OLED screenshot via switch-remote): the striped panel behind the
  course row touched the arrow panels (x to +-1.17) and the outer course pictures, so the band rule stretched them
  and pulled the pictures out of the cyan frame. A first try (no band when it runs past +-1.02) broke the Normal
  Race / Mode Select bars (they overshoot too). Fix: pieces 0.15+ high join a band only within 10% of the same
  height. Tested: PC 16:9 and 21:9 (Mode Select, Normal Race, Track Select, Player Entry bars to the edges; race
  HUD identical to the old rule at 21:9) and OLED Fit window (mode not checked): Track Select whole, also scrolled to Babylon
  Garden [confirmed]. Not released yet (in "Unreleased"); other menus with mixed-height pieces unchecked.
- **v0.5.3 published** (tag at ef97b2d; 4 zips; cold sandbox PC PASS 3 min, Android PASS): the Track Select fix.
  Like v0.5.2 before it, it is the only listed release (v0.5.2 delisted, tag kept; the user's rule: only the
  latest release is listed). OLED and S23 (cover-art icon) run v0.5.3.

## 2026-11-07 (afternoon): #14 thread placement + ADPF merged; Switch screenshot fix; online: PC = Switch on a 2P race
- **#14 Android thread placement** (branch `android-thread-placement`, rebased and fast-forwarded into main): S23
  Ultra (Android 17) `SR_PERFTEST`, one run each: placement 1P 59.96 speed / 59.06 fps, 2P 59.95 / 59.19;
  `SR_NOPIN=1` 59.95 / 58.51, 59.94 / 59.57; 0 of 1800 steps over 16.7 ms in all. `[android] 8 cores, fast ones:
  3-7`, no affinity/priority failures. No worse [confirmed on the S23]; whether it helps the reporter's Adreno 810
  phone is unproven (the S23 never stalled).
- **ADPF performance hint** (`platform_game_step_work`, platform_host.c, fed from hle_frame_end): the game thread
  reports its work per step, target 16.7 ms; APerformanceHint looked up with dlsym (Android 13+). S23, two A/B
  pairs: no difference (59.9 speed, 0 slow steps; a 51+60 ms render-thread hitch at the 2P race start shows up with
  and without it). On by default, `SR_NOHINT=1` off. Help on stalling phones: [uncertain].
- **Switch "Save screenshot" still showed the menu on v0.5.3** [confirmed, OLED, shot_1756, FPS counter on]. Cause:
  Switch/Android draw the overlay from the helper thread's last finished picture, still the menu's for a frame or
  two after closing; the FPS counter keeps the overlay drawn. Fix (menu.cpp): each picture records whether the menu
  was open; the request waits until the shown picture is menu-free. OLED: shot_1507 shows the game + FPS counter
  only [confirmed]. Android: same code path, not clicked on the phone.
- **Online: 2P race route rebuilt** (`tools/net_route_2p.py`; player 1's part recovered from the Switch's
  env.online.txt; player 2 joins at 3500, RIGHT x2 = Knuckles; race from ~5900; checked by PC screenshots). The race
  is 3 laps: the lap count is in Track Select's "Rule Settings" box; X/Y/Z do nothing there (next: d-pad onto it +
  A).
- **PC recording replayed on the Switch (ARM), OLED handheld 1785/614/2133:** full SR_RAMHASH equal on all 7300
  hashed frames (boot, menus, ~1400 race frames, where the NaN sign differed on 2026-10-30) [confirmed: the x86 NaN
  fix works on this route]. The replay then differed from frame 20161 (results screen): a `[det] backstop` fired
  during a 159 ms SD-card disc read. Fix (di.c/vi.c): no retrace backstop while a disc read is copied or pending.
  Proof: `SR_DET_SLOWREAD=250` PC replays: without the fix 40 backstops and differences from frame 3; with it 0
  backstops, all 23847 frames match [confirmed]. Switch replay with the fix: all 23847 frames match (that run had no slow
  read, so on the Switch it is "not reproduced"; the PC test is the proof).
- **Two PC copies over localhost** (`SR_NET=host:127.0.0.1:7777` / `join:...`, the route split per player): 35,400
  frames in lockstep, every checksum equal, full RAM equal for 8400 frames, no backstop [confirmed]. Not yet: two
  machines (PC-PC LAN, Switch-Switch, PC-Switch with this build).
- Lead from the user: Tag Force Recomp (PSP; github.com/Artknighty/tagforcerecomp-preview): plugin mods (C ABI DLL
  hooks), HD texture/movie replacement, cheats (docs/notes/plans-2026-11.md).

## 2026-11-07 (evening): Tag Force Recomp studied; Windows launcher
- User shared Tag Force Recomp (PSP recomp; release folder + github.com/Artknighty/tagforcerecomp-preview). Its
  release exe has no game code: the launcher installs from the ISO, translates and compiles (TinyCC) on the
  player's PC. Takeaways in notes/plans-2026-11.md (quick wins, launcher, runtime/game-code split, TinyCC risks).
- **Launcher implemented** (notes/launcher.md): `launcher/launcher.cpp`, Win32 + D3D11 + ImGui, look modelled on
  the user's Tag Force screenshot (sidebar, banner, ready check, quick settings, PLAY). Banner: public fan art the
  user chose (not committed: the guard refuses binaries; asked the user). Tested: builds; Play and Graphics pages
  checked by self-capture (`SR_LAUNCHER_SHOT`) [confirmed]; PLAY, the install path and settings writes not run
  yet [untested]. First idea (banner captured from the player's disc, intro frame 2101) dropped for the fan art.

## 2026-11-07 (night): launcher finished for the PC zip
- Banner "not showing" (user report): the copy in build\launcher\ looked for launcher\banner.jpg, setup\ and
  saves\ next to itself (gradient + "Not installed yet"); the root copy was fine. Fix: the root is the nearest
  parent folder with setup\setup.ps1. Both copies' captures now identical [confirmed]. Banner committed with the
  user's OK (exact-SHA-1 allow entry in the guard, JPEG accepted there).
- PLAY / Stop and the settings round trip [confirmed, PC]: `SR_LAUNCHER_TEST` set fov 111, pressed PLAY; the game
  logged fov 111; an `SR_INPUT` script with the new `M.` menu buttons opened F1, went to Gameplay and ticked the
  Chaos Emerald option (captures checked); after Stop the launcher read chaos_emerald_shop=1 back.
- Button remapping: `saves\controls.ini` read by input_sdl.c controls_load (defaults unchanged); Controls page edits
  it (key press, XInput press, or list). The launcher's file was read with 32 entries, no unknown names
  [confirmed]; real key/pad presses in a race not tested by us [uncertain].
- Icon drawn by tools/launcher_icon.py (APPICON). make_release.py --flavor pc builds the launcher from the
  committed source and adds it; README-FIRST points to it. `SR_LAUNCHER_INSTALL` + sandbox_test.py --launcher
  for the clean-install test (result below).
- **Cold Windows Sandbox install through the launcher: PASS** (dev zip at c535c77, `sandbox_test.py --launcher`):
  zip marked as downloaded (mark-of-the-web on the exe), all tools downloaded fresh, setup exit 0, game built,
  disc in baserom, launcher status "Installed. Press PLAY." [confirmed]. The game itself was not started in the
  sandbox.

## 2026-11-07, late: remapping accepted; F1 Controls tab; two sessions (PC "Mike", Mac "Mac")

- The user played a race with remapped buttons through the launcher: remapping **accepted**. They saw the F1
  menu's Controls tab still listing the default keys: it was fixed text. Now it reads the live map
  (`input_map_row()` in input_sdl.c, table in menu.cpp) [confirmed: scripted F1 run with a changed controls.ini
  (A=Space, Z=LB) shows them]. Commit 074b2a9.
- iOS work runs in a second Claude session on the Mac (branch `ios`, not merged yet). The PC session checked
  the branch: PC and Android build.ninja identical to main (except the version string); the changed C files
  compile clean with llvm-mingw and the NDK clang [confirmed]; no full link or phone run [uncertain].
- Launcher icon: a "fan-made" logo silhouette was turned down (looks extracted from an official Flash file and
  copies the logo). Fan art with characters needs the artist's permission; a request was sent to one artist
  (no reply yet). The committed banner's origin should be checked the same way.
  [2026-11-09: the icon question is closed: the icon is the user's ChatGPT art; only the banner check stays open.]
- Plan after iOS (user's order): higher internal resolution + anti-aliasing, then bloom + colour grading, then
  per-pixel character lighting.

## 2026-11-07, later (PC "Mike"): internal resolution 1x-6x and MSAA on PC

- User's plan after iOS starts early, **PC only** (user: the picture upgrades are not for Switch/Android/iOS).
  render_gl.c: the fixed `EFB_SCALE 2` became `g_sc` (setting `pc_scale`, 1-6, default 2); MSAA (setting `msaa`,
  1/2/4/8, default off) draws into multisampled renderbuffers resolved into the EFB textures before each copy
  (`efb_resolve`). A change in F1 > Display applies at the next frame; copy textures are scaled into new ones
  (`rescale_copies`) so one-time copies (menus) stay. `SR_SCALE` / `SR_MSAA` for tests.
- Tested [confirmed]: det route (`SR_PERFTEST=1 SR_DETCLOCK=1`) at 2x/off, 4x/4x MSAA, 1x/8x MSAA: EFB sizes as
  expected (wide mode too), 60 fps, same scene at step 5300, edges smoother at 4x+MSAA. Not tested [uncertain]:
  changing it live in the F1 menu (rescale path), 5x-6x, a weak GPU. Presenting a 4x+ EFB in a small window uses
  a plain linear blit (2:1 at most is clean; more could shimmer): a proper downscale filter may follow.

## 2026-11-07, night (Mac): iOS first boot on the iPhone

- Setup on the Mac from the user's disc image (copy in baserom/, Redump GXEE8P rev 0 verified; the first image in
  Downloads was Sonic Free Riders for Xbox 360). Recompiled 5208 functions; `configure.py --target ios` + ninja.
- Signing: no certificate until the user picked the Personal Team once in the generated Xcode project [confirmed].
- Link failed on EAGL/GL symbols from SDL2's UIKit code: link OpenGLES [confirmed].
- First launch: SIGTRAP in UIKit before main (found in the device's systemCrashLogs .ips): iOS 27 requires the
  UIScene life cycle. Fix: scene manifest in Info.plist + `ios_scene.m` puts SDL's window on the scene [confirmed:
  boots, intro movie, title screen after a scripted START, 60 fps, A19 Pro GPU via MoltenVK].
- Screenshots looked grey and skewed: BMP rows were not padded to 4 bytes (width 874); fixed in render_vk.c for
  every target [confirmed on iOS; Android/Switch widths were already multiples of 4].
- User: touch controls looked jagged. The swapchain was in points (874x402) stretched 3x; `SDL_WINDOW_ALLOW_HIGHDPI`
  on iOS gives 2622x1206 [confirmed by capture; later by the user].
- App icon from the user's fan-art PNG through `--icon` (local only, not committed).
- User tested the build: high-DPI touch buttons look right; an Xbox One pad works; F1 menu screen size and FPS
  toggles work [confirmed, user]. Touch did nothing in the game: `touch_apply()` in input_sdl.c was Android-only;
  now also iOS. F1 menu showed Fullscreen/F11: menu.cpp `SR_PHONE` (Android or iOS) hides the PC options; no
  bug-report button on iOS yet. User: touch works, Fullscreen gone [confirmed, user]. Commit a5fc9c5.
  Android check of the same change: PC session's entry below [confirmed].
- Every iOS build now leaves `SonicRiders.ipa` in `~/Desktop/Sonic Riders iOS/` for Sideloadly (7e2ae1d).
- User: leaving the app reset it. Device crash logs: SIGSEGV in vkCreateDevice -> ~MVKDevice from
  device_recover: the game kept submitting GPU work in the background, iOS refused it (device lost) and the
  rebuild crashed. Android's SDL blocks the pump while paused; iOS's does not. Fix (render_vk.c,
  `ios_wait_in_background`): on SDL_APP_WILLENTERBACKGROUND (will resign active) wait for the GPU, then wait for
  SDL_APP_DIDENTERFOREGROUND. Tested [confirmed, scripted]: game running, devicectl opened Settings for 15 s and
  the game again: "[ios] paused" / "active again", no device loss, demo race at 60 fps (5000+ draws/frame).
  User: resume works [confirmed, user]; but under Control Center the sound went on. Log: during the wait the
  game core kept running (AX frames +1432 over a pause vs ~400 per normal interval; only drawing stopped), as
  Control Center makes the app inactive, not suspended. Fix: `rt_host_pause()` (frame_pacing.c) holds the game
  thread at its next frame end, `platform_audio_pause()` (audio_sdl.c) stops and empties the output; both from
  `ios_wait_in_background`. Tested [confirmed, scripted Settings switch]: AX +404 across the pause, 60 fps after.
  Control Center itself: not yet re-tried by the user.
- Unproven [uncertain]: a full race on touch, iPad, 7-day reinstall.


## 2026-11-07, night (PC "Mike"): iOS merge checked on PC and Android

- main 55896dc (iOS merge): PC build clean; det route to the title: frame identical to f42f30b except the FPS
  counter [confirmed]. main 9d7953e (SR_PHONE rename, touch on iOS): Android APK on the S23 with SR_SHOTS + adb
  taps: touch START, touch menu button open/close, phone menu without Fullscreen/resolution, a tapped option is
  saved [confirmed]. Stale remote branch `ios` deleted (user's request; its content is on main).
- User tried the PC build: above 4x the frame rate fell apart (their saved MSAA was 8x). Slider capped at 4x (4x =
  2112 lines, about a 4K screen's height; more was supersampling through a plain linear blit); a saved 5-6 loads
  as 4 [confirmed: SR_SCALE=6 run logs 4x].

## 2026-11-07, night (PC "Mike"): bloom and colour grading on PC

- render_gl.c `post_process`: after the last 3D (XF 0x26 = 0, perspective) draw before each XFB copy, the EFB is
  copied, bright parts (max channel above 0.5, soft knee) taken from a mip level, blurred (9-tap Gaussian, two
  rounds) at 1/4 and 1/8 of native size, screen-blended back, then graded (exposure, contrast, saturation,
  warmth); EFB alpha kept. HUD/menus drawn after it are untouched; frames without 3D (title) unchanged.
  Settings `bloom`, `grade_*`; F1 > Display Bloom + Colour presets (PC only); `SR_BLOOM` / `SR_GRADE` for tests.
- Tested [confirmed]: det route 1P race (5300) and 2P race (10500): bloom glow on bright track/windows, Vivid
  stronger colours, HUD sharp; title frame identical except FPS counter; 60 fps. First strength (threshold 0.6,
  mix 0.8) too faint, raised to 0.5 / 1.6. Not tested: the menu sliders live, MSAA + bloom together, a weak GPU,
  story cutscenes. Not accepted by the user yet.

## 2026-11-07, night (PC "Mike"): per-pixel lighting on PC

- The XF colour-channel lighting (`lights()`, `channel()`) moved from gx.vert to runtime/shaders/gx_light.glsl;
  tools/embed_shaders.py pastes it where gx.vert has `//@gx_light`, and into gx.frag only with PERPIXEL_LIGHT
  (defined for the GL programs only). With it, gx.vert passes view position, normal and raw vertex colours, and
  gx.frag re-evaluates lit channels per pixel for perspective draws when `u_perpixel` (setting `char_light`,
  F1 > Display, `SR_CHARLIGHT`) is on. configure.py lists gx_light.glsl as a shader input.
- Other platforms unchanged [confirmed]: all 17 generated sources identical after the move; after the change the
  Switch dksh header (uam) and the Vulkan SPIR-V header (glslc) are byte-identical to before. Specialized shaders
  (gen_shaders.py) read gx.frag without PERPIXEL_LIGHT: the new block compiles away [likely; not rebuilt].
- PC tested [confirmed]: det route, off = earlier frames exactly (except FPS counter); on: smoother shading on
  Sonic's quills, nothing else changed, 60 fps. Not tested: close-ups (character select, cutscenes), weak GPUs.
- Live resolution change (the F1 menu path, `rescale_copies`) tested with the new `SR_SCALE_AT` [confirmed]: 2x ->
  4x + 4x MSAA at frame 2000; title frames then equal a run started at 4x/4x, race frame differs by 0.01/255 mean.
- All PC picture options together (4x, 4x MSAA, bloom 50, Vivid, per-pixel lighting) on the det route through the
  1P and 2P demo races [confirmed, this PC]: no errors, lowest fps samples 58.0 / 58.9 (loading), HUD clean in
  both. Not yet seen or accepted by the user; nothing released.
- User played it (2026-11-07 late): bloom above 45% too much; colour presets barely noticeable; per-pixel lighting
  hard to see; choosing Character lighting "Original" showed Dear ImGui's "conflicting ID" error and highlighted
  Colour "Original" too (two radios with the same label = same ID). Fixed: `##light` IDs + PushID("grade");
  bloom mix 0.72 (100% = the old 45%); presets about twice as strong (Vivid 118/160, Warm 8/110/120/45, Cool
  112/110/-45) and warmth twice as strong per step. Menu test [confirmed]: SR_INPUT M.DOWN through the Display
  tab: focus on lighting "Original" alone, no error. Not yet re-checked by the user.
- User asked for iOS in the next release. Not possible as a download (an .ipa holds recompiled code); it needs a
  Mac setup script + `--flavor ios` zip + a cold Mac test first: to-do written at the end of docs/notes/ios.md
  for the Mac session (it was offline). Release on hold until then.

## 2026-11-08 (PC "Mike"): v0.6.0 released (iOS later)

- User: release now, iOS later; kept the fan-art launcher banner (asked: first release with the launcher).
  CHANGELOG v0.6.0 (iOS line: in progress, not in the release). Zips from dbeda548 (4); cold Windows Sandbox:
  PC PASS (2 + 1 min), Android PASS (2 + 2 min) [confirmed]. Published v0.6.0 (tag at dbeda548, Latest), v0.5.3
  release delisted (tag kept). Notes: build/release/notes-v0.6.0.md (from v0.5.3's, PC steps via the launcher).
- Not done: consoles/phone still run v0.5.3 dev builds; the user hasn't re-checked bloom/colour/menu fixes.
- Devices updated to main 77e7dc9 (= v0.6.0 + docs): OLED `/switch/sonicriders/sonicriders.nro` (previous kept as
  `sonicriders.prev.nro`; not boot-tested on the console), S23 APK installed over the app (data kept; boots:
  `[vk] ready`, touch layout). Switch folder cleaned at the user's request: old test .nro builds, RAM dumps,
  test env files and the dettest folder moved to `/switch/sonicriders/delete-me/` (FTP delete not available to
  the session; the user deletes it); small test data (recordings, logs, perftest json, shots, shader_keys) copied
  to build/old/switch_backup_20261108/ first. Kept: nro, prev nro, ISO, saves/, settings.ini, SonicRiders.nsp, log.
- **Open: Android abort at app exit** [confirmed once, S23]: the 9d7953e test build hit SIGABRT in
  `std::mutex::lock` (libmain+18069F0, helper thread) at 2026-11-07 20:10:45 while exiting (exit status 0), so
  the next start showed a "game crashed" report. Likely a thread locking a mutex already destroyed at exit
  (static destructor order). Not symbolized (that build was replaced). Report saved:
  build/android/run/v060/crash-report-9d7953e.txt. Next: reproduce (start, then leave/close the app), symbolize
  with the NDK llvm-symbolizer on the same build, stop helper threads before exit.


## 2026-11-08, later (PC "Mike"): Android crashes at app exit fixed

- **Crash 1 (new, reproduced first try on the S23):** opening the game, pressing Back (it goes to the background
  and keeps running), returning and removing its task (`cmd activity stack remove`, like a swipe from Recents)
  gave SIGSEGV at address 0x98: the render thread found the swapchain out of date, `swap_recreate` called
  `SDL_Vulkan_CreateSurface` after Android had destroyed the window (null ANativeWindow). Symbolized with the NDK
  llvm-symbolizer (`swap_recreate` <- `acquire` <- `present_picture` <- `efb_copy`). Fix (render_vk.c, Android
  only): no native window (`SDL_GetWindowWMInfo`) -> skip the frame. Tested: 5 closes in a row (3 straight, 2 with
  Back + return first) end with the normal system kill (signal 9), no crash report on the next start; Home and
  return still runs at 59.9 fps [likely: the crash happened once before the fix, so this is not proof].
- **Crash 2 (the 2026-11-07 report, SIGABRT in `std::mutex::lock`):** `exit(0)` on the render thread runs the
  C++ static destructors while the menu's helper thread still uses `g_mx`; bionic aborts on a destroyed mutex.
  Fix (menu.cpp): `g_mx` and `g_banner_lock` are never destroyed (like `g_cv`). Not reproduced: the
  `exit(0)` path (menu Quit, or SDL_QUIT) was not driven on the phone [likely, from the code and the report].
- PC: builds, starts minimized, closes normally (exit 0). Mac's fd3afff (iOS clock hold) also checked on PC.
- Local only: the user's new round icon (Downloads/SonicRidersFanIcon.png) for all local builds (NOTES.local.md).
- 32-bit Android (redditor request): looked at, not built (user waits for the phone model). Needed: an
  armeabi-v7a ABI in android_build.py/configure.py, a 32-bit SDL, a 512 MB guest window reservation that may not
  fit, crash-handler registers; no 32-bit test device (the S23 cannot run 32-bit apps).

## 2026-11-08, evening (PC "Mike"): bloom only in races; frame rate work started

- Bloom made character select almost white (user). Each frame now carries `in_race` (top mode = race); the
  GL post pass uses bloom 0 otherwise, grading stays. P1 route with SR_BLOOM=100: Player Entry normal [confirmed,
  frames]. Pushed 016497b. User likes the race bloom and stronger presets.
- Frame rate presets (user: 30, 45, 60, 120, 145, 180, 240, unlimited; 145 taken as 144). The game's physics are
  60 steps/s (its 30 fps mode = 2 steps per drawn picture), so above 60 needs in-between pictures. WIP branch
  `fps-interp`: pool of 4 frames, A and B held; draws paired by (prim, count, textures, position-matrix mask);
  paired matrices (12 words + normal 9) and projection lerped; rotation jump > 0.35 keeps B; vertices uploaded
  once per game picture; retire() when a frame is given back; vsync only when display Hz = target, otherwise a
  timer; FPS counter from the render thread (g_render_counts_fps). Tested: builds, 30 s intro at 120 [uncertain:
  no race yet].
- Custom music (Discussion #17, reddit): answered for the user; planned for the release after next.

## 2026-11-08, night (PC "Mike"): frame rate presets merged

- P1 race at SR_FPS=120 (fps-interp): 2 pictures per VI field, race clock 8.3 s per 1000 pictures; consecutive
  race frames change by a steady amount (no repeats or jumps); race start camera and HUD fine; >99% of draws
  paired [confirmed, frames]. Start-dash double images are the game's own blur (same at 60) [confirmed].
  Low FPS counter in dense screenshot runs = PNG saving, not the renderer.
- Presets in F1 > Performance (PC only) and the launcher (`pc_fps` saved by both; 30 = FR_30, 60 = pc_fps 0).
  Launcher SR_LAUNCHER_TEST "pc_fps=144" reached the game's renderer [confirmed]. Logs: measured rate in the
  `[gl] in-between` line, `PC pictures` in `[settings]`.
- Rates: 45 holds 45.0; unlimited at 4x+8x MSAA ~100-140/s, 2x+4x 250-350, 1x 400-1200 (RTX 3060) [confirmed]:
  GPU-bound, the menu note says to lower resolution. Merged to main 7487ffb with the Mac's iOS prep; a PC
  check run after the merge was slowed by another GPU user [uncertain]. Not accepted by the user yet.

- Hookshot (OoT Switch 2 -> PC, GPL-3.0) studied for ideas (user tip): notes/plans-2026-11.md "Ideas from
  Hookshot". Ideas only, no code (we are MPL-2.0).
- User played the frame rate presets: accepted ("about as close to eye candy as you can get without an HD
  remake"). Next: Hookshot ideas 2-4 + FSR sharpening.

## 2026-11-08, evening (Mac "Mac"): iOS verified on four devices, release prep

- "An error has occurred" (the GameCube disc-error screen) after 3 min with the iPhone locked: the time base kept
  running while the app was suspended (182 s jump), so the SDK's drive timeout alarm fired on waking (patch log
  80012398). Fix: `rt_clock_hold` (cpu.c), called by `rt_host_pause`: rt_ticks stands still while paused and
  carries on from the same value. User re-test: 3 min locked mid-race, no error [confirmed]. fd3afff.
- Touch (iOS only, touch_android.c `#ifdef SR_IOS`): unit in points (iPhone 340, iPad 390) instead of the screen
  height (the iPad had twice the phone size), bottom controls lifted, right cluster 0.07 unit in, START 0.5 unit
  from the right edge (Control Center swipe) [accepted: "controls felt good", 1-lap iPhone race].
- Races on touch, from device logs [confirmed]: iPhone 17 Pro 59.9 fps (GPU 2.5-3 ms); iPad Pro 11 M1 59.5
  (2 ms); iPad A16 59.3 (3.5 ms; hitches only first-use pipelines); iPad 7th gen (A10) ~57 avg, dips to 40, GPU
  ~10 ms avg / 33 max, 91 hitches with "GX draws" 40+ ms (not pipelines, not heat) [likely GPU-bound].
- Release prep: tools/setup_mac.py + make_release --flavor ios + INSTALL/README; ios_build.py finds the team
  from Xcode's account list, no team = unsigned .ipa (Sideloadly). Cold test from the zip (fresh folder +
  tools, --unsigned) PASS in ~2 min [confirmed]. Sideloadly install on the A16 iPad: black screen = (1) the
  Desktop .ipa predated the disc message, Sideloadly's new bundle ID gave an empty Documents; (2) the next one
  hung at the loading icon after the .iso was dragged in, booted fine when restarted [likely: opened mid-copy].
  Fixes: .iso also found at the top of Documents; size check (incomplete image message); the message box needs a
  window attached to the scene (ios_attach_window) or it waits unseen on black [confirmed on the iPad Pro, user].
  Default app icon = the save icon from _Main.rel, 32x nearest [confirmed, user].
- Facts: a free Apple ID allows 3 sideloaded apps per device (install error MIInstallerErrorDomain 13); devicectl
  `device capture screenshot` gives black frames on the iPad Pro; rt_log flushes at most once a second
  (SR_LOGSYNC=1 for every line).
- Not tested: a Mac without Homebrew/Xcode; the signed install route from the zip.
- Renewal with Sideloadly on a Mac-installed app (iPad Pro): with Advanced Options bundle ID = the app's own ID it
  replaced the app in place, disc image and saves kept [confirmed]. Without it Sideloadly adds the team ID
  (a second empty app, seen on the A16 iPad). Docs + setup: "renew the same way you installed", the app ID in
  "How to renew (every 7 days).txt" next to the .ipa.


## 2026-11-08, late night (PC "Mike"): Hookshot ideas 1-4 (background pad, dedicated GPU, 5 logs, FSR 1)

- Controller in background: setting `pad_background` (default on), SDL hint `SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS`
  set before SDL init and re-set when changed (render_gl.c `sync_fullscreen`); F1 > Controls + launcher Controls.
  Compiles; launcher -> game round trip (pad_background=0 reached the game's `[settings]` line) [confirmed]; not
  tried with a real pad and another window focused [uncertain].
- Dedicated GPU: `NvOptimusEnablement` / `AmdPowerXpressRequestHighPerformance` exported from sonicriders.exe
  (platform_host.c; llvm-objdump lists both). `[gl]` still names the RTX 3060 [confirmed]; the desktop has one GPU,
  so the Optimus switch itself is untested (needs the gaming laptop) [uncertain].
- Five logs on PC (platform_host.c, no-console start) and Linux (`Sonic Riders.sh` from setup_linux.py):
  sonicriders.log, .prev.log (names kept for iOS / tools/ios_run.py, Mac checked), .prev2-.prev4. Four starts via
  Start-Process rotated correctly [confirmed]. Bug-report zip lists all five (not run) [likely]. iOS/Android
  branch, iOS stderr and log.c flush untouched.
- FSR 1: AMD's ffx_fsr1.h (MIT, notice kept) ported to GLSL 3.30 (runtime/src/platform/host/fsr1_gl.h: texelFetch
  instead of textureGather). `fsr_present` replaces the linear present blit when `sharpness` > 0: EFB part copied
  upright, EASU to the window's picture size if bigger (else linear), RCAS into the window (100% = AMD's max,
  -1 stop per 50%). Slider in F1 > Display and the launcher Graphics page; `SR_SHARPNESS`. HUD is sharpened too
  (part of the EFB). Det-route P1 race at 1x/2x and 0/50/100%: right orientation and colours, crisper edges at 1x
  (EASU), no halos; 100% brings out texture grain [confirmed, frames]. 120 preset holds 119.9-120.1/s at 3x+2x
  MSAA with 100% sharpness; in-between pictures sharpened fine [confirmed]; unlimited rates too noisy to show the
  cost. Launcher round trip sharpness=40 [confirmed]. Not played by the user yet.
- Bug found while testing: a scripted edit to the launcher's settings_save missed silently, so the launcher
  dropped the new keys; fixed and retested.
- Follow-up: the game's own settings_save also missed the two new keys (a scripted edit that did not match;
  the -Wformat-extra-args warning was hidden by a too-narrow grep of the build output). F1 changes to sharpness /
  background pad applied in the running game but were not saved. Fixed; settings.c compiles clean [confirmed];
  the exe not relinked yet (a game was running). Lesson: assert every scripted replace; grep builds for "warning".
- User played FSR sharpening + the background pad option: **accepted** ("I absolutely love it"). Exe relinked with
  the save fix after the game closed (clean build, 0 warnings). A scripted F1 toggle to prove the save did not
  change any option (menu focus), so save + restart stays unproven by run [likely].
- "Still copying" message (ef6c112): tested by a devicectl copy on the iPad Pro (0 -> 4.7 MB in 1.5 s) and by the
  user with a Finder copy on the A16 iPad [confirmed]. The user's first attempt showed nothing because the Desktop
  .ipa had not been rebuilt after the visible-message fix (rebuild the Desktop .ipa after every runtime change).
  Finder after an app reinstall: "The required file cannot be found" until refreshed [confirmed, user].


## 2026-11-08, night (PC "Mike"): v0.7.0 released

- Zips from c9a2f98 (PC, Android, Switch, Linux); cold Windows Sandbox PC PASS (2 + 1 min), Android PASS (2 + 2 min)
  [confirmed]. Tag v0.7.0 at c9a2f98, published as Latest; v0.6.0 release delisted (tag kept). iOS zip: Mac makes,
  cold-tests and uploads it to the release. GBAtemp post draft written for the user (not in the repo).

## 2026-11-08, late night (PC "Mike"): freeze while recording with ShadowPlay; stale build label

- User: game froze after character select, while loading a race, with NVIDIA ShadowPlay recording (Alt+F9). The
  normal PC run writes no log. Retest with `SR_LOGSYNC=1 SR_DVDLOG=1`, ShadowPlay recording, a full race: no freeze,
  only a few 50-70 ms hitches (waiting for the render thread). Not reproduced, not fixed [uncertain]. The renderer
  uses one GL context on one thread, so the known multi-context overlay conflict does not apply. Suggested OBS Game
  Capture for clips; if it freezes again, catch the hung process with logging on.
- The log's `[build]` line said v0.6.0-4 on a v0.7.0 checkout: gen/version.c was written only by configure.py.
  Now `tools/write_version.py` also runs before every ninja build (restat: an unchanged id rebuilds nothing;
  checked: second ninja run does only VERSION) [confirmed]. Release zips were already right (VERSION file); no new
  release, per the user.

## 2026-11-09: update notice on PC (launcher + game), issue #18

Issue #18 (game stuck on Player Entry in Grand Prix) came from v0.6.0 although the form said 0.7.0; the reporter
was asked to update. User's request: prompt anyone on an older version. Implemented `runtime/src/update_core.h`
(header shared by the game and the launcher: WinHTTP GET of api.github.com releases/latest, `tag_name`, compare
vX.Y.Z), `update_check.c` (helper thread at start-up; banner for 20 s; F1 > About line, download button, setting
`update_check`), launcher sidebar button + About line. Windows only; Switch, Android, Linux and iOS do not check.
- Tested [confirmed, frames]: game labelled v0.6.0 -> log "[update] v0.7.0 is available", banner on screen,
  F1 > About shows it; launcher as v0.6.0 shows "Update available: v0.7.0" + "Download update", as v0.7.0 nothing.
- User's decision: ship it in the v0.7.0 PC zip (assets replaced, release description notes it). Players already
  on v0.7.0 get it with the next download; it only prompts from the next release on.
- Same day: new launcher icon `launcher/icon_256.png` + `icon_32.png` (pinned in OWN_ART) (Super Sonic art made by the user with ChatGPT; user's choice for
  the public build); PC zip rebuilt and re-uploaded to v0.7.0. Icon in the .exe checked [confirmed].

## 2026-11-09: Switch / Android installer window (launcher in installer mode)

User's request: the Switch and Android .bat installers as a window like the PC launcher. The launcher exe, named
`Install Sonic Riders (Switch|Android).exe`, becomes an installer (notes/launcher.md "Installer mode"): disc image,
SD card (auto-found) or phone, own icon, Switch HOME-screen icon + prod.keys, Android SDK licence; runs setup.ps1
with -Yes and the answers. The .bat stays as "... - command line.bat".
- Tested [confirmed]: pictures of both modes and the PC launcher unchanged; a full Switch build through the
  installer (SR_LAUNCHER_INSTALL, no SD card): PASS, setup exit 0, .nro built. Not tested: copying to a real SD
  card, the HOME-screen icon, an Android build/install through it, a cold Sandbox run (user chose to replace
  the v0.7.0 zips directly).

## 2026-11-09: v0.7.1 (installer SD-card fix, bigger launcher text)

User report (picture): the Switch installer failed at step 2 with "Test-Path : Illegal characters in path" after
picking the SD card F:. Cause: the path was passed as "F:" + backslash + quote; a backslash before the closing
quote escapes it, so setup.ps1 got `F:"`. Fix: `qpath()` quotes every path and adds "." after a trailing
backslash. Tested [confirmed]: full Switch build through the installer to a test SD folder given with a trailing
backslash: PASS, .nro copied and verified. Also: fonts 17/14/40/28 -> 20/16.5/40/28, window 1280 x 820 (clamped to
the work area), shorter checkbox labels with notes, SD picker sized to its column (pictures of all modes).
Released as v0.7.1 at the user's request (no Sandbox run; iOS zip made here from the same source).

## 2026-11-09: in-launcher updates with release notes (v0.7.1 zips replaced)

User's request: launchers/builders show the changelog and download the update right there. Launcher + Switch /
Android installers: Update page with the release notes and DOWNLOAD AND INSTALL (download, unpack over the folder,
restart; PC: Rebuild prompt). Game: release notes in F1 > About (Windows). Not on the consoles yet: the Switch
build has no TLS library; the Android app has no check (a later step: Java HTTPS, notice only, since a new APK
must be built on the PC). Tested [confirmed]: Update page picture with the real v0.7.1 notes; update test PASS in
an unpacked PC zip and Switch zip (real 3 MB download, exe swapped to .old, saves kept); F1 > About picture with
the notes. Found on the way: the exe crashed at exit (an update reader thread left joinable) and the marker folder
was missing; both fixed before the release. No Sandbox run (user: replace v0.7.1 directly).

## 2026-11-09, Mac launcher for the iOS builder (Mac session, request relayed from the PC session)

- Asked: make the iOS .command a launcher like PC/Android/Switch, custom icon from any picture, fix the missing
  execute bit, make the Gatekeeper first start easy.
- Execute bit: v0.7.1's iOS zip already stores the .command as 0755 with Unix origin; cold Archive Utility
  extracts with and without a quarantine flag kept 0755. Not reproduced [uncertain what the user hit]. macOS 27.2
  shows downloaded *scripts* a separate "File Not Opened ... Scammers often encourage ... running scripts" dialog
  (Quarantine.loctable), a likely cause of the trouble [likely]. Zip entries now also carry S_IFREG.
- Built: launcher/mac/SonicRidersLauncher.swift -> Sonic Riders Launcher.app (tools/build_mac_launcher.py, ad-hoc
  signed after assembly), shipped by make_release.py --flavor ios with START HERE (Mac).html; setup_mac.py --icon
  any picture (sips centre square, flatten_png now 8/16-bit, grey/palette). Launcher removes quarantine from the
  whole folder at start; finds its folder through App Translocation.
- Tested: icon conversion PNG/JPG/HEIC/GIF/BMP/TIFF, 16-bit RGBA, transparent GIF [confirmed; WEBP read not tested,
  no writer to make one]. Quarantined binary run from a shell is killed (exit 137) until approved [confirmed].
  Cold zip -> launcher build -> .ipa with the HEIC icon (1024 px AppIcon in Assets.car) [confirmed]. Pages checked
  by off-screen pictures (SR_LAUNCHER_SHOT).
- Unproven: the four Gatekeeper clicks done by a person (drawn dialogs use macOS's own strings; the last
  confirmation dialog's wording not seen), Install/Renew pages with a real device, a Mac without Xcode/Homebrew.
- Later: the user ran the zip's first start on macOS 27.2 and sent screenshots. Real order differs from the
  first drawings: in the "Not Opened" alert the blue default button on top is Move to Trash (Done below, grey);
  after Open Anyway in Settings a second alert "Open “X.app”?" has Move to Trash / Open Anyway / Done, then Touch
  ID or Use Password, then the launcher asks for Downloads and Desktop access. START HERE, INSTALL and README-FIRST
  redrawn / reworded from the screenshots [confirmed, user].

## 2026-11-09: v0.7.2 released (Mac launcher)

User: "Works! go ahead and new release v0.7.2" after the first start of the Mac launcher from the test zip. Tag v0.7.2 on
8045090; PC, Switch, Android, Linux zips from that commit. The in-launcher update code (in the replaced v0.7.1 zips) had
never had a cold Sandbox run, so the user chose to run it first: PC PASS (2 + 1 min), Android PASS (2 + 2 min), both with
a normal path and a path with spaces [confirmed, cold]. Note: while the Sandbox maps build/release, new zips cannot be
renamed into it (WinError 32); use `--out` to another folder until it closes. v0.7.1 release delisted (tag kept). iOS zip
from the Mac session. Not tested: updating from v0.7.1 to v0.7.2 through the launcher's Update page [uncertain].

## 2026-11-09, v0.7.2 iOS zip (Mac session)

- SonicRiders-iOS-Setup-v0.7.2.zip made with `make_release.py --flavor ios --ref 8045090` (with `--ref v0.7.2` the
  VERSION file names the annotated tag object 5e2b7ed0, not the commit the other zips name; same tree). Cold test:
  quarantined zip, Archive Utility extract, launcher + .command 0755, codesign valid, spctl "rejected" (the Open
  Anyway route); launcher-driven build from that folder, 7/7 steps -> .ipa [confirmed]. Not covered: fresh tool
  downloads (the launcher uses the cached tools folder), install on a device from this zip. Uploaded to the release.

## 2026-11-09: v0.7.3, launcher update never replaced VERSION

User report: on a v0.7.1 Switch installer folder, DOWNLOAD AND INSTALL downloaded and asked to restart, and after the
restart the update was offered again. Found in the folder: CHANGELOG was v0.7.2 but VERSION still "v0.7.1 (9a97e9a0)".
Cause [confirmed]: apply.ps1's robocopy skips files whose size and time match; make_release stamped every entry
2026-01-01 and VERSION is 18 bytes in both versions. Any same-size changed file was skipped the same way. Fix: robocopy
`/IS /IT /IM` (/IS /IT alone still skipped it: newer Windows classes it "modified"), and zip entries carry the commit
time. Tested by script with the real zips [confirmed]: old script + v0.7.2 zip on a v0.7.1-state folder reproduces the
bug; new script + same zip -> v0.7.2, 184/184 files equal; old script + v0.7.3 zip on a v0.7.2 folder -> v0.7.3,
184/184 equal (so released launchers update correctly). Cold Sandbox PC + Android PASS. The user's folder was finished
to v0.7.2 by hand. Not tested: the click-through in a real launcher from v0.7.2 to v0.7.3 [likely fine: same script].
- Same day, found by the Mac session: the commit time in the zips is UTC, but zip times carry no time zone and are
  read as local time, so west of UTC the files were dated hours in the future and ninja redid 87/87 steps after a
  build until the clock passed it. make_release now stamps commit time minus one day. The four v0.7.3 zips were
  rebuilt from 6db6158 and replaced on the release (contents identical except the launcher exe's 2-byte PE
  timestamp) [confirmed]. iOS zip: the Mac session uploads it after the user approves.

## 2026-11-09, v0.7.3 iOS zip (Mac session)

- Built from 6db6158 and cold-tested (quarantined Archive Utility extract: 0755 kept, codesign valid, spctl
  "rejected" = Open Anyway; launcher-driven build 7/7 -> .ipa) [confirmed]. Found: the first commit-time stamps
  were UTC written as zip DOS time (no timezone), so files extracted west of UTC were dated in the future; on this
  Mac (EST) `ninja -n` right after a full build still wanted 87/87 steps [confirmed]. make_release now stamps
  commit time minus 1 day (PC session). iOS zip rebuilt with the fix (entries dated 2026-11-08 23:06:50) and
  uploaded with the user's OK; the release asset is byte-identical to the local zip [confirmed]. The Mac side has
  no size+time-skipping copy step (no self-update; ditto into a fresh folder; shutil copies always write).
- Accepted: the user clicked DOWNLOAD AND INSTALL in their v0.7.2 Switch installer folder and got v0.7.3 ("worked
  beautifully") [confirmed, user].
- Same day: repo description now names every platform; README banner `docs/images/banner.jpg` (fan art, unknown
  artist, credit line asks them to open an issue; pinned in OWN_ART). User back Thursday 2026-11-12.

## 2026-11-09, iOS pads and app IDs

- iPad (Xbox One and PS5 pads): A / Cross paused the race instead of jumping [confirmed, user]. Cause [likely, not
  yet checked in the SDL source or on the device]: iPadOS also sends pad buttons as UIKit presses; SDL2's uikit view
  maps Select to Enter, and the keyboard's Enter is START in `input_sdl.c`. Fix: under `SR_IOS` the keyboard is
  ignored while a controller is open. SDL 2.32.10 `scancodeFromPress` checked by the Mac (Select -> RETURN) [confirmed].
  **Accepted**: iPad Pro 11" 3rd gen, Xbox One and PS5 pads, build v0.7.3-9-gee3aaa14: "Both controllers now work as
  intended" [confirmed, user]. Not released yet.
- Updating with Sideloadly made a second app (new bundle ID, empty Documents) on the iPhone and the iPad
  [confirmed, user]. The old apps were Xcode-installed (`net.srnative.sonicriders.t<hash>`); Sideloadly's default
  appends its team ID. The iPhone took the update with the old ID entered by hand. The Mac backed up all saves (iPhone, 3 iPads).
  Device IDs differ (iPad Pro plain `net.srnative.sonicriders`, others `.t<hash>`). Plan (Mac, own commit): reuse an
  installed app's ID; new installs use `<ipa ID>.<TEAMID>` = Sideloadly's default; Files-app save-copy section in INSTALL.md.
- Stable app IDs (Mac). Sideloadly's default turned out to ALWAYS append ".<team>": an .ipa already carrying
  `net.srnative.sonicriders.<team>` became `...<team>.<team>` (iPad Pro, user ran Sideloadly) [confirmed]. So the plan
  changed: signed builds default to `<base>.<team>` and the .ipa gets the plain `<base>` ID (ios_build.ipa_bundle_id,
  make_ipa rewrites Info.plist); setup_mac.py picks the device before building and reuses an installed
  net.srnative.sonicriders* ID (else the last build's); renew notes say "defaults" or "untick" to match; INSTALL.md
  has "Ended up with two Sonic Riders apps?" (Files app). Tested: devicectl install of `<base>.<team>` on the iPad
  Pro, then Sideloadly with defaults and the `<base>` .ipa -> still one test app [confirmed]; both test apps
  removed afterwards, the user's app, save and disc untouched. setup_mac's new functions checked against the iPad
  Pro (plain ID), iPhone (`.t<hash>`) and no device (last build's ID) [confirmed]; a full setup_mac run (cold
  test) not done yet [uncertain]. Older `.t<hash>` installs keep their ID (Sideloadly: untick).

## 2026-11-10: v0.7.4 (iOS controllers, stable app IDs)

Released: tag v0.7.4 on 039bd81, five zips (PC, Switch, Android, Linux, iOS from the Mac). Contents: the iOS pad fix
(pad A paused the race; accepted on the iPad Pro, entry above) and stable iOS app IDs. The cold Sandbox test was
skipped at the user's request, so this release was not tested cold [not tested].

## 2026-11-10: GitHub shows the last 5 releases

User: "I want people to be able to see the last 5 releases from the most recent one" (replaces the only-latest rule).
v0.7.0, v0.7.1, v0.7.2, v0.7.3 re-created from their kept tags with `--latest=false` (v0.7.4 stays Latest, so the
launcher's update check is unchanged), notes from CHANGELOG. Zips re-uploaded from build/old and build/release; each
zip's VERSION names its tag's commit [confirmed]. Not restored: v0.7.1's zips (not kept; release has notes only) and
the iOS zips of all four (made on the Mac). From now on: publish the new release, delete the one that falls to 6th.

## 2026-11-10 (night): picture options for every platform, plan only

User's task: the PC F1 > Display set on Linux/Deck, Android and Switch (replaces "PC only"). Session ended early
(model change) with the survey and plan done, no feature code. Findings: Linux builds the same render_gl.c and menu
block, so it already has everything [confirmed, code]; Android/Switch have only 1x/1.5x/2x; MSAA and per-pixel
lighting are the large items (lighting needs lit variants of the specialized shaders). Order agreed by the user:
Linux check, shared menu, Android (resolution, FSR 1, colour, bloom), Switch the same, then MSAA, then lighting.
Design: notes/picture-options-port.md. Linux: the WSL run with captures was started and skipped at the user's request [not tested].

## 2026-11-10/11 (night): picture options on Linux, Android, Switch; fan icon; phone menu scrolling

- Menu: `PIC_*` defines per platform in menu.cpp (an option shows only where its renderer does it). PC/Linux all;
  Android and Switch: resolution 1x/1.5x/2x, Sharpness (FSR 1), Bloom, Colour. MSAA and smooth character lighting
  stay PC/Linux (MSAA needs a resolve before every EFB copy; lighting needs lit variants of every specialized shader).
- Linux [tested]: WSL build, perf-test route, off vs 3x + MSAA 4 + bloom + FSR + lighting + Vivid: frames right.
- Android (render_vk.c) [accepted: "Absolutely gorgeous on my phone. FPS was more than acceptable. Approved."]: S23
  Ultra, 1x, fit-window: demo 1P 59.4 fps off / 57.9 with bloom 60 + Vivid + FSR 60 (854x480 -> 2562x1440); GPU about
  +8 ms in menus (FSR at 1440p), +2-3 ms in races. Menu taps (adb, wireless) change and save the options.
- Phone menu could not be scrolled by finger (the Display tab is taller than the screen): `touch_scroll()` (a
  vertical drag scrolls and lets go of the widget it started on) [tested, adb swipes; accepted with the above].
- Switch (render_deko.c, Vulkan quad shaders built for deko3d with `QUAD_DK`, uniform buffer 3) [accepted: 60 and
  pretty for the most part, dips in heavy areas; 2x suits 30 fps]. OLED handheld, overclocked 1785 / 614 / 2133,
  1x, demo 1P GPU per frame: off 6.9 ms, bloom + Vivid 9.0 ms, + FSR 13.2 ms; game 59.94 fps in all (switch-remote
  perf-test runs). Hardware bug found: FSR's integer clamp + texelFetch read only the first column on the console
  (horizontal stripes; fine in Eden and on Vulkan); float coordinates + nearest sampler fixed it. All dksh
  `per_warp_scratch 0`.
- Game icon: cedry2kio's fan-made round icon (DeviantArt) on a black background, `setup/icon.png` (+ 256 JPEG for the
  NRO), the default in setup.ps1 / setup_linux.py / configure.py; README credit; guard allow-list (user's OK).
  The launcher keeps the AI art icon.
- `SR_BLOOM` / `SR_GRADE` moved to settings.c (all platforms); `SR_RES=0-2` added.
- Released v0.8.0 (tag on 54997c5; PC, Switch, Android, Linux zips; iOS to follow from the Mac). Cold Sandbox: the
  first PC run FAILED in setup step 2 (the new default icon's PNG -> ICO step wrote into build\ before it existed;
  that path only ran for a player's own picture before) [confirmed, setup log]; fixed in 54997c5, PC PASS (2 installs,
  one with a space) and Android PASS [confirmed]. v0.7.0 delisted (tag kept); reply posted in Discussion #19.
- Switch SD: sonicriders.nro = the v0.8.0 code (+ NRO icon); new HOME-screen forwarder with the fan icon as
  /switch/sonicriders/SonicRiders.nsp (user installs it with DBI); leftovers moved to /switch/sonicriders/_delete-me.
- PC check before the release: build OK; perf route with bloom + FSR + Vivid 59.94 fps, frame right [confirmed].

## 2026-11-11 (morning): game icon swapped to cedry2kio's "Sonic Riders Icon 3"

- User's choice: the same artist's other icon (DeviantArt "sonic_riders_icon_3"), transparent outside filled with the
  blue the iOS build showed (RGB 12, 62, 144). `setup/icon.png` (512) + `setup/icon_256.jpg`, guard hashes updated
  (1a195a4). Launcher icon unchanged; README credit unchanged.
- v0.8.0 PC/Switch/Android/Linux zips rebuilt from 1a195a4 and replaced on the release (tag stays on 54997c5);
  downloaded PC zip has the new icon [confirmed, hash]. Original zips kept in build/old/release-v0.8.0-first-icon/.
  Not rebuilt: the user's Switch SD forwarder NSP and NRO still show the old icon until rebuilt.

## 2026-11-11, Mac: v0.8.0 iOS zip, bloom on character select

- Picture options on for SR_IOS (menu.cpp, the Android set on render_vk.c / MoltenVK) and the fan icon as the only
  default iOS icon, no save-icon fallback (matches ca93fdc): 42c9217. Perf route [confirmed, logs], options off vs
  SR_BLOOM=60 SR_SHARPNESS=60 SR_GRADE=0,118,160,0: iPad Pro 11 M1 (wired) 1P 59.5 / 2P 59.9 fps -> 59.9 / 59.9;
  iPhone 17 Pro 59.9 / 59.9 -> 59.9 / 59.9 (game 0.9 -> 1.0 ms per step), FSR 854x480 -> 2146x1206, all states
  specialized. Frames look right (different moments, no SR_DETCLOCK: not a pixel diff). One iPhone 1P shot with
  options on has a big white haze, probably game dust made brighter by bloom + contrast [uncertain].
- Bloom lit character select on the iPad (user): GAME_TOP_MODE stays 8 there. in_race now also needs fewer than 8
  frames in a row with GAME_MENU_FLAG set (results screen keeps bloom): 00d3861, shared by all renderers. iPad: no
  bloom on character select, bloom in races [confirmed, user]. PC route check: PC session. Not in the other
  v0.8.0 zips.
- User played the iPad Pro build on max settings: "runs so so well ... flawless" [accepted, iPad Pro]. iPhone: perf
  route only. Finger scrolling: not checked separately.
- SonicRiders-iOS-Setup-v0.8.0.zip from 00d3861 uploaded to v0.8.0, the notes' "later today" line replaced
  (user's OK) [released]. Not done: a cold Mac test from this zip.
- Device notes: devicectl install with a different bundle ID = a second app (empty Documents): build with
  `--bundle-id <installed ID>` (`devicectl device info apps`; the test devices' IDs: NOTES.local.md). Sideloadly:
  untick "automatic bundle ID" and type that ID. iPhone wireless
  link failed (CoreDeviceError 4000 "Can't assign requested address", also on cable) until an Xcode update and a
  phone restart; error 4016 = not unlocked since restart.

## 2026-11-11 (PC "Mike"): icons, bloom check, v0.8.0 zips replaced again

- Save icon never a default any more (user): setup.ps1 no longer writes build\icon.ico from _Main.rel; configure.py
  makes build/icon_default.ico from setup/icon.png (default_pc_icon); setup_linux.py and the Switch forwarder default
  to setup/icon.png (ca93fdc); iOS the same on the Mac (42c9217).
- PC check of the Mac's bloom fix 00d3861 (SR_BLOOM=100, scripted 3-lap Metal City Free Race, minimized): Player
  Entry before the race and Normal Race / Track Select / Player Entry after "Back to Menu" without bloom (post-race
  Player Entry mean RGB equal to pre-race), race and results screen with bloom [confirmed, frames].
- User: keep it on v0.8.0. PC/Switch/Android/Linux zips rebuilt from be45877 and replaced on the release (tag stays
  on 54997c5); cold Sandbox PC (2 installs, one with a space; fan icon in the log) and Android PASS [confirmed];
  downloaded PC zip = built zip [confirmed, hash]; release notes got a bloom line. Old zips in
  build/old/release-v0.8.0-before-bloomfix/.
- Guard: PAST_ART history allow-list from the Heroes repo (a09bbbb, user's request) as 71bcfd2, committed with the
  noreply identity; GitHub's history scan green again (it had failed on old versions of the icons and stick knob).
- S23: APK v0.8.0-4-g4a24700a installed over USB. Next-session prompts no longer go in STATE.md (user).

## 2026-11-12 (PC): 999 ring cap, launcher icon text

- Launcher step 3 named the memory card picture; now the fan icon by cedry2kio (7bc8a74). PC/Switch/Android
  installer modes opened for the user (SR_INSTALLER=switch|android).
- Ring cap: scan of build/gen for `cmpwi/cmplwi x,100` + `li x,100`: rings at racer + 0xB98 (stride 0x1080). Sites:
  per-frame racer loops 81831A78 / 8182B828 / 81835F28 (`if > 100 = 100`), branchless min 81815CA8/CB0, HUD rolling
  counter 8182BC20 / 81830628 / 81831CF8. 81973F4C / 81974AF0 are percentages (byte at 81AB7A1C), not rings.
  Pickups (+10/+20/+30 boxes 81889EB8.., 8188A658, 8195F7B0) write the racer's own word; no team/partner count.
- Test: scratchpad ringrun.sh (full-race route to field 20000, SR_POKEAT=14000:81A0E2D8:000000FA, SR_PEEK).
  999: 250 -> 279, HUD 3 digits; vanilla: 250 -> 100. A first vanilla run run in parallel stopped logging at field
  ~3750 (menus); alone it was fine [uncertain why].
- settings.ini never saved `update_check` (format string ended at sharpness): fixed with the new key.
- User: the next release waits for the Heroes alpha (notes open with a call for Heroes alpha testers).
- Later: menu label "Ring Limit set to 999"; with it a boost hit (fn 81849394, store 81849410) takes 100 rings,
  not all; the max-level item box (case 8188A0E8) no longer lowers rings above 100. Found with temporary
  `[ringdbg]` patches on every store to racer 0's ring word: 81817A58 (fn 81817264) is the fall-off-course
  respawn, rings -> 0 (seen in shots: fall, black fade, respawn). User chose 100 for falls too (patch keeps the
  old count before the store, r6 = 0 also clears other fields). PC run poked at 9500: 258 -> 158 -> 58 -> 0.

## 2026-11-12 (PC, later): v0.8.1 released with the Sonic Heroes alpha call

- User announced the Heroes alpha build and asked to release 0.8.1 with the call for alpha testers. Done: release
  notes open with it (link to the Heroes repo main page), README line 1 "Alpha testers needed:", the Windows
  launcher sidebar (all modes) gets the message + a "Sonic Heroes recomp" button [confirmed, SR_LAUNCHER_SHOT in
  PC and Switch modes], Linux and Mac setup print it at the end, Mac launcher About page [implemented, not built:
  needs a Mac]. Cold Sandbox PC + Android PASS (2 installs each) [confirmed]. Zips: PC, Switch, Android, Linux;
  no iOS zip (make_release --flavor ios builds the Mac launcher, only on a Mac).

## 2026-11-13 (Mac): v0.8.1 iOS zip; one app ID per player on iOS

- v0.8.1 had no iOS zip (needs a Mac). Built with `make_release.py --flavor ios --version v0.8.1 --ref v0.8.1`,
  cold Mac unzip test PASS (unsigned, fresh tools dir, 7/7 steps) [confirmed]; launcher About page shows the Heroes
  call [confirmed, shot]; uploaded to the release (user's OK). Bug found: an annotated tag as --ref stamped the tag
  object's hash (04573a6b) in VERSION; fixed in e52dad9 (`ref^{commit}`), rebuilt zip differs only in VERSION.
- Installing on the user's iPhone failed with "integrity could not be verified" (MIFreeProfileValidatedAppTracker):
  the build's ID (`<base>.<team>`) was new there and the free account's 3 apps were taken. Every device had another
  ID (`<base>` from unticked Sideloadly, `<base>.t<hash>` from pre-2026-11-09 Mac installs). User's plan: one ID
  for everyone. The tools always build `<base>.<team>` (Sideloadly's default makes the same); `ios_run.py install`
  moves an older-ID app (Documents copied to the Mac and checked, old app removed, new installed, copied back and
  checked); `status` / `devices --tsv` feed the launcher's Install page (cable device first, full names: names were
  cut at the first space before); `push-iso` skips a disc already there; About tab shows the App ID.
- Tested on an iPad (A16) over the cable: move `.t<hash>` -> `.<team>`, 7 files incl. the 1.4 GB .iso, card_a.raw
  MD5 equal, the game boots with the save card, About tab shows the ID [confirmed]; update path, push-iso skip,
  signed setup_mac.py run, launcher Install page line [confirmed]. Unproven: the old-ID warning on screen, a move
  at the 3-app limit, a Sideloadly renewal after a move [uncertain].
- Later: the user's iPhone moved over the cable (23 files incl. the disc, card_a.raw MD5 equal) [confirmed]; the
  iPad Pro (in use) updated in place under its old plain ID over the network, no launch. v0.8.1 release notes now
  list the iOS zip. v0.8.2 tagged on 13b02c5 (user: "release v0.8.2 with the iOS app ID fix"); iOS zip cold Mac
  test PASS [confirmed]; draft release with the iOS zip, PC session asked to add the other zips, run the Sandbox
  test and publish. Note: macOS's python3 is 3.9; make_progress.py needs 3.10 (`write_text(newline=)`).
- Then the user changed their mind ("i want this on the current release"): v0.8.2 draft and tag deleted (never
  published), PC session told to stop; CHANGELOG entries folded into v0.8.1; v0.8.1's iOS zip rebuilt from
  abedb6a (`--version v0.8.1 --ref HEAD`), cold Mac test PASS, launcher About "v0.8.1 (abedb6a0)" [confirmed],
  uploaded with --clobber; release notes got an "iPhone / iPad" section on how the one app ID works.

## 2026-11-13 (PC, Mike): gear Lv. 4 and Lv. 5; v0.8.1 preview

- User asked for Lv. 4/5 past the original 3 with the 999 ring limit; values: Lv. 4 at 200, Lv. 5 at 500, Blue
  Star 210/300 and 240/350 (top/boost), others scaled from their own Lv. 3. User's playtest of v0.8.1: capsule
  +100 and hit/fall -100 "worked perfectly" [accepted].
- Found statically (dtk asm) and checked in RAM dumps: level byte racer +0x102E, thresholds {30, 60, 255} at
  819C2B94, three 0x38 stat blocks from +0x8DC (top +0x08, drift dash +0x30, boost +0x34; Blue Star matches
  WtR_Flash's GameFAQs guide exactly) [confirmed]. No room for blocks 4/5 and ~100 readers of the byte, so the byte
  stays 2 and block 3 is raised/restored natively (game_levels.c, hooks in the racer loops) [confirmed, PC].
- The player's level-up is a fourth copy (fn 81836054, r31); the first three loops never saw racer 0. Replaying
  it with the byte shown as 1 for one check gives the game's own LEVEL UP!! panel, sparkles and air refill
  [confirmed, frames + RAM]; sound not heard (muted runs) [likely].
- HUD digit: the first guess (entries 0x87.., fn_1_2B3B8) was the wrong HUD; poking the REL table did nothing
  because the HUD reads a heap copy (RAM dump search). The 1P HUD (fn_1_31670) uses entries 0x12 + level (16x16
  row at the atlas top); a texture-pixel swap attempt showed nothing because of that. Now: "4"/"5" drawn into empty
  atlas spots at decode from the orange digits, cell pointer redirected per racer to entries at 0x80001F00
  (zero in RAM dumps) [confirmed 1P, frames]. Split-screen hooks unverified [uncertain].
- Speed field racer +0xAAC; boosting at Lv. 5 reached 301-333 [confirmed, RAM + speedometer 319 shot].
- Release notes of v0.8.1: "Coming next" preview with 4 pictures (release assets). The GameFAQs guide is kept
  locally (docs/local/, ignored; its author forbids re-hosting); docs/notes/gear-stats.md has the numbers + credit.
- Also: Mac session moved the iOS app-ID fix into v0.8.1 (v0.8.2 dropped by the user).

## 2026-11-13 (PC, Mike, night): gold capsule respawn, dash panels, Lv. 5 at 350, menu details

- Gold 100-ring capsule: the capsule update (REL fn_1_80380 = 8188043C, a task list node per capsule) reads its kind
  from work +0x50 when a racer touches it: 0x10 goes to state 4 with a 3 s respawn timer, 0x11 (the gold one) to
  state 0, gone for the race. Found from a pickup log hook + RAM dump scan (records with +0x1A item type 12) on a
  PC Splash Canyon route [confirmed]. With the 999 cap the gold kind takes the 0x10 path with a 25 s timer (user's
  value). The user played it on PC with SR_RECORD: 5 pickups, +100 each, >= 26 s apart [confirmed, log]. Recording
  header flags are little-endian (bit 2 of byte 16 = 999 cap); a cap-100 replay took it once only [likely: the
  replay drifts from the inputs once the code path differs].
- Scripted steering to the capsule was slow: VI fields are not det steps (SR_DETCLOCK input runs on steps; the log's
  vi_field_count drifts between runs). Asking the user to drive it with SR_RECORD was much cheaper.
- Dash panels: replaying the user's recording with an object-kind log found kind 0x83E setting the racer speed to
  the panel's work +0x3C (Splash Canyon 0.926 = 200 km/h; 256 -> 200 at Lv. 5) [confirmed]. Now max(current,
  panel) with the 999 cap: 256 stays 256; a slow arrival (speed forced to 0.3) still gets 0.926 [confirmed, replay].
  No extra push (chosen overnight, ask). 0x820 (ramp?) and 0x848 (dash ring?) also change speed, untouched.
- Lv. 5 moved to 350 rings (user, after an OLED run of the 200/500 build: 500 near impossible), weaker multipliers
  picked by us (Blue Star 205/288, 225/325); PC ring pokes: Lv. 4 at 210, Lv. 5 at 360, block values exact [confirmed].
- Settings menu: every help text gets a details arrow; first version made the arrows pad stops and Down skipped
  the next option (PC shots), so they are NoNav and Y / I toggle the highlighted option's details [confirmed, shots].
- Build note: ninja did not rerun the recompiler after a patches.txt edit once; running gcrecomp.py by hand fixed it.
- SwitchWakerHD v1.3.0 read for ideas (plans-2026-11.md end). Forwarder NSP rebuilt with "Icon 3" for the OLED.

## 2026-11-14 (PC, Mike): OLED fps dips investigated; 1.25x resolution; panels +25 / Speed Shoes +80

- User: fps "fluctuating HARD" on the OLED (handheld, overclock 1785 / 614.4 / 2133 per the sys-clk overlay, never
  changed). Settings: Fit window (wide), FOV 100-120 %, 1.5x then 1.25x, Auto (keep speed), bloom 70, grading,
  sharpness 50. Five logs (log-reader + own awk): dips to 30-45 fps happen in views with 4,000-5,900 draws/frame,
  where the GPU needs 15-17 ms and the GP thread 12-24 ms; light views hold 60 [confirmed, logs].
- A/B on the same settings, Metal City: v0.8.0 (sonicriders.v080.nro) dips the same way (14 of 48 race blocks under
  55, lowest 30) [confirmed, log], so the 999-ring changes are not the cause. Runs differ by how long they spend in
  heavy views. My guess at a lost sys-clk profile was wrong (the overlay showed 614.4 the whole time; sys-clk's
  config.ini there may not be what that build uses) - do not chase clocks from that file again.
- Added 1.25x (800x660) for Switch and phones (saved as resolution=3). Panels: max(panel, own + 25 km/h); Speed
  Shoes max(200, own + 80 km/h), tested on the user's recording. The settings-menu details drop-downs were removed
  (user does not like them).
- Open: the heavy-view cost itself (GP thread draw processing + GPU) at these settings; ideas in plans-2026-11.md
  (SwitchWakerHD list: PGO, tiled cache, core 3) and a steadier Auto (30 when busy) the user declined for now.

## 2026-11-14 (PC, Mike, later): Switch heavy-view dips fixed: three swapchain images; cheaper bloom

- **"GP thread busy" was mostly waiting** [confirmed, code + logs]: it was timed around gp_feed, which includes
  render_submit / render_take_free_frame (waits for the render thread). Heavy blocks: 24.7 ms "busy" = 17.1 ms
  waiting + 7.6 ms work. Real GP work in heavy views ~6-8 ms. Now logged apart ("+ X waiting for the render
  thread"); frame_pacing's Auto check uses the work only (8b8ed8c).
- **GPU cost split on the OLED** (handheld 1785/614/2133, Fit window wide, 1.5x, bloom 70, grading, sharpness 50,
  Metal City 1P; new `SR_GPU_AB=2/3/4`, rotating per frame on the same views) [confirmed, logs]: in heavy race views
  picture options ~5 ms (bloom ~3.0, FSR ~1.25, grading ~0.9), vertex lighting ~1.3, texgen ~0.8; tiled cache on
  +0.6 ms (worse). GPU time was the same at 1.25x and 1.5x. So specialized vertex shaders are worth ~2 ms at most.
- **Bloom/FSR passes** (8b8ed8c, 049f5b9): the bloom composite and FSR's 1:1 copy ran vk_blur with no direction
  (5 reads of one texel per pixel, the composite twice at full size). Now one-pass mix (vk_bloom_mix.frag), one-read
  copies, both blur rounds as one 17-tap pass, bloom + grading in one pass (vk_bloom_grade.frag). Same picture:
  same demo-race frame in Eden with SR_DETCLOCK + SR_GPU_AB_FIX, mean difference 0.3/255 (FPS counter only)
  [confirmed]. OLED A/B: -1.0 ms GPU per frame in heavy views, -0.25 ms elsewhere [confirmed]; per-pass timestamps
  (new "[deko3d]   picture options ... GPU ms/frame" line): bright 1.5, blur 0.36, bloom + grading 1.26, FSR copy
  0.33, FSR sharpen 1.04 ms. Pass and barrier counts were not the cost; picture reads/writes are.
- **Three swapchain images** (c840558; `SR_SWAP_IMAGES=2` = the old two): heavy views at 12-15 ms of GPU still ran
  46-52 fps with two, because a frame that ended just after a retrace kept the other image on screen and the next
  picture waited a whole refresh. Same settings and race, one run each [confirmed, logs]: two images 4-5k draws
  57.3 fps avg (low 39.3), 5k+ 52.9 (low 33.4); three images 59.9 (low 59.9) and 58.9 (low 56.2); GPU peak the
  same (17-18 ms). User: "best run yet", controls felt the same [accepted, Metal City 1P at these settings only].
- Eden v0.1.1 crashed at start (host access violation, log empty) on a fragment shader with an early `return`
  (vk_blur's first one-read version); the if/else form runs [confirmed, bisect]. Rule added to the shader notes.
- Not checked: other tracks, 2-4P, docked, stock clocks with three images; Android with the shared vk_blur change
  (Android always passes color.w = 0, so the old path) [uncertain, not built]; the PC Auto mode with the new GP figure.

## 2026-11-14 (PC, Mike, evening): v0.8.2 checks; Riders Crosswake charge jump

- v0.8.2 checks: OLED c840558 (user): Splash Canyon Lv. 5 at 350, gold capsule after 25 s, dash panel +20-30,
  docked 60, 2P handheld/docked 60 [accepted]. Logs (log-reader): 59.9 fps; above 6k draws 55 handheld / 54 docked,
  GP thread 14-15 ms the limit; handheld 2P "game code" hitches 60-170 ms [confirmed, logs]. S23 (wireless adb,
  perf demo, 1x bloom 60 FSR 60): main and a v0.8.1 APK built from the tag give the same 1P 52 / 2P 57 fps, so the
  vk_blur change costs nothing; both below the 2026-11-10 record (57.9), the phone's state [likely]. The first
  S23 run (49 fps) used the phone's own 1.5x + sharpness 100. PC Metal City race on Auto: avg 59.9, no window
  below 58.5 [confirmed]; a first try at 30 fps came from docs saying SR_FRAMERATE=2 is Auto (it is 1; note fixed),
  and a 30 s stall in another try came while the PC was building the old APK on all cores [likely].
- Charge jump: a debug build logging every store to player 1's speed (+0xAAC, 316 sites, local only) during the
  user's PC race found fn_1_6D5D4: while racer +0xA28 bit 0x1000 is set it subtracts 0.009259 x (t/50)^2 per step
  (t = +0x9F4, max 50) down to 80 km/h and zeroes +0xAA8 [confirmed, log + disassembly]. game_levels.c delays that
  curve (hooks 8186D6AC, 8186D750). The user then found that a hold right after a boost still slowed at once:
  SR_RAMSAMPLE of the user's recording showed a charge clears the boost bit 0x400 and the decay above top speed
  (store 81815ABC, racer r24) takes over [confirmed]; it now waits too. User picked 0.75 s after playing 1 s.
  Verified by replaying the user's SR_RECORD runs: speed holds 0.73 s, then the old curve [confirmed]; accepted on
  PC. A recording fixes the option for the whole run, so the menu toggle did nothing in the test (by design).
- Option renamed "Riders Crosswake" (user's choice). Not done: Switch/phone play of the charge jump, CPU racers.
- Tooling notes: ninja missed a patches.txt change once (run gcrecomp.py directly after editing patches); sed -i in
  Git Bash turns CRLF files into LF (restore with sed 's/$/\r/' for files git lists as i/crlf).

## 2026-11-13 (Mac): v0.8.2 iOS zip; Riders Crosswake on an iPad (A16)

- iOS zip built with `make_release.py --version v0.8.2 --flavor ios --ref v0.8.2` (VERSION "v0.8.2 (81ee3358)",
  211 files); cold Mac unzip test PASS (ditto into a fresh folder, unsigned, fresh tools dir, 7/7 steps, .ipa
  built) [confirmed]; uploaded to the v0.8.2 release, the notes' last line now points at it.
- iPad (A16) over the cable, build 3ed95db (the tag only changes CHANGELOG.md), no settings file = defaults:
  `SR_TEST_MENU=3` frame shows the Gameplay tab with "Riders Crosswake" ticked [confirmed, SR_SCREENSHOT].
- Scripted Metal City Free Race (the PC menu route with a new card `SR_CARD=saves/test_v082.raw`, then SY=100,
  SX +-60 every 120 fields; A held 90 fields at cruise and 30 fields after a B+X boost; `SR_RAMHASH=30000
  SR_RAMHASH_BLOCKS=none SR_RAMSAMPLE=ramsample.txt` on racer 0 speed 81A0E1EC, flags 81A0E168, charge 81A0E134):
  cruise holds flat 45 steps then 130 -> 122 km/h over 30 steps (the old curve, shifted); after a boost 229 km/h
  held 45 steps, then the decay [confirmed]. Two of the boost holds lost speed earlier (193 from step ~35; 200 ->
  186 at step 15): the racer was steering into walls, not checked further [uncertain]. Not played by hand.

## 2026-11-13 (Mac, later): signatures renewed, the two older iPads moved to the standard ID

- Renewed by reinstalling (no launch): iPhone and A16 iPad (standard ID), the iPad (7th gen) and the iPad Pro (plain ID,
  a `--bundle-id net.srnative.sonicriders` build). Then the user asked to move the two iPads: iPad Pro moved over
  Wi-Fi (`install --move`) [confirmed]. the iPad (7th gen): old app uninstalled, then the install was refused ("This
  provisioning profile cannot be installed on this device", MIInstallerErrorDomain 13): Xcode's cached profile for
  `<base>.<team>` listed 4 devices, not that iPad, although the team had it registered (the plain-ID profile had 5).
- Fix: cached profile moved aside (`~/Library/Developer/Xcode/UserData/Provisioning Profiles`), app rebuilt, new
  profile with all 5 devices; installed, `ios_run.py restore` from the move's backup, card_a.raw MD5 equal, disc
  and settings back [confirmed]. Found on the way: the earlier "renewals" reused cached profiles ending 2026-11-17
  (standard) and 2026-11-14 (plain): a reinstall only renews when Xcode makes a new profile. All four devices
  reinstalled with the new one (ends 2026-11-21) [confirmed, profile date]. No device launched.
- Fix (same evening): `ios_run.py move` first runs `profile_problem()`: the built app's embedded.mobileprovision
  must list the device's UDID (`devices()` now has it) and be unexpired, else "not moved, nothing was changed" with
  how to force a new profile. Passes for all four devices; a fake UDID and a backdated expiry are refused and
  `move` stops before any devicectl call [confirmed, monkeypatched run]. A real refused move not re-run [uncertain].

  186 at step 15): the racer was steering into walls, not checked further [uncertain]. Not played by hand.

## 2026-11-14 (PC, late evening): online research; first PC-PC LAN session

- Online play is the focus until v1 (user). Research of how Dolphin, Slippi, Anchor, CoopNet, Ryujinx and
  switch-lan-play connect players: docs/notes/online-research.md (recommendation: lobby codes, hole punching,
  relay fallback, direct IP kept). Found: the Android manifest has no INTERNET permission.
- PC-PC over the LAN with the gaming laptop (test folder with two .bat files, scripted 2P route, delay 4): 20,726
  frames, all checksums equal, recordings identical, no backstops, 59-60 fps on both; the joiner was told when the
  host closed [confirmed, logs]. Details: ONLINE.md "2026-11-14".

## 2026-11-14 (Mac): renewing from the Mac gets a fresh signature; plain renew steps

- Found while renewing the test devices: a reinstall reuses Xcode's cached profile, so the launcher's "Install only
  (renewing)" and a rerun of the .command gave players no extra days [confirmed: profiles ending 11-17/11-14 after
  "renewing"]. `ios_run.py install` now calls `refresh_profile()` (cached profiles for the ID moved aside, app
  re-signed by ninja) when the profile has < 6.5 days left or lacks the device. Tested on the A16 iPad with the
  threshold forced: new profile (expiry 01:12 instead of 00:52), app installed [confirmed]. Not tested: from the
  launcher's button (same command line), on a player's Mac from the zip.
- Plain renew steps (Sideloadly, one device at a time, settings unchanged; or the launcher button): setup_mac.py's
  "How to renew" file, the launcher Renew page (both routes, launcher shots [confirmed]), INSTALL.md.
- v0.8.2's iOS zip rebuilt from v0.8.2 + only these iOS files (ios_run.py with the move check and the refresh,
  setup_mac.py, the launcher, INSTALL.md, CHANGELOG), not main (main has unreleased online work).

## 2026-11-14 (PC, night): lobby, own view, online rules, same character; per-player sound dropped

- User's hand tests on two PCs through the new launcher lobby (Online page, launcher/lobby.cpp): 61,811 and 22,477
  frames, all checksums equal [confirmed, both logs]. Reported: black bars/half map (-> own view full screen,
  ownview_frame; user picked "more above/below"), window not closable while the host waits (render thread exited only
  after a frame; fixed), the game started again after a race (lobby still "starting"; fixed), PLAY pressed instead
  of the lobby's start (bottom button follows the lobby), joiner's HUD in the middle of a wide picture (fixed: edges
  follow the session camera), both machines hearing both racers.
- Online rules (netplay.c online_rules), from RAM dumps of the 2P route: menu task (fn 819130B8 in the task list from
  8021C30C) state = screen; Player Entry states at work +0xB8 + player; Player Entry task 8193D3AC marks picked
  characters at its work +0x20 (found with the new SR_TRACE_MIN function trace). Main-menu start (screen 0x0F,
  frame ~780), host-only menus, no pause [unproven], P1-only results, same character [confirmed offline].
  Two machines scripted with the laptop's Claude session: 8,966 frames equal, recordings identical [confirmed].
- Screen options cut to 4:3 and Fit to screen (user). Laptop helper session set up (PowerShell + Python, builds
  over a LAN HTTP server serving only exe files).
- Per-player sound, dropped by the user: sound requests (80089120, ids like A9010200; 80088D7C voices) carry no
  player; muting must happen in our mixer from a racer-update -> request -> AX voice tag (not built) [uncertain].

## 2026-11-14 (late night): online rules in Tag and Survival; a full save for the user's video

- Menu screens found with `SR_WATCH=803D905C,*` on offline 2P runs (`SR_DETCLOCK=1 SR_ONLINE_SAVE=1
  SR_ONLINE_RULES=1 SR_PADS=2`, scripted presses, screenshots): Tag Mode goes 0x0F -> 0x13 -> 0x16 -> 0x18;
  Survival 0x0F -> 0x14 (Race Stage / Battle Stage) -> 0x16 -> 0x18; Shop 0x15 -> 0x19 -> 0x24. Player 2 joined
  and the race started in Tag, Survival Race and Survival Battle with no code change [confirmed, PC frames];
  same character in Survival Battle (both Sonic) [confirmed]. World Grand Prix and the no-pause rule in these
  modes not checked yet.
- Save data: the card file's game data has a 16-bit checksum at file offset 0x1440 (sums, CRC-16/32 tried: no
  match) [uncertain formula]. Working route instead: load a card copy (`SR_CARD`), `SR_POKEAT` the unlock flags
  (struct 81AAD000 +0x002, +0x004 x16, +0x3A0 x17, gear +0x348 |= 1 for 1-24/40-49/70-75) at the main menu, enter
  and leave the Shop: the game autosaves with a valid checksum [confirmed: flags in the written file; loading it
  in a fresh start not checked].

## 2026-11-14 (PC, afternoon): updates without rebuilding the game; v0.8.3 released

- Cause of slow updates: make_release dates every zip entry the same, so ninja rebuilt everything after an update
  (and a new folder had no build at all). Fix: the setup builds in `<tools>/build`; `tools/build_workdir.py sync`
  copies only files whose contents changed (dated now) and removes dropped ones; `dtk` is skipped by a stamp
  (config.yml + main.dol + _Main.rel + dtk.exe hash); extract_iso keeps identical files. Outputs are copied back to
  the install folder (build/switch, build/host-mingw + SDL2.dll, build/android, Linux build/host-linux).
- Measured (this PC, 20 threads): first Switch build 104 s, update with one changed file 5 s; PC first 28 s,
  downgrade 3 s; installed PC build 60 fps with the right version [confirmed].
- Launcher: UPDATE NOW -> download -> restart `--after-update` -> build/install with `build/launcher/last_install.txt`
  (disc, SD or not, copy-ISO, icon, phone, licence; no HOME icon again); Switch waits for any SD card (1.5 s polls,
  also minimized). Tested: auto-build from `--after-update` with no SD [confirmed]; download step untested.
- v0.8.2a was renamed v0.8.3 (user's choice after asking): update_parse_version reads "0.8.2a" as 0.8.2, so v0.8.2
  users would not see it. Cold Sandbox PC + Android PASS (second install 0 min, build reused). Published with 4 zips;
  v0.7.3 release removed (tag kept). README notice under the Heroes line; INSTALL.md update section rewritten
  (in-app update, hekate UMS: Tools > USB Tools > SD Card, zip way as fallback).

## 2026-11-14 (PC, evening): easy-read update guide

- User asked for update instructions in their artifact's format (per device: old/new version chooser, numbered
  steps with a detail line, colour key, hekate SD card section, callouts, check it worked) with a font friendly for
  neurodivergent readers. GitHub Markdown can't set fonts or colours, so the guide is an HTML page
  (docs/update-guide.html, published as a claude.ai artifact, device tabs routed by #switch/#pc/...); the release
  notes keep a plain-text copy in the same structure. Corrected from the example: the first update to v0.8.3
  builds the whole game once (new kept build folder); PC check uses F1.
- Anonymous curl only gets the artifact shell (client-rendered), so "public" can't be checked from here; the user
  set Share to "anyone with the link" and opened it logged out [confirmed, user]. GitHub Pages was offered as the
  host that can't be switched off by account settings; not done.
- Progress card: v0.8.3, Features and polish 63 -> 66 % (one-press updates; download step untested).


## 2026-11-14 (late): roster research, texture packs, mod syntax, badges

User's new focus: an expanded roster (custom characters on their own Player Entry tiles, from community mods) and
a mod manager; online paused, stages on hold. Research only for the roster (Steps 1-2 approved; Steps 3-5 wait).
- **How Tournament Edition does it** [confirmed]: patched a copy of the user's disc with TE's own updater files
  (Sewer56 patcher, `ApplyPatch`) -> TE 2.4.6.1. TE has no `_Main.rel`: one rebuilt `main.dol` (game code relinked
  + C++). Matched all vanilla functions against it (3385 identical, ~650 changed); its select-screen cursor went
  from 2 x 8 to 3 x 8 (`fn_1_141720`), new ids 17-22, old 17-entry tables guarded. Its public source (GPL,
  RidersBoulevard/sonicriderste) confirmed the character record fields and the per-id animation mapping.
- **Vanilla** [confirmed]: character info table 0x819C4CC0, racer + 0xBA = id (Player Entry writes it), file names
  from the record's letter through `fn_80012EA8`, 27 readers of the id in a race (load tracer, new debug tool).
- **Injection** [confirmed, local test mods]: a new letter + mod files loads with no code; a model on another
  character's id crashes in `fn_1_45508` (per-id animation slots) -> design: base character per custom character.
- **SR-Source** (Zero Gravity port on a Dolphin fork) studied: its mod format gave km/h, `+=` / `*=`, `[gear.*]`,
  `game =` (all implemented, tested PC: 83 changes, Default L1 boost 300 km/h) and Dolphin-format texture packs
  (texpack.c: names identical to Dolphin 2609a's dumps for 1,507 textures; a 2x test pack replaced the boot
  logos [confirmed PC]; `_m` names [uncertain]; Switch/Android/iOS [untested]).
- Scripted D-pad / stick presses for player 1 do not move the Player Entry cursor (player 2's do) [uncertain why];
  `SR_POKEAT` on racer + 0xBA and work + 0x3C selects a character instead.
- README badges (Decomp Buddy, shields.io) on Riders and Heroes.

## 2026-11-14, night: roster design approved; Ayn Thor report

- User approved the roster Step 3 design (notes/roster.md "Recommended design"): 8 race slots filled from mods,
  base character, original 2 x 8 page kept with extra 2 x 8 pages, saves vanilla. Page switching left to us:
  L / R and the cursor edge, a 0.2 s sideways slide, a shared page. Nothing implemented yet.
- #23: Kiri235 reports bad drops on an Ayn Thor (Android) when boosting or with racers nearby. Replied asking
  for the model, version, frame rate mode, a 60 vs 30 race and the log. Read of render_vk.c: speed blur adds
  EFB copies and blits, each ending the render pass on a tiler [likely suspect, unproven]; Auto mode's
  60 -> 30 switch may also be what they see [uncertain]. Plan in notes/android.md.
- #24 (Chamlotte, Nobara 44): Linux setup failed at the last link, `cannot find -lstdc++`. Cause [confirmed from
  setup.log]: `-static-libstdc++` needs Fedora's separate libstdc++-static package; setup's compiler probe
  linked dynamically, so it passed. Fix 13c7f42: setup probes the static link and passes configure's new
  `--shared-cxx-runtime` when it fails. Tested in WSL (probes + ldflags) only; no full build with it, not on Fedora.
  Replied with the `dnf install libstdc++-static` workaround.

## 2026-11-15, early morning: community poll for the next focus

- Posted a poll in Discussions (Polls category, #26), pinned, linked from the README (8fc6a28): online play vs custom
  characters and stages, with progress (online ~45 %, characters/stages ~15 %) and rough times at one session a
  day. Pictures: the README banner, the v0.8.2 online art, and two new drawings (progress card, a concept mock-up
  of extra 2 x 8 character pages) uploaded as GitHub attachments, not committed. An earlier reaction-vote
  version (#25, made through the API, which cannot create polls) was deleted at the user's request.
- Roster Step 3 research begun, then paused for the poll: the Player Entry cursor `fn_1_141720` is a leaf
  (racer + 0xBA; dir 2 toggles row, 0 / else = right / left; row 0 ids 0-7, row 1 8-16 with 11 skipped; r5 =
  per-id availability bytes) [confirmed, disassembly], so a native replacement for pages is simple.
- #24: Chamlotte confirmed the libstdc++-static workaround [confirmed, user]. #23: no log from Kiri235 yet.
- `tools/gh_inbox.py` fails on this PC (its gh subprocess is not logged in although `gh` in the shell is) [uncertain
  why]; issues were read with gh directly.

## 2026-11-14 (Mac): v0.8.3 iOS zip

- v0.8.3 had shipped without an iOS zip ("keep using v0.8.2"), but it changes shared game code (screen options,
  netplay, gx_render), so iOS players were behind. Found when the user asked if the latest release was built for iOS
  (the Mac clone was 32 commits behind; first answer said v0.8.2, wrong — always fetch before status answers).
- `make_release.py --flavor ios --version v0.8.3 --ref v0.8.3` (219 files, commit 76da8908; no iOS files differ
  between the tag and main), uploaded to the v0.8.3 release; the release text's iOS section now gives update steps.
- Unproven: no cold Mac unzip test and no device install of this zip yet; the user is downloading it to run the
  steps themselves [uncertain until then].
- Same day: the v0.8.3 "keep the build between updates" change (d880c6b) had skipped the Mac setup, so every iOS
  update was a full build (user: the biggest complaint). setup_mac.py now uses tools/build_workdir.py like
  Windows/Linux and copies the .app/.ipa back to the release folder. Tested on this Mac, fresh copy of the tools
  folder, unsigned, no install: v0.8.3 first build 81 s (93 steps); next zip from main 40 s (85 steps, ppc.h
  changed); one changed .cpp 11 s (6 steps, dtk + recomp skipped) [confirmed]. The v0.8.3 iOS zip was replaced
  from release/v0.8.3-fixes 4cced8a (user: replace, no new version). Not tested: launcher route, signed build,
  installing the updated app on a device [uncertain].
- README Downloads badge read "invalid" after the iOS zip replacement (`gh release upload --clobber` deletes, then
  uploads): GitHub's camo cache kept that render; shields itself showed 1.9k (= API sum 1,937). Camo PURGE sent
  [likely cause: the half-uploaded asset; not proven]. Next replacement: upload under a new name first.

## 2026-11-15 (Mac): v0.8.4 iOS zip, RVZ on the Mac, zstd fix

- v0.8.4 iOS zip (PC session's request, upload approved by the user): `make_release --flavor ios --ref v0.8.4`
  (220 files, 4d9b9421; runtime/ unchanged from v0.8.3's iOS zip). Cold Mac route from the zip: empty tools folder,
  signed, ISO, 7/7 in 80 s, the app reports v0.8.4 [confirmed]. No device on the cable: no install [uncertain].
- RVZ on the Mac: Homebrew's Dolphin.app (2609b) has no DolphinTool; built `dolphin-tool` from the 2609b source
  (CMake, ENABLE_QT=OFF) in the scratch folder. From a copy of the ISO, under Apple's /usr/bin/python3 3.9.6 (what the
  launcher and .command run): RVZ lzma2 / none, WIA lzma / bzip2 -> Redump SHA-1; RVZ zstd (Dolphin's default) ->
  clean error, also in setup_mac.py step 1 [confirmed].
- Fix on main (9f417f6, next release; v0.8.4 unchanged): setup/toolchain.json "mac"."zstandard" (zstandard 0.25.0
  cp39 macOS arm64 wheel, PyPI hash), downloaded by setup_mac.convert_image() only for an RVZ/WIA on Python 3.9
  arm64; rvz2iso raises NeedZstd; setup_linux.convert_if_compressed(iso, zstd_dir, zstd_help) shows a plain-words
  "convert it to ISO in Dolphin" message (user: no module names for players). Tested from a zip of the commit: zstd
  RVZ, empty tools folder -> wheel, 5 s, SHA-1 OK, 7/7; ISO -> nothing extra downloaded; standalone rvz2iso OK; the
  message via convert_if_compressed without the wheel [confirmed]. Linux side: PC session, 157ccf2.

## 2026-11-15 (PC): v0.8.4 = RVZ converter + Eject SD card; easy-read install guide; Linux zstd

- Request (user, #27): accept RVZ dumps. Native RVZ in the runtime would mean random access into compressed groups
  at play time (disc.c reads the ISO directly), so the setup converts to an ISO first instead. `tools/rvz2iso.py`:
  pure Python, GameCube only (Wii refused); WIA/RVZ headers, raw-data + group tables, none/purge/bzip2/LZMA/LZMA2/zstd,
  RVZ packed groups with junk regenerated by Dolphin's lagged Fibonacci generator (seed, skip by offset % 0x8000);
  SHA-1 computed while writing, output via .part + rename. Tested: DolphinTool 2609a images zstd 128K, none 128K,
  LZMA2 2M, bzip2 32K, WIA LZMA 2M -> all Redump SHA-1 (zstd 3 s, LZMA ~45 s) [confirmed].
- setup.ps1 reads the game ID from the RVZ header (0x58), the ISO size (0x24), converts into `<folder>\baserom\` after
  Python + zstandard are ready; Linux/Mac setups too; file pickers take .rvz/.wia. Full setup from an RVZ (PC):
  built, game boots 59.9 fps; cold Sandbox PC (launcher) and Android PASS from the RVZ [confirmed].
- Eject SD card (installer DONE page, user request): FSCTL_LOCK_VOLUME (10 s of retries), DISMOUNT, allow removal,
  IOCTL_STORAGE_EJECT_MEDIA on a worker thread. Tested on the real SD card in its reader (F: gone) [confirmed]; not over
  hekate UMS [uncertain].
- Released as v0.8.4 from release/v0.8.4 (v0.8.3-fixes + this commit only); v0.7.4 delisted (tag kept). User's rule:
  every release links the easy-read update and install guides; install guide made in the same format (all five
  devices, RVZ explained) and linked at the README top.
- Mac found zstd RVZ fails on Apple's Python 3.9 (its entry above); Linux side 157ccf2: pinned zstandard wheels for
  cp39-cp314 x86_64/aarch64, used when Python lacks compression.zstd; tested in WSL 3.12: wheel fetched, ISO SHA-1 OK,
  ISO input downloads nothing, no matching wheel -> plain "convert it to ISO in Dolphin" message [confirmed]. Not on a
  real Steam Deck [uncertain].
- Planned for the next release (user): auto stick-spin option (#23), notes/plans-2026-11.md.

## 2026-11-15 (PC, contributor): Switch screenshots as PNG (#10)

- Switch self-captures were written as 24-bit BMP, which GitHub refuses, so bug reporters had to convert them.
  `shot_thread` in `runtime/src/platform/switch/render_deko.c` now writes PNG through the vendored
  `stb_image_write.h` (its implementation is already compiled in `runtime/src/texpack.c` for every target).
- Found while testing: stb's PNG stride only separates rows, and inside a row it reads `comp` bytes per pixel, so
  the RGBA capture cannot be written as RGB by passing a 4-byte stride; the pixels are packed to RGB first.
- Checked on the PC host by compiling the old BMP path and the new PNG path against the same vendored header and
  decoding both: 0 differing pixels against the source capture [confirmed on host]. Not built with devkitA64 and not
  run on a Switch; PNG encoding time on the capture thread is unmeasured [uncertain].

## 2026-11-15 (PC, evening): launcher notes view, online cross-play tests, own screen shape online

- Launcher "See what's new": emoji showed as "?" (Segoe UI has none; ImGui's 16-bit characters; surrogate pairs not
  decoded) and pictures did not load. Now Segoe UI Emoji merged with `IMGUI_USE_WCHAR32`, surrogate pairs decoded,
  the notes drawn from markdown (headings, bullets, links), pictures downloaded in parallel and decoded (WIC; SVG via
  Direct2D + DirectWrite for `<text>`, which D2D skips). Found on the way: `update_download` used one static buffer,
  so parallel downloads garbled each other. Tested by launcher screenshots (`SR_LAUNCHER_NOTES`) [confirmed, PC].
- Online, real networks [confirmed]: PC-Switch (OLED host, PC joins) and Switch-Switch (OLED + a second console set
  up today: sys-botbase, ftpsrv, MCP `switch-remote-2`, IP 10.0.0.18), 15,000 frames each, all checksums equal. A
  host refuses a joiner one commit apart (the build string).
- The game's 30 fps mode is game state [confirmed, PC, RAM dumps with `SR_DET_SKIP=1`]: per-player frame rate is
  impossible; a room-wide switch is the plan (approved).
- Own screen shape per player (protocol 4): room camera = the wider screen, gx.vert narrows per machine
  [confirmed: PC both ways, Switch-Switch 16:9 + 4:3, 12,000 frames]. Not played by the user [uncertain how it
  feels]; a narrower screen than 4:3 or a third player not covered.
- #23: Kiri235's zipped data folder held three logs; log-reader: GPU-bound on the Thor's wide 1x EFB (3416x1056)
  [likely]; reply posted asking for a race in 4:3. Android INTERNET permission added (not run on a phone).

## 2026-11-16 (PC, Mike): README Riders Crosswake section, Ko-fi, hold-B boost queued

- README: "Riders Crosswake" featured section under the intro (1ba9d5e): the user's banner with Sonic's hand fixed
  (also replaces docs/images/v0.8.2/riders-plus-banner.jpg), original vs Riders Crosswake table, six stills in
  docs/images/riders-plus/ from the user's recorded Metal City race, charts redrawn (gear-levels, charge-jump).
  Top banner cropped to 1529x600 (6e088b6). Guard hashes updated; JPEGs kept under 512 KB.
- Pictures: the recording held camera k 1.3344 (window was 4:3 when the run started); patching k to 1.7917 in the
  .rec header gave a 21:9 replay with the same level-ups at the same ring counts [confirmed, log], though the
  per-frame checksums differ (camera state). `SR_SCREENSHOT` frames are presented frames and ran ahead of the
  replay (all shots on the file-select screen); `SR_SHOTSTEP` (game frames) worked.
- Ko-fi line at the top of the README and a Ko-fi badge (6bca840); Sponsor button visible after the user ticked
  Sponsorships [confirmed, repo page].
- S23: v0.8.4 APK built from the tag in a temporary worktree, installed with adb [confirmed, install Success].
- Queued as the next item (4343306): hold-B continuous boost with air drain; High Booster stays one press.
- Recorded late for 2026-11-15 (no repo update that session): #23 Kiri235 4:3 log: GPU 11-17 ms busy frames (max
  24), CPU fine, shaders all specialized; Thor = S23 GPU (Adreno 740), old S23 log similar, so likely our renderer
  [likely]; user promised a fix + test build. ShadowRecomp cloned (build/ext). BastianWolf80 (YouTube, CTR track)
  invited to Discussions for custom stages.


## 2026-11-16 (PC, evening): v0.8.5 and v0.8.6 (HD texture packs), Linux #30

- **v0.8.5 released** [confirmed]: the old Unreleased list (Lv. 5 at 300, drift dash, own screen shape online, PNG
  screenshots, launcher notes, RVZ Mac/Linux, mods syntax); auto stick-spin (#23) left out by the user's choice;
  sandbox PC + Android PASS. `gh release create` without a pushed tag tagged remote main (the user's README edit);
  the user force-moved the tag to cf5689a (the hook blocks force pushes for Claude). Lesson in build-and-test.md.
- **Texture packs, one click (v0.8.6, same evening)**: the user's 1 GB Dolphin pack (made for a mod; CC BY-NC-ND,
  never shipped) was BC7 DDS, which texpack.c could not read. Added DDS (bcdec), `_arb`, other-`_m` fallback, a Switch
  512 cap; "Add texture pack..." in the launcher and the Switch installer (Windows tar.exe), setup.ps1 copies mods  to the SD card. PC: installs in 9 s, demo races 59.9 fps / 0 slow frames [confirmed]; the user played it
  ("I love it"). Coverage measured with `SR_DUMPTEX_DOLPHIN` on the perftest route: 145 of 738 textures seen [confirmed].
  Sandbox PC + Android PASS; v0.8.5 release deleted, v0.8.2 kept forever (user).
- **Switch result** (user, OLED, pack copied over hekate UMS; mode/clocks not stated): 512 textures replaced, all
  capped, no crash, avg 58.1 fps, but 65 freezes from loading (worst 1.3 s) [confirmed, log]. Known issue added to
  the notes; background loading planned for Thursday 11-19.
- **#30** (Steam Deck: "the downloaded zig compiler does not work"): the check hid zig's error; not the path with
  spaces (reproduced fine in WSL). setup_linux.py now logs zig's error and keeps zig's cache in the tools folder
  [tested in WSL; whether it fixes the Deck: uncertain]; Linux zip replaced on v0.8.6; reply posted.

## 2026-11-18: public Switch 2 Alpha 1 announcement

Documentation/art-only main update: user-supplied banner copied unchanged with exact
approved SHA-1 and Lanmana credit; exact requested announcement, separate alpha links,
platform/download/install/reporting references. Both easy-read HTML guides gain a
Switch 2 tab using existing interactive checklists. Stable versions and other tabs
preserved. External Claude Artifact pages require republication/verification separately.
No runtime merge, rebuild, or release asset changes.
Headless Edge checks passed six-tab navigation and mouse/keyboard checklist toggles
in both guides; original platform panels, supplied artwork bytes and exact announcement
verified, with game-data audit clean [confirmed].

## 2026-11-18: final Alpha 1 presentation and continuity

Player-facing release description prepared with unchanged prior technical information
in a collapsed section. Shared agent rules and native architecture/fix/test/release
handoff consolidated; no runtime changes, bug investigation or builds. Thirteen-race
regression evidence is promising, not proof of permanent freeze elimination. External
Claude Artifact republication remains pending. Release assets/tag/stable stay unchanged.

## 2026-11-18: consolidated Claude Code resume checkpoint

Archived superseded local handoff entries and replaced the canonical handoff with
current branch/worktree/deployment and evidence indexes. Expanded the public native
note with implementation inventory, input/audio findings, dependency pins, source
map, regression chronology, cache measurements and resume gates [confirmed existing
records]. Audio causes and permanent freeze elimination remain unproven. No runtime
edits, builds, log deletion, rollout or release changes during this handoff.

## 2026-11-18: local Riders Crosswake Super Sonic and adaptive split HUD review

- [confirmed, static + minimized PC] Super stays native level 0 and reads first live block, while old extension
  required level 2/third block. Actual gear +BB=18, transformed +BA=11/original +BF=0; +1034 is an ability mask.
  Ring mirror derives from fuel/max-air; two native fuel clamps also limited him to 100. Both now use the 999-ring
  ceiling without changing resource denominator/costs. Own baseline182/100/250 scales to202.222/110/275 and
  217.389/125/300; below200/disable restores it. Feedback uses effect branch after level/speed/refill writes.
- [confirmed, source tests + PC] Field-wise ownership avoids compounded partial stat mods. Reset before the true
  constructor818F2008/caller81817150 and race init; preserve native level/resource and independent racer state.
- [confirmed, PC captures] 3/4P mode4 bypassed old mode8 edge gate; shared640x480 HUD pass hides per-player viewport
  ownership. Completed-frame pass detects half/quadrant perspectives, groups HUD artwork per owner, translates
  projection copies, preserves sizes, timer/map, centred notifications and silhouette. No shader/backend/RAM writes.
- Separately #29: old alternate split digit hooks never ran in local Free Race. Added actual8182D528/r4 and
  8182D5F8/r3 cell-pointer hooks. Mixed3P Super+normal racers show4/5; issue not closed and no reply posted.
- [confirmed] Actual-source C regressions pass thresholds, fuel clamp, partial mods, equal-valued new baseline,
  reset/disable/gear change/eight racers; synthetic complete frames cover2/3/4P xfive aspects and state isolation.
  PC20/20 actual races (1-4P x4:3/16:9/16:10/21:9/32:9),80 captures including pause; scene RAM checked.
  Final mixed3P has two Super feedback events/native0/refill0 and correct per-racer digits. Plus-off baseline kept.
  Both offline own-view players:6701 checksum steps each, full28MiB RAM and active/pause PNG files identical.
- Full PC/Switch builds and Android ARM64 affected-source compilation pass; Eden0.1.1 boots and renders3P with
  own captures;48DKSH scratch0. Emulator timing is not hardware evidence. Existing capped MMIO noise also occurs
  on baseline. Early ring-only/single-clamp attempts and a stale intermediate build are explicitly superseded.
- [unproven] Audible feedback, natural999-ring collection, full boost/drift/damage/fall/capsule play, consecutive
  races/gear changes on devices, all stages/results/story, live peers and hardware performance/user acceptance.
  Detailed evidence/limits: notes/riders-plus-local-hud.md. All captures/dumps/binaries/logs remain ignored/local.
- User scope: local review only; no push/merge/release/deployment/asset replacement/replies. Private/native and
  dirty sr-main work preserved. Inbox at start: #32 reporter confirms one completed race; #29 remained open.
- Final renderer review found score/header artwork overlapping its gauge by six source pixels and reusing its
  atlas. Separate groups across shared/global layers and retain a wider centre zone for compact messages.
  Targeted3P16:9/4P32:9 final captures and same-atlas overlap regression pass; full guest RAM remains identical.
- Later user steering authorizes Switch2 FTP deployment for playtest, retaining source local/no push or merge.
  Native integration will use a separate checkout based on the installed personal build, matching NRO/manifest
  backups and readback verification; it does not authorize publishing native/private experiments.
- Authorized native playtest follow-up deployed from a separate local checkout based on the installed personal
  baseline. Full native build/scheduler/Unlimited regressions pass; staged/final NRO/manifest hashes verified,
  old pair backed up locally/onSD, settings/env byte-identical and saves/ISO/caches untouched. No agent launch;
  user hardware gameplay/acceptance pending. No push/merge/release/replies; exact build/rollback inlocalhandoff.

### 2026-11-18 - Local Super balance and OunceMTP workflow

- [confirmed] Super-only Riders Crosswake active top/boost/drift targets: Base195/270/110, Lv4 220/300/125,
  Lv5 240/330/140 km/h. Ratios from captured baselines preserve stat mods; applied ownership includes Base.
  No fuel/cost/cap/native-level/feedback/HUD/acceleration/animation/board changes in this follow-up.
- [confirmed] Actual-source regressions pass, including100 updates/tier, whole-racer non-speed isolation,
  partial mods, Base reset/disable and standard/eight-racer controls. Minimized PC on/off routes each reach
  six captures; exact target snapshots/native0, two on feedback events/refill0, no off feedback or spam.
- [confirmed] Native local build7a05aa6f5f02 from4459752 validates header/identity/source hashes/sidecar;
  hardware balance play/acceptance remains untested. Prior installedda8da376c5f4 stays unchanged.
- [confirmed] Windows Shell COM/WPD enumerate OunceMTP SD.65,537-byte Shell and33,554,449-byte WPD SHA-256
  roundtrips, rename/delete/overwrite refusal pass; final wrapper1,048,593-byte probe passes with cleanup.
  Installed NRO/manifest downloaded twice/match known hashes, screenshots/log retrieved read-only.
- Own-source local utility implements backup, temporary probe and explicitly gated NRO/manifest staging,
  retained SD backups, SHA-256 readbacks and recovery journal. Eight fake-transport tests pass, including
  mismatch/disconnect/no-apply gates; real installed promotion and FTP adapter not exercised this session.
- User reports prior-build2P GUI problem,3P/4P mostly fine. Returned2P capture confirms issue;4P overlay
  limits inspection. Log-reader finds repeated Lv5 bookkeeping at548/568 rings, no proof of repeated effects;
  normal shutdown. No hardware benchmark claim without mode/clocks. Keep HUD unchanged in this task.
- No installed replacement, push, merge, publish, release or external reply. Separate Issue32 owner handles
  new Amy/Splash Canyon and Tails/Green Cave loading-hang reports. Generic workflow in notes/switch2-mtp.md;
  exact machine paths/backups/builds in excluded canonical handoff. Progress remains76%, polish70%.

#### Authorized deployment and investigation follow-up
- User granted standing connected-device development/test deployment permission, recorded only in excluded
  local AGENTS.md/AI_HANDOFF.md. Public release/public asset changes still require explicit approval.
- [confirmed] Installed7a05aa6f5f02 through new OunceMTP utility: local twice-read backup of previousda8pair,
  verified stages, retained SD pair, final NRO/manifest SHA256 readbacks. Unlimitedpc_fps=-1, settings/env/cache
  byte-identical; saves/unrelated entries preserved. Rollback plan validates; rollback not applied. User notified.
- [confirmed]2P actual trace assigns sharedtimer toplayer0; timer/adjacent HUD backing overlap about3source
  pixels in sameatlas. Actual-renderer probes show shared timer pulled left with a tall group, compact P1 HUD
  pulled inward when tall column is separate. Existing synthetic tests omitted this overlap. Hardware exact
  command sequence remains unproven; no HUD behavior fix in this investigation/installedbuild.
- [confirmed] Finished phaseA clears ownership each frame, but nativehooks reapply Lv5. Actual-source probe:
  100cycles/600speed stores. Instrumented PC normal2P racer568rings: race resets, no constructor resets;
  repeatedstatapply/native2->1 feedback rearming. Actual guestbranch818360E4 counter confirms230effect-path
  entries during phaseA, matching230armedfeedback/statapplies. Visible animation/sound/individualrefillstores
  not measured. This is more than log spam. Small consistent phasegate is next; no behavioralfiximplemented.
- Temporary source/patch instrumentation saved only in ignoredbuild; reviewed balance sources restored equal
  across public/native, regenerated outputs contain no counter, final Windows artifact rebuilt. All10utility
  and actual-source gameplay/HUD regressions pass. Progress unchanged pending fixes/hardwareacceptance.
- Final inbox: separate Android agent closed32 and linked GreenCave/Tails loadinghang to open6. No replies,
  push, publish or publicasset modification by this task. Native local docs checkpoint5f688ab preserves code4459752.


### 2026-11-18 -2P timer, finished Lv5 effects and universal native icon
- [confirmed]2P shared timer had player0 ownership and merged with adjacent artwork; a shallow backing also
  failed to join its panel. Reserve clock before grouping and allow the actual small gap only in halves.
  Actual-source tall/compact/five-aspect regressions and PC16:9/32:9 traces pass; all clock draws stay0 while
  ring/boost panels move together. Exact3P/4P control RAM/active/pause PNGs remain identical.
- [confirmed] Finished-phase retirement/application gates disagreed, causing stat restore/reapply and native
  feedback rearming. Share one guest-state gate and retire before consumption. Original actual guest effect
  probe now sees0 finished-phase entries vs230 before, and no repeat Lv5 events. Active balance/mod/reset,
  standard/Super pending-feedback and100-repeat regressions pass. Both own-views match6,701 hash steps,
  completeRAM and active/pause PNGs. No protocol/timing/Unlimited/vanilla-stat changes.
- Native permanent icon pipeline initially used launcher art, then was corrected at user direction to direct
  setup/icon_256.jpg (cedry2kio universal game artwork). Track JPEG in Ninja/identity/manifest and validate
  baseline256x256 + exact ASET bytes every pack. Remove conversion/Pillow/PowerShell image dependencies.
  Three icon tests and actual NRO verification pass. No tracked image changes.
- Native0d995f3def88 from80304ca deployed through OunceMTP; stages and installed pair match SHA256.
  Previousdb4pair backed up/read twice locally and retained on SD. Unlimited remains enabled; config/env,
  pipeline cache and memory-card save byte-identical; unrelated entries preserved. Rollback plan validated.
- First corrected-icon stage lost USB before promotion. User reopened OunceMTP; installed hashes reconciled
  unchanged, no orphan stage found; new journal/backup succeeded. FTP fallback timed out, no FTP writes.
- New fixes/icon are implemented, PC-tested, built/deployed, not yet hardware-accepted or released. No agent
  console launch; native binary cannot be smoke-tested in Eden. All10 deployment regressions pass.
- Full/staged data guards + ignored-status/hooks preserved for local checkpoints. No push/publish/release/
  asset change or external reply. Inbox unchanged (32closed/6open). Local handoff owns exact backups/paths.
## 2026-11-18: experimental Android Vulkan 1.1 fallback (#32)

- Implemented feature/dependency negotiation and automatic legacy render passes in the shared Vulkan renderer; supported devices retain dynamic rendering. Framebuffers follow existing view retirement/fences/resize/swapchain/device recovery; prewarm-safe compatible passes and separate caches [confirmed, source/tests].
- Corrected depth-clear image usage, checked formats/limits, capped the image pool and added dedicated spills. Audited shaders; single-source variants and separate alpha writes preserve the historical solid-floor TEV-alpha distinction (0c00ba4), including on no-dual-source devices.
- Tested S23 Ultra / Adreno 740 / Vulkan 1.3.128: full 1P/2P effects routes dynamic 50.283/56.734 fps, legacy 49.650/56.240 fps, each 1800 measured steps. Sequential runs do not establish a speed regression. Captures match closely; displayed FPS and simulation speed both fall together [confirmed].
- Khronos validation found invalid internal ALL_COMMANDS subpass masks; corrected to attachment graphics stages. Corrected legacy/no-dual/no-push race + simulated device recovery and dynamic recovery have zero validation warnings/errors/VUIDs. Legacy background/resume continues rendering [confirmed].
- Source-extracted helper tests run on Windows and ARM64; Vulkan 1.1 SPIR-V validation and Switch zero-scratch checks pass. Experimental branch only; no public release, main merge, issue reply or closure. Mali and real MoltenVK execution, real GPU reset and exhaustive alpha/depth overlap remain unproven.
- User observed slow-motion below 60 fps. Frame-pacing audit is a separate follow-up after #32; do not change simulation/pacing as part of the renderer fix. Details: docs/notes/vulkan-legacy.md.

## 2026-11-18: separate S23 Auto pacing audit after #32

- The slow-motion observation came from matched-capture runs with SR_DETCLOCK=1: frame_pacing.c explicitly bypasses adaptive pacing in deterministic mode [confirmed, source]. It did not demonstrate a normal Auto regression.
- Without deterministic timing, Auto at 2x with bloom25/grading/FSR50 maintains full speed on both paths: dynamic 1P 59.95steps/s at44.56fps,2P59.94at52.64;legacy1P59.94at42.93,2P59.95at51.76. Each scene measured1800steps [confirmed,S23 Adreno740 Vulkan1.3.128]. GPU25-26ms/render waits16-20ms reduce drawing while skipped-draw iterations keep simulation near60.
- No normal Auto regression reproduced in these routes; no pacing, VI, settings or frame-queue source changed. Leave SR_DETCLOCK off for ordinary gameplay/performance checks. Android platform_gpu_frame_ms is unavailable (-1); actual GPU timings are in the Vulkan log, a separate hint/hysteresis audit item if needed. Not proof for every load/hitch/device.

## 2026-11-18: #32 reporter confirms Mali race; quit crash remains

- Crashmania468 confirms the experimental source setup boots and completes a race without issues (issue comment 6988716603) [confirmed, reporter]. Returned build3b2592b7 log identifies Mali-G57MC3,Vulkan1.1.177,driver08001000; automatic legacy fallback,separate alpha pass,descriptor pool,17700presented frames,59/59shader-coverage samples100%.
- Race samples30.6-58.5fps;Auto usually59.8-60steps/s,including60steps/s at30.6fps [confirmed,log]. Cold-load pipeline compilation still hitches:worst1077msframe,1059ms compiling18pipelines;temporary simulation dips during cold loads.
- Important limit:the same log ends with [android]quit immediately followed by SIGSEGV. No Vulkan error/device-loss line precedes it. Existing render_thread exit(0) path is unchanged by #32; cause is unproven, not safe to attribute/exclude renderer lifetime. Need useful fault stack/tombstone. Boot/race success does not establish clean shutdown.
- Validation documentation updated only; no runtime edits, merge, release, reply or issue closure. Real MoltenVK and broader stress/alpha/depth cases remain unproven.


## 2026-11-18: #32 Android quit lifecycle follow-up (experimental)

- Original quit block calling exit(0) predates the Vulkan fallback. Unchanged S23 baseline menu/full-race quits passed both paths; original Mali SIGSEGV not reproduced [confirmed]. The Mali unmapped PC remains insufficient for exact attribution.
- An intermediate explicit-cleanup candidate still using libc exit reproduced a dynamic-path FORTIFY destroyed-mutex SIGABRT in Android/vendor RenderThread, 8 ms after cleanup. EXIT_SELF/status0 was also recorded [confirmed]. Bionic finalizers can race surviving graphics threads; shared Android lifecycle hazard, not legacy-only. Identical cause on Mali remains uncertain.
- Implemented producer gate, real SDL prewarm/UI worker joins (8 MiB stacks), safe concurrent audio close, existing GPU-idle/device teardown and framebuffer-before-view destruction, surface/instance/window/SDL cleanup. Owned rt_atexit save/net/record handlers and stream flush precede Android _Exit; other platforms preserve libc semantics. Crash handling remains active.
- Full S23 Ultra / Adreno740 / Vulkan1.3.128 Khronos validation routes pass natural quit: dynamic1P59.95steps/s51.09fps,2P59.95/56.38; legacy/no-dual/no-push1P59.83/26.59,2P59.97/55.27 (1800steps each). Zero validation warnings/errors/VUIDs/fatals; 500 ms post-cleanup holds pass. Validation runs are not release performance comparisons [confirmed].
- Both paths also pass simulated loss/rebuild at31, Home/resume and menu rendering59.9fps, then clean exit after5s hold. Menu resume only, not mid-race or real GPU reset. Normal signed APK menu quits pass without delay; validation settings restored [confirmed].
- Windows/ARM64 actual-helper concurrency and exit-handler regressions pass; Android x86_64 syntax passes. Floor shaders/compatibility/pacing behaviour preserved. Real MoltenVK and exact Mali shutdown retest remain unproven. Updated source/setup package prepared experimentally; no merge/release/issue closure/reply.


## 2026-11-18: #32 Mali shutdown verified; separate Green Cave loading evidence

- Reviewed the two latest reporter comments and attachments35054029/35054699 [confirmed]. Both are90868613,Mali-G57MC3,Vulkan1.1.177,automaticlegacy,separatealpha,descriptorpool; all shutdown/application-handler phases finish,status0,no subsequent signal. Updated shutdown verified in both supplied logs.
- Green Cave/Tails completes race then stalls on loading for~130s while four-draw frames and simulation stay~59.9/s,GPU~7ms,renderwait0.04-0.05ms,disc54MB/0furthercompletions. No Vulkanerror/device-loss/GPUblock evidenced [confirmed]. Separate guestloading/game-state progress failure likely; exact#6CRI/DI signature uncertain without watchdog/IRQ/threads. No speculativefix; disc/scheduler/OS/frame_pacing source unchanged by#32.
- Preserved both raw logs locally with hashes/provenance; docs/notes/loading-hang.md links original attachments and compares historical PC/Eden CRI/filetail/loader-resume research. Keep#6open for a targeted watchdog reproduction.
- User conditionally authorizes existingv0.8.6Android asset update and explicitly authorizes cold PC/Android Sandbox checks. Source/setup ZIP only; tag/main/otherplatformassets/issues remain unchanged. Publication results follow separately.


## 2026-11-18: v0.8.6 Android-only release asset updated (#32)

- After reporter verification and explicit Sandbox permission, cold PC/Android setups PASS both normal and space paths (fresh downloads, exit0, expected EXE/APK). PCsource90868613; exactAndroidZIPfaab3dd4 differs only in verification docs, runtime unchanged [confirmed].
- Replaced only SonicRiders-Android-Setup-v0.8.6.zip on existingv0.8.6:249entries,8210435bytes,SHA256fa1b71f0ef35bdeef810458d925a6c90fd6af39f7b66708fb38990846678d67e. Downloaded public asset matches hash [confirmed]. Original releasebody preserved; appended Android fix/source/checksum and separate#6 knownhang note. Tag/releaseidentity/otherassetIDsanddigests unchanged; originalAndroidasset retained locally for rollback.
- No main merge,newtag,APKupload,issuecommentorclosure. Branch-only docs and excluded canonical handoff updated; raw Mali logs remain local with immutable hashes/provenance. Green Cave exactcause and realMoltenVK remain unproven; no speculative loader fix shipped.


## 2026-11-18: released Android fixes integrated into main; #32 resolved

- User authorized source integration, reporter thanks/closure and separate#6evidence. Mainbf9f723 was an ancestor; merge-tree matched the fix tree and guarded fast-forward reached510df14 without conflicts. No runtime/build implementation changes relative to the tested/public package. Dirty sr-main's7existingdocfiles and staging were preserved; no stash/reset/worktree rewrite.
- Public Android source pinned to faab3dd43fd5f5e9f4e64674694ac66016496cb5, runtime90868613, embeddedVERSIONv0.8.6(faab3dd4). Manifest and verifier added. All245source+3generatedtextentries match publicZIP. Fresh own-source launcher differs only by2PEtimestampbytes; restoring recordedtimestamp reproduces full publicZIP SHA256fa1b71f0ef35bdeef810458d925a6c90fd6af39f7b66708fb38990846678d67e [confirmed]. Negative verifier checks reject mismatches/input overwrite. No APK/game output uploaded.
- Focused Vulkanpass/feature/framebuffer/pool, concurrentcompiler/audio/shutdown, exit-handler and quit-verifier regressions pass. Prior S23/Mali and cold PC/Android validation retained; no redundant release/device deployment. Real MoltenVK remains untested.
- Thanked Crashmania468 and linked public installer; #32 closed COMPLETED (comment6993712427). #6 remains OPEN with findings/original attachment35054699 (comment6993712013). Exact loading cause remains uncertain; research preserved separately, no speculativefix.
- No new release, tag move, release-body edit or asset replacement in integration; tag and allassetIDs/digests verified unchanged. STATE/canonical excluded handoff updated; other native/HUD/Super work remains separate.


### 2026-11-18 - v0.8.7 stable published; Alpha2 validation in progress
- Explicit user publication authorization. Merge381a3694 integrates validated Riders Crosswake/Super/HUD/finish
  fixes with mainAndroid32/Linux30 work; dirty sr-main/concurrent native/private checkouts preserved.
- Cold Windows Sandbox PC and Android PASS separately, fresh downloads and space-path repeat. Four setup
  ZIPs audited against source and full uploaded SHA256 readbacks equal. v0.8.7 published as latest stable.
- User requested release writing style matching v0.8.6/4/3/2 and Alpha1; all five descriptions read before
  drafting player-focused notes with guides/update instructions/credits. Existing iOSv0.8.4 left untouched.
- Browser policy stopped Claude Artifact access (could not verify current URL). User explicitly defers external
  republication, allows releases now; updated HTML guides committed, existing URLs retained with older-version
  notice. Pending same-URL republication belongs in excluded handoff for after weekly reset.
- Native Alpha2 retains accepted80304ca runtime/config unchanged, fresh60FPS defaults/Unlimited experimental,
  universal game icon, serious RaceSelect audio limitation documented. Native cold GUI/CLI testing pending.


### 2026-11-18 - Both releases verified; iOS archives preserved
- [confirmed] v0.8.7 source381a3694 is latest stable; Alpha2 source1ca54eb0 is a separate prerelease.
  Cold PC, Android and native GUI/CLI setup tests passed; all uploaded source ZIP SHA-256 readbacks match.
- [confirmed] User chose iOS-only archives for v0.8.1/v0.8.3. Complete old-release backups were hashed before
  removing eight obsolete non-iOS assets. Original iOS asset IDs/digests/URLs remain; v0.8.2/v0.8.4 untouched.
- [confirmed] Both updated HTML guides are committed/linked. Existing Claude URLs carry an older-version
  notice; user explicitly deferred hosted republication until weekly reset and prohibited browser retries.
- [uncertain] Native Race Select severe audio remains unresolved and prominently documented; 60 FPS did
  not recover the observed session. Accepted gameplay fixes preserved; no new console deployment this session.


### 2026-11-18 - Shared installer layout maintenance
- Implemented responsive one/two-column layout, complete banner containment, DPI-change handling, safe
  swap-chain resize, scrollable wrapped logs, fixed action bar and platform-specific output-folder button.
- Corrected native Switch 2 completion/no-SD instructions separately; no runtime or SDK changes.
- [confirmed] Initial 176 off-screen render cases passed resize/maximize/restore and simulated DPI/state
  coverage; fixture user files unchanged. Final source/package and cold-install validation follows.
- Existing-release replacement authorized by the user; keep versions, tags, filenames, descriptions and
  unrelated assets. Do not equate simulated DPI checks with physical multi-monitor acceptance.

- Package validation rejected initial stable candidates containing absolute library assertion paths;
  adopted the native installer compiler prefix maps and reproducible PE timestamps before rebuilding.
  Failed candidates were never uploaded. Initial cold PC/space-path install passed; final candidates retest.


### 2026-11-18 - Installer maintenance packages replaced in existing releases
- [confirmed] Final public source `cf243a9f` / native source `d680eb2b`: 176 off-screen UI cases across 11 geometries,
  four install states and 100–250% simulated DPI; maximize/restore, matching client/backbuffer and actual
  output-button clicks pass. App-owned default/small/ultrawide/high-DPI and cold-completion captures reviewed.
- [confirmed] Exact rebuilt PC, original Switch, Android and Switch2 ZIPs pass independent cold Sandbox
  GUI installs and space-path repeats. Native CLI repeat confirms user-data/original-Switch preservation;
  real no-SD completion branch confirms native output paths and native-game hbmenu instructions.
- [confirmed] Replaced only PC/Android/Switch ZIPs plus stable SHA256SUMS in v0.8.7 and native Alpha2
  ZIP/.sha256 in its existing prerelease. Full anonymous public download/readback hashes match. Original
  assets/metadata retained locally for rollback. No version/tag move, new release, description/flag change
  or unrelated-asset replacement; Linux/iOS remain unchanged. Guarded source commits/pushes completed.
- [uncertain] Physical monitor migration/OS scale-setting changes were not manually exercised; simulated
  DPI messages test the rendering/resize handlers. No gameplay/render/audio changes or console deployment.


### 2026-11-18 — Separate illustrated console installation booklets
- [confirmed] Implemented Switch Stable and Switch 2 Experimental Alpha HTML/Markdown booklets using
  Claude’s existing easy-read visual language. Ten newly captured, annotated current-installer UI images;
  26 original labelled diagrams; 17 checkpoints per platform; exact downloads/SD layouts/manual updates.
  Existing technical documentation remains. Font subsets are embedded offline with open-font licenses.
- [confirmed] Downloaded current public v0.8.7 Switch and Alpha2 ZIPs; SHA-256/CRC match. Ran both actual
  GUI installers, full ISO transfer/SHA-1 and repeated updates in disposable SD folders. Save/mod/cache/
  settings/env sentinels survive. Both real output-button clicks open their correct local folders.
  Warm-cache checks only; earlier cold package evidence remains separately documented.
- [confirmed] Both guides pass local link/image/privacy/platform checks (225 references), 16 external
  HTTP links and 8 offline phone/tablet/desktop layouts, including fonts, theme, checkboxes, help and print.
  A native fixture-only junction mismatch was corrected using a direct cache; no package/source fix.
- [confirmed] GitHub Pages enabled from main/docs for account-free booklet access; README and legacy
  easy-read pages link the separate guides. Current release descriptions receive corresponding links.
  Versions/tags/assets stay unchanged. No game build was published, and no console was overwritten.
- [uncertain] No new physical console launch, SD ejection, disc dumping or child-user acceptance test.
  Native audio/Race Select limitations and #6 loading hang remain unresolved. Latest #31 comment still
  reports old Switch version after updating; no cause/fix inferred and no external reply sent.

### 2026-11-18 — Neutral installation-guide wording
- [confirmed] User approved the illustrated presentation and clarified that simple language should address
  adults respectfully. Replaced diminutives and playful headings in both shared guide sources, generated
  HTML/Markdown and diagram labels; documented the editorial convention in the maintenance note.
- [confirmed] Screenshots, fonts, CSS, platform filenames/paths/download links and anchors stay unchanged.
  Guide link/image/privacy/platform checks and offline browser layouts verify the wording revision.
  No installer/package rebuild, runtime change, device action or new hardware test.
- Inbox: maintainer reply on #31 now links the guide; no new issue or discussion. No reply sent by this task.

### 2026-11-19 — iOS v0.8.7 setup ZIP (Mac)
- iOS was still on v0.8.4. Built `SonicRiders-iOS-Setup-v0.8.7.zip` from tag v0.8.7 (381a3694) and, with the
  user's OK, added it to the existing v0.8.7 release (no new tag/release); notes' iOS line updated. Uploaded
  SHA-256 `6f640eb7...3391`, download readback equal [confirmed].
- [confirmed] Cold Mac test from the zip (fresh folder/tools, `--unsigned`, scratch ipa dir): 7/7 steps, 85 s.
- [confirmed] iPhone 17 Pro, iOS 27.0, over Wi-Fi; signed build from main 229d6ee (no code diff to the tag):
  Metal City Free Race normal (user), 55-60 fps, GPU ~6.5 ms, specialized shaders 48012/48012; 3 background/return
  cycles (Control Center, lock/unlock) recovered picture and sound (user + log); `SR_VK_FORCE_LEGACY=1` race normal
  (user), 58-60 fps; menu Quit Game ran the full shutdown sequence, exit 0.
- [uncertain] No iPad retested (none reachable; the iPad Pro is excluded). Guides/README iOS lines: PC session.
## 2026-11-19: front page and release pages cleaned up (Claude, docs only)

- README rewritten around the Switch 2 alpha: new Lanmana "Now on Nintendo Switch 2!" poster on top
  (`docs/images/switch2-poster.jpg`), a two-line hook and three buttons, all badges together under it, a short
  Switch 2 box, the new Riders Crosswake "Break the limits" banner (`docs/images/riders-plus/riders-plus-banner.jpg`),
  a screenshot gallery, side-by-side original vs port, and one Get it table for every platform and guide. The
  neon-city banner (unknown artist) and the stale "updates paused" box are gone; long sections fold away.
- All 8 release pages rewritten to one layout (banner, title + one line, Highlights, Download, Already
  installed?, Known issues, Thanks, folded details, changelog + compare link). Stale "coming Thursday" lines
  removed; older pages point at the newest release. The `.sha256` assets of both Switch 2 alphas were deleted
  (the hashes are in their notes). New rule (user): release downloads are setup ZIPs only (CLAUDE.md).
- [confirmed] Guard passes with the two new pictures in OWN_ART and the removed banner in PAST_ART. The
  launcher's "See what's new" drops HTML tags but shows tables as raw text, so v0.8.7's downloads are a list.
- Later the same day: a self-updating Road to v1.0 bar at the top of the README (`docs/images/progress-bar.svg`)
  and a live shields.io badge (`docs/progress.json`), both drawn with the Status card and the table numbers by
  `tools/make_progress.py`; `.github/workflows/progress.yml` reruns it on push to main. [confirmed] first CI run
  passed with nothing to change; the badge renders "Road to v1.0: 77%". The style rules went into CLAUDE.md.
## 2026-11-19: Riders Crosswake website live (Claude, gh-pages branch; main docs only)

- The user chose a public project name and asked for an official site. Built a static site on a new orphan
  `gh-pages` branch (worktree `.local/gh-pages`): home (hero with the new logo and the Lanmana poster, stable vs
  experimental release cards, one download card per platform with direct ZIP links, GameCube-vs-port slider, Road
  to v1.0, community), Download, Riders Crosswake rules, guides hub, easy-read install/update guides (ported from the
  Claude guides), both console booklets rendered from `tools/console_guide_data.py`, FAQ/troubleshooting,
  community/credits/legal, 404. Background: the user's grid picture, measured element by element and redrawn
  at 2x (4x master in the user's Pictures folder). Details and procedures: docs/notes/website.md.
- Pages source switched from `main` `/docs` to `gh-pages` `/` with the user's OK. Booklet URLs used by releases,
  README and the Claude guides kept; old easy-read guide URLs redirect.
- [confirmed] Desktop (1440) and phone (390) layouts checked in Chrome through scaled iframes (the test monitor is
  portrait); no horizontal scroll; tabs, version picker, step ticks, saved checkpoints, slider, live GitHub data,
  socials.json updates (and a broken socials.json keeping the old links) all work; 770 links checked; every live
  page and asset answers 200, missing URLs get the 404 page. [uncertain] Not checked on a real phone, Safari or
  an old browser; GitHub API rate limits (60/h per visitor, cached 20 min) fall back to the build snapshot.

## 2026-11-19 (PC, night): "freshly downloaded game says I'm outdated" (unpacked but not installed)

- The user's PC game showed v0.8.6 (e19f0dd0) and "Update available: v0.8.7" after downloading v0.8.7.
  [confirmed] All v0.8.7 setup ZIPs (PC/Android/iOS) carry VERSION v0.8.7 and the website links point at v0.8.7.
  [confirmed] Cause: the v0.8.7 ZIP had been unzipped over `<home>/Desktop/SonicRiders-PC` (a v0.8.6 install) and the
  old `Sonic Riders` shortcut started the old exe; setup.log ended at the v0.8.6 install. Rerunning the PC setup
  rebuilt it to v0.8.7 (cf243a9f), saves kept.
- Fix (merged to main, not released): the launcher compares the folder's VERSION with the string inside
  `build\host-mingw\sonicriders.exe` (`file_contains`, `Ready.stale`): Play page "UPDATE NOT FINISHED" and a
  FINISH UPDATE button (runs the install; PLAY afterwards). The game (`update_check.c` `check_unpacked`, Windows)
  shows a 30 s banner and an F1 > About line, logs `[update] this folder holds ...`, and skips the "Update
  available" banner then. No VERSION file (git checkout) = no check.
- [confirmed] PC: launcher pictures with mismatched and matching VERSION (FINISH UPDATE / PLAY); game capture shows
  the banner, log line present. [uncertain] FINISH UPDATE through a real install not run; Linux has no banner.

## 2026-11-20: Auto spin option (#23)

- Asked for in #23: an overlay option that turns the stick in the stick-spin scenes (air refill + speed-up).
- Found with a per-frame dump of racer 0 and pad 0 while the user played Splash Canyon (temporary recorder, not
  committed): input fn 818A6E60 turns the stick into one of four directions (racer +0xA08: 0x1000 up, 0x2000 down,
  0x4000 left, 0x8000 right; read from the racer's controller struct, racer +0x0 -> 801AF9F0 + port x 0x30, +0x8 bits).
  A clockwise step adds 1 to +0xA20, anticlockwise subtracts 1; at +-4 a turn is counted (+0xA04 bit 31). A spin
  section sets racer +0x624 (u16) to 1, +0x626 counts its progress (ends at 50 in the long ones), +0x628 is the
  section's number in the stage's table (spin object fn 81881068, which sets speed +0xAAC). Air +5000 per turn
  until full; every turn adds speed with no cap. [confirmed, PC dumps + static]
- Fix: `auto_spin.c` overrides only the controller stick of a port whose racer has +0x624 = 1, clockwise, timed by
  the game frame (latched input) or the 60 Hz field count (live polls). One quarter per frame (15 turns/s) is the
  game's limit and left scenes at ~2x a human's speed (2.57 vs 1.31); the user chose a fast human's pace. 5 and 6
  turns/s were played by the user; 7 turns/s chosen by the user without a further run. [likely]
- Tested: PC, user-played Splash Canyon runs at 15, 5 and 6 turns/s: air refilled, speed rose (5/s: main scene
  peak 1.50). Then 7/s in a user-played 2P split-screen race with two controllers: worked for both players
  [confirmed] (`[autospin]` log: controller 1 -> racer 0, 2 -> racer 1, CPU racers none; sections taken over on
  both ports). The user also played it on the original Switch OLED and the S23 Ultra (dev build
  v0.8.7-28-g8989ab24): works on both [confirmed]. [uncertain] online, 3-4 players, other stages not tested.

## 2026-11-20: Hold to boost (branch claude/auto-spin, not merged)

- Asked for (plans-2026-11.md "Nitrous-style boost toggle"): holding B keeps boosting, a tap stays the game's boost.
- Found with a temporary per-frame recorder of racer 0 + controller struct 0 while the user raced (not committed):
  boost state racer +0xA28 bit 0x400; timer +0x8AC set to 120 at the start, counted down by fn 81896C9C (once per
  racer per step while boosting; below 0 the boost ends); a crash or hit ends it earlier. Cost booked through
  +0x98C = active level block +0x28 (25 000 / 30 000 / 40 000 on the tested gear); running drain block +0x20 (16).
  Controller struct +0x8 held bits: B 0x0002, X 0x0004 (both boost), A 0x1000. +0x764 = animation (65 boost pose,
  only the first frames). The boost start / end write the top speed +0xAB4 (818969B8.., 81896D50). [confirmed]
- Fix: boost_hold.c, hook before 81896CC0: a boost whose first tick sees B/X held keeps its timer at 4 frames
  while that button stays held, taking the refunded frames' air at cost / 120 each. User-played on PC: works, X
  too, out-of-air stop, Super Sonic 626 extra frames [confirmed].
- User follow-ups, implemented, not played: pull back to boost speed (10 % of the gap per frame) after turns and
  bumps; Super Sonic ramps exponentially to 350 km/h in 4 s held (integer curve, no libm); "Riders Crosswake features"
  fold-out with Auto spin and Hold to boost (on by default, only with Riders Crosswake); Super Sonic +5000 fuel per
  counted spin turn (hook 818A78EC, turn set at 818A78E8); Auto spin hands the stick back when +0xA20 does not move
  for 2 s. The user lost the stick near the end of a last lap right after a spin section was taken over: that the
  section never ran is [likely], not proven.
- Open: overlay wrap from the top of a long page lands mid-page (NavFlattened child, clipped items not scored).
  [uncertain] online sync (welcome m[6] bit 1, recording flag 16), Switch, Android.
- Deployed to the Switch OLED the same night (v0.8.7-33-gb72933d, SHA-256 readback verified, `SR_BOOSTLOG=1`);
  not booted on hardware yet [uncertain]. No Eden run (no renderer or platform change).

## 2026-11-20 (later): Ring Replenish, Super boost view + sound, Super Sonic flight test (branch claude/auto-spin)

- User-played Hold to boost on the Switch OLED: fun. Asked for, implemented (builds 01fcbeb..132ec19):
  - **Ring Replenish** (Riders Crosswake features toggle, on by default): air rewards of a step collect in racer +0x988
    and are thrown away for ring-powered gear (+0x9D4 bit 0x400) at 81815EEC; Super Sonic keeps them (capped at
    4 rings a step), and every net fuel gain in the fuel step (81815F70 / 81816098 start, clamps 81815FEC /
    818160C8) is cut to 30 %. In spin sections the game's own refill (5000 a turn) also lands there: dropped; only
    the turn hook (818A78EC) pays, 500 fuel. Tuned three times; the user's Switch log of the first tuning showed
    ~480 rings from gains, single gains up to 100 000 fuel [confirmed]. Third tuning not played yet.
  - **Speed view + boost sound** (passive, no toggle: user decision): a held Super boost widens the FOV up to
    +18 % with the climb and returns over 0.25 s (smoothstep); the mix is low-passed (16 kHz to 1.5 kHz) and
    soft-clipped, on at once and off the moment the boost ends (audio_out.c nos_process). The first builds never
    fired: CPU racers 1-3 also have controller structs; a player's racer also has +0xBC (CPU flag) = 0
    [confirmed by code: race setup 818EE774 / 818EE7CC]. Sound not heard on hardware yet [uncertain].
  - **Super Sonic flight** (user idea): super_flight.c swaps his riding animations for a chosen pose. Racer
    animation: playing +0x764, queue +0x78C (16-byte entries), count +0x7CC; set at 818B66CC / 818B6790 /
    818B6D24 [confirmed on PC]. State +0x1034: 5 board, 6 jump, 7 fall, 8-13 trick jumps, 17 spin, 18 grind.
    The pose is picked by the user with a temporary F1 slider; PC could not show Super Sonic (forcing the racer's
    character/gear bytes keeps Sonic's model; empty cards own only the default gear). SR_FORCESUPER test hooks in
    patches.txt must be removed before merging.
- Switch 2: same work merged onto the native branch locally (claude/switch2-holdboost, never pushed). One start-up
  run stalled on SD I/O (disc reads 1.5-2.7 s, pipeline cache save 7.2 s on the render thread, log writes up to
  3 s; clean exit) [confirmed by log]; cause unknown (no MTP running). The cache is rewritten in full on every
  launch ("133 new"): worth fixing on the native branch.

## 2026-11-20 (evening): Ring Replenish per source, tricks by rank, Cheats tab, sleep fix (branch claude/auto-spin)

- User test of 132ec19 (Switch 1/2): no start-up freeze; boost muffle disliked -> off (SR_BOOSTSOUND=1 keeps it);
  FOV too slow -> full in ~0.4 s, +4 % on the climb; rings too nerfed.
- Reward sources found from a Switch log of hooks on every +0x988 store (patches.txt "reward sources", 32 sites)
  [confirmed]: 8187BCAC grinding (state 18, +347/frame on a fast rail), 8187AC90 flying (state 19, grows per frame
  ~260 -> 830), 81879C20 / 818970D4 objects (10k/15k/20k/30k). Tricks reach the fuel step through no hooked site; the
  game's landing reward by rank: C 20 000, B 30 000, A 40 000, AA 45 000, S 50 000, SS 60 000, X 100 000 (ranks from
  the user). Super Sonic is paid per source: grind 70 %, flying 45 % with growth above 260 cut to 75 %, objects as
  before (8-ring cap, 50 %), tricks 75 rings x reward / 100 000, spin turn 1600 fuel. User played it: "Super Sonic
  feels super" [accepted, Switch 1].
- Cheat "No ring decrease (Super Sonic)" in a new Cheats tab (off online / recordings: ppc_detclock).
- Overlay wrap: Up on the tab row -> Close/Quit with the page scrolled to the bottom; Down there -> tab row, page top
  [tested: Switch 1 by remote].
- Switch 1 "An error has occurred" after a 2.5 h sleep with the game open: the SDK drive timeout alarm saw the sleep
  as a stalled read (no applet message arrived). rt_ticks now takes any >2 s gap between clock reads out of the time
  base [implemented, sleep not retested].
- Super Sonic looks blue whenever on foot (state +0x1034 = 1 run-up, 25 out of rings) although +0xBA stays 11; the
  model choice is not found yet (SR_SUPERDIAG=1 logs racer 0's rarely changing bytes). Flight poses from the user:
  34 flying, 21 kick-off, 67 jog, 68 run, 70 board mount, 71 board leaving, 47/48/51/66/75-80/87-90 T-pose.

## 2026-11-20 (late): v0.9.0 release prep

- Super Sonic flight became an experimental Riders Crosswake feature, off by default (F1 > Gameplay > Riders Crosswake
  features > "Super Sonic flight"; off in online races, recordings and replays). Why: on the user's Switch 1
  (a363ae30) and Switch 2 (1e6033829f7d) builds he stayed on his board after an air trick until the next action.
  The cause is not found [uncertain]; the toggle only hides it. Builds (Switch) with the toggle; not played.
- Versions bumped to v0.9.0 / Switch 2 Alpha 3 in README, both easy-read guides, the booklets and progress; the
  Switch 2 Race Select audio warning dropped (the user reported it gone on the hold-boost test builds). iOS stays
  on v0.8.7 until the Mac session builds v0.9.0.
- Released (2026-11-20): v0.9.0 (tag bce3a5f; PC, Switch, Android, Linux zips) and Switch 2 Alpha 3 (tag 67710d8,
  branch release/switch2-alpha3). Cold Windows Sandbox installs from the zips: PC (+ path with spaces), Android,
  Switch 2: PASS [confirmed]. Release pages v0.8.6 / v0.8.4 deleted (tags kept); "Newer version" lines on v0.8.7 /
  Alpha 2. Easy-read guides republished; website rebuilt. iOS v0.9.0 not built (needs the Mac).
- Installed for the user to play: Switch OLED v0.9.0 NRO 4d120ba5..., Switch 2 Alpha 3 bc9dd55883f6 (over FTP;
  NRO 9188dd15...); both readback verified. Not played yet: flight toggle, final packages [uncertain].

## 2026-11-20 (late night): texture guide, music packs, Switch 2 into main (work in progress)

- **Texture-pack guide** (docs/TEXTURE-PACKS.md, on main): every device, nine drawn SVG pictures. First draft said the
  Switch 2 installer had an "Add texture pack" button; checked against the Alpha 3 launcher (the TEXTURE PACKS
  section is M_SWITCH only) and corrected the same evening [confirmed]. Capital `.DDS` files are read on every
  released version (texpack.c lowercases names) [confirmed].
- **Music packs** (branch claude/music-loader, not merged, not released): own songs per stage in
  `mods/<pack>/music/<stage>/`, shuffled each race, D-pad hold picks song 1-4, Music
  tab in the settings menu, MP3/OGG/FLAC/WAV converted once to ADX. How it was found: the game's song-picking code (0x80438AF0, name
  lookup 0x80511B68) and the game's 8 stage song files shared by stages k and k+8; the current
  stage is at REL bss +0x17928 (a first try at the original-layout address 0x806129A8 read garbage: the port's bss
  is elsewhere). Tested: PC demo + Free Race routes; Switch 1 played by the user: shuffle on Metal City / Night
  Chase and all four D-pad picks work [confirmed]. Format conversion: PC only (ffmpeg decode check, a WAV played in
  game) [likely on consoles]. The user's own songs are a local pack on both Switches.
- The user's music "slowing/speeding" on Switch 1 was the 4K texture pack: 113 of 126 stalls were texture decodes
  (18.8 s in total); a copy shrunk to 512 max (952 -> 215 MB, the Switch shows 512 anyway) is on both consoles.
  Not re-played yet [uncertain].
- **Switch 2 into main** (branch claude/switch2-mainline, pushed, WIP): Alpha 3 had silently lost main fixes in
  render_vk.c (#32 legacy Vulkan), launcher.cpp (installer_layout, unpacked-not-installed) and sandbox_test.py, so a
  plain merge would regress PC/Android. Rebuilt from main + Switch 2-only files + a three-way merge at fork point
  1235bc4; installer streamlined (UPDATE NOW, texture-pack button, no "Alpha"). PC, Android, Switch, Switch 2 build;
  nothing run on a device yet [uncertain].
- Rules from the user: never delete a GitHub release again (download totals reset); the game-data guard's per-file
  limit is 1 MB (was 512 KB) on the music branch, for dr_flac.h.

## 2026-11-20: Online Beta 1 LAN candidate (not released)

- Implemented a portable SRLB lobby before guest boot, saved player names, Online restart entry points and a
  silent black loading screen until Mode Select. Compatible platform builds use NET_COMPAT instead of exact
  version strings; incompatible lobby/game handshakes are refused. Added the tester issue form and both-log request.
- PC two-copy discovered-lobby race finished with all compared checksums equal through 24,600 [confirmed].
  A cache-on PC run stayed equal through 6,600. PC/OLED race segment stayed equal through 17,400 reports;
  the bounded PC test then closed. First hardware mode/clocks were not captured: no speed claim.
- Android foreground helper fixed an alarm-based restart failure; S23 Open Online restarted into the lobby
  [confirmed]. PC/Android reached a race, both logs agree through 6,600 [confirmed].
- Deterministic disc read-ahead uses two 256 KiB windows and a separate read-only handle. Guest completion points
  unchanged; synthetic stream/boundary/EOF/mod tests pass. PC/OLED each served 457/600 reads from memory.
  OLED rejected core 3 affinity; final build uses allowed helper core 2, and the final menu/cache check passed (handheld CPU 1785 / GPU 614.4 / MEM 2133 MHz).
- Switch lobby rendered in Eden v0.1.1 [confirmed]. Separate native Switch 2 candidate builds from public Alpha 3;
  not hardware-tested. Music loader is absent from main, so no replacements online. Slow-SD improvement, cold
  packages, user acceptance and release remain unproven. No issue, Discussion, release or tag was posted.

### 2026-11-21: final candidate checks

- Final cache-enabled PC pair: finish capture confirmed, all compared checksums equal through 25,200; both
  caches served 950/1200 reads from memory [confirmed]. Both PC/Android logs agree through 6,600 racing frames.
- Final OLED core-2 menu/cache check: handheld CPU 1785 / GPU 614.4 / MEM 2133 MHz logged, no affinity failure.
  This short check did not repeat the race. Native Switch 2 online-only package/deployment prepared separately;
  hardware gameplay and cold setup candidates still pending. No public release or post.

### 2026-11-21 (later): desktop relaunch, Back to offline, native audit baseline

- Windows restart to Online rebuilt only `exe --online`, dropping an explicit disc path (found by review). Fix: reuse
  the original command line and append `--online` (a5fc6a2). Tested on PC with a spaced folder and an outside ISO
  [confirmed]; the menu button itself was not clicked (the restart code was run by a harness). Linux still drops it.
- Back to offline on PC: game went on to the intro, no net session, memory card unchanged [confirmed].
- Native package audit rebased on released Alpha 3 plus the Online Beta files (user's choice); audit PASS for
  bd12a07. PC/Switch/Android candidates rebuilt from a5fc6a2; all four archive reviews PASS. Switch 2 cross-play
  still not played.
- Cold Windows Sandbox (from the a5fc6a2 zips, normal + spaced path): PC PASS, Android PASS [confirmed].
- Switch 2 package: the homebrew menu shows one app per folder, so the online NRO next to the normal one was hidden on
  the user's Switch 2, and its setup would have replaced the normal app. Fixed on `codex/online-beta-switch2` (7cc264a):
  own folder `/switch/sonicriders-switch2-online/`; data stays in `/switch/sonicriders-switch2/`.

## 2026-11-21 (evening): Online Beta internet play, end-of-race control fix (branch codex/online-beta)

- **Internet races without a server** (inet.c, lan_lobby.c, netplay.c, menu.cpp): invite codes (10 digits =
  public IPv4 on port 7777, 15 with the port), one UDP socket for STUN + lobby + game handed to netplay, host
  approval, session id, ping-based delay, both-codes punching, best-effort UPnP. Details and tests:
  docs/notes/online-beta.md "Internet play". [confirmed] S23 on an iPhone hotspot hosting vs PC (home ethernet):
  equal through frame 14,400; vs OLED (handheld, CPU 1785 / GPU 614.4 / MEM 2133): equal through 26,328.
- **Stale code**: the first S23 code stopped working after minutes (carrier NAT moved the idle port 4793 -> 4772;
  a raw UDP probe from the PC got nothing). Fix: STUN keepalive every 10 s in the lobby, the code updates if the
  port still moves. [likely: the cause fits the port change; the keepalive itself not yet run on a device for long]
- **Player 2 lost control after player 1 finished** (user, OLED + S23): the race phase 0xA means the FIRST finish;
  the online rules silenced every player but player 1 from then. Fix: per-player finish (racer +0xBC, the game's CPU
  takeover). [confirmed on PC: player 2 drove only after player 1's finish and still finished; 42,600 frames
  equal] Not yet replayed on the devices.
- Plan only: docs/notes/online-roadmap.md (3-4 players, Super Sonic online rules, quick chat, stage voting,
  rematches).
- Later the same evening: **flight online** (it was off in every deterministic run): now the host's setting, sent
  in WELCOME and stored in recordings, NET_COMPAT 2 (794a9f8) [PC: joiner with flight off logged "on", checksums
  equal; not played online]. **LAN regression** S23 host / OLED join: two races equal through 29,741, the OLED kept
  control after the S23 finished [confirmed, user-played]. **Slow countdown online** = the OLED's texture-pack
  lookups at the race start (682 / 592 / 174 ms frames, handheld 1785/614.4/2133) holding the lockstep [confirmed by
  log]. **Missing CPU/1P markers** = GXSRTE's `Misc/tex1_256x256_d8d7b29f19324bf2_843adf87433cfe86_9.png` is fully
  transparent on purpose (alpha 0 everywhere), blanking the game's marker sheet (1P-4P, COM, faces, target ring);
  renamed to `.png.off` on the OLED, the son's Switch and the PC copies [likely fixed; not yet seen in a race].

## 2026-11-24: Online Beta.4 PC retest candidate (branch codex/online-beta)

- The two-home race had a 2.3875 host and 1.7792 joiner. Beta.4 negotiates the narrower camera and
  picture together (NET_COMPAT 4). SDL supplies the window size before connecting. [confirmed, PC]
  Metal City localhost with 1910×800 and 1424×800 windows picked 1.7792. All checksums agreed
  through checkpoint 15,600. Captures show the nearby racers, HUD and track rings. The wider-camera
  diagnostic also drew readable HUD and rings. Distant racer visibility and the reported two-home
  visual and audio symptoms still need the user's retest [uncertain].
- Auto spin now requires a spin flag and a compatible movement state. Enter, leave and watchdog
  logs include the input frame. [confirmed, offline PC] Forcing a stale flag changed 215 of 225
  samples before the fix and zero after it. Natural Auto spin still turned through frames 10987–11162,
  then released. Both online racers also completed natural spin sections. The reported grind sequence
  still needs a natural replay. See docs/notes/online-beta.md.
- LAN and internet protocol tests passed, including the narrower-shape assertion at the LAN handshake.

## 2026-11-24: Four-player online PC candidate

- Implemented on `codex/online-four`. Host-relayed inputs, per-peer checksums, LAN and invite-code
  rooms for 2–4, each device's own rendered aspect and FPS. PROTO 6 and NET_COMPAT 5.
- [confirmed, PC] 4P LAN and invite-code loopback Metal City reached 5,400 matching full input/checksum
  records per peer. Mixed 30/45/60/120 FPS and aspect choices also agreed. 3P direct reached 5,400,
  2P direct reached 4,800. The lobby refused a fifth and a guest disconnect ended all remaining peers.
- [confirmed, PC captures] The test runner defaults to Fit 1910×800. Each view shows its local racer,
  with the shared clock centered and its minimap upper right. The split-screen gauges still differ
  from the user's single-player reference. Exact original solo HUD and 4P across devices/networks
  remain open. The eight-player design follows the release of the four-player beta.

## 2026-11-25 — Original solo HUD on four online views (private PC candidate)

- [confirmed] The registration branch uses the human count. Preserving the four-racer scene and
  scheduling original solo HUD tasks for each controller produced a full-screen camera, personal
  panel, lap/rank, speed and air gauge for each peer. Map markers and other racers remain visible.
- [confirmed, Windows] Compared all four seats with offline solo references at 21:9, 16:9, 4:3
  and 16:10. A direct room matched through 28,200 steps, LAN through 23,000 and an invite-code
  loopback through 21,000, each through all four finishes. Offline solo and local four-player
  control captures matched their respective prior builds byte for byte.
- [confirmed] The solo finish controller shared the first finisher's lap table across peers.
  The multiplayer controller creates results work for each finishing racer. See the online beta
  note for the private review build and separate-device testing status.

## 2026-11-25 — Four-player opponent visibility and Player Entry (private Windows candidate)

- [confirmed] Native solo racer distances and GPU depth testing restored two opponents missing
  from P1's view at the same Metal City step. Widening the CPU cutoff alone still failed because
  the guest framebuffer depth read returned zero. Preserved solo HUD, camera and original sector test.
- [confirmed] Player Entry's preview X translation had been misidentified as a camera aspect.
  Keeping native positions aligned all four cards across five aspect ratios. Local two-player
  board and character previews also stayed inside the right-hand panel.
- [confirmed] The previous 29 replay mismatches came from skipping the same-character menu
  table update during playback. The repaired replay matched the recovery recording through the
  entire affected interval. Separate-device play and personal acceptance are pending.

## 2026-11-25 — private four-player beta gameplay and standings

- [confirmed] The compatibility-7 host recorded 103,340 matching live checksums with the physical Switch across three races. A two-player Windows control reproduced different standings layouts with identical simulation records. The host had enabled held boost and disabled experimental flight in the physical session.
- [implemented] Compatibility 8 updates all online racers on the simulation clock, retains extended levels and spin eligibility until each racer's own finish, exposes host room rules in the lobby and disables online held boost. The renderer preserves native shared-results draws. The requested future Super Sonic balance and two reported visual issues are listed in the online beta notes.
- [tested] Windows direct two-player and invite-code four-player rooms each matched 23,000 input/checksum records per seat through race completion. All seats reached both extended levels. The three-player room matched 21,100 steps. Native ranks agreed with crossing order. Results captures showed the same rows and times across seats. The Windows/Eden v0.1.1 pair matched the first 5,442 complete records, including the guest reaching levels 4 and 5. The Android arm64 candidate built and passed APK signature verification.
- [uncertain] Physical play on this candidate, Android race behavior, full-course Auto Spin coverage and the experimental pose in an actual online Super Sonic race remain open. Private candidates only.
- [tested] A second Windows host and Eden Switch guest matched 20,202 complete records through both finishes. The guest reached levels 4 and 5 after the host finished. Both displayed ranks in the same order in the simulation log. The four-player replay matched all 20,400 logged checksums. Offline solo and local four-player control captures matched their recovery images byte for byte.

## 2026-11-21: website brought up to v0.9.0

- What was wrong: the site's release cards and downloads update from GitHub on their own, but the hand-written
  pages (Riders Crosswake rules, home, FAQ) still described v0.8.7 after the v0.9.0 release.
- Fix (gh-pages fa21b1d + 98f33f0): Riders Crosswake page gets a v0.9.0 section (Hold to boost, Auto spin, same
  character), the Super Sonic section (350 km/h held boost, ring magnet, Ring Replenish, flight option), the feature
  toggles and Cheats tab, plus the five approved v0.9.0 release pictures; home ticker/teaser; FAQ texture-pack answer
  links docs/TEXTURE-PACKS.md, troubleshooting rows for the Switch sleep fix and FINISH UPDATE.
- Tested: link check, site guard, and a look in Chrome at 1440 and 390 px wide (no sideways scroll); that look
  found a narrow banner, an unbalanced Super Sonic panel and a wrapping home stat label, all fixed [confirmed].
- Rule (user): after every release, update all relevant website info, keeping it pleasing and easy to read.

## 2026-11-21 (afternoon): LAN lobby between two consoles; Switch 2 online crash narrowed

- **Neither console saw the other** (OLED + Switch 2, Online Beta lobby). A PC probe listening on the lobby ports
  heard the Switch 2's 255.255.255.255 room announcements, and the OLED listed the probe's fake room, but nothing
  from the OLED ever arrived [confirmed]. Fix: rooms and searches also go to the /24 network's own broadcast
  (x.x.x.255; address looked up on a helper thread), plus a **Join by address** keypad and the host's address on
  screen. Result: the OLED found the Switch 2's race and joined, 600 checksums equal (both handheld) [confirmed].
  Branches codex/online-beta 5d70c89, codex/online-beta-switch2 be04843 (not merged, not released).
- Switch 2 only: the address lookup hung the lobby (black screen) and sending to x.x.x.255 blocked ~200 ms per
  packet, so neither is used there [likely]. Handheld Joy-Cons can report style 6 / attributes 7 (only the left
  half connected) and were read as a sideways single Joy-Con (d-pad down = A) [confirmed]; the per-button
  `[input2]` SD log line took 0.2-1.8 s per write and froze the menu controls [confirmed]. Both fixed on be04843;
  the released Alpha 3 probably has them too [uncertain].
- **Switch 2 GPU device loss** (`completion join failed status 7`, then vkCreateDevice -4) at game frame ~662-712 on
  8 of 8 runs; once (loading screen off) it reached frame 5788 and failed at track load. Still with direct SR_NET (no
  lobby), no loading screen, no texture packs [confirmed]; read-ahead ruled out earlier. Cause unknown; the 11-20
  build (c572d99 + music) raced 22,618 frames on the same console.
- The user accepted the OLED + S23 LAN match. Decisions: the first public online test ships LAN and internet play
  together, without any server we run; a second app/icon per device sharing one disc image; a "Play together"
  board on the website; Switch 2 left out until the crash is fixed.

## 2026-11-21 (night): internet play on the Online Beta branch

- `codex/online-beta` (ed371f1..75d6b87, not merged): internet races with invite codes and no server (STUN, UPnP,
  both-codes punching, host approval, ping-based delay), per-player finish fix, flight following the host. Device
  results and details: that branch's docs/HISTORY.md and docs/notes/online-beta.md. [confirmed] S23 on a phone
  hotspot vs PC and vs OLED raced with equal checksums; LAN regression passed.
- GXSRTE texture pack: its blank `tex1_256x256_d8d7b29f...` hides the 1P-4P / COM markers [likely, file found
  fully transparent]; renamed to .png.off on the user's devices.

## 2026-11-22: README website line; #33 PowerVR test build
- README: one line at the very top announcing the website (b35298f).
- #33 (Redmi A3, PowerVR GE8320, 32-bit, legacy render passes): the reporter's screenshot shows races as a blue
  screen with only a small top-left corner of the scene; menus fine, some freezes. [confirmed] Not reproduced on the
  S23 with the 32-bit APK, legacy path forced, no dual-source, no push descriptors and the reporter's settings
  (4:3, 1x, sharpness 0): races draw normally.
- Test 2 on `claude/android-armv7` (a06bdc5, not merged): on Imagination GPUs (vendor 0x1010) EFB passes cover the
  whole image and colour clears are drawn as quads instead of vkCmdClearAttachments; SR_VK_FULLAREA / SR_VK_QUADCLEAR
  = 0/1 override; startup logs `[vk] vendor ...`. Both forced on the S23: pictures unchanged. Setup zip posted on #33.
- [uncertain] Whether either change fixes the PowerVR picture; the reporter's log decides.

## 2026-11-23 (Mac): iOS v0.9.0 setup zip

- v0.9.0 shipped without an iOS zip ("iOS stays on v0.8.7 for now"). Built with `make_release.py --flavor ios
  --version v0.9.0 --ref v0.9.0` (331 files, commit bce3a5f9; guard refused nothing) and uploaded to v0.9.0; the
  notes' iOS line, both easy-read guides (republished) now point to it.
- Local build of main (code identical to v0.9.0): ninja + .ipa OK, binary shows "Hold to boost" and "Super Sonic
  flight (experimental)" [confirmed]. Not installed on a device and no cold Mac test from the zip [uncertain].

## 2026-11-23/24: Online Beta, first race between two homes (PC vs PC)

- A PC setup zip of `codex/online-beta` (beta.3, ab358f6) for the user and a relative in another city; each built
  it from his own disc. Fixes on the way: in menu text boxes W/A/S/D/J/K/Q/E now type letters instead of moving the
  menu (input_sdl.c, `overlay_text_typing`; built, not tried by typing) [uncertain]; the launcher's Online page now
  says internet play is in the game (F1 > Online > Internet).
- Race (user-played, internet invite codes): connected with no issues. Both logs (log-reader): same build, NET_COMPAT
  3, ping ~55 ms, delay 5, two races, 54,639 frames, every checksum equal, network wait under 0.2 ms/frame, no audio
  underruns [confirmed].
- Seen by the players: glitchy rings/HUD and the other racer vanishing after a short distance; logs show the host
  at 2.39 (ultrawide, Fit) and the joiner at 1.78, with the room camera following the host [likely cause]. Audio
  stutter: game-code hitches up to ~300 ms on the same frames on both PCs [likely]. Auto spin stuck on after a grind
  until the next auto path ended; `[autospin]` lines have no frame numbers [uncertain].
- Notes: docs/notes/online-beta.md (on the branch). Wish: number row / numpad digits in the invite-code box.

## 2026-11-25 — Standalone Android installer feasibility

- [confirmed] The existing PC setup translates code from the user's disc into the APK and copies the ISO separately
  for runtime reads. The Android runtime and packaging can be built from distributable inputs after a module split.
- [uncertain] Loading and reusing an app-generated native module at the release target SDK. The
  [roadmap](notes/android-standalone-installer.md) defines an offline S23 Ultra probe and the milestones that follow
  it. Phase 1 was source and platform documentation review. Implementation awaits approval.

### Milestone 1 probe

- [confirmed] Standalone synthetic ARM64 probe APK built with a pinned TinyCC and verified for target SDK 35,
  signature, 16 KB ZIP alignment and absence of requested permissions. The host copy of TinyCC generated the
  expected ELF. [uncertain] On-device loading and reuse. Awaiting the user's offline Galaxy S23 Ultra test.

### Standalone Android game proof of concept

- [confirmed] User-tested on the S23 Ultra (Android 17, target SDK 35, 4 KB). The synthetic ELF compiled in
  1.307 ms, returned 49 and ran again from cache in a new process. The roadmap records the resource readings.
- [confirmed] TinyCC ignores the mandatory tail-call attribute and emitted a normal call in the isolation test.
  The existing Android Clang/LLD compiled and linked all generated units on the host. The standalone PoC
  bundles Android-hosted Clang/LLD and builds from a verified ISO. [uncertain] Full flow on the phone.

- [confirmed, user-tested] S23 Ultra full-game PoC built on the phone, reached title, finished a race and
  accepted overlay changes. After force-stop, the setup screen reported cached module reuse and displayed
  the retained build metrics. Total build 275.56 s, native compile/link 242.82 s. [confirmed, ADB]
  A separate cold start showed cached reuse, and Play started the game with advancing render frames.

### Standalone Android installer candidate v0.2

- [confirmed] The candidate uses the original package and signing certificate. S23 v0.1 → v0.2 updated
  in place with the original ISO and matching hashes for the saved card and settings. The installed
  APK SHA-256 matched the host file. The app reused the compatible module, displayed the original timings
  and rendered game frames after Play. The Updates dialog displayed its release action.
- [confirmed] Host fingerprint tests retained compatibility for wording changes and invalidated it for
  compiler-flag and patch-rule changes. [uncertain] Fresh setup, interrupted retry, incompatible update
  rebuild and mod preservation still need device coverage.

### Standalone Android v0.3 reliability and distribution checks

- [confirmed] Isolated S23 QA rejected a malformed ISO and reported low space under both simulated quotas.
  A force-stop during compilation exposed a module publication bug after a later successful link. Fixed
  the worker's output variable clash. The regression test passed, and a fresh device retry built and rendered.
- [confirmed] A signed update with the remapped beta native inputs detected the incompatible cached module,
  rebuilt on the S23, preserved seeded file hashes and rendered after Play. The beta payload matched QA.
  The updated module was reused after a cold restart. The working v0.2 app and data stayed in place.
  APK signing, source notices, relevant corresponding sources, private paths and game-data packaging were audited.

- End-of-session handoff records the official name Riders Crosswake and the verified v0.3 artifact pair.
  Public beta branding and publication approval are pending.

## 2026-11-20: Online Beta 1 LAN candidate (not released)

- Implemented a portable SRLB lobby before guest boot, saved player names, Online restart entry points and a
  silent black loading screen until Mode Select. Compatible platform builds use NET_COMPAT instead of exact
  version strings; incompatible lobby/game handshakes are refused. Added the tester issue form and both-log request.
- PC two-copy discovered-lobby race finished with all compared checksums equal through 24,600 [confirmed].
  A cache-on PC run stayed equal through 6,600. PC/OLED race segment stayed equal through 17,400 reports;
  the bounded PC test then closed. First hardware mode/clocks were not captured: no speed claim.
- Android foreground helper fixed an alarm-based restart failure; S23 Open Online restarted into the lobby
  [confirmed]. PC/Android reached a race, both logs agree through 6,600 [confirmed].
- Deterministic disc read-ahead uses two 256 KiB windows and a separate read-only handle. Guest completion points
  unchanged; synthetic stream/boundary/EOF/mod tests pass. PC/OLED each served 457/600 reads from memory.
  OLED rejected core 3 affinity; final build uses allowed helper core 2, and the final menu/cache check passed (handheld CPU 1785 / GPU 614.4 / MEM 2133 MHz).
- Switch lobby rendered in Eden v0.1.1 [confirmed]. Separate native Switch 2 candidate builds from public Alpha 3;
  not hardware-tested. Music loader is absent from main, so no replacements online. Slow-SD improvement, cold
  packages, user acceptance and release remain unproven. No issue, Discussion, release or tag was posted.

### 2026-11-21: final candidate checks

- Final cache-enabled PC pair: finish capture confirmed, all compared checksums equal through 25,200; both
  caches served 950/1200 reads from memory [confirmed]. Both PC/Android logs agree through 6,600 racing frames.
- Final OLED core-2 menu/cache check: handheld CPU 1785 / GPU 614.4 / MEM 2133 MHz logged, no affinity failure.
  This short check did not repeat the race. Native Switch 2 online-only package/deployment prepared separately;
  hardware gameplay and cold setup candidates still pending. No public release or post.

### 2026-11-21 (later): desktop relaunch, Back to offline, native audit baseline

- Windows restart to Online rebuilt only `exe --online`, dropping an explicit disc path (found by review). Fix: reuse
  the original command line and append `--online` (a5fc6a2). Tested on PC with a spaced folder and an outside ISO
  [confirmed]; the menu button itself was not clicked (the restart code was run by a harness). Linux still drops it.
- Back to offline on PC: game went on to the intro, no net session, memory card unchanged [confirmed].
- Native package audit rebased on released Alpha 3 plus the Online Beta files (user's choice); audit PASS for
  bd12a07. PC/Switch/Android candidates rebuilt from a5fc6a2; all four archive reviews PASS. Switch 2 cross-play
  still not played.
- Cold Windows Sandbox (from the a5fc6a2 zips, normal + spaced path): PC PASS, Android PASS [confirmed].
- Switch 2 package: the homebrew menu shows one app per folder, so the online NRO next to the normal one was hidden on
  the user's Switch 2, and its setup would have replaced the normal app. Fixed on `codex/online-beta-switch2` (7cc264a):
  own folder `/switch/sonicriders-switch2-online/`; data stays in `/switch/sonicriders-switch2/`.

## 2026-11-26: README header artwork

- Replaced the placeholder at the top of the README with the maintainer-supplied Sonic Riders promotional artwork.
  The illustration is unchanged, with its SEGA attribution in the Credits section. Removed the JPEG metadata block and set the display width to 80% with automatic height [confirmed].
- Renamed the README section and its charts to Riders Rebuilt, kept the old anchor, and removed the former poster credit [confirmed].
- Replaced the image under the Riders Rebuilt heading with the supplied GIF. The Reddit URL serves the exact attached animation [confirmed].

## 2026-11-26: v0.8.2 release artwork

- Added Lanmana's Rainbow Rush artwork for the v0.8.2 release notes and updated the display name to Riders Rebuilt. The release tag and setup downloads remain available.

## 2026-11-26: Switch 2 Alpha 3 release banner

- Added the maintainer-approved AI-assisted composite of a Switch 2 console image and the maintainer's own gameplay photo.
  The artwork exception applies to this release banner. The release tag and setup download remain available.

## 2026-11-26: v0.9.0 feature artwork

- The maintainer supplied their own gameplay screenshot annotated in Canva for the v0.9.0 release and website overview.
  Published at its original dimensions with a full-size link. The release tag and setup downloads remain available.
- [confirmed] The registration branch uses the human count. Preserving the four-racer scene and
  scheduling original solo HUD tasks for each controller produced a full-screen camera, personal
  panel, lap/rank, speed and air gauge for each peer. Map markers and other racers remain visible.
- [confirmed, Windows] Compared all four seats with offline solo references at 21:9, 16:9, 4:3
  and 16:10. A direct room matched through 28,200 steps, LAN through 23,000 and an invite-code
  loopback through 21,000, each through all four finishes. Offline solo and local four-player
  control captures matched their respective prior builds byte for byte.
- [confirmed] The solo finish controller shared the first finisher's lap table across peers.
  The multiplayer controller creates results work for each finishing racer. See the online beta
  note for the private review build and separate-device testing status.

## 2026-11-26: Blue-background Switch 2 release art

- Carried the maintainer's blue-background revision to both applicable Switch 2 Alpha release banners and the website's share preview.
  The Alpha 2 and Alpha 3 tags and setup downloads remain available.
- [confirmed] Native solo racer distances and GPU depth testing restored two opponents missing
  from P1's view at the same Metal City step. Widening the CPU cutoff alone still failed because
  the guest framebuffer depth read returned zero. Preserved solo HUD, camera and original sector test.
- [confirmed] Player Entry's preview X translation had been misidentified as a camera aspect.
  Keeping native positions aligned all four cards across five aspect ratios. Local two-player
  board and character previews also stayed inside the right-hand panel.
- [confirmed] The previous 29 replay mismatches came from skipping the same-character menu
  table update during playback. The repaired replay matched the recovery recording through the
  entire affected interval. Separate-device play and personal acceptance are pending.

## 2026-11-26: Riders Rebuilt website naming

- Updated the public site's display name and chart labels to Riders Rebuilt. Kept the old rules-page redirects and social destinations.

## 2026-11-26: Riders Rebuilt v0.10.0 release preparation

- Updated the easy-read install and update sources for the two-player Online Beta and the Android no-PC app. The sources keep the previous download links for Linux, iOS and Switch 2 [confirmed]. Artifact republishing is pending.
- Refreshed the Pages approvals for the maintainer-supplied logo in two sizes and five charts whose text changed to Riders Rebuilt. The local site link and image checks passed [confirmed]. Pages deploys after the release.
- Aligned the changelog with the Riders Rebuilt name for the project and gameplay mod and kept the old section anchor. Updated the Pages branch README. The old rules-page URL and current social addresses still resolve through the same paths [confirmed].

## 2026-11-26: v0.10.0 Online Beta released

- Merged current main into the candidate (conflicts only in README, STATE, HISTORY). Final setup ZIPs from the tag commit;
  cold Windows Sandbox PASS for PC (normal + space path) and Android on d3a83ee [confirmed]. Later commits change only the
  launcher icon (now the maintainer's "RR" from the Riders Rebuilt logo) and docs; the user chose to skip a Sandbox rerun.
- The S23 got the v0.10.0 APK (d3a83ee game code) for the maintainer's own play test; no new device race was run this session.
- README, website home and both easy-read guides lead with online play, the Race Room and "two players now, four coming soon".
- Published 2026-11-26 with the user's OK: tag ecdd995, four ZIPs (PC, Switch, Android, Android no-PC), asset SHA-256
  matched the local builds [confirmed]; both easy-read guide Artifacts republished; v0.9.0 page points to v0.10.0;
  website synced (gh-pages 5380bf4) with the Android no-PC card and "Online" tags, checked at desktop and phone width.
- Follow-ups the same day: "Online on: PC · Switch · Android (64-bit)" line everywhere the release appears; the Race Room
  platform picker lists only those three (stored values unchanged, so the lobby service needs no change) [confirmed by
  the live page]; the site favicon is the logo's Sonic head (the old one was the "Removing AI art" notice).
- #41 (macOS NDK host tag) merged as d796ab1 after review; only the contributor's Mac build proves it [likely].

## 2026-11-26: v0.10.1, Android crash at race start (#42)

- Report: the no-PC app v0.5 (v0.10.0 engine) closed when a race or Story Mode started on an Infinix Hot 60 Pro+
  (Mali-G57 MC2). My first reply blamed the Cool colour filter; a correction was posted.
- Found with the Khronos validation layer in a debuggable APK on the S23 (15 VUID-vkDestroyImage-image-01000 errors)
  and addr2line on logged return addresses: GXC_PRESENT ran efb_copy into texture 0 with a 0x0 area every frame
  (cedf4e6, the pre-boot Online screen). Once the texture cache freed texture 0, frames used a destroyed image.
- Fix (12076a2): the present copies only when copy[4] is set (pre-boot Online screen), in the Vulkan, GL and deko3d
  renderers. S23 validation 0 errors and full-speed 1P/2P demo [confirmed]; PC demo [confirmed]; Switch built only;
  no Mali device tested [likely fixed].
- Released as v0.10.1 (tag 30ba4c3) with the user's OK: PC, Switch, Android and Android no-PC zips (no-PC app v0.6,
  same signer; S23 update + on-phone build + scripted races [confirmed]). Cold Sandbox PASS PC (+ space) and Android.
  Website (gh-pages d46be0c) and both guide Artifacts updated; v0.10.0 and v0.9.0 pages point to v0.10.1.

## 2026-11-26 (night): Race Room typing chat goes live

- The website's Race Room had only quick-chat phrases on a temporary host. New server in `server/race-room/`: a
  Cloudflare Worker with one SQLite Durable Object; typing (240 characters), chosen names (reserved staff-like names
  refused), emoji, GIPHY GIFs (rating pg, only ids from the picker), links refused on the server (filter.js +
  test_filter.mjs), Game Dev key (DEV_KEY) for a gold name and Delete / Mute (mute covers the hashed IP), 5 wrong
  keys per 15 minutes per IP. Page (gh-pages): Rules tab, composer, emoji and GIF pickers, CSS.
- Tested: wrangler dev + preview in Chrome at desktop and phone width (typing, link refusal, rename, Game Dev,
  Delete / Mute / Unmute all, lobby full + private chat + code) [confirmed]; live server: GIF search and a sent GIF
  [confirmed]; live Game Dev sign-in not tried [uncertain]. Free plan: 100,000 requests a day (page polls every 4-8 s).
- Later the same night (user request): only the Game Dev may post links (server check skipped for DEV_KEY); Game Dev
  links are clickable and picture / video file links show inline (page only). Server tested locally and live (a rider's
  link still refused) [confirmed]; video player untested [uncertain].
- #42: the reporter's new log shows the same Mali-G57 crash on v0.10.1 (30ba4c3e): the release did not fix that phone
  [confirmed]. Not investigated yet.


## 2026-11-26 (late night): v0.10.2, Switch Open Online crash; #42 Mali path; launcher banner back

- Switch Open Online crashed on a second Switch 1 (v0.10.1, handheld default clocks). Atmosphère report: Instruction
  Abort at the NRO base; stack symbolised against a v0.10.1 build (30/30 return addresses on call sites): a game
  thread (8009BB14) in f_800A98D8. Cause: platform_restart_online called envSetNextLoad + exit(0); the loader maps
  the next NRO in the same process while the game, GP and audio threads still run [confirmed]. Pausing the threads
  first (svcSetThreadActivity) was tried on the OLED: the relaunch then died in malloc during heap setup (Data Abort;
  paused threads keep their stacks) [confirmed]. In-place restart is not possible on Switch.
- Fix: the build also makes sonicriders-online.nro ("Sonic Riders Online", the maintainer's Online icon,
  setup/icon_online*.{png,jpg}); a path containing "online" opens the lobby first (online_boot.c). The installer puts it in
  /switch/sonicriders-online/ (the Homebrew Menu lists one NRO per folder; data stays in /switch/sonicriders) and, with
  HOME icons on, makes SonicRiders-Online-HOME-icon.nsp (make_forwarder.py --online, title 010053520d9b0000). The Switch
  Online page points to the app. OLED (handheld, CPU 1785 / GPU 614 / MEM 2133) vs PC v0.10.1, LAN: 15,600 checksums
  equal [confirmed]. Online forwarder built, install on the console not yet confirmed [uncertain].
- #42 (Mali-G57 MC2, Vulkan 1.3.303): log-reader showed the dynamic-rendering path, 0 EFB copies per frame (so the
  v0.10.1 fix never ran there) and seven new pipelines (95-299 ms) right before the driver SIGSEGV at 0x64. ARM GPUs now
  use legacy render passes (the #32 Mali-G57 raced on them); SR_VK_FORCE_LEGACY=0 restores dynamic. Crash reports add
  thread id/name, the renderer's last Vulkan step and a frame-pointer walk. S23 + Khronos validation, perf test 1P/2P,
  dynamic and forced legacy: 0 errors [confirmed]; no Mali device [likely fix, unproven].
- Launcher banner: the 2026-11-25 placeholder commit (e6fc3cd) had replaced the user's 2026-11-07 banner (not AI art);
  restored byte-for-byte (a1d51fb7).
- No-PC Android app v0.7 (code 7, same signer 988da477): runtime.o with both fixes; S23 update 6 -> 7 kept data.
- #43 (same reporter, duplicate of #42) closed with the user's OK.

## 2026-11-27 night: 32-bit no-PC Android app (#45)

- #33 had gone off topic; closed with the user's OK and restarted as #45 (status summary, no personal details).
- The reporter has no PC, so the no-PC app was ported to 32-bit ARM (`claude/standalone-armv7`): package_poc.py
  `--abi armeabi-v7a` (Termux clang/lld 21.1.8-3 arm debs, Chaquopy Python 3.11.17-0 because Chaquopy has no 32-bit
  ARM after 3.11, dtk for armv7-linux-androideabi with Rust 1.88), Installer.java reads `abi=` for its checks.
- Two 32-bit-only failures found on the phone (the app hides build output, so reproduced over adb shell):
  zipimport could not read the compressed stdlib (zlib is a separate module in Chaquopy 3.11: stdlib now stored),
  and copytree's copystat copies the SELinux label, which Android refuses with EACCES and 3.11 does not ignore
  (plain file copies now). [confirmed]
- S23 Ultra in 32-bit mode: on-phone build 360 s (peak 196 MB), save loaded, Metal City race at ~43-47 fps
  (32-bit runs only on the slower cores) [confirmed]. PowerVR untested [uncertain].
- Test zip added to the v0.10.2 release assets and posted on #45 (user OK). S23 QA slot restored to arm64
  (code 11, data kept); the user's apps were never touched.

## 2026-11-27 (late night) - #42 still crashing, #45 RVZ + clear disc errors, FPS drop reports, #46

- #42: the reporter's v0.10.2 crash log (log-reader): the legacy render-pass path ran, yet the same Mali driver
  SIGSEGV (libGLES_mali.so+8FB1A0, address 0x64) on the render thread right after vkCreateGraphicsPipelines
  returned 0, after the 7 race-start pipelines [confirmed]. The render-pass path was not the cause; suspects are a
  pipeline's state (dual-source blending, push descriptors) or the cache [uncertain]. No reply posted.
- #45: the 32-bit test app rejected the reporter's disc with one generic message. Branch claude/standalone-rvz
  (925c28e): RVZ / WIA import (cloud-session code) checked and tested on the S23 (32-bit and 64-bit setups ~16-20 s,
  clean SHA-1, race OK) plus plain-language reasons for a wrong file read from its header [confirmed on S23]. The
  32-bit test zip on v0.10.2 was replaced by v0.9 (code 9) with the user's OK; #45 comment posted.
- FPS drop reports (a Discord player's request): branch claude/fps-drop-report (90075f5), no-PC copy
  claude/standalone-drop. Tested on PC (perftest + SR_TEST_GAME_LOAD_MS) and on the S23 (reports, share sheet)
  [confirmed]; not built for Switch [uncertain]. Test zip sent to the player by the user.
- #46 opened: Mario Kart style catch-up items (idea, option, nothing built).

## 2026-11-27 night: online lag, PC vs PC over the internet (no code change)

- The user reported serious lag in their latest online races (v0.10.2, host PC vs the brother's PC, internet room).
- log-reader on both logs of the 20:24 session (46,782 frames, 3 races, all checksums equal, ping 30-32 ms):
  race 2 (frames ~16,200-28,750, ~8,000 draws/frame) put the joiner at 46-49 fps with 12 ms/frame waiting for its
  render thread (GL, RTX 4060, 3x EFB 1920x1584 + 4x MSAA + FSR + bloom); the host waited 7-15 ms/frame for its
  inputs while its own work was ~4-5 ms [confirmed]. Settings advice: 1x/2x, MSAA off [likely fixes it, not retested].
- Not explained [uncertain]: "game code" hitches of 50-90 ms in the same frame ranges on both PCs (21,000-24,000 and
  39,000-42,000, ~50 each) and 385/421 ms at frame 30,690. The [net] waited lines are 600-frame averages, so bursts
  are invisible. Also: the joiner's [settings] line said 1x while the [gl] EFB ran 3x.

## 2026-11-28: RecompLauncher support, v1.0 plan

- RecompLauncher (a catalogue and launcher for recomps; it already listed us as `sonic-riders-recomp`) can set up a
  game from a `recomplauncher.json` manifest. Added `setup/recomplauncher.json` (validated against its schema, 0 errors)
  and make_release.py puts it next to SonicRidersLauncher.exe in the PC zip (checked in a test zip) [confirmed].
- Launcher `--iso <path>` / `--iso=<path>` pre-selects the disc image: launcher screenshot with a path containing
  spaces showed it [confirmed]. RECOMPLAUNCHER=1 (set by RecompLauncher) turns off the launcher's and the game's
  update checks, F1 > About says RecompLauncher keeps the port up to date: compiled (syntax check), not run [likely].
  Not tried inside RecompLauncher [uncertain]. Same changes pushed to the Sonic Heroes repo (7e9885f).
- v1.0 scope set with the user: crashes fixed everywhere, four-player online, #37, music packs and achievements
  (Unleashed Recompiled style, cheats lock them, player 1 only in split-screen); graphics polish after v1.0.

## 2026-11-29: #42 Mali test build, #45 black screen

- #42 (Mali-G57 SIGSEGV in libGLES_mali.so at race start): the v0.10.2 crash report stopped at "after
  vkCreateGraphicsPipelines", so the crash is in a later driver call that had no step marker (prewarm had finished
  long before, 24 pipelines in 4 ms, so it was not concurrent pipeline creation) [likely]. Test build on
  `claude/issue42-pipelog` (47e708a) and the no-PC copy `claude/standalone-issue42` (2560a2d), render_vk.c only:
  every bind / descriptor / viewport / draw / EFB pass call sets the renderer step; on ARM Mali a safe mode
  (SR_VK_MALI_SAFE=0 turns it off, =1 forces it elsewhere; SR_VK_PIPELOG=1 logs pipelines only) turns off
  dual-source blending, push descriptors, specialized shaders, the pipeline cache and prewarm, and logs every new
  pipeline (key, then state) with a flush. S23 QA slot (Adreno 740, safe mode forced, 1.5x): perftest ran to the
  end; presented fps 35.6 / 41.5 (1P / 2P) vs 51.7 / 54.4 with SR_VK_MALI_SAFE=0, game speed 60 in both
  [confirmed on S23]. The first start died once in Android's own BLASTBufferQueue assert (hwui RenderThread)
  before the game drew; the retry ran [uncertain, one-off]. Shipped as RidersRebuilt-Android-NoPC-Mali-test.zip
  (no-PC arm64 code 11, v0.7 signer) on the v0.10.2 release with the user's OK; #42 comment 7263621897.
  Unproven: whether it stops the Mali crash (no Mali device here).
- #45 (32-bit, PowerVR GE8320): with the v0.9 test zip the disc is accepted, but the screen goes black after
  Start. Reply 7263035492 asks for the crash report (Download/SonicRiders), whether the app closes or stays
  black, and the phone model / Android version. A hang without a crash leaves no report (CrashReport only
  saves after a bad exit), so a log-always build may be next.

## 2026-11-29/30: four-player online hardware races 2-4, #45 freeze

- Online Milestone 3 (`claude/online-relay`, not merged). Hardware races 2-4, OLED host (handheld, CPU 1785 /
  GPU 614.4 / MEM 2133 once sys-clk applied), S23 joiner, PC bot: checksums equal, votes work, the 4 s drop works.
  Fixed after race 2-3 (4cb2b36, 3ecfe00, NET_COMPAT 12): a leaver kept everyone waiting ~2.7 min for results, now
  their racer is a CPU racer on the departure frame (race 4: same frame, 3.88 s stall) [confirmed on hardware];
  the own view follows the racer index after a departure; racers of a session that ends mid-race are CPU racers
  (after the S23 left a 2P race its racer drove straight) [PC only]. Race 4 also showed Retry with no HUD but the
  map: the HUD sheet reused a texture id the racer tag code still knew; the tag is now forgotten when a texture is
  made (8acde1c, PC captures show the full HUD) [likely]. The split-screen corner low-air warnings are skipped in
  the one picture (patch at 8182A860) [PC only]. Start-up timing: vote 7.5 s, Player Entry 7.8-14.7 s, load 2 s
  [confirmed by logs]. Open: air tank fill stuck at level 1, spin icon in the middle, trick ranks, racer tags /
  player markers, Player Entry speed-up, held boost through a ledge drop (user wish).
- #45: the reporter's black screen is gone; the game now freezes at the stage after character select and the phone's
  System UI crashes [uncertain cause: likely a PowerVR driver hang]. No report attached.
- The music packs release and a README device poll were planned (16 other projects studied) and saved for their own
  session; the guard's file limit goes to 1 MB on main with the music work (user's choice).

## 2026-11-30 (evening): four-player online hardware race 5, one-picture HUD fixes, #42 fixed by the Mali test

- Hardware race 5 (claude/online-relay 8acde1c; OLED host handheld CPU 1785 / GPU 614.4 / MEM 2133, S23, PC bot):
  ~299,000 checksums equal on all three; no red bars on the left (user); the bot (mid-race) and the S23 (race 2)
  became CPU racers at once [confirmed]; the Retry race set the solo HUD up again (log) [likely]. The S23 fell from 60 to
  ~52 fps halfway through a long race and the others waited for it [likely heat]. Same-frame 0.45-0.6 s hitches on all
  three devices [uncertain cause].
- The user saw the S23 player's item capsule and wrong-way icons on the OLED. Found with a new debug marker
  (SR_HUDTASK=1: each GX draw carries the first function its guest task called; SR_HIDE_TASK leaves functions out;
  PC 3-copy runs compared picture by picture): the action icons come from the multiplayer scene renderer 818201C8's
  racer loops, the trick rank from task 8181F020 (not 81817BD0, which a first guess blamed).
- Fixes on claude/online-relay a84e312 (NET_COMPAT 13): scene renderer passes tagged per seat (others' icons hidden)
  and the own icons moved with the own view (gx_render.c solo_camera_frame, flag 0x10); trick rank: a 1-player race's
  spots / scale / flags written for every racer on every machine (offline 1P values read with SR_TRICKLOG) and tagged
  per seat. PC: own rank in the 1P spots at full size, others hidden, own icon over the track feature; 3P / 4P 9,000
  frames, 2P 7,000, 3P leave at 6,000: checksums equal [confirmed on PC]. Item capsule / wrong-way icons not seen in
  scripted races [likely fixed by the same tags]. Air tank Lv 2 / 3 (poked rings) matches an offline 1P race
  [confirmed on PC]. Built for Switch (0ad25d0f) and Android (2fa5c7c6) and installed on the OLED and S23 with readback;
  not played yet.
- Open: in a 4P PC room the 4th copy's HUD is pulled in and the timer sits under the map (also in an older capture)
  [uncertain]. Decisions (user): Player Entry stays as it is; the vote stays 15 s (it already ends 1 s after all voted).
- #42: the reporter ran the Mali test build (safe mode: no dual-source blending, push descriptors, specialized shaders,
  pipeline cache, prewarm): Free Race and Story start, every drawing style, 15-25 fps [confirmed by the reporter].
  Next: find which switch matters and keep only that one. No reply yet.
- README: big website badge on top, badges in rows, RecompLauncher alone at the bottom (30ca493).

## 2026-12-01: Switch 2 and Linux online on the four-player branch; new Switch 2 tools; kaiHEN 20261128.1

- **Linux online** (`claude/linux-online`): the Linux build of a84e312 races Windows. A 3-6 s render-thread stall at
  race start (WSL's emulated GL) stopped all sending and the others dropped the player after 4 s; a keepalive thread
  now resends the last input packet per player while the game thread has not polled for 1 s (relay rooms: keyed by
  player, not by the server address). PC + WSL Ubuntu: 2P direct 5400, 4P relay (2 Linux + 2 Windows) 5400, 2P LAN
  full race 24000 frames, all equal [confirmed]. Restart into Online keeps the disc path on Linux; "Sonic Riders
  Online" launcher in the Linux setup. Shipped builds' game-code FP flags are identical (-O2 -ffp-contract=off).
- **Switch 2 online** (`claude/switch2-online`): merged claude/switch2-mainline into a84e312 (4 conflicts). The
  Online app stayed black: the lobby waited for a free frame before the main thread (which draws on Switch 2) had
  started drawing; found with a log flushed twice a second (last line "lobby opened before game frame 1", then
  heartbeats). Fix: start-up after the renderer runs on its own thread on Switch 2 / iOS [confirmed]. Then (handheld,
  stock clocks) S2 hosts in the lobby, PC joins: 5,159 and 17,813 frames, all checksums equal, ~60 fps, no GPU loss
  (the 11-21 build lost it at ~700 every time) [confirmed]; cause of the old loss unknown [uncertain].
- Tools: netloader script with live log over nxlink, opt-in newer SDK from the verified [ounce] pacman packages
  (compiles, not run), drako3d/uam2 cloned for study (docs/notes/switch2.md). The console moved to kaiHEN 20261128.1 +
  seedsow-semi-untethered (no PC needed after a restart); first boot with it not yet seen [uncertain].
- Decisions (user): mod loading is generic, mod-agnostic infrastructure ("Bring your own Riders"); native 1-8 human
  racers online is a standing objective (both in CLAUDE.md). Previews: online page and in-game lobby (artifacts).

### 2026-12-01 night: Switch 2 set up for family play

- Homebrew is back on the Switch 2 with kaiHEN 20261128.1 + seedsow-semi-untethered (no PC needed; the user's first
  re-entry took ~30 min of retries) [confirmed, user].
- The Switch 2 held online test builds and a scripted test env.txt. Put back for play: offline = switch2-online
  8b6e04e (bca6dbbb, v0.10.2-era; the user found the restored Alpha 3 music build felt like v0.9.0), Online app =
  8b6e04e (1330b8ce, NET_COMPAT 13, matches OLED/S23 a84e312); clean env.txt; texture/music mods on, GXSRTE off.
  SHA-256 readbacks equal [confirmed]. Not yet started on the new kaiHEN, and S2 vs OLED/S23 online is untried [uncertain].
- The netloader send failed (socket error) and OunceFTP was off; SW2Transfer's FTP server (port 6700) did the copy.
- The boys' two Switch 1s still run v0.10.2 Online (older NET_COMPAT); the matching online NRO is left for the user
  to copy by hand.

## 2026-12-01 (late): ecosystem research (docs only)

- Studied SR-Source, ModernGekko, Turbulence, SRGZ-PC, Free Riders Recompiled, Tweakbox, SonicRiders.Index and
  doldecomp (license, last push, code read through the GitHub API); report in docs/notes/ecosystem-research.md.
- Found: setup rejects any disc that is not the exact clean SHA-1, so modified games can't be installed [confirmed];
  74 guest addresses are hard-coded in runtime/src plus 26 in game_addrs.h [confirmed]; the online join check
  compares only NET_COMPAT and the build, not mods [confirmed]; CI runs no tests [confirmed].
- Useful ideas (ideas only, GPL code not copied): Turbulence hash-checks code chunks before running them; SR-Source
  fingerprints game files + mods for netplay and has file-offset data patches; Tweakbox moves the gear table to
  allow 254 gears; Free Riders ships an Android PGO profile and runs 251 game-free tests in CI.
- User's family-play result: Switch 2 offline + online worked; air tank gauge still shows half at a full level 2
  tank in the last online race (S23 screenshots) [confirmed, user; not investigated].

## 2026-12-01 (late, 2): architecture assessment and revised roadmap (docs only)

- With the user's five objectives, the research ranking became docs/notes/architecture-roadmap.md: tracks A-F,
  hard dependencies apart from the recommended order, acceptance per milestone.
- Checked in our code for it: dtk already finds functions/relocations from the supplied files, but config.yml pins
  the DOL/REL hashes [confirmed]; _Main is linked at 0x81800000, so a resized REL moves every _Main address
  [confirmed]; an unknown dispatch target is fatal (cpu.c) [confirmed]; the game uses 8 racers only with 1-2 humans,
  4 with 3-4 [confirmed, earlier notes]; no loss/jitter simulation and no rejoin yet [confirmed].
- Open questions became experiments: E1 how a racer picks its controller port, E3 whether cameras feed the
  simulation (decides if every device can run the native 1-view mode for 2-8 players) [uncertain until run].

## 2026-12-01 (late, 3): roadmap second pass from the user's review (docs only)

- Checked the review's source findings on linux-online 3949f90 / switch2-online 8b6e04e (both contain online-relay
  a84e312): si.c `g_det_latch[4]` + `ch & 3`, `hud_tasks[HUD_GROUPS][4]`, MAXP = 4, input packets 1,102 bytes at 4 /
  2,126 at 8, relay payload 1,024, receive buffers 1,500, server maxSeats 4 [all confirmed]. New: `M_VOTES` m[12]
  overflows above 4 seats; loader.c copies DOL sections with no range check; the runtime reads main.dol from the disc
  with nothing tying it to the build; gates also include SonicR.str and _Main.rel SHA-1s and the no-PC installer
  [confirmed].
- Consequence [likely, test pending]: over the relay, once ~30 frames go unacknowledged the host's resend exceeds
  the server's payload limit and is dropped every time, so a 4P relay room can stall until timeout.
- opensmash-online-study.md 5.4 corrected (the transport does not carry 8 seats unchanged); relay connectivity claim
  qualified.
## 2026-11-28 evening: online relay roadmap, Milestones 1-2 (Claude, `claude/online-relay`)

- User's plan after the OpenSmash study: own lobby + relay server, no IPs shared, no codes swapped; LAN and direct
  stay. Roadmap in docs/notes/online-roadmap.md.
- Milestone 1 [confirmed, PC two copies]: connection box (M_PING/M_PONG, types older builds ignore; NET_COMPAT
  unchanged), Damm check-digit codes (tests/inet_code_test.c), same-house internet join via a LAN probe (a TEST-NET
  address made the probe the only path: joined, 5,400 frames equal). LAN harness check "a port never steered"
  fails on the unchanged build too (pre-existing, not investigated).
- Milestone 2 [confirmed, PC two copies + local server]: Go relay (server/relay) and game client (relay.c); private
  code, quick race and browse each 5,400 frames, checksums equal, zero refusals. Bug found and fixed: a player let in
  inside a lobby poll had a newer timestamp than that poll's clock, so the unsigned age wrapped and the lobby dropped
  them at once. Load test on this PC: 400 players, 34,000 packets/s, 0 % lost, ~60 % of one core, 15 MB.
- Switch NRO and Android APK build [confirmed]; nothing tried on hardware or real networks [uncertain]; not deployed.

## 2026-11-28 night: online Milestone 3, first 3-player hardware race (Claude, `claude/online-relay`)

- Implemented: rooms of 4, one full-screen picture per machine for 3-4 players (the other views' draws are dropped,
  ~6,000 of ~8,000 per frame), departures (in-band PAD_SEAT_LEFT; the leaver is frozen while others race, then the
  CPU finishes it, so it places last), "Leave and go back to the lobby", ready ticks, stage voting (Track Select
  facts: u32 81A16CA8 = stage 1-16; byte 803E0FFE open pair choice [likely]). PC: 4P/3P relay 5,400 equal; 4P with a
  leaver at 5,000 to the finish 26,000 equal; two copies voting Ice Factory loaded stage 11 [confirmed].
- Hardware race (Home network; OLED host handheld CPU 1785 / GPU 614.4 / MEM 2133, S23 guest, PC bot as player 2,
  killed mid-race): both devices logged the departure at frame 10,596, CPU took over at 18,910, 3rd place, 30,236
  checksums equal, the vote ran, OLED ~60 fps with 1-2k draws/frame [confirmed].
- Bugs the user saw: a smeared quarter of the screen (the speed trail still split into views when 3 played), a red
  COM and a blue 3P tag floating (tags are placed per split-screen quarter), and a 9.9 s pause when the PC vanished.
  Fixes: trail full-screen for 3 too, racer tag sheet draws left out in the one-picture view, silent guest dropped
  after 4 s when 2+ remain. PC-checked (3P captures clean, a recreated standing-still player 2 clean, 3.9 s pause);
  not yet seen on hardware [likely]. The tags should later be placed for the one-picture view instead of hidden.

## 2026-12-01 (late): input packet budget + relay limits (Claude, `claude/online-relay`)

- Merged claude/linux-online (fast-forward) and claude/switch2-online (2 small conflicts) into this branch; PC 4P relay
  room 5,400 frames equal [confirmed].
- Found by reading the code, then reproduced: a fixed 32-frame input batch made the host's packet up to 1,102 bytes at
  4 players, above the relay's 1,024-byte payload, and the relay's per-session limits (240 packets/s, 64 KB/s) refused
  a 4-player host once packets grew with the round trip. Repro: 4P relay, SR_NET_DELAY=40, 150 ms added each way by
  the new tools/netem_proxy.py: stall at frame 102, session ended after 10 s [confirmed].
- Fix: runtime/src/net_budget.h sizes each packet's batch from its seats and the transport (relay 1,024, other paths
  1,200); the relay's per-session limits come from maxSeats (130 packets/s and maxPayload + 64 bytes per guest per
  second). Packet format unchanged (no NET_COMPAT change). tests/net_budget_test.c checks 1-16 seats on both budgets.
- After: the repro passes (2,400 frames equal; 139 refusals in catch-up bursts, covered by resends); 75 ms + 20 ms
  jitter + 2 % loss, automatic delay 15: 3,000 frames equal, 1,772 packets lost on the way, 0 refused; plain 4P relay
  and 2P LAN 5,400 equal [confirmed, PC]. Not tried: hardware, a real internet path, 8 seats (protocol still 4).
- Room test: --netem-delay-ms / --netem-jitter-ms / --netem-loss (relay mode).

## 2026-12-01 (late, 2): air gauge half-filled in 3-4P rooms (Claude, `claude/online-relay`)

- User (family play): a full Lv 2 tank showed half on the S23. PC, 3P LAN with SR_POKEAT (45 rings + full air every
  10 frames): reproduced. Each seat given a different air (150,000 / 40,000 / 120,000): every bar showed its own
  air at ~0.5 scale [confirmed]; the gauge work values (+0x10 smoothed air) were right, offline 1P in the same
  window filled to the Lv 2 mark [confirmed].
- Cause: the gauge task (818293C0) reads 8021BB74 in state 1; set (multiplayer races) it runs the split-screen
  sequence (states 6-7), which draws the fill at split size, while our patch draws the tube with the 1P layout.
- Fix: patches.txt 81829614 reads 8021BB74 as 0 in the one-picture view (single-player sequence 4-5). NET_COMPAT 14
  (HUD task work differs from 13). After: bars 1:3 for 40k:120k and full at full Lv 2; 3P LAN 4,950 and 4P relay
  5,400 frames equal [confirmed, PC]. Not yet on the devices.
- Seen on the way: with every racer levelling up at once, "LEVEL UP!!" of other seats showed too (left middle, top
  right) [likely the same untagged-HUD class as the action icons; not fixed].
## 2026-11-27 (evening) - FPS drop reports (player request on Discord)

- A player (Android handheld) asked for a log "at the exact moment my fps drops". New runtime/src/drop_report.c:
  gx_render.c hands every presented frame's split (game code, GX draws, textures, render-thread wait, disc, idle)
  to it; in a race, under 85 % of 60 (or 30) fps over the last second, or one frame over 100 ms, writes the last
  300 frames + the newest 48 log lines (log.c ring, rt_log_recent) + GPU name + settings to
  fps-drop-reports/fps-drop-<time>.txt; one per 30 s, 10 per session; first 3 s of a race and after F1 / pauses /
  suspends skipped. Setting drop_reports (default 1). F1 > Bug reports: Share (Android share sheet via
  SonicRidersActivity.shareDropReport + CrashReport.shareFile; PC opens the folder; Switch shows the path).
- [confirmed] PC (RTX 3060): SR_PERFTEST=1 SR_TEST_GAME_LOAD_MS=14 saved 3 reports (one 177 ms stutter, drops to
  46 and 26 fps), each naming "the game's own code (CPU)" as the biggest part, ~25 KB each.
- [confirmed] S23 (QA slot, no-PC app with this runtime, branch claude/standalone-drop): SR_PERFTEST with load saved
  3 reports (Adreno 740 named, "waiting for the GPU" biggest); after a restart F1 > About > FPS drops found the
  earlier report, Share opened the Android share sheet and put a copy in Download/SonicRiders.
- Test zip for the requesting player (release-signed no-PC arm64, code 10, label "v0.10.2 + FPS drop reports test
  (04191d08)", same signer as v0.7) handed to the user to send privately. [uncertain] Not built for Switch.
- [confirmed] The compatibility-7 host recorded 103,340 matching live checksums with the physical Switch across three races. A two-player Windows control reproduced different standings layouts with identical simulation records. The host had enabled held boost and disabled experimental flight in the physical session.
- [implemented] Compatibility 8 updates all online racers on the simulation clock, retains extended levels and spin eligibility until each racer's own finish, exposes host room rules in the lobby and disables online held boost. The renderer preserves native shared-results draws. The requested future Super Sonic balance and two reported visual issues are listed in the online beta notes.
- [tested] Windows direct two-player and invite-code four-player rooms each matched 23,000 input/checksum records per seat through race completion. All seats reached both extended levels. The three-player room matched 21,100 steps. Native ranks agreed with crossing order. Results captures showed the same rows and times across seats. The Windows/Eden v0.1.1 pair matched the first 5,442 complete records, including the guest reaching levels 4 and 5. The Android arm64 candidate built and passed APK signature verification.
- [uncertain] Physical play on this candidate, Android race behavior, full-course Auto Spin coverage and the experimental pose in an actual online Super Sonic race remain open. Private candidates only.
- [tested] A second Windows host and Eden Switch guest matched 20,202 complete records through both finishes. The guest reached levels 4 and 5 after the host finished. Both displayed ranks in the same order in the simulation log. The four-player replay matched all 20,400 logged checksums. Offline solo and local four-player control captures matched their recovery images byte for byte.

## 2026-12-01 · v0.11.0 release documentation and public chat

- [confirmed] Checked the published release assets and matched the supplied artwork to the existing v0.11.0 banner. Updated the README, platform downloads and online instructions for four-player crossplay.
- Added direct links to the public Race Room chat where players download, install and learn to race together. Documented the difference between server-issued room codes and direct connection codes.
- Removed the two retired social accounts from the README and website listings. Switch 2 downloads share the main release card.

## 2026-12-01 · Public room join requests

- [implemented] Players browsing compatible public rooms can ask to join a racing room with a free seat. A relay that supports join requests sends the host a brief in-game notice and acknowledges the request to the sender. The relay limits repeat requests.
- [tested] On Windows with a local relay, a third client requested to join while two clients were racing. The host received the notice and the racers matched all 5,400 input and checksum records. The Go relay suite passed.
- [implemented] The relay limits requests to one per player and per room every 90 seconds, including across player reconnects. It sends the room notice to every client that supports it. The notice explains that the host can create a new public room after the race.
- [tested] The Go suite verified delivery to both racers, rejection at 89 seconds and acceptance at 90 seconds. Two Windows clients received the new notice in a localhost relay race and matched all 5,400 input and checksum records.

## 2026-12-01 · In-game room chat

- [implemented] Relay members can type in the lobby and during the race. The compact panel has a local mute, a room-only history, and a keyboard shortcut that defaults to slash. The Windows launcher exposes the shortcut on its Controls page.
- [tested] The Go suite verified room membership, sender names, stale room IDs and flood limits. Two Windows clients sent chat with a remapped F8 shortcut and Enter before race start and during a separate race. The receiving client displayed the message during the race, and all 5,400 input and checksum records matched.

## 2026-12-02 · Balanced Super Sonic ring tuning

- [implemented] A boost costs 40 rings. Trick rewards rise by 20% at every rank, with X rank awarding 30 rings. Levels 4 and 5 unlock at 100 and 150 rings. Limit Break keeps its original tuning.
- [tested] The gameplay fixture checked both level boundaries in both directions, all landing ranks, the boost cost, and the old balanced tuning used by older recordings. The Windows client built successfully.
- [tested] Two Windows clients matched all 5,400 records in a compatibility-15 relay race. The same build replayed a pre-buff recording with all 5,400 checksums matching.

## 2026-12-02 · Roster levels and room chat controls

- [accepted] The user reported that the installed hardware chat hotfix test went well.
- [implemented] The main roster reaches level 4 at 100 rings and level 5 at 200. Super Sonic uses his preset's own thresholds. Older replays retain their previous thresholds. The console chat keyboard uses QWERTY with Caps and the room chat panel offers eight quick messages.
- [tested] The gameplay fixture passed the new threshold boundaries. Both Windows peers reached levels 4 and 5 in a compatibility-16 relay race and matched all 5,400 records. Playback of an older-threshold recording matched all 5,400 checksums.

## 2026-12-02 · Return to the lobby together

- [implemented] The host can end the race and reopen the same room. The relay holds party seats for 90 seconds and reopens spare spots after the party returns. Join-request notices mention this option when every racer supports it.
- [tested] The relay suite checked seat ownership, retry after a dropped response, expired guest seats, preservation of a private code and admission of a new player. Two Windows clients relaunched and resumed the original room and seats after a local relay return. The original Switch built successfully.
- [pending] Test the Online forwarder's automatic restart on the original Switch and manual reopen on Switch 2. Test the existing Android and Linux restart paths with a return ticket.

## 2026-12-02 · Race Together release candidate

- [accepted] The maintainer confirmed a coordinated return to the same room in the four-device QA session. Solo return on PC consistently showed the lobby handoff warning. The changelog lists the solo case, and the user deferred the fix.
- [implemented] Join requests now have a 90-second cooldown per requester. The release thresholds are 140/200 for regular racers and 120/180 for balanced Super Sonic. Compatibility 17 separates the revised rules from the QA build, and recordings keep the thresholds with which they were made.

## 2026-12-02 · Race Room message controls

- [implemented] Game Dev can edit or delete their own Race Room messages. The Worker checks both the developer key and the sender's browser identity. Edits preserve the original send time and display an Edited label. Public chat and lobby messages show local timestamps.
- [tested] Worker route tests covered ownership, invalid edits, persistence and deletion. A local Chrome test at 390 pixels verified the timestamp and exercised editing and deletion.

## 2026-12-02 · Linux installer refresh (#49)

- [released] Replaced the v0.12.0 Linux ZIP at 12:26 p.m. EST after a clean GCC-only WSL setup selected Zig and built the game. The installer now checks the required C tail-call attribute before choosing the compiler.

## 2026-12-02 · Android No-PC v0.12.0

- [released] Published the signed 64-bit standalone installer and its source archive. S23 QA passed a fresh build and an in-place rebuild with disc, saves, settings and mods preserved. The private Windows/S23 relay race matched 5,400 input and checksum records.

## 2026-12-02 · Combined graphics and chat test

- [staged] Combined Windows HD texture loading, optional PC countdown digits and the in-race chat preview for manual testing.

## 2026-12-02 · Android No-PC v0.12.1 QA

- [confirmed] Built the signed 64-bit standalone installer with the v0.12.1 online runtime. The S23 completed a fresh build and an in-place rebuild with disc, saves, settings and mods preserved. Windows and S23 both finished the private-relay race and matched 26,820 input and checksum records.
- [confirmed] The separate 32-bit PowerVR test built and started as ARMv7 in the isolated S23 slot.
- [uncertain] The affected Redmi A3 uses a different GPU. A completed race there is still pending in #45. Both signed ZIPs were published and their public SHA-256 digests matched the release bundle.

## 2026-12-03 · rr-anim: render-only pose override, run rig, camera presets (Sonic's Running Shoes)

- [confirmed, PC] The racer's pose is rebuilt exactly on the host at its draw (self-test difference 0.00000) and our
  bone matrices replace the game's in the GPU command stream, never in guest RAM. First attempts swapped them when
  the GP thread parsed the FIFO and caught under 1 % (the draw is queued; the parse runs later on another thread).
  Fix: the SDK matrix-load hooks arm a swap that rewrites the next XF load in the write-gather pipe on the game
  thread: 33346 of 33346 racer-0 matrix loads replaced in a report window.
- [implemented] Procedural arms-back run rig (foot path + leg IK, lean, arms back, board hidden). Not yet tuned or
  accepted; frames with the game camera show motion blur and odd angles, hence the side-view camera below.
- [implemented, PC captures] Camera presets (`SR_CAMERA`): Y cycles near / high / far chase and first person, made by
  multiplying 3D position and normal matrices at the GPU (render only; the game still culls with its own camera).
- [confirmed, PC, SR_DETCLOCK=1] Guest RAM stays vanilla: the first check found block 3 changed at step 7136, because
  the GX FIFO lives in guest RAM and carried our matrices. Fix in gx_fifo.c: the write-gather buffer remembers the
  game's bytes where the GP copy was replaced, and burst_out writes those to RAM. Then off vs on (`SR_RRANIM=1
  SR_CAMERA=5`) = 0 of 8800 steps differ (off vs off also 0). Roadmap: Track G (Animation Studio).

## 2026-12-04 — rr-anim: shared-buffer bug fixed, air tricks, right-stick camera (PC)

- **Bug (user report: "graphics piled on top of each other", jiggling stage, blue sky, missing floors, NPC limbs
  stacked on Sonic in the countdown, a board Sonic with extra arms):** the pose override stayed armed after Sonic's
  draw (`rr_anim_draw_end` was empty, then hooked only at the task's return). The racer palette buffer is shared, so
  later draws (stage, gimmicks, the other racers drawn by the same task) loaded Sonic's bones. Fix: disarm right
  after the draw call (8180FEB8 / 8180F628, plus the task end) and at every new racer draw. RAMHASH had stayed equal
  (guest RAM untouched), so only an on/off picture at the same step showed it; the earlier "blue sky" captures were
  this bug, not the stage. [confirmed, PC: same-step frames on/off match except Sonic; countdown clean; SR_RAMHASH
  0 of 8800 steps differ with SR_RRANIM=1 SR_CAMERA=on, SR_DETCLOCK=1]
- **Air (user: tricks like Generations / Colors off a ramp):** air layer over the run in states 6-13 (launch pose,
  ready-to-land pose, eased in / out); in trick jumps each start of the game's trick animation 73 plays one original
  trick pose (tuck, star, tornado, split). The game turns the racer itself (its "F-F" flips), so ours add no turn.
  [likely: PC clip looks right; poses not tuned]
- **Right stick camera (user):** with `SR_CAMERA=on`, the C stick looks around (direction = where from; down =
  behind) and eases back on release; first person turns the head. [implemented, not captured yet]
- Unproven: Switch / Android, split screen, other racers with the override, the run's look (not accepted yet).

## 2026-12-04 — rr-anim: Sonic's CPU-skinned body in the run pose, render only (PC)

- **Problem:** most of Sonic's body is skinned by the CPU (8004EBCC, from 8180FC0C) and drawn with one plain matrix,
  so the GPU matrix override only moved gloves, face and loose shoe pieces. Writing our palette into RAM worked but
  changed guest RAM (online checksum).
- **Fix:** the pose is built at the skinning (hle_rr_skin) instead of one frame later at the draw. The skinning runs
  twice: once with our palette (arena output copied to a host buffer), then palette, arena bytes, 8 KB of stack,
  arena pointer and registers are restored and the game skins normally. gx_render.c reads positions / normals
  from our copy for arrays inside that range during that racer's draw task (stream positions). Diagnostic
  switches SKINTEST / SKINLOG / KILLPAL / KILLMISS / RRRUN_DET removed.
- [confirmed, PC, SR_DETCLOCK=1] RAMHASH feature on vs off: 0 of 8800 steps differ; frame 8580 on/off differs only
  around Sonic; countdown close-up (7620, SR_RRRUN_SPEED=160) and race frame show one whole running Sonic, no
  board. [uncertain] not played by the user; Switch / Android, split screen untested.

## 2026-12-04 · Running Shoes sprint and boost (PC prototype)

- Matched side views showed the gloves and shoes separating during the run at racing speed. The game thread
  counted display-list recording as GP traffic and missed host HUD commands. Draw boundaries now use the
  stream the parser actually receives. The leg solver also mistook the forefoot for the ankle and folded the shoe.
- The run blends into a longer sprint from 110 to 165 km/h. The boost flag draws the arms in, lowers the hips
  and quickens the stride. Both gaits share their phase through transitions.
- [confirmed, offline PC] The Metal City route reached 155 km/h, boosted to 200 km/h, then took a ramp. The
  on/off RAM hashes matched at all 8800 steps. In synchronous GP captures, the eight sprint and boost frames
  differed only around Sonic and his board. Threaded captures also varied elsewhere in repeated feature-off
  runs, particularly during boost. [uncertain] Player feel and other platforms still need playtesting.

## 2026-12-04 · Running Shoes ground contact and boost timing

The sprint now holds the sole flat through mid-stance and tucks the recovering heel before knee drive. Boost shortens stance and reduces arm swing. [confirmed, offline PC] Synchronized side captures of the previous and revised stride reached boost at the same race step. The revised run matched the feature-off control across 8800 RAM hashes. Player feel awaits playtesting.

## 2026-12-04 · Running Shoes proportions from a measurement study (Claude)

- Codex built a private, local reference library of high-speed running animations (outside the repo, never
  committed). From its measurements: torso lean about 40 / 50 / 70 degrees (run / sprint / boost), lower hips with
  speed, sprint arms locked straight, back and out at shoulder height, boost hands above the shoulders, a bouncy run
  that flattens in the sprint, little chest twist at speed, and a foot path with a long, high trailing leg and a late
  knee drive (rr_run.c; original procedural code, no reference data).
- [confirmed, offline PC] Metal City route with the sprint and boost inputs: RAMHASH on vs off equal at all 8800
  steps; side captures at the 8 sprint / boost frames show no folded knees or shoes. [uncertain] Feel, other
  racers and other platforms not checked; the user has not played it.

## 2026-12-04 Â· Running Shoes: tuning page, gaits, race start, stick movement (Claude)

- User feedback on the first build: closer to Modern Sonic, but the arms, standing pose and idle were missing, the
  legs looked uneven standing, the board's trail still showed, and he moved forward on his own. Asked for "regular
  people and experienced animators" to be able to adjust it themselves.
- Every pose and movement number is now a named setting: F1 > Animation (sliders, live, Save) and
  saves/running-shoes.ini (reloaded while the game runs). Gaits: standing (hands by the sides, legs straight and
  level, breathing), walking swing, pumping run, then the arms-back pose from 100-145 km/h. Race start: a ready
  stance late in the countdown and a blast-off into the start run. Stick movement (offline, Sonic, on the ground):
  up = run, let go = coast to a stop, back = brake.
- [confirmed, offline PC] side captures of the countdown, start run, sprint and coasting; the F1 page renders.
  Render-only check with movement off: the new animation run matched the earlier runs at all 8800 steps.
  [uncertain] The board trail is not removed yet (not one of the six race-only draw tasks); the user has not played it.

## 2026-12-04 · Sonic's Shoes: master spec, roadmap, gear research, trail found (Claude)

- The user wrote the master specification for **Sonic's Shoes**: a real Sonic-only skating-type gear with
  Modern Sonic movement, a start-line boost, Boost Energy, inherited skate tricks, a built-in Super Sonic and
  the Blender Animation Studio. Saved word for word as docs/SONICS_SHOES_MASTER_SPEC.md. The status lives in
  docs/notes/sonics-shoes-roadmap.md.
- [confirmed, PC RAM dump at a race] Gear table type byte +0x04: skates are records 35–40 (models 70–75), bikes
  25–34. The selector has 54 entries keyed by model/flag index. Save flag indices 76–87 are free. Guest RAM
  0x81AB9A74–0x81C00000 (above the REL bss) is unused.
- [confirmed, PC captures] The board's glowing streak is the gear's exhaust trail. With Blue Star's two trail
  counts poked to 0, the streak is gone and nothing else in the frame changes. Sonic's Shoes' own record will
  carry count 0.

## 2026-12-04 - Sonic's Shoes Checkpoint 1 on Windows

- [confirmed, PC Metal City] The stock run-up used the gear activation line to enter the riding state. The Shoes
  enter the ground state when the countdown task signals GO. Scripted inputs kept Sonic's position fixed
  over the countdown. His ground speed rose with the stick held after GO.
- [confirmed, PC Metal City] Sonic kept running after the air meter was forced to zero. Blue Star matched
  the release reference across six captured frames and 2,832 sampled changes.
- Player Entry suppresses the Shoes' stock gear card and displays the Shoes panel. The custom icon,
  skating-type rendering, other tracks and the player's assessment remain open.

## 2026-12-04 - Sonic's Shoes native card and ready screen

- [confirmed, PC] Player Entry renders a 3D shoe picture from Sonic's model and uses the native gear-name
  lettering. Reduced picture fill from 80% to 60% to give the navigation and card edges more room. A Blue Star
  control and the Shoes highlight were captured at frame 3990. Confirming loaded PS76 and started the running
  preview. The second player's ready-screen half matched the stock control across four frames.
- [confirmed, PC] The unlocked-save run captured four standing angles and a 0–200–0 km/h pose sweep. The
  arms-back latch held through swings from 108 to 132 km/h and released below its filtered threshold.
- [confirmed, synthetic model] The picture renderer accepts a selection of mesh sets from a converted model.
  A package importer, online gear support and the skating-type rendering work remain open.

## 2026-12-04 - Sonic's Shoes Auto Accelerate brake control

- [confirmed, PC Metal City] Pulling the stick back stopped Sonic with Auto Accelerate on. The corrected build
  reads L and R from the game's held-button field and continued at 129 km/h on the same frame. Scripted L and
  R presses each slowed Sonic and releasing either resumed acceleration.

## 2026-12-04 - Sonic's Shoes Checkpoint 1 complete on Windows

- [confirmed, visual PC check] The native skate motion supplied joint offsets that separated pieces of the
  running model. Using bind-pose offsets and scales in the running rig restored the standing, running and
  airborne poses with the cloned skate gear type.
- [confirmed, PC Metal City] The start hook now takes the grounded transition without writing the lap counter.
  A released B tap launched at GO at 200 km/h and paid once. Lap 1 began at the first gate. Sonic kept running
  through a forced zero-energy event. Blue Star matched six screenshots and 843 complete gameplay samples.

## 2026-12-04 - Sonic's Shoes boost aura

- [confirmed, Windows visual check] Added original procedural blue and cyan arcs around the boosting racer.
  The side and chase views show the effect, and the next frames after boost show the ordinary run. The
  comparison with the Checkpoint 1 build matched 716 complete gameplay samples.

## 2026-12-04 - Sonic's Shoes skate tricks and landing

- [confirmed, Windows Metal City] The Shoes use the native skate rotation and body motion through trick jumps
  and landing. The running rig keeps its bind proportions. A rightward stick route visually showed the trick
  and matched the previous build across 841 sampled gameplay states. The neutral route showed rank C and
  +20 Air on landing, then returned to running. A flat A-button jump also returned to a run.

## 2026-12-04 - Sonic's Shoes finish-line crash

- [confirmed, Windows Metal City] Crossing the final gate on the Shoes could start the reverse motion-event
  scan with a missing table and invalid count. An unlocked-save route seeded the final lap and reproduced
  the same access violation as the player run. The guard treats an invalid table as having no events. Both
  the Shoes and Blue Star passed the accelerated finish route.

## 2026-12-04 - Sonic's Shoes neutral-stick and drift regressions

- [confirmed, Windows Metal City] Manual mode inherited enough forward acceleration to change position at
  a displayed 0 km/h. Clearing acceleration when the movement cap settles at zero held all three position
  coordinates fixed. The Shoes speed cap now yields during trigger steering and a native drift-dash request.
  Both scripted trigger turns kept moving, and straight-line braking still slowed Sonic.

## 2026-12-04 - Sonic's Shoes Player Entry picture

- [confirmed, visual PC check] The icon's single winding test clipped visible heel surfaces even though
  both shoe textures decoded. Taking the nearest surface for either winding restored those surfaces. A
  closer shoe stagger and aligned toes make the pair read at the stock skate cards' three-quarter angle.

## 2026-12-05 - Super Shadow colours

- [confirmed, Windows Player Entry and Metal City] The shoe uppers shared the texture swatch used by the fur. The generated model now uses bind-pose height to direct the shoe triangles to a charcoal swatch. Iris shading and the goggle lens material were updated independently.

- [confirmed, Windows Player Entry and Metal City] A visual follow-up restored the charcoal wrist panels and gave
  the muzzle its own apricot-cream swatch. The red cuff trim, gold rings and inner ears kept their colours. Normal
  Shadow and the disc and mod PD18 controls produced identical captures to the previous build.

## 2026-12-05 - Super Shadow flight

- Authored a steadier hover with fixed bind lengths, deliberate arm and skate placement, and speed-dependent flight. Boost eases the skates into a staggered pose and adds a gold aura and heel sparks.
- The pre-countdown flyover uses the native board animation. A direct switch to the skate motion archive crashed during race loading.
- A live Frontiers flight reference informed raised gloves and lowered toes at hover, an earlier arm sweep as acceleration starts, and a tighter leg tuck at speed.
- Pose round 3 (Claude, evening): limb directions are now written in the torso frame and turned with it, so arms and legs no longer sweep into the body as he leans. The body pose depends only on speed (full at 125 km/h) and acceleration; boost no longer moves the body. Silent Metal City side-camera run: the 130 km/h cruise, held boost at 331 km/h and post-boost frames show the same body [confirmed]. Normal Shadow and disc/mod PD18 Player Entry and intro PNGs match the previous build by SHA-256 [confirmed]. The slow-down back to hover was not captured (braking run went into a ramp trick) [uncertain].
- Sonic's Shoes (Claude, evening, user feedback): start stance gloves turned flat along the wrist axis with a 180 deg roll (palm down, fingers spread; rolls 0/90/180/270 compared in Player Entry; nodes 34-39 / 44-49 are hand shapes on the wrist, not finger joints) and set wider (start_hands 0.10, start_hands_out 0.22). Confirmed Player Entry shows the stance at a -30 deg turn (straight at the camera; tested -90/-60/-30/-10) instead of the jog. Countdown already held the stance from 4 to GO [confirmed, PC capture]. Boost attacks: logged the attacker entering state 21 / animation 34 for ~56 steps (200 -> 162 km/h); fn 81896E54 chooses that or a pass-through branch by attack entry +0x24; Shoes forced to pass through. PC route: no state 21, 200 km/h held, next ramp 10 steps sooner [confirmed]; the rival is hit in the shared tail [likely, from the code; not checked in RAM].

## 2026-12-05 - Sonic's Shoes gear-select stance (night)

- What was wrong: after confirming the Shoes in Player Entry, Sonic stood three-quarter on, kept the skating
  motion, and the camera looked up at him. [confirmed] Causes: the old fit aligned our pose to the game's
  animated skate-preview shoulders every frame (the three-quarter turn and the skate motion), and the card
  camera sits about 10.6 deg below his horizon with about 14 deg roll (measured from the GPU matrices).
- Fix: a dedicated static four-point stance built from the bind pose (no game animation is read), and only the root
  is turned to face the card camera measured from the position matrices sent while the preview draws
  (camera 12 deg above his horizon, no roll; head and skeleton not twisted). [confirmed, Windows renders front,
  side and elevated; frames 4080 and 4140 show the same pose]
- Palms: the earlier 180 deg glove roll showed the palm up (top-down renders put the thumb outside). No roll now
  in both the gear-select stance and the countdown stance. Only one of the six hand meshes (nodes 34-39 / 44-49)
  draws; the others carry the node hide flag 0x400000, and the game picks which one. [confirmed]
- Controls: Super Shadow, normal Shadow, disc and mod PD18 captures at 4231 and 4981 are identical to the last build.

## 2026-12-05 - Sonic's Shoes stance fitted to the user's picture; boost knockdown (late night)

- Gear-select stance rebuilt from landmarks measured in the user's reference picture (shoulders, elbows, wrists,
  hands, pelvis, knees, shoes, neck), fitted offline with the same IK seen through the card camera, side view held to
  a sprinter stance. [confirmed, Windows front/side/high renders] Found on the way: the leg IK read the hip position
  before the hip was placed that frame (stale value from the last frame); fixed.
- Boost attack: a rival stays knocked down (state 22) only while its attacker is in the stopping attack (state 21
  with target link +0xF3C) or its flag +0x8DA is set (check at 818C8918 in 818C8868); a pass-through attacker never
  enters state 21, so the rival recovered on the next frame. For a hit by the Shoes the knockdown is now held 56
  frames (the stopping attack's length). [confirmed, PC: state 22 held ~54 frames, then 5] Whether Super Sonic's own
  victims behave the same in vanilla was not checked.
- Blender posing copy for the user (ModKit export of PS00, rig of 71 joints, every major bone deforms the mesh,
  rest pose kept): outside the repo, never committed.

## 2026-12-05 - Blender-authored Sonic's Shoes start pose

- Replaced the fitted Player Entry stance and the Shoes' procedural countdown crouch with the user's one-keyframe pose. The converter verifies the native rig and writes authored corrections for 17 of 71 nodes, plus a visual root offset. The full-detail PS00 hierarchy matches the Blender reference. PS00M shares the hierarchy but has different bind matrices, so it uses the native fallback. [confirmed, model inspection]
- The confirmed card uses the saved Blender Layout orbit and separate card framing. The race uses the original grid transform. It reaches the held pose on countdown step 18 and finishes blending out 14 steps after GO. [confirmed, Windows Metal City]
- The C evaluator matches the converted Blender matrices within 0.00000152 per component, with the hidden gear node excluded. Nine Windows normal Shadow and disc/mod PD18 control captures match the earlier baselines byte for byte. The feature is unreleased. See the animation notes for conversion and verification.
- The Player Entry hook receives a byte offset into a table of 16-byte card entries. Decode the seat before matching its camera matrices. Two- and four-player ultrawide captures show all confirmed Shoes previews inside their own cards. The split-screen race verified the PS00M native fallback, and a separate solo replay verified a buffered boost at GO. [confirmed, Windows]

## 2026-12-05 - Native Super Shadow flight and private running bake

- Traced Super Sonic's flight queue to PPO clip 27. Super Shadow now samples the same motion with the native evaluator and retargets it to his own 71-node bind pose. A live Super Sonic trace confirmed half-frame playback steps. Shadow uses a ten-step visual blend in and out of the clip. [confirmed, Windows]
- Captured both characters from four angles and compared sampled racer animation state against the previous Windows build. The visual comparisons use the same camera offsets. Exact phase alignment across the captures remains unverified.
- The private Blender handoff bakes 24 consecutive Shoes samples at 60 Hz. The existing Player Entry and countdown pose stay in place while the user frames the run.

## 2026-12-06 - Approved Sonic's Shoes Player Entry run

- The offline test preview replays the 37 native full-speed samples. The saved Action exported byte-for-byte identically before and after the camera framing edit. Its orthographic card projection is separate from the clip. [confirmed, Blender 5.1.2 and Windows]
- Captured the loop at 4:3 and four confirmed cards in ultrawide Fit to Screen. The race still holds the separate crouch at step 18 and completes the transition back to gameplay at step 314. [confirmed, Windows]
- The test uses local preview files and includes the prior Super Shadow native-flight work. Live online and other platforms were outside this test.

## 2026-12-06 - Right-stick-only test camera

- Removed Y camera cycling and numeric view presets. Right-stick look keeps the native camera as its starting point. The race director controls the stage flyby and racer intros before the countdown.
- Pressed Y and held right stick during the Night Chase flyby in a silent offline Windows replay. The original flyby remained visible. Camera trace then recorded right-stick look during the countdown and race, followed by its return toward the native view. Metal City also reached the authored Shoes hold and GO. [confirmed, Windows]

## 2026-12-06 - Sonic's Shoes skate states and local boost aura

- The running override now preserves the native skate pose on grind rails and automatic trails. Automatic trails share the spin flag and state check used by auto-spin input. The pose keeps native joint translation, rotation and scale, with the separate gear node hidden. The countdown pose still takes priority. [confirmed, source inspection]
- The optional local Windows boost aura loads its triangles and embedded base colour and emission from a self-contained GLB. Captured the supplied model in a Metal City launch boost after confirming the Shoes. The asset stays in the private offline test folder. [confirmed, Windows]

## 2026-12-06 - Chaos Emerald starting rings

- Set the starting fuel for offline Chaos Emerald riders in the native stat constructor. The replay header records the new rule to preserve earlier recordings. Super Shadow entered Metal City's countdown with 50 rings in both Balanced and Limit Break. The synthetic test also covers Super Sonic, non-Emerald gear, and the original 30-ring rule. [confirmed, Windows]

## 2026-12-06 - Super Shadow skate timing and Limit Break checks

- The skate renderer now scales by the board clip's duration from the racer's active bank. Black Shadow used state 25 at 119–129 km/h in the Windows Metal City test. The control and fix matched the entire racer state at four sampled frames. [confirmed, Windows]
- Super Shadow and Super Sonic both pass the same Limit Break tests for speed, drift, boost, cost, and tier thresholds. Super Shadow also reached the Lv. 5 boost target of 330 km/h in the Metal City test. [confirmed, Windows]

## 2026-12-06 - Flying boost knockdown

- With flight enabled, Super Shadow used the skate knockdown reaction on two Metal City CPU riders while passing through on boost. The same recorded inputs with flight disabled retained the stopping attack. The test uses the supplied Blender stance for Player Entry. [confirmed, Windows]

## 2026-12-06 - Super Shadow skate blend

- Bridged abrupt changes in the native skate clip with a short local-pose blend. The Windows Metal City ramp requested clips 73, 11, 73, and 13 on both normal Shadow's skate gear and Chaos Emerald. The candidate and previous flight replay matched all 503 shared gameplay trace entries. [confirmed, Windows]

## 2026-12-06 - Supplied boost-aura tuning

- Lowered brightness and opacity on both supplied boost shells. Added a counter-travelling wave and stronger tail motion. Metal City captures at the user's Fit settings show the effect on Super Shadow, Super Sonic, and Sonic's Shoes. [confirmed, Windows]

## 2026-12-07 - v0.13.0 · Shoes and Shadow release

- Release commit da237db (codex/super-shadow 7e7aac4 plus origin/main; the Lv. 2 spin roll left out). Disc-derived sidecars are no longer needed: Super Shadow samples his 87 skate motions from the player's disc into memory, and the Shoes preview binds the authored deltas to the disc's PS00 skeleton (6b7a65b). Windows fresh runs matched the reference captures byte for byte [confirmed, PC]. Seven targets built; cold Sandbox PC and PC-assisted Android passed on both paths [confirmed]. Physical Switch, Switch 2 and Android gameplay not run [uncertain]. Drift pose only while L or R is held (7e7aac4, PC A/B captures, user confirmed). Credits: brianuuuSonic's Unleashed Drift (README).

## 2026-12-07 - v0.13.5 · Shoes and Shadow Everywhere

- Problem: the v0.13.0 no-PC Android zips had no Sonic's Shoes and were pulled. The phone bundle lacked config moves.txt + imm.txt, so the gear table was never moved ("Sonic's Shoes not added") [confirmed by S23 log before/after]. Release-signed no-PC APKs also used a generated R+ icon.
- Problem: the Shoes GLB card, supplied auras, RGBA texture upload, User Shoes mod detection and JPEG decoding (the aura's glow layer) were behind `#ifdef _WIN32`; consoles and phones drew the cut-out racer shoes and the built-in glow. No setup copied the drift/aura/card files off PC [confirmed: OLED log "aura ... not loaded" before, "supplied blue boost aura loaded" after].
- Fix (main f85d2b5, 7e8d35e, 2fbcdcc): guards removed; setup.ps1 copies the extras to the SD card and the PC-assisted phone; package_poc.py --extras packs them into the no-PC APK, which copies them next to the saves (keeps a player-replaced file).
- Tested on OLED handheld, S23 (both apps), cold Sandbox PC + PC-assisted Android. Switch 2 hardware and 32-bit gameplay unverified [uncertain]. Texture packs can turn Super Shadow's fur black (OLED, two packs) [confirmed].

## 2026-12-09 • Shadow's Shoes development

[confirmed] The relocated gear table accepted a second shoes record. A Windows script selected gear 42 for Shadow, displayed its own gear card, loaded the optional baked animation, and reached Metal City and an active boost. The private bake combines an 183-track SA2-inspired source with modern Blender actions on the native skate skeleton. Device and multiplayer coverage remain open.

The local Air Shoes import shares the textured shoe bodies, cuff rings and sock shells between the icon and posed footwear, with jet origins from the supplied rig. The confirmed card uses the race’s skating clip at the stock skate view angle. Native boost hit reactions remain active when the gear uses the pass-through branch.

[confirmed] Player Entry now draws the Air Shoes after the native body using the live camera. Nine Windows captures completed and the QA runner closed its game instance.

[confirmed] Shared source shoe triangles cross the bind centerline, so partition by the authored foot groups. The final two ankle palettes agreed with view × animated world × inverse bind to 1.2e-7. The projective Player Entry offset only reached native draws until the two Air Shoe draws joined the same per-seat adjustment. Windows 180-picture ultrawide captures verified the corrected attachment. Fullscreen freeze report remains separate.

## 2026-12-10 • Custom Music (branch claude/custom-music, from claude/sonic-shoes-anim)

- Goal: the launcher's Custom Music page as the approved mockup, the same choices in the game, and a way to add songs
  without a PC. The first music branch (2026-11-20, old base) was ported as fresh code, not merged.
- Game: 16 stage categories plus Title screen, Main menu, Results. The menu song files were found with `SR_DVDLOG=1`
  on a scripted PC route: S24 title, S20 main menu (it keeps playing through character select, so that is not its own
  category), S30 after the finish line, S32 a short race jingle. Shuffle off now has an explicit `play` song.
  Chances shown are the real long-run shares of the no-repeat shuffle, w(T-w) / sum. Custom music is off when
  `SR_NET` or `SR_REPLAY` is set.
- Launcher page drawn by hand (launcher.cpp `page_music`); songs converted on a background thread with the game's
  converter built into the launcher; listen button (waveOut). In-game page in the new panel (`tab_music`). Android:
  `MusicActivity` with the system file picker, opened from the in-game page and the No-PC start screen. Other devices:
  the game makes `mods/My Music/music/<category>/` folders.
- Guard: `dr_flac.h` (public domain, 550 KB) is over the 512 KB limit; the guard now lets exactly that file through by
  hash, for the size rule only (the user allowed the decoder on 2026-11-20 by a 1 MB limit on the old branch).
- Tested on PC by script [confirmed]: launcher page drawn, four songs (OGG, FLAC, MP3, WAV) added through the page's
  add code and converted, menu songs added to three menus; 100,000 simulated races in the launcher and 100,000 picks
  in the game match the shown chances within 0.6 points with 0 repeats; a scripted game run read the chosen files at
  the title, the main menu and Metal City, and its recorded sound (`SR_WAVOUT`) holds the test songs' tones at those
  points; with `vol_music=0` the title song is silent; in-game page captured (list and one stage, a step saved to
  music.ini); two copies over localhost, host with songs in four categories and joiner with none: 8,400 checksums
  equal into the race, no `[music]` picks; Android arm64 app builds with the new screen.
- Later the same day [confirmed]: a full scripted race picked and read the Results song at the finish (S30 starts
  about two seconds after the finish line, plays through the rank and the save message, about 14 s in that route,
  then the next race's song starts; S32 is the final-lap jingle). Linux build in WSL: the game made the 19 folders and
  `How to add songs.txt`, converted an OGG the first time it was picked and read it at the title screen. Switch,
  Switch 2 (built only: no Switch 2 hardware test for this release, user 2026-12-10), Android arm64 and armeabi-v7a
  all compile and link from f75b8f9; the Shoes branch's newest commits were merged afterwards (fa35e5c, PC rebuilt).
- Not tested [uncertain]: dropping files on the window and the Add songs dialog (the add code itself
  ran through a test switch), preview sound (decode ran, playback was muted in tests), anything on a phone or a
  console, Linux, songs with non-ASCII names copied by hand.
## 2026-12-10 - v0.13.6 · Online delay fix and v0.13.7 · Direct links and Leaderboards

- Problem: EU players far from the US relay raced at ~45 fps; the automatic input delay covered one way, not the round trip [confirmed, PC netem 197 ms: 8 frames gave 49 fps]. Fix: delay = full round trip (host side). Released as v0.13.6 (tag f20bbf7).
- Direct links: the relay tells room members each other's address (PEERS), the games punch UDP holes and switch to the direct path; any 1 s silence falls back to the relay. Windows tests: direct 5,501 of 5,505 packets direct, blocked path and a cut at 45 s both kept checksums equal [confirmed PC only].
- Time Attack upload: time_trial.c reads the race clock 0x81A16E40 at each laps-done step (racer +0x102B; the clock keeps running after the line), track byte 0x81A16CAB; run_upload.c links with a website code and posts runs (WinHTTP / curl). Tested end to end on Windows against dev_server.mjs (3'25"21 Metal City run, rank 1). Linux compile only.
- v0.13.6 setup zips had missed the maintainer's five asset files (Shoes GLB, drift, two auras, card pose); v0.13.7 zips carry them again (staging script .local only).
- v0.13.7 tag on 705bc3e (branch claude/v0.13.7), merged into main. Live relay updated to v0.13.7. No-PC code 21.

## 2026-12-10 - Leaderboard server and page, handmade logo, Discord links

- New: Time Attack leaderboard server (`server/race-room/boards.js`, `run_rules.js`, Durable Object `Boards`, routes `/lb/*`): link a game with a short code, run uploads, personal bests and ranks per track and ruleset, character / gear-type filters, two privacy opt-ins (off by default), delete my data, Game Dev tools, throttled Discord personal-best queue. Tested with `node test_boards.mjs` and a full sign-up, link, upload, board, delete flow on local workerd [confirmed]; deployed and live routes checked [confirmed]; no real player upload or Discord post seen yet [uncertain].
- Found by the game-side test: the board rounded hundredths (3:25.22) while the game's clock cuts them off (3'25"21). Fix 9efe2a6: `formatTime` uses floor [confirmed by test].
- `leaderboards.html` on gh-pages: boards, rider pages, link box, privacy switches. Two reports checked on the live page: a "Sign in again" box (came from a stale local test sign-in; an expired sign-in is now forgotten quietly) and "6 riders" (was "0 riders" in a slashed-zero font; the count is hidden without times) [confirmed].
- Handmade Riders Rebuilt logo in the launcher sidebar, launcher icon and release banner (714e280; launcher captures) and Discord links in README, launcher About and F1 About (2950404; the F1 line was syntax-checked only). `.github/workflows/discord-release.yml` announces published releases (first real post: v0.13.7).
- Unproven: phones and consoles cannot upload yet; gear names are not shown on the page; runs are trust-based until replay checks exist.

## 2026-12-10 (evening): v0.14.0 release branch

- `claude/release-shadow` = the Shoes / Super Shadow / new menu work + Custom Music + main (v0.13.7) + desync page
  reports + online CPU racers + the Android frame-pacer fix. NET_COMPAT 22. Leaderboards became a page of the new menu.
- Tested (PC, scripted, merged code): 2-copy online race with both Shoes and CPU racers, 6,600 checksums equal;
  `tools/test_online_room.py` 4P LAN, 3P LAN and 4P relay, 5,400 matching records each; forced desync reported with
  page hashes; offline Shoes race 60 fps. All platform builds compile. OLED boot of the release build: 60 fps.
- Found on the way: a mouse click on the menu's "< Back" crashed (page name read after leaving the page); the menu
  listened to port 1's controller only (with two controllers the held one can be port 2); a boost through a rival at
  Lv. 2+ used an attack entry that threw the rival forward instead of stopping it; the skate gear's wheel sounds come
  through a second sound API (8008D78C, id AE010400).
- Not tested: Switch 2 hardware, races on consoles or phones with the release build.

## 2026-12-10 (night): v0.14.1, custom song stops after one pass

- Report (Discord): custom music stops when a race is longer than about 3 laps. Reproduced on PC with a 12 s song and `SR_DVDLOG=1`: after the first pass the game read sector 0 (0x800 bytes), then 0xE800 bytes, then nothing [confirmed].
- Cause: the game's ADX player restarts a loop at the disc sector that holds the loop's first frame and takes the sector's first byte as that frame. The game's own `S1.ADX` has its loop start at byte 0xB9800 (a sector); converted songs looped from byte 0x334 [confirmed by the fix].
- Fix (music_convert.c): silence in front (at most 0.34 s) so the loop start is on a sector; copies named `.v2.adx`, old copies removed (music.c, launcher.cpp). Tested on PC: reads restart at +0x1000 every 12 s for the whole race, no second pick. Not checked by ear; no device test.
- Same report, not looked at: CPU racers stuck at one spot (Shadow in Sand Ruins, offline).

## 2026-12-11: Mali phones at 15-25 fps (#56, #57): safe mode split, merged draws, low resolutions (branch claude/mali-perf)

- Problem: since the #42 fix every ARM Mali phone runs with five fast paths off; reporters see 15-25 fps.
- Measured on the S23 Ultra (Adreno 740; perf test, 1x, 4:3): only "specialized shaders off" costs GPU time
  (14.7 -> 17.5 ms per frame); dual-source blending off and push descriptors off cost nothing [confirmed, S23].
- Changes (render_vk.c, settings, menu): safe mode is five separate switches (`SR_VK_SAFE=<list>`); on Mali the
  game tries the fast paths by itself and keeps only a path that crashed off (state in `vk_fast_mode.txt`);
  consecutive same-state draws go out as one (GPU 15.2 -> 10.6 ms, 54 -> 60 fps on the S23, picture identical);
  resolutions 0.75x and 0.5x, chosen once on weak chips. Details: docs/notes/android.md "Weak phones".
- Tested: S23 only, PC-assisted app; simulated crash for the self-test. PC and Android builds compile.
- Not tested: any Mali or PowerVR phone, the No-PC apps, 32-bit, Switch 2 (shares render_vk.c), online
  (renderer-only change, no game state touched; no two-copy run was made).
- Same day, later: Arm's Mali Offline Compiler run on all shaders (local results only) and a web check of how
  Dolphin, PPSSPP, Azahar, DuckStation, ANGLE and Skia handle Mali. From it, in render_vk.c: viewport + scissor
  sent again after every pipeline bind on Mali (Arm erratum 3809538, drivers before r44p1; `SR_VK_REDYN`), depth
  write off when the compare is NEVER (PPSSPP: driver crash), pipeline cache header checked before loading, and
  without push descriptors one descriptor set per texture combination of the frame (`SR_VK_NOSETCACHE=1` = before).
  [confirmed] S23, push descriptors and dual-source forced off: picture identical, 60 fps, GPU 10.6 ms; the set
  cache halves the sets made (about 55 -> 39 per frame in the race), no measurable time gain on the S23.
  [uncertain] whether any of the three guards changes anything on a real Mali: none was tested there.

## 2026-12-11 · v0.14.2 prep: half the online delay, Switch installer mod list

- **Online delay between continents** [confirmed on PC]: the host sent a frame only once every guest's input for it was in (netplay.c `input_ready`), so each guest paid a full round trip and the automatic delay was sized for it (capped at 15). Fix: PROTO 7 / NET_COMPAT 23, inputs per player, sent at once and forwarded at once; delay = one leg (2P) or two legs (3-4P) + jitter + 1, cap 20. PC relay + netem: 2P 214 ms ping 8 frames (was 14), 60 fps; 2P 412 ms 14 frames 59.9 fps (old code would need 26, over the cap); 3P 216 ms 16 frames; 4P no delay; every run 3,000 matching records. Unproven: real internet, consoles, phones, direct links (tests used an older relay without them), the 3-4P guest-left path with the new forwarding.
- **Switch installer mod list** [confirmed on PC]: section 5 lists the mods / texture packs on the PC and on the SD card with sizes; unticked ones go to setup.ps1 `-SkipMods` (removed from the card, robocopy /XD), remembered in last_install.txt. Picture checked with a fake card; the setup block checked against a fake card (removal, skip, bad names refused). Not run: a full Switch install.
- Launcher `--prepare` (RecompLauncher Easy Setup) passed `setupsetup.ps1` (missing backslash escape since 2026-12-01); fixed, not re-run.

## 2026-12-11 (evening) · v0.14.2: Switch fixes with the user on two consoles (claude/release-0142 65b8925)

- **Shoes full model in multiplayer** [confirmed]: with 2+ players the game loads the "M" models (PS76M / PD77M), whose skeleton signature differs (91BC64C2 vs 1D2D669A), so rr_anim.c refused the Shoes sidecars silently. shoes_gear.c `shoes_path` now drops the M. Changes game memory: NET_COMPAT 24. PC online 4,400 checksums equal; user on two Switches online: correct in the race. PC 3P/4P LAN (all four on Shoes too): 5,400 matching records each, 60 fps.
- **Disc reads take turns** [confirmed on V2]: the DI timer thread and the game thread shared one FILE, giving "[skates] Could not load PD70 skeleton" (Shadow's Shoes without animations offline). disc.c mutex + rr_anim.c `shadow_skates_prepare` retries. User: 3 of 3 starts correct on the V2.
- **Online picture skipping** (gx_render.c `g_drop`, host side only; `SR_NETDROP=0` off, `SR_NETDROP_LOG=1`): PC with SR_GPSLOW=10 on one copy: the fast copy 20-30 -> 57-60 fps, 5,400 checksums equal. 4P with one seat 10x slow: in sync, but the others still 28-31 fps (cap of 2 skipped pictures in a row too low) [uncertain how it behaves on Switch].
- **Custom music off while the online lobby is open** (music.c, `online_lobby_visible()`): OLED with music packs vs another Switch desynced at frame 23 (block 23). PC 2P LAN with a song on the host only: unfixed differs at frame 23, fixed 3,000 equal [confirmed].
- Auto Accelerate on by default (new key `shoes_auto_accel2`), not tested. Auto spin (#54): lets go of the stick on Start; latch through spin parts whose flag drops after one frame (Green Cave: enter 7510, leave 7785 on PC). Pause test with the Start fix, Sand Ruins / White Cave / Babylon Garden: not run.
- settings.h: three mali-perf fields had been inserted mid-struct, shifting every positional default (32x MSAA, no 3D picture on a fresh install). Moved to the end. Same bug in `claude/mali-perf`, `claude/nopc-mali-perf` and the test zips built from them.
- Open: online Player Entry still shows stand-in cards for both Shoes; stage voting must be Free Race only; no chat in LAN rooms; #51; Shadow's Shoes Lv. 4/5 in split screen; #88 start-line dips. Handoff: `.local/handoff-log/2026-12-11-claude-v0142-switch-fixes.md` (local).

## 2026-12-11 (night) · v0.14.2: six more fixes (#85, #86, #60, #55, #58, #59)

- **#59 CPU driving a Shoes racer left the course** [confirmed PC]: not our steering code (an A/B with the Shoes pace code gated on racer +0xBC gave identical frames). Darkness on the same inputs drove normally, the Shoes went onto the grass even with no stick: a per-gear word list at 81A86DD4 (read at 81816D8C) holds only the game's gears and the Shoes' ids read past it. patches.txt maps the Shoes to their cloned skate gear there (`shoes_side_gear`). CPU-driven Sonic's and Shadow's Shoes now race on the track (6th, 152 km/h; 5th, ramp trick). Other gear-indexed reads were listed but not all checked.
- **#58 Darkness skates invisible after Shadow's Shoes** [confirmed PC]: rr_anim.c `air_shoe_show` (hide the stock shoe meshes under the Air Shoes) could stay set; Darkness uses the same skate model and object. The hide now also needs the racer to be on Shadow's Shoes. Gear switched mid-race 2A -> 23: old build no skates, new build skates drawn.
- **#55 ring settings** [confirmed PC, HUD captures]: the paused 2026-12-10 patch applied (fields moved to the end of Settings: the positional-defaults trap again); 999 off caps at 100, Lv. 4/5 off stays Lv. 3 at 195 rings, Keep gear level holds Lv. 5 at 0 rings. Prize rings (prize_rings.c): Shop total found at save +0x6E8 (memory card search for the results number 7821, then a poke shown on the results screen); +200 for 1st on a finish (7821 -> 8021 on the results screen). The finish is racer +0xBC going 0 -> 1. Not built: the Grand Prix bonus (World Grand Prix cannot yet be told from Free Race in memory; SR_MODELOG values are identical).
- **#60 custom song after capsule / final lap**: music.c keeps the stage's pick while the race clock runs (81A16E40). Implemented; normal picks unchanged on PC, but the restart case was NOT reproduced (pause does not restart the stage stream; a poked lap crossing did not either) [uncertain].
- **#86 first pressed controller is player 1** (input_sdl.c `first_press_is_player1`, SR_PADORDER=0 off): compiles; NOT tested (needs two real controllers).
- **#85** launcher lists: the mouse wheel stops at the ends, controller / arrow keys wrap (ImGui nav wrapping). Picture check: wheel at the bottom no longer jumps to the top; controller wrap not tested.

## 2026-12-11 (late night) · v0.14.2: track voting only in Free Race, 100-ring capsules room rule

- **Voting only in Free Race** (user request) [confirmed PC menu routes, likely online]: the Normal Race menu's work
  (menu task +0x10) byte +0x0E holds the race kind picked on the way to Track Select: 0 Free Race, 1 Time Attack,
  2 World Grand Prix, 3 Tag Mode, 4 Survival (+0x0D and +0x3C follow it for Normal Race). Found by dumping the menu
  work at each screen on five scripted routes (GAME_TOP_MODE is 1 in all of them). World Grand Prix never shows
  Track Select and Time Attack is 1P only, so online the vote was only reachable in Free Race, Tag and Survival.
  netplay.c vote_frame opens the vote only when +0x0E is 0. 2P LAN test: the vote still opens in Free Race. Not
  tested: an online Tag or Survival route (no vote expected; the host's controller picks).
  Script lesson: SR_INPUT events must be in frame order (shad6.ps1 now sorts them); out-of-order events were ignored.
- **100-ring capsules room rule** (user request; online version 25): lobby checkbox next to CPU racers, setting
  `online_ring_capsules` (default on), WELCOME byte 6 bit 64 (set = off), recording flag 65536 (set = off).
  patches.txt 81880458 (capsule update, before the state byte read) calls game_levels.c capsule_check: a capsule
  with item type 12 (u16 at task +0x1A; the gold one, work +0x50 = 0x11) in state 3 goes to state 0, the game's own
  path for a taken gold capsule (object +0x88 bit 8, then state 1 and the object freed). Only state 3: state 2 is the
  first update that makes the object. PC: Metal City has one type-12 capsule; with the rule off it is state 1 with
  no object at frame 6000, with it on state 3 [confirmed]; 2P LAN with the rule off: 6,000 matching records on both
  peers, both log "100-ring capsules off" [confirmed]. Not tested: a host-only choice reaching a joiner (both copies
  had the test variable; same WELCOME path as CPU racers), the checkbox on screen, the capsule seen in a capture.

## 2026-12-11 (late night) · v0.14.2 b3ebb12 on OLED and S23

- Builds from claude/release-0142 b3ebb12: Switch NROs (offline sha 7b402cde..., online cc8569b9...), Android
  PC-assisted arm64 (e1779041...). OLED: both NROs installed and read back equal; rollbacks
  `sonicriders.hotfix-4cbe73f.nro` and `sonicriders-online.nro.before-v0142-b3ebb12`; sonic-shoes-card.glb copied
  to both folders. S23 PC-assisted app updated in place (readback equal), rollback APK in the worktree
  build/old/phone-backup (v0.14.1 0f2bb35); its env.txt held an old test relay line (SR_RELAY=10.0.0.32:17791, the
  reason it said "the online server is not answering"), now emptied (backup env.txt.before-relay-cleanup-20261211).
- OLED offline (handheld, CPU 1785 / GPU 614 / MEM 2133): boots 60 fps, Game rules page shows the new #55 rows with
  the right defaults, Sonic's Shoes card 3D shoe, Metal City race on the Shoes 60 fps, log clean [confirmed]. Race
  left before the finish (the user's save untouched).
- OLED host vs S23 joiner, home network, 2P (OLED handheld, same clocks): host's "100-ring capsules" off reached the
  S23, whose own setting was on (both logs: "100-ring capsules off") [confirmed]; the vote opened twice in Free Race
  and not at Tag Mode's Track Select [confirmed]; a Metal City race, 15,000 checksums equal on both, session ended
  cleanly [confirmed]. OLED showed 30 fps for a moment at the start line, 60 in the race; game-code hitches of
  100-181 ms at race load. Not checked: the gold capsule's spot by eye, a finish with prize rings, #86 with two pads.

## 2026-12-11 (night) · v0.14.2 released

- Last changes before the tag: Running Shoes camera width (own setting, 120% default) [confirmed by PC captures at
  100/120/130%]; handmade logo on the start-up tip and the menu title (embedded with .incbin) [confirmed, PC capture];
  Auto spin also in the automatic-path state with the spin flag at 3 (Sand Ruins' arrow shot; the user's recording
  showed state 0 flag 3 for the whole crossbow part) [confirmed: Sand Ruins captures 69 vs 24 rings; tracks 1, 4, 6:
  no new sections at the race start]; long menu labels cut with "..." and slid while selected (the Chaos Emerald row
  overlapped "On" on the Switch) [likely: PC test build with a narrowed row]; 3-4 views + CPU racers track fix from the
  eight-player session (NET_COMPAT 26).
- The cold Sandbox test failed first: setup builds in a separate folder (tools/build_workdir.py INPUTS) that did not
  copy launcher/logo.png, so logo_embed.c could not compile on every setup platform [confirmed]. Fixed by adding the
  file to INPUTS; PC and Android cold installs then passed [confirmed].
- No-PC apps: built with a local VERSION file ("v0.14.2 (hash)"); without it they reported "v0.14.1-55-...-dirty",
  which the update check would have read as older than v0.14.2 [confirmed in the phone log].
- Released: tag v0.14.2 at 6827211, seven zips (digests equal), Discord workflow OK, v0.14.1 page newer-version line,
  both guides republished. Not tested: an online race on the final build, Mali phones, Switch 2 hardware.

## 2026-12-12: v0.14.3 and v0.14.4 (Shoes card online)

- v0.14.3 made the Shoes card show online by writing its posed matrices into game memory. A real room (PC host, a
  Steam Deck-like guest) desynced at the Shoes pick: the game derives its queued matrices, draw temporaries and
  skinned vertices from those, and different maths per device gives different memory [confirmed: PC vs a Linux
  install in WSL reproduced it at frame 2223, page 80B1E000].
- Fix (v0.14.4): the card pose is render-only like the race (rr_anim_menu_draw at 81941434/8194144C swaps the
  matrices on the way to the GPU, CPU skinning twice, hands restored after the draw); the game's draw-state cache
  801D2B30-801D2E10 is left out of the checksums. PC vs Linux, both Shoes: all checks equal [confirmed].
  SR_CARD_WRITE=1 (offline tests) brings back the old memory write for comparison.
- Faster updates: gcrecomp writes funcs.h/table.c only when their text changed, and funcs.h is an order-only input
  of the runtime (no runtime file includes it) [confirmed: Linux update 51 s, user PC 44 s on the test PC].
- Open [uncertain]: a guest without shadow-air-shoes.glb still desyncs with Shadow's Shoes (first in
  801D2B30-801D2C88, now ignored; then in block 2). Only matters if a player deletes the file.

## 2026-12-12 · Wrong-way fall off, Infinite air / rings cheats (#94, #95, #96; branch claude/race-cheats)

- Found the wrong-way fall by a scripted PC Metal City race (hard drift turn after GO, the whole racer struct
  sampled): racer +0xFEC counts steps while +0xBA8 bit 0x10000000 (facing against the course) is set; at 300
  (5 s) fn 81810A20 sets state 3, whose handler respawns the racer with rings lost [confirmed]. The 1P HUD draws the
  turn-around sign and requests sound A9010F00 from the same bit (818232C4 block) [confirmed]. Details:
  docs/notes/game-addresses.md "Wrong way".
- "No wrong-way fall" (Game rules, on by default, offline; user decision): the count is held under 300 and the
  sign + sound are skipped. PC: timer stopped at 299, no state 3, no sign in captures, no A9010F00 request
  [confirmed]. With it off the run is RAMHASH-identical to the unchanged build for 6,700 steps, fall included.
- Cheats "Infinite air" and "Infinite rings" (F1 > Cheats, off, offline: not with the deterministic clock, so never
  online / recordings): cheats.c at the end of the fuel step (81816108). PC: Sonic (board) 999 rings, Lv. 5, full
  air; Shadow on the Chaos Emerald Super at Lv. 5 with 999 rings [confirmed in captures and RAM samples].
  Untested: Sonic's Shoes, the empty-air run state, split screen (the 2P HUD has its own sign test at 81821628,
  not captured), Switch / Android. Ring-gear fuel flickers 999/1000 rings within a step (HUD capped) [likely harmless].

## 2026-12-14 Running Shoes in one place (branch claude/running-shoes-unify, not merged)

- Why: the user wants more characters to get Running Shoes; Sonic's and Shadow's were two separate code paths, loose
  files in the game folder, rows spread over Game rules and Picture, and no on/off switch.
- Now: one table (`runtime/src/running_shoes.c`: character, folder, gear name, card text, style), gears made in a
  loop from it (`shoes_gear.c`), files in `running-shoes/<Character>/` (mods may bring the same layout; the old loose
  names still load), one setting `running_shoes` (default on, from the next start, forced on online), one F1 page
  "Running Shoes" and one PC launcher section. Notes: docs/notes/running-shoes.md.
- Tested on PC, scripted Metal City, game AI drives player 1 [confirmed]: Sonic on Sonic's Shoes (old file names) and
  Shadow on Shadow's Shoes (new folder) each RAMHASH-equal to main 46ff3ae for 7,000 steps, same end pictures;
  switch off vs on (board race): the only RAM differences at step 6000 are the two added gear records, their gear-list
  entries and owned flags; 2-player LAN room with the joiner's switch off: "Running Shoes on (online room)", 5,400
  matching records; F1 page and launcher section captured once.
- Not tested: Switch / Android builds and devices, setup.ps1 copying the folder to an SD card or phone (parse check
  only), a third character (needs a third card slot in shoes_gear.c), Sandbox.
## 2026-12-12/13: PC remaster and neon-night picture options (branch claude/visual-pack, not merged)

- Research first (all video options of modern games and other recomps; published as a private report page), then
  twelve PC-only, draw-only picture options built one at a time: distant textures (mipmaps + anisotropic), contact
  shading (AO from depth), speed blur, sun rays, sun shadows, sun position, remaster light (ACES), distance haze, far
  blur, wet streets (SSR), neon night (dark tracks only by default), lens. Details: docs/notes/remaster-look.md.
- Found on the way: game textures had no mipmaps at all (distant surfaces shimmered) [confirmed]; every stage seen has
  its sun almost straight overhead (~9,300 units up in eye space), which limits sun rays [confirmed]; Metal City's
  backgrounds are only ~200-300 units away, so haze/blur distances were rescaled [confirmed by a distance view];
  without a far light the reflection pass first treated ceilings as floors (wrong up vector), fixed [confirmed].
- Tested [confirmed]: scripted races (AI driving player 1 from now on, user rule) on Metal City, Sand Ruins, tracks
  02 and 09: RAMHASH equal with options off and on; captures for each option; user settings 3x + MSAA 4x: 222 pictures/s
  all off vs 141/s all on (about 2.6 ms) on the test PC; Picture page pictures at five scroll positions.
- Not tested [uncertain]: hands-on play, split screen, Linux, weak GPUs; not ported to Switch/Android.
- Later the same night (user report: Sharpen and Smooth lighting barely visible) [confirmed by captures]: AMD's RCAS caps its strength (edge energy 11.9 off, 21.3 at its max); now 50-100% adds a second RCAS pass (31.1 at 100%), chosen over two unsharp-mask variants in a Python comparison. Smooth (per pixel) changed only 3,000-5,000 pixels (faithful GX lighting); a new Modern mode adds sun shine and rim light on racers only, via a GX_XR_RACER tag around rr_anim_draw (per-vertex matrix detection found nothing: each part is drawn with one matrix).
- Second night [confirmed by captures on all 16 tracks]: ray-traced light bounce (screen-space GI), rain, light streaks, auto exposure, reworked remaster light (bounded inverse tonemap, Gran Turismo curve, local contrast) from a study of the user's installed games (Sonic Frontiers mod settings, Warframe GTAO/contact shadows, Star Rail bloom) and engine talks; 4-level bloom; SSR environment fallback. Night group (neon, wet, rain) now keyed on the race's brightest racer ambient: sky brightness was fooled by tunnel ends and Metal City's tunnels dim the ambient to 0.17-0.20; night city max ~0.20, dark forest track (04) ~0.19, all others >= 0.28. Not done [uncertain]: hardware ray tracing (needs the scene rebuilt for Vulkan RT), TAA/DLSS (needs motion vectors).

## 2026-12-13 · PC temporal reconstruction and ray tracing (unreleased)

- [confirmed] The PC build compiles after moving the frame declarations. Retaining a previous frame lets the renderer match motion at normal pacing. Depth-writing draws and quicker rejection of old colours reduced trails in Night City. Native TAA, GL temporal upscaling, NGX DLSS and FidelityFX FSR 3.1.6 produced distinct captures on an RTX 3060.
- [confirmed] Win32 opaque memory handles gave black pictures despite successful submissions. KMT memory with Win32 semaphores passed a colour probe and the race tests. Filtering out every blended draw also removed real shadow casters. Collecting depth writers restored both Vulkan ray effects. Shorter contact rays and less darkening of bright signs preserved neon detail.
- [confirmed] Night City with DLSS, both hardware effects and night lighting matched 8,420 offline RAMHASH steps against native 3x. [Capture measurements and setup](notes/remaster-look.md).
- [uncertain] Fast motion can still soften details. Split screen, online rooms, interpolated frame rates, other GPUs and Linux need separate checks.

## 2026-12-13 — PC race performance and reflection quality

- [confirmed] Night Chase reproduced a 47.5 FPS sample on ultrawide. Sharing scene buffers and reducing the cost of ray queries, reflections and light bounce raised the lowest of seven displayed rate samples to 71.7 at the same settings. The new Balanced 60 FPS option and both builds matched 8,130 shared memory checks.
- [confirmed] Enlarged road crops showed fewer isolated dots after filtering the wet reflection. Reduced blur preserved more detail on distant signs. Bloom now responds across the slider with Neon active. The comparison tool handles joined log messages and requires every RAM block.
- [uncertain] Full-screen pacing and other GPUs need testing. The [minimised tests](notes/remaster-look.md) still showed occasional hitches and screen-space reflections still lose hidden surfaces.

## 2026-12-13 — Windows frame pacing

- [confirmed] Time Attack uploads can put offline play on the fixed clock. A sleeping game thread could wait for a poll after a retrace became due, and that sleep appeared as game code in drop reports. The Windows video clock now signals the scheduler and uses a precise timer. Pending events still pass through the existing delivery loop.
- [confirmed] In one matched 2,599-picture Night Chase timing sample, intervals over 1/30 s fell from 11 to 2. The 99th percentile improved from 23.64 to 22.45 ms. [Reproduction and limits](notes/remaster-look.md).
- [uncertain] One 54.6 ms interval remained with 48 ms of guest idle time. Full-screen pacing and online play still need direct testing.

## 2026-12-13 — PC adaptive shading, picture presets and photo mode

- [confirmed] The Windows build switches between six presets, restores the original picture controls and keeps a separate edited comparison. The GPU controller reduces expensive lighting first and can lower the input of a 3x reconstruction pass. The Windows overlay renders at twice its logical resolution.
- [confirmed] Night Chase, 3440 x 1440 and 110% field of view. The preset sequence, a forced low input, automatic shading, photo capture and course exposure matched the corresponding controls at all 8,130 numbered game steps per run. The separate HD texture run matched 6,350 steps. An offline two-scene demo benchmark reported 59.9 game FPS in each scene and suggested Balanced.
- [uncertain] The adaptive policy needs longer recovery tests on slower GPUs. A minimised run cannot validate physical input latency, VRR or high-refresh display behaviour. The renderer still presents SDR. [Controls and test method](notes/remaster-look.md).

## 2026-12-13 — PC picture branch, city skies and display tests

- [confirmed] Windows single-view Metal City and Night Chase can load optional Poly Haven 4K panoramas. The first
  Metal City version double-mapped daylight and turned the sky white. Compositing the mapped sky after
  remaster lighting reduced near-white pixels in the 410 by 67 sky sample at (940,78) from 96% to 0%
  at frame 7001. Zero, half and full strength matched all 8,130 RAM checks at 3440 by 1440.
- [confirmed] Adjusting wet-road depth samples alone increased temporal fluctuation. Selecting and bounding history
  in the existing filter brought mean absolute luma change in the reflection-only crop (1610,1045,
  200 by 78) from 3.06 to 2.25 over frames 7596–7609, compared with 2.36 before both changes.
  The same sequence gave distant sign edge scores 14.68, 17.00 and 19.05 at 0/50/100% clarity.
  Motion and shimmer both contribute to frame differences. All checks matched the original profile.
- [confirmed] Optional DXGI path tested minimized on Windows. SDR output matched GL RGB exactly at frames 5451
  and 7601. NVAPI reported low latency and sleep active. Hidden FP16 probe reached an encoded 600 nits
  with paper white 160. The active SDR output measured 60 Hz. [uncertain] Physical HDR, input latency, VRR
  and 180 Hz still need on-display measurement. See [PC picture options](notes/remaster-look.md).

## 2026-12-13 — Night Chase brightness

- [confirmed] Replaced the violet Rogland treatment with neutral Qwantani Night. The night sky is
  mapped separately from track colours. In 226,296 matched open-sky pixels at frame 7601, mean luma
  was 4.1 for Original, 81.7 at natural brightness and 30.2 at 35%. The darker option is the default.
  Both 3440 by 1440 runs matched all 8,130 original-profile RAM checks. The brightness slider leaves
  the Metal City code path unchanged. [uncertain] Thin star and building edges can still shimmer.

## 2026-12-13 — Natural Milky Way

- [confirmed] F1 Milky Way selects Rogland Clear Night with a luminance curve instead of a violet
  palette. Turn it off for Qwantani. Brightest-tenth RGB averaged 139/141/141 vs 193/139/236 for the
  earlier purple treatment in (1810,0,345,128) at frame 7601. Both choices matched 8,130 Original
  RAM hashes at 3440 by 1440. [uncertain] Fine stars may still shimmer on turns.
- [confirmed] Inspected BSL 10.1.9 dependencies and documented independent rendering options in
  [PC picture options](notes/remaster-look.md). No shader pack content included.

## 2026-12-13 — Independent sky switches and depth-weighted lighting

- [confirmed] Metal City clouds and Night Chase stars now switch independently. With the unrelated
  sky enabled, the test course matched Original at two sampled frames and all 8,130 RAM hashes.
  Four on/off combinations survived settings round trips. The optional sky downloader verified fresh
  files, kept matching files and refused to replace a conflicting file.
- [confirmed] At Metal City frame 5900 the first scattering test pushed 17.03% of the stadium crop
  above 245 luma. Limiting added light on bright surfaces brought it to 6.94%, compared with
  11.76% off. Wet-road roughness reduced average luma change from 16.38 to 15.68 in the 240 by 200
  patch at (1200,900) across Night Chase frames 7596 through 7609.
- [confirmed] Two separate 3440 by 1440 Balanced runs on RTX 3060, frames 5801 through 8099,
  averaged 59.92 FPS off and 59.87 FPS with both sliders at 100. Mean GPU times were 12.56 and
  12.70 ms. Both had 11 intervals over 33.33 ms. [uncertain] The small difference may include
  run-to-run variation. These tests measure minimized host intervals and GPU timers.
- [confirmed] The combined 60% test diverged for 54 steps during a concurrent loading stall with a
  host-clock alarm fallback. Repeating the race alone matched all 8,130 hashes without a fallback.
  The concurrent run was excluded from visual comparisons. [uncertain] Timing sensitivity under load remains.

### 2026-12-13, PC volumetric sunlight and cloud drift

- [confirmed] All 8,130 numbered RAM hashes matched in five offline AI races on Metal City.
  Compared all effects off, Balanced with the daytime panorama, sunlight at 50% and 100%,
  and cloud drift alone over the same Balanced settings. At frame 5900 the entrance crop
  (1500,582,260,130) went from 10.65 to 10.16 edge energy at 50%. At 7001, cloud drift
  changed the sky crop (1060,85,285,138) by 17.97 mean absolute luma.
- [confirmed] Two separate minimized RTX 3060 runs at 3440 by 1440 on Balanced with the
  60 FPS limit, frames 5801 through 8099, averaged 59.84 and 59.84 FPS with sunlight off
  and at 100%. GPU timers averaged 12.93 and 13.04 ms. There were 13 and 9 host intervals
  over 33.33 ms. [uncertain] One pair cannot separate small cost changes from run variation.
  Frame 6392 already took 75 ms with sunlight off, including 60 ms in GX draws.

### 2026-12-13, PC road reflections, motion and pacing

- [confirmed] Used the same integer offsets for both versions over Night Chase frames 7596 to
  7609 at 3440 by 1440. In the first Balanced test, the cyan sign at (1890,485,124,64) went
  from 10.32 to 10.21 mean absolute luma change after translation. Tower edge energy at
  (2390,155,226,115) rose from 8.44 to 8.76 in frame 7601. [uncertain] A moving wall at
  (2510,200,146,140) gained detail but also changed more between frames.
- [confirmed] All 8130 RAM hashes matched. With the reflection layer isolated, a stronger
  history filter reduced fixed-position luma change below the board from 2.25 to 2.13 but
  produced jagged steps on the diagonal sign at frame 7606. Discarded it. Blending close
  history matches instead gave 2.08 to 2.01 on the tracked road (1200,900,240,200) and 2.21
  to 2.20 below the board (1610,1045,200,78) using radius 64. At 100% Distance clarity
  the tracked cyan sign edges rose from 14.65 to 15.22 and residual from 11.26 to 11.75.
  [uncertain] More visible detail can increase apparent shimmer. Keep Balanced at 70%.
- [confirmed] Metal City, Balanced 60, minimized, 2299 intervals per run. Normal priority had
  30 frames over 22.22 ms and a worst interval of 87.53 ms. Raising guest thread priority
  by one step had 17 and 88.31 ms. [uncertain] Scheduling and background load vary between
  runs. The slowest intervals persisted. No change to default priorities.
- [confirmed] The final shader at normal priority in another Metal City run averaged 59.79 FPS
  and 14.79 ms GPU time. The worst interval was 67.77 ms, with 27 intervals over 22.22 ms.
  [uncertain] A separate trial raising GP thread priority also had higher GPU times, making
  attribution unreliable. The test display was limited to 60 Hz SDR.

### 2026-12-13, Windows DLSS ripple

- [confirmed] The offsets sent to NGX had the opposite sign to the displacement applied
  in the vertex shader. Corrected both axes at DLSS evaluation only. The ray queries
  still need the inverse displacement to recover eye space. No vendor files changed.
- [confirmed] Replayed a stationary Night Chase frame with identical current and previous
  poses on RTX 3060 at 1146 by 528 input, 2292 by 1056 DLSS output, 3440 by 1440 window.
  After 32 warmup pictures, measured 16 samples using a least-squares fit of luma change
  to the average image gradient. Estimated peak-to-peak motion in the building crop
  (2300,40,600,470) fell from 1.033 to 0.026 pixels horizontally and 1.035 to 0.039 vertically.
  Mean absolute frame change fell from 5.31 to 2.78. All 8130 game checks matched.
- [confirmed] Separate moving runs matched all 8130 checks against each other and vanilla.
  At frames 7596 to 7609 the tracked sign (1490,520,245,118) gained luma edge energy from
  14.10 to 17.39. Residual change also increased from 16.60 to 19.13. [uncertain] Fine
  detail can still shimmer at speed, particularly with sharpening at 100%.

## 2026-12-13 · PC sharpening and presentation checks

- [confirmed] Two RCAS passes amplified low-contrast grain. The extra pass now responds to local
  contrast. The motion tool can track more than two runs on a common path with --also.
  At 3440×1440, Night Chase 2× DLSS at 100, 50, 0 and revised 100 matched 8,130 steps each.
  At 7596–7609 the moving sign residual was 19.10, 15.62, 10.71 and 18.46. Sign edge energy
  was 17.34, 13.31, 8.64 and 16.50. At zero the renderer also skips EASU.
- [confirmed] Across those 14 frames, flat road variation fell from 3.67 to 1.40 while strong
  edge contrast went from 67.14 to 66.96. At 3×, DXGI SDR RGB readbacks matched GL at 5451
  and 7601. The active display measured 165 Hz with HDR off. [uncertain] Physical latency,
  VRR and visible HDR. Minimized Performance at cap 165 averaged 143.43 pictures/s on GL and
  159.78 with DXGI and Reflex together. Both maintained about 60 simulation steps/s.
- [confirmed] Repeated 4-second waits followed the sonicriders.exe name on both revisions.
  A menu probe measured 137–166 ms in swap. Other names still had isolated stalls up to 339 ms.
  GPU samples across the paired runs averaged 9.57–9.79 ms. [uncertain] Cause outside the
  renderer and effect in fullscreen. No frame pacing change. Disabling the decoder helper
  reduced GP busy time in one trace. Batching 16 draws worsened p99 and was discarded.

## 2026-12-13 · PC neon highlights and wet streets

- [confirmed] In the Night Chase tunnel, colour grading clipped the ceiling lights. Rolling off
  bright channels after the neon pass reduced pixels with two or more channels at 252 or above
  from 23.34% to 1.14% at picture 7480, rectangle (390,0) to (1840,460), 3440×1440, 2× DLSS.
  Metal City 3× Balanced stayed at 9.049% across the whole picture at 5900 with neon inactive.
- [confirmed] Fading marginal depth hits reduced isolated reflection residual from 2.19 to 1.92
  below the board at 7596–7609. The full picture changed less, 6.26 to 6.22 there and 7.14 to
  7.17 on the road. Both courses matched all 8,130 simulation checks against Original.
- [uncertain] Pacing. Night Chase averaged 59.92 FPS both ways, GPU 9.63 to 9.47 ms, p99
  interval 22.11 to 24.64 ms over pictures 5801–8099. The worst frames spent most time in GX.
  Separate decoder tests reduced GP busy time with the helper off on both courses but p99
  improved only on Metal City. No scheduling or helper default change.

## 2026-12-13 PC daylight highlights
- [confirmed] On Metal City with Remaster enabled and Neon night inactive, the earlier neon fix left bright rails and roof panels washed out. In the final composition pass, use the stronger of the two effects for the existing highlight curve. Reduce the Remaster contribution over the replacement sky. The HUD is drawn later.
- [confirmed] At 3440x1440, Balanced, DLSS 2292x1056 to 3438x1584 and the same offline CPU driver, all 8,130 simulation checks matched vanilla and the prior build. In views 5451/5900/6201/7001 the percentage of pixels with at least two channels at 252 or higher changed from 2.50/9.05/2.88/1.01 to 1.49/0.64/0.56/0.72. View 5900 mean luma changed from 150.61 to 147.57. Within the old near-clipped region the mean horizontal luma difference rose from 0.29 to 1.01. Enlarged crops show more roof and rail detail.
- [confirmed] With tools/compare_pc_motion.py at 5900 to 5907, crop 1610 780 230 194 and search radius 48, the rider residual changed from 27.84 to 27.30 and edges from 18.28 to 18.19. These samples do not establish a broader motion improvement. Four motion tests passed. The 16 existing DKSH files reported zero scratch.

- [confirmed] Separate capture-free runs, pictures 5801 through 8099. Mean GPU time across 38 samples was 13.101 vs 13.095 ms. Host FPS was 59.84 vs 59.94 and p99 was 22.70 vs 22.22 ms. The baseline had an 84.3 ms render wait. One pair gives no evidence of a repeatable speedup.

## 2026-12-13 PC adaptive resolution transitions
- [confirmed] A local test forced adaptive levels 2 and 3 to alternate every 180 pictures after picture 5400 in Metal City. Output stayed at 3438x1584 as input alternated between 2292x1056 and 1146x528. The normal renderer keeps the output colour, depth and two history buffers allocated across these changes. The motion target follows input and temporal validity still resets. Returning from native rendering checks the separate output target again.
- [confirmed] At 3440x1440 both builds matched all 8,130 simulation checks. Of 11 comparison frames, 5581 and 5761 immediately after the first drop and restore were identical. Maximum mean absolute RGB difference was under 0.035 on a 0 to 255 scale. An earlier run changed its window aspect before switching and was discarded.
- [confirmed] Median GL allocation time across 15 transitions fell from 6.973 to 0.003 ms. DLSS still recreated its feature on each switch.

- [confirmed] In a separate capture-free pair median allocation was 6.397 vs 0.004 ms. Whole-frame medians for drops were 30.521 vs 29.948 ms and restores 61.351 vs 61.372 ms. All seven restores in both runs exceeded 33 ms. The 633 ms control outlier was 12 frames after a switch. No switch pacing gain established.
- [confirmed] Normal build passed 8,130 checks with SR_SCALEAT=5500:1,5700:3,6000:2,6500:4,7100:3. All six NGX configurations initialized. Adaptive quality and four PC motion tests passed.

## 2026-12-13 PC texture loading
- [confirmed] With a local 4K pack in Metal City, 16 ready slots evicted small textures before first use. Raising the count alone could still evict one 128 MiB image and repeat over half a second of decoding. Keep the byte limits, allow 64 slots and wait on the worker only, with a deadline in case the image goes out of view.
- [confirmed] Matched probes through frame 8100 showed 313 to 268 decodes for 268 claims, 45 to zero repeat loads, and 3814 to 2870 ms of worker read and decode time. Peak ready storage was 128 MiB each. Budget deferrals rose from 5 to 110. Both had claimed 249 by 7920. All 8,130 simulation checks matched, with enlarged rider and rail crops inspected. This is a single pack and does not prove a pacing gain. Capture-free timing and other packs remain open.

## 2026-12-13 PC photo hold and high refresh
- [confirmed] An offline Metal City test paused at picture 5900 for 300 photo renders in 5.35 seconds. Three camera positions produced distinct HUD-free PNGs. The race resumed and all 8,130 simulation checks matched Original. The first trial hit a host clock alarm during loading before photo mode. The clean repeat produced the same three files. Manual controls and scenery outside the original camera remain unverified.
- [confirmed] Tested moving the short GPU queue wait ahead of input sampling during interpolation. On Windows with an RTX 3060, Performance, 3440×1440, minimised and offline, the host rates below exclude the first 50 and last 10 pictures around each cap. The game continued at 59.8–60.0 steps per second. Kept the existing wait placement.

| Presentation and wait | 120 cap | 144 cap | 165 cap | 180 cap |
|---|---:|---:|---:|---:|
| OpenGL, current | 119.66 | 138.20 | 144.21 | 138.99 |
| OpenGL, earlier | 107.66 | 123.92 | 124.19 | 122.09 |
| DXGI SDR with Reflex, current | 120.05 | 143.64 | 159.35 | 157.57 |
| DXGI SDR with Reflex, earlier | 119.83 | 139.66 | 148.34 | 141.57 |

At 165 the 99th percentile interval rose from 10.85 to 13.68 ms on OpenGL and from 11.07 to 12.20 ms on DXGI. One sweep per configuration measures host pacing only. Physical latency, VRR and fullscreen delivery remain unverified.

## 2026-12-13 Windows texture pack paths
- [confirmed] Two folders differing by one character in length yielded 1,001 and 1,002 indexed textures from the same pack. Excluding absolute paths of 260 characters or more reproduced both counts. Resolve the pack root once with an extended Windows path and use backslashes for scanning and loading.
- [confirmed] A longer test folder now indexed all 1,044 entries and uploaded 273 replacements. All 8,130 Metal City simulation checks matched Original. One 8192×4096 texture took 18.2 ms to read, 534.0 ms to decode on the worker and 25.2 ms to upload before the race. Large uploads can still stall rendering.
- [confirmed] Repeated the decode policy comparison using equally short folders with 1,044 entries each. Without captures or hashing, pictures 5801–8099 averaged 59.85 vs 59.94 FPS. The 99th percentile was 25.53 vs 20.50 ms. Intervals over 33.33 ms fell from six to zero, but the control had long draw and game stalls with no new textures. This pair cannot isolate a pacing gain.

## 2026-12-13 PC adaptive DLSS restoration
- [confirmed] A Windows RTX 3060 probe separated synchronization, feature cleanup, image setup and NGX creation. On seven Metal City restores their medians were 1.37, 0.02, 2.75 and 30.99 ms. The Quality range reported for 3438×1584 output started at 1719×792, above the reduced 1146×528 input. A single Quality instance could not safely be assumed to cover both inputs.
- [confirmed] The graphics module now retains at most one alternate DLSS instance for the 1× and 2× inputs to the same 3× output. History resets on each switch. The prototype increased NGX-reported memory from 206.84 to 479.18 MiB. The final build checks Vulkan heap headroom on each switch. A local test covered missing budget support, insufficient headroom, larger output, provider changes and mismatched dimensions using simulated heap data.
- [confirmed] At 3440×1440, a local driver alternating adaptive levels every 180 pictures produced two creations and 14 reuses in 15 changes. All 8,130 simulation checks matched Original. Pictures 5581 and 5761 after the first drop and restore matched the restart control pixel for pixel. Enlarged rider and rail crops matched too.
- [confirmed] Without hashing or captures, median drop time over eight changes fell from 30.52 to 25.78 ms. Seven restores fell from 62.88 to 29.46 ms. First drop still took 37.39 ms and the slowest restore 40.44 ms. Over pictures 5801–8099 the 99th percentile was 24.76 vs 25.86 ms. A separate 91.95 ms interval ten pictures before a restore included 88.2 ms of draw work. No overall FPS improvement established.
- [confirmed] A separate output-size test went from 3× to 1×, 3×, 2×, 4× and back to 3×. All six configurations initialized and 8,130 checks matched. Two earlier attempts hit host clock alarms before the first switch. The clean rerun passed. PC budget and undo tests and four motion analysis tests passed.

## 2026-12-13 PC course visibility
- [confirmed] Compared the remaining 14 course IDs at Original, Balanced and a custom lighting profile on Windows at 3440×1440, 110% FOV and game cadence. All 42 accepted runs matched the corresponding 8,130 numbered steps. The first Splash Canyon Balanced attempt had a host clock alarm and was repeated.
- [confirmed] In dark tunnels the remaster grade hid road and wall texture. Recover a fraction of the scene colour after blur, weighted toward dark samples and adjusted for exposure. The first trial still hid detail. The second retained more of the darkest material on the two caves, with a smaller correction on Egg Factory and Sand Ruins. Compared seven views per course and enlarged rider crops. Both trials matched all 8,130 checks per course at both enhanced settings.
- [confirmed] Percentage of near-black pixels in the central 2200×1080 region at (600,175), using integer luma (54R + 183G + 19B) / 256 rounded down and a threshold of 6. These samples describe visibility in specific views, not overall quality.

| Balanced view | Previous | First trial | Final |
|---|---:|---:|---:|
| Green Cave 7601 | 74.55% | 44.33% | 20.09% |
| White Cave 7601 | 80.91% | 41.26% | 15.64% |
| Egg Factory 7001 | 64.07% | 50.15% | 29.48% |
| Sand Ruins 7480 | 61.65% | 54.51% | 38.49% |

- [confirmed] In the bright Sand Ruins view at 7001, average luma was 165.2 then 165.4 and the share at 249 or above stayed at 0.42%. Physical display appearance and other GPUs remain unverified.

## 2026-12-14 - PC picture recommendations at low resolution

- [confirmed] A fast sample at 1x or 2x could suggest High even though High requests 3x.
  Restoring full quality could also reuse a sample collected with fewer effects. The menu
  now requires a full window at 3x or above with no adaptive reduction before suggesting High.
- [confirmed] The Balanced settings test covers low resolution, restoration, spare time and
  heavy load. In a Windows Metal City race all 33 readings at 2x suggested Balanced. After
  switching to 3x at picture 6700 the first new reading was at 6858. All 8,130 simulation
  checks matched Original. Another game ran during this check, so it measures no speed gain.

## 2026-12-14 • PS00 Soap Shoes and locomotion

[confirmed] Sonic’s card model alone did not change his racing footwear. The optional fitted pair uses the existing card loader and ankle draws. The first PC run exposed old shoe panels in the body skin. The host skin copy now folds those influences inside each cuff. The five phase-aligned loops keep the modern boost bank. Metal City PC integration captures covered the card, running, steering, jump, boost, tricks and damage. The lighting build also showed independent full-outfit and footwear-only selections in split-screen. Removing the optional meshes restored the native card and hid both controls. [uncertain] Rail contact and device playback need testing.

The follow-up removes the alternate body and Y selector. Only the X footwear control remains. It reads the previous shoe bit without requiring body meshes. The prompt sits at the preview edge of the name cell. The menu atlas has a PlayStation cross and a gray GameCube Y. The renderer mirrors the gray key and its upper strokes to form X.
## 2026-12-14 — Running gear controls and wheel sounds

- [confirmed] Without a Sonic pose update, the zero-initialized movement settings bypassed manual pace.
  The movement hook now polls the same tuning file before checking move_on. A cold-start PC harness
  reproduced the failure and passed all 12 cases after the change, including stock gear and the online bypass.
- [confirmed] Both Shoes skip the offline wheel handler before it allocates sounds. The branch condition
  passed 16 gear and session checks. Online retains the existing host mute. [uncertain] Listening and
  real multiplayer checks are pending.

## 2026-12-14 — Shadow at zero speed and the repeated skating sound

- [confirmed] Shadow's idle kept the native skating translation and 15% of its rotations. Restore the body
  offsets, plant hips and feet and let the upper body follow the idle clip. PC Metal City, manual pace,
  frames 5441 through 5469, five captures. The center of the red shoes moved 38 pixels horizontally
  before and less than one pixel after.
- [confirmed] The wheel check missed separate push-off sounds. Handles +F60/+F64 changed even at zero
  speed, aligned with the audible scrape. Skip both animation sound blocks offline on both Shoes.
  In matching PC audio captures the repeating scrape disappeared and the start tone remained.
  Online sound allocations unchanged. Other platforms and multiplayer untested.

## 2026-12-14 — Shadow's slow acceleration

- [confirmed] The idle correction ended as soon as the ride clip started, exposing the native lateral
  movement beneath the custom stride. Keep the body steady across the transition and ease out by 120 km/h.
  PC Metal City, manual acceleration at field 5444, CPU from 5470. Compared frames 5457–5549 for the
  reduced sway. Idle 5441 and high-speed 5601, 5613, 5621 and 5629 matched pixel for pixel.
  Other platforms and manual steering feel untested.

## 2026-12-14 — Shadow's skating cadence

- [confirmed] The 0.80× minimum held the skating rate flat until 119 km/h. A gentle exponential
  start curve now meets a 4% quicker cruise curve under the same cap. PC Metal City through frame
  5700 matched all 257 speed changes and 39 input events. The animation ran at 0.88× at 29 km/h
  and 0.92× at 117. Player feel and other platforms remain untested.

## 2026-12-14 Air Shoe outlets and skating audio

[confirmed] The older jet renderer used one fixed slope and two sizes. A local AJF1 profile now
uses the ten shoe axes, two flame layers, contact timing and sample loops. In PC close-ups the
stock Super skate sole covered the jets. Reusing the validated replacement mesh and final foot
transform made the outlets visible during flight. In the lighting test build, Metal City 5460–6120
covered acceleration, steering, boost, airborne tricks, landing and pause. Matched both short
variations and the active boost wind against the recorded 32 kHz mixer output. Removing the
profile restored legacy effects and no custom pushes. Standalone mixer lifecycle test passed.
[uncertain] Native Super stride phase is approximate. Rail, respawn, damage, full split-screen
races, live netplay and non-PC platforms still need playback tests.

## 2026-12-14 Shared Running Shoe boost audio

[confirmed] The optional RBS1 mixer uses local cue-derived attacks, buildup and looping body
and wind. Both Shoes and Super forms share the mixer. The legacy shoe wind stays off while
RBS1 is active. In PC Metal City captures the first Super Shadow version repeated its attack
during one flight. Confirming loss for three AX blocks and reusing short releases yielded a
single start through the same sequence. Shadow also paused mid-boost and boosted again twice.
Sonic had no skate pushes. Ordinary gear controls had no shared audio. The standalone harness
covered a longer hold, four seats, ground/air transitions, scene changes and malformed inputs.
[uncertain] Exact source automation and spatial routing. No live multiplayer or hardware tests.

## 2026-12-15 night: steady audio buffer (PC + Android output)

Idea from a study of another GameCube recomp (ideas only). The output used SDL's queue: no control of how full it
was, the whole queue thrown away above 120 ms, and silence inserted by SDL whenever it ran dry.
audio_sdl.c now feeds the device from its own ring buffer through an SDL callback: the playback speed follows the
buffer level (at most +-0.5 %) around a 40 ms target (Android 60), a dry buffer fades out and waits for the target
again (one gap instead of many), and a burst past target + 120 ms drops only the oldest part with a 2 ms fade-in.
SR_AUDIO_OLD=1 replays the old behaviour in the same callback so both can be counted the same way.
Test: Metal City AI race on PC, real sound device at master volume 0, ~130 s each [confirmed for this PC]:
old 11-29 ms, 2 dropouts; new 40 ms 31-46 ms, 0 dropouts; 25 ms target 7 dropouts (kept 40).
A game slowed with SR_TEST_GAME_LOAD_MS=14 made only ~45 % of its sound: old ~5,600 cut-offs, new ~3,900 faded
gaps; both still sound broken there (missing sound cannot be invented). Average delay is ~20 ms longer than before.
Android 64/32-bit: compile check only. [uncertain] by ear, other sound cards, Bluetooth headsets, Android devices.
## 2026-12-11: eight human racers, audit and first experiments (Track C, research only)

- Audit of every 4-player limit in the game, runtime and online code: `docs/notes/eight-players.md`.
- The game owns 8 controller structs (`801AF9F0`, 0x180 bytes) and Player Entry binds racer i to struct i for all
  8 racers (`8193D5F8`); the game's controller update `fn_80006778` fills only structs 0-3; CPU racers never
  write their struct [confirmed, PC RAM samples].
- E1 [confirmed, PC]: clearing racer 5's CPU flag (+0xBC) and writing a stick into struct 4 makes struct 4 steer
  racer 5 (left / right runs mirror each other about the CPU line); the two human racers stayed identical.
- E3 [likely, PC]: test-only hook `SR_CAMFOLLOW` (cam_presets.c) moved player 1's view onto racer 5 from step
  4400 of a 2-player race; all 8 racer records stayed byte-identical at 4600 / 5200 / 6000, while view matrices,
  ~512 KB of draw buffers and 5 unknown REL words differed. A per-device camera (one full screen for every
  seat) looks possible; full races and other tracks still to test. First try never switched on: `8021BB64`
  restarts with each scene, so the hook uses the runtime's step count.
- Player Entry study (E6a, same day): its work block holds 4-wide per-player arrays (+0x38..+0x47) and the port of
  each entry (+0x4B..), 33 loops stop at 4, but racer and controller struct are both chosen by port number, so
  ports 4-7 would map to racers 5-8. Its end stage already loops all 8 racers. Options written in
  notes/eight-players.md (8 smaller panels on the game's own screen, or each device's own panel enlarged).
- E3 full races (same day): three pairs of whole Metal City races with and without `SR_CAMFOLLOW` (racers 5, 8, 2):
  finish steps, positions and speeds identical in every pair [confirmed, PC], but a fixed set of ~45 racer fields
  (+0x37C-0x390, +0x8B4, +0x8D4, +0xDC4-0xE70, +0xFD8, +0x1036, +0x105C) differed on and off [confirmed]: the
  camera changes simulation memory without (yet) changing the race. Next: trace who reads those fields.
  Test runner lesson: `kill` from Git Bash left two game windows at the results screen; runners now close the game
  by its Windows PID and check it is gone.
- E3 load trace (same day): a `--trace-loads` build showed every reader of the ~45 camera-dependent racer fields
  sits in drawing code: per-racer lighting (`fn_1_A20C`, +0xDC4..+0xE73, +0xFD8, +0x1036), model animation
  (`fn_1_D8400` / `fn_1_DAE0C`, +0x37C..+0x393, +0x105E) and effects (+0x8B4, +0x8D4); the respawn only resets
  them. Nothing in movement, collisions, items or AI read them [likely, one route, 12,000 steps].
- Right-stick look online (same day, implemented, PC-tested): every player's viewport turns by that player's
  latched right stick, computed the same on every machine (no libm angles, no fused multiply-add), so the
  full-RAM checksum stays equal; flat orbit, no tilt (user request). Two games over localhost: 6,000 checksums
  equal [confirmed, PC]. Cross-platform equality untested. Turned views still show low-detail scenery; the
  camera blocks and the current-camera copy are not what picks it [likely].
- Scenery hunt (same day): no camera- or course-based scenery picker found; looking behind shows the full track,
  so the flat city ground in sideways views is most likely the stage's own far backdrop seen off the course
  [likely]. Racer +0xF74 turned out to be a speed-driven animation counter.
- C2 logical controllers 5-8 (same day, implemented, PC-tested): seats.c runs the game's own controller update a
  second time for structs 4-7 (three hle.txt entries); `SR_SEATS=8` with scripted ports 5-8 drove racers 5-8,
  two runs byte-identical, and with the switch off guest RAM equals the previous build [confirmed, PC].
- C3a lockstep for up to 8 seats (same day, implemented, PC-tested): netplay.c sized by MAXP 8, rooms of 5-8 use
  8 acknowledgement slots, rooms of up to 4 unchanged on the wire. Eight games over localhost raced 3,500 frames
  with racers 5-8 driven by seats 5-8 and all checksums equal [confirmed, PC]. Seats 5-8 have no character
  select and no own picture yet.
- C4a (same day): the camera's racer index (camera work +0x249) makes the game's own camera follow any racer; a
  whole race stayed identical; rooms of 5-8 compare a simulation checksum (racers without presentation fields);
  5 games in sync with seat 5 on its own camera [confirmed, PC]. Open: followed racer drawn as a marker, HUD of
  player 1 (need patches.txt). Bug found, also before this work: 4 views + 8 racers (3-4 humans with CPU
  racers, a released room rule) draws no track in viewport 1; cause not found yet.
- The 4-view + 8-racer missing track (same day): racers 5-8 wrote past three 4-entry per-view zone tables, onto
  viewport 1's zone (17B48[4] = 17B58[0]). Fix (one patches.txt line, 3-4 views only) on branch
  claude/fix-4view-track-0142 for v0.14.2, with the right-stick camera on claude/camera-look-0142; both handed to
  the release session. Tested on PC: track back on player 1's view, 4 games online in sync [confirmed, PC].
- C3b (same day): recordings of 5-8 seat sessions replay by themselves (8 seats: 8,940 checksums matched); lobby
  and relay capacities 8 (server maxSeats 8 + test), rooms still made for 4 unless SR_ROOM_SEATS; 8 players over
  the LAN lobby and over a local relay pass tools/test_online_room.py [confirmed, PC]. Server not redeployed.

## 2026-12-15 — Eight-player online standard races

Added two-row Player Entry, independent seat choices, proportional portraits and matching labels,
local model and HUD selection, and a host limit up to eight. Online version 30. Direct PC tests
passed at 2–8 and the updated relay passed a private eight-player run. See [test scope](notes/eight-players.md).

An Android report led to a parked 8P control on PC. The camera showed other racers’ trick names
and rotations even at zero speed. Tagged three independent effect paths by racer. The control
stayed clear and all eight recordings matched after the change.

## 2026-12-15 — Full online race and guest delay

Level changes run inside personal HUD code. Running every seat’s HUD on all devices resolved the
frame 12140 mismatch. Eight direct peers finished, agreed on ranks and reached the next countdown.
The next protocol confirms guests' inputs from the host so late packets cannot rewrite a frame.
See [eight-player tests](notes/eight-players.md) and [native menus](notes/online-roadmap.md).

### 2026-12-15 — Online guest catch-up and opening panorama

The OLED consumed inputs 256 frames early after falling behind. Bound receipt relative to
playback and service buffered retraces faster. Both devices matched the PC host through
7,256 frames on version 32. Guard the four camera tables during the single-camera intro
on version 33. Direct rooms and invite limits passed at each size from two through eight.
See [eight-player tests](notes/eight-players.md) for remaining standings and hardware checks.

### 2026-12-15 — Online version 34 and Windows skies

The last finishers kept old ranks because the place task stopped after four camera views.
Counting seats passed a full eight-player finish, Retry and replay. Android and OLED matched
the same PC host for 7,260 frames. Both showed the opening track. Windows now defaults to
installed skies and follows the displayed online camera. Checked Metal City solo and seat 8
against explicit zero. Both replay settings matched all 5,480 recorded frames.

### 2026-12-15 — Native Online help

Online inherited the Normal Race description. Android touch confirmed the problem
with Mission Mode unlocked. The PC fix uses the menu’s large font and restores the
original description when moving away. A simulated relay outage also confirmed that
Local Network stays accessible. See [online checks](notes/online-roadmap.md).

### 2026-12-15 — Online Auto Spin for seats five through eight

In an eight-seat race the final four input streams lacked stick turns on refill
paths. Auto Spin rejected their seat numbers. Its state now covers the online
room limit. PC confirmed stick turns on every seat. The offline player limit,
room rules and protocol stay unchanged. See [online tests](notes/eight-players.md).

## 2026-12-15 - Independent input clock experiment

[confirmed] Three PC clients matched all 6,500 records while host isolation
lost almost all guest throttle. Added a loopback-only coordinator and checks
for simulation progress and actual controls. Both guests kept 96/96 throttle
during P1 isolation in an isolated run. Standard direct rooms of 2 through 8
each passed 5,400 frames. [uncertain] Production transport and slow rendering
remain open. [likely] The eight-seat timer stops at the fourth finish, based
on a 26,000-frame seat-two replay and six memory snapshots.

## 2026-12-15 - Native Online menu checkpoint

[confirmed] Windows Mode Select opened Online, selected a room size and
returned to Online and Normal Race in the original process. The new rows
reuse live game textures. [uncertain] The service handoff, portable lobby
and device paths still need work. No protocol change.

## 2026-12-15 — Online menu lettering and Race Settings

The first service page used the smaller help font and compressed its plates.
The English menu now scrolls at original spacing and builds its labels from
the resident Mode Select artwork. Race Settings changes the session limit
and seven rules inside the running game. Windows checks covered wrap,
selection, changing the limit and rules, and returning to the same row.
Direct 2–8 player tests passed 5,400 frames each. The 5P and 7P tests showed
input duration differences under load despite identical recordings.
Other services still use the startup lobby. No protocol change.

## 2026-12-15 — Keep timing the last online racers

The fourth finish froze the shared and lap clocks. Delaying the finish
count in a replay moved the freeze. Restoring race state 7 resumed timing.
Online rooms above four now compare the count to the number of players at
81839E58. NET_COMPAT is 35 and PROTO stays 8. A recording flag preserves
the earlier comparison. All eight PC seats matched for 30,000 frames,
ranked correctly and entered Retry together. Standings still appeared
early on the last racer's screen.

## 2026-12-16 - Native Online in progress

[confirmed] Replaced Mode Select's service restart with game-thread lobby polling.
Two PC clients reached the race through a local public room. Another run diverged
during Player Entry at frame 858. [uncertain] Verify controller polling, different
offline saves and startup timing. Plate motion still overlaps labels during confirm.

## 2026-12-16 · Eight-player integration

[confirmed] Two of three Windows in-game starts split near frame 891. After
aligning the audio phase and scheduling disc completion at frame boundaries,
four relay pairs matched for 3,600 records each. Direct rooms passed at every
size from two to eight. Linux, Switch OLED and both Android arm64 app variants
each hosted seven Windows clients for 5,400 matching records. Switch 2 hardware
and a full eight-person race over the internet remain unverified.

[confirmed] The settings home still indexed fourteen rows after removing Online.
Android faulted formatting help text and Switch stopped at overlay startup.
Reindex Home, preserve test tab numbers and check the page permutation at compile time.
Follow-up local relay runs also reproduced the intermittent frame 891 split.

## 2026-12-16 — Eight-seat public relay QA

NET_COMPAT 38 kept the save fragments within the relay payload limit. All eight seats crossed the real public relay handshake. The host reported a Player Entry checksum mismatch at frame 3,116. Windows tests verified return to Mode Select after cutting the relay before a race, including at Player Entry. Returning from a countdown loss remains open. Linux, Windows, Switch, Switch 2 and both Android ABIs were built locally.
## 2026-12-17 · macOS game build (Claude, branch claude/macos-host)

The Mac only built the iOS app. Added `configure.py --toolchain mac` (Xcode clang, Homebrew SDL2, OpenGL 3.3 core
forward-compatible). First run failed with "No available video device": macOS wants windows on the main thread, so
render_gl.c now runs on the main thread there (`render_main_loop`, as iOS). M1 Pro: Metal City AI race at 60 fps
[confirmed]. The user reported a hot Mac; `sudo powermetrics` showed GPU 13.4 W with their pc_fps=144 + TAA full
screen. User decision: macOS gets the phones' frame rates (Auto / 30 / 60); after it GPU 2.3 W, CPU 5.9 W
[confirmed]. Also a GL state cache + merged same-state draws (macOS default, SR_GL_FAST=1 elsewhere): game CPU
54 -> 35 % of a core; pixels identical where a byte check was possible [likely for race frames]. setup_mac.py
--for mac|ios|both builds the Mac game, ~/Riders Rebuilt and Riders Rebuilt.app (update re-run 4 s). The PC now
reaches the Mac over SSH for builds and tests. Not tested: a real release zip, sound by ear, pads, Windows with
SR_GL_FAST. Details: docs/notes/ios.md "macOS game".

## 2026-12-18 · v0.15.0 release build: Eight Players (Beta) (Claude)

One release branch `claude/release-8p` (8P online, PC picture overhaul, Mac/iOS merged the same evening). All six
targets were rebuilt from a clean configure. Switch 2 no longer compiled after the Mac merge: GxFrame's sky fields
now exist on Linux (so Android's render_vk.c used them), but Switch 2 shares render_vk.c without those fields;
the sky is now off there in render_vk.c, as before [confirmed: builds]. User decisions: full release, 8P online
labelled BETA, online off on Switch and Switch 2, the Online tab gone everywhere (launcher Online page and
lobby.cpp removed, unused settings-menu Online page removed, Switch installer installs one HOME icon, Linux setup no
"Sonic Riders Online" entry). The PowerVR fixes were already on the branch; the stuck-loading report (d9deb743) was
on the No-PC line only and was cherry-picked. Tests: PC zip install + SR_PERFTEST with the AI on player 1, 59.94 fps,
no errors [confirmed]; cold Windows Sandbox PC + Android PASS [confirmed]. Not run on Switch, Switch 2, Android or
Linux devices from this commit [uncertain: the idle-sleep change on Switch and Android hardware].

## 2026-12-19 v0.15.1 · Extra details (PC hotfix)

- The user could not find floor reflections in daylight: wet streets / neon / rain only draw on night tracks while
  `neon_all=0`, and the v0.15.0 Picture trim hid the "Sky and weather" section that held the switch
  (menu.cpp `kAllSliders = false`) [confirmed: user's install had wet=55, neon_all=0].
- Fix: the switch is now "Extra details everywhere" at the top of Picture > Extras (summary counts 4 extras); the
  Reflections and Rain tips name it. Tested: PC build, SR_TEST_MENU=0 + SR_TEST_PICSEC=2 + SR_TEST_MENU_SCROLL=1500
  capture shows it On from a settings file with neon_all=1 [confirmed]. Daylight reflection drawing itself is the
  unchanged v0.15.0 path, not re-captured [uncertain].
- Released as v0.15.1 (tag ee3513a5, user asked for a hotfix): 5 setup zips made on the PC, Mac and iOS zips made on
  the Mac (`~/sr-rel` at ee3513a5, make_release --flavor mac/ios; the iOS flavor needs Xcode). No-PC apps not rebuilt.
  Also: v0.15.0 notes no longer mention a hold-A slide (never worked) and say a failed start charge gives an electric
  shock, not a fall.

## 2026-12-19 v0.15.2 · Picture fix (Android / iOS hotfix)

- Discord reports after v0.15.0 (Ayn Odin 2 and Poco X6 Pro, No-PC app): the right half of the screen kept the start-up
  "Tip" picture when the F1 menu or the Online rows opened [confirmed: player screenshots].
- Cause: render_vk.c uploads only the changed area of the overlay texture; the old area (`g_ov_box`) was cleared
  whenever nothing showed, so after the tip the next small picture uploaded only its own box and the texture kept the
  tip elsewhere. A second box (`g_ov_tex_box`) now tracks what the texture holds [confirmed: reproduced on the S23
  PC-assisted app with the FPS counter off (the counter keeps the overlay busy and hides it); fixed build shows the
  game; No-PC 64-bit app the same].
- Released as v0.15.2 (tag 3b1d5561): setup zips from the PC (extras = the 14 v0.15.1 files; `.local/release-extras`
  now also holds unreleased characters), iOS zip on the Mac, No-PC code 35. Compiled PC, Switch, Switch 2, Android,
  iOS and Mac [confirmed]; 32-bit No-PC, iOS device and the Online rows path not run [uncertain].

## 2026-12-19 (late): Windows race lag on a GTX 1660 Ti laptop, fast GL path on by default

- **Report:** a player on an HP Omen 15 (GTX 1660 Ti, offline) raced at 6-25 fps on v0.15.2; v0.14.4 had been fine. Their five logs: menus 55-59 fps, game work ~1 ms, GP thread waiting 50-90 ms per frame for the render thread, Custom picture with every effect off. [confirmed]
- **A/B on our PC** (same scripted race, player settings, unlimited pictures): render-thread wait in races v0.14.4 0.00 ms, v0.15.2 0.50 ms avg (6 ms spells), v0.15.2 with the GL state cache + merged draws (SR_GL_FAST, default on macOS since 2026-12-17) 0.00 ms; GPU per picture 5.9 -> 3.1 ms. GP thread work grew 2.5 -> 4.4 ms from v0.14.4 to v0.15.x and is not changed by this. [confirmed on our PC]
- **Player test build** (v0.15.2-gl-test1): 59.8 fps average over 330 race samples, render wait 0.07 ms, no drop reports. They also played at 1x resolution, so a 2x run is still unproven. [likely]
- **Fix:** render_gl.c gl_fast_default on for Windows and macOS (SR_GL_FAST=0 off; Linux opt-in, untested). main 4804af22. The v0.15.2 PC setup zip was REPLACED with one built from 4804af22 (only render_gl.c differs in code; cold Sandbox PASS, two installs). Other v0.15.2 zips unchanged.
- **Lesson:** the first run of a fresh exe on NVIDIA GL compiles the driver shader cache and can lose a few fps (one perf run read 37 fps under load, another 58): compare builds on their second run. [confirmed]

## 2026-12-19/20 · Online fixes for the online-overhaul test build (test6), iOS joins online

- "Connection lost right after everyone is Ready" (Discord, Odin 2 at ~800 ms): a guest slow at the stage load
  (phone building pipelines, far away) was filled in by the host and dropped as "fell behind" once the 512-frame
  window ran out. Reproduced with two PC copies (400 ms each way, 9 s stall at the load). Fix: outside race phase E
  the host waits for a late guest that still answers (netplay.c g_hold_late). Same run: same race start frame, all
  checksums equal [confirmed, PC].
- "My game becomes silent" after a room broke up: game time stays on after a session, and the AX worker next to it
  made ~2/3 of the mixes (270 of 400 per interval, gaps every second). Fix: mixing stays on the game thread while
  game time is on [confirmed, PC 2-copy run].
- Dark box (the "black square"): the split-screen course map's dark backing (HUD sheet u 0.146-0.451, v 0.408) stood
  alone in the one-player online views in the countdown (2P right of the middle, 4P a quarter). Hidden with the heads
  on it in ownview_frame / solo_camera_frame [confirmed, 2P + 4P pictures]. Respawn case not seen directly [likely].
- End-of-race menu (Restart / Replay / Back to Menu) stood ~1 s online and looked like a pause menu: chosen at
  4/10/16 frames instead of 12/36/62 [confirmed, 2P CPU race].
- Labels drawn from the menu font (vote seconds, tags, start charge hint) vanish when the font strip is not the
  known one: built-in 5x7 fallback. The theory (another language's font) is not proven [uncertain].
- iOS: Online row enabled (Switch stays off), chat hint, NSLocalNetworkUsageDescription. Mac host vs PC guest race
  in sync over a LAN relay [confirmed]; iOS app built (unsigned .ipa with extras) but not run on a device.
- Regression: 8P with host leaving mid-race (hand-over), 3P host gone at the load, 3P guest leaving at Player
  Entry, 3P mixed Shoes/Super Shadow: all checksums equal. S23 No-PC QA test6 (code 105) vs PC: equal to frame
  10,800 at 60 fps [confirmed]. Very high ping (~1 s) stays in sync but presses arrive late (lockstep limit).

## 2026-12-20 · v0.15.5 · Better Online Compatibility released; racer tags in 3-8P online

- Racer tags ("1P"-"4P", "COM") in the one-picture online views (3-8 players): the solo personal HUD's tag code
  (8183377C) ran on every seat with view 0's projection matrix (81A05A80) and camera position (81A05D08), and its
  racer loop started at the seat's racer (substituted base) while its per-racer tables stepped from 0 and its "self"
  tests checked index 0. Fix: view by racer slot (the split-screen tag code 8182DAC8 steps racer +0x1080, matrix
  +0x40, camera position +12 together), loop from racer 0 as written, and its seven "index 0" tests see racer 0 and
  the seat's racer swapped (online_tag_index). gx_render.c keeps the seat's tags at twice the distance from the
  middle, same size, middle-anchored on wide screens. [confirmed: PC pictures of all 4 seats (4:3) and 8 seats
  (16:9)]. Wrong turns on the way: quarter-corner scaling, viewport scaling (doubled size), mirroring the right
  views. Humans 5-8 show as COM (the sheet has four player labels).
- Release v0.15.5 replaces v0.15.0-v0.15.2 (user). Tested: regression runs, PC + Mac + S23 No-PC v0.15.5 room,
  cold Sandbox PC + Android PASS [confirmed]; iOS device, Switch hardware not run [uncertain].

## 2026-12-21 · Windows borderless fullscreen without a display mode switch (#106)

- Report (#106): the PC "Fullscreen borderless" acted like exclusive fullscreen: a black screen at start and at
  every Alt+Tab, and the monitor's image/scaling changed; forcing a borderless window with a third-party tool on a
  windowed game worked cleanly.
- Cause [likely, not reproduced on screen]: the game used SDL's FULLSCREEN_DESKTOP, a popup window exactly the
  size of the monitor; Windows OpenGL drivers promote such a window to exclusive fullscreen. The game was also not
  DPI aware, so on a scaled display (125 %, 150 %) the window and any driver mode switch used the scaled-down size.
- Fix (render_gl.c apply_window_mode, settings FS_WINDOW / FS_BORDERLESS / FS_EXCLUSIVE): Borderless = a normal
  SDL window, border and resizing off, placed on the display's bounds and one pixel taller (the extra row lies
  below the screen; SR_BORDERLESS_EXACT=1 = exactly the display), the windowed place and size restored on leaving.
  Exclusive = SDL_WINDOW_FULLSCREEN at the desktop's own mode. The process is per-monitor DPI aware
  (SR_DPI_UNAWARE=1 = old); the first window is capped at 90 % of the usable screen height. F11 / Alt+Enter go
  between a window and the last fullscreen kind. Launcher and F1 > Display show three choices; old settings 0/1
  read the same. Other systems keep FULLSCREEN_DESKTOP for borderless.
- Tested: PC builds; hidden smoke run boots at 59.9 fps, no errors [confirmed]. Visible run on a 3440x1440 display
  (RTX 3060): log "window 3440x1441 at 0,0", 59.9 fps, the user saw no black flash at start [confirmed]. NOT tested:
  Alt+Tab, a scaled display, multi-monitor, Exclusive fullscreen, the reporter's monitor [uncertain].

## 2026-12-21 · PlayStation 5 (jailbroken) alpha: community port imported and added to v0.15.5

- A community member (credited as magatsu_ on Discord) ported the game to a jailbroken PS5 on main 6e483f8b and
  sent it as a setup zip. Imported: `ps5/` (console layer, build and upload tools, ps5/VENDORED.md), setup.ps1
  `-Target ps5`, the launcher's PS5 installer mode, `make_release.py --flavor ps5 [--ps5-buildkit <zip>]`,
  tools/ps5_install.py, docs/install-ps5.md. Their runtime patch (applied to copies at build time) is folded into
  the shared runtime behind `SR_PS5` (inet.c, lan_lobby.c, log.c, memory.c, menu.cpp, netplay.c, relay.c,
  render_vk.c); build_ps5.py no longer patches. `.gitignore`: dist/ (the built title folder holds game code).
- Review before import: no telemetry, no personal data; uploads go only to the player's own PS5 over FTP; the
  build kit's libc.prx is PS5_Vulkan's clean-room build. A built title links GPL-3.0 parts with the MPL runtime;
  the licences go into the title folder.
- Released as an extra download on v0.15.5: `SonicRiders-PS5-Setup-v0.15.5.zip` (the 17 MB PS5 build kit inside,
  built from 390db646), one line in the release notes. README (platform line, badge, download table, online line,
  status row, Credits), website (download card, tables, lists, credits) and both easy-read guides (PS5 tab) updated.
- Tested: `setup.ps1 -Target ps5` builds the signed title folder on Windows from this tree, and again from the
  extracted release zip (as a player) [confirmed]. The eight shared files compile (syntax only) with the PC,
  Android, Switch and Switch 2 settings [confirmed]. NOT tested: any PS5 with our build (the maintainer has none;
  the contributor ran their own build, PC-PS5 online included) [uncertain], the launcher's PS5 page by hand.
- PC testing: no emulator runs this build today (shadPS4 is PS4 only; KytyPS5 is the one long shot, untried).
## 2026-12-19 — Character slots and Blaze (Claude, branch claude/blaze-character)
- Task: add Blaze from a community mod (one `PA00`, made to replace Amy) as her own character, reusing Silver's work.
- Found [confirmed]: the pack keeps Amy's 71-node skeleton (same links and bone offsets), so Amy's animations drive it
  unchanged; it has no board (made for builds with separate gear files); its head meshes sit on node 28, which Amy's
  attack motions use for the hammer (the mod's known head/hammer issue). An added letter's race load waits forever
  without `P<l>O`-style animation sets on the disc.
- Built: character slots (ids 17+, every racer-id byte load routed through char_id_seen, real loads per grown table),
  the per-gear pack composer run at start-up from the player's own disc (board graft, mesh rebind), disc aliases,
  silent voice banks, Player Entry cursor extension, tools (char_table_scan, racer_pack_audit/compose, SR_UNPACK).
- Tested on PC by scripted Metal City races [confirmed]: Blaze (id 17) chosen through the cursor races on Amy's board with
  her own model, Amy's animations and a silent bank; native races unchanged. Not tested: the head during an attack
  animation, online, Switch/Android, 2P split screen. The Player Entry card still shows Amy's art (no art in the mod).

### 2026-12-19 (later): an added character's own Player Entry card picture and name plate
- Wrong: Blaze's card (id 17) showed Amy's picture and "AMY ROSE" (both picked by the base id). Found with SR_DVDLOG,
  SR_DUMPTEX and a RAM dump at Player Entry: the picture is sprite 819D3758[id] of the menu file (Amy 0xBD = texture 62,
  128 x 128 C8), the plate sprite 819D376C[id] (strips of one sheet); f_81940A9C stores both in the card object.
- Fix: `card = <png>` and `full_name` in character.ini. The menu lists shoes_gear.c already copies get a texture entry +
  sprite per added character for each; 81940BA0 (`char_slots_card`) stores them for an added id. Textures are 8 x 8
  placeholders; gx_texture.c draws the registered host image in their place at its own size (no guest RAM, any size).
  The plate uses the menu font, as typed when it lacks a capital (no Z).
- Tested on PC [confirmed, pictures]: Blaze's card shows the user's art and "Blaze the Cat"; she still races after it;
  Amy's card with no added characters unchanged. Not tested: Switch, Android, online, 2P cards.

### 2026-12-19 (later): Player Entry second page for added characters
- User's design: R slides the whole character grid left to a second page whose cells added characters fill in order
  (Silver first, then Blaze), "?" for the rest. Found with a RAM dump and pokes: the grid is the menu file's own layout
  (scenes 0x0-0xF tiles, 0x15 the first seven top tiles on the grid object f_81938B8C, 0x24 the rest on one object
  each f_8193FEA8); the object's matrix x moves the grid and cursors. The cursor badge's frame is the cell (8193DEE8).
- Fix: page 2 = 16 more parts in a copy of scene 0x15 (tile-scene copies with the character's tile sprite or the
  game's "?" sprite), slide 640 units in 12 frames, cursor keeps its cell, `order` key in character.ini. Vanilla R is
  the game's random pick (8193E000, 8193E970): with added characters it moves to Z.
- Tested on PC [confirmed, pictures]: both slides, Blaze picked on page 2 and raced, order with two entries, cursor back
  to Amy, vanilla R unchanged, 16:9 clean. Not tested: 2+ local players, online, Switch/Android.

### 2026-12-19 (later): community content policy, Blaze ready for release packaging
- User: they handle contributor permissions personally; credits + one consolidated checklist, concerns recorded once.
  Added: CLAUDE.md rule 7, CONTRIBUTING.md line, docs/notes/release-readiness.md (credits, permission status,
  packaging, checks), README Credits with scrimblocrimbo's artwork link, removal notice moved to the very bottom.
- Blaze packaged like Silver's voice: `.local/release-extras/characters/Blaze/` (tdrr-model/, scrimblocrimbo-card/,
  each with CREDITS.txt / origins.json); setup.ps1 and setup_mac.py copy `characters/` whole; a character whose model
  file is missing is left out instead of hanging the race load. PC tested from that folder [confirmed].
- Blaze attack check: computer racers as Blaze attack with Amy's attack entry without errors [confirmed, log]; no
  picture of the head during the attack yet (the test cameras cannot show a computer racer from behind).

### 2026-12-19 (later): Blaze voice sources, audition page, player hookup
- Five community packs decoded (pak, ADX, nus3audio, CRI CSB with embedded WAV), duplicates and silence removed,
  136 clips sorted into Silver's events for the maintainer's audition (Desktop "Blaze voice audition", local only).
- char_slots.c gives every racer holding an added id its voices/<Name>/ bank (Silver's player); computer racers
  silent as in the game. Tested on PC [confirmed, log]: computer Blazes with a test bank voiced 7 boosts. Waiting
  for the maintainer's picks.
- 2026-12-21: the maintainer's 30 Blaze voice picks built into voices/Blaze (one folder per creator, credits,
  origins.json, levelled as Silver's); README Credits list the three creators. PC test [confirmed, log]: bank loads,
  boosts play her picks. Other events wait for their triggers (shared with Silver).
- 2026-12-21: merged main v0.15.5 (regression: Blaze via page 2 races, plain race unchanged). Voice events for every
  added character: jump, trick, damage, attack, finish (victory / place / defeat by place), select; tested on PC by
  log in a full race [confirmed]. Found: the results screen shows Amy's name and face for Blaze (open).
- 2026-12-21: gear-screen name plates (browse 819408A0, confirmed 81940224: same per-id table as the character
  card) show the added character's own plate [confirmed, PC pictures, Silver and Blaze]. Found: Silver's 3D preview
  on the confirmed card is Rouge's model (render = gltf; Blaze's native pack shows her own).


## 2026-12-21: custom music broke online rooms (Discord report)

- Report (Discord, 12-21): a room could not play once someone with custom music joined. Reproduced at once on PC
  with two self-driving copies (SR_AUTO_ONLINE, private relay): guest with a song in every My Music folder =
  DESYNC at frame 1 on every try, room back to Mode Select; same run without music = equal [confirmed].
- Cause: the compared state's race-phase word `801DFC80` (GAME_RACE_PHASE) was 0 on the music guest and 0x10 on
  the others at session frame 1 (desync-1-p*.bin, offset 0x8400). The custom title song changes how the title runs,
  so that game never set the word before the room [likely: cause of the title difference not traced]. Same kind of
  leftover as the racer records cleared at session start (2026-12-17).
- Fix (native_lobby.inc, session start): every machine sets the word to 0x10 (SR_TEST_STALE keeps the old way).
  music.c: music_pick() serves the original song while netplay_in_session(), so custom music is really off online
  (music.c decided that only once at start-up, before in-game Online existed).
- Tested on PC: guest with music 12,600 session frames, 0 desync [confirmed]; host with music 7,200, 0 desync
  [confirmed]; room log shows the game's own songs during the room. Not tested: devices, mixed old/new builds (an
  old music guest still fails), the Ready-disconnect cases that have no custom music.
- Test tool lesson: autoqa.py copied the exe over rr-test.exe and silently ran the OLD build when an earlier run
  still held it; the worktree copy now refuses to start then.

- 2026-12-21: results rows show an added character's own face (free cell of the face sheet painted by the renderer,
  rect patch 8192C874) [confirmed, PC picture, Silver and Blaze]; SR_IDSITES tool. Open: results names (no free
  cell on the name sheet), the minimap face.
- 2026-12-21 (user's report from playing): page 2 fixes. (1) Picking by hand failed: after each cursor move the game
  calls f_8193FB08 (set character) with the id it read back = the base, which overwrote the added id (stick on page 2:
  Blaze became Rouge); 8193FB08 now keeps the added id in that case [confirmed, scripted stick moves]. (2) The dark
  band slid away with the grid: our copy of the strip's band part is moved against the slide and listed last (parts
  later in the list are drawn behind). (3) Tiles are faces: `face = x y w h` (percent of the card picture), fitted
  whole, see-through around. (4) "?" centred on the plate. (5) The badge's cell is set on a flip back to page 1.
- 2026-12-21: Flame Lance (the maintainer's board for Blaze, OBJ + PNG) converted with tools/obj2glb.py to
  gear/Flame Lance/gear.glb (458 triangles, already in the boards' own space). A gear with its own gear.glb makes
  racers load a boardless racer file P<letter>NB[M] (the game's characters: default-gear file with the gear-node mesh
  sets taken out, racer_pack_strip_gear; added native characters: their pack without the graft). PC test
  [confirmed]: Blaze on Flame Lance (gear 43) loads PXNB and races; the board is not drawn yet (gear-only draw in
  the custom gear renderer is the Silver session's part; registry_gear_model(racer) names the gear).
- 2026-12-21 (user's report): name plates redrawn in the game's look (slanted bold capitals, character colour
  `name_color`, dark outline, long names on two lines; a missing capital = its small letter at capital height).
  Added gears get a gear card: picture rendered from gear.glb (gear_icon_render_glb) or `card = <png>`, and the name;
  hooks beside the Shoes' at 81940898 / 81940274 [confirmed, PC pictures: Psychic Wave, Flame Lance]. Flame Lance is
  drawn under Blaze in races (custom_gear_send from rr_anim.c on the game's gear node) [confirmed, PC picture].
- 2026-12-21: gear.ini `riders = <names>` now works for added characters (the game's rider mask knows 17 ids):
  81941728 char_slots_gear_rider decides by the racer's real character. Flame Lance is Blaze-only (user) [confirmed,
  PC: Blaze reaches it, Amy's list skips it].
- 2026-12-21 (user's report): (1) `default_gear = <added gear>`: the gear list opens on it when the character is
  confirmed (work +0x38 + seat 1 -> 2/3) [confirmed, log + picture]. (2) Select voice order: the game says a
  character's "selected" line at the gear confirm through f_8193FA1C(id, 6) (table 819EA180 + id x 9 + kind, the
  menu's voice bank), so added characters said their base's line; char_id_seen notes the racer at the 8 sites that
  fetch the id, 8193FA1C plays the character's own select line and skips the game's [confirmed, log]. (3) Trick
  lines at the landing: landed (state 8-13 -> 5 / 18 / 19) = trick line, failed (any other but jump / fall) = damage
  line [implemented; not yet seen in a log].
- 2026-12-21: user: "Blaze should not be a fly type" (seen in the race). Checked on PC with Silver (17, fly) and Blaze
  (18) both installed: racer +0xA40 = pointer to the character info row the race uses; Blaze's racer points at Amy's
  row (type 0 = speed), and her racer struct equals Amy's on the same gear [confirmed, RAM dumps]. Racer +0xBE = the
  gear's kind (gear record +4, +1 for Eggman), not the character type. Not reproduced: needs what the user saw.
  Lead for the air tank colours: roster.md's two 0x220-byte per-character "colour ramp" tables (REL data 1CB18, 1D370).
- 2026-12-21 (user's report): coming back to Player Entry after a race as an added character, the grid showed page 1
  while the racer still held the added id (cursor behaved as on page 2 until R then L). Now the screen opens on the
  page of the first choosing player's character (no slide), and each frame any choosing player found on the other
  page is moved to the same cell of the page shown [confirmed, PC pictures]. Open: user saw Blaze use fly rings in
  one earlier playthrough (not reproduced; her race info row is Amy's).
- 2026-12-21: animation comparison tool revamped (user: black views, then "revamp ... better and more accurate").
  tools/anim_compare: 60 fps recording data with per-id context (runs, usual length, ids before / after), plain
  names from the racer state, the added character placed as the game places it (on the game's board node 1, or
  node 0 for on-foot clips), clip restarted with the game animation and looped (the runtime's rule), hidden
  materials and gear joint / offset from motion-map.ini, the game's pose drawn as lines over it, automatic clip
  guesses (rest-pose joint pairing, 24 pairs for Sonic / Silver), scrubber, keyboard, progress, crash guards.
  Checked in a browser: all 26 ids select without error [confirmed]; the guesses are a ranking aid, not verified.
- 2026-12-21 (later, work in progress, NOT tested end to end): (1) trick voice: the success line only when a trick
  lands with rank A or better: hook 81877538 (the rank display's work gets the rank from racer +0x9FF), SR_TRICKRANK=1
  logs it; seen values 0, 1, 2, 4; TRICK_RANK_A = 2 is a guess, the value-to-letter table is not confirmed. The jump
  line also covers a ramp straight into a trick jump. No Blaze race with tricks logged yet (tr-4 raced without any).
  (2) Player Entry opened on page 2 on a fresh start: a seat with no character (id 0xFF) was treated as an added
  id; range checks added; a fresh start opens on page 1 [confirmed by log]. (3) L / R page prompts at the ends of
  the message bar (prompt_make, PAGE_MARKS 0x81AF8C00, strip parts 25 / 26): shown on page 1 [picture]; a first
  version froze on the page turn (part data at the old offset 4 * 25), fixed in code but not run again.
- 2026-12-21 (after the entry above): the work in progress tested on PC. Page turn with the L / R prompts: no
  freeze, 4:3 and 16:9 pictures [confirmed]. Trick voice in a scripted race, Blaze picked on page 2, AI driving, a
  game gear (one LEFT from Flame Lance): 5 jump lines on jumps, rank 0 landing silent, two rank 2 (A) landings each
  followed by a trick line [confirmed by log]; ranks 0 C, 1 B, 2 A, 3 A+, 4 S, 5 S+ read from the code at 81876E50
  [likely]. Not heard by ear. **Open:** on Flame Lance the AI-driven Blaze stayed 8th at about half speed with no
  jump and no trick in two runs (a human race on it was fine for the user): AI or gear data for an added gear id,
  not looked at. **User decision (same day): no pages; added characters go in rows on one screen, nothing shrunk
  without need, same for all player counts** - the page code and the L / R prompts are to be replaced.
- 2026-12-21 (evening): **Player Entry rows instead of pages** (user: multiplayer would fight over page turns;
  "logically placed rows that don't shrink things unnecessarily ... for all versions"). Third row of eight
  full-size tiles; rows 3 closer, cards +26, message bar +20, header untouched; stat stars found drawn at fixed
  places (8193FD74) and moved with the cards; dark band extended under the new row (user). Page code, L / R
  prompts and the random-on-Z change removed. Details: notes/custom-characters.md. PC pictures 4:3 and 16:9, full
  flow to a race [confirmed]; 2-4 players, online, devices not tested.
- 2026-12-22: the user's motion-map.ini from the comparison tool installed for Silver (26 ids; loads, he races
  [confirmed]). **Psychic Wave sunk in the track / invisible** (user): the gear model is 0.37 deep below its origin,
  the game holds its board node about 0.33 above the racer's base (0.17 in some animations), and a riding id marked
  "ground" put the figure on the base itself, the gear wholly under it. gx_draw_custom_racer now lifts figure and
  gear along the base's up axis by the missing height whenever the gear's underside would be below the base's plane
  (not on the card). PC pictures, six riding moments: gear on the track [confirmed]. The comparison page had no
  floor, so the sunk gear looked fine there: a solid floor at the racer's base added. Open (user's notes in the
  file): id 64 "stop at frame 40" (no key for an end frame yet), id 21 = the boost kick-off, wanted: Silver's flight
  clip (none chosen).
- 2026-12-22 (later): **Silver's animations driven as the game drives its own racers** (user: no standing pose,
  broken walk / jog / run / hop-on, no skid, Rouge's line in the intro, charge vortex beside the board).
  - Playback: custom_racer_send now sends the game's two-clip state (current +0x760 at frame +0x770, next +0x764 at
    +0x774, weight +0x77C; inside one clip in states 6-13 the fraction +0x778; frames run 30 a second) and
    gx_draw_custom_racer blends the two mapped clips and their places (ground / board). Before, only the next clip
    played on our own clock: the racer never stood still (66 was shown as the queued 67) and blends were cuts.
    The u16 at racer + 12 + 2 * clip is not a frame count (it reads clip + 40 or so): not used.
  - On-foot ids from a scripted human start (SR_ANIMREC with SR_RRANIM=1; stick 35 / 65 / 100 during the
    countdown): 66 stand (intro and countdown), 67 jog (stick 35 and 65 alike), 68 run, 69 stop with the board
    held in front (after 67, before 66), 70 hop onto the board (state 5), 74 / 81 the start-line shock (state
    26), 86 the intro pose. Map (pose sheets in the comparison tool, game against clips): 66 = WK 04 - Silver,
    69 = WK 21 - Shared held at its end, 86 = WK 02 - Silver (was WK 08, a tumble that laid him flat), 26 = BD 00.
    74 / 81 not mapped (default clip).
  - "ground" = the skeleton's root node 0 (X x g_gw[0]) instead of the plain base (rr_anim.c, one line).
  - voice = none in Silver's character.ini: Rouge's bank is the silent copy (1ZROUGE.DAT) [log].
  - **Added gears keep the copied gear's model number (record +5)**: the game looks things up by it; 78 / 79 put
    the jump-charge vortex beside the board and (likely the same cause) made the AI ride Flame Lance at half speed
    with no jumps. Ownership still uses the new flag. The boardless file is now chosen in char_slots_path by racer
    (letter + a gear with its own model + not gltf-rendered). Open: two racers of one added character, one on such
    a gear and one on the copied vanilla gear, would both read the boardless file.
  - Player Entry rows: the row cursor takes any clear stick lean (12 of 128, was 48) and remembers the last way
    (user: needed two cycles to reach the third row).
  PC pictures / logs [confirmed]: intro stand with the gear, countdown stand, jog, run; vortex centred; Blaze on
  Flame Lance AI-driven at 229 with an A-rank trick line. Not seen yet: the skid (69) and the hop-on (70) in a
  picture, sounds by ear.

## 2026-12-22: added characters follow a base racer; Silver and Blaze from the player's own Zero Gravity disc
- Problem: Silver (own skeleton, our renderer) needed a hand-picked clip for every game animation; many moments were
  wrong or frozen. Studied how others do it (notes local, `.local/reference/README.md`): a new racer stands in for a
  base racer and inherits its moves.
- Found: the game restarts a looping clip's frame at its own clip's length, so following that frame cut our loops
  short or repeated short one-shots (stand "with an end", hop three times): each clip now keeps its own clock
  [confirmed, PC pictures]. The Player Entry card figure used the race step counter, which stands still in menus.
- New: motion-map.ini `follow = own:base ...`: where the map names no clip, each of the figure's joints is carried by
  the base racer's node as the game poses it that frame (skin matrix of the base node, after moving the part onto the
  base joint). Silver on Sonic and Blaze (her Zero Gravity body) on Amy ride, jump and trick intact [confirmed, PC
  pictures, stick-driven]. Clip <-> follow changes are mixed by the game's blend weight [implemented, not judged].
- New: `attack_effect = psychic` (character.ini) and `gesture21 = ...` (motion map): in the attack state the figure
  holds its pose and thrusts both arms forward inside a cyan halo; the racer it hits gets the halo too. Seen only with
  the state forced for drawing (SR_TESTSTATE=21:560:620, SR_ATKSHOT=1) [tested that way]; a real attack, the base
  racer's own attack effect and the halo on a victim are NOT verified.
- New: `tools/zg_build_characters.py` builds both characters (body, all clips, board) from a Zero Gravity DATA folder
  with ninja2glb [confirmed: 451 clips for Silver, 458 for Blaze; both drawn in a race]. Output is the player's own
  data and never goes into git or a release.
- Open: an AI-driven Silver stayed slow and off the racing line in one run (a stick-driven run was normal) [not looked
  into]; float on Running Shoes; sounds; 2-4 players, online, devices; the launcher button for the builder.


### 2026-12-22 (later): launcher button "Add Silver and Blaze"
- New: Mods page > CHARACTERS AND GEAR has "Add Silver and Blaze..." (a Zero Gravity disc image) and "Use an unpacked
  disc folder...". They run `setup/add_characters.ps1`: it builds ninja2glb once with the setup's llvm-mingw, downloads
  Dolphin's DolphinTool once (pinned in setup/toolchain.json, unpacked with Windows' tar.exe), reads Image1-3.cvm into
  the tools folder (about 4 GB, deleted afterwards) and runs `tools/zg_build_characters.py` into the game folder.
- The builder got `--templates` (our settings files in `tools/zg_templates/`, copied only where none exist) and
  `--keep-gear` (a gear.glb already there, e.g. a shipped board, is left alone).
- Game: a `render = gltf` character without its character.glb is left out of the roster (so shipped settings files
  alone show nothing until the button was used).
- [confirmed, PC] From the user's USA disc image, through the launcher (off-screen, `SR_LAUNCHER_ZG=<image>`): both
  glbs byte-identical to the ones raced before, an existing gear.glb kept, the page shows the green done line.
  Not tested: Windows 10 (its tar.exe may not unpack 7z: the script then tells the player to extract with Dolphin and
  use the folder button), .rvz/.wbfs images, a PC without the game installed (message only), other regions' discs.

### 2026-12-22 (evening): Silver / Blaze fixes from the user's play test
- Stand (66) was `WK 05 - Shared`, which is not a loop (first and last pose 94 degrees apart): now `WK 04 - <Name>`,
  the character's own 1 s idle (seam 0) [confirmed, 12 pictures over one second].
- Clip 69 is the backwards walk and loops in the game; it was mapped "once", so the figure froze and slid: now loops
  [confirmed, stick held back during the countdown].
- Follow mode moved every listed joint onto its base node's joint, so quills / hair mapped to other head nodes were
  pulled out of shape. Now the first joint listed for a base node sets the move and the others keep their place;
  head joints 8-26 all follow node 9 [confirmed, riding pictures of both].
- Grid tile: only the lower half is trimmed to the plate (the game's faces stand out over the top); Silver's tile
  re-cut wider so his hand is inside. Card figure: scale 1.25, offset -0.3 (was 0.85 / +0.25), like the game's own.
- Open, reported by the user the same evening: base racer's voice after the race; level 2+ boost like Super Sonic;
  AI after the finish; Blaze's intro line; choppy clip <-> follow changes; other boards / bikes / skates; no Running
  Shoes for them; their own type on every gear.

### 2026-12-22 (night): added characters, second batch from the user's play test
- Type: the racer's type flags (+0xBD0 = 1 << type from the character info row, OR the gear's extra types) are set at
  818F2458; an added character read its base's row there (Silver on Sonic was speed type). `char_slots_type` gives
  its own `type` [confirmed, log line "Silver: type 1 (its base's is 0)"; rails / fly rings not driven].
- Base racer's finish line: the voice archive line is chosen at 8199E984 (line + character x 51); skipped for an
  added racer [implemented; the route runs to the results, not listened to].
- `boost_pass = <level>` (character.ini): from that gear level the boost attack passes through and still knocks down
  (the Shoes' pass-through path) [implemented, no attack driven]. Silver: 2.
- Voice event `intro` (animation 86 starts; falls back to the select line) [confirmed in the log for both].
- No Running Shoes for added characters (gear cycler, `char_slots_gear_rider`) [implemented, not looked at].
- Renderer: stage lighting (GX channel 0 ambient + enabled lights at the base racer's draw; `SR_CR_FIXEDLIGHT=1` the
  old fixed light, `SR_CR_LIGHTLOG=1`) [pictures: Metal City start tunnel and daylight]; a change of clip or between
  clip and follow is eased over 9 frames from the pose last drawn [implemented, pictures show nothing broken; the
  hand-overs themselves not judged]. Blaze: `hide_materials = 0 29` (the Zero Gravity wrist device).
- Found, open: the results list names an added racer by its base ("SONIC": name sprite table 819D7DA0 at 81823040).
- Open: level 2+ boost pose (Zero Gravity has no boost; no clip chosen), the game's own boards / bikes / skates under
  an added character (the whole game model is hidden today, its gear with it), AI after the finish, Blaze's attack
  (Wave's moves, sword, fireball).

### 2026-12-22 (late night): added characters, AI driver and the game's own gears
- Computer-driven Silver crawled off the line (about 50 km/h, 8th): the per-gear list at 81A86DD4 (#59) holds only the
  game's gears and added gears (43+) read past it. `shoes_side_gear` now gives an added gear its `stats_from` gear
  (`char_slots_gear_source`) [confirmed, PC: AI-driven Silver at 162-195 km/h on the track, catching up].
- An added character on one of the game's own gears: the base racer's model was hidden whole, its gear with it. Now
  the model is drawn with only its mesh sets on the gear node (2) (set lists cut for the draw in
  `gear_only_begin`, restored after) and the gear node keeps the game's matrix while the other nodes collapse
  [confirmed, PC pictures: Silver on gear 1, carried, ridden, trick]. `SR_CR_NOGEAR=1` old behaviour,
  `SR_CR_GEARLOG=1` the sets kept. Skates are part of the legs (no node-2 sets): nothing shows for them yet; bikes
  not looked at.

### 2026-12-23 (early): Blaze's attack, held items, a real attack route
- A scripted real attack at last: park the rivals just after the start (their CPU flag +0xBC = 0 at frame 5680) and
  boost every ~130 frames; Blaze hit a rival at frame 6168 (`SR_ATKLOG=1`). Before the start line boosting is not
  possible (racers are on foot).
- Blaze: base Wave (Wave's attack swing), `type = speed`, `attack_effect = fire` (the hold halo in fire colours,
  charge-aura profile 5, on her and on the racer she hits) and a held item: motion map
  `item = <state> <joint> <scale> <x y z> <rx ry rz>` draws `item.glb` (beside character.glb) unlit on that joint
  while the racer is in that state [confirmed, PC pictures of the attack: sword in her hand, orange halo on both].
  The base's own weapon is a mesh set on the hand node and is hidden with the body. The thrown second part of Wave's
  attack was not seen in the route.
- The sword model is a two-card cut-out made from "Fire Swords Concept" by zonked (CC0, opengameart.org); it is in
  the local content folder, not in git.
- Silver: pseudo state 200 (boosting at a `boost_pass` level while cruising) + `gesture200`: the forward reach of his
  attack, held [implemented; the boost camera was too far to judge it].

### 2026-12-23: added characters from native racer files (the game draws them itself)
- The glb route (our renderer following the base racer) kept needing per-case repairs. New route: an added character
  can bring native racer files from the player's own Riders-format disc image: `tools/import_racer.py <iso> <letter>
  <character folder> [--sets X] [--base NAME]` copies them to `<character>/native/`; character.ini `render = native`,
  `files = native`, `pack = native/<body file>`. The body file is composed with the base's gear per gear (as `pack`
  always was); set / attack files in the folder are served under the character's letter; missing sets are the base's.
- [confirmed, PC pictures] Silver (base Shadow) and Blaze (base Wave) from such files: card, start line, riding, a
  trick, a real attack each; drawn, lit and animated by the game on boards (added boards too).
- Limits found: body files split per gear type with separate gear models (not the original game's one file per
  gear) cannot be used whole, hence the composing; an animation set laid out for a changed game crashed the race load
  (C0000005 after reading it), so sets are opt-in; during Blaze's attack her textures are mixed up for its length
  (the attack pack's textures and her body's share slots) [open]. Skates and bikes not yet looked at on this route.

### 2026-12-23 (later): Zero Gravity bodies re-fitted as native racers
- Zero Gravity's character bodies are in the same Ninja model format as this game's racers, with vertices stored in
  the bind pose. `tools/zg_refit_racer.py` makes a native racer pack from one without re-modelling: the body's bone
  table is replaced by the base racer's (71 nodes), each mesh set is hung on the base bone its joint maps to, matrix
  slots in sets and skin weights are renumbered, and each used bone's inverse bind matrix is shifted so the part sits
  on the base's joint (the same placement the follow mode computed every frame). Sets on the body's board joint, on
  nodes hidden at first (other hand shapes) and the wrist device are left out. Textures go into the pack's archive.
- `tools/zg_build_characters.py --riders <the player's Riders .iso>` writes `characters/<Name>/body.pack`
  (Silver on Shadow's skeleton, Blaze on Wave's); `setup/add_characters.ps1` passes the game's own disc image; the
  templates are `render = native`, `pack = body.pack`. The launcher's "added" line looks for body.pack.
- [confirmed, PC pictures] Both as native racers: card, start line, riding, a trick, a real attack each; the game
  draws, lights and animates them, with the base's gear per gear and the added boards. The pipeline run through
  add_characters.ps1 gives byte-identical packs.
- Correction to the entry above: there was no texture fault in the attack; the close-up showed the character's real
  outfit and a rival in front of the camera.
- Not looked at yet: skates and bikes, hand shapes (Blaze's hands look heavy), 2-4 players, online, devices.
- Later the same day: Silver is fitted to Shadow's skeleton (Shadow's moves and attack; maintainer's choice), and a
  body that marks several hand shapes as shown keeps one per wrist (the third of the six) [confirmed, PC pictures].
- Re-fitted Silver (base Shadow) and Blaze (base Wave), more checks [confirmed, PC pictures]: a ride-on gear (gear
  0x22) and skates (gear 0x28) for both: carried at the start, ridden, drawn by the game; Silver's attack on the
  Shadow base. A gear the base racer has no file for (gear 0x26 forced by a poke) hangs on loading, as it would for
  the base; the gear list does not offer it. Blaze got her own stars (dash 2 3 4, limit 3 4 4, power 3 3 3,
  cornering 3 3 3).
- Results list name [open]: the names come from the sheet tex1_256x256_b2fa4848370a5ee8_038e246c9b4efd90_8 (row by
  the byte table 819D7DA0, read at 81823040); it has no free row, so an added racer still shows its base's name.

### 2026-12-23 (evening): results name of added racers; attack props of re-fitted characters
- Results list: each name is a 128 x 20 cell of the sheet tex1_256x256_b2fa4848370a5ee8_038e246c9b4efd90_8 (C4), by
  the rectangle table read at 8192AB30 (table r26 + base id x 16; patch 8192AB50 `char_slots_name_rect`). The sheet
  has no free cell: an added racer borrows the cell of a character that is not in the race, and the cell is repainted
  at decode with its name, set from the sheet's own letters (connected bright groups of each game name; B, P, F, Z
  are made from R, R, E and a turned N). gx_texture.c: `gx_sheet_painter`, `gx_sheet_changed` (sheets of formats 8
  and 9). [confirmed, PC pictures: SILVER, BLAZE]. `SR_NAMELOG=1`.
- A riding set (P<letter>O / S / B / P) carries the base racer's attack props, among them figures of the base racer
  itself drawn over the racer in level 2 / 3 attacks (seen as the base's upper body on the added character). The
  game asks for these sets under the added character's own letter. `zg_refit_racer.attack_pack` writes the
  character's own copies (`characters/<Name>/native/P_<set>`, served by `files = native`): every mesh set textured
  with a body texture of the base racer file is taken out; for Blaze the time bomb (texture bomb.gvr) is turned
  into a ball (its vertices moved onto a sphere) with a fire picture written into a 16-bit effect texture's
  layout. [confirmed, PC pictures of a real level 2 and level 3 attack (rings poked to 100): Blaze stays herself, an
  orange fire ball where the bomb was; Silver's level 3 attack runs]. The ball is faceted (the bomb's own pieces)
  and lit by the stage; the wrench of the level 1 attack and the flattened-racer pictures are still the base's.
- Note: the level poke alone (+0x102E) does not change the attack: the level is taken from the rings (+0xB98).
- Blaze's level 2 attack tool (texture renchi.gvr) is re-formed into a flat sword by `blade_points` (principal axes
  of each vertex list: thin grip at the thinner end, a guard, a blade tapering to a point, 72 % of the tool's length)
  with the fire picture [confirmed, PC pictures of a real level 2 attack with 45 rings]. The level 1 attack shows no
  tool for a re-fitted character (the base's is part of its racer model).
- Gear list: gear 0 is every character's own signature board (the base's for an added character: Blaze saw Wave's);
  an added character with `default_gear` is not offered it, and a gear whose rider mask (record +0) has one bit is
  not offered to added characters [confirmed, PC pictures: after Flame Lance comes High Booster]. `SR_GEARLOG=1`.
- A crash the user hit (C0000005 right after "the game reads ... native/P_O"): the set files were being replaced by
  a rebuild while that game was running (a file registered with its old size). Rule for agents: never rewrite the
  test folder's content while its game runs (check tasklist for roster-test first).
- Living fire: the fire picture of the re-fitted props carries a four-texel mark; gx_texture.c
  (`fire_texture_check`, `fire_textures_frame`) repaints a marked texture every frame with drifting flame colours
  and bumps its generation, so Blaze's ball and blade burn [confirmed, PC pictures: the pattern differs frame to
  frame]. The blade's grip is now the tool's wider end (the user saw it held by the blade) [not judged by me].
- Silver's riding clips: the first 39 parts of the base racer's board set are the clips themselves, the parts after
  them the attack figures; our Silver on that base plays the same clips part for part.

## 2026-12-22: Blaze's fire: sword grip, flames on sword and ball, boost flame and sounds

- The user still saw the sword held by its point. Measured: the hand (the prop's joint) is 16 % along the tool from
  its narrow end; the first version put the guard there, the second flipped the sword. `blade_points` now takes the
  joint and centres the grip on it [tested: PC pictures, the hand lies on the sword's lower part; her hand shape is
  open, so it does not close round the grip].
- Native-drawn added characters never got their attack halo: rr_anim_draw's "aura only" branch drew Super Sonic's
  gold aura instead (the yellow column in the user's picture) [confirmed by log and pictures]. Fixed.
- New: `boost_effect = fire` (a flame cone that leans back), flames on the burning props (blade and ball), a
  smoother fire picture, `boost_sound` / `attack_sound_3` (CC0 flamethrower recording, seconds 56-66 for the boost,
  3.8-8 for the ball) [tested: PC, scripted level 2 and 3 attacks, pictures; sounds only by the "effect sound" log
  lines, not by ear]. Details: docs/notes/custom-characters.md "Fire effects".
- Test note: `-Char 09` alone races Wave; Blaze needs `3640:DOWN,3646:-DOWN` in the route.
- Unproven: how it sounds, 2-4 players, online, devices. Silver's boost: no difference found in the clips; waiting
  for the user's description.

- Evening (user's test of the above): the base's voice before the countdown was sound line 0x13 (now muted,
  [confirmed by log]); boost flame and sound limited to level 3 and to boosts with air left (`boost_level`), the
  flame laid level; no halo on a fire attacker from level 2; the ball's solid shape is no longer drawn (flames
  only) [code path confirmed by log, no clear picture of the ball itself]; the "sword" was still a wrench with its
  jaw (read as a guard at the far end): rebuilt as pommel, grip, guard and pointed blade with the hand on the grip
  [tested: PC pictures]. The two CC0 sound clips are tracked (guard list OWN_SOUND, the user's decision).
  Agent note: a background job does not see the caller's variables; a run without SR_CUSTOM_ROOT races other
  characters.

## 2026-12-22 (night): Blaze's Shoes

- Asked for: Running Shoes for Blaze from her own boots, with the maintainer's Sonic run animation. Sonic's clips
  are checked against his exact skeleton, so retargeting was avoided: the builder writes a second copy of her body
  re-fitted on Sonic's joints, the Shoes' table takes rows from character.ini, and that body counts as Sonic's for
  the clips (docs/notes/running-shoes.md "Running Shoes of an added character") [tested: PC pictures, gear poked].
- Unproven: picking the gear by hand in Player Entry, its card (no slot yet), tricks and attacks on the Sonic
  skeleton with her base's animation sets, 2-4 players. Planned by the user, not started: Fly type on these Shoes,
  a phoenix form on flight ramps, her boost after her handheld game.
- Later: the first test picture showed the built-in run because the run folder had no `running-shoes/` (the user
  noticed; rule for all agents now: every test folder carries the user's custom files). With the clips loaded her
  legs follow them but spine and arms stay at rest: open bug, what was ruled out is in docs/notes/running-shoes.md.

## 2026-12-23: Blaze's Shoes, second pass

- The "stiff upper body" was my misreading (behind views of two racers at different places): in numbers her run and
  drift poses equal Sonic's [confirmed, logs]. Two load-matching extensions added while hunting it were removed.
- Fixed or added: her Shoes' card (her boots, her gear's name; it showed another gear's picture) [tested: PC
  picture]; Player Entry run loop for her [not seen: the scripted route did not confirm the gear]; fire cone on every
  Shoes boost without the Shoes' own boost effect under it [not seen in a picture]; test folders get the user's
  custom files. The user's "drift is backwards": not reproduced in numbers; could have come from the removed
  matching extensions [uncertain].
- The other session's look-back fix (animation 23 at speed keeps the run, main 3bafd5d6) reaches the roster build
  through the merge of origin/main.
- Later (2026-12-23): on her Shoes Blaze wears J.C. Thornton's Blaze model (the user's file, converted with Blender;
  local content), drawn on the Shoes' pose with her own bone lengths (`follow_bones = own`); her card shows that
  model's shoes in the Shoes' picture style. First tries: half the arms and shoes missing (mirror modifiers), then
  stretched shoes (parts moved onto Sonic's joints), a card without picture (2048 px textures) [tested: PC pictures].
- Later still: the user found J.C.'s whole model strange in the game, so the Shoes model is a hybrid (Zero Gravity
  head and tail on J.C.'s clothed body and shoes); the confirmed Player Entry card runs (two causes, see
  docs/notes/running-shoes.md); the fire ball's flame no longer stands upright. Drift "reversed": still not found.
- Third pass: her card runs side-on like Sonic's (three causes, docs/notes/running-shoes.md) [tested: PC pictures];
  no weapon on the Shoes (prop-less riding set) and no spin ball; drift side switched on the user's word; fur and
  coat colours matched; Z of her results name redrawn [tested: PC picture of the results list].
- Fourth pass: both Shoes cards centred and larger, Blaze's card placed like Sonic's; her fur colour matched after
  three wrong tries (docs/notes/running-shoes.md); lighter race model; the slow start read from the user's log
  (render side). Backwards walk with the skate gear's animation: not done, findings in the note.
- Fifth pass: the Shoes model is J.C.'s body with her own head only; blue fire ball and a small blue ball of fire
  in place of the hit sparks [tested: PC pictures]. Not reproduced: no model on the card with her board.
- Sixth pass: the Shoes model is J.C. Thornton's Blaze the Cat V2, whole (new tool tools/smd_to_glb.py)
  [tested: PC pictures].
- Seventh pass: V2 with her fur shells (I had taken them for flames and left them out) and open eyes; card shoes
  with fur, smaller; one small quick blue ball at level 3 and a blue boost flame on the Shoes at level 3; head set
  down on the board body [tested: PC pictures; eyes in a Blender render]. Two reports not reproduced (note).
- Eighth pass: the whole V2 figure is out (user); on the Shoes she is her own body again, with only the model's
  heels worn on her feet (`running_shoes_model_body`, body file 97 without boots in a race) [tested: PC pictures].
- Ninth pass: worn heels off (clipping); Shoes model = User8411-s7u's Blaze, colours fixed (linear factors) [tested: PC pictures].
- 2026-12-23: Wave's voice behind Blaze: the game's second spoken-line routine (8199EA78, 107 sites) was not skipped for added racers; now it is [confirmed by log: lines 05, 0C, 11, 13, 1E, 14 not played]. New voice event `land`. Cuff fur whiter.
- 2026-12-23: Blaze's phoenix form: Fly type on her Shoes (patch 818F2470), a flight figure drawn while state 0x13 with her fire round it [tested: PC log and pictures]. Her Zero Gravity voice from the player's disc (tools/zg_voice.py).
- 2026-12-23: Blaze on her Shoes: the model's body with her own Zero Gravity head drawn by the game (head-only body pack with the skinned mesh's other points folded away, `pin`) [tested: PC pictures].
- 2026-12-24: Blaze on her Shoes is one model again (own head at 0.9 size, same light as the body); fingers follow the game's hand shape, mouth follows her voice clip; Norberto3D's bird back [tested: PC pictures].
- 2026-12-24: Blaze: boosting on her Shoes hurts rivals (knockdown kind), tighter boost flames, the phoenix's feathers burn, her own Zero Gravity walk-up before the countdown (Amy's on skates) [tested: PC logs and pictures].
- 2026-12-24: phoenix take-off glitch fixed (joints posed parents first), thin fire outline; Blaze charges standing in orange flames without a spin ball or its sound, hair ruffled; Amy's walk-up on all her gear [tested: PC pictures, logs].
- 2026-12-24: Shadow's Shoes: Fly type, doom wings and dark outline in flight; only Sonic's boost counts as Power; Sonic boosts on rails (+40, slow fade); Sonic and Shadow keep speed out of a boost; two type words on the select cards [tested: PC pictures and logs, not by hand, not online].
## 2026-12-21: same-house devices played through the server (user test)

- User test of the custom-music fix (PC host + one device at home): worked, 14,232 frames equal, but the input delay
  was "horrible". Log: `[direct] seat 2: trying a direct link` never came up, room through the online server
  (33 ms each way), ping 67 ms, jitter 17 ms, automatic delay 10 frames [confirmed from the log].
- Cause [likely]: direct links only punched the public address the server sees; both devices share it and the
  router does not loop it back (no hairpin). Fix: LANSEAT broadcast on the home network + the seat's home address
  as a second PUNCH target (docs/notes/online-relay.md "Direct links", relay.c, lan_lobby.c). No server change,
  no NET_COMPAT change; old games keep the server path.
- PC tests (two copies, private relay): SR_TEST_NO_PUBLIC_PUNCH=1 + SR_DIRECT_NOLAN=1 = no link, all through the
  server (the user's case) [confirmed]; SR_TEST_NO_PUBLIC_PUNCH=1 alone = "direct link up on this home network",
  7,677 game packets direct, 4,200 frames equal [confirmed]; normal path + a NOLAN guest: link up as before, equal
  [confirmed]. Not tested: two real devices on a real router, phones, Switch, Mac.
- Seen in every run (also before this change): a guest's direct link drops once at session start ("no answer for
  1 s"), and comes back [uncertain why: probably the session start stalls the pump for over a second].

## 2026-12-22 · Chaos Emerald: 25-ring boost, 60-ring start, Limit Break in four parts (#107)

- **Asked for** (user, after #107: a boost at 40 rings makes balanced Super Sonic a chore): every Chaos Emerald
  user pays 25 rings per boost and starts with 60 rings, both as options that are on by default, and Limit Break
  gets its own switches so players can turn single parts of it off.
- **What was there:** one switch, `super_classic` (Limit Break), choosing between two number sets in
  super_tuning.h. Measured on PC before the change: balanced 40 rings a boost, Limit Break 18 (the gear's own cost,
  20000 fuel at 1100 a ring) [confirmed]. So the 25-ring boost has to act with Limit Break off; with Limit Break's
  cost part on the gear's own 18 stays.
- **Change:** `emerald_boost_25` and `emerald_start_60` (on by default) and Limit Break's parts `lb_speed` (speeds
  and the 200 / 300 ring levels), `lb_hold` (held boost, climb to 350 km/h), `lb_rings` (grinding, flying, smashed
  objects, spin turns, trick rewards) and `lb_cost` (the gear's own boost cost), all on by default = Limit Break as
  before; a part that is off uses the balanced numbers. One options byte (`SUPER_OPT_*`, settings.h): fixed by the
  host and sent in WELCOME byte 7, inverted bits in the recording header so older recordings replay as made.
  A change in the F1 menu during an offline race rewrites the racer's values at once (`super_tune_state`).
- **Found on the way:** online only the character Super Sonic used the Super tuning (`racer_uses_super_tuning`
  asked for the character or an offline race), so Super Shadow raced rooms on the original game's numbers. It now
  goes by the gear alone, online too. NET_COMPAT 50; a recording flag keeps the old rule for older online recordings.
- **Shown in:** F1 > Game rules (every platform), the PC launcher's Game page, the room's rules line in a session.
  The in-game Online lobby's Race Settings page is unchanged (its eight rows are full): a room uses what the host
  set in Game rules.
- **Tests (PC, Windows, this branch):** `tests/test_game_levels.c` (was stale: missing stubs added) passes with
  the new cases [confirmed]. `tools/test_emerald_boost.py`, scripted Metal City races on the generated online save,
  ring word sampled: Super Sonic and Super Shadow each start with 60 rings and pay 25 per boost by default; with
  both options off 30 and 40; with Limit Break 18 (the gear's own); Limit Break without its cost part 25; Limit
  Break's parts do nothing while Limit Break is off; a racer on a board gives 5,600 equal frame records with the
  options on and off [confirmed]. `tools/test_emerald_boost.py --online`, two self-driving copies through the
  in-game Online menu and a private relay, host Super Sonic, guest Super Shadow: default room; guest's own settings
  off (the room still raced the host's 60 / 25); host's 25-ring boost off, guest's on (both raced 40); host Limit
  Break without speeds and without the 60-ring start, guest with other parts off (both raced options 1D: 30-ring
  start, 18 per boost). In every room both machines logged the same options byte, the same boost cost and the
  same ring history for both racers, with no desync [confirmed]. The game's AI cannot drive these races: a racer
  with the CPU flag never pays rings on the Chaos Emerald, so player 1 is scripted.
- **Test tools:** `tools/test_online_room.py` no longer reaches a session on main in its lan / relay modes
  (`SR_LOBBY_TEST` was read only by the removed overlay lobby) and its direct mode loses sync at frame 1821, the
  vote-sound difference known since 2026-12-18 (same checksums). Not part of this change; the room test above
  uses `SR_AUTO_ONLINE` instead.
- **Not tested:** Switch, Android, iOS, Mac and Linux builds (shared code, not compiled here); the launcher page
  by hand (it compiles); a true offline race without `SR_ONLINE_RULES` (the unit test covers that path); real
  players. The user has not played it yet.

## 2026-12-22 · Online: a room stuck on the save notice after player 1 left mid-race

- **What was wrong:** in a room of three or more, when player 1 left in the middle of a race, the others
  finished, saw the results and the end-of-race menu (Back to Menu is chosen for the room) and then sat for good
  on the game's notice "Game Data saved successfully. Press the A Button to continue".
- **How it was found:** while testing a host leaving in a research build (branch `claude/state-sync`), the room
  stood still after the race; a picture of the stuck screen; a log of the menu task showed Back to Menu had been
  taken; counters showed the answering seat's A presses never reached the end-of-race code.
- **Cause:** the results list, the end-of-race menu and the notice listen to player 1's controller.
  `native_end_menu` passed the A of the lowest seat still here to the vacated seats, but only while the results
  list or the menu task existed (the notice is the card task 8196C8D4 in state 0x15), and `online_rules`
  silenced that seat like every other finished player, so its A never arrived at all (the results list only
  went by its own time-out).
- **Fix (netplay.c):** `end_lead()` names the answering seat; it is not silenced; its A goes to the vacated seats
  from the results until the menus are back (`past_results`). Nothing changes while player 1 is in the room.
- **Tested [confirmed, PC, 3 copies through the local server, lines of 0 / 150 / 80 ms, self-driving players,
  `SR_AUTO_LASTLAP=2`, player 1's window closed 10 s into the race]:** with `SR_TEST_NOLEADFIX=1` (the old
  behaviour) the two others opened the end-of-race menu and never reached a menu screen again (still in the race
  at frame 7,200, 7,182 checksums equal); with the fix they were back in the menus 293 frames after the menu
  opened, raced again and did the same after the second race (8,373 checksums equal). Unchanged: a room where
  nobody leaves (2 races and returns, 19,163 checksums equal) and one where player 3 leaves (2 races and
  returns, 11,820).
- `SR_AUTO_LASTLAP=2` is new (tests): every racer's first crossing of the line is the finish; the self-driving
  players never get round a lap, so their races did not end with `=1`.
- **Not tested / not known:** other devices (shared code, compiled for PC only here); real players. In the first
  try of the old-behaviour run one of the three games stood still while starting up, before any online code (its
  log stops during boot); the repeat ran. After a hand-over the menus wait ~16-20 ms a frame in this test,
  because the room keeps the input delay made for the old host's lines (seen before this change too; not
  touched here).
## 2026-12-22 · PC picture audit on frozen frames, Picture page, Running Gear look-back

- **Asked (user):** changing Reflections turned off "Extra details everywhere"; remove Sonic's look back on the
  Running Gear; sanity check every PC picture setting with proof that each change is visible; racers look ugly with
  the settings on (too glossy, or too dark and shadowy); make the Picture page more convenient.
- **Reflections:** the Reflections group reset the switch at every level change (settings.c). Merged to main 23deebee.
- **Look back:** animation 23 is asked for when Sonic brakes at speed (log: at 159 km/h); the Shoes showed the skate
  gear's own pose for it. Now only at a standstill or moving backwards (rr_run.c) [confirmed by log, not by eye].
- **Method:** `SR_AUDIT` holds one race frame and draws it again with each option (render_gl.c `audit_loop`,
  tools/picture_audit): 76 option lines on six Metal City frames and six night-track frames, RTX 3060, 1920x1080.
  Differences are per pixel on the same frame [confirmed]. Findings, numbers and what changed:
  docs/notes/picture-presets.md (racer mask, Modern racer light, bounce light, bloom, sun rays, shadow and occlusion
  levels, Speed lines, the graphics module's part).
- **Picture page:** day-track switch under Reflections, Dynamic resolution inside Upscaling, presets keep the matters
  of taste, linked levels, notes about the module. tests/test_pc_groups.c passes; page pictures taken.
- **Launch hint:** broken letters on the night track came from reading other memory as the menu font; now verified
  at every use, plain letters otherwise.
- **Still glossy (user picture):** with per-pixel racer lighting the game's shine (colour channel 1) drew as a thin
  streak down Sonic's quills, and Remaster light pushed it to white. Racers keep channel 1 per vertex; the Remaster
  highlight step and the neon grade are mostly off racers [confirmed on a frozen close-up with the user's settings].
- **Accepted** by the user on the Desktop test build, 2026-12-23 ("Looks good"); merged to main.
- **Not tested:** other graphics cards, macOS, split screen, DLSS and TAA in motion.

## 2026-12-22 · Hotfix candidate: custom-music and same-house fixes on today's main, PC + phone at home

- `claude/hotfix-online-music` = main 11768f1d + `claude/music-online-session` (the custom-music fix and the
  direct link between devices of one home network). Only this file conflicted in the merge.
- Built for PC and Android (arm64) and run as a room of two through the real online server: a self-driving PC
  host and the test phone (Galaxy S23 Ultra, Wi-Fi, the same router), which joined by itself.
- **Same-house link on real devices [confirmed]:** both logs show "direct link up on this home network", 26 ms
  round trip on the link against 32 ms (PC) and 49 ms (phone) to the online server.
- Two races in a row with the return to the menus between them, 4,864 checksums compared, all equal; the phone
  at 59 fps. The session ended when the test stopped the phone's app.
- Seen: the room's input delay stayed at 9 frames, worked out from the ping through the server (67 ms) before
  the direct link was up; the link itself would allow less. Not changed here.
- Not tested: a player with custom music in this combination (tested on its own branch on 12-21), the Mac, more
  than two devices, the Switch.

## 2026-12-23 · v0.15.6 · Online Fixes prepared (not released): compile check on every target

- **What:** branch `claude/release-0156` from main 50ac948e (= v0.15.5 + save notice, Chaos Emerald options, borderless
  fullscreen, PC picture work, PS5 alpha, custom-music and same-house online fixes). Version name proposed, not decided.
  NET_COMPAT 50: no online play with v0.15.5 or older, so all platforms have to come out together.
- **Compiled from 50ac948e [confirmed], all clean configures:** Windows, Android arm64 and armv7, Switch, Switch 2 (each with
  its online build). From the drafts on top of it (docs only): Linux (Ubuntu in WSL, clang), PS5 (Windows route, build
  kit 66c3091552b8, signed title folder made), No-PC runtime objects arm64 and armv7 (`claude/nopc-release-0156` = the
  v0.15.5 No-PC line e177011d + this branch, merged without conflicts).
- **Shaders:** gx.frag changed since v0.15.5 (racer mask, shine per vertex); all 48 Switch
  shaders report per_warp_scratch 0 and 113 phone / Vulkan shader modules validate (tools/test_vk_shaders.py) [confirmed].
- **Not built:** Mac and iPhone / iPad (only on the Mac). Not run: any of these builds; this was a compile check. The
  online fixes ran on a PC + phone room before the picture merge (entry 2026-12-22 above).
- **Found while preparing:** the Mac zip's read-me still said iPhone and iPad cannot race online, and the iPhone / iPad
  zip's said the same (wrong since v0.15.5): fixed in make_release.py. The No-PC version code has to be 40 or
  higher: the two PowerVR test apps (release-signed) used 38 and 39.
- **Zip maker broken since the PS5 import, fixed:** `make_release.py` stopped with UnboundLocalError (zipfile) for every
  flavor except ps5: an `import zipfile` inside the PS5 branch made the name local to the whole function. Found by
  making trial zips.
- **Waiting:** the room-start freeze fix (branch `claude/online-start-freeze`), the PowerVR fixes, Sandbox test, final
  zips, Mac and iOS.

## 2026-12-23 · Online: a game froze as the room started (frame mode carried into the session)

- **Report:** players, 2026-12-22 evening, v0.15.5, rooms of 3-4 (PCs and a Steam Deck): a game freezes right after
  the room starts, the others see a black screen or "connection lost"; several tries in a row, one race in between.
  Our own self-driving rooms had shown a copy standing still in the session's first frames twice that day.
- **Reproduced** [confirmed] with a loop that only starts rooms (`tools/test_online_start.py`, new): N self-driving
  copies on one PC through a private relay, good when every copy logs a menu screen after "main menu reached".
  On main (11768f1d): 50 starts of 4 copies, two loops side by side: 1 start froze (two of its four copies stood
  still); a room of 3 with one slow copy (`SR_TEST_GAME_LOAD_MS=20`, default frame rate Auto): 1 of 6; a room with
  one copy on the 30 fps setting (`SR_FRAMERATE=2`): every start. The frozen copy's log ends the same way each
  time, and as in the earlier sightings: `[net] frame 1: main menu reached`, `[net] the game is held over 1 s`,
  then `[det] retraces handed over 0 ...; held: main running ~5000 (of 0 checks)` every 10 s.
- **Cause** [confirmed]: offline (and in the Online menu) frame_pacing.c drives the game's own 30 fps mode: a game
  that is a retrace late gets `GAME_FRAME_MODE` = 1 and `GAME_FRAME_SKIP` = 1 for the next iteration (Auto and 60),
  the 30 fps setting keeps the mode on always. A room starting from the menus turns fixed game time on in the
  middle of the run (native_lobby.inc `live_poll`), the frame end then takes its fixed-time branch and the pacing
  never runs again, so the mode stayed as that last iteration left it. In that mode the game's frame end waits for
  two retraces (the count loop at 800061C8, then VIWaitForRetrace), and since 22aef5b3 (2026-12-17, in v0.15.0 and
  later) a session hands over one retrace per frame end except to the count loop: the second wait never ends. No
  backstop in a session, so the game stands still for good and the room waits for it. Only a game's first room
  after it was started can be hit (fixed game time stays on afterwards), and a game started with fixed timing
  (recordings, replays, "Upload my Time Attack runs" on) never.
- **Fix:** frame_pacing.c `pacing_hand_over`: at the first fixed-time frame end after paced ones, the game's frame
  mode and skip flag are switched off and the steps value set as a paced iteration that keeps up leaves it. It is
  the frame end in which the session starts, before the session's first checksum, the same point on every
  machine. A game on fixed timing from its start never gets there (recordings and replays unchanged).
  `SR_TEST_NOPACEFIX=1` keeps the old behaviour for comparison runs; the log says
  `[pace] game time takes over with the game's 30 fps mode on (...)` whenever a machine entered that way.
- **Tested** (PC, Windows, one machine, minimized copies, private relay; other copies of the game running at the
  same time): with the fix 94 starts in the same loops, none bad: 50 of 4 copies, 14 of 3 with the slow copy (3
  copies entered with the mode on and started), 10 of 3, 6 of 8, 14 of 4 on lines of 20/35/50/80 ms. The 30 fps
  copy: froze with `SR_TEST_NOPACEFIX=1`, with the fix it started and raced to the finish (2,400 checksums equal).
  One normal room of 4 through a race: every checksum equal on every copy (2,398-2,400 each), 4 finish lines, the same places
  everywhere. Old behaviour plus `upload_runs=1` on the 30 fps copy: 4 of 4 started,
  one of them followed through a race (2,396 checksums equal).
- **Not tested / not known:** other devices (shared code, built for PC only here); real players and real
  networks. That this is what the players hit is [likely], not proven: no log of theirs was read. A frozen
  player's bug-report zip would show it (the three log lines above, right after "main menu reached").
- **Also seen, not fixed:** 2 of 200 boots under that load, a copy hung while booting (log stops at 59 lines, about
  10 s in, before any online code): every guest thread's host thread waits in `handoff` (sched.c) under
  `hle_OSLoadContext`, one of them inside a timer interrupt's thread switch (`run_decrementer`). The same thing as
  the "stood still while starting up" of 2026-12-22. Its own problem; stacks kept outside the repo.

## 2026-12-23 · v0.15.6 prepared: the room-start freeze fix goes in (user's decision)

- `claude/online-start-freeze` 9aa36065 merged into `claude/release-0156` (not into main) after the user's yes; only text
  files conflicted. Built again from the merge 5c10547c [confirmed]: Windows, Android arm64 / armv7, Switch, Switch 2, Linux,
  PS5, No-PC runtime arm64 / armv7. Not run.
- Mac (M1 Pro, macOS 27.2.1), 825f85f5: the Mac game and the unsigned iPhone / iPad app both compile, but **the Mac game
  crashed at the first picture** ("post-process shader link error") [confirmed]. It happens
  as soon as a picture effect is on; the default settings ran fine. Cause: the racer mask (e96a4ac7, new since v0.15.5) made the final picture
  shader read 17 textures; macOS allows 16 per shader, counted by sampler, so sharing a unit was not enough.
  Fix (render_gl.c): where the limit is 16, the mask is read through the neon streaks' sampler, as the binding code
  already meant; the link error now prints the driver's text. Other systems compile the same shader as before.
- Tested after the fix [confirmed]: Mac, Metal City with the AI driving, High picture values (neon 68, and again with neon 0 so
  the mask is really used), minimized: no errors, 60 fps (lowest report 57), racer neither dark nor shiny in the pictures
  at frames 5700 and 7000. Linux on a software renderer with the effects on: shaders link, no errors in 75 s. Windows: compiles,
  not run. iPhone / iPad: compiles (it uses the Vulkan renderer, not this file), not installed or run.
- Left as it is: on a Mac the mask is off while neon reflections are on (High has them on), so there the racers still get
  the scene's shading.
- **PowerVR fixes in (user: yes).** `claude/nopc-pvr-fix` 3faec1f0 (touch icons in rows, atlas 1928x1156 instead of one 4118-wide
  strip: start crash on GE8320) and 25691d2a (EFB image made to measure where every pass covers it all, #45) picked onto the release branch as
  d9c73259 and b9d3a5d5, so the normal Android app gets them too. Conflicts were the PS5's `vk_scale` (3x / 4x): the new
  cap uses it, and without `SR_VK_FULLAREA` / PowerVR the image stays at its largest size as before.
- Tested [confirmed]: every PC target and the iPhone / iPad app compile from b9d3a5d5. All 11 icons cut back out of both ABIs' atlas equal
  their PNG. S23 Ultra (Android arm64), perf test race with `SR_VK_FULLAREA=1 SR_VK_QUADCLEAR=1`: EFB 1547x792, 60 fps, race picture and
  touch buttons right; normal mode the same. GPU 13.2-13.8 ms per race frame with the new size, the old size and in normal mode, so **no
  speed gain shown on this phone**.
- Not tested: a PowerVR phone, a 32-bit phone, the No-PC app, a resolution raised in the menu while in PowerVR mode, iPhone / iPad (compiled only).
- **PC + S23 room test of b9d3a5d5 [confirmed]** (real online server, PC host Sonic's Shoes, phone guest Shadow's Shoes): direct
  link on the home network up in both rooms (10-33 ms), room on track 3 10,830 checksums and Metal City room 5,010, all
  equal, the Metal City race finished on both and the room went on to a second race; phone 60 fps. On the first track the
  self-driving players never reached the line (stuck on walls), so that race was not finished.
- **Mode Select in a room had an empty row (user picture, S23).** Cause [confirmed]: the game gives each row its place once,
  when the menu opens (item +0x61, 81917A58), closing the gap of a locked Mission Mode; the room then swaps the host's save in under
  the open menu. Guest unlocked + host locked = gap; the other way round, by the code, two rows on one place; the cursor
  (placed every frame) a row off. Fix: `mode_row_place` (netplay.c, hook 81917AC0) applies the same rule every frame.
- Also: net_connect and the wait for the first inputs froze the picture on that menu for up to 1.7 s on the phone. The black
  "Loading online multiplayer" screen now goes up 4 frames before and leaves once the first inputs are through. A first version
  that covered the menu up to the track vote was wrong (the host picks the kind of race there) and was not committed.
- Tested [confirmed]: two PC rooms (Mission Mode poked unlocked on the guest only / on the host only) and PC + S23 with the phone's own
  save as guest and as host: same rows on both, cursor right, loading screen shown, checksums equal (600-1,200 per room).
  `SR_AUTO_MENUWAIT` (new) keeps a self-driving room on the menu. Not tested: iPhone / iPad, Mac, Linux, more than two devices.
- **Final files made (not published):** eight setup zips from 0a38e45d (Mac and iOS on the Mac), the two No-PC apps from 8d75cd61
  (code 40, same signing certificate as v0.15.5). Every zip opened: right version, NET_COMPAT 50, no game data, no file missing against v0.15.5.
- **Cold Windows Sandbox from those zips [confirmed]: PC PASS (2 min), Android PASS (3 min)**, each also in a folder with
  spaces. Installing only: the installed games were not started. The No-PC apps were not run on a phone.
- Offline, the background of Mode Select ends in hard edges on wide screens too: not an online fault, not changed.
- **RELEASED v0.15.6 · Online Fixes (2026-12-23, user's OK).** main fast-forwarded to 82da9aab and tagged there; ten zips on the
  release page (SHA-256 compared with the local files), the automatic Discord announcement went out, v0.15.5's page points to it, both easy-read
  guides republished, website updated (gh-pages). The zips' VERSION says 0a38e45d: only docs changed between it and the tag.

## 2026-12-23 · Story Mode picker: player 2 was dropped (split screen)

- User report. Reproduced on PC (main 3ba92066): player 2 joins the story's Player Entry, the race starts in 1P [confirmed].
  The story manager (8193B84C) sets one human (8021B8C8 / 8021B8C4 = 1) and makes racers 2-8 CPU; the original story is 1P only.
- Fix (`runtime/src/story_pick.c`, branch `claude/story-split`): player 2's pick is kept at Player Entry's end (8193F6C0) and set
  after the story's racer loop (racer 2 human, both counts 2, 8021BB74 = 1). A main opponent in racer 2's place (race header +3 = 1)
  becomes racer 3 (8193BE04). The win check's racer (8193BE28) is whichever player finished, so either one's win counts. The
  two-player HUD (818201C8) opened the pause menu over FAILED / Retry?: it lacks the 1P HUD's 81A16CCE != 3 test (8182202C).
- Tested on PC, scripted, Heroes race 1 with 1 lap: both drive; a race finished with both players: results, save, scene, Player Entry
  for race 2; player 1 or 2 alone finishing gives no FAILED (the race waits for the other player); all CPUs ahead: FAILED, Retry = Yes
  brings both back; opponent moved (Jet put in entry 1 by a poke); one player as before.
- Later the same day, 3 and 4 players (user request): every player's pick and pad is kept at 8193F6C0 (the menu's story exit
  81915220 hands the pads out again, opener first). A main opponent in a player's place moves to the first racer behind the
  players; with four players in a four-racer chapter that is a fifth racer.
- Three things a split-screen story race needed [confirmed, watched counters]: (1) a win ends the race phase (8193C384), so the
  win waits until every player is in, unless the goal is not the finish line; (2) with four views race setup sets +0xBD = 0 for
  every racer past the players (8183BF78), so CPU finishers counted as players (81A16CB4) and the clock stopped at the fourth:
  story keeps them CPU (8183BF70); (3) the panorama's zone-table guard (818129EC) now covers story races with 3-4 players.
  Online 4-player rooms with 8 racers go through the same setup code (2): not changed and not checked here.
- Tested on PC, scripted, Heroes race 1: 3 and 4 players, story opened by pad 2, pads 1 + 3 only; one player wins while the others
  finish a minute later (clock runs on, right times); all lose: FAILED / Retry?; 4 players + moved opponent (5 racers), results.
- NOT tested: later chapters and Babylon, "beat the opponent" goals for real, Switch / Android builds and speed with 3-4 views and 8
  racers, hands-on play.

## 2026-12-23 Local Network: a host address with letters and a port (Discord request)

- Was: the native field took digits and dots, lan_lobby_join used inet_pton and always port 7778, so a server name could not be
  typed or found. Now names and `:port` (lan_address.h), looked up on a helper thread (15 s limit); the picture shows the
  end of a long address. The room and its race share one socket (lan_lobby_take_game), so one forwarded port is enough.
- Tests: tests/lan_address_test.c; `SR_AUTO_LOCAL=1` on a `SR_AUTO_ONLINE=host` copy and `SR_AUTO_LOCAL=<address>` on
  `join` copies drive Local Network by themselves. Three PC copies, one through a one-port forwarder by name: race phase E at
  frame 1378, 7,800 frames equal [confirmed]. lan_lobby.c compiles for Android 64 / 32, Switch and Linux.
- NOT tested: real servers or tunnels, hand typing.
- Same day, the delay: these rooms used a fixed 4 frames. The host now pings guests ten times a second (PING with a time stamp,
  answered by PONG; older games ignore it). Forwarder with 100 ms each way: old delay ~600 frames in 75 s (40 ms wait per
  frame), new 16-17 frames of delay and 2,400 frames [confirmed].
- First rule (median above 50 ms = far) was wrong at home: PC + S23 on one Wi-Fi got 14 frames, the phone was still loading
  (median 67-100 ms, real ping 5 ms). Now the quickest answer decides (`best`, line at 70 ms, far only after 30 slow answers):
  S23 4 frames; PC on full load with 0 / 20 ms 4 frames; 70 ms 9 frames; 200 ms 16 frames [confirmed].
- Names ending in `.local` are not reliable on the S23: the phone's own lookup found the PC once, then timed out (ping too).
- The host's room did not show its address since online moved into the game's menus (v0.15.0); a row "Address <ip>" is back
  (pictures on PC, room of two still equal) [confirmed]. It is the default route's address, so not a VPN's.
- S23, touch pad and its own keyboard: "10-0-0-32.sslip.io:7778" typed key by key, joined the PC, 4 frames, equal [confirmed].
  A wrong name read "Connection lost": live_connection_lost_why printed the lobby's text after live_exit had cleared it; it
  keeps a copy now.
- v0.15.7 prepared on `claude/release-0157`: version texts, guides, progress card. NET_COMPAT stays 50, so v0.15.6 can join.
  The PowerVR fix below is merged into it too (user: next release).

## 2026-12-23 · PowerVR phones: race graphics prepared at the first start (#45)

- Reporter's logs of v0.15.5-pvr-fix2 (Redmi A3, GE8320, 0.75x): the made-to-measure EFB is in use (827x396; GPU 7-10 ms in
  menus, was 22-24). The one race still lacked most of its scene: 13 new pipelines, 1.4-2.0 s each, one after the other, while
  about 96 % of the draws were left out [confirmed]. The second start had its 15 recorded pipelines ready in 61 ms.
- Fix (branch `claude/pvr-first-start`): a shipped list of 79 graphics states (`vk_pipe_list.h`), recorded on PC from one AI
  race per track (all 16, 1 minute each) with the new `SR_PIPE_STATES`; it holds all 23 pipelines of the reporter's logs. On
  PowerVR the helper thread builds it from the first start on, the most drawn first; the overlay says how long is left.
- Tested on the S23 made to behave like the Redmi (single-source blending, background pipelines, 1.7 s added to each new
  pipeline, empty cache), perf test's demo race from about 55 s after the start: draws left out 7.0 million without the
  list, 28,000 with it. Second start: 81 of 81 ready in under 0.1 s. PC, Android 64-bit app; 32-bit Android and Switch 2:
  the changed files compile only.
- The message also shows over the start-up tip now (menu.cpp; it hid every notice before).
- NOT tested: any PowerVR phone, the 32-bit or No-PC app, 2-4 player split screen and story states in the list.
- Not solved by this: the Redmi's race speed (GP thread 27-38 ms per drawn frame, GPU 19-31 ms; 16-22 fps drawn).

## 2026-12-23: RecompLauncher support brought up to its current guide

- Before: only the PC zip carried `recomplauncher.json`, the setup step printed nothing, every update asked for the disc, Play
  opened our launcher window, and the setup wrote outside the game's folder. Branch `claude/recomplauncher-standard`; how it
  works now: docs/notes/recomplauncher.md. No game code changed.
- Tested with a script that runs the manifest's steps as RecompLauncher does (stdout piped, folder with spaces) [confirmed]:
  Windows: full setup 105 s with the downloads already there, wrong disc, no disc, second run 0 s, update without the
  disc 5 s, stopped setup (not seen as finished, the next one works), Play, the launcher choice, settings read by the game.
  Linux (WSL, zig from its cached downloads): full setup 119 s with a copied disc, second run, update 2 s, stopped setup, Play
  to frame 600 without a window.
  The manifest has 0 schema errors.
- NOT tested: RecompLauncher itself, a Mac (it was off), a Steam Deck, RVZ through this path, a first download of the tools.

## 2026-12-23: RetroAchievements on PC and Original Rules

- User: start on RetroAchievements for PC; Original Rules as a switch on the main menu, right of the modes, in RetroAchievements' look;
  the built-in features should count if they can. Branch `claude/retroachievements`; how it works: docs/notes/retroachievements.md.
- Found on the way: the set's addresses are the GameCube's, but the race module lies elsewhere here (81800000, not 803FBD00), so
  a plain copy of memory would have read the wrong place for every racer value. `console_byte` translates. [confirmed]
- Tested on Windows, scripted, with a pretend server and a made-up set [confirmed]: sign-in, a refused sign-in, unlocks from main memory, from
  the module and through a stored pointer, with Original Rules on and off; a cheat pauses; memory equal signed in or not for
  5,785 frames; Mode Select: right, A, left / B, the game's cursor stays; two private online rooms with the switch on at the host / at the
  guest: same rules on both, no desync. Linux (WSL): builds. Switch and Android: the changed files compile.
- NOT tested: the real site, its 78 achievements and whether it knows the disc's hash; typing by hand; a Mac (off); split screen.
- Same evening (user: "Build all of it"): RetroAchievements' own pop-up: slide, badges, gold for a finished set, the game's ring sound; badges
  in the list. Tested on Windows with the pretend server: pictures of each, the ring heard in two compared recordings (menu, race) [confirmed].
  Linux: builds, signs in. NOT tested: real badges from the site, by ear, hands-on.
- Badges had been stretched to 80 and shrunk to 40 units; now their own size, equal to the site's pictures on every pixel (one real badge and its grey one,
  2560x1440) [confirmed]; the finished set shows the game's icon. The Riders set's own badges are not seen yet (needs the user's sign-in).
- The user's first real sign-in worked, but the site has no achievements for the USA disc: its set is for the European one
  (docs/notes/retroachievements.md) [confirmed]. The page now says so, and names the mod that pauses unlocks. User: the switch on
  Mode Select smaller and higher, a scrolling list under it, locked first in grey, unlocked last in colour. **Tested** on Windows with the
  pretend server: 78 achievements scrolled to the end and back, a long text, 4:3 / 21:9 / Fit to screen, the USA answer.

## 2026-12-24: our own achievements, one list per save

- User approved the drafted list and asked for: the two cups on Running Gear, all Storm / Wave / Jet missions, all gold + the Chaos
  Emerald gear together, junk and the gears built from it, a separate list for each save, some secret ones like Sonic 3 A.I.R.
  56 in all; rules, addresses and the list: docs/notes/achievements-list.md. Code: own_ach.c (new), the shared part of achievements.c.
- Found by the tests: (1) GAME_RACE_PHASE is 0xE in only some races of a cup, so races 2-3 were missed; a race now begins when the racer
  lines up (state 1); (2) a save with unlock codes has the all-gold flag without medals: the medals are counted; (3) gear flags are not gear
  numbers (places 0-24, 40-49, 70-75); (4) the date in a save is when it was last saved, not made, so each autosave started the list again;
  now the play time decides. GAME_TOP_MODE is the number of racers: 1 in Time Attack too, not only in the menus.
- **Tested** on Windows, scripted [confirmed]: saving again keeps the list, a new save in the same slot and another slot get their own, going back finds the old one, read back after a restart; stories, cups, missions, junk and
  repairs through written save values, all gold and the emerald gear in the same moment; Storm 0-39, Wave 40-79, Jet 80-99 (pictures of Mission
  Mode); finish, win, led every lap, no boost, full air, Shadow's Shoes, 100 rings, turbulence, a rail, a Time Attack run; nothing with a cheat
  on; a whole Heroes Cup on Sonic's Shoes, five races with the game's own autosaves between.
  Game memory equal to the build before for 7,000 frames; the only thing an unlock changes is the sound memory (its ring sound). The changed files compile for Switch, Switch 2 and Android.
- NOT tested: hands-on play, phones and consoles, an online room, split screen, a real mission or repair, the Babylon cup, tag and survival wins, the
  Power, knock-down, trick X, perfect start, flying and comeback ones.

## 2026-12-24 · The settings menu over the start-up logo screen (user request)

- `overlay_input` returned early while the start-up tip was up, so the menu button did nothing there. Now holding it
  opens the menu over the tip, also in its locked 3 seconds; the tip waits underneath (no 15-second end) and comes
  back when the menu closes, skippable at once. The panel sits at the screen's left edge there too.
- [confirmed, PC, scripted with pictures]: open while locked, a page used, still open after 15 s, closed back to the
  logo (the logo moves beside the panel while it is open), A starts the game; the menu later in the game, and after the tip ran out by itself, does not bring the logo
  back; 1720x720 with Fit to screen. Same code on the other devices, not run there.

## 2026-12-24 · Running Gear: 15 % more of every stat, 15 % more air used (user request)

- One rule for the whole category (`running_shoes.h`), applied at the end of the game's stat constructor and to the step's steady air drain
  (`shoes_gear.c` `rs_stats_built`, `rs_air_drain`); numbers and addresses: docs/notes/running-shoes.md. The tank keeps its size, else the extra
  air use would cancel out. Off with Original Rules and in older recordings. NET_COMPAT 51 (was 50): no rooms with v0.15.7 or older.
- [confirmed, PC, scripted]: Sonic's and Shadow's Shoes, same runs with and without: top 162 -> 186, boost 200 -> 230 km/h reached, riding 480 -> 552
  air a second, a boost 22,000 -> 25,300. Game memory of a race on a normal board equal to the build before for 7,717 frames. A two-player room with
  both Shoes and random driving: 2,400 frames into the race, all checksums equal. Original Rules: the skate gear's own numbers.
- The changed files compile for Switch, Switch 2 and Android. NOT tested: hands-on feel, drifting and tornado air measured in a race (set by the
  same percentage), off-road, courses at the higher speeds (corners, ramps), any phone or console.
- Lesson: after a change in `patches.txt` run `tools/recomp/gcrecomp.py` before ninja; ninja alone kept the old game code and the first run showed no change.

## 2026-12-24 · Running Gear retuned, three level achievements, the list goes round and shows in the pause menu (user request)

- Running Gear: +10 % stats and +20 % air (tried first: 15 / 15 and 12 / 20, never released). [confirmed, PC]: top 178, boost 220 km/h at Lv. 1, riding 576 air a second, a boost 26,400.
- "Fourth Gear", "High Five", "Only Way Is Up" (59 in all). [confirmed, PC, rings set by the test]: levels 4 and 5 unlock; a win after losing a level gives nothing, a win without does.
- No secret achievements after all (user): all 59 show their name and what to do. A two-player room with both Shoes (at 12 / 20): 2,400 frames, all checksums equal.
- Lists go round; a held stick stops at the ends. The small list beside the pause menu: docs/notes/achievements-list.md. [confirmed, PC, pictures]: 4:3 picture in a
  16:9 window and in a 4:3 window; right, down, round both ways, B back to Retry / Quit / Cancel, which still move, START back to the race.
- The changed files compile for Switch, Switch 2 and Android. NOT tested: hands-on, split screen, phones and consoles, the cursor sound by ear.

## 2026-12-24 · Hill momentum for Sonic's and Shadow's Shoes (Silver/Blaze branch, user request)

- Riding without a boost: descents add speed past top speed, climbs cost it, the flat only fades it (docs/notes/running-shoes.md). [confirmed, PC logs, Metal City,
  both]: 178 -> 232 km/h on the first descent, then fading on the flat and faster on the climb. First try also sped up a boost downhill; fixed.
- The user found it far too strong by hand: down 1.6 -> 0.55 with a taper, up 0.6 -> 0.3; the same descent now peaks at 192 [confirmed, PC log].
- NOT tested: the softer numbers by hand, other tracks, online. The numbers are ours by feel, not taken from the Frontiers mod the user named.

## 2026-12-24 · Shadow's wings: right way round, on his card; Player Entry figures back in their boxes (Silver/Blaze branch)

- User: "the wings are flapping backwards". Cause: posed for a standing body, he flies leaning 70 degrees. Rebuilt; feathers trail, beat is up and down. [confirmed, PC pictures]
- User: thinner-looking aura, and X on Shadow's shoe card for wings in every boost. Both in. [confirmed, PC pictures; card, boost on / off, ramp]
- User: the figures on the confirmed cards sat too high. The cards had moved down 26 pixels for the third row of tiles, the 3D figures had not; now they do
  (gx_render.c, `char_slots_card_dy`). [confirmed, PC pictures: Sonic, Shadow, Blaze, player 1]
- NOT tested: players 2-4's figures, online, by hand.

## 2026-12-24 · Shadow's wings held open with black drops, grind boost view, Sonic's card after Shadow (Silver/Blaze branch)

- User: Sonic's body gone from his card, shoes in the wrong place. Only after another racer had been confirmed before him: the card kept that racer's
  view for up to a second. Now measured afresh for each pick. [confirmed, PC pictures: Sonic after Shadow, Blaze, Jet]
- User: wings like in Shadow Generations: held, not flapping, dripping black. Rebuilt with our own script; the wing model stays the one given. [confirmed, PC pictures]
- User: a sudden wider view when boosting on a rail. [confirmed on a computer racer's rail; NOT by hand]
- NOT tested: online, split screen, by hand.

## 2026-12-24 · Hits in the air and on rails, dearer boost, rail boost shockwave, start colours (Silver/Blaze branch, user requests)

- User: some hits still don't register. Cause: the game only tests a boost while both racers ride on the ground. Now jumping, tricking, flying and
  grinding count on both sides; rivals in the air are knocked down where they land. [confirmed, PC logs: rivals forced in states 5, 6, 7, 18
  and two ordinary hits; Sonic boosting on a rail INTO a rival not seen]
- Boost press 44 % of the tank, start charge colours for all, thinner wing outline, wider view in flight. [confirmed, PC logs and pictures]
- Rail boost: the view snaps wide with the camera close, ring + ripple, deep boom. [confirmed, PC pictures and sound file, played on the road;
  NOT on a real rail by hand]
- NET_COMPAT 63. NOT tested: by hand, online, split screen, phones and consoles.

## 2026-12-24 · Hold to boost, boost gauge, shockwave for all Running Gear (Silver/Blaze branch, user requests)

- User: boost should work like Sonic Frontiers: held, and as long as any air is left; a tap gives 1.5 s at its air cost. Replaces the 44 % price
  of the same day. [confirmed, PC logs: tap 90 steps, hold until release, empty bar stops it, a held button on a rail]
- User: it is a boost gauge: no red, DANGER!!, alarm or shaking. All hung on "less air than one boost costs". [confirmed, PC pictures and sound,
  before / after; shaking by code only]. Ordinary boards keep all of it and boost as before [confirmed, same run on both builds].
- User: shockwave and boom for all Running Gear; Sonic far away in a rail boost (the camera pull is out). [confirmed, PC pictures: Sonic, Shadow, Blaze]
- NET_COMPAT 64. NOT tested: by hand, online, split screen, Shadow's boost in flight, phones and consoles.
- Later the same day (user, after playing it): boost use 33 -> 44 % of the tank per two seconds; a press is remembered 12 steps (quick taps
  by hand started nothing; not reproduced with scripted taps of 1-3 frames, so [uncertain] that this was the cause); A + B halved the cost
  (the game ends a boost under a held jump, the held button restarted it every other step) [confirmed by log before / after]. Shadow's wings
  stay in during the start dash [code; the launch picture is too small to show more than "no wings seen"]. Blaze: her own Zero Gravity
  walk-up again with the board and on her Shoes [confirmed, PC pictures]; phoenix `size = 0.85` [confirmed, picture]. NET_COMPAT 65.
- NOT found: "Wave's voice in Blaze's countdown". Shoes and board, with and without the start charge: every line asked for her base is
  dropped (logs SR_VOICELOG 3 and 5). SR_VOICELOG=9 (3 + 4 + 5 together) is new, and set in the maintainer's test launcher to catch it.
- FOUND, same day: the voice was the base's spoken line on the walk to the start line. Fn at 818D09xx plays archive file = byte +6 of
  the 9-byte row at 819EA180 for the character in the scene's work (+0x1C, the BASE's id for an added racer; Wave = file 40) through
  the archive player 8009A600, past both hooks we had. Found with the maintainer's own log (SR_VOICELOG=9) and a probe on 8009A600.
  Now skipped for an added racer (`voice_walk_line_skip`) [confirmed, PC log: Blaze not played, a game character still is]. The hook
  at 8199E984 also jumped to the play call instead of the "not played" return: corrected (never seen to run in a countdown).
- Blaze's walk-up burns: the start charge's fire rises and goes out over animation 86 for a character with `boost_effect = fire`
  (`intro_fire`, rr_anim.c) [confirmed, PC pictures, Shoes and board]. Picture only.
- Lighting of the added characters (user: "are you sure Blaze gets the same shading?"). She did not. (1) Board body (drawn by the
  game): the other game's materials have ambient 0.4-0.6 of diffuse (one none) and another shine; the game's racers have ambient =
  diffuse. Seen in the GX registers (new SR_RACERLIGHTLOG): ambient 1E1E1E against the racers' 3B3B3B. `riders_light` in
  tools/zg_refit_racer.py now writes the game's convention (also `relight_pack` for built packs); registers after: 3C3C3C / CCCCCC
  against 3B3B3B / C8C8C8 [confirmed, PC log and pictures, Blaze and Silver]. (2) Figures we draw ourselves (worn Shoes models):
  the stage lights at 0.753 (the racers' diffuse) instead of full strength, never above 1, ambient at least the racers' [pictures:
  less flat; no glossy highlight as the game's materials have - not done]. Not explained: in runs beside a second test game she was
  darker in the walk-up than alone (frame 5025 dark, 5085 bright in the same run: partly real shade).
- The shine of the game's racer materials on the figures we draw ourselves (`CR_GLOSS`, gx_custom_racer.h cr_emit): per vertex, halfway
  between each stage light and the eye, eighth power, strength 0.3, added to the lit colour [confirmed, PC pictures beside Amy: Blaze
  on her Shoes]. An approximation of the game's second light channel, not the same maths.
- Open: the turbulence branch (claude/turbulence-y-3eed73) also took NET_COMPAT 65; one of the two must move before they meet.
- "A tap boosts for half a second" (user, by hand): the real cause of the quick-tap reports. The game's boost timer starts at 120
  only at gear level 1 (about 180 at level 3); `shoes_tick` took "timer = 119" for a new boost, so at levels 2 and 3 the step count
  went on from the boost before and a tap ended at once. A new boost is now "not boosting the step before" [confirmed, PC log at
  level 3: three taps, 90 steps each]. The ordinary Hold to boost option arms by the same test (boost_hold_tick): not touched, open.
- Silver's attack hurt nobody (user): from his boost_pass level on he flies through rivals, whose knockdown took Shadow's kind and
  ended at once. `shoes_knock_type` gives kind 0 for a `boost_pass` racer too [confirmed, PC log: state 22, speed 1.0 -> 0.2].
- Reported, NOT fixed: Silver missing on his Player Entry card (not reproduced, 4:3 and 1720x720, same files); Silver's shoes in the
  floor and Blaze's tail through her board while they stand with the board (seen from behind in the countdown; the bodies hang on
  the base's joints, so longer legs / a tail meet what the base never had there).
- Silver's shoes in the floor (user). Not sole height (his soles sit 0.04 ABOVE Shadow's): in Shadow's stance with a board one foot
  stands on its toes, bending at the toe joint, and Silver's stiff shoe hung on the ankle, so its front went down into the floor
  [seen beside Shadow, side view with the right stick]. `refit(shoes_on_toes=True)`: the footwear follows the toe bones 63 / 68 from
  where it sat [confirmed, PC pictures: flat in the stance, unchanged in the walk-up]. The body packs can be rebuilt from the carved
  model alone (byte-identical to the build's): no need to run the whole character build.
- Blaze's tail through her board (user): `refit(tail_droop=(54, 40))` turns the tail parts 40 degrees down about its root. [Riding
  pictures only: before it stood out sideways at her waist; the clip itself was NOT seen from the test camera, so unconfirmed.]
- Still open: Silver missing on his Player Entry card (not reproduced).
- Blaze's tail, second try (user: it now came out of her front and bent back in): reproduced in the countdown (`CX=100` and
  `CX=-45`, close crops). Two mistakes in the first fix: the turn went up, not down, and each of the base's chain bones bent the
  turned tail about a point it no longer passed through. Now `tail_droop=(54, 50)`: the whole tail hangs stiff on its root's bone,
  50 degrees down. [confirmed in pictures: standing with the board the tail hangs at her back, clear of body and board; riding it
  hangs beside her legs. It no longer sways. Not played by hand.]
- New board models for Flame Lance and Psychic Wave (user: two boards credited to CrossTheWorlds, local content). `tools/obj2glb.py`
  now takes a texture folder (one part per `usemtl`, `<name>.png`) and `--length`, `--top`, `--turn`; both converted with
  `--length 1.15 --top`. Gear-list picture (user: placed and turned like Blue Star's): the default view of an added gear's
  picture is now yaw 122, fill 0.95 (char_slots.c `gear_cards_extend`); yaw -58 showed boards tail first. [tested: PC pictures of
  both gear cards beside Blue Star's, both boards at the start line and riding. Not played by hand; ours sit inside the white
  panel, Blue Star's own art overflows it.]
- Four reports from the user's test (2026-12-24, evening). (1) The new boards looked unlit: their OBJ files carry no normals and
  obj2glb gave every corner "up"; it now makes smooth normals from the faces. [tested: PC picture, the board is shaded]
  (2) Silver on his board flew through rivals: character.ini `boost_pass = 2`; now 0, so he stops and attacks as his base does.
  [tested: PC, level 3: attacker state 21, rivals state 22; level 1 reached no rival in the test, unconfirmed]
  (3) His attack spheres in his colour: `attack_pack(tint=...)` / `tint_texture` recolour the base's RGB5A3 effect pictures
  (zg_build_characters ATTACK_TINT) when his riding sets are built. [tested: PC pictures, cyan spheres at level 3]
  (4) Blaze: no fire halo on her in the level 1 attack (a shout; rr_anim.c psychic_hold), and no hurt line on entering a stage's
  automatic section: racer state 17 counted as a hit for the voice bank (char_slots.c); only state 22 and a landed attack do now.
  [both implemented, not reproduced in a test: state 17 as the automatic section is an inference from the report]
- Running Gear boost bar (user: the boost gauge of the modern Sonic games, in this game's colours, at the bottom left, in place
  of the air meter; no other game's files). `runtime/src/gx_boost_gauge.h` (`boost_gauge_frame`, after the start charge gauge):
  plate, slot, cog, rings and the B button are drawn by code into our own textures; the fill follows air / the level's max air
  (`shoes_boost_meter`), with a tail for what was spent, a white flash when air comes in, a glow, a running band and sparks in
  a boost, a shine when full, a dim button when empty. The game's meter: its plates are folded away, its frame cut to the foot
  under SPEED, the lap panel and the place move up 0.19 clip. One view only (a split screen keeps the game's meter);
  `SR_NO_BOOST_GAUGE=1` turns it off. [tested: PC pictures, 4:3 and 1720x720 fit-to-screen: countdown, boost, drain, after.
  Not played by hand; online and phones untested.]
- Shadow's wings: 30 fps while boosting (user's log: 4439 draws a frame, 1428 state snapshots, render wait 20 ms). The red rim
  (`racer_outline`, gx_render.c) drew every draw of his body 16 more times; now 6 (three a ring). [The draw count was
  reproduced, the slowdown itself not (small test window): the frame rate on the user's screen is unconfirmed.]
## 2026-12-24: RetroAchievements removed, achievement pictures

- User: "Remove the log in stuff for retroachievement since we're doing our own", and pictures for ours. Out: the sign-in, their list,
  `third_party/rl_achievements`, the pretend server, `console_byte`. Never released. Original Rules stays. Note: docs/archive/retroachievements.md.
- Pictures from the `achievements` folder (docs/notes/achievements-list.md), copied by the Windows, Mac and iOS setups. [confirmed, PC, scripted]: PNG and JPEG, wide, tall and
  tiny ones, on Mode Select, the F1 page, the pop-up and the pause list, grey while locked; a broken or misnamed file is logged and the coin stays.
  The changed files compile for Switch, Switch 2 and Android 64.
- NOT tested: phones, consoles, the setups' copy step on a device, the No-PC apps (their packing is separate).

## 2026-12-24: PS5 setup sends the extra files

- The PS5 setup never copied the Running Shoes models and animations or the boost effects, and the released PS5 zips (checked: v0.15.7)
  did not hold them: build the PS5 zip with `--extras` too. Now into the
  PS5-ready folder (tools/ps5_install.py) and over FTP (ps5/tools/upload.py, upload.sh). One list: tools/extra_files.py (Mac and iOS too).
- Found on the way: setup.ps1's list for the SD card and Android lacked `shadow-air-shoes.rrjetfx` and `shoes-boost.rrsnd` (in the zips,
  never copied). Added; tests/test_extra_files.py compares both lists.
- [confirmed, Windows]: the PS5 version builds and links from this tree; the setup put all 16 files into the PS5-ready folder; upload.py sent
  them to a pretend FTP server twice: every file equal, a changed one replaced, the save and the disc image left alone.
- User: also in the current release, only this fix. The four v0.15.7 setup zips (Switch, Switch 2, Android, PS5) were replaced the same day by
  ones from 2a150177 (branch claude/v0157-setup-fix = the tag + the setup fix; the tag did not move). Every other file in them is unchanged; the PS5
  zip now holds the 14 files. [confirmed]: real installs from the PS5 zip (pretend FTP server) and the Switch zip (a folder as SD card): 14 of 14 files.
- NOT tested: a PS5, a real SD card or phone, the Switch 2 and Android zips' installs, upload.sh against a server.

## 2026-12-24: one name, Running Gear; Blaze's achievement

- User: the modded shoes are officially "Running Gear", as the game's own are "Extreme Gear". Renamed in the achievements, the settings page
  (F1) and the launcher. The files, folders and setting names (`running-shoes/`, `running_shoes`) and each gear's own label (Sonic's Shoes) stay.
- New achievement "Hot on Their Heels" (number 60 in the progress files): win as Blaze with Running Gear. She is an added character, not on main
  yet: own_ach.c looks for the Running Gear row with the folder "Blaze" and lists, counts and asks for it only when there is one.
- [confirmed, PC, scripted]: pictures of the settings page and the launcher's Game page; without her 59 in the list, a win gives On Foot only.
  With Sonic's row standing in for hers 60, and a win gives it too (throwaway builds that count any finish as a win).
- NOT tested: the real Blaze (her branch, claude/blaze-character, has to merge main first).

## 2026-12-24: Windows, started by Steam

- Player report (Discord): sonicriders.exe added to Steam closes after 3 seconds, no window; fine outside Steam. Cause [confirmed]: Steam starts an
  exe in its own folder (build/host-mingw), and `baserom/` is looked for from the start folder. Reproduced with that start folder.
- Fix: platform_host.c `platform_find_home` goes up from the exe to the folder that has `baserom` (not when a disc is named or the start folder
  has one); `platform_no_disc_message` shows a box when there is no disc image.
- Tested on PC: started in the exe's folder and in an unrelated folder (runs), a named disc that is missing and no disc (error as before). NOT
  tested: inside Steam itself, the message box by eye. Until it is released: add SonicRidersLauncher.exe to Steam instead.

## 2026-12-24 · Achievements: saves checked with the game's own save screens, the list stays beside F1 (user request)

- The user asked whether each save really has its own list. Until now switching was only tested with values written into memory. Now with
  real saves on a card, scripted on PC [confirmed]: New Game (save 2) starts at 0; a race finished on it earns five there and
  nothing on save 1 (8 from its own progress); each reads back its own after a restart; changing save under Options > Game Data
  changes the list; deleting save 2 and making a new one gives an empty list, from the start screen and in the middle of a game.
- Found by reading: a new save in the place of one whose file still said play time 0 took over the old list (the first race's
  autosave comes later). own_ach.c `choose_list`: a save with no play time only matches its exact date, or the list in use.
- The list on Mode Select and in the pause menu was hidden while F1 was open. It stays now, under the panel and dialogs
  (menu.cpp `ach_layer`). [confirmed, PC pictures, both places]. NOT tested: phones, consoles, a save imported over another one.

## 2026-12-24: Turbulence with Y (branch claude/turbulence-y-3eed73, not merged)

- Asked for: an option, on by default, where a player enters another racer's turbulence with Y instead of being pulled in; a Y
  button shows only while the game would have pulled them in.
- Found [confirmed, PC probes]: the stream is track surface type 24; three copies of the entry code (818616B8, 8185CD20,
  8185F4A4) set +0xBA8 bit 0x800, and the riding states then go to state 16. Heavy Bike never reaches them; the check that
  keeps it out was not located. docs/notes/turbulence.md.
- Built: turb_button.c (gate at the three sites; players only, Y held = enter), gx_turb_prompt.h (the button, drawn in code,
  through the view's air-meter plate), setting `turb_button` (F1 > Gameplay, launcher), off with Original rules, the host's
  value online (WELCOME byte 7 bit 6), recordings (`REC_TURB_BUTTON`). NET_COMPAT 65.
- Tested, PC only, scripted (Metal City, generated save):
  - option off, and option on with the AI driving player 1: 9,000 frames each, every checksum equal to the build from before
    the change [confirmed].
  - player 1 made a player six steps before a stream: without Y not entered (224 refused steps), the button on screen, gone
    after the stream; with a Y tap entered two steps later; option off: entered as before [confirmed, pictures looked at].
  - computer racers entered in every run. Heavy Bike as a player beside the pack: 0 gate calls in 980 frames (17 entries by
    the others) [confirmed for that window].
  - two-player split screen: a button in each view (forced with SR_TURB_SHOW) [confirmed].
  - online, two self-driving copies over a private relay, host on / guest's own setting off: both raced "on", the same 31
    gate decisions on both machines (2 entries with Y), 14,400 checksums equal; one button per machine [confirmed].
- NOT tested: hands-on play, three- and four-player split screen (my scripted four-player route gave a picture with one HUD
  and one button; not looked into), other tracks, Story / Mission / Survival, Running Gear, Switch / Android / other builds
  (not compiled), widescreen pictures.
- Later the same day: the user supplied a button icon pack; the prompt now shows its GameCube Y (Xelu, CC0; turb_y_icon.h,
  black background cut away) instead of the drawn round button. Pictures of one player and two-player split looked at
  [confirmed]. The pack's bigger idea (a Button Icons setting for every controller) is not built.
- **User's play test (same day): "did not work at all"**: the controller rumbled and the racer slowed as if entering. Cause
  [confirmed]: the stream hit replaces the track collision for that step, and a second stream question starts the pull
  (rumble, speed) before the entry; only the entry was blocked. Fix: both answers become "no hit" for a player kept out
  (patches 81811224, 81811818). Measured on PC: kept out for 376 steps, speed steady at 162 km/h, no rumble command in
  that time (option off: rumble from the first step in the stream); Y still enters; option off and AI-driven runs equal
  a build without the hooks (9,000 checksums each). My first tests had not looked at speed or rumble.
- A recording made with the option on, replayed on a copy whose own setting is off: all 4,740 checksums matched [confirmed].
- **Accepted** (user, 2026-12-24): played the fixed build (c802cbf3) on PC with a controller and said it feels good;
  merged into main on request. Still not tested: 3-4 player split screen, other platforms.

## 2026-12-24: Original Rules removed, the achievements in the game's own look

- User: the achievements are ours with our own rules, so the Original Rules switch is not needed, and the list need not look like
  RetroAchievements; keep the pop-up's movement, in Sonic Riders' style and colours.
- Removed: setting `original_rules` (an old settings file's line is ignored), its Mode Select button, F1 row and every check.
- New look: docs/notes/achievements-list.md "Look". The user's picture showed the list over the black bar of a 4:3 picture in a wide
  window; it now ends at the picture's edge, beside the pause menu too.
- Tested on Windows, scripted, by pictures: Mode Select in 4:3, Fit 16:9 and a 4:3 window, the pause menu in 4:3, the list's
  stick and B, a normal pop-up and the gold one (made-up progress file). [confirmed] Not tested: phones, consoles, by hand.
- The Y button of Turbulence with Y moved to the spot the user circled on a race picture: right of the middle, a little above half the
  height; the same spot of each view in split screen. Tested by pictures with `SR_TURB_SHOW=1`: 21:9, 4:3, 2 and 4 players. [confirmed]
- Boost bar, second round (user: the orange still read as another game's bar; a piece of the air meter stayed at the right; put
  the bar at the bottom right, mirrored, with the speed inside; keep the shape, change only the colour; the B from the icon pack).
  gx_boost_gauge.h: the same parts (plate, slot, cog, rings, stripes, burst) mirrored, in the HUD's teal with a dark teal edge; the
  plate's wide end is a pod with a window, drawn before the game's SPEED word and digits (inserted at the meter's frame, which
  is folded away whole); the fill runs from the pod leftwards; right-anchored; the lap panel is no longer moved. The button is
  ButtonIcon-Gamecube-B.png of Xelu's CC0 prompts (boost_b_icon.h, as the Y of Turbulence with Y). [tested: PC pictures 4:3:
  countdown, boost, after. The game itself hides the speed digits in the air (same without the bar).]
- Picture presets reset the frame rate (user): preset_values() set pc_fps = 0 and framerate = Auto; both lines removed
  (settings.c). [implemented; built, not tested in the menu]
- Boost bar, third round (user): the burst behind the button a red gradient, the button's disc a glossy red (its red pixels
  repainted at load with a shine, the letter kept); the plate lowered to y 441-461 so it runs under the rear-view marks at the
  bottom centre (the pod grows down to it, the speed window stays at the game's digits); the button and the word sit right of
  those marks; with the bar on screen the countdown's hint line goes above the start dial (gx_render.c charge_gauge_draw).
  [tested: PC pictures. Sonic 4:3 (countdown with dial, boost, after, nearly empty in the air), Shadow 1720x720 fit, Blaze
  16:9, Amy and Silver on boards (the game's own air meter untouched), no crash in five races. Not covered: split screen
  (by design the game's meter), online, phones and consoles, playing by hand.]
- Boost bar, fourth round (user): the pod is an even border round the speed window (the plate, y 441-461, tucks under its
  left corner); the plate grows with the gear level, 20 game pixels a level, full length at level 5 (`lv_level`, so levels 4
  and 5 of the Riders Rebuilt rules count; one plate picture per level, made when first needed; a flash on a new length).
  [tested: PC pictures at levels 1, 2, 3 and 5 by poked rings (200 and 400 rings both gave level 5; level 4 not pictured)]
- Boost bar, fifth round (user: the box beside the bar, not above it): the game's SPEED word and digits are moved 22 game
  pixels down (`bg_shift`, BG_DROP) so the slim pod stands at the plate's right end on the same foot, both under the rear-view
  marks; 16 game pixels of plate a gear level. [tested: PC pictures, levels 1, 3 (4:3) and 5 (1720x720), countdown and race]
- Boost bar, animation (user: is it as close as it can be to the modern games' bar?). It was not: the effects had been guessed
  from one still picture. Studied gameplay footage frame by frame (a public video, the bar enlarged in the browser, frames at
  0.05-0.4 s steps through idle, boost, drain and refill). What that bar does: steady while idle; in a boost the fill turns hot
  and the frame glows, the button is lit; what was spent is a red tail that shrinks away; when the boost ends the fill is pale
  for a few frames and settles; air coming in just moves the fill. gx_boost_gauge.h now does that (a two-frame flicker, a
  12-frame pale end, a red tail, a rim round the fill) and the guessed effects are gone (running band, tip sparks, gain flash,
  shine when full). Colours stay this game's. [tested: PC pictures of a boost: flicker frames, the tail, after]
- Boost bar: the speed pod closer round the numbers and leaning as the HUD's digits do (`bg_lean_box`, shear 0.22). [tested: PC pictures]
- Boost bar: (1) the character's colour, as the game's own air meter has it (user): the plate is painted in the vertex colour
  the game gives the meter's frame this frame (`bg_col`; a new colour makes new plate pictures, the old ones are freed a
  second later). [tested: PC pictures, Sonic teal, Shadow grey, Blaze purple] (2) a level up is plain to see (user): 55 game
  pixels of plate a level, slot 79 at level 1 to 299 at level 5; the plate runs left under the rear-view marks. [tested: PC
  pictures at levels 1, 3 and 5, countdown and race]
- Shadow's wings still slowed the user's game (log: 30.9 fps, 977 state snapshots a frame, render wait 24 ms, borderless
  3440 x 1440, double resolution, 180 pictures a second). Reproduced with those settings in a scripted race (SR_WINDOW, the
  user's picture values): wings on 41-49 fps with 800-1000 states and 12.3 ms render wait, wings off 57-60 fps with 180-260
  states and 3.6 ms. The rim (`racer_outline`) is the cost: every copy of every racer draw is a renderer state of its own.
  Now one copy a ring a frame, its direction going round over five frames. After: 59-60 fps, about 500 states, 2.7-3.5 ms
  render wait with the wings out. [measured on PC while the user's own game was open: the numbers are relative; the rim's
  look was not judged up close]
- Added gears' pictures (user's marked Blue Star: front at the bottom left, back up to the right): yaw back to -58 (my
  change to 122 had turned them round), and no crease lines (they scribbled over a finely modelled board's texture).
  [tested: PC pictures of both cards]
- Late 2026-12-24, five requests. (1) Picture page: Display sits right under the presets and the graphics load (menu.cpp
  tab_picture_pc). [built, not looked at in the menu] (2) Running Gear's boost drained too fast: RS_BOOST_TANK_PERCENT 44 ->
  37 (a full bar about five and a half seconds); NET_COMPAT 67. [built; the drain time was not measured] (3) Added gears'
  pictures reach where Blue Star's art does: roll 19, fill 0.90. [tested: PC pictures beside Blue Star] (4) Silver's line on
  the walk to the start: his own from Zero Gravity (E_sv_05), made by the optional converter: `tools/zg_build_characters.py
  ... --voices-only` writes voices/<Name>/p06-zero-gravity/ from the player's own disc with the voice.ini of
  tools/zg_templates/voices (Blaze's picks are there too). [tested: PC log "racer 0 intro: clip 26 of Silver"]
  (5) Without Zero Gravity nothing changes: a content folder without the p06 folders raced Silver and Blaze to the end
  with no error, the intro silent. [tested: PC, two scripted races]
- Wings still slowed the user's game after the cut to two rim copies. Their log of that run settles it: samples with up to
  about 300 state snapshots a frame run at 60 fps with 0-4 ms render wait, samples with 450-700 (wings out) at 43-55 fps with
  9-16 ms; with 180 in-between pictures a second every state is paid three times. (Some of their slow samples in earlier logs
  were my own test games running beside theirs: logs taken while I test prove nothing.) The rim now draws ONE copy of each
  racer draw a frame (inner and outer ring on alternate frames, the direction going round) and leaves out draws under 24
  vertices. [measured: PC scripted race, wings out: 158-299 states a frame against 487-525 before and 180-260 without wings;
  the frame rate on the user's screen and the rim's look are for the user to confirm]
- Running Gear's boost: 41 % of the tank for two seconds, 4.9 seconds a full bar (user: 5.5 was a little long). NET_COMPAT 68.
- `SR_BOOSTBARLOG=1`: what the boost bar found of the HUD (tests; another session reported that the bar does not show in an
  online room: open, next).
- 2026-12-25. The boost bar did not show in an online room (reported by the state-sync session; the game's air meter showed).
  Found with `SR_BOOSTBARLOG=1` in a two-player relay room (that session's tools/test_state_sync.py with --ss -1, both racers
  on Running Gear): online, a frame carries every player's HUD set (the other players' unmoved and not shown; this machine's
  own at the full-screen places, in the many-player HUD's sizes), and the bar took a second meter for a split screen and
  stepped aside. Now the air meters' frames are the views, in reading order: online this machine's own is taken (as the start
  charge gauge does), only its plates, frame and speed pieces are used (by the frame's height), a split screen still keeps the
  game's meters; the many-player HUD's small BOOST word stands in for the large one. [tested: PC, two-player relay room,
  pictures of both screens: the bar in each racer's colour, the air meter gone, no desync; single player unchanged.
  Three and more players online and state sync not run here.]
- tools/test_online_room.py --mode direct --players 2 reports a desync at frame 1821 (the vote) with every build tried, back
  to v0.15.6-9: a matter of that script's scenario, not of this work. Not looked into.
- Switch: the game closed with an error at start-up once an added character's files were on the SD card (found on the OLED by
  the state-sync session; crash report: st32r <- f_81959DB8 <- racer_pack_unpack <- char_slots_files <- mods_build_fst <-
  disc_open). The pack unpacker runs the game's own decompressor while the disc is opened, before a guest thread exists, and
  on the Switch the generated code takes the guest memory base from register x28, which only a guest thread had set.
  racer_pack_unpack now calls ppc_enter_guest_thread() first (nothing on other platforms). [implemented; PC build and a
  Blaze race unchanged; NOT built or run for the Switch here: for the session with the console to confirm]
- Course-map markers of added characters (user: Silver's and Blaze's as in Zero Gravity). Found by swapping the id at one
  load site at a time (a research switch, removed): the map takes sprite-table entry 0x58 + id {x, y, w, h}, read at
  81819380 and 81819BE4: an 18 x 18 coloured head shape on the race HUD's 512 x 512 sheet (y 191, x 74 + 18 x id, and a
  second row). character.ini `map_icon = <png>` (default map-icon.png): the picture goes into an empty cell of that sheet
  (gx_sheet_overlay now also serves 512 x 512 sheets) and `char_slots_map_cell` points the map at it; without a picture the
  base's marker stays. The optional converter writes map-icon.png from the player's Zero Gravity disc (zg_build_characters
  MAP_ICONS: cells of the 128 x 128 sheet in G2DE.P), with the voices (--voices-only does both). [tested: PC pictures, both
  markers on the map; a folder without the pictures shows the base's as before]

## 2026-12-25 · Online: rear-view face icons back on the ruler

- **Wrong:** in an online race the faces of the racers close behind were not on the black ruler at the bottom
  middle. 2 players: they floated around the middle of the screen (user, 2026-12-24). 3 players: they were not
  drawn at all. [confirmed, PC: 2 and 3 copies on one machine, main 637d3587, classic lockstep]
- **Found:** a self-driving room (`tools/test_online_start.py --players 2 --runs 1 --after 75 --keep-good`, relay
  on this PC; `tools/test_online_room.py` still does not reach a race on main, see 2026-12-22) with `SR_OVLOG` on a
  list of frames showed draws of the 2-player HUD task inside the player's half viewport, at y -0.508 with a size
  that changes, next to the constant-size head tags. A temporary marker before each sprite call of the tag function
  named the three calls. The same three calls exist in the solo HUD's tag function.
- **Cause:** the icons are drawn by the racer tag code, from the racer tag sheet. ownview_frame (2 players) moved
  them with the 3D picture like head tags; solo_camera_frame (3-8 players) spread or dropped them as head tags.
  Details and addresses: docs/notes/online-roadmap.md "Rear-view icons".
- **Fix:** the six sprite calls flag their draws (`hud_rear_icon`, `GX_HUD_REAR_ICON`); the 2-player view moves a
  flagged draw with the ruler, the 3-8 player view keeps it where its seat's HUD put it, and a wide screen mode
  keeps it with the middle. Drawing only: no NET_COMPAT change. First online only; in every race since the
  offline part below.
- **Tested (PC, 1280x720 window, 16:9, boards, Tails / Amy / Knuckles, Metal City):** 2 copies and 3 copies, every
  seat's own picture with `SR_REARSHOT`: icons at y -0.85..-0.65 on the ruler's line, x -0.47..0.52, the other HUD
  pieces where they were; all checksums equal (2 copies 4200+ frames, 3 copies 4800+ frames), no desync.
  `SR_TEST_NOREARFIX=1` in the same build gives the old picture. Offline: the attract demos (1-player and
  split-screen race, `SR_PERFTEST=1 SR_DETCLOCK=1`) against a build of plain main: split-screen frame and one
  1-player frame pixel-identical; the other 1-player frame differs by at most 13 / 255 in 7708 pixels of the 3D
  picture, as two runs of plain main do; its lower part with the ruler is identical. [confirmed]
  Also a 2-copy room on Running Gear (Sonic's Shoes, Shadow's Shoes, the custom animation files in every copy's
  folder: `tools/test_online_start.py --extras <play folder>`, new): icons on the ruler's line on both seats,
  checksums equal. [confirmed]
- **Not tested:** 4 and 8 copies (at most three test games on this PC at a time) [likely fine: same solo HUD pass
  as 3]; phones, Switch, other platforms (shared code, not built here); the state-sync research mode; a real game
  with the user.
- **Offline too (user: "Fix offline too"):** offline in a 16:9 window an icon past the ruler's end went to the
  screen's edge (the wide mode's dead zone; over the lap plate at the left) [confirmed on main]. The flag is now set
  in every race, so the same wide-mode rule keeps it by the ruler. Tested with the attract demos, the same frames
  with the flag and with `SR_TEST_NOREARFIX=1`: 1-player frames differ only in the icon's place (now by the ruler's
  end), a 1-player frame with the icon inside the dead zone and four split-screen frames (two with icons past the
  dead zone) are identical. Then a 3-copy room on Running Gear again: icons on the ruler's line on every seat,
  checksums equal. [confirmed] A 4:3 window has no wide-mode placing, so nothing changes there [from the code, not run].
  New debug options: docs/notes/debug-variables.md.
