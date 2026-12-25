# Rollback netcode: is it affordable? (measured 2026-12-20)

Research only, nothing shipped. Branch `claude/rollback-feasibility` (from `claude/online-delay` 4f34a1dc).
Online today is delay-based lockstep (docs/ONLINE.md): every machine runs the same frames from the same inputs, and
the automatic delay grows with the slowest link. Rollback would instead guess the other players' inputs, run on, and
when the real inputs arrive put the state back and run the frames again. This note measures what that would cost.

## How it was measured

Test switch `SR_RBTEST=<S>,<K>,<R>` (runtime/src/rbtest.c, off by default). At the game's frame end (`hle_frame_end`,
the point where one game step has ended) of step S it saves, to memory: guest RAM (28 MiB backed), ARAM (16 MiB),
every guest thread's host-side registers, the frame-locked clock, the decrementer and the host state of the GX FIFO,
DSP/audio, VI, SI and DI (`<device>_rb_io`, runtime/src/rb_io.h). At step S+K it puts all of it back, so the game
runs the same K steps again, R times; every 4 KiB page of RAM is hashed at every step and compared with the first
run. It also times the game thread's work per step, the pages written per step, and a save and a restore.
`SR_RBTEST_RACERS=<n>` sets the racer count (patch 8193F6DC). Runs: the PC scripted Free Race at Metal City
(`build/net/race.ps1` of the online-delay worktree, AI drives player 1, frame-locked clock `SR_DETCLOCK=1`,
`SR_DSP_SYNC=1` = audio mixed on the game thread as in online sessions), player 1 on Shadow + a board or Shadow's
Shoes; all CPU racers on boards. Measurements between steps 5,500 and 8,000 = the first ~40 s of the race.
S23: the built-in perf test (`SR_PERFTEST=1`) in the No-PC QA app (v0.15.3-test6), same metric as on PC.

## Results

**Determinism after a restore: exact** [confirmed, PC]. Restore + rerun gave every one of 7,168 RAM pages equal at
every step: 8 steps x 3 reruns, 60 steps x 2, and 30 steps with 1, 4 and 8 racers and with the game's draw-skip mode
(264 rerun steps, 0 different). This needed every piece of host state listed above; without them it was not equal:
- the GX write-gather pipe's partial 32-byte buffer and the FIFO write pointer: the reran draw commands landed a
  few bytes shifted in the FIFO in RAM (~21 pages a step);
- audio mixing on a worker thread (the default offline): the AX voice and sample areas (801Bxxxx) differed, because
  the worker writes RAM at its own time. Online already mixes on the game thread.
- The host call stack also matters: the recompiled code keeps PowerPC registers in C local variables across calls,
  and every guest thread is a host thread. A restore is only valid where every thread's host stack is where it was at
  the save. At the race frame end it was, every time: the game thread's r13-r31 and LR equal, all 8 other threads
  parked at the same spot. A real implementation must check this before each rollback and refuse otherwise.

**Saving and restoring** (PC). Full copy: RAM 3.7-5.1 ms + ARAM 3.4-5.2 ms; restore 2.4-10 ms (mostly 2.5-4.5).
Everything else is under 0.02 ms. But the game writes few pages: in a race 111 (1 racer), 126 (4) and 125-137
(8) pages of 7,168 per step, about 0.5 MB; 250-320 pages (1-1.2 MB) differ after 30 steps, 447 (1.7 MB) after 60.
Finding them by comparing (my incremental snapshot) costs 3.1-4.1 ms a step, too slow. With write tracking (Windows
write watch, page protection on Linux/Android, or a dirty bit set by the recompiler's store helpers) a snapshot
would copy ~0.5 MB and a restore ~1-2 MB: roughly 0.1-0.3 ms [likely, estimated from bandwidth, not built].

**Running one game step** (the game thread's work, frame end to frame end, without the wait for the retrace):

| | mean | p95 |
|---|---|---|
| PC, 1 racer | 1.35-1.47 ms | 2.5-3.5 ms |
| PC, 4 racers | 1.69-1.72 ms | 3.1-3.7 ms |
| PC, 8 racers | 1.63-1.95 ms | 2.8-3.6 ms |
| PC, 8 racers, step that skips drawing | 0.63-0.90 ms | 0.8-1.3 ms |
| PC perf test, demo races (same build) | 1.85-1.92 ms | 3.1-4.0 ms |
| S23 Ultra perf test, demo races (No-PC QA) | 4.43-5.36 ms | 7.2-8.2 ms |
| OLED (hardware logs 2026-12-18, online, 8 racers, handheld 1785/614/2133) | ~20 ms | - |
| Switch handheld perf test (2026-11-07, older build) | 8.4-8.8 ms | 10.1-12.0 ms |

The racer count matters little; most of the work is the track and the game's own draw code (~70%: a drawing step
costs 2.2-2.6 ms, a skipping one 0.6-0.9 ms). The S23 is 2.3-2.9x slower than the PC on average.

## The four questions

**1. Frames that could be rolled back within 16.7 ms.** Budget = 16.7 ms minus the frame itself minus the restore
(with write tracking), divided by the cost of a rerun step. Rerun steps still run the game's draw code (see 2):

- PC: (16.7 - 3.5 - 0.3) / 3.5 = **3 frames at the p95**, ~7 on average. Skipping drawing in reruns: ~10.
- S23: (16.7 - 7.2 - 0.5) / 7.2 = **1 frame at the p95**, ~2-3 on average; without drawing ~4. Phones also slow
  down when hot, so plan for 1-2.
- OLED: **0**. With 8 racers it already needs ~20 ms for one step. Switch 1 cannot roll back at all; it can only
  wait (delay), and with 4 racers it has little headroom.
- These are game-thread numbers. On top: the frame clock must hand over retraces without waiting during reruns,
  which is not built.

**2. What breaks.**
- Host stacks (above): rollback only at the game's frame end and only when no thread moved. Outside races (loading,
  menus, results with the memory-card save) no rollback, plain delay.
