# Architecture assessment and roadmap (revised 2026-12-01)

Kind: Plan. The working roadmap for the long-term objectives. It replaces section 5-7 of
docs/notes/ecosystem-research.md (that note keeps the inventory and the per-project findings). Nothing here is
implemented yet. Evidence tags: [confirmed] = read in our code / measured, [likely], [uncertain] = to be proven by
the named experiment.

## 0. Objectives (user, 2026-12-01)

1. Bring your own Riders, and it just works (any supplied version or modification, no per-mod handling).
2. Native cross-platform online multiplayer.
3. Up to eight human racers in one race, built so a higher cap needs no new overhaul.
4. Extensible content and modding.
5. Keep the original game's identity, performance and gameplay.

Rules for every track: mod-agnostic (no names, flags or lists), licenses respected (GPL code is studied, never
copied), nothing EGL-made, never the user's original disc (copies only), deterministic lockstep stays unless a
measurement says otherwise.

## 1. Facts this plan stands on (checked in our code, 2026-12-01)

| Fact | Where | Tag |
|---|---|---|
| Setup refuses any disc that isn't the exact clean SHA-1, and checks the main.dol SHA-1 too | tools/extract_iso.py main() | confirmed |
| dtk's analysis config pins the DOL and REL hashes (`hash:` in config.yml) | config/GXEE8P/config.yml | confirmed |
| Function boundaries, jump tables and relocations already come from dtk run on the player's own files, not from our tables | configure.py step 1, tools/recomp/gcrecomp.py `_load_dtk` | confirmed |
| `_Main.rel` is linked at our fixed base 0x81800000; every `_Main` address in our config is (REL section start + offset) for the vanilla section sizes | gcrecomp.py REL_BASE, loader.c | confirmed |
| Address-keyed config: hle.txt 12 entries, patches.txt 195 lines, game_addrs.h 26 addresses, 74 more distinct guest addresses in runtime/src (loader 16, netplay 15, vi 13, sched 8, game_levels 8, ...) | grep | confirmed |
| A jump to an address that has no recompiled function ends the game (`rt_fatal "dispatch to %08X: not a function entry"`) | runtime/src/cpu.c ppc_dispatch | confirmed |
| Gecko codes: only 00/02/04 writes; a 04 write into game code changes RAM but not the recompiled code (silently ineffective) | runtime/src/mods_data.c | confirmed (no code-range check found) |
| Online: delay-based lockstep, 8 bytes per port per frame, rolling checksum over all 28 MB of guest RAM; join check = NET_COMPAT + build only | docs/ONLINE.md, netplay.c hello +72 | confirmed |
| Racer count 8021B8C0: Player Entry stores **8 with 1-2 humans, 4 with 3-4 humans** | docs/notes/game-addresses.md | confirmed |
| 3-4 player online runs the game's own 4-view split mode on every device and shows only the own view enlarged (solo_camera_frame, per-seat HUD tags) | online-roadmap.md (claude/online-relay) | confirmed |
| Racer array 0x81A0D740 stride 0x1080, character +0xBA, CPU flag +0xBC; camera 0x81A05D74, 0x38 per viewport | roster.md, game-addresses.md | confirmed |
| Test tools: SR_HEADLESS, SR_RECORD / SR_REPLAY, SR_RAMHASH (+ _BLOCKS, _REF), SR_NET_DELAY (fixed delay), SR_NET_TEST_DESYNC, SR_TEST_GAME_LOAD_MS (slow device), tools/test_online_room.py (2-4 seats, LAN/inet/direct, --disconnect, --linux-seats) | runtime/src, tools | confirmed |
| No packet loss / jitter / reorder simulation, no rejoin after a disconnect (a leaver becomes a CPU racer) | netplay.c, test_online_room.py | confirmed |
| GitHub CI runs only the guard and the progress card | .github/workflows | confirmed |

## 2. Track B: universal compatibility (foundational)

### 2.1 Where each platform can rebuild a supplied game

Recompiled output is game-derived, so it can never be shipped by us: it is always built on a machine the player
owns (the "build host"). That rule already holds today; a modified game only changes what goes in.

