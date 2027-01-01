# Known game addresses

**Reference.** Moved from docs/REFERENCE.md on 2026-11-03 (content unchanged). Index: [REFERENCE.md](../REFERENCE.md).

Legend: **[confirmed]** = verified directly; **[likely]** = strong evidence, not proven; **[uncertain]** = guess / needs work.

## Known game addresses

- `8021B8C0` is really the **racer count** (2026-11-22): Player Entry (fn_1_13D2F0) stores 8 with 1-2 players, else 4,
  at 8193F6DC (r17 = the human players); other modes and the menus store their own (1, 4, 8). 422 reads in the REL.
  Online races set it to the players (patches.txt, no CPU racers); the runtime reads it through `GAME_MODE()`.
- `8021B8C0` (.sdata, `GAME_TOP_MODE`): 1 = intro / title / attract / menus (Player Entry seen), 8 = races (demo
  and Free Race seen). Found 2026-11-03 by RAM dumps on the phone + a PC menu route; other modes unchecked.
  **Not "racing now":** 8 can stay on in menus (Player Entry in a non-deterministic run; the user's Extras and
  Theater after story mode).
- `8021C1AC` (.sdata, `GAME_MENU_FLAG`): 1 in every menu dumped (title, save select, Player Entry, Normal Race,
  Extras), 0 in races, paused or in the quit dialog; blips to 1 for single frames during a race (found
  2026-11-07, RAM dumps, det route) [likely]. `8021C2FC` looks like a screen id (2 title, 1 Normal Race menu,
  0 Extras, 0x10 race) [uncertain].
