# Sonic's Running Shoes and rr-anim (render-only animation)

**Now Sonic's Shoes (2026-12-04):** the master spec is docs/SONICS_SHOES_MASTER_SPEC.md and the status and roadmap
are in docs/notes/sonics-shoes-roadmap.md. This file keeps the animation details.

Kind: Plan + facts. Started 2026-12-03. Long-term frame: docs/notes/architecture-roadmap.md section 13 (Track G,
the Riders Rebuilt Animation Studio).

## Goal (user, 2026-12-03)

A Sonic-only gear, **Sonic's Running Shoes**: Sonic runs on foot the whole race in an original, Modern-Sonic-style
run (arms back, forward lean, real strides, speed-matched playback, a sprint and a boost run, head / quill / torso
follow-through). Skates may be the hidden physics base, but no skating, board or out-of-air pose ever shows. Air
stays internally and is shown as Boost Energy; no passive drain; hold B to boost while energy remains (this gear
only); zero energy ends the boost, never the running. Every animation is new and ours: the vanilla motions are
studied, never used as the base; nothing from other games (references for the look only).

First milestone for the user: Sonic running through Metal City in the arms-back posture, with his own shoes only
and an original run cycle (short captures or a test build).

## Ninja Next facts used (addresses: USA rev 0) [confirmed unless marked]

- `NNS_Object`: +0x28 node count, +0x30 node list, +0x34 matrix palette count. Node record 0x80 bytes: +0 flags,
  +4 palette index (s16, -1 none), +6 parent (s16), +0x30 inverse bind matrix (3x4). TRS record 0x28 bytes:
  translation, quaternion (x y z w), scale.
- `nnCalcMatrixListTRSList` 80070CD0 (out, obj, trs, base): world = parent (or base) x T; flag 0x1000 copies the
  base rotation, otherwise flags 0x40000 / 0x80000 / 0x100000 normalise matrix columns 0 / 1 / 2; then x R(q) x S.
  Flags 0x1E000 mark special (billboard) nodes.
- `nnCalcMatrixPaletteMatrixList` 80070BF0: palette[i] = base x world x inverse bind (no inverse bind with flag 8).
- Racer draw tasks: 1P 8180F738 (racer in r25): TRS list call 8180FAA0, palette 8180FB94, view multiply 8180FE58,
  draws 8180FE9C / 8180FEB4. Split screen 8180ED78 (racer in r28): 8180F1F4, draws 8180F60C / 8180F624.
- The draw is queued: the matrix cache (func 800526D8) loads palette entries later with GXLoadPosMtxImm 80034320,
  the inverse-transpose (built at 801D2D80) with GXLoadNrmMtxImm 80034370 / GXLoadTexMtxImm 800343F4. The GPU
  parses the FIFO on its own thread, so a swap must happen in the write-gather pipe on the game thread.
- Sonic's race model: 71 nodes, 36 palette entries. 0 root, 1-2 gear (board = palette 0), 3 body root (y = board
  deck), 4 pelvis, 6-7 spine, 8 chest, 9 head (10-29 head / quills), 30 / 40 clavicles, 31-33 / 41-43 arm, 34-39 /
  44-49 fingers, 50-59 back quills, 60 / 65 hip, 61 / 66 knee, 62 / 67 ankle, 63 / 68 forefoot, 64 / 69 toe tip. Bones
  point along local +X. Model space: +Y up, +Z forward.
- Racer fields read: +0xAAC speed (x216 = km/h), +0xA28 bit 0x400 boosting, +0x1034 state, +0x764 animation id,
  +0xBA character, +0xBB gear. Step counter 8021BB64.

## How the override works [confirmed, PC]

Bug fixed 2026-12-03 [confirmed, PC capture]: the override was meant to end when the racer's draw task returns,
but `rr_anim_draw_end` was empty, so it stayed armed until his next draw. The palette buffer is shared: everything
drawn later (floors, sky, gimmicks, other racers) loaded Sonic's bones (wrong places, jiggling, blue sky, extra
limbs). RAMHASH stayed equal (guest RAM untouched), so only an on/off picture comparison catches this: always
compare a frame at the same step (`SR_DETCLOCK=1`) with the feature off.

1. At the racer's TRS call and draw (patches.txt, rr-anim section) `rr_anim.c` reads the nodes, the game's pose and
   the game's matrices, rebuilds them exactly (self-test `SR_RRANIM_CHECK=1`: difference 0.00000), lets the pose
   sources rewrite the pose (`rr_pose.c` test edits, `rr_run.c` the run), and builds our palette on the host.
