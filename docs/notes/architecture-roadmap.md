# Architecture assessment and roadmap (revised 2026-12-01, second pass)

Kind: Plan. The single working roadmap for the long-term objectives. It replaces sections 5-7 of
docs/notes/ecosystem-research.md (that note keeps the inventory and per-project findings). Online release details:
docs/notes/opensmash-online-study.md. Approved in principle by the user 2026-12-01; this pass adds the user's
review findings, each checked in the source of the newest branches (`claude/linux-online` 3949f90 and
`claude/switch2-online` 8b6e04e both contain `claude/online-relay` a84e312).

Every statement carries one of: **[confirmed]** (read in our code or measured), **[rec]** (a recommendation, a
design choice), **[exp]** (needs the named experiment before anyone relies on it).

End-user goal: *Bring your own Riders. Open the game. Find your friends. Race together. It just works.*

## 0. Objectives and rules

1. Bring your own Riders, and it just works. 2. Native cross-platform online multiplayer. 3. Up to eight human
racers, scalable beyond. 4. Extensible content and modding. 5. The original game's identity, performance and
gameplay are kept.

Rules: mod-agnostic (no names, flags or lists; our own synthetic test cases), licenses respected (GPL studied,
never copied), nothing EGL-made, never the user's original disc (copies only), static recompilation stays the
architecture (no full emulator), deterministic lockstep stays unless measured otherwise, no endless research:
every research item has an exit criterion.

## 1. Tracks