- `801DFC80` (main.dol .bss, `GAME_RACE_PHASE`): 0x10 before a race, 0xA from the player's finish line through
  the results screen [confirmed, every track]. **During a race the value depends on the track** (a two-copy room
  through tracks 1-15, 2026-12-25): 0xE on tracks 1, 2, 4, 6, 9, 10, 12, 14; 0xD on 3 and 11; 0x16 on 5 and 13; 3 on 8
  (16 is 8's pair); 7 and 15 keep 0x10. Never use "== 0xE" as "a race runs": the sign every track gives is the first
  racer's state (+0x1034) turning 1, "on the start line", when the stage is loaded (`race_live`, netplay.c). 9 shows
  for ten seconds at a time on some tracks (lap crossings seen on track 7). Rejected as race/results flags: `8021C1B8` (0 racing but 1/3/7 for
  seconds), the 8-racer array at `801D746C` (stride 0x128; 1 racing, 2 results, but 2 during jumps).

Guest addresses as the port sees them (REL linked at 0x81800000; original GameCube REL addresses + 0x01404300).
`fn_`/`f_` names are dtk's. Where they were found: grep the address in HISTORY.md.

| What | Address | Notes |
|---|---|---|
| `main` | 80007A48 | |
| Frame end | `fn_8000610C` | GXCopyDisp 800312F0 → GXDrawDone 80030464 → VISetNextFrameBuffer; draw sync token 0xB00B (GXSetDrawSync 800303B0); retrace-count loop 800061C8 |
| VIWaitForRetrace | 80017038 | hooked by frame_pacing.c |
| Game's 30 fps mode | 8021BB7C (mode, u32), 8021BB80 (toggle), 8021BBF4 (f32 step multiplier = mode+1) | only setter `fn_1_4D310`; scenes use (mode+1) × 8021B8EC |
| Idle loop (SelectThread) | 8000D460 (OSEnableInterrupts) from 80010574 | shows as game-core idle in `[profile]` |
| DSPCheckMailToDSP / DSP handler | 80025E84 / `fn_8002612C` | |
| `__AI_SRC_INIT` | `fn_8001A5CC` | AISCNT 0xCC006C08 timing (boot stall fix) |
| DVDLowRead | `fn_80012408` | |
| memcpy / memset / memmove | 80003540 / 80003458 / 8003A354 | native in hle_misc.c |
| PSMTX/PSVEC routines | 8004C58C-8004D09C | e.g. 8004CF6C PSVECNormalize |
| Projection (widescreen) | `fn_800645DC`, REL text 0x14115C | patches.txt |
| r13 set / GQR clear | 80003334 / 8000A33C | |
| Menu task / screen | task list head pointer 8021C30C (nodes linked through +0x08); the menu task has update fn 819130B8 at +0x00, work pointer +0x10, screen = byte at +0x14 | 0x0D save screens + title, 0x10 Normal Race, 0x0F Mode Select, 0x13 Tag step, 0x14 Survival submenu, 0x15/0x19/0x24 Shop, 0x16 Track Select, 0x18 Player Entry (all modes); no menu task in loading/races. Work +0xB8 + player = Player Entry state (0 not joined, 1 character, 2 board, 4 done, 5 all ready). Player 2's B at state 0 goes back to Track Select. RAM dumps of the 2P route, 2026-11-14 (netplay.c online_rules) |
| Player Entry task | update fn 8193D3AC, work = menu work + 0x80 (803E2958 in the menus seen) | work +0x20 + character: "taken" bytes (set when picked, 8193DF8C; the cursor skips taken ones, 8193DE9C; character unlock read at 81AAD3A0 + character); +0x38 + player: entry state; +0x3C + player: character under the cursor |
| Time Attack race clock | 81A16E40 | hundredths, seconds, minutes of the whole race (HUD TIME; keeps running after the line); racer +0xFF8 = current lap; laps done racer +0x102B, current lap +0x102A; track (stage number 1-16) byte 81A16CAB; Time Attack = racer count 8021B8C0 == 1 [confirmed PC 2026-12-10, notes/leaderboards.md] |
| Per-gear word list | 81A86DD4 (bss, u32 per gear id, read at 81816D8C) | holds the game's own gears only; ids past it (the Shoes) read other data: the computer driving a Shoes racer left the course (#59; patches.txt maps the Shoes to their cloned skate gear) [confirmed PC 2026-12-11] |
| Finished racer | racer +0xBC | set when the game takes over a racer after the finish line (as for a CPU racer); prize_rings.c uses its 0 -> 1 change as the finish [confirmed PC 2026-12-11] |
| Menu race kind | menu work (menu task +0x10) +0x0E | 0 Free Race, 1 Time Attack, 2 World Grand Prix, 3 Tag Mode, 4 Survival; set at the Normal Race / Mode Select screens and kept through Player Entry [confirmed PC 2026-12-11] |
| Menu exit kind | menu work +0x3C | read by menu screen 0x01 (exit switch, table 819F2254) after screen 0x00 fades out: 0 Free Race, 3 Story (case 819152C0: 81A16CA0 = 100, then the scene dispatcher f_8183D4C0 starts the story manager 8193B84C). Screen 0x17 starts the Player Entry task (8193D3AC, at work +0x24; waits for menu task +0x0C != 0), 0x18 runs it: done -> screen 0, Back -> 0x16 [confirmed PC 2026-12-14, #102] |
| Next scene / menu return | 81A16CA0 (next scene for f_8183D4C0: 100 story, 200/300/400-700/800 others); 81A8744C (the menu start, screen 0x02, returns to screen group 81A8744C / 10: 5 = Story menu; the Story menu A writes 50 + story; the menu start resets the story step counter 819F3888 to -1) | after a story scene or race f_818AF588 restarts the story manager at 818AFF98 while 819F3888 != -1, else the menu (818AFFB4) [confirmed PC 2026-12-14, #102] |
| Menu sprite groups | table at *81A871F8, 128 entries of 0xC0: +0x4E group, +0x57 bit 0x04 shown | f_818F7F30(group, on) shows / hides a group (Track Select group 6 is hidden before Player Entry). Story screen: groups 3, 4, 5 (5 = list, preview, "Story Mode" label); Player Entry adds 7 [confirmed PC 2026-12-14, #102] |
| Player count | 8021B8C8 | stage suffix table REL rodata 0x2DA8+8 = "VMM" |
| Scene counter | 8021BB64 | resets per scene (perf test) |
| OS controller type | 80122014 | |
| Gear table | 0x819EA240 | 41 records × 0x1D0; +0x00 character mask, +0x10 top speed mod; level blocks 0x68/0x84/0xA0 (the older "+0x64" is off by 4); gear 18 = Chaos Emerald; speeds × 216 = km/h |
| Player array | 0x81A0D740 | 8 × 0x1080; +0xBB gear id (18 Chaos Emerald); +0x1034 ability mask, NOT gear id (5 for both Blue Star and Super Sonic); +0x1E4 position, level stats +0x8DC/+0x914/+0x94C [confirmed, PC 2026-11-18] |
| Camera | 0x81A05D74 | 0x38 per viewport; eye +0x14, target +0x20; view matrix 0x81A0583C; writer not found |
| Save data struct | 81AAD000 (0x6F0 bytes = card file offset 0x1460) | tracks +0x004..+0x013; +0x002 course flag [likely]; gear +0x348+i (bit 0 owned; Chaos Emerald byte 0x81AAD348+18); characters +0x3A0+c (== 1); time records +0x3BA [likely]; card checksum u16 at file 0x1440 (formula unknown: make a save by SR_POKEAT + the Shop autosave, HISTORY 2026-11-14 late night); +0x6E8 the Shop ring total (u32, shown on the results screen; poked to 100 -> results show 000100; +0x6EC holds the same number, role unknown) [confirmed PC 2026-12-11]; +0x6CE bit 0 Announce (0 off), confirmed by applying otherwise identical Rule Settings |
| Gear selector / table | 81999080 / 819D55F8 | 54 × (u16 flag index, s16 character) |
| Super Sonic voice | `f_8188BE1C` | voice selection must not be confused with racer identity: transformed +0xBA = 11, original +0xBF = 0 with gear +0xBB = 18 [confirmed, PC] |
| CRI streaming loader | `f_819594F4` | loader thread 81A93B68, consumer 81A93E80 (prio 31), pump 81A93850, "available" counter 81A8FBAC |
| Loading-screen text table | REL bss 0x8CF14 | overwritten by the old IRQ stack bug |
| Speed-blur copy | phys 0x01106980 | 320×240 RGB565 sampled as 512×256 |
| Save icon | `_Main.rel` file 0x1F7660 (palette 0x1F7420) | tools/make_icon.py |
| Card file | `SONICRIDERS_GAMEDATA_01` | game data at file offset 0x1440-0x1B50 |
| Boost (hold to boost) | racer +0xA28 bit 0x400 = boosting; timer +0x8AC (120 at the start, -1 per step in fn 81896C9C, racer r31; ends below 0); cost via +0x98C = level block +0x28; top speed +0xAB4 set at boost start/end | controller struct +0x8 held bits: B 0x0002, X 0x0004 (both boost), A 0x1000, Start 0x0100; +0xC pressed this frame. Spin turn counted at 818A78E8 (racer r3). Animation id racer +0x764 (65 boost pose) [confirmed, PC dump 2026-11-20] |
| Stick spin sections | racer +0x624 u16 = 1 while in one, +0x626 progress, +0x628 section number (spin object fn 81881068) | input fn 818A6E60: stick -> direction +0xA08 (0x1000 up, 0x2000 down, 0x4000 left, 0x8000 right) from the controller struct (racer +0x0 -> 801AF9F0 + port x 0x30); clockwise step +1 / anticlockwise -1 in +0xA20, +-4 = one turn (+0xA04 bit 31); at most one step per frame. Air +5000 per turn; speed per turn, no cap [confirmed, PC dumps] |
| Racer level | racer +0x102E (byte, 0..2 = Lv. 1..3) | up when rings >= T[lv], down when rings < T[lv-1]; T = bytes {30, 60, 255} at 819C2B94 (REL rodata 0x19FC). Player's check fn 81836054 (racer r31; on level-up: air refill +0x988, effect task fn_1_24808, LEVEL UP!! panel); per-frame racer loops 8182B864 / 81831AB4 / 81835F64; race start 818EE43C |
| Racer level stat blocks | racer +0x8DC / +0x914 / +0x94C (0x38 each, built by fn 818F2008, called at 81817150) | +0x08 top speed, +0x1C max air, +0x28 boost cost, +0x30 drift dash, +0x34 boost (speeds x216 = speedometer); racer +0x984 air/fuel, +0xAAC current speed. Earlier builder address 818F1F4C was wrong. Super uses the FIRST block and native level 0; notes/gear-stats.md |
| Super ring/fuel mirror | racer +0xB98 = floor((fuel +0x984) × 100 / active max-air) at 81816104 | Vanilla max-air 110000; BOTH fuel clamps 81815FEC / 818160C8 need the extended ceiling. Keep the denominator/costs; replacing max-air would dilute each ring. Native feedback-only branch starts 818360E4, after level/speed/refill writes [confirmed, static + PC] |
| Racer step air rewards | racer +0x988, consumed at 81815EEC (fuel step) | written at 32 sites (patches.txt "reward sources"): 8187BCAC grinding (state 18, ~+347/frame), 8187AC90 flying (state 19, grows ~260 -> 830/frame), 81879C20 / 818970D4 objects (10k-30k); trick landings by rank reach it through no hooked site: C 20 000, B 30 000, A 40 000, AA 45 000, S 50 000, SS 60 000, X 100 000 [confirmed, Switch log 2026-11-20] |
| Racer speed up and down | racer +0xAA4 (float, metres a step; gravity takes 0.026 a step while falling) | the field the game integrates [confirmed, PC 2027-01-01: easing it slows the fall]; +0x200 and +0x29C record the last step's movement, writing them changes nothing |
| Racer state | racer +0x1034 (byte; +0x1035 / +0x1043 / +0x1044 the previous ones, shifted by fn 818D1AAC) | 1 run-up on foot, 5 board, 6 jump, 7 fall, 8-13 trick jumps, 17 spin, 18 grind, 19 flying, 25 on foot out of air; Super Sonic is drawn blue on foot although +0xBA stays 11 [confirmed, Switch] |
| Racer state: the dispatcher | fn 8189F498 (racer r28), called from the racer step fn 81815C2C at 81815EC8 through a table indexed by the CPU flag +0xBC | calls the routine of state +0x1034 from a table of 30 entries (bases 819F7678 + 0x0C / 0x84 / 0xFC / 0x174); when +0x846 (the state it ran last) differs, first that state's routine with +0x848 = 2. A state's routine follows addresses in the racer record (the spin / path section routine fn 818A33F8 reads the section object at +0x61C): writing the state byte without them crashes [confirmed, PC 2026-12-21, state sync] |
| Boost attack | fn 81896E54 (attacker r28, victim r29) | entry = 819E73E4 + type x 0x9C + level (+0x102E) x 0x34, type = byte 81A17304[racer x 2 + 1] (or the racer +0xF40 pointer); entry +0x24 != 0 = pass through (attacker keeps speed and boost, air +30000; Super Sonic's kind), 0 = stopping attack: attacker state 21 / animation 34 (~56 steps, 200 -> 162 km/h), clears boost bit at 81897204; victim state 22 set in the shared tail 818972B8 (call 818972C4). Shoes forced to pass through at 81897094 [confirmed, PC 2026-12-05] |
| Boost attack: who calls it | racer step fn 81815C2C (racer r29) calls the collision pass fn 81888D3C (racer r21) at 81816280 when its object record (+0xA3C -> +0x88) has bit 2; that pass calls the test fn 818980D8(attacker = object work +0x38, victim r21, ...) at 8188B10C and, for a result of 1 or 3, the attack routine at 8188B13C with that result as the kind | the attack routine returns at once for kinds 0 and 2. Called from the fuel-step part of the same function (81815EF0) the victim's state 22 lasted under a frame; called right after the collision pass (81816298) it behaves like the game's own call. A Shoes racer's start dash and a boost from behind are found as attacks; boosting straight through a racer is not always [confirmed, PC 2026-12-21, statesync.inc] |
| Lap and finish routines | fn 818A06DC (race kinds 100 / 600 / 700 / 800 at 81A16CA0; an online race is 700) and fn 818A021C (kind 200): course object r3, racer r4; called from the section-change routine fn 8189F92C (course object, racer, new section) when a racer passes the line forwards | lap byte +0x102A is raised up to the lap count (819D9378, low 7 bits) and copied to +0x102B; a pass with +0x102A already on the lap count is the finish: +0x102A = count + 1, place +0x102C, finish score +0xBC4 (320000 + 10000 / 2^n for the n-th finisher on that machine: higher = earlier; the routine orders finishers by it), flag +0xBA8 bit 0x00080000 (finish done; the routine does nothing more for that racer), +0xBC = 1, and for a player's racer the count of finished players at 81A16CB4 (the race task ends the race on it). +0xD80 = the race clock at the last pass in 1/100 s (not written when the lap was set from outside) [confirmed PC 2026-12-22, statesync.inc `ss_lap_gate` / `ss_finish_tick`] |
| End of a race: who answers | results list = race task 81838714 state 9; end-of-race menu = task 8192CF9C (state 4 open, +0x16 cursor, +0x19 chosen); save notice "Game Data saved successfully" = card task 8196C8D4 state 0x15 (0x10 = the empty-card prompt) | all three listen to player 1 (port 0); netplay.c `native_end_menu`, `online_rules`, `end_lead` |
| Goal animation after the finish | racer state routine fn 81874DE8: table `ld32(819E6564 + 4 * byte +0x9F9)`, entry `+ 4 * byte +0x9FA`, step `+ 32 * byte +0x9FE`; sub-step byte +0x1037 | a mix of two machines' bytes indexes past the tables (state-sync.md "The host leaves") |
| Wrong way | racer update fn 81810A20 (racer r30) | 818128D0 sets racer +0xBA8 bit 0x10000000 while the racer faces against the course; while it is set, +0xBA8 bit 0x20000000 clear, not state 0x12-0x13 and the player's word at 81A86F6C + player (+0x1029) x 16 is zero (the user: in the original the fall only comes after riding back over the start line; that word is likely the lap/start-line state [likely]) 81812B80 counts racer +0xFEC (u32) up once a step and refreshes a grace float +0xFF0; going the right way lets +0xFF0 run out, then +0xFEC = 0. 81812BF4: +0xFEC >= 5 x steps per second (8021B8E8) = 300 -> speed 0, +0xBA8 bit 0x40000000, state 3 (fn 818D1AAC); state 3 handler fn 81871D0C respawns through fn 8183D5C4 -> 81817264 (rings lost). Sign: 1P HUD fn 81822078 (racer r22) tests the bit at 818232C4, block 818232CC-818233E8 also requests the warning sound A9010F00 (bl 80089120 at 818233E0); split HUD fn 818201C8 (racer r29) at 81821628, no sound there [confirmed PC 2026-12-12, scripted Metal City turn] |
| Fuel step | fn 81815C2C (racer r29), once per racer per step | 81815CCC ring clamp (+0xB98), 81815EEC air rewards (+0x988), fuel (+0x984) gains/costs and clamps up to 818160C8, ring-gear mirror +0xB98 at 81816104 (only +0x9D4 bit 0x400), then 81816108-81816124 the state handler (table 819E62F8 by +0x1034). Max air = level block racer +0x8DC + level x 0x38, +0x1C. Cheats hook 81816108 (cheats.c) [confirmed static + PC] |
| Racer motion banks | fn 8185500C | `81A09224 + (racer +0xBE byte) * 0x800 + slot * 4` holds the motion pointer. The slot is the halfword at `racer + 0x0C + clip * 2`. Chaos Emerald uses board bank 0. The normal skate gear uses bank 1. Motion start and end are floats at +4 and +8. |
| Super Shadow skate transitions | racer +0x760, +0x764, +0x770, +0x774, +0x77C | Current and queued clips, their frame clocks, and the game's blend weight. The renderer maps each clock to its skate clip and adds a six-step blend when a cut has no native blend. |
| Super Shadow pass-through reaction | 81897034, 81891710, 8180F234, 8180FAE0 | The flying attack gives the victim the skate entry before its +0xF40 store. State 22 uses the same skate type for its update and both draw paths. The existing hold keeps the victim in state 22 while the attacker passes through. |
| Capsule (item box) tasks | task list nodes, update fn 8188043C (REL fn_1_80380); task +0x10 work, +0x14 state (3 shown, 4 taken: timer work +0x40 = 180 x frame step, counts down by 8021B8D4; 0 = removed), +0x1A item type (0-10 fixed, 11 random, 12 = 100 rings, 13 max air [likely]) | work +0x50 kind: 0x10 normal, 0x11 gold (removed when taken, 818805C8 compare); object (+0x8C -> task) position +0x3C/+0x40/+0x44. Splash Canyon gold box at about (-182, -59, -210) |
| Object collisions | fn_1_88C80 (racer r21): object kind = record +0x16 (u16), record +0x10 work | 0x7DA capsule, 0x834 ring [likely], 0x83E dash panel (speed = work +0x3C, stored to racer +0xAAC at 81889800; Splash Canyon 0.926 = 200 km/h), 0x820 launches into another state (ramp?) [uncertain], 0x848 sets a direction and speed (dash ring?) [uncertain]; item switch case 6 = Speed Shoes (8188A010: speed = 200 km/h, rodata, stored at 8188A018) |
| Racer touches racer | collision pass fn 81888D3C, kind 0 (task +0x16 = 0, task +0x1C = the other racer's number), from 8188907C | (1) the attack test fn 818980D8 -> attack routine (row "Boost attack"). (2) flag +0xBB0 bit 8 on exactly one of the two and fn 818985E4(that one, the other) = 1: the other gets +0xF38 = the pass's racer, the first one's speed (+0xAAC) and state 22 through fn 818D1AAC (block 8188920C-818892D4). (3) the bump (from 818892D8; neither racer in state 21 / 22, the pass's racer not boosting): a strength for each (speed +0xAAC, +0x994, character flags at the byte +0xA40 points to, the angle to the other racer), +0xAFC / +0xB00 / +0xB04 of the pass's racer cleared, and when the pass's racer is the stronger (compare at 818894E8) the OTHER racer is pushed: fn 8188D8DC(other +0x5B8, direction in the other's frame at r1 + 0xA0, f1 / f2 from the routine's table +0x1BC / +0x1C0) at 8188957C, fn 8188D838(other, 0x10, 0) unless the pass's racer has +0xBA8 bit 0x100, then the bump sound A9011A00 through fn 8188D79C. Worked out on single frames. Kind 2020 (8188B040): an object whose work +0x5E is another racer's player number puts the pass's racer into state 23 [(3) confirmed PC 2026-12-22 with statesync.inc `ss_bump`; (2) and kind 2020 read from the code, not seen running] |
| Item box and ring: who takes it | the object's own task, not the racer: item box task fn 8188043C (task r31, work r30), ring task fn 81848604 (task r30, work r29); in state 3 each walks its collision object's contacts (work +0x24: +0x88 bit 2 = touched, +0x160 count, +0xA8.. entries -> +0x8C the toucher's task) and for a toucher of kind 0 runs its "taken" code (item box 818805C4: state 4 and a timer, a gold one state 0; ring 818488CC: state 4, 600 frames) | the racer's side (collision pass 81889C0C item box, 8188962C ring) gives the item / ring separately; its place on the track is the collision object's +0x3C..+0x47 [confirmed PC 2026-12-22, statesync.inc `ss_pick_gate` / `ss_pick_force`] |
| Charge jump (hold A) | fn_1_6D5D4 (8186D690, racer r30) | charging = racer +0xA28 bit 0x1000 (and +0xB90 <= 0); charge t = +0x9F4 (s16, +1 per step while speed > 0, max 50); each step speed (+0xAAC) += -0.009259 x (t/50)^2 (up to -2 km/h) while above 80 km/h (floor 0.37037), acceleration +0xAA8 = 0; rodata 0x44F4.. = 50, 0, 0.37037, -0.009259. Riders Rebuilt: game_levels.c jump_charge_* delays the curve by 0.75 s (hooks 8186D6AC, 8186D750) |
| HUD sprite table | `lbl_1_data_9F4` (819D84B4, a heap copy is what the HUD reads) | x, y, w, h in the 512x512 HUD texture (phys 01017120 in a race, C8). 1P fn_1_31670: entry 0x12 + level (81833204 / 81833300). Active local split fn_1_2B3B8: entry 0x87 + level (8182D528 r4 / 8182D5F8 r3); alternate fn_1_2FE30 hooks 81831148 / 81831178 alone miss #29. LAP digits 0x41.. |

## Survival (kinds 400 Race Stage, 500 Battle Stage; 2026-12-26)

- `81A87284`: the mode's manager task. Its work (task +0x10): `+0x00` -> the racers' records (0xD4 bytes each, in
  racer order), `+0x10` the time limit in seconds, `+0x14` -> 16-byte entries (x, y, z, a number), `+0x1C` the
  Emerald holder's count, `+0x24` the count to reach, `+0x27` the racer holding the Chaos Emerald.
- A racer's record: `+0xC8` a distance (0 for the holder), `+0xCC` hit points, `+0xCD` hit points at the start,
  `+0xCE` gates passed with the Emerald, `+0xD1` state (2 = out, counted by 818F9C94).
- Display: 819BF4D4 (shared with Tag Mode, whose pair bytes are at 81A8BFE8 + pair x 3). Online: `ss_surv`.

## Finish counts (2026-12-26)

- `81A16CB4` players that have finished (racer +0xBD = 0), `81A16CB5` all racers. Racer +0xBD: 1 = a CPU racer from the
  start (+0xBC also turns 1 when a player's racer has finished). With four camera views the race setup (8183BF34 loop,
  8183BF70) writes +0xBD = 0 for racers 5-8 too. Race task 81838714: state 7 -> 8 when 81A16CB4 EQUALS 8021B8C8 (81839E58).
- `8021B8C0` in a race = the racer count: 8 Free Race / Grand Prix, 1 Time Attack, other counts in story races and missions; 1 in menus. For drawing use `race_shown` (gx_render.c), not `GAME_MODE() == 8`.

## Sound driver (2026-12-29, read with two-copy logs; other_sounds.c)

- Struct at `*(r13 - 0x75E8)`. Request queue: 128 x 8 bytes at +0x4E0 (id, volume at +4), write index +0xCE3, count +0xCE1, read index +0xCFA; taken in fn 80089254 (id read at 8008974C). Written by
  80089120 (id in r3), 80088760, 80088C70, 80088D7C, 80088E9C, 80088FCC (named channels, r3 < 256; set up by 818E0BC4). Ids: A9bbnn00 one-shot (bank bb), A5n / A6n a gear's running sound of player n
  (racer +0xBD4) with its value at bits 8-15, B0.. channel commands.
- 3D sounds: 8008D78C (id AE.., returns a handle or -1), position 8008C214, playing? 8008BC9C, stop 8008BDB4; all look the handle up in the voice table.
- Voices: 64 x 0x128 at +0x240C: +0 kind (2 one-shot, 3 running, 4 placed, FF free), +2 bank, +6 player number (kind 3), +0x18 class nibble and note, +0x24 serial, +0x28 handle, +0x3C AXVPB (index at its +0x18;
  its parameter block is 801BBE60 + index x 0xF4).
- The track's own 3D sounds (cars, 77 callers) are placed each frame by 818B8144 (r3 handle, r4 = view, always 0, r5 = view matrices 81A0583C, r6 = position): the listener is view 0's camera (eye 81A05D88 + view x
  0x38), so player 1's. Volume falls as e^(-distance / 200) (voice +0x64 = distance; measured 25-325 units, 2026-12-30).
- `81A16CA0`: step of the race's scene (1000 -> 2000 when its racers are set up; state 2 of the task at 818BC6F4), `8021B8C0` becomes 8 on the same frame.
- Story movies: player task 818BCD08, state at +0x14: 2 set-up, 3 until the movie plays, 4 until its voice track plays (818B76DC; status 8022BC20 = 3) and the times match, 5 playing (the only one that takes START), 0 / 1 end. The next
  scene's function waits at 819D937C and is started by 818375B4.