2. At each SDK matrix load whose source is that racer's palette entry, the next XF load in the write-gather pipe is
   rewritten with ours (normal and texture matrices: our inverse-transpose). Guest RAM is never written.
3. Guest RAM keeps the game's bytes: the GX FIFO is in guest RAM (and in the online checksum), so gx_fifo.c writes
   the game's original words to RAM and sends ours only to the GP. RAMHASH with `SR_DETCLOCK=1`: override + camera
   on vs off = 0 of 8800 steps differ [confirmed, PC].
4. Result 2026-12-03: every matrix of the drawn racer replaced (e.g. 33346 replaced, 0 missed in a report window).
   Earlier attempts that swapped at GPU parse time caught under 1 % (the parse runs later on the GP thread).

5. The body is skinned by the CPU (found 2026-12-04): most of Sonic (torso, arms, legs, main shoes) is bent into
   shape by `f_8004EBCC` (hle.txt `rr_skin`, called from the draw task at 8180FC0C, before the draw) into a bump
   arena (current pointer at r13-0x7728) and drawn with one plain matrix, so step 2 never reached it. r4 = the
   object, r5 = a model-space palette (world x inverse bind; world alone for flag-8 nodes), 0x6C0 before the
   matrix list. `hle_rr_skin` builds our pose there (before the skinning, so not a frame late), skins once with our
   palette, copies the arena bytes it wrote to a host buffer (a `SkinWin`), puts every input back (palette, arena
   bytes, 8 KB of stack below r1, the arena pointer, the registers) and lets the game skin again: guest RAM ends
   byte-identical. `gx_render.c` reads positions / normals from our copy for array bases inside that range, only
   for commands between the skinning and the end of that racer's draw task (`rr_anim_skin_map`, stream positions
   like the matrix Windows; one pointer test per attribute otherwise).

6. Ground gaits in `rr_run.c` share a stride phase. At a standstill the phase stops. Up to 115 km/h the arms
   counter-swing more and cadence builds gradually. From 110 to 165 km/h the legs reach farther, the heels
   recover higher and the torso leans into the sprint. The game's boost bit pulls the arms in, lowers the
   hips and quickens the stride. Both transitions ease over game steps, including when boost ends mid-stride.
   For a side-view comparison in Metal City, use `SR_CAMERA=on` and hold the right stick during the race. The scripted input supports `CX=95` and `CX=0` for the hold and release.
   Use the same inputs and camera for both runs. Check the shoes, gloves and torso together in successive frames.

7. The skin copy and indexed matrix loads use positions in the GP command stream. `gp_submit` counts each byte
   that the GP receives, including host HUD markers. Display-list recording goes only to RAM. Counting those
   writes or overlooking the markers shifts the draw boundaries and lets a skinned mesh keep its riding pose.

8. The two-bone leg solve ends at the ankle. The next joint is low and forward inside the shoe, and the terminal
   node is at the toe. Treating the forefoot as the ankle folded the shoe when the knee bent. Grounded poses
   turn the whole shoe toward the track and lift the heel for toe-off. The foot follows the shin in the air.

## Test variables (PC; see also docs/notes/debug-variables.md)

`SR_RRANIM=1` turns it on (racer 0 only for now). `SR_RRRUN=0` keeps the game's pose (only test edits);
`SR_RRRUN_SPEED=<km/h>` fixed speed; `SR_RRRUN_YAW=<deg>` turns the model for side views; `SR_RRRUN_LOG=1`;
`SR_RRANIM_ROT="node:x,y,z;..."`, `SR_RRANIM_HIDE="a,b"`; `SR_RRANIM_STATS=1` counters; `SR_RRANIM_CHECK=1`
self-test; `SR_RRANIM_DUMP=1` node list (local only, never committed).

The revised PC run uses the side silhouette of the supplied running rig as a visual reference: hips behind the shoulders, hands trailing near shoulder height, a long forward reach and a high rear heel. Playback and transitions are procedural. The right stick orbits the native race camera, then eases back on release.