| Track | What | Priority |
|---|---|---|
| A | Four-player online release (stabilization) | **now** |
| L | Loader safety and executable integrity | foundation, starts now (needed before any hash gate is relaxed) |
| F | Validation, tests, baselines, diagnostics | foundation, starts now |
| B | Universal compatibility (supplied games, resolver, capabilities) | after L1 + F2 |
| C | Eight-player research, then scalability abstractions | research now (PC, offline), production 8P later |
| D | Effective multiplayer compatibility | D1 now (small), D2 after B1 |
| E | Extensible content | after B1 |
| R | Long-term compatibility research (run-time code, Gecko, multi-REL, regions) | research only, after B2 |
| G | Render-only animation (rr-anim) and the Riders Rebuilt Animation Studio (section 13) | G1-G2 now (Sonic's Running Shoes), the rest long-term |

## 2. Track L: loader safety and executable integrity

### 2.1 Every verification gate today [confirmed]

| Gate | Where | What it checks |
|---|---|---|
| Disc ID + revision | tools/extract_iso.py | `GXEE8P`, revision 0 |
| Whole-disc SHA-1 | setup.ps1 `$IsoSha1` (+ again for the copy on the Switch SD, line 623), tools/setup_linux.py, rvz2iso `--sha1` on conversion, the no-PC Android `Installer.java` | Redump GXEE8P rev 0 |
| main.dol SHA-1 | extract_iso.py `DOL_SHA1` | always, even when the whole-disc check is skipped |
| _Main.rel SHA-1 | extract_iso.py `FILES` | always |
| **SonicR.str SHA-1** | extract_iso.py `FILES` | always (a separate file gate) |
| dtk analysis hash | config/GXEE8P/config.yml `hash:` (DOL + REL) | dtk refuses other inputs |
| Runtime | loader.c: DOL sections copied with no range check; REL: only section count <= 32 and fix size <= file size | none of the hashes above |

The setups pass `--no-verify-iso` to extract_iso.py because they checked the whole disc themselves; the file gates
inside it still run.

### 2.2 Weak points found in the loader [confirmed unless marked]

- DOL: `disc_read(dol_off + off, mem_phys(addr), size)` for each section, with no check that `addr..addr+size` is
  inside guest RAM, that offsets fit the file, or that sections don't overlap (loader.c around line 22).
- REL (`link_rel`): import table offset / size and relocation streams are trusted; a stream without
  R_DOLPHIN_END runs past the buffer; section indices and relocation targets are not range-checked; bss size is
  not bounded.
- FST: names and offsets are read as given (extract_iso.py and the virtual disc) [exp: audit di.c / mods
  virtual disc for the same pattern].
- **Code / image mismatch:** the runtime reads main.dol from the disc at boot. The recompiled code came from the
  baserom copy at build time, and nothing ties the two together. Unsupported instructions are handled at
  translation time [exp: confirm the recompiler refuses them rather than emitting a trap].

### 2.3 Work [rec]

- **L1 structural validation** in one shared module (C for the runtime, the same rules in Python for setup):
  bounded reads, offset + size overflow checks, every section inside guest RAM and not overlapping, REL section
  indices and relocation targets inside their sections, streams must end with R_DOLPHIN_END within the buffer,
  allocation caps, FST name / offset bounds. A failure gives a plain message, never undefined behaviour.
- **L2 build manifest:** at build time write `build_manifest` (hashes of the DOL, REL and every other file the
  build read, hle / patches resolution result, recompiler version, configure options). The runtime hashes the
  executable inputs it loads at boot and compares. On a mismatch: "the game files changed since this build: run
  setup again", and the game does not run. Clean-disc fast path: the manifest of a clean build lists the
  known-good hashes, so the check is one comparison.
- **L3 gate rework** (only after L1 + L2): the whole-disc SHA-1 and the SonicR.str check become information
  ("clean disc") instead of refusals; DOL / REL go through the resolver (Track B). The user's image is never
  written.

### 2.4 Acceptance

- L1: a fuzz corpus of our own malformed DOL / REL / FST headers (truncated, overflowing, overlapping, bad
  indices, missing END, huge bss) is refused with a message by both setup and runtime, and nothing crashes
  under AddressSanitizer on PC; the clean disc still boots byte-identically (F2).
- L2: changing one byte of the extracted DOL after a build makes the runtime refuse to start with the message; a
  clean rebuild runs; the check costs < 50 ms at boot on Switch.

## 3. Track B: universal compatibility

### 3.1 Kinds of supplied game, and what is unsupported now vs for good

| Kind | Test (by hashes and structure, never by name) | Status |
|---|---|---|
| 1. Same code, other files | DOL + REL equal to clean | **supported after L3** (virtual disc, no rebuild, every platform) |
| 2. Changed code | DOL or REL differ, structurally valid (L1) | **supported after B2** (rebuild on the build host + resolver) |
| 3a. Code written at run time (Gecko 04 / C2 into text, ASM injection) | detected writes into text ranges | **currently unsupported**: rejected with a message; research R1-R2 |
| 3b. Extra REL modules, code loaded dynamically | dtk / loader sees more modules or a load into unknown text | **currently unsupported**; R3 (multi-REL exists in the Heroes runtime) |
| 3c. Other regions / revisions | disc ID / revision differ | **currently unsupported**; R5 |
| 3d. Layouts the resolver can't map (beyond relocation, e.g. heavily rewritten engine code) | essential capabilities unresolved | **currently unsupported**, message names the part |
| Permanently unsupported | code that needs a full emulator to run (self-modifying code in the hot path, arbitrary JIT-like generation) | out of scope by architecture; message only |

### 3.2 Platforms and build hosts [confirmed for the paths that exist; iOS / Switch run-time loading: rec]

Recompiled output is game-derived and never shipped by us, so it is always built on the player's machine.

| Platform | Build host | Notes |
|---|---|---|
| Windows, Linux, macOS | the machine itself | Linux sandboxes (Flatpak) may lack a compiler [exp] |
| Android | the PC (installer) or the phone (no-PC app: on-phone clang, ~6 min) | the app loads the library it built from its private folder (works today) |
| iOS | a Mac only (iOS SDK) | iOS runs only signed code: every rebuild is re-signed; data-only (kind 1) needs no rebuild |
| Switch, Switch 2 | the PC (devkitPro / S2 SDK) | no on-console toolchain; run-time code loading not planned |

No platform needs a JIT. A pass on desktop is not a pass elsewhere: each platform's build is its own acceptance
item.

### 3.3 Capability resolver (layered, validated)

Entries come from hle.txt (12), patches.txt (195 lines), game_addrs.h (26) and 74 runtime constants [confirmed
counts]. Each becomes a declared entry with:

- **Identity layers** (stop at exactly one candidate): exact address + masked bytes; function identity from dtk's
  function list (normalized body hash, size, block count, CFG shape); context (callers / callees, unique
  references); data addresses only through operands of resolved code; patch sites as (function, offset) with the
  expected instruction pattern.
- **Preconditions** (a unique match is not semantic compatibility): the registers the hook reads / writes are
  live / dead as assumed at that site (liveness from the recompiler's own analysis), the expected control flow
  around the site (block boundaries, branch shape), struct layout assumptions (offsets the hook uses are accessed
  with the same widths in the function), referenced data (types / ranges at known reads), and per-hook
  preconditions written down with the entry.
- **Fallback kind:** `original-ok` (if unresolved, the original recompiled game function runs: most HLE speedups
  and polish), `required` (no correct execution without it: context switch, OSLink, frame end, DVD / VI / AX glue).
- **Capabilities:** entries grouped so they resolve or fail together ("Fit to screen" = projection + HUD + 2D
  patches; "online HUD" = per-seat tags + solo camera + results; "Super Sonic rules" = its stat hooks). A
  capability is on only if all its required entries pass, so no half-enabled feature.
- **Classes** per capability: essential (stop with a message), online-required (offline still works), optional
  (off, one line on the About page).
- **Behaviour check:** a headless smoke run on the build host (boot, title, scripted race, F2 replays) checks the
  invariants of resolved data entries; on consoles / iOS the desktop build of the same game runs the check.

### 3.4 Synthetic corpus (generator committed, outputs local, built from the user's clean disc on copies)

S0 repack; S1 data change; S2 changed instruction in an optional and in an essential function; S3 relocated
function; S4 shifted REL layout; S5 expanded table; S6 duplicated function (ambiguity); S7 extra DOL section /
REL alignment; S8 Gecko write into text; **S9 changed register usage at a hook site** (same bytes elsewhere);
**S10 relocated data with code unchanged**; **S11 changed table size with the old count compare left**; **S12
invalid inputs** (reuses the L1 fuzz corpus); **S13 interacting patches** (two capabilities touching neighbouring
sites, one resolvable and one not: the resolvable one must stay consistent).

### 3.5 Acceptance

- B0 (= L3 for kind 1): a file-changed disc with clean DOL + REL installs and plays on every platform; the clean
  disc gives byte-identical generated code.
- B1: every entry declared with identity, preconditions, fallback kind, capability and class; clean disc 100 %
  exact, generated code and F2 replays unchanged; S0-S13 give their expected outcomes on PC.
- B2: S1 / S3 / S4 / S5 / S10 / S11 build and race on every build host; S2 / S6 / S8 / S9 / S12 / S13 give their
  messages or consistent partial capabilities.

## 4. Track R: long-term compatibility research (exit criterion: a written yes / no / how per item)

- R1 **install-time application** of memory-write and Gecko codes that target text: apply them to the executable
  copy before recompiling (an ahead-of-time version of what a code handler would do at boot). Exit: S8 runs with
  the change in effect.
- R2 **ahead-of-time recompilation of injected code** (Gecko C2 / ASM blocks): translate the injected block as an
  extra function and patch the branch at install. Exit: a synthetic C2 hook that adds a counter works.
- R3 **multi-module support** (extra RELs, OSLink of more modules): port the Heroes runtime's multi-REL work
  (Heroes 9cc7934). Exit: a synthetic second REL loads and its code runs.
- R4 **limited interpretation**: a small interpreter only for code that appears at run time in non-hot paths,
  with a hard budget, never a general fallback. Exit: measured cost + a decision.
- R5 **other regions / revisions**: dtk + resolver against another disc's SDK layout. Exit: a list of what fails.
- R6 **layouts beyond relocation**: how far identity layers carry through compiler-level rewrites. Exit: a
  measured resolution rate on our S-corpus extensions.

## 5. Track C: eight players

Audit, experiments E1 / E3 and the phased plan (2026-12-11): [eight-players.md](eight-players.md).

### 5.1 Confirmed four-seat assumptions in the code [confirmed]

- `runtime/src/si.c`: `static GcPad g_det_latch[4]`, filled by `netplay_latch(g_det_latch)`, read as
  `g_det_latch[ch & 3]`. Raising MAXP without changing this lets netplay write past the array.
- `netplay.c`: `#define MAXP LAN_MAX_PLAYERS` (4, lan_lobby.h); `hud_tasks[HUD_GROUPS][4]` and four-seat loops in
  HUD registration; racer identification through the physical pad structures.
- `M_VOTES`: a fixed `uint8_t m[12]` that writes `m[8 + p]` for `p < MAXP`: overflows at MAXP > 4.
- Go relay: `maxSeats = 4`, `maxPayload = 1024` (server/relay/proto.go).
- `GAME_MODE()` (game_addrs.h) maps values of 8021B8C0, which is really the racer count, to "race" / "multiplayer"
  modes.
- The GameCube SI has four physical channels; Player Entry stores 8 racers with 1-2 humans, 4 with 3-4.

### 5.2 Separate concepts, separate limits [rec]

| Concept | Limit | Owner |
|---|---|---|
| Physical controller ports | 4, as the hardware (si.c stays four-channel) | si.c |
| Logical racer inputs | `MAX_RACER_INPUTS` (8 now) | a new input layer above SI, fed by netplay / replay / scripts |
| Network seats | `NET_MAX_SEATS` | netplay, lobby, relay protocol (sent in the hello, not compiled into peers) |
| Racing entities | the game's 8 | game |
| Spectators | `NET_MAX_SPECTATORS` (0 in production now) | netplay |
| Cameras / HUD views | per device: 1 own view (+ split modes for local play) | gx_render / HUD tagging |
| Game mode | from the game's mode variables, not from the racer count | game_addrs (GAME_MODE rewrite) |

These abstractions come in during Track A's merge where they touch the same code, with every limit still at 4 in
production. Eight is enabled only after C3.

### 5.3 Experiments

- E1 input path: how a racer chooses its input (pad index from the racer, a port table, or player number).
- E2 logical inputs 5-8: feed racers 4-7 from the logical input layer above SI (no fifth SI channel).
- **E3 camera independence (priority):** two runs from the same replay, one view following another racer. A
  differing full-memory checksum is **not** by itself gameplay divergence. Trace the differing blocks
  (SR_RAMHASH_BLOCKS, then a write tracer) and classify each changed range: presentation-only (camera, view
  matrices, culling lists used only for drawing, sound panning) or simulation (object activation, RNG draws,
  collision, timing, AI). Then test the classification: does the simulation state (racer positions, RNG,
  object states, timers) stay equal over full races? Presentation state is to be **moved out of** the shared
  deterministic state or recomputed per device. Ranges are never left out of the checksum to hide differences.
  Rendering and simulation time are measured before and after.
- E4 HUD source: which racer the native single-view HUD reads; the patch point to make it the device's seat.
- E5 eight headless instances on one PC.
- E6 game flow audit for 8 humans: Player Entry / character selection, race initialization, the CPU flag
  (+0xBC), finish detection, results, Retry.

### 5.4 Acceptance

- C1: E1-E4 + E6 answered with evidence; table 5.2's owners agree with the code.
- C2 offline 8 humans: 8 logical input streams drive 8 racers; **each racer is proven human-controlled until its
  own finish** (per-racer input-driven state changes logged up to the finish frame; the game may hand a finished
  racer to the CPU, which is allowed after that frame); two runs give equal RAMHASH.
- C3: 8 instances in lockstep on one PC, full race, checksums equal, each shows its own racer full screen.
- C4: a mixed-device 8-seat room, full race, checksums equal, fps per device (mode and clocks stated).

## 6. Transport and protocol scalability (affects four players now)

### 6.1 Sizes in the current code [confirmed]

- Input packet (net_send_input_to): 14-byte header + up to `MAX_FRAMES = 32` unacknowledged frames x 8 bytes x
  seats carried + up to 8 checksums x 8 bytes. The host carries all seats: max **1,102 bytes at 4 players**, 2,126
  at 8.
- Relay: the client wraps up to its 1,600-byte buffer (relay_wrap adds 13 bytes); **the server drops DATA whose
  payload exceeds 1,024 bytes** (server.go line 636).
- Receive buffers: 1,500 bytes (netplay.c).
- `M_VOTES`: fixed 12 bytes (see 5.1).

### 6.2 Consequence [exp, strong reading of the code]

On the relay, once about 30 frames are unacknowledged (a loss burst or a stall of half a second), the host's
packet becomes larger than the server accepts, and every later packet starts from the same old acknowledgement.
The resend that should recover the race is dropped each time, so a four-player relay room can stall until the
timeout. On LAN / direct the 1,500-byte receive buffer holds 4 players, but 8 would not fit.

### 6.3 Work [rec] and tests

- Batch size computed per packet from the active seat count, the transport budget (relay payload, a safe UDP
  size of ~1,200 bytes for every path) and the real header / checksum overhead. Never a fixed MAX_FRAMES.
- The relay budget comes from the server's welcome (not compiled into the client).
- Audit relay wrap / unwrap, receive truncation (a truncated datagram must be dropped, not parsed), acks and
  retransmission.
- Regression tests (tools/test_online_protocol.py + a C unit test): delayed acks filling the whole window, maximum
  seats, packet loss, malformed / truncated messages, votes at the seat limit. Each test also runs at NET_MAX_SEATS 8
  in a test build.

## 7. Relay topology and latency [rec, measured by the F4 harness]

Compare (a) today's host-mediated star (guest -> host -> guest, over the relay four legs) with (b) relay fan-out
(each machine sends its input once with seat mask "everyone"), at 2, 4 and 8 seats. Measure: automatic input delay,
end-to-end input delivery time, host upload, relay ingress / egress, CPU and memory, stalls and retransmissions,
behaviour under loss and jitter, slow and disconnected clients.

Constraints: deterministic input delivery, consistent departure events (a departure is decided once, by the host,
on a frame everyone applies), session authority stays with the host (start, rules, votes, departures), desync
detection keeps working. A host-independent input path is not a host-independent session. Delay stays fixed during
a race and is measured again between races. The current transport stays available until (b) passes.

Connectivity: one outgoing UDP flow to the relay solves most NAT problems, but **not every network**: networks that
block outbound UDP or the port, captive portals and some school / work firewalls will still fail. Messages say so;
LAN and direct stay as alternatives.

## 8. Track D: effective multiplayer compatibility

- **What is fingerprinted:** the *effective game filesystem* (the resolved content of every file the game can
  read, after the virtual disc, whatever its source: the supplied disc itself, an overlay, or a data patch), the
  executable identity, resolved patches / active capabilities, runtime semantics that affect simulation (recompiler
  version, deterministic settings, host rules), content ids. Two discs with the same DOL / REL but different
  embedded gameplay files differ; the same content packaged differently matches.
- **Cost:** per-file content hashes computed once at setup and cached in the build manifest (L2), so joining
  costs a list comparison.
- **Cosmetic exceptions** only with evidence: the replay probe (D1) is evidence for the tested configuration and
  scenario. Coverage grows over tracks, characters, menus and modes (story, WGP, survival, split screen) before a
  category is treated as cosmetic. Texture packs (GPU-side only) are the first candidate; music packs are known
  relevant (2026-11-20 desync).
- **Use:** the room list hides or marks incompatible rooms, private room joins and Quick Race match only
  compatible players, and the message names the difference in plain words (a file path, "game code", "a
  setting"). No game or mod names as criteria.
- Acceptance D2: two discs differing only in one embedded gameplay file are refused with that file named; a
  repacked identical disc joins; texture packs join; Quick Race never pairs incompatible players (test_online_room).

## 9. Diagnostics

- Desync report (one file, the bug form asks for it): frame, block, both checksums, the log tail; optionally per
  subsystem: racer state summary, the input streams of the last N frames, RNG state, stage / object counters,
  scheduler and timing counters, the effective configuration and active capabilities. The full-memory checksum
  stays the primary safeguard.
- Privacy and the game-data guard: no raw guest memory, no assets, no session tokens, no private room codes, no
  file paths beyond the program's own folder names, no IP addresses.
- Slow simulation vs network: the connection box and the logs separate "waiting for a packet" from "this device
  took longer than 16.7 ms to simulate". Relay and adaptive delay can't fix a device that can't sustain 60 fps; the
  lobby names that seat.

## 10. Track F: validation and performance

- F1 CI: game-free tests on Windows + Linux (C unit tests, protocol tests, resolver tests on our own PowerPC
  snippets).
- F2 vanilla golden runs (local): fixed replays (Metal City race, a story stage, 2P split, a 4P online room) with
  per-frame RAMHASH stored as hashes in build/.
- F3 performance baselines per platform (PC, Linux, Switch handheld + docked with clocks, Switch 2 stock, S23 with
  temperature) in perf/results/, before B2 and C2.
- F4 network harness: a UDP impairment proxy (latency, jitter, loss, reorder, duplication, bandwidth) with
  scripted scenarios, slow seat (SR_TEST_GAME_LOAD_MS), drop, drop-and-return; reports stalls, delay, checksums.
- F5 rejoin between races (design after F4).

## 11. Implementation order (hard dependencies marked "needs")

**Next release scope (user, 2026-12-01, yes / no per item):** yes: four-player online (after the packet budget
fix), our relay server on Oracle Always Free US East as the internet default (LAN / direct stay), Linux / Steam Deck
online, the Switch 2 online app (experimental), the #42 Mali fix (whole safe mode if the single setting is not found
in time), FPS drop reports on every platform (check a frame cap below 60 against the target), a live "Online now"
count on website + launcher, the guest-to-guest relay shortcut only if the harness proves it, the 32-bit no-PC
Android app as an official download (#45 PowerVR freeze as a known issue), #35 Fit-to-screen model fix + the speed
view, a first compatibility check naming differing mod / game files (texture packs allowed). No: music packs, #37
volume sliders.

| # | Milestone | Track | Needs | Acceptance |
|---|---|---|---|---|
| 1 | Packet budget fix + protocol regression tests (6.3) **[done 2026-12-01, PC: 80cd191]** | A | - | delayed-ack window test passes over the relay; no packet above budget; 4P relay room survives a 1 s stall |
| 2 | **[merge done: 532d8d8]** Merge linux-online + switch2-online into online-relay; seat / input / view constants introduced at 4 (5.2) | A | - | all targets build; F2-style 4P PC room equal |
| 3 | 4P release blockers: air tank gauge, 4th-seat HUD, relay deploy + measure, harness pass (F4), Switch 2 full race | A | 1, 2 | the online pass bar (STATE.md) |
| 4 | F1 CI + F2 golden runs | F | - | green CI; stored golden hashes |
| 5 | L1 structural validation + fuzz corpus | L | 4 | 2.4 |
| 6 | L2 build manifest | L | 5 | 2.4 |
| 7 | C1 experiments E1-E4, E6 (PC, offline) | C | - | 5.4 C1 |
| 8 | D1 probe (+ coverage plan) | D | 4 | neutral / relevant table |
| 9 | B0 / L3 kind-1 discs | B | 5, 6 | 3.5 B0 |
| 10 | B1 resolver + capabilities | B | 4, 6 | 3.5 B1 |
| 11 | D2 effective fingerprint | D | 6, 8 (+10 for capabilities) | section 8 |
| 12 | C2 offline 8 humans | C | 7 | 5.4 C2 |
| 13 | F3 baselines | F | - | before 14 / 15 |
| 14 | B2 changed code on every build host | B | 10, 13 | 3.5 B2 |
| 15 | C3 local 8 instances, topology comparison (7) | C | 1, 12, F4 | 5.4 C3 + section 7 table |
| 16 | E content (gear, then character) | E | 10 | content acceptance (below) |
| 17 | C4 eight on devices, production 8P | C | 3, 15 | 5.4 C4 |
| 18 | R1-R6 research | R | 14 | each item's exit criterion |
| 19 | G1-G2 native override + arms-back run prototype | G | - | 13.6 G2 |
| 20 | G3 `.rrmot` / `.rrprofile` format + shared evaluator | G | 19 | 13.6 G3 |
| 21 | G4-G6 pose editor, timeline, live link to the game | G | 20 | 13.6 G6 |
| 22 | G7-G8 standalone Studio, launcher pack manager | G | 21 | 13.6 G8 |
| 23 | G9 other characters and supplied editions (skeleton discovery, retargeting) | G | 20, 10 | 13.6 G9 |

Independent now: 1-3 (release line), 4, 7, 19. Quick wins: 1, 4, 8, the Gecko-into-text message, a readable message
for an unknown dispatch target (cpu.c rt_fatal). High-risk (own plan-mode session, golden runs before and after):
10, 14, 12, 16, any change of topology (15).

## 12. Track E: extensible content (unchanged in substance)

Table relocation as a general mechanism: find the table and its references (B1's data anchors and dtk
relocations), grow it in a runtime-allocated area, re-point references at build time through resolved patches
(recompiled code can't be patched at run time), count as a variable, validate with S5 / S11. Stable string ids
(`author.pack.item`), indices assigned per session sorted by id; saves keep vanilla indices with a side file for
added content; `requires =` dependencies; content ids in the D2 fingerprint. No new fixed caps beyond the game's own
storage (a byte gear id = 255). Acceptance: one added gear (then one character tile) selectable, stats applied,
vanilla save loads without the mod, two machines with the content race equal, a third without it is refused with
the content named. Eight players do not depend on this track.

### 12.1 Custom Extreme Gear framework (user vision 2026-12-04; full text: docs/SONICS_SHOES_MASTER_SPEC.md)

Sonic's Shoes is the first added gear and the test bed. What its code already does, and where each piece goes:

| Piece | Now (claude/sonics-shoes) | Generic form [rec] |
|---|---|---|
| Table growth | moves.txt moves the gear table, selector, gear -> flag table; imm.txt raises the loop counts 41 -> 42 | count as a variable; N added gears; same relocation |
| Record | cloned from an archetype record (skate 35), own flag 76, char mask Sonic only | archetype + manifest overrides (stats, chars, type) |
| Player Entry card | menu texture and sprite lists copied to free RAM, 2 entries appended; hooks 81940898 / 81940274 / 81940418 return our sprite / text ids for the added gear | one appended texture + sprites per added gear, keyed by gear id |
| Icon | `gear_icon_render` draws the textured shoe geometry from PS00. It also accepts explicit sub-object and mesh-set indices from a converted model. | PNG from the package, or render its converted model with the package's mesh selection |
| Name lettering | built from the game's own name pictures, same format and palette | same, from the package's name string |
| Description | new string in the menu font table (line breaks ours) | same, from the manifest |
| Model | the file named after the gear number is served as the character's own file | file alias / package model converted at import |
| Animation | rr-anim (render only), race and Player Entry preview | per-gear animation profile; archetype fallback |
| Online | card hooks and the gear itself off in a session | content ids + gameplay hash in the D2 fingerprint |

Rules: declarative packages only (no code); gameplay from built-in behaviours chosen by the archetype; stable
string ids mapped to session indices; saves keep vanilla indices plus a side file; a missing gear falls back to its
archetype's default; cosmetic data never enters the gameplay hash. Formats: glTF/GLB + PNG + a TOML/INI manifest,
reusing the mods folder. Next step after the Shoes checkpoints: split `shoes_gear.c` into a gear registry
(`gear_ext.c`: list of added gears, card/name/description/icon/model plumbing) and the Shoes behaviours.
Acceptance: the test in the spec (original Blender gear imported through the launcher, native in the menu, races,
removable without touching saves).

## 13. Track G: render-only animation and the Riders Rebuilt Animation Studio (user, 2026-12-03)

Long-term objective: a public, visual animation editor for ordinary players (the **Riders Rebuilt Animation
Studio**), opened from the launcher's Tools / Modding section, that makes and tests animations for any compatible
character and gear and shares them as packs. The first user of the system is Sonic's Running Shoes (an original,
Modern-Sonic-style run on foot; plan in docs/notes/speed-shoes.md). Every piece built for that gear must already fit
the Studio, so nothing below may be hard-wired to Sonic, one gear, 71 nodes or one platform.

### 13.1 What exists [confirmed, PC, 2026-12-03, branch of the Running Shoes work]

- **Render-only override** (`runtime/src/rr_anim.c`): at the racer's draw the game's own pose is rebuilt exactly on
  the host (self-test difference 0.00000), our pose replaces it, and our bone matrices are swapped into the GPU
  command stream as the game thread writes them (the write-gather pipe); guest RAM keeps the game's bytes (RAMHASH
  on vs off equal over 8800 steps, PC). The game's pose,
  RAM checksum, replays and online sync stay vanilla. Hooks: the racer draw tasks and the SDK matrix loads, listed
  in `config/GXEE8P/patches.txt` (rr-anim section).
- **Procedural run rig** (`runtime/src/rr_run.c`): key-pose foot path + two-bone leg IK, lean, arms back, gear hidden;
  test tools `SR_RRANIM_ROT` / `SR_RRANIM_HIDE` (`runtime/src/rr_pose.c`).

### 13.2 Design rules (so today's code does not block the Studio) [rec]

1. **Render-only by default.** A cosmetic pack never writes guest RAM, never changes game state, and is never part
   of the online fingerprint (Track D2): two players with different cosmetic packs race together. Check: golden
   RAMHASH replay identical with packs on and off (Track F). Anything that changes gameplay (state timings, hit
   boxes, a new gear's rules) is not an animation pack; it is content (Track E) and is synced as such.
2. **One evaluator** (C, no platform code, no allocation per frame) used by the game on every platform and by the
   Studio; the Studio never has its own interpretation of a file.
3. **Skeleton signatures, not character ids.** A motion binds to a skeleton by node count + parent list +
   rest-pose hash; characters, costumes and supplied editions are matched by signature (bring your own Riders).
   Bones are addressed by index with optional readable labels from a per-signature label file.
4. **No fixed caps** beyond the format's own limits: node count, clip count, states, layers and racers are counts in
   the file or the session (eight racers and more, Track C).
5. **Time from game steps**, never wall clock or render frames (same look at 30 / 60 fps and in replays).
6. **Light:** the evaluator must fit the Switch, Switch 2 and Android frame budget with eight racers (measure on
   hardware, state mode and clocks).
7. **No copyrighted assets in packs:** packs hold our own numbers (keys, curves, parameters) and metadata only; no
   meshes, textures or motions from the disc or from other games. Skeleton previews are read from the player's own
   disc at run time.
8. **Blender optional:** an exporter / importer may come later; nothing requires it.

### 13.3 Formats [rec]

- `.rrmot` (one clip, text, diffable): format version, skeleton signature, frame rate, loop, per-bone tracks
  (rotation, optional translation / scale), interpolation per key (step / linear / eased / Bezier), optional
  procedural layers (IK foot planting, lean, follow-through springs) with parameters.
- `.rrprofile` (one character + gear, or a default for a skeleton): states (idle, start, run, sprint, boost, brake,
  turn, drift, jump, air, trick, land, grind, fly, damage, turbulence, finish, victory, ...), the clip(s) per state,
  speed bands and speed-dependent playback, transition blend times, layers.
- Pack manifest: name, author, version, description, compatible skeleton signatures (and character names for
  display only), states covered, dependencies, licence. The loader validates, reports conflicts (two packs for one
  state), and supports enable / disable / restore defaults; one plain line explains every refusal.

### 13.4 Studio features (grown in phases)

3D preview from the player's own files (any compatible character, costumes, gear shown or hidden, camera
controls, skeleton view); bone picking in the viewport and in a hierarchy with readable names; rotate / translate
handles; reset bone / pose; keyframes, timeline, scrubbing, frame-by-frame, speed, loops; copy / paste and mirrored
poses; undo / redo; onion skinning; interpolation and blending; IK and foot planting; procedural layers; joint limits
with an override; project save / load; state assignment with speed-dependent playback and transitions, per
character and per gear; in-game testing (live reload, real-time preview, test environment, slow motion /
frame-by-frame, speed and transition tests) through the same evaluator; pack export.

### 13.5 Editions and other characters [exp]

Skeleton discovery on supplied games (Track B anchors find the draw hooks; the node list gives the signature),
mapping labels per signature, retargeting research (mapping a motion between two skeletons by labelled bones and
rest-pose differences), clear diagnostics for unsupported skeletons. Exit criterion for retargeting: a written
yes / no / how with one tested pair.

### 13.6 Phases (user's priority order) and acceptance

| Phase | What | Acceptance |
|---|---|---|
| G1 | Prove the native override | every bone matrix of the drawn racer replaced (log counters), game RAM unchanged (RAMHASH equal with it on / off) |
| G2 | Arms-back run prototype (Sonic's Running Shoes P1) | the user watches a capture of Sonic running through Metal City and accepts the look |
| G3 | Reusable format + evaluator | the G2 run loaded from `.rrmot` / `.rrprofile` gives the same matrices as the built-in rig; signature mismatch refused with one line |
| G4 | Skeleton / pose editor (in-game F1 first) | pick, rotate, reset, save a pose on a live racer |
| G5 | Keyframes and timeline | a clip made from scratch, scrubbed and looped in a race |
| G6 | Editor connected to the game runtime | live reload of a saved clip without restarting the race |
| G7 | Standalone Studio (Windows first) | opens a project, previews from local files, exports a pack the game loads on PC, Switch and Android |
| G8 | Launcher pack management | enable / disable / restore defaults / conflict report; online race with different packs on each side stays in sync |
| G9 | More characters and editions | a second skeleton driven by a pack; an edition's character found by signature |
