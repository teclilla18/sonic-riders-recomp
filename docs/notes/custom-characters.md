# Additional characters and Extreme Gear (first case: Silver + Psychic Wave)

Goal (user, 2026-12-19): Silver and Psychic Wave as **new, separately selectable entries** (own character id, own
gear id, own name, model, textures, skeleton, animations, stats), never replacing or aliasing an existing entry.
Built as general infrastructure so later characters and gears are data, not code. Public release planned; nothing
is published without the user's approval. Builds on the approved roster design in notes/roster.md.

Branch `claude/silver-psychic-wave` (from main bc5ac20a). Package: the maintainer's own asset package (local copy
`.local/zg-silver/src/`, never in git; authorship, permissions and redistribution documentation are the
maintainer's). Validator: `py -3 -I tools/ninja_pack_audit.py <package> [nodes|motions|tables|dupes|all]`.

## Audit results (2026-12-19) — technical facts only

### Package inventory
- Model `silver_1v.gno` (NGIF / NGTL / NGOB / NOF0 / NFN0 / NEND), 4 textures (GVR, GCIX/GVRT).
- Gear `G0.gno`, 4 textures. 16 tables `<GG>SLV.tbl` / `<GG>UNI.tbl`, 451 `.gnm` clips, 334 Blender actions.
- The two `.blend` files are views of the same data: object names follow the binaries (`silver_1v_Mesh_NNNN`,
  `silver_1v_Bone_NNNN`, `G0_Material_NNNN`), images packed. Silver armature: X rotation 90 deg (Y-up file in
  Blender's Z-up), scene 30 fps. Psychic Wave armature is a child of Silver at (0, -0.045, 0) in Silver's blend
  [use as the authored gear offset once its node meaning is confirmed]. Psychic Wave.blend's scene is 24 fps
  (no actions in it; no effect).

### Model format [confirmed]
- Same Ninja GameCube container and node record (0x80 bytes: flags, palette index, parent, child, sibling,
  translation, rotation as 16.16 angle ints, scale, inverse bind 3x4) that the game's own racer models use
  (rr_flight_source.c reads PD70 / PP18 this way). Textures are GVR, the game's own texture format.
- So the **game's own Ninja code can hold, skin and draw this model as it is** (no mesh conversion needed).

### Skeleton: 65 vs 71 nodes [confirmed different topology]
- Native racer skeleton (Sonic, dumped live with `SR_RRANIM=1 SR_RRANIM_DUMP=<file>`): 71 nodes, 36 skin
  matrices. Root 0, 1 and 3 under 0, **gear node 2 (child of 1)**, spine 4-9, head and quills 10-29, arms 30-39 /
  40-49 with six hand-shape nodes each (34-39, 44-49), 50-59 a second quill/tail set, legs 60-64 / 65-69, 70.
- Silver: 65 nodes, 38 skin matrices. Roots 0, 1 (flags 003C10CF), 2; hips 3; spine 4-7; head 8-26 (quills
  9-23, face 24-26); arms 27-29 / 36-38 with six hand-shape nodes each (30-35, 39-44, same flags pattern
  00600084 / 00200084 as native 34-39); 45 chest piece; legs 46-49 / 50-53; 54-62 a back chain; 63 under the
  hips, 64 under root 2 (flags 002000DF).
- Rest pose: Silver's nodes rest with zero rotations (pure offsets); native nodes rest rotated.
- **Consequence:** node indices do not line up, counts differ, rest frames differ. Retargeting onto the 71-node
  skeleton would need a bone-by-bone mapping and rest re-basing = guessing (forbidden by the brief). The accurate
  route is a **dedicated skeleton**: Silver keeps his own 65 nodes and his own clips.

### Motions [confirmed]
- All 451 clips: NGMO node motions, 30 fps, highest node 64 (fits the 65-node model).
- Every transform track encoding (euler rotation 0x3812 / single axis 0x812 0x1012 0x2012, translation 0x701,
  scale 0x38001, 0x201 / 0x401) is one the runtime's NGMO reader already decodes. 5,845 tracks (flags 100001)
  carry no transform (visibility / event): likely the hand-shape and part switches [uncertain until sampled].
- Motion type: 435 clips 0x10010001, 16 clips 0x10040001; the game's own looping banks use 0x10020001. Bits
  0x70000 differ: loop / clamp behaviour is a playback-mode field; which value means what is not verified yet.

### Tables, routing and the 117 unlisted clips [confirmed]
- `.tbl` = slot count (64 for BD SK BK AR SF WH, 24 for SW WK), total size, then one offset per slot (0 = empty),
  each pointing to a complete Ninja motion file. Each slot holds exactly the bytes of `<GG> <slot> - Silver.gnm`
  (SLV) or `- Shared.gnm` (UNI): 0 mismatches.
- Motion slots.csv agrees: 90 slots have both a Silver and a Shared clip, 271 Shared only, 71 empty.
- **The 117 clips missing from Clip ranges.csv are byte-identical copies of listed clips** (451 files = 334
  distinct contents + 117 copies in 63 groups, e.g. `BD 17 = BK 17 = AR 17 = SF 17 = WH 17 - Shared`). Nothing is
  lost by keying clips by content; each slot keeps its own reference.
- Not in the package: what each group (BD SK BK AR SF WH SW WK) and each slot is *for*, and whether the Silver
  clip overrides the Shared one in the same slot. These need the maintainer's statement or a per-slot comparison
  against the game's own requests (next section).

### Gear [confirmed facts]
- `G0.gno`: 4 nodes (root + 3 rigid parts on palette 0-2: Deck, Engines, Glow in the blend), 3 meshes, 4 textures
  (`sil_boa`, `env01add`, `env02add`, `GEff01`). Vanilla packs hold character + gear in one object (gear on native
  node 2); here the gear is a separate object, so it is drawn attached to a character node.

## What the game needs per new character / gear (roster.md + this audit)
1. **Ids:** character id 17+ (byte), gear id after the last vanilla gear. Per-id tables that must grow (roster.md
   lists the readers: info table 0x819C4CC0, voice table, animation slots id x 5 + n, ~10 table readers, Player
   Entry cursor `fn_1_141720`, gear compatibility mask). Unlock bytes: new ids always unlocked, never saved.
2. **Animation requests:** the game asks for native slot numbers per gear type (board / skates / bike sets B O P
   S). Silver's clips are numbered by his own groups. A **request map** (native group + slot -> Silver group +
   slot) is required. Each row must come from evidence: the maintainer's labels, or a side-by-side of the native
   clip's purpose (logged request ids during a scripted race, `super_flight_anim` hook) against the pose images.
3. **Fixed node indices in game code:** native code may read nodes by number (gear node 2, hands, feet, head for
   effects). Each such read needs Silver's matching node or a redirect. Not yet surveyed.
4. **Online:** handshake carries the roster (ids + content hashes); a client missing the content cannot join.
   Draw-only differences stay out of the checksum.

## Two implementation routes (decision for the maintainer)
- **A. Native:** Silver's GNO + motions packed as native files under a new file letter; the game's own code
  animates and draws him. Most "native", but needs the request map, every fixed-node read redirected, and growth
  of every per-id table (state that is checksummed online).
- **B. Native ids + own renderer path (as Running Shoes / Super Shadow):** Silver is a real id 17 with his own
  tables, stats, select-screen entry and gear; the game simulates him with stats the maintainer supplies, and our
  renderer skins his own 65-node model with his own clips chosen through the same request map. Uses proven code
  (rr_anim.c), keeps online checksums unaffected by visuals, works on every platform the renderer does.
  Both routes need steps 1, 2 and 4; route B avoids step 3.