Proportions retuned 2026-12-04 (Claude) from a private, local measurement study of high-speed running animations
(numbers only; no reference data is in this repository): run / sprint / boost torso lean about 40 / 50 / 70
degrees; hips lower with speed (boost deep in the knees); sprint arms locked straight, back and out at shoulder
height with almost no swing, boost hands a little above the shoulders; a bouncy run that flattens in the sprint;
chest counter-turn strong only in the ordinary run; the foot path keeps the trailing leg long and high behind and
tucks the heel only while the knee drives through; the reach pulls back into the strike.

### Standing and the arms-back transition (2026-12-04, user play-test feedback)

- Standing: hips at 0.993 of the straight leg (knee ~13 deg, reference idle ~1 deg), whole-body lean 4 deg (reference
  3.7), hands 18 deg behind with soft elbows. The knee's bend direction while standing comes from Sonic's own bind
  pose (over the toes, a little out); the running IK pole (straight ahead) blends in with the stride amount. Before,
  the running pole and a 2.5 % crouch gave ~25 deg bent knees pointing straight ahead (the "twisted knees").
- Arms back: the old blend mixed two direction vectors; a forward-swung arm and the arms-back pose point almost
  opposite ways, so the mix passed near zero and flipped (the flailing at ~120 km/h). Now each arm segment is blended
  by sweep angle (down = 0, behind > 0) and spread, so the arm travels down past the hip and behind; the upper arm
  leads, the elbow straightens after it, and the pumping swing dies down first (`arm_fade`). Arms back is a latch:
  on above `spd_armsback_on` (122 km/h), off below `spd_armsback_off` (106), each change one steady
  `arm_blend_time` (0.45 s) move; the sprint legs follow a speed with a +-`spd_hyst` (6 km/h) backlash.
- Test sweep: `SR_RRRUN_SPEEDS` / `SR_RRRUN_YAWS` (keyframes on presented frames) in one scripted race run.
- Player Entry: with the shoes confirmed, the ready-screen preview jogs at `menu_jog_kmh` (38) instead of
  the gear type's skating motion (`rr_anim_menu`, hook 819413CC in f_81941020: the preview's node matrices are
  rewritten after its motion; render only, never online). `menu_fit` (rr_run.c, 2026-12-05) turns the whole pose so
  the line between the shoulders matches the game's preview (he faces the viewer like the stock racer and sways with
  it), lifts him so the lower ankle is at the game's ankle height (standing where the stock racer stands on his board)
  and puts the hips over the game's hips. `SR_RRRUN_MENULOG=1` logs the turn.
- Race intro and start (2026-12-05, user feedback round 3): in the intro scene (not the race scene: the race scene
  opens on animation 86) the Shoes play the game's own intro motion with the gear hidden (`native_skate_pose`). In the
  race scene, while the countdown runs, the start stance is a sprinter's crouch: `start_lean` (82 extra degrees),
  `start_hips` (0.14 lower), `start_front` / `start_back` (feet 0.27 ahead / 0.92 behind the hips, leg lengths), both
  hands planted on the ground by two-bone IK (`start_hands`, `start_hands_out`), knees pointed forward, head up.
  `SR_RRRUN_MENUREADY=1` shows the stance in Player Entry (with `SR_RRRUN_YAW` for other sides); `SR_RRRUN_LOG=2`
  logs scene, stance weight and lean every 30 steps.