- Device state must be saved with the RAM: GX pipe and FIFO pointer, CP/PE, DSP/AI with mixing on the game thread,
  VI, SI, DI, decrementer, frame clock. Done in the test harness; needed in every future device change too.
- Our own gameplay code keeps state outside guest RAM: 18 runtime files write game RAM (Running Shoes
  `shoes_gear.c` has 42 file-level variables, `rr_run.c` 15, `game_levels.c` 10, `boost_hold.c` 8...). The windows
  measured here stayed equal with Shadow's Shoes, but that is not proof: start charge, Soap switch, level-ups, Super
  forms must be saved too, or moved into guest RAM.
- Sound: reruns repeat the game's sound requests and the mixing. Their samples must be thrown away (keep only the
  latest frame's), and a sound already played in a wrongly guessed frame cannot be taken back (a boost sound for a
  boost that did not happen, a hit heard late). Our own host sounds (boost sound, voices, vote sounds) would play
  once per rerun unless gated.
- Disc reads: under the frame clock a disc command finishes at a frame end and its state is in DI. The music streams
  from disc the whole race, and the 60-step windows stayed equal, so this works mid-race [likely]. No rollback across
  a stage load.
- Drawing: a rerun step generates draw commands again; they must not reach the GPU (drop the FIFO bursts, no
  present), or the screen shows extra frames. Render-only features with their own state (skinned Shoes models,
  pictures in between frames above 60 fps, boost aura, start-charge gauge) must advance only on shown frames.
- Skipping the draw code in reruns would make them 3x cheaper, but the game's skip mode is game state (effects and
  animations step differently), so a skipping machine's RAM differs from a drawing one. It could still work if the
  online checksum (racer fields only, NET_COMPAT 49) stays equal; unproven.

**3. A hybrid: small fixed delay plus a short rollback window.** Rollback is a per-machine choice: each machine can
guess missing inputs and correct itself, or just wait; both end on the same confirmed frames, so a Switch can stay
delay-only in a room where a PC rolls back. Each machine would use delay = network frames - its rollback window
(PC 3, S23 1, Switch 0), never less than 1-2 frames, and checksums are compared only on confirmed frames. What it
buys: at 100-200 ms ping (6-12 frames of delay today) a PC feels 3 frames (50 ms) less late, a phone ~1. At 1 s
apart (the case that started this) it hides 3 of ~60 frames: **rollback does not fix the far-player feel**. Bigger
wins there come from the network path: today a guest's input needs the round trip through the host (delay = 2x the
slowest leg); direct guest-to-guest delivery would halve it, and a relay closer to the players shortens the leg.

**4. Effort, in phases** (rough, focused work):
1. Snapshot layer (1-2 weeks): write tracking per platform (Windows, Linux/Android, Switch), a ring of snapshots,
   save/restore for every device and for our gameplay modules, the safe-point check.
2. Rerun loop (2 weeks): run K steps without waiting for retraces, drop GPU output and audio of rerun steps, gate
   host sounds, render-only features advance on shown frames.
3. Netcode (2-3 weeks): guess inputs (repeat the last), correct on arrival, checksums on confirmed frames, each
   machine's window from its measured step time, delay-only fallback, NET_COMPAT bump.
4. Tests (2 weeks): reruns compared with lockstep replays (RAMHASH), PC + S23 + OLED in one room, sounds and
   pictures checked by eye.
About two months, most of the risk in phase 2 and in the long tail of host state. Recommendation: first shorten the
input path (direct guest-to-guest), which helps far players at every device; keep rollback for later, PC/phone only.

## Reproduce

`SR_RBTEST=7500,30,1 SR_RBTEST_RACERS=8 SR_DSP_SYNC=1 SR_RAMHASH=0` on the scripted race; `[rb]` lines in the log
(`SR_RBTEST_EVERY=500` summaries, `SR_RBTEST_INC=<from>-<to>` the steps that run the page compare,
`SR_RBTEST_DEV=<mask>` which devices are put back, `SR_DET_SKIP=1` the draw-skip split, `SR_RBTEST_DUMP=1` writes
the game's memory of the first two passes to `build/rbdump_p<pass>.bin` for a compare by hand: game data, stays in
the ignored `build/` folder, delete it after). Not run on a phone or
console: those numbers come from the perf test and are scaled by the PC ratio.