## Packaging for release (proposal)
- Runtime files (model, textures, motion banks, request map, `character.ini` / `gear.ini`) are produced by a
  converter in `tools/` from the source package and shipped like the maintainer's other own assets
  (`.local/release-extras` -> setup zips via `make_release.py --extras`, the No-PC apps' bundled files). Players need
  no Blender and no conversion. Source files (`.blend`, CSVs, pose images) stay outside the runtime set.
- Whether the binary assets themselves are tracked in git (needs guard approval by exact hash, as for other
  approved files) is the maintainer's choice.

## Decision (user, 2026-12-19): route B
Real new ids, stats and select-screen entries; Silver's own 65-node skeleton and clips, drawn through our renderer
path. Open: animation-group meanings, Silver-over-Shared rule, stats / texts / art / voice, git vs release extras.

## Checkpoint 1: converter (2026-12-19)
- `tools/ninja2glb/` (build: `tools/ninja2glb/build.ps1 -LlvmMingw <dir>`): `.gno` + `.gvr` folder -> `.glb`, using
  the launcher model exporter's own reader and writer (copied from codex/modkit `gear_icon.cpp`,
  `modkit_glb.cpp`), plus a GX texture decoder with in-file palettes (C4 / C8 needed by the gear). Textures are
  re-indexed by NGTL order (the GVR files' own index fields are not local indices: gear `GEff01` says 0, is 3).
- Silver: 65 nodes, 29 meshes, 4,818 triangles = Mesh materials.csv exactly; five alternate hand shapes per hand
  kept as hidden switchable parts (as the game's racer models carry them), the third shape visible by default
  (node flags). Psychic Wave: 4 nodes, 3 meshes, 477 triangles, bounds identical to Psychic Wave.blend.
- Rendered side by side with the blends (same orthographic cameras, rest pose; sheets in the worktree's ignored
  `build/ninja2glb/checkpoint1/`): proportions, orientation, scale, UVs and textures match [confirmed, offline
  preview]. Differences, both material, not geometry: (1) the gear glow material has a green ambient colour and
  zero diffuse; glTF has no slot for that (raw values kept in `extras.riders_material`), so the preview looks
  black/white there; (2) the `ac_eff` effect ring shows in the preview, not in the blend's viewport.
  Both need the game's own material evaluation, i.e. the runtime draw. GEff01 decodes pixel-identical to the
  package PNG.
- NOT done: the in-game runtime test of Checkpoint 1 (model drawn by the game's renderer).

## Animation groups (maintainer's labels, 2026-12-19, "Animation groups and slots.md")
BD board, SK skates, BK bike, AR Air Ride, SF yacht (windsurf), WH wheel, SW on foot hands free, WK on foot carrying
gear (gear follows the hand). Slot descriptions are visible-pose summaries, not gameplay triggers; SLV-over-UNI
precedence is still not established. Next: a review sheet pairing each native request (logged per game state) with
candidate Silver clips by pose, for the maintainer to confirm.

## Silver voice (2026-12-19): community voice recordings
- Sources: the maintainer's bundle of six community packs was auditioned; the final bank uses 26 recordings from
  packs 01, 02 and 05 only (01: 16, 02: 6, 05: 4). Packs 03, 04 and 06 are unused. Recordings stay out of git
  (local content and release extras folders) and ship in release zips (policy below).
- Pack 01 = Unreal pak v3 (zlib, not encrypted) -> CriWare `VOICE_SIL.acb` (cue table) + `VOICE_SIL.awb` (AFS2,
  230 waveforms). Cue names state each clip's purpose, e.g. `voice_sil_characterselect`, `boost_low / mid_1-2 /
  high_1-2`, `stunt_first / second / third_1-2`, `push_1-2`, `use_item_attack_1-2`, `fail_damage_1-2`,
  `fail_wall_1-2`, `fail_spin_1-2`, `startboost_1-4`, `goal_top_1-2`, `goal_high / middle / low_1-2`,
  `result_movie_win / lose_rival`. Extraction scripts: local only (not in git).
- The game's own voice banks are `10<NAME>.DAT` = Sega GameCube `gcax` DTPK sound banks (DSP ADPCM). Building new
  DTPK banks is not needed: the planned path reuses boost_sfx.c's pattern (catch the game's request, host-side
  PCM mix, the game's own voice muted for that racer only). Host mix = no game-state change, so online checksums,
  other characters and the game's AX state are untouched.
- Draft event mapping (by cue name; native voice event ids still to log): select -> characterselect; boost Lv. 1/2/3
  -> boost_low / mid / high; tricks -> stunt_*; attack -> push / use_item_attack; damage -> fail_damage /
  fail_wall / fail_spin; start dash -> startboost_*; 1st place -> goal_top; other places -> goal_high / middle /
  low; results win / lose -> result_movie_*. Each row needs the native event confirmed (voice request log during a
  scripted race, f_8188BE1C picks the voice).
- Decoded 2026-12-19 (maintainer's OK) with vgmstream r2168 (official release, SHA-256 692d4507..., root
  build/ext): 230 HCA clips -> WAV named by cue, local only (`.local/zg-silver/voice-src/x01/wav/`, report
  `clip-report.tsv`). Mixed sample rates inside the one pack: 48 kHz 148, 16 kHz 56, 32 kHz 14, 44.1 kHz 5,
  22.05 kHz 4, 24 kHz 3 (4 stereo). Several mapped lines are 16 kHz (boost_low / mid, damage, spin, push_1). Peaks
  -0.9 to 0 dBFS; a few samples clip in 10 damage / hit / push clips (in the source). 21 groups of identical clips.
- **Tricks have no distinct line:** stunt_first, stunt_second, stunt_third_1, stunt_third_2, startboost_2 and
  stamp_3 are one identical 0.32 s clip. Trick voices need the maintainer's choice (use it for every trick, leave
  tricks silent, or another line). Mixed rates suggest more than one source recording inside pack 01; whether it is
  one actor throughout is not provable from the data: the maintainer's ear decides.
- All six packs inspected 2026-12-19 (local only): p02 (CrossWorlds, Catgod13) has 66 real lines (the other 164
  AWB entries hold no audio), mostly 48 kHz, incl. three distinct trick lines; p03 (Mario Kart 8 Deluxe) 80 BFWAV in
  BARS at 28 kHz, names map via the BARS table (DSH dash, JP_ACT jump action, DMG, GOL_TOP / GOL_BAD); p04 / p05
  (Smash Wii U nus3bank, 43 each); p06 (Frontiers ACB, opaque sa#### names). 418 clips, 338 distinct; 31 groups
  repeat across packs: p01, p02 and p05 share recordings (same sessions). Excluded: p04 (different actor), p06
  (purpose not labelled, author asks for permission). Audition folder `.local/zg-silver/audition/` (97 originals,
  10 events, READ ME FIRST.txt, clips.tsv). Builder script kept local (scratch). Loudness of the game's own voices
  still to be measured for levelling.
- **Maintainer's picks (2026-12-19, silver-voice-selection.json): 26 clips, 9 events** (character select 1,
  boost 2, trick 2, jump / exertion 4, attack 2, damage 7, victory 2, other places 3, defeat 3; start dash left
  empty = silent). Sources: p01 16, p02 6, p05 4. Local bank `.local/zg-silver/voice-bank/<pack>/<event>/` (one
  folder per source pack so a contribution can be removed alone) + `origins.json` (cue, packs, creator, link,
  actor, rate, length, loudness, levelling gain). Levelling: active-part RMS, all picks turned down to the quietest
  (-14.5 dB), gains 0 to -7.1 dB, nothing raised. The game's own voice banks (`gcax` DTPK) are not readable by
  vgmstream, so the absolute level is set by ear against the other racers once the voice plays in a race.
  Mixed rates (16 / 32 / 48 kHz) and one stereo clip: the runtime resamples / downmixes at play time.
- In-game test needs Silver's character entry (not built yet); until then a test-only switch can route one
  existing racer's voice events to the pack (never in releases).

## Release policy for Silver's voice (maintainer decision, 2026-12-19, final)
- Silver's 26 chosen recordings ship by default in public releases on every platform (no extra download), with their
  event assignments as chosen. Never substitute another character's voice for Silver's.
- Packaging: `voices/Silver/` in the local release extras folder (`make_release.py --extras`); setup.ps1 (Switch SD,
  Android phone), setup_mac.py (Mac, iOS .ipa), ios_run.py push-extras and the No-PC app's extras zip carry the whole
  `voices/` folder. Layout: `CREDITS.txt` + `origins.json` (everything shipped) and one folder per creator
  (`p01-mirroredgem`, `p02-catgod13`, `p05-nia-the-gormotti`), each with its clips, voice.ini, CREDITS.txt and
  origins.json. voice_bank.c reads every subfolder's voice.ini (name order).
- Removal request: `py -3 -I tools/make_voice_folder.py <origins.json> <bank root> <out> --exclude <pack>`, replace
  the shipped folder, update README Credits. The other creators' clips and events are untouched; an event left
  without clips is silent. Once a racer is an added character its own game voice lines stay muted even with no voice
  folder (voice_bank_set_racer), so no other voice is ever heard for it.
- Credits: README Credits (mirroredgem, Catgod13, Nia the Gormotti with submission links, source game and voice
  actor); the removal notice opens README Credits and is in CONTRIBUTING.md and every CREDITS.txt.

### Licensing (separate from the technical work; maintainer handles all correspondence)
- Tracked only for recordings actually used: packs 01, 02, 05. Their pages list CC BY-NC-ND 4.0; the maintainer is
  confirming permission for the conversion / trimming done here. Packs 03, 04, 06 are unused: not tracked.
- Recorded in the release checklist (release skill step 4d); it never blocks the character, the gear, the voice
  code or any other feature, and does not change the distribution decision above.

## Native animation requests, board (2026-12-19, PC, scripted Metal City, game AI drives Sonic, SR_FLYLOG=1)
95 requests in 12,000 frames; animation id (racer state, count): 10 (16 x3), 11 (12 x1, 8 x5, 7 x7, 9 x7),
13 (12, 8, 9), 14 (7 x7), 17 (15), 22 (5 x3), 55 (9), 56 (12, 8, 9, 13 x3), 57/58/61/64/65 (5), 66/67/69/70/86
(1), 73 (12, 8, 9 x10, 13). Native ids reach at least 86 while Silver's BD table has 64 slots, so slot numbers
cannot be copied across: the request map is needed (confirmed). Not covered by this run: grind, fly, damage,
skates, bike, Player Entry. Next: the same log for skates / bike and the missing states, then a picture sheet
(native clip vs candidate Silver clips) for the maintainer to confirm each row.

## Voice player (2026-12-19, implemented, not yet heard in a race)
- `runtime/src/voice_bank.c` + `voice_bank.h`: folder `voices/<Name>/` (mods first, then the game folder), WAV 16-bit
  any rate, resampled once to 32 kHz at load; `voice.ini` lines `event = file, gain dB`; events select boost trick
  jump attack damage victory place defeat start (no lines = silent); host RNG (xorshift, clock seed), no repeat in a
  row; one line per racer at a time; mixed in audio_out.c on the Voices slider. Test switch SR_VOICE_TEST=<racer>:<Name>.
- `tools/make_voice_folder.py <origins.json> <bank root> <out>`: builds voices/Silver/ (26 original WAVs, voice.ini
  grouped per source pack, CREDITS.txt with the removal notice). Built locally in .local/zg-silver/voices/Silver.
- Game side (research, PC, scripted races): f_80088D7C is called only at menus and race load (loads sound data,
  not per-line voices). Racer sounds are requests A901nn00 at 80089120 from the race code; the class mixes sound
  effects and (maybe) voice: line 05 = the boost sound (8186E64C), 0C very frequent (8181FD5C), 03 on jumps /
  landings (81870A20, 81873EE4), 13 repeated in menus (8186F434), 02 / 37 / 10 at the start. Probes: SR_VOICELOG=2
  (f_80088D7C), SR_VOICELOG=3 (every A901 request with caller). AI-driven racers make no such requests, so voice
  research needs a scripted human racer (-Manual, documented exception to the AI rule).
- Next: a sound test (play one id via f_80089120 from the host, record with SR_WAVOUT, solo) to sort the A901
  lines into voice vs effect and label the voice ones by ear; then voice_request() drops the game's voice lines for a
  racer with an added voice and calls voice_bank_play(racer, event).

## Checkpoint 2 offline: clips in the GLB (2026-12-19)
- `ninja2glb ... --clips <folder>`: every .gnm becomes a named glTF animation (sampled twice per motion frame, linear,
  by the exporter's own motion reader); byte-identical files are stored once and listed in extras.clip_aliases. BD:
  61 clips + 6 aliases, 2.1 MB with the model.
- Verified against Silver - Zero Gravity.blend at t = 0.5 s for BD 00 / 12 / 31 / 58: all 65 joint positions within
  0.1-0.2 mm [confirmed, Blender]. Body bounds differ only around the hands: the clips' visibility tracks (flags
  100001, the hand-shape switches) are not exported yet; the runtime needs them (which hand mesh shows).

## First in-race draw (2026-12-19, PC, implemented + tested by scripted race)
- `custom_racer.c` (game thread) + `gx_custom_racer.h` (render thread, included by gx_render.c) + pseudo-command
  GX_XF_CUSTOM_RACER (gx_fifo.c): for an added character rr_anim_draw tags the racer draw 2 (gx_draw skips the game's
  own model draws), and sends the racer's model-to-view matrix (X x base), the game's current animation id (racer
  +0x764) and the time in it. The render thread loads characters/<Name>/character.glb once (cgltf), samples the
  clip that motion-map.ini assigns (fallback "default"), skins on the CPU, draws with a fixed view-space key/fill
  light and an alpha test (alpha >= 64: Ninja cut-out edges), then gear/<Gear>/gear.glb at "offset" (0 -0.045 0
  from the blend). Test switch SR_CUSTOM_RACER=<racer>:<Character>[:<Gear>], SR_CUSTOM_ROOT=<content folder>.
- Result (Metal City, AI driving racer 0): Silver on Psychic Wave in place of Sonic, correct shape, fur, cuffs, boots
  and deck colours (picture in the worktree's ignored build/checkpoint/). Bugs fixed on the way: textures must keep
  their pixels (new_texture owns them), racer colour adjustment off for our draws.
- Not yet: clip mapping (all game animations show BD 00), hand-shape switches, the game's own lights/shadow,
  Player Entry card, other gears' groups (SK, BK ...), split-screen check, online check (render only, no state).

## Silver and Psychic Wave: configuration (maintainer, 2026-12-19) and proposed statistics (FOR REVIEW)
Maintainer: name Silver, type Fly, default gear Psychic Wave (Board), both available from the start, balanced Fly
baseline with a bit of Speed, no special abilities. Values read from the user's disc (info table 0x819C4CC0, gear
table 0x819EA240); the four select-screen star groups are Dash / Limit / Power / Cornering, one value per gear level.

| Field | Fly characters (Tails / Cream / Wave / Rouge) | Speed (Sonic / Shadow / Jet / Amy) | **Silver (proposed)** |
|---|---|---|---|
| type (+0, +1) | 1 / 1 | 0 / 0 | **1 / 1 (Fly)** |
| Dash stars | 4 4 5 | 3 3 4 | **4 4 5** (Fly) |
| Limit stars | 3 3 4 | 4 4 5 | **3 4 5** (one step toward Speed at Lv. 2-3) |
| Power stars | 2-3 3-4 3-4 | 3 4 4 | **3 4 4** (Wave / Rouge = Speed) |
| Cornering stars | 2-3 2-3 2-3 | 2 2 2 | **2 2 2** |
| camera height (+8) | 0.80-0.90 | 0.90-1.00 | **1.00** (Silver's model is Sonic's height) |
| +0x0C (TE: speed multiplier, small per-character tweak) | -0.010 .. +0.010 | -0.020 .. 0.000 | **+0.010** (the Fly maximum, Rouge's value) |
| +2 / +4 flags (meaning unconfirmed) | varies | varies | 0 / 0 (Sonic's) |

Gameplay speed comes from the type and the gear; the stars are the select screen's display (confirm with a race once
the entry exists). **Psychic Wave** = an exact copy of gear 0's record (the starter board: top speed modifier 0, boosts
0.2315 / 0.3704 / 0.4630 per level, the same level blocks), with every character allowed (its rider mask gets
Silver's bit too). Nothing invented: every number is an existing character's or board's.

## Voice in races + Desktop test (2026-12-19)
- The added character's racer gets its voice bank automatically (custom_racer.c -> voice_bank_set_racer). Event
  wired and tested: boost (rising edge of racer +0xA28 bit 0x400), 1.5 s quiet between lines. PC scripted run:
  26 clips loaded, every boost played one of the two picked boost lines, alternating. The base character's own
  voice is NOT muted yet (needs the voice lines among the A901 requests: sound test Sonic vs Shadow, lines that
  differ = voices). SR_VOICELOG=4 logs the racer state word (+0x1034): seen 0605FFxx -> 0506FF00 at the start,
  0710FFxx / 0705FFxx -> 0507 and 0805 -> 0F08 around jumps, 1905xxxx late in the run (not yet tied to events).
- Sound test Sonic vs Shadow (2026-12-19, PC, SR_SOUNDTEST=0:63:1000:120, recordings local in .local/zg-silver):
  lines 0E, 0F, 11, 12 differ between the characters (voice lines [likely]); 00, 01, 04, 10, 14, 15 are identical
  (effects); the rest are silent standing still. voice_request() drops 0E / 0F / 11 / 12 for a racer with an
  added voice (racer found in r28-r31). What each of the four means is still unlabelled.
- Desktop: "Play Riders Rebuilt - Silver test.bat" = the BAT exe (visual-play/visual-light-clock.exe, now this
  branch, rollback visual-light-clock.previous-ca0c017b.exe) with SR_CUSTOM_RACER=0:Silver:Psychic Wave and
  SR_CUSTOM_ROOT=.local/zg-silver/content (character.glb, motion-map.ini, gear.glb, voices/Silver: local only).
- Select artwork: chellchell's Silver (DeviantArt), background removed by a border flood fill through near-white
  (fur kept: enclosed by the outline), 1 px soft edge: .local/zg-silver/art/silver-select-cutout.png (from the chat
  JPEG; the original .webp would give cleaner edges). Credited in README Credits.

## Placement, glow, hidden parts (2026-12-19, PC scripted race, pictures checked)
- Silver's origin is the board's top (his feet at z ~0.04 in riding clips). Riding: origin = the game's node 1 (the
  board's base; node 2 under it is the gear, which the intro moves to the hand). On-foot clips (motion-map
  "<id> = <clip>, ground") use the racer's base instead; the race sends both matrices (pseudo-command 27 words).
- Psychic Wave rides Silver's joint 64 (motion-map "gear_joint = 64"): at the feet in riding clips, moving with him
  in BD 12 / BD 58 [confirmed, Blender joint positions], then "offset = 0 -0.045 0".
- Materials with only an ambient colour (diffuse 0) are glows: drawn added, tinted by the ambient colour (Psychic
  Wave's engines now green); alpha-0 materials are not drawn. motion-map "hide_materials = 0 26" hides the gravity
  tool on the waist (maintainer, 2026-12-19) and its red centre. The model file is untouched.
- Intro / countdown (game animations 66, 67, 69, 70, 86, state 1) -> WK 05 - Shared on the ground (provisional):
  Silver stands upright on Psychic Wave at the start line [confirmed, picture].
- Maintainer wants (later): Silver's boost = Super Sonic's boost presentation (board held in the hand, flowing
  quills). Open: freeze for ~1 minute after quitting through the overlay (user, 2026-12-19; the log ends with a
  normal "[gl] window closed", no error; not yet reproduced or tied to this branch).

## Animation comparison tool (2026-12-19, local; code in tools/anim_compare/)
- Left: what the game plays for each animation id, recorded in a race (SR_ANIMREC=<file>, rr_anim.c: racer 0's
  current animation +0x764, state +0x1034 and the game's local pose per step) and played on the racer's rigged model
  exported by the launcher's model exporter (SR_EXPORT=PS00,build/modkit-test, codex/modkit exe). Right: Silver's
  clip from character.glb with Psychic Wave on joint 64. Synced cameras, play / pause, frame step (arrow keys),
  speed 0.1-1, loop, stretch to the game's length; per id: clip, ground, approve / needs work, note; unapproved and
  most frequent ids first; decisions saved in the browser; "Export motion-map.ini" writes the file the game reads.
- Recording (AI board race, Sonic, 9,603 steps): 26 ids. The current-animation field uses its own ids (1 and 2 =
  most of the riding, 26, 60, 68, 40, 21, 16 ...), not the request ids SR_FLYLOG logs; the runtime map
  (custom_racer.c) reads this same field, so the tool's ids are the ones motion-map.ini needs. The earlier
  provisional lines keyed by request ids (11, 13, 57, 58, 61 ...) only match where both numberings agree (66-70, 86, 73).
- Local folder .local/zg-silver/compare (data from the player's disc: never in git); Desktop "Silver animation
  comparison.bat" starts a local server (127.0.0.1:8765) and opens it. Checked in the browser pane: both views
  animate, riding id 2 on Sonic next to BD 00 - Silver on Psychic Wave.

## Status
- [done] audit, validator tool, offline converter, in-race draw (Silver). [started] ids / tables: see "Character slots" (Blaze races in her own id 17). [not started] select-screen art, online.
- Next: maintainer's answers (STATE / handoff "Open work"), then Checkpoint 1 (model + textures drawn in a PC
  preview, compared against the blend).

## Character slots: added characters with their own ids (2026-12-19, branch claude/blaze-character)
Shared by every added character (Blaze first; Silver can use it with `base = Shadow` and the renderer path above).
- **Ids:** each `characters/<Name>/character.ini` (enabled mods first, then beside the game; tests: SR_CUSTOM_ROOT) gets
  id 17, 18, ... (room for 32 ids). The racer holds the real id at +0xBA like a native one.
- **One rule for every id read:** the recompiler routes every byte load at +0xBA / +0xBF through `char_id_seen()`
  (config `char_slots.txt`; 366 loads). Only loads listed `real` see the added id; all others see the base's id (the
  hook checks the address is in the racer array). So un-grown tables, animation slots and character special cases act
  exactly as for the base, and no read goes past a 17-row table. Growing a table = move it (moves.txt), fill the rows in
  `char_slots_linked()`, list its readers as `real`.
- **Grown so far:** character info table (letter; type/stats still the base's), both voice file tables. Real loads:
  race model letter 8183E4FC, race voice loader 818B8368 (bound 17 -> 32 in imm.txt), Player Entry card model 8193F918.
- **Files:** a free letter (X first) per character; at start-up the runtime unpacks the base's packs from the player's
  disc with the game's decompressor and writes `P<l><gear>[M]` = the character's pack + the base's gear-node meshes
  (racer_pack.c) into `cache/characters/<Name>/`, served on the virtual disc (mods.c). Animation sets `P<l>O/B/P/S` are
  disc aliases of the base's (without them the race load waits forever). The game reads unpacked packs as they are.
- **Voice = none:** a copy of the base's bank (gcax DTPK) with the `gcaxPCMD` samples zeroed, named `1Z<bank>`; same
  sizes, so every racer keeps its own bank slot. Tested: Blaze loads 1ZAMY.DAT, the others their own banks.
- **Player Entry, second page (2026-12-19, user's design):** R or L slides the whole grid 640 units left in 12 frames
  (ease-out) to a page of 2 x 8 cells: the added characters in `order` (then name; ids follow the same order), "?"
  tiles in the empty cells. Built from the menu file's own layout once per load (`grid_build`, free RAM 0x81AF7000):
  scene list +8 {count, size, scene ptrs}; a scene {part count, size, part ptrs, parts}; part +8 = kind << 24 | number
  (3 child scene, 4 sprite), +0x18 s16 x, y. Scenes 0x0-0xF = the 16 tiles {root, face sprite 0x37-0x47, frame 0x5C};
  scene 0x15 places the first seven top tiles (played by the grid object, update f_81938B8C, whose matrix x +0x0C moves
  them and the cursors), scene 0x24 the eighth and the second row (one object each, update f_8193FEA8, moved by
  `char_slots_grid_tile`). Page 2 = 16 more parts in a copy of scene 0x15, each a copy of tile scene 0xF with the
  character's tile sprite (`tile = <png>`, default: the head cut from the card picture; no picture: the base's face;
  the second row's scenes start on their locked "?" frame, so they are not reused) or the game's "?" sprite 0x44.
  The cursor badge's frame is the cell (8193DEE8 writes id, minus one past 11): 81940DBC gives an added id its own cell.
  Flipping moves each player still choosing (work +0x38 + seat == 1; work = [[0x81A871F8] + obj+0x4E * 8 + 0x6000]) to
  the same cell (a "?" cell: the last filled one) and back to where they were if they did not move. Vanilla R is the
  game's random pick (internal bit 0x400, tested at 8193E000 and 8193E970): with added characters it moves to Z. Pads
  from `si_camera_pad` (synced), so online every machine flips together. No added characters: nothing changes.
  Tested on PC [confirmed, pictures]: slide both ways, Blaze picked on page 2 and raced, order (a test entry with
  order 1 first, Blaze second), cursor back to Amy, vanilla R still random. Not tested: 2+ local players, online,
  Switch/Android. 16:9 [confirmed, pictures]: only the page on screen is drawn once a slide ends.
- **Card:** the card shows the character's own picture and name plate; stats and type are still the base's.
- **Card picture and name plate (2026-12-19):** the card object (Sys2d, 0xC0 bytes) holds sprite numbers of the menu
  file: +0x88 picture (per id 819D3758[id]: c7 c9 c4 bd ...; Amy 0xBD = texture 62, a 128 x 128 C8), +0x8A name plate
  (819D376C[id] = 0x48 + ..., 162 x 32 strips of one 256 x 512 sheet, texture 2), set in f_81940A9C (81940B84 / 81940BA0).
  Sprite records: menu data +0xC: {u32 count, u32, 0x14-byte {u32 texture, f32 x, y, w, h}}; texture list: object +0x44
  {count, 0x40-byte entries}. shoes_gear.c already copies both lists into free RAM per load; `char_slots_menu_extend`
  appends per added character a texture entry + whole-texture sprite for the picture and one for the plate, and the
  patch at 81940BA0 (`char_slots_card`) stores them for an added id. The textures are 8 x 8 RGBA8 placeholders at
  0x81AFC000 (0x300 per character); the renderer draws the host image in their place at its own size
  (`gx_host_image`, gx_texture.c), so pictures cost no guest RAM and any size works. Picture: `card = <png>` (default
  card.png), any size, drawn in the base's 128 x 128 box. Plate: `full_name` (default name) in capitals, menu font
  (`menu_dynamic_word`), written as typed when the font lacks a capital (it has no Z). Render only: online unaffected.
  Tested on PC: Blaze's card [confirmed, picture]; Amy's card with no added characters unchanged [confirmed, picture];
  Blaze still races after it [confirmed]. Not yet: the grid tile icon (no tile for added ids until the paged grid), the
  results screen and HUD icons.
- Tools: `tools/char_table_scan.py` (per-character tables from build/gen: 12 tables of exactly 17 rows + larger ones
  indexed as offset + id), SR_UNPACK (developer unpack), `tools/racer_pack_audit.py`, `tools/racer_pack_compose.py`
  (Python prototype of the composer). Test switches: SR_CHARSLOT=<racer>:<Name>[@frame], SR_CHARCURSOR=<frame>:<dir>.

## Blaze (community mod, 2026-12-19): audit and integration
Source: "Blaze in Sonic Riders" by TDRR, model extraction JT_0907, https://gamebanana.com/mods/526765 (creator's terms:
"Feel free to use and redistribute with credit"). One file, `PA00` (packed, 107,415 bytes; 129,664 unpacked), made to
replace Amy's default-gear pack. Kept outside git (`characters/Blaze/` in the test content, not tracked).
- **Rig [confirmed]:** 71 nodes, the same parent/child/sibling links and rest offsets as Amy's PA00 (USA disc); 35 nodes
  differ only in rest rotation, node flags differ (exporter). So Amy's own animations drive it as they are: no
  retargeting, no motion tables. 27 skin matrices (Amy 33). 2 textures (bla, bd_15; bd_15 unused by any material).
- **Board missing [confirmed]:** no mesh on the gear node (2): packs made for builds that keep gear models in separate
  files. Fixed by the composer: the base's own board per gear (62 of 68 packs; the 6 others carry no gear-node meshes, so
  those gears show no gear yet).
- **Amy head / hammer issue [likely fixed]:** Amy's hammer hangs on node 28 (a head child; hidden, shown and moved by her
  attack motions). The mod put head meshes on node 28, so Amy's motions moved them. `rebind = 28:9` moves them to the
  head (node 9, taking node 28's matrix slot). Head correct while racing [confirmed, pictures]; not yet seen during an
  attack animation. Blaze has no hammer: Amy's attack shows no weapon. Attack runs (2026-12-19, PC): with all seven
  computer racers poked to id 17 (`SR_POKEAT=<f>:<racer+0xBA>:11` at 4300-4420) and SR_ATKLOG=1, Blaze racers attack
  (e.g. racer 5 at steps 7262, 7505, same steps on a rerun) without errors [confirmed, log]. No picture yet:
  SR_CAMTARGET needs split screen and SR_CAMFOLLOW puts the view inside the racer; a chase view of a CPU is needed.
- **PC tested (scripted Metal City, AI drives player 1):** id 17 selected through the cursor, her composed model and board
  load, she animates, tricks and finishes laps; silent bank loaded; native races unchanged (Jet, Amy).
- **Missing from the mod (needed for a finished entry):** results / HUD icon art (card picture: scrimblocrimbo's
  artwork, see Release packaging); her own statistics and type (Amy's now: user's call); voice
  recordings (silent now, user will supply); gear-specific packs for skates / bike gears.
- **Third-party considerations:** independent of Sonic Riders DX (no DX install, nothing from DX). Permissions and
  attribution status: docs/notes/release-readiness.md (the maintainer handles them).
- **Release packaging (2026-12-19):** `.local/release-extras/characters/Blaze/` = character.ini (pack
  tdrr-model/PA00, card scrimblocrimbo-card/card.png, order 2, voice none), CREDITS.txt, origins.json, and one
  subfolder per contribution with its own CREDITS.txt / origins.json; card.png 512 x 512 from the supplied artwork
  (original unchanged in `.local/character-sources/Blaze/`). setup.ps1 / setup_mac.py copy `characters/` whole. A
  missing model file leaves the character out (logged); a missing card falls back to the base's picture. Tested on PC
  from that folder [confirmed]: page 2, card, race; without tdrr-model/ Player Entry is vanilla.

## Character slots: integration note for every added character (API and files, 2026-12-19)
- **Folder:** `characters/<Name>/character.ini` in an enabled mod, beside the game, or under SR_CUSTOM_ROOT (tests).
  Ids from 17 in name order (stable on every machine with the same characters). Keys: `name`, `base` (native
  character: skeleton, animations, every table not grown yet), `pack` (its native racer pack, render native), `render =
  native | gltf`, `voice = none`, `rebind = A:B`, `type` (speed/fly/power), `dash` / `limit` / `power` / `cornering` (3
  stars, one per gear level), `camera_height`, `speed_tweak`, `default_gear` (stored, for the gear registry), `available`,
  `letter` (tests). Type / stars / camera / speed go into the character's info row; which game reads use them is listed in
  `char_slots.txt` (so far only file letters and the voice loader: gameplay type and stats are still the base's).
- **render = gltf:** no pack needed; the racer loads its base's files (letter = base's) and `custom_racer.c` draws it.
  Calls (char_slots.c): `int registry_render_gltf(int racer)`, `const char* registry_racer_name(int racer)`,
  `registry_racer_dir(racer)`, `registry_default_gear(racer)`, `char_slots_name(id)`, `char_slots_base(id)`.
- **Gears:** `gear/<Name>/gear.ini` (same roots): `name`, `kind = board`, `stats_from = <gear id>` (record copied),
  `riders = all` (or a list of characters), `available`. Appended after the game's gears and the Running Shoes (Psychic
  Wave test: gear 43, flag 78), in name order; owned from the start in memory (status byte = flag, as the Shoes);
  selector entry added; the Player Entry cycler wraps at the real last id (patches 819415DC / 819415F4); the 13 gear
  lookup loops search all 64 rows (imm.txt 29 -> 40). Racer files named with the gear's number (P<l>78) read the
  stats_from gear's model (char_slots_path, logged). Calls: `registry_gear_index(gear)`, `registry_gear_name(gear)`.
  Model: `tools/obj2glb.py <obj> <png or texture folder> gear.glb [--length 1.15 --top --turn]` (top of the deck at y = 0, nose +z).
  Picture: rendered from gear.glb, nose up to the right as Blue Star's (test aid `SR_GEARCARD_VIEW=yaw,pitch,roll,fill`), or `card = <png>`.
  PC tested: Blaze on gear 43 races (PX78 -> PX00). Not done: the gear card's name and picture (blank art), CPU picks,
  default_gear on character select.
- **Added boards for one of the game's own characters (2026-12-25: Shadow's Black Shot and Black Shot II).** The
  racer is the game's model, so only the board is ours: he loads his boardless file (`P<letter>NB`, made from his
  `P<letter>00` with the gear node's meshes taken out; the name redirect also covers a `stats_from` gear whose model
  file the character does not have, e.g. Blue Star II's 07 for Shadow) and `gear.glb` is drawn at the game's gear node
  (rr_anim.c `custom_gear_send`). **That node's frame is the game's own model frame, no scaling:** Blue Star II's
  board there is 1.6727 long (z -0.8127 .. 0.86, nose +z), 0.667 wide, its grip at y = -0.024, its runners down to
  -0.178 (measured from the unpacked racer file; the same numbers as the usual model rips of that board). A board
  made to those bounds needs no `--length` / `--top`; the added characters' boards (1.15 long, top at 0) are in
  their own figures' frame instead. More gear.ini keys:
  - `list = second` (Cyclone; user, 2026-12-30): right after the gear the list opens on, for riders without a Running Gear (that one stands there).
  - `list = first`: the gear comes first in the gear lists of the characters that may ride it (several: in name
    order) and the list opens on it; the game's gears follow from the one the list used to open on. The game's list
    is a ring of gear ids stepped by the stick (f_81941560: a list opens with the gear byte at 0xFF and one step
    forward; Shadow's start is the game's own special case); `char_slots_gear_step` (patches 81941594 / 819415DC /
    819415EC) puts the first gears into that ring per racer. Computer racers keep the game's ring. With both boards
    installed Shadow's list is Black Shot, Black Shot II, Darkness, ...: **his Running Gear is two presses further
    right than before** (scripted routes).
  - `boost = running-gear`: a boost on the gear is drawn and heard as a boost on its rider's Running Gear: the shared
    boost effect (Shadow: his own colours), the shock ring with its boom, the boost sound bank
    (`char_slots_gear_boost`: rr_anim.c, shoes_gear.c `shock_step`, shoe_boost.h). Picture and sound only; statistics
    and what a boost does stay the copied gear's. Not taken over: the wider view, hold-to-boost, the wings.
  - `trails = <x> <y> <z>`: where the gear's two trail lights start (x and -x), in gear.glb's coordinates. Without it
    they stay where the copied gear has them (Blue Star II: 0.18 -0.05 -0.65, its record +0xC8 / +0x14C, places at
    +0x40). Black Shot II: 0.156 -0.078 -0.902, its two nozzles. Pictures only.
  - `stats_from = 7` is Blue Star II (internal ids: 0 the character's own board = Blue Star's record, 7 Blue Star II,
    18 Chaos Emerald, 25 the first bike, 35 the first skates; `SR_GEARLOG=1` lists rider masks and kinds).
  - Card: the picture is rendered from gear.glb at the angles that lay Blue Star II's shape over the game's own Blue
    Star II picture (-33 / 28 / 11, fill 0.85; fitted on outlines) with the soft shadow the game's pictures have
    (`GearIconView.shadow`); textures up to 2048 (a 2048 map used to leave the card without a picture). The name is
    put together from the letters of the game's own gear-name pictures (shoes_gear.c `shoes_name_lettering`: the names
    by sprite record, a record used only when its letter count fits; `SR_NAMELOG=1`); a name with a letter the game's
    names lack keeps the menu font.
  - `tools/obj2glb.py --scale <n>`: even scaling about the deck (feet stay). Black Shot II is 1.1155 times its
    first size since 2026-12-26 (maintainer: "a bit bigger", then 3 % less). Before: at Blue Star
    II's length and width its hull covers 82 % of Blue Star II's outline from above (slimmer), which only looked
    small on the card because of the old card angle.
  - PC tested (scripted, Metal City, Shadow): list order both ways, cards, race on both boards, feet and board against
    Sonic on Blue Star II at the same frames, boost speed 210 (Blue Star II's level 1), shock ring and boost effect
    against Shadow's Running Gear, the boost sound in a recording with the key on and off. Not tested: online, other
    platforms, computer racers on these boards, two players on them.
- **Added bikes (2026-12-28: Shadow's Dark Rider).** `kind = bike`, `stats_from` = one of the game's bikes (25 to 34), `speed = <factor>` (its three speed steps and
  its boost). The rider loads the copied bike's own file with the bike taken out (`P<letter>B<A + gear>`), so the game's bike motions fit: walking it to the line,
  tricks, rails. Its model is in the figure's own space (gear node x inverse bind), not in the node's as the boards.
  - `ride.rrbike`: how he sits in state 5 (ride, bends, drifts, waiting, wheelie while a jump is held, boost), and where the bike is under him; bike_gear.c mixes them,
    rr_run.c `rr_bike_pose` poses him, 10 steps into and out of the game's own motion.
  - `parts.txt`: fork and wheels (gear.glb's materials 1, 2, 3 turn), and how the game's motion is fitted: where his hands hold the copied bike and ours, his feet,
    how much higher the seat is. rr_anim.c `bike_build` bends arms and legs to it whenever the game's motion has them on the copied bike (also on the ready screen).
  - `engine.wav` (a loop, tuned by a five-speed gearbox), `start.wav`, `skid.wav`, `land.wav` instead of the gear's humming (shoes_loop_drop).
  - Tests: `SR_BIKELOG=1` (wrists, hips, ankles against the copied bike), `SR_BOOSTSFX_SOLO=1 SR_BIKE_SOLO=1 SR_GRINDTEST=1 SR_WAVOUT=<file>` (the engine alone).
- **Online (not done):** the id byte in the racer is game state, so every machine needs the same characters installed
  (same names -> same ids) and the same composed files (made from the same disc + pack). The roster (names + pack hashes)
  must go into the session handshake before added characters are allowed online.

## Blaze voice (2026-12-19): sources, audition, player
- Sources (maintainer's zip, five packs, MD5s match the listings; pack 03 fetched from its GameBanana link, MD5
  ec082784...): p01 CrossWorlds (Ariami: Unreal pak v3 -> VOICE_BLA.acb/.awb, 230 cues; the AI-racer paks hold the
  same audio; Standard vs Rush Tricks differ only in the four stunt lines, Rush ones 11 kHz), p02 Sonic 06 for SADX
  (10 ADX: 6 are p01's recordings re-encoded), p03 / p05 Olympics (zhaodaniel228: CRI CSB banks, nested @UTF tables,
  SOUND_ELEMENT rows are SWLPCM = embedded RIFF WAV, one AAX; English + Japanese; the two packs share 40+ lines),
  p04 Smash Ultimate (nus3audio, 32 grunts / reactions). Decoded with vgmstream r2168 (same build as Silver's); pak
  and CSB readers are small local scripts (not in git). Local work folder `.local/blaze-voice/` (never shipped).
- Audition (local): `.local/blaze-voice/audition/` = Silver's page with Blaze's list (Desktop "Blaze voice
  audition"): 136 clips in Silver's 10 events + "11 unsorted" (numbered files). Left out (left-out.tsv): 2 silent,
  53 duplicates (exact audio, or same envelope at another rate: the higher rate is kept), 215 lines with no racing
  purpose. Olympics / Smash event matches are guesses from names (flagged in the page). Performers as the packs list
  them (p01 Erica Schroeder; p03 / p05 English and Japanese, listed Erica Schroeder / Laura Bailey: check by ear).
- Player (char_slots.c `char_slots_voices`): in a race every racer holding an added id speaks with voices/<Name>/
  (voice_bank.c, Silver's player); computer racers stay silent as in the game (SR_VOICE_CPU=1 for tests). Blaze's
  game bank is the silent copy (voice = none), so no Amy line is ever heard; no folder / no line = silent. Event:
  boost (+0xA28 bit 0x400 rising), 1.5 s between lines. PC test [confirmed, log]: computer Blazes with a two-clip
  test bank, 7 boosts each played a clip, alternating.
- **Maintainer's picks (2026-12-21, blaze-voice-selection.json): 30 clips, 9 events** (select 1, boost 2, trick 4:
  stunt_first / stunt_second in both Standard and Rush Tricks, jump 4, attack 3, damage 4, victory 7, places 3,
  defeat 2; start dash empty = silent). Packs: p01 17, p03 8, p05 3, p04 2; English and Japanese lines mixed as
  picked. Built with tools/make_voice_folder.py from `.local/blaze-voice/blaze-origins.json` into
  `.local/release-extras/voices/Blaze/` (p01-ariami, p03-zhaodaniel228, p04-turkey83, p05-zhaodaniel228, each with
  voice.ini, CREDITS.txt, origins.json; originals byte for byte). Levelling as Silver's: active-part loudness, all
  picks turned down to the quietest (-13.8 dB), gains 0 to -9.2 dB. PC test [confirmed, log]: the bank loads (30
  clips), computer Blazes' boosts play the two boost picks.
- **Voice events for every added character (2026-12-21, char_slots.c `char_slots_voices`):** boost (+0xA28 bit
  0x400 rising), jump (state +0x1034 -> 6), trick (state enters 8-13), damage (state enters 17 spin / 22 knocked, or
  hit by a boost attack), attack (its boost attack hits: shoes_attack_entry -> char_slots_attack), finish (+0xBC 0 -> 1
  after a lap, or player 1's race phase 0xE -> 0xA; one per race): place +0x102C 0 victory, 1-3 place, 4+ defeat;
  select at Player Entry (work +0x38 + seat 1 -> 2/3). 1.5 s between lines, the finish always speaks. Only racers
  that start human-driven speak (SR_VOICE_CPU=1 for AI tests; then an AI racer's third lap counts as its finish,
  because the race phase stays 0xE while the AI drives player 1). render = gltf characters' boost stays in
  custom_racer.c (one place). PC test [confirmed, log]: player 1 + seven computer Blazes, full Metal City race:
  select 1, boost 24, trick 95, jump 4, damage 10, attack 2, victory 1, place 3, defeat 1. Not heard by ear yet.
  clips), computer Blazes' boosts play the two boost picks. Heard in races so far: boost only (the other events need
  the event triggers, shared work with Silver's voice).

## Silver as a roster entry (2026-12-21, PC scripted runs)
- Silver = added character id 17 through the shared registry (char_slots.c, from claude/blaze-character):
  characters/Silver/character.ini with render = gltf, base = Rouge, card = chellchell-card/card.png, full_name,
  order = 1 (first on Player Entry page 2). custom_racer.c now asks registry_render_gltf(racer) every frame: any racer
  holding his id is drawn by our renderer and speaks with voices/Silver; the gear is drawn from gear/<Name>/gear.glb
  when the racer rides an added gear (registry_gear_name of +0xBB). SR_CUSTOM_RACER stays as a test switch.
  gx_custom_racer.h reloads a racer's model when its character or gear changes (g_cr_dirty).
- Tested (PC, scripted Metal City, game AI drives): Player Entry card shows the chellchell picture, name plate
  SILVER THE HEDGEHOG, his stats; race with id 17 on Psychic Wave (LEFT x1 on the gear list) drawn and riding; on a
  native board only Silver is drawn (the game's board is hidden with the game's model: open). A gear byte poked
  mid-race (not chosen at Player Entry) crashes the game's code (f_8186B590): test artefact, not a real path.
- Open: the gear page name plate still reads ROUGE THE BAT (registry, Blaze session); HUD racer icons show Rouge;
  native boards under Silver; the user's review of the animation map (comparison tool).
- Release folders (.local/release-extras, local): characters/Silver (character.glb, motion-map.ini, character.ini,
  CREDITS.txt, origins.json, chellchell-card/), gear/Psychic Wave (gear.glb, gear.ini, CREDITS.txt, origins.json),
  voices/Silver. setup.ps1 / setup_mac.py / ios_run.py copy running-shoes, voices, characters and gear whole.

  clips), computer Blazes' boosts play the two boost picks.
- **Voice events for every added character (2026-12-21, char_slots.c `char_slots_voices`):** boost (+0xA28 bit
  0x400 rising), jump (state +0x1034 -> 6), trick (state enters 8-13), damage (state enters 17 spin / 22 knocked, or
  hit by a boost attack), attack (its boost attack hits: shoes_attack_entry -> char_slots_attack), finish (+0xBC 0 -> 1
  after a lap, or player 1's race phase 0xE -> 0xA; one per race): place +0x102C 0 victory, 1-3 place, 4+ defeat;
  select at Player Entry (work +0x38 + seat 1 -> 2/3). 1.5 s between lines, the finish always speaks. Only racers
  that start human-driven speak (SR_VOICE_CPU=1 for AI tests; then an AI racer's third lap counts as its finish,
  because the race phase stays 0xE while the AI drives player 1). render = gltf characters' boost stays in
  custom_racer.c (one place). PC test [confirmed, log]: player 1 + seven computer Blazes, full Metal City race:
  select 1, boost 24, trick 95, jump 4, damage 10, attack 2, victory 1, place 3, defeat 1. Not heard by ear yet.

## Race and results faces / names (2026-12-21)
- Tool: SR_IDSITES=1 logs each code site that reads an added id once (site, racer, game mode, race phase, step):
  char_id_seen() now gets the load's address (ppc2c.py). Race with Blaze: Player Entry 16 sites, race load
  8183E3C8 81845640 81895E34 818D8528 81813708 818A7DC8, race 8199EA9C 81838DB4 81831E28 81832164 8182635C 81819380
  81819BE4 8186F3D0 818B6A40 8199E984 81823034 81823040, results 81929CC0 8192AB30 (name rect) 8192C854 (face rect).
- **Results faces [confirmed, PC picture]:** the rows draw faces from the race HUD's 256 x 256 C8 sheet (faces,
  "1P".."COM" tags; Dolphin name tex1_256x256_d8d7b29f19324bf2_843adf87433cfe86_9), rect 819F28B8 + id x 16
  {x, y, w, h} (38 x 30). An added character gets a free cell ((196,178), (94,202), (196,208) on the USA sheet; 3
  characters); gx_sheet_overlay (gx_texture.c) paints its face (head cut from the card picture, white rim) into the
  cell when the sheet is decoded; patch 8192C874 points the row at the cell's rect (FACE_RECTS 0x81AF6F00).
- **Open:** results names (name sheet tex1_256x256_b2fa4848370a5ee8_038e246c9b4efd90_8, C4, 128 x 20 cells from
  819F2DD0 + id x 16, read 8192AB30; the sheet has no free cell: needs another texture for that one quad, drawn by
  f_80008C3C with the sheet bound earlier); the minimap face (not one of the race sites above that index a face
  table; likely chosen at race load).
- **Trick rank and the voice (2026-12-21):** the rank a trick lands with is the byte racer +0x9FF, written at
  81876E50..81876F30 from the trick amount (+0x9EC against 0x10000 / 0x20000 / 0x30000 and the trick kind +0x9FC):
  0 C, 1 B, 2 A, 3 A+, 4 S, 5 S+ (higher: X) [likely: the order of the thresholds and the game's seven ranks; seen
  in races: 0, 1, 2, 4]. When the trick lands the game makes the rank display (task 8181F020) and copies the rank
  into its work +0x0D at 81877538: patch `char_slots_trick_landed(racer, rank)`. Only a racer with a rank display
  gets one (player racers; none seen for CPU racers). Added characters say a `trick` line only from rank A (2) up
  (user's rule); `jump` lines play on a jump or on a ramp straight into a trick jump. SR_TRICKRANK=1 logs each rank.
- **Page prompts (2026-12-21, user: "a big R button and L button"):** two more menu entries drawn by prompt_make
  (white button, dark letter from the menu font, orange arrow, 216 x 120 shown 72 x 40) at the ends of the message
  bar (x 12 and 556, y 407 of 640 x 480; research: SR_PAGEPROMPT="x y"). They are parts 25 / 26 of our strip scene,
  listed first (in front), moved against the slide like the band; placeholders at PAGE_MARKS 0x81AF8C00 (the grid
  scenes' room now ends there). The bar draws over them at part strength, so they look light grey. PC pictures: 4:3
  page 2 and 16:9 page 1 [confirmed]. A seat with no character (id 0xFF) is no longer taken for an added id: a fresh
  start opens on page 1 [confirmed by log].
- **Player Entry: rows, not pages (2026-12-21, user's decision; replaces the second page and the page prompts
  above).** The added characters are a third row of eight tiles under the game's two (Silver, Blaze, then "?"),
  every tile at the game's size, header untouched. Room: the rows sit 3 closer (ROW_TIGHT; the game's pitch is 36),
  the cards move down 26 and the message bar 20 into the empty band at the bottom. How:
  - every 2D object of the screen is a 0xC0-byte record in one pool (49 of this menu's data, found with
    SR_PELOG=1); its matrix y is +0x1C. rows_place() sets it by update function: second-row tile objects 8193FEA8
    (scene 8 = the top row's last tile, left alone) -3; cursor 81940D80: 0, -3, or +66 on the third row (its
    animation frame = the column on the top row, char_slots_highlight); card pieces 81940E9C / 81940958 /
    81940770 / 81940660 / 81940504 / 81940308 / 81940A9C / 81940148 / 8193FF84 +26. Passes: the strip's update
    (81938B8C), the last object's update (8194000C) and the place helper 818F84F8.
  - the message bar belongs to the menus' shared frame (other menu data in the same pool): 81917160 (scene 0D) is
    the bar, 81916BC8 its text (matrix y 417); 81917450 (scene 0B) is the header and top band: not moved.
  - the stat stars are drawn straight to fixed screen places (f_8193FC24, y from r20 at 8193FD74): patch adds
    char_slots_card_dy().
  - third-row cells = parts 9-16 of our strip scene at the top row's x; the dark band behind the rows is listed a
    second time 30 lower (g_band_low).
  - cursor (rows_cursor at 819417DC): the game asks for "the other row" (direction 2) on up and down alike, so the
    player's own pad says which: down from row 2 / up from row 1 -> row 3 (same column, or the last added one);
    from row 3 up -> row 2, down -> row 1. R is the game's random pick again (vanilla characters only).
  - limits: eight added characters (one extra row); a ninth is not shown. SR_PEDY="cards x bar x" and
    SR_PEMOVE="fn:y,..." are research knobs.
  PC pictures [confirmed]: 4:3 and 16:9, Blaze and Silver picked on row 3, gear card, "Are you ready", race start.
  Not tested: 2-4 local players, online, the random pick, devices.
- motion-map "<id> = <clip>, end 40" (2026-12-22): the clip plays once to that frame (60 a second) and holds there
  instead of looping; may be combined with ", ground". PC picture test: two captures 50 steps apart show the same held pose.

## Follow mode, state clips, psychic attack, disc builder (2026-12-22)
- motion-map.ini (gx_custom_racer.h): `follow = <own joint>:<base node> ...` (several lines) and `follow_gear = <base
  node>`: an animation id without a clip line is drawn on the base racer's live skeleton (rr_anim.c sends every node's
  matrix relative to node 0 and its inverse bind matrix, pseudo-command GX_XF_CUSTOM_POSE). Clip lines still win.
  `<id> = <clip>, once` plays once and holds; `state<N> = <clip>` plays a clip while the racer is in state N;
  `gesture<N> = <l shoulder> <l hand> <r shoulder> <r hand>` holds the pose and thrusts both arms forward in state N.
- character.ini: `attack_effect = psychic`: a cyan halo (gx_charge_aura.h profile 4) on the racer in state 0x15 and on
  a racer in state 0x16 whose attacker (+0xF38) has it (rr_anim.c psychic_hold).
- Racer skeletons share one 71-node layout (0 root, 1-2 board, 3 body, 5 pelvis, 6-8 spine, 9 head, 11-19 three head
  chains, 20-26, arms 30-33 / 40-43 with fingers 34-39 / 44-49, back 50-59, legs 60-64 / 65-69). Zero Gravity bodies
  have 65 joints; the join list used for Silver and Blaze is in their local motion-map.ini.
- Game facts: states 0x15 attacking, 0x16 attacked, 0x19 run, 0x12 grind, 0x13 fly; racer +0xC + 2*id = clip slot
  (slot == id: shared set, 87+: the character's own set); the game's clip frame restarts at its own clip length.
- `tools/zg_build_characters.py <Zero Gravity DATA> <out> --ninja2glb <exe>`: reads Image1-3.cvm (0x1800 header +
  ISO9660), unpacks ('OOCH' = the Riders bit stream), carves the body (C<letter>DEF_1V.P: I Silver, B Blaze) and board
  (G_SLV.P / G_BLZ.P), writes one .gnm per motion-table slot and calls ninja2glb. Tests: SR_TESTSTATE=<state>:<from
  step>:<to step> (racer 0, drawing only), SR_ATKSHOT=1 (pictures while a psychic attack shows).

## Launcher: Add Silver and Blaze (2026-12-22)
- Mods page, CHARACTERS AND GEAR (`launcher.cpp` `zg_ui` / `zg_start` / `zg_sink`): runs
  `setup/add_characters.ps1 -Source <disc image or unpacked folder> -Game <game folder>` hidden and shows its
  `STEP <text>` / `ERROR <text>` / `DONE` lines. Needs the game's setup tools (python, llvm-mingw) in the tools folder.
- A disc image is read with DolphinTool (`dolphin_tool` in setup/toolchain.json; `extract -g -s Image<N>.cvm`); we
  carry no Wii key. Working copy: `<tools>/build/zg-disc`, removed at the end. An unpacked folder needs no Dolphin.
- `tools/zg_templates/characters/<Name>/` and `gear/<Gear>/`: our own character.ini, motion-map.ini and gear.ini,
  copied only where the game folder has none (a release may ship its own, with card art). `--keep-gear` keeps a
  shipped gear.glb. A gltf character without character.glb is not listed by the game (char_slots.c).
- Test: `SR_LAUNCHER_ZG=<image or folder>` with `SR_LAUNCHER_PAGE=4 SR_LAUNCHER_SHOT=<png>` starts the build at once;
  the picture waits for it. A test root needs setup/, tools/zg_build_characters.py, tools/zg_templates,
  tools/ninja2glb and runtime/src/third_party.
- Other devices: build on the PC, then copy characters/ and gear/ next to the game there (no button yet). Online:
  every player needs their own build.

## Added-character keys and hooks, 2026-12-22 (second batch)
- character.ini: `boost_pass = <level 1-3>`; `type` now reaches gameplay (`char_slots_type`, patch 818F2458, racer
  +0xBD0 type flags: 1 speed, 2 fly, 4 power; the gear's extra types are ORed in by the game, so a gear that adds a
  type still does).
- voices/<Name>/voice.ini event `intro` (the walk to the start line; without one the select line plays).
- The base's archive voice line (VOICE_E.AFS, index = line + character x 51, chosen at 8199E984) is skipped for an
  added racer (`char_slots_added_racer`).
- Running Shoes gears are not offered to added characters (`char_slots_gear_rider`).
- gx_custom_racer.h: `cr_stage_light` (stage lights), the 9-frame ease between poses, follow anchors (the first joint
  listed for a base node moves the part; later joints on that node keep their place).

## Native racer files for an added character (2026-12-23)
- character.ini: `render = native`, `files = <folder>` (files named P?<suffix>), `pack = <folder>/<body file>`.
  With `pack`: one racer file per base gear file is composed from the body (existing composer) and only the
  non-model files of the folder (sets O / S / B / P, attack pack X, ...) are served under the character's letter.
  Without `pack`: every file of the folder is served as it is (a family with one file per gear, as the original
  game's), "M" files fall back to the model, the board-less file is made from model 00.
- `tools/import_racer.py` fills the folder from the player's own disc image (GameCube .iso, read only).
- The glb route (`render = gltf`, tools/zg_build_characters.py) stays available; the two are per character.

## Zero Gravity bodies as native racers (2026-12-23)
- `tools/zg_refit_racer.py <body folder> <base racer pack> <out pack> [--drop-sets ...]`; joint -> node table
  `FOLLOW` in the file (the two games' fixed layouts). Called by `zg_build_characters.py --riders <iso>`.
- Result: `characters/<Name>/body.pack`, used with `render = native`, `pack = body.pack`, `base = <racer whose
  skeleton it was fitted to>`. The glb (`render = gltf`) is still built and can be chosen per character.

## Results name and attack props of added characters (2026-12-23)
- Name: `char_slots_name_rect` + `names_paint` (char_slots.c); needs the original names sheet (a texture pack that
  replaces it keeps the base's name).
- Riding sets: `characters/<Name>/native/P_O, P_S, P_B, P_P` made by `tools/zg_refit_racer.py attack_pack`
  (called from `zg_build_characters.py --riders`); character.ini `files = native` next to `pack = body.pack`.

## Fire effects of an added character (2026-12-22)

- character.ini `boost_effect = fire`: while the racer boosts (+0xA28 bit 0x400) the start-charge flame
  (gx_charge_aura.h, profile 5) is drawn as a cone round it that leans back (`flame_place_draw`, `g_ca_place`;
  gx_draw_boost_aura flag 128; rr_anim.c `psychic_hold` answers 3). A racer the game draws itself (`render = native`)
  gets its effect in rr_anim_draw's "aura only" branch; before, that branch drew Super Sonic's gold aura for it.
- `boost_sound = <file.wav> [, <gain dB>]` and `attack_sound_<1-3> = ...` (files in the character's folder): laid over
  the game's sound on this device (voice_bank.c `voice_bank_sound_load` / `voice_bank_sound`, own slots, fade on
  release). The boost sound lasts as long as the boost; an attack sound as long as state 0x15 at that level.
- Burning props: the draws of a living-fire texture are gathered in gx_render.c (`g_fire_draw_v0`) and after the
  last one `fire_prop_flush` (gx_charge_aura.h) adds flames: a long prop a flame from its widest place to its tip, a
  round one rising flames and a bright heart (`flame_core_draw`). `SR_NO_PROP_FLAMES=1` turns them off; `SR_FXLOG=1`
  logs the shapes found.
- tools/zg_refit_racer.py `blade_points(pts, hand)`: the grip is the end nearer the prop's joint and its middle sits
  on the joint (the first version put the hand at the guard, the second at the tip).

Later the same day (user's test):
- `boost_level = <1-3>`: boost_effect and boost_sound only from that gear level, and only while the racer has air
  (+0x984; the boost flag alone stayed set when the air ran out). Blaze: 3. The cone now lies nearly level.
- Fire attackers: the halo on the racer only at level 1; from level 2 the flames belong to the weapon.
- Flames-only props: a second mark on the fire picture (magenta, green, green, magenta; `fire_texture(blob, True)`)
  makes gx_render.c drop the prop's own draws and draw only flames in its place (the level 3 ball).
- `blade_points`: a wrench has a bare handle (points only at its two ends) and a head with most of the points, so
  moving points by a profile left a plank with the jaw as a fork. Now the handle's end is the pommel, the place
  where the head begins the grip's end, and the head's points are drawn out into guard and blade. The hand is a sixth
  of the tool's length from the narrow end in all three models (measured with `SR_FXLOG`: joint 43 at 0.23 of the
  prop's origin); the joint of the thrown model is at its middle and is not the hand.
- voice_bank.c: sound line 0x13 (game site 8186F434, the walk to the start line) is the base's voice too; muted for
  added voices.

Blue fire (2026-12-23, the user): the level 3 ball is blue (flame look 6, so it is not taken for the boost's flame),
and the effect on the racer that is hit (the base's sparks: the set's model with `wav_eff_en_*` / `wav_fire_*`
pictures) becomes a smaller ball of the same blue fire. `attack_pack(..., hit_textures=...)` gives those pictures a
third mark (green, magenta, magenta, green; `fire_texture(blob, True, 3)`); gx_texture.c knows three kinds (12 marked
pictures at most: with 4 slots the extra ones stayed still pictures and showed as a yellow blob), gx_render.c drops
the draws of kinds 2 and 3, gx_charge_aura.h `fire_prop_flush` draws the flames. [tested: PC pictures, a level 3 attack]

## Added characters: the base's spoken lines, 2026-12-23
- The base's voice was still heard for an added character (walk to the start line, start, boost, jump, attack): the
  game has TWO routines for a racer's archive line. f_8199E914 (29 call sites, racer POINTER in r3) was skipped
  already; f_8199EA78 (107 call sites) takes the racer's NUMBER in r3 and the line (0-50) in r6 and was not.
  Now `voice_line_request` (voice_bank.c, patch at 8199EA78) returns at once for an added racer.
- Lines seen for player 1 on a hand-driven Metal City run (SR_VOICELOG=5): 05 at the end of the walk to the start
  line (lr 8181E17C), 0C during the countdown at state 08 (lr 81874EE0), 11 at state 0F after it (lr 8181F120), 13
  with 1E on each boost (lr 818963B0 / 8186E580), 14 on an attack (state 15, lr 818ED6A8). Computer racers ask for
  none. The A901 line 13 that voice_request mutes comes eight times during the walk (lr 8186F434): footsteps
  [likely], not a voice.
- Voice.ini event `land` = a bad landing: a trick that lands with the lowest rank (C, +0x9FF = 0), from the same
  rank hook as `trick` (rank A or better = a good landing). The jump at the start line lands with a rank too, so a
  start without a dash says the `land` line [tested: PC log]. (First wired to the game's line 11; dropped.)
- `map_icon = <png>` (default `map-icon.png` in the character's folder): its marker on the course map, shown 18 x 18; without one
  the map shows its base's. Sprite-table entry 0x58 + id on the race HUD's 512 sheet; room made for 2 (`k_map_cells`).
- Voices from Zero Gravity are an extra for players who own that disc, never needed: `tools/zg_build_characters.py <DATA> <out>
  --templates tools/zg_templates [--voices-only]` writes voices/<Name>/p06-zero-gravity/ (the clips named by the template's
  voice.ini: Silver's walk-up line E_sv_05, Blaze's picks). Without that folder the character just has no line there.
- `tools/zg_voice.py <folder with Image2.cvm> <out> [--list] [--banks=E41,...] [--spoken=E_bl]`: a Zero Gravity
  character's own voice from the player's disc as WAV. Race sounds: <language><30 + n>.DAT, 13 banks of 14 samples
  (E30-E42) for the main cast plus smaller ones (E44-E48, E50-E68); `gcax` DTPK: sample table at the offset stored
  at 0xB8 (a count minus one, then 0x44-byte records: data offset in gcaxPCMD, kind 2, 16 DSP coefficients at +12,
  rate at +0x3C, data length in BYTES at +0x40). Spoken lines: <language>2.AFS, ADX, names <lang>_<who>_05..07
  (bl = Blaze; 05 is the pre-race line). Blaze's race sounds are E41 (the user's ear; my spectrum comparison could
  not tell E41 from E42). Her picks live in voices/Blaze/p06-zero-gravity/ (local only, never shipped).
- Lesson: a plain-glTF figure coloured by factors needs tools/glb_display_colors.py; fur shells can be lifted
  towards white in tools/shoes_model_glb_blender.py (4th argument, Blaze: 0.8).

## The walk-up before the countdown (2026-12-24)
- It is animation 86 (races start with 66, 86 comes at step 365) = the clip whose file name ends in `_start.gnm`, one
  in each riding set: PWO 26, PWS 23, PWB 27, PAS 17 (70 frames, 30 a second).
- `tools/zg_intro.py`: `other_start` puts another racer's in its place (Blaze on skates: Amy's), `own_start` writes
  the character's own from Zero Gravity (WK 08 with the board in hand; SW 08 with free hands for the Running Shoes).
  Set per character in zg_build_characters.py `OTHER_START`: Blaze does her own with her board and on her Shoes
  (the maintainer's second pick, 2026-12-24; pictures of both are whole), Amy's on skates and bikes.
- `running_shoes_start = base` (character.ini): on its Running Gear the one its base racer does on skates, from the player's disc, at every start of the game
  (racer_pack.c `racer_pack_swap_start`); Blaze has Wave's (2026-12-30).
- Its spoken line: archive file byte +6 of the row at 819EA180 + 9 x character (the scene's work +0x1C names the base of an added
  racer), played at 818D09BC through 8009A600; skipped for an added racer (`voice_walk_line_skip`). A character with
  `boost_effect = fire` does the move in flames (`intro_fire`). SR_VOICELOG=9 logs every voice route at once.
- Fitting options of `refit` (set per character in zg_build_characters.py): `shoes_on_toes` (footwear on the base's toe bones
  63 / 68 instead of the ankles), `tail_droop = (root joint, degrees down)` (the whole tail then hangs stiff on its root's bone). Base leg chain: 60-64 and 65-69 (hip, knee, ankle, toe,
  end); a view from the side in the countdown: right stick, script `CX=100`.
- Lighting: a Ninja material is flags, diffuse RGB, alpha, ambient RGB, specular RGB, two shine values (words 0-12). The game's
  racers have ambient = diffuse (0.753) and specular 0.9 / 2.0 / 0.3; bodies from the other game are given that
  (`riders_light`). SR_RACERLIGHTLOG=1 lists each lighting set-up the racers' draws use (GX channel, ambient, material).
- Writing a Ninja clip: tracks MUST be sorted by joint, and place, turn, shown/hidden within one (else the joints
  stand in the rest pose); moving turns use flags 0x3812 (three 16-bit angles) with mode 0x20200, places 0x101 / 0x201
  / 0x401 with 0x20002. The board in the hand hangs on node 1. Joint turn order: node flags 0x100 = X, Z, Y. Nodes 50
  and 51 of Wave's model have angles that disagree with their bind matrices: take the matrices.
- Gear kinds: byte +4 of a gear record: 0 board, 2 bike (ids 25-34, model files 40-49), 1 skates (ids 35-40, model files
  70-75) [by pictures and `SR_GEARLOG=1`, 2026-12-25; the first note had the two swapped].
  [tested: PC pictures: board, Running Shoes, skate gear 25.]

## Skates and hand shapes of a native-pack character (2026-12-25)
- **Skates were missing** on an added character (user, 2026-12-25). Cause: `racer_pack_compose` added only the mesh sets
  on the gear node (2). A skate pack (model files 70-75) has nothing there: the skates are mesh sets on the leg bones
  (knee, ankle, toe: nodes 61-63 / 66-68; six sets on one bone each and one skinned set), drawn with a texture of
  their own (`skt_*.gvr`) and sharing their vertex lists with the base's body.
- **Now:** for a pack with nothing on the gear node, every set whose texture the base's reference pack (`P<l>00`, its
  first board's) does not name is "worn gear" and is added too (`worn` in racer_pack.c; char_slots.c passes the
  reference pack). Its matrix slots are renumbered (gear pack's slot -> its node -> the character's slot for that
  node, a new slot where it had none; skin weights of kind 1 name two slots a point). Its points are moved by
  `bind_fix` = (character's bind matrix)^-1 x (gear pack's bind matrix) of the bone, because a refitted body's bones
  have their bind matrices shifted onto the body's joints (Blaze's ankles by up to 0.06 units): a one-bone set gets its
  own copy of the list's points, a skinned list is changed in place, mixed by weight (exact in the bind pose).
  Boards and bikes compose exactly as before (they have gear-node sets). Log: `[chars] <Name> P<l>70 from P<b>70:
  gear: 7 meshes (worn on the body)`. The character's own shoes stay under the skates.
- **Hand shapes:** the game's racers have six hand shapes a wrist, each on its own bone after the wrist (34-39 / 44-49),
  and the animations show one at a time (a fist on a bike's handles). `refit(..., hand_shapes=True)`
  (tools/zg_refit_racer.py; used for `body.pack`) hangs the body's six shapes on those bones in the same order, so the
  base's animations switch them. Before, one shape (the open hand) was kept on the wrist: Blaze's hands stayed open on
  a bike (user, 2026-12-25). `shoes-body.pack` and the other Running Gear bodies keep one shape: their clips do not switch.
  A body.pack built before this change has to be built again (launcher, Mods page).
- Test aid for a racer on a chosen gear without the menus: `SR_CHARSLOT=0:<Name>@<frame>` with
  `SR_POKEAT=<frame>:81A0D7FB:<gear id hex>` a few frames after Player Entry is left (the documented menu route: START at
  6800, both at 6808-6824); racer 1's gear byte is +0xBB.

## Launcher: the one-time Silver and Blaze question (2026-12-25)
- `zq_frame` in launcher.cpp: once an install has been started or done and `characters\Silver\body.pack` /
  `characters\Blaze\body.pack` are missing, a pop-up asks for the player's own Zero Gravity disc image; "No" asks once
  more and lists what stays out. The answer is kept in `build\launcher\zero_gravity_asked.txt` (`asked=1`); a disc picked
  while an install or update is still running waits there (`pending=<path>`) and its build starts by itself. In an
  installer (Switch, Android ...) the done message says to press the install button once more: setup copies
  `characters/` and `gear/` to the device.
- Tests: picture and scripted runs never show it unless `SR_LAUNCHER_ZG_ASK` is set: `auto` (as for a player), `1` / `2`
  (first / second question), `decline` (answers No and confirms).

## Added characters on a new save, and their gear list (2026-12-25)
- **A new save:** Player Entry reads the save's "character unlocked" byte (81AAD3A0 + id) with the id the game sees,
  an added character's base. Shadow is locked on a new save, so Silver (base Shadow) had an empty card and A did
  nothing [found with an empty memory card, PC pictures]. `char_slots_unlocked` (patches.txt 8193DF38, 8193E858,
  8193FCF0, 81940B58: the four reads that have the racer at hand) answers 1 for an added character. [tested: PC, new
  save: card, gear list, a race as Silver.] The other four reads of that table (the random pick for computer racers,
  the cursor's skip of locked tiles) are not hooked: they go by vanilla ids.
- **Gear list:** an added character counts as its base in the game's rider check. `char_slots_gear_rider` does not offer
  it: a gear only one character may ride; the Chaos Emerald (gear 18); another racer's starting gear, which is gear 0
  (when it has a `default_gear` of its own) and the starting bike, gear 25 (maintainer, 2026-12-25: no other racer's
  default gear, except Shadow's skates, gear 35, which nearly every racer may ride). `no_gears = <ids>` in
  character.ini replaces the built-in list (18, 25); `no_gears = none` empties it. [tested: PC pictures of both whole
  lists on the user's save: 32 gears for Silver, 33 for Blaze with her Running Gear.]
- `SR_GEARLOG=1` now also prints every gear's rider mask and kind ten seconds in. Rider bits are character ids.
- Scripted Player Entry (PC, DETCLOCK): screen 0x18 opens at step 3252 on an empty card and 3402 on the user's (Track
  Select comes first there). The stick moves the cursor (`SY=-100` down; two steps reach the third row), then A, then
  `SX=100` pulses step through the gear list. `SR_CHARCURSOR` only knows the game's own two rows.

## The base racer next to its added character: which racer a set request belongs to (2026-12-25)
- The game asks for a riding set by the base's letter (`PDS`) once for each racer that needs it, in racer order.
  `char_slots_path` matched the n-th request to the n-th racer of that letter whatever its gear: with Silver (base
  Shadow, on a board) in front of Shadow on his Running Gear, Shadow's skate set request was renamed to Silver's own
  `native/P_S` and the race stopped while loading (game code read outside memory) [found in a three-copy room].
- Now a request counts only the racers whose gear rides that way (kind 0 board = O, 1 skates and Running Gear = S,
  2 bike = B; any other set, the attack file P, is every racer's), and while the base character itself needs the set
  nothing is renamed (one file is loaded under that name; the added character then uses its base's own set).
  [tested: PC, three copies, Silver + Shadow on Shadow's Shoes + Sonic's Shoes, 3 lockstep races, checksums equal;
  the state-sync room that stopped before runs.]

## A room where not every machine has the same added characters (2026-12-25)

Added gears have the same rule since 2026-12-27 (`char_slots_gear_sig`, `netplay_gears_off`): docs/HISTORY.md 2026-12-27 (night). Only
gears one of the game's own characters may ride count; Silver's and Blaze's own boards come and go with them.

- **Found** while preparing v0.16.0 (testers on PC with Silver and Blaze, testers on the No-PC app without): the join
  check does not look at added characters, so such a room forms. Nobody picks one: fine (2 races, same places, 5,397
  menu checksums equal). The host picks Silver from the third row: "DESYNC at frame 1244", the session ends. The
  third row and its cursor are menu state, and the menus run in lockstep [reproduced, PC, two copies, the guest's
  folder holding only what a release ships: `characters/<Name>/` without the built body, logged as "left out"].
- **Rule now** (user's release; NET_COMPAT 72): `char_slots_roster_sig()` = one number for a machine's added
  characters (names, ids, the bytes of each character.ini and body pack; 0 = none). A joiner sends it in the hello
  (bytes 76-79); the host compares every joiner's with its own and tells the room in the welcome (byte 79 bit 0).
  All equal: the room has the added characters. Any difference: `netplay_added_off()` is 1 for that session on every
  machine and Player Entry has the game's own two rows (`char_slots_grid`, `rows_cursor`, `char_slots_highlight`,
  `char_slots_card_dy`). The log says "[net] this room races without the added characters".
- Tested [PC, two copies]: host with Silver and Blaze + guest without, the host's script steers to the third row:
  no third row, races run, places the same. Both with them: Silver and Blaze are picked and race.
- Test switch: `SR_AUTO_PICK=16,0` / `17,0` pick the third row's first / second tile (native_lobby.inc).
- **Not done:** a message on screen telling the player why the row is missing; showing a stand-in (the base racer)
  on machines without the character, so that a room could mix; added gears of one player only (a mod gear changes
  the gear list, which is menu state too); a seat that joins later in a session (the decision is made once, in the
  handshake).

## Testers' round, 2026-12-25: gear list by type, gear shine, a figure's light
- **Gear list by the character's own type** (`char_slots_gear_rider`): the game's check asks with the base's id. Where
  character.ini `type` is not the base's, a gear is offered when at least half the game's characters of that type may
  ride it (rider mask against the info table's type bytes; no names or gear numbers). Seen with `SR_GEARLOG=1`: the
  three type bikes are gears 30 (riders 0x419, Speed), 31 (0x1342, Fly), 32 (0x20A4, Power); character ids as bits.
- **Gear materials name up to two textures** (racer_pack.c): entries of five words {flags, index, ...}, 0x400C0101 the
  colour, 0x400C2004 the shine. The composer moves every entry's index behind the character's textures (it moved only
  the first: gears came out metallic and discoloured).
- **A figure's light** (gx_custom_racer.h `cr_light_note`): noted from every draw the game still makes of that racer
  (tag 1, 2 or 3) between the figure and the racer's draw end, into that racer's slot.

## Silver and Blaze on Mac, Linux and iPhone / iPad (2026-12-26, tools/add_characters.py)

- The builder needed Windows for two reasons only: the disc reader (DolphinTool) and `#ifdef _WIN32` round all of
  tools/ninja2glb/gear_icon.cpp. decomp-toolkit, which every setup downloads, reads Wii images itself
  (`dtk vfs cp <image>:files/Image1.cvm <folder>/`: .rvz .iso .wbfs .wia .gcz ...), as the No-PC app already did.
- `tools/add_characters.py [image or unpacked folder] [--riders <Sonic Riders image>] [--tools <folder>]`: compiler from the
  system, on Linux else the setup's zig. Finds the game's own disc in baserom/, in the Mac's data folder, or by
  baserom/disc-path.txt (setup_mac.py writes it). Results go into the release folder, then to `~/Riders Rebuilt` and into
  SonicRiders.ipa (replaced there when built again). Log: add-characters.log.
- Players: "Add Silver and Blaze" (.command / .sh) in the zips, "Silver & Blaze" in the Mac's iPhone launcher, and a question at
  the end of a setup run in a terminal.
- **Players may delete their Zero Gravity image after the build (maintainer, 2026-12-26: they must never have to supply it
  again for an update).** So every later version must read the files built by v0.16.0 and newer (characters/, gear/, voices/), or
  convert them itself; never ask for a rebuild. In-place updates keep them (nothing removes files); for a new folder Mac and Linux
  keep a copy in ~/.local/share/SonicRidersSetup/silver-blaze (setup_linux.py `restore_characters`).
- Tested: the same .rvz on Windows, macOS 27 (Apple's Python 3.9, 17 s), Ubuntu in WSL (24 s; also with no system compiler):
  body.pack, shoes-body.pack and map icons byte for byte the same. Not tested: a real Steam Deck, .wbfs and .gcz images.

## Machines (2026-12-30: Tails' Cyclone, gear/Cyclone)
- `kind = bike` with a `machine.rrmech` beside gear.glb = a machine that moves by itself (mech_pose.h): 13 rigid parts (gear.glb's materials name them), seven motions: fold, drive, drive_l, drive_r, stand, shot, walk.
  `mech_pose` makes 3 x 4 rows for each part and the seat out of `MechIn` (fold, side, step, phase, time, kick, spin). The game thread needs the seat (bike_gear.c `mech_step`, rr_anim.c `mech_build`), the renderer the
  picture (`cr_draw_gear_only`); both get the same twelve numbers. On its feet: before the line, out of air (state 25), standing for 45 steps. Else on its wheels, 34 steps to fold.
- Tails sits in it in every state (ride.rrbike, w = 1); in tricks and on rails the whole of it takes the copied bike's motion. Player Entry: on its wheels, 0.60 of its size.
- Its jet (`bike_fire_send`) is its boost: `mech_racer` skips every boost effect of the game (patches.txt 818960BC ... 818976C0).
- gear.ini `ability = <folder>, <name>`: a special ability on that gear's card (`registry_gear_ability`, rows from 100 on in gear_ability.c). Statistics cost as for all.
- Made by tools/super_flight/cyclone.py + cyclone_sounds.py + missile_icons.py from the maintainer's Sonic Frontiers; work folder `.local/tails-cyclone`. Route: Tails = RIGHT x1, the Cyclone is his first gear.

## Homing Missiles (homing_missiles.h, gx_missiles.h)
- Two at once, for the two nearest rivals ahead, for half the bar: two charges (user, 2026-12-30). The bar fills at 0.45 of the usual rate, about 28 s a charge (`k_mis`). Each flies the course's places to where its rival was, then the way he really took (a point a step). A hit = charred. In the air or on a rail: it stays on him; 330 steps at most.
- Items (docs/notes/items.md) use slots 2 and 3 of the same table.