- Head seam (fixed 2026-12-05): the meshes the game skins on the CPU (the back quills, multi-bone) are drawn with the
  model's own matrix, which equals the root node's game matrix. The rigid-part matcher (`rr_anim_draw`, list `rg`)
  took that load for the root and moved those meshes a second time by our body offset: the quills split from the
  face. Loads whose game matrix also belongs to an unchanged node, or is the model matrix X, keep the game's matrix.
  Found with `SR_RRANIM_HIDE=<node>` (subtree drawn at zero size) and `SR_RRANIM_GAMENODES=a-b[:tqs]` (those nodes
  take the game's local values): the seam went away only with the game's translations on nodes 3-5.

## Phases

The ground path holds sole height through the first 22% of the ordinary leg cycle. After push-off the heel stays
high while the knee comes through. Boost eases toe-off earlier in the same cycle. Both legs and the pelvis sample
the same timing curve, and the opposing legs remain half a cycle apart. For a normal-speed side comparison,
capture every second presented frame and play those samples at 30 fps.

R0 hook research [done], R1 skeleton map [done for Sonic], P1 arms-back run and P2 sprint + boost run [implemented on PC],
P3 editor + format (Track G3-G6), P4 gear registration (Track E), P5 hold-to-boost + Boost Energy HUD, P6 all other
states on foot, P7 boost presentation, P8 Blender (optional), P9 menus / icon, P10 balance, P11 editions (Track B
capability), P12 multiplayer (gear rules synced as content; animation files cosmetic).

## Open

- Card name (2026-12-05, PC tested): the last "s" came from Access's final letter, which touches its cell's edge, so it
  was cut; the name now uses Access's first "s" twice and is squeezed to 84 of the 94 columns by dropping repeated
  columns inside letters first (never the word gap), centred like the stock names (`build_name4`, shoes_gear.c).

- Review the ground gaits in the offline playtest, especially foot contact and the hand position at boost speed.
- Camera presets (render only, user question 2026-12-03 "graphics piled on top of each other"): 2D items the game
  places from its own camera (the "COM" name tags, other screen-space markers) stay where the game's camera would
  put them, and right-stick look can see inside walls and pipes; the game still culls for its own
  camera. Fine for animation work, not for a release: tags would need moving to our camera (or hiding) and far
  presets a wider cull.
- Other racers, split screen, reflections / shadows: the hooks cover them, not yet checked by eye.
- Air (implemented 2026-12-03, user: "air tricks like Generations / Colors when running off a ramp"): in states
  6-13 an air layer is blended over the run (in about 5 steps, out in about 5): a spring launch (arms up, legs
  together), then the ready-to-land pose (arms back, one leg reaching). In a trick jump (states 8-13) each start of
  the game's trick animation 73 (with the take-off, then again per trick input; PC log 2026-12-03: 73 at take-off
  for ~90 steps, 11, 73 again, 13 "about to land", state 15 landing, ~145 steps in all) starts one original trick,
  0.55 s each with a 0.1 s hold, and a 73 still playing chains another; 13 cancels the queue. Tricks in turn: tucked
  front flip, corkscrew, tornado spin (arm up, figure-four leg), back flip with split legs, reverse corkscrew. The
  game turns the racer itself in a trick jump (flips / spins, the "F-F: n°" HUD counter), so our tricks only shape
  the body (`SR_RRRUN_SPIN=1` adds our own turn for tests). Next: pick the pose from the game's turn axis. Grind rails and automatic trails now use the native skate pose on the Shoes. Flight and state 23 (an 80-step stumble) on foot remain open.

## Tuning, movement and race start (Claude, 2026-12-04)

- **Everyone can tune it.** Every pose and movement number in `rr_run.c` is a named value (table `g_tune`):
  F1 > Animation shows them as sliders grouped by body part (live), Save writes `saves/running-shoes.ini`, and an
  edit to that file in a text editor is picked up while the game runs (checked about twice a second). Missing
  lines or a missing file mean the defaults; out-of-range values are clamped. Only active with `SR_RRANIM=1`.
  This is the first step towards the Animation Studio (Track G): the same names can become keyframe channels.
- **Gaits.** Standing (hands by the sides, legs straight and level, a slow breath), walking swing, running with
  pumping arms (elbow bent in front, straight behind), then the arms-back pose (or boost).
- **Race start** [likely, PC log]: state 1 animation 66 = standing at the line through the countdown (4..0, START
  near step 305) until the player pushes off; 67 = the on-foot start run; 68 = the jump onto the gear; 70 = on the
  gear. The race scene opens on animation 86 (the intro scene on 0), used to tell them apart. Ready stance (lean,
  low hips, one leg back on its toes, one arm forward) from `ready_step`; leaving it into animation 67 is a
  blast-off (arms back, extra lean for `launch_time` seconds).
- **Movement (changes game memory, offline only):** `rr_move_step` (called from `lv_racer_update`, once per racer
  per game step): player 1's Sonic on the ground (state 5), not boosting, not in an online room: the speed
  (+0xAAC) is capped at a target that follows the stick (+0x19 up = run; sideways keeps the pace; let go = coast to
  a stop; pulled back = brake in manual mode). Auto Accelerate uses L or R to brake. Controller struct:
  +0x18 stick x and +0x19 stick y, signed 8-bit, positive y is up. Held bits at +0x8 are 0x0200 for L and
  0x0400 for R [confirmed, PC samples].
  `SR_RRMOVE=0` or `move_on = 0` turns it off; it needs `SR_RRANIM=1`.