| Platform | Build host | Loads new native code at run time? | Restrictions | Workflow for a modified game |
|---|---|---|---|---|
| Windows | the PC itself (setup.ps1 downloads llvm-mingw, dtk, ninja, Python) | not needed (whole exe rebuilt) | none beyond disk/time | same as today, after the gates in 2.4 |
| Linux / Steam Deck | itself (setup_linux.py) | not needed | distro packages; Flatpak-style sandboxes may lack a compiler [uncertain] | same as today |
| macOS | itself (setup_mac.py) | not needed | Gatekeeper: locally built binaries run unsigned [likely] | same as today |
| Android, PC installer | the PC (NDK), APK installed by adb | not needed | none | same as today |
| Android, no-PC app | the phone (Termux clang/lld, Chaquopy Python, dtk arm64 / armv7) ~6 min | yes: the app loads the library it just built from its private folder [confirmed, works today] | storage, heat, 32-bit phones slower; Play Store policy would forbid it but we sideload | same pipeline on the phone |
| iOS | **a Mac only** (Xcode / iOS SDK; Apple's SDK licence ties it to macOS) [likely] | **no**: iOS refuses unsigned executable code; a new build must be re-signed (free account: 7 days) | Mac + Sideloadly needed for every rebuild | Mac builds the IPA from the modified disc; data-only changes need no rebuild (2.2) |
| Switch | the PC (devkitPro); NRO copied to the SD | not needed; loading extra code modules at run time is not planned [uncertain whether homebrew could] | no toolchain on the console | PC builds the NRO from the modified disc (as today) |
| Switch 2 | the PC (S2 homebrew SDK) | not needed | as Switch; console restarts are expensive (kaiHEN) | PC builds, netloader / FTP copy |

Conclusion: no platform needs a JIT or run-time code loading. Every platform can take a modified game through
the same build pipeline it already uses. Only the build host differs: PC or Mac for consoles and iOS, the device
itself for desktops and the no-PC Android app. Desktop success does not prove the others work, so each
platform's build is a separate acceptance check (2.6).

### 2.2 Three kinds of supplied game (decided by comparing hashes, never by name)

1. **Same code, other files** (DOL and REL byte-equal to the clean ones; other disc files differ). Needs no
   recompile: the existing build plays it through the virtual disc. Works on every platform with an existing
   build, consoles and iOS included. Today it is refused only by the whole-disc SHA-1 gate.
2. **Changed code** (DOL or REL differ). Needs a rebuild on the build host plus address resolution (2.3).
3. **Changed code in an unsupported way**: code written at run time (Gecko 04 / C2 into text, a loader that
   copies code into RAM), extra RELs, a DOL whose entry or section layout dtk can't analyse. Has to be
   **detected and explained**, not run blind.

### 2.3 Address resolution: why masked signatures alone are not enough, and what to build

A masked byte signature fails three ways: (a) false uniqueness (an identical leaf, e.g. a getter, exists twice),
(b) false absence (one changed instruction inside a 2 KB function), (c) right function, wrong meaning (a mod
changed what it does). So the resolver works in layers, and every entry declares what it needs.

**Entry declaration** (one table generated from hle.txt, patches.txt, game_addrs.h and the runtime constants;
it replaces bare addresses):

```
id: racer_array      kind: data     class: online-required
  anchor: function racer_update, instruction "lis/addi pair #1", operand -> address
  validate: stride 0x1080 between 8 references; read at race start: +0xBA in 0..16
id: frame_end        kind: function class: essential
  fingerprint: masked body hash; size; callees {VIWaitForRetrace, GXCopyDisp}; 2 callers
id: aspect_fov       kind: patch    class: optional   (inside fn @+0x1C, expects "fmuls f1,...")
```

**Layers, in order (stop at the first that gives exactly one candidate, then validate):**

1. **Exact:** the same address with the same masked bytes (vanilla, and data-only games, take this path;
   it must give byte-identical generated code).
2. **Function identity:** dtk's function list for the supplied binary; per function a normalized hash
   (relocation targets and branch displacements masked, register numbers kept), size, basic block count and a
   CFG shape hash. Look the entry up across all functions.
3. **Context:** callers and callees (their own identities), references to unique strings / constants, the
   section and relative position. This breaks ties between identical leaves.
4. **Data anchors:** data addresses are never searched by bytes. They come from operands of instructions in
   already-resolved functions (the `lis/addi` or `lwz r, off(r13)` that loads them), so a moved or expanded
   table follows its code automatically.
5. **Patch sites inside a function:** resolved as (function, offset) and accepted only if the instruction
   pattern at that offset is the one the patch expects (opcode, registers it reads).

**Outcomes per entry:** `exact` / `moved` (one candidate, validated) / `ambiguous` (more than one candidate after
all layers: never pick the first) / `missing` / `changed` (found, but the patch-site pattern or a validation
failed).

**Classes decide what an outcome means:**

| Class | Examples (from today's config) | If not resolved |
|---|---|---|
| essential | OSSaveContext / OSLoadContext, OSLink, memcpy/memset/memmove, frame_end, DVD / VI / AX glue | install stops with a plain message ("this game changes <system part>; it can't run yet") |
| online-required | racer count, racer array, CPU flag +0xBC, per-seat HUD patches, input injection | game plays offline; online is turned off with a message |
| optional | aspect / Fit to screen, HUD polish, Riders Rebuilt features, logs | that feature is off, one log line, listed on the About page |

**Behaviour validation:** after the build, a headless smoke run on the build host (boot, title, a scripted
race of N frames, SR_HEADLESS + a replay of controller input). It checks: no fatal dispatch, the validation
invariants of every resolved data entry (stride, value ranges), frame end reached every frame. A failed
invariant downgrades that entry (optional / online-required) or stops (essential). On platforms where the build
host can't run the target (consoles, iOS), the smoke run uses the host build of the same game. It is a
desktop-side check of the same resolved table.

**Detection of unsupported code (kind 3):** (a) Gecko / memory writes whose address lies in a text range are
rejected with a message (today they silently do nothing); (b) the existing rt_fatal on an unknown dispatch
target gets a player-facing text ("this game runs code that wasn't in its files: not supported"); (c) dtk
failures and REL count > 1 are reported at setup. Multi-REL support can come from the Heroes runtime work
(Heroes commit 9cc7934) later.

### 2.4 Setup gates, rewritten

- Disc identity: keep the SHA-1 check as information ("clean disc: everything verified"), not as a gate.
- DOL / REL: hash them; equal to clean = kind 1 (no resolver work); different = kind 2.
- dtk config: generate config.yml per build with the supplied files' hashes. The clean hashes stay in our repo
  only to recognize kind 1.
- Disc ID and revision: other regions / revisions are a separate, later question (a different SDK layout). The
  resolver may make them possible, but this plan does not promise it.

### 2.5 Synthetic test corpus (our own modifications, built from the user's clean disc, never committed)

A generator `tools/synth_mod.py` (committed: it contains no game bytes) writes test copies into build/:

| Test | What the generator does | Must give |
|---|---|---|
| S0 repack | same files, different disc layout | kind 1, exact everywhere, generated code byte-identical |
| S1 data | change a gear stat in REL .data and a string | kind 2, all entries exact, sim differs from vanilla (RAMHASH) |
| S2 changed code | one instruction changed inside an optional and inside an essential function | optional -> off with message; essential -> install stops with message |
| S3 relocated function | copy a hooked function to a new DOL text section, re-point its callers | `moved`, hook works at the new address, race runs |
| S4 shifted layout | grow a REL code section at its start (REL relocations make this a clean relink) | every `_Main` entry `moved`; scripted race equal to vanilla's checksums modulo the shift [to be defined: compare racer state, not raw RAM] |
| S5 expanded table | grow a REL data table and re-point its references | the data anchor follows; validation passes |
| S6 ambiguity | duplicate a hooked function | `ambiguous` reported, nothing patched in its place |
| S7 layout | extra DOL data section, different REL section alignment | analysis + build pass |
| S8 run-time code | a Gecko 04 write into text | rejected with message |

### 2.6 Acceptance for Track B milestones

- **B0 (kind 1 accepted):** a repacked / file-changed disc with clean DOL+REL installs on PC, Linux, Android (both
  paths), Switch, Switch 2, iOS (Mac) and plays; clean disc still byte-identical generated code.
- **B1 (resolver, no behaviour change):** all ~320 entries declared with class + fingerprint; on the clean disc 100 %
  `exact`; generated code and a 5,400-frame replay's RAMHASH equal to before; S0-S8 give the outcomes in 2.5 on PC.
- **B2 (kind 2 accepted):** S1, S3, S4, S5 install and race on every platform's build host; S2 / S6 / S8 give
  their messages; no platform asks the player for anything new.
- **B3 (player messages):** every refusal names the part ("system", "online", "feature") in plain words.

## 3. Track C: eight human racers

### 3.1 What "a player" means in the game today (audit map)

| Concept | Today | Limit | Source / to check |
|---|---|---|---|
| Racer entities | array of 8 (0x81A0D740, stride 0x1080) | 8 | confirmed |
| Racer count in a race | 8021B8C0 = 8 with 1-2 humans, 4 with 3-4 humans | 8 | confirmed |
| Human player slots | Player Entry counts humans (r17), split modes 1 / 2 / 4 | 4 | confirmed |
| Controller ports | SI / PADRead: 4 ports | 4 (hardware) | likely; how a racer picks its port: **unknown (E1)** |
| CPU flag | racer +0xBC (1 = CPU) | per racer | confirmed (leavers) |
| Cameras / viewports | 0x38 per viewport at 0x81A05D74, one per split view | 4 | confirmed; whether cameras feed the simulation: **unknown (E3)** |
| HUD | per split quarter; we tag draws per seat | 4 | confirmed (online-relay) |
| Network participants | netplay seats, 8 bytes per port per frame | 4 (LAN_ROOM_LIMIT, port arrays) | confirmed |
| Race init / results | Player Entry fn_1_13D2F0; results per racer | 8 racers | confirmed |

### 3.2 Experiments (offline first, all on PC, no network needed)

- **E1 input path:** in a 1-2 human race (8 racers), clear +0xBC on racer k (offline, scripted). Does it then read
  pad k, pad 0, or nothing? Trace the reads of the PADStatus buffer from the input function (818A6E60 is the
  stick function). Result: the place where "racer -> input" is decided.
- **E2 virtual pads 5-8:** if racers index a 4-entry pad buffer, redirect seats 4-7 to an extended buffer we fill
  (the netplay input is already per seat). Proof: 8 racers driven by 8 scripted input streams, offline, headless.
- **E3 camera independence (decides the design):** one camera mode on two instances from the same replay, but
  instance B's camera follows another racer. Compare SR_RAMHASH every frame. **Equal** = cameras are
  presentation only, so every device can run the game's native 1-view mode following its own racer, with the
  native full-screen HUD: no split-screen hack, the same for 2-8 players. **Different** = SR_RAMHASH_BLOCKS
  names the state that depends on the view (object activation, LOD, sound), which must then be made
  view-independent first.
- **E4 HUD source:** in 1-view mode, which racer the HUD reads (probably the first human). Patch point to make it
  the device's own seat.
- **E5 scale on one PC:** 8 headless instances in a localhost room (test_online_room.py `--players 8` after the
  protocol allows it): CPU cost, stall time, checksums.

### 3.3 Reuse vs expansion

- Reuse as is: the 8-racer simulation, lockstep transport (traffic grows linearly: 64 bytes per frame at 8),
  checksums, leaver -> CPU, relay, lobby, voting.
- Expand: seat arrays and protocol fields sized by a constant `NET_MAX_SEATS` (no literal 4 or 8 in the code),
  input injection for seats beyond 4 (E1 / E2), per-device camera + HUD (E3 / E4), Player Entry bypass for >4
  humans (online already selects characters), results screen for 8 humans.
- **No dependency on gear or character expansion.** Eight racers already exist with vanilla characters and
  gear (16 characters cover 8 seats). Only a cap above 8 racers would need table work (Track E), and that is
  not planned.

### 3.4 Acceptance

- **C1 audit done:** E1-E4 answered with evidence; table 3.1 has no "unknown".
- **C2 offline 8 humans:** 8 scripted input streams drive 8 racers through a full race on PC, headless, twice,
  equal RAMHASH; every racer finishes; no CPU flag set.
- **C3 local multi-instance:** 8 instances on one PC in lockstep, full race, checksums equal, each instance shows
  its own racer full screen.
- **C4 devices:** mixed room (PC, Switch, Switch 2, S23 + PC bots) of 8, full race, checksums equal, fps per device
  logged with mode and clocks.

## 4. Track D: online compatibility (R2 expanded)

### 4.1 What must match, by measurement

Compatibility = equal **simulation inputs**. A component counts as cosmetic only after a probe shows it doesn't
change the simulation:

- **Probe tool (`tools/compat_probe.py`):** two headless runs of the same recorded input (SR_REPLAY), config A
  vs config B, SR_RAMHASH every frame. Equal over a full race (plus menus) = neutral for that change. The
  probe uses the oracle we already trust for online (all of guest RAM).
- Defaults until probed: everything in the virtual disc is simulation-relevant; texture packs are neutral by
  construction (they never enter guest RAM) but get probed once; music packs are **not** neutral (the
  2026-11-20 desync); window size / aspect / Fit to screen / fps cap / GPU settings must be probed (the aspect
  patch changes the projection, which may feed culling).

### 4.2 The effective configuration fingerprint

Per component, one hash, exchanged in the hello (a list, not one opaque number, so the message can name the
difference):

1. executable: hash of DOL + REL as built (vanilla, data-only, or modified) + the recompiler version;
2. resolved patch table: which entries are active and where (from B1);
3. virtual disc overlay: per overridden file, path + hash (vanilla files are covered by 1 + the clean-disc ID);
4. data mods: gear stats, memory writes, Gecko lines in order;
5. simulation-relevant settings: host-picked rules (already sent), plus any setting the probe marks relevant;
6. NET_COMPAT (protocol only, no longer doubling as content version).

Cosmetic components (proven by the probe) are left out, so a texture pack never blocks a join.

**Messages** compare the lists: "The host has the mod files 10SONIC.DAT and 00.DAT that you don't" / "Your game
code differs from the host's (a modified game). Both players need the same game." / "Different online version:
update". No mod names are needed: paths and parts are enough.

### 4.3 Acceptance

- **D1 probe:** results table for texture packs, music packs, aspect, Fit, fps cap, resolution, MSAA on PC
  (each: neutral / relevant, with frames compared).
- **D2 fingerprint:** test_online_room.py cases: same everything joins; one changed mod file refused with the
  file named; texture pack difference joins; S1-modified game vs clean refused; after the refusal both games
  stay usable.

### 4.4 Lockstep stays

Lockstep keeps every machine's race identical, which state sync (Tweakbox) cannot. Change only if the harness
(Track F) shows, at realistic latency (150 ms RTT, 20 ms jitter), an input delay players can feel (proposal:
above 6 frames) or stalls above 1 % of frames. Next steps within lockstep: adaptive input delay per room from the
measured RTT + jitter, and a receive jitter buffer. Rollback stays a measured research item: first the cost of
one full snapshot (28 MB + GX / audio / timer state) on Switch and S23.

## 5. Track E: extensible content

### 5.1 Table relocation as a general mechanism

Tweakbox's gear technique, made general and mod-agnostic:

1. **Find** a table and all its references: data anchors from Track B (4.) give its address; dtk relocations
   (REL) and the resolved code give every instruction that loads it, every bounds compare and loop limit using
   its count.
2. **Grow** it in a runtime-allocated area (guest heap or a reserved high region), copy vanilla rows, add rows.
3. **Re-point** references through generated patches. Recompiled code can't be patched at run time, so the
   re-pointing happens at build time as resolved patches, or through an indirection the recompiler emits for
   declared tables. Either way the count is a variable, not a new constant.
4. **Validate** with S5 (expanded table) and the same invariants as B1.

Candidates: gear table (and gear -> model map), character table / Player Entry tiles (docs/notes/roster.md),
track list (MODDING.md step 4, research).

### 5.2 Identity, saves, dependencies, online

- **Stable ids:** content is named by a string id in its mod (`author.pack.item`). Runtime indices are
  assigned per session: vanilla items keep vanilla indices; added items get indices sorted by id, so every
  machine with the same content gets the same indices.
- **Saves:** the game's save keeps only vanilla indices (a save stays valid without the mod). Added content
  lives in a side file next to the save, keyed by id; a missing id falls back to a vanilla item with a note.
- **Dependencies:** `requires = id >= version` in mod.ini; missing / circular -> mod off with a reason (shown in
  the Mods page).
- **Online:** content ids + hashes are part of the fingerprint (4.2, component 3/4); index assignment by sorted
  id keeps the lockstep identical.
- No new fixed cap: counts come from what is loaded. Where the game stores an index in a byte (gear id), the
  limit is the game's (255), stated once in the doc, not hard-coded twice.

### 5.3 Dependencies and acceptance

- Technical dependency: E needs Track B's reference discovery (B1 layers 2-5). It does not need B2 (modified
  games) or Track C.
- **E1:** one added gear from a test mod: selectable, stats applied, vanilla save loads without the mod, two PCs
  online with the mod race with equal checksums, a third without it is refused with the gear's file named.
- **E2:** one added character tile (Player Entry), same checks.

## 6. Track F: validation and performance (foundation for all)

- **F1 CI:** game-free tests (tests/*.c, tools/test_*.py without a disc, the resolver's unit tests on synthetic
  PowerPC snippets we write ourselves) on Windows + Linux. Accept: green on a clean runner; a broken test fails it.
- **F2 vanilla golden run (local):** a fixed replay set (Metal City race, a story stage, 2P split, a 4P online room)
  with RAMHASH per frame stored as hashes in build/ (local; committing them needs the user's decision).
  Accept: every Track B / C / D / E change re-runs it; any difference blocks the change unless explained.
- **F3 performance baselines before B2 / C2:** tools/perf_test.py scenes on PC, Linux, Switch (OLED handheld + docked,
  stated clocks), Switch 2 (stock), S23 (10 min, temperature), one budget Android if available. Stored in
  perf/results/. Accept: every platform has a dated baseline; later changes report deltas against it.
- **F4 network harness:** a UDP impairment proxy (`tools/netem_proxy.py`: latency, jitter, loss, reorder,
  duplication, bandwidth cap) between instances; scenarios in test_online_room.py: 0/50/150/300 ms, 1/5 % loss,
  20 ms jitter, a slow seat (SR_TEST_GAME_LOAD_MS), a seat that drops, a seat that drops and returns. Measure
  stalls per minute, input delay, checksums. Accept: all scenarios scripted; a summary table per run.
- **F5 reconnect (gap):** today a dropped seat becomes a CPU racer for the rest of the race; rejoin between
  races is the realistic first goal (lobby keeps the seat). Design only after F4 shows the drop patterns.

## 7. Track A: four-player stabilization (current release line)

Separate from the research tracks and first in time: merge claude/linux-online and claude/switch2-online into
claude/online-relay, fix the open HUD items (the air tank gauge showing half at a full level 2 tank on the
S23, from the user's family play 2026-12-01; the 4th-seat HUD), the Switch 2 full race to the finish, release.
Accept: the online pass bar in STATE.md (full race, 3 back-to-back, relay, 4P mixed devices) with checksums equal.

## 8. Dependencies vs recommended order

**Hard technical dependencies (can't be done the other way round):**

- B2 (modified code accepted) needs B1 (resolver + classes + validation).
- E1 / E2 need B1's reference discovery (layers 2-5).
- D2's "executable" and "resolved patches" components need B1 to exist (until then: DOL/REL hash + NET_COMPAT).
- C2 / C3 need the C1 answers (E1-E4). C4 needs C3 + F4.
- Every B / C / D / E acceptance needs F2 (golden run) to show vanilla didn't change.

**Recommended order only (no technical need):**

- A before C4 (one online release line at a time; shared netplay.c).
- B0 early (small, low risk, real player value: modified-file discs).
- D1 before D2 (measure before deciding what counts).
- F3 before B2 and C2 (baselines must predate the big changes).
- 8-seat constants (`NET_MAX_SEATS`) introduced during A's merge work, so no new literal 4s appear.

**Independent tracks (can run in parallel):** A (release line), B (compatibility), C1 (eight-player research, PC
only, offline), D1 (probe), F1 / F3 / F4.

**Foundations that pay off for several objectives:** F2 golden run (all), B1 resolver (B, D, E, and 8P patches
written as declared entries), D's fingerprint (online for modified games and content), F4 harness (A, C, D).

**Quick wins (small, low risk):** F1 CI; B0 kind-1 discs; Gecko / memory writes into text rejected with a
message; a readable message for the unknown-dispatch fatal; D1 probe of texture and music packs.

**High-risk changes (own plan-mode session each, golden run before and after):** B1 table migration (touches
every hook), B2 setup gates, C2 input injection beyond 4 ports, E table relocation, any change of the lockstep
model.

## 9. Milestone overview

| Milestone | Track | Depends on | Accept (short) |
|---|---|---|---|
| F1 CI tests | F | - | green CI, red on a broken test |
| F2 golden run | F | - | stored hashes, re-run script |
| F3 baselines | F | - | dated perf per platform |
| B0 kind-1 discs | B | F2 | file-changed disc plays on all platforms; clean build byte-identical |
| A release | A | - | online pass bar |
| D1 probe | D | F2 | neutral / relevant table |
| C1 audit | C | - | E1-E4 answered |
| F4 net harness | F | - | scripted impairment scenarios |
| B1 resolver | B | F2 | all entries declared, 100 % exact on clean, S0-S8 outcomes |
| D2 fingerprint | D | D1 (+B1 for full form) | named-difference refusals in test_online_room |
| C2 offline 8 humans | C | C1 | 8 input streams, equal RAMHASH twice |
| B2 modified code | B | B1, F3 | S1/S3/S4/S5 race on every build host |
| C3 8 local instances | C | C2, F4 | lockstep, own view each |
| E1 added gear | E | B1 | selectable, saves safe, online fingerprint |
| C4 8 on devices | C | C3, A | mixed-device 8-seat race equal |
| E2 added character | E | E1 | same checks |