- **The board's trail** (the glowing streak behind the feet) is still drawn. Debug aids added to gx_render.c:
  with `SR_HUDTASK=1`, `SR_TASKDRAW=1` logs draws per guest task and `SR_TASKHIDE=<hex,...>` leaves tasks out.
  Hiding the six race-only tasks (818AD598, 818CE120, 81898E6C, 818AED18, 8188043C, 8189ADD8) did not remove it,
  so it comes from an always-on task. **Found 2026-12-04:** it is the gear's exhaust trail (gear record +0xC8, count
  at +0x81); see sonics-shoes-roadmap.md "Trail".
## Blender-authored start pose

The Shoes start uses the compiled one-keyframe subset of the proposed `.rrmot` format. The Shoes'
confirmed-card and countdown states select it in `rr_run.c`, where a future `.rrprofile` can bind
the same clip. Players use the compiled data and their own game's skinning. Blender and Python
run on the author's machine.

`tools/blender_rrmot.py <inspection.json> "<blend file name>" <unpacked PS00> <output.h>` accepts
an evaluated Blender rig inspection and a local unpacked Ninja Next model. It checks the node IDs,
parent links, converted bind positions and TRS representability. It writes a skeleton signature,
authored joint-local corrections expressed in model axes, and a separate visual root translation.
It does not write the mesh, bind skeleton, textures or original motion data. Unchanged tracks use
the model's own bind pose. Inputs, captures and numerical fixtures stay private.

The converter uses `(x, z, -y)` to map Blender coordinates to game model coordinates. Each track
conjugates the authored local change by its converted Blender rest basis. The runtime applies the
correction to the native joint bind and resolves the result relative to its native parent. `Joint 30`
keeps its authored local translation. The root offset remains -0.0172739215 model units along game Y.
Compatible native node flags and inverse binds are required. PS00M on USA rev 0 has the same 71
parent links and different inverse binds, so the authored clip declines it.

The card's scale, lift and -74 degree orbit are presentation transforms. The countdown runs through
the standard race skinning path. Only the display pose blends. The director's phase starts an
18-step ease-in, holds the keyframe, and starts a 14-step ease-out at GO. The feature keeps its
offline-only Shoes policy. `SR_RRRUN_LOG=2` logs blend boundaries. Right-stick look uses the same race director phase to leave the stage flyby alone.

## Supplied boost auras

Windows loads `sonic-shoes-boost-aura.glb` for the Shoes and `super-boost-aura.glb` for both Super riders.
The renderer gives the two layers independent opacity and uses counter-travelling waves to deform the shell and
shift its texture coordinates. The two local files remain optional.

## Native Super Shadow flight

Super Sonic's Chaos Emerald flight chooses animation ID 34 at the three native
animation-queue hooks. USA rev 0 maps it to motion-table slot 114 and PPO
archive entry 27. The original sampler advances the clip by half a source frame
per 60 Hz game step. The archive stores a 0–40 frame loop at 30 fps.

`rr_flight_source.c` reads the motion and source skeleton from the effective
disc. It validates the archive, resolves Ninja Next offsets, and samples with
the original evaluator. It restores its scratch guest memory and keeps only the
evaluated TRS in a host cache. Super Shadow shares the flight-state predicate
and uses model-space rotational deltas and parent-space translation deltas
relative to the native binds. The 71-node hierarchies match, while 34 of the
inverse binds differ. The target retains its own model and bind proportions.

The Shadow blend is render-only and uses ten game steps against its existing
native pose at entry and exit. This preserves the gameplay animation state,
ring handling, boost and transformation. Unsupported rigs or source data retain
their earlier flight fallback. The native Super Sonic queue is unchanged.

## Private Shoes Player Entry loop

The confirmed PS00 Shoes card can load a local sampled rrmot and a separate
orthographic rrprofile from the working directory. The display evaluates one
sample per VI tick, with an independent loop clock per card. The exporter
reads the saved Blender Action, restores native model-space joint matrices,
and converts the presentation and camera into card-local coordinates. The
card projection is applied only to the tagged menu draw. The race animation
and the base game's countdown path use their own data.

Export with Blender's background Python and the local unpacked PS00 skeleton.
Keep both output files and any Blender projects private. The loader validates
PS00's native signature, node count, sample rate and complete file lengths.
If the files or signature are unavailable, the earlier menu behavior remains.
The game needs only the two exported files. No Blender or Python runtime is required.
