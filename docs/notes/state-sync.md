# State sync online: a prototype and its numbers (2026-12-21)

Research, nothing shipped, off by default. Branch `claude/state-sync` (from `claude/rollback-feasibility` a36b78af).
User decision (2026-12-21): online play where a press acts at once is wanted, "even if it means reworking Online
mode from the ground up". This note is the first step: a working test version on PC, what it measured, and what a
real version still needs. Background: `rollback-feasibility.md` (rollback cannot hide a long line; a Switch cannot
roll back at all).

## The idea

Lockstep (today, docs/ONLINE.md): every machine runs the same frames from the same controllers, so a press is felt
only after the delay the slowest line needs, and the whole room runs at the pace of the slowest device.

State sync: every machine plays its own game. Its player's controller reaches the game in the same frame. What the
others see of that racer is the racer's state, sent many times a second. The games are no longer identical: each
player sees the other racers a little in the past. A slow line makes the *others* look late, never your own presses.

## What the prototype does (`SR_SS=1`, runtime/src/statesync.inc, part of netplay.c)

- Lobby, vote, Player Entry and the stage load stay on lockstep, unchanged. When a race runs (the racers are on the start line, `race_live` in netplay.c, no
  menu, 30 frames in a row; until 2026-12-25 it waited for race phase 0xE, which half the tracks never show; read from game memory that lockstep kept equal) every machine switches at the same
  session frame. The racer records (8 x 0x1080 bytes at 81A0D740) at that frame are equal everywhere: the baseline.
- Ownership: a machine owns its seat's racer; the host owns the racers no seat drives (CPU racers).
- Sender: the words of an owned racer that changed lately, plus everything that ever differed from the baseline in
  turns ("Data size" below; the first version sent all of it each frame), as runs in packets of at most 1000 bytes
  (the online server passes 1024), each usable alone.
  The seat's own racer every frame with its controller; CPU racers 20 times a second in turns. New message type
  `M_STATE` (13), accepted from any seat, so it uses direct links where they exist.
- Receiver: the runs land in a copy of the racer. At each frame end the copy is written over the live racer word by
  word, except (a) addresses only one machine has (the rule is in "A crash that fix uncovered" below), (b) the
  ranges the drawing code and loader keep per device (the list in seats.c), byte by byte.
  Between packets the receiving game steps that racer itself with the sender's last controller: the game's own
  physics and animation fill the gaps.
- No field knowledge: the code never names what a racer field is (only +0x1E4, the position, for the measurements
  and the prediction). A modified game with other racer fields sends other bytes; nothing to configure.
- Race clocks: a guest reaches the switch frame later than its host (by about the network delay), so one side would
  see the other far in the past and be seen almost live. Each machine estimates the others' race clocks (newest race
  frame received + time since + half the measured round trip) and, when behind by 2 frames, runs at the frame
  clock's catch-up pace until level; nobody slows down (`SR_SS_CLOCK=0` = off).
- `SR_SS_EXTRAP=1`: the received position is moved on by the racer's last movement x the packet's age.
- Test switches: `SR_SS_SHOT=<race frames>` pictures, `SR_SS_LOG=<n>` summary period, `SR_SS_SKIP=<from>-<to>,...` /
  `SR_SS_ONLY=...` (hex offsets: more local ranges / only these ranges).

## How it was measured

`tools/test_state_sync.py`: a local online server (server/relay), one delay proxy per seat (tools/netem_proxy.py,
one-way delay of each seat's line), two PC copies driving themselves through the in-game Online flow
(`SR_AUTO_ONLINE=host|join`, `SR_AUTO_DRIVE=1`: both players steer like a person, the same sequence every run),
Metal City, 8 racers (2 players + 6 CPU racers owned by the host), Sonic and Shadow as the auto flow picks them.
Each machine logs every racer's position every 30 race frames (`[sspos]`); the owner's machine is the truth, and the
distance on the other machine at the same race frame, also expressed in frames of that racer's travel, is what a
player sees wrong. Pictures: the host's camera on the guest's racer (`SR_CAMTARGET=2`) against the guest's own view
at the same race frame. Runs one after another (several rooms at once on one PC stalled in the existing connect
step, and six copies dropped to 45 fps). Races of 3,100-3,600 race frames = the first 35-45 s after the start.

## Results [confirmed on PC, two players, the first 45 s of a race]

| line, one way (ping) | lockstep: input delay | state sync: input delay | others' racers seen | position off, plain | with `SR_SS_EXTRAP` |
|---|---|---|---|---|---|
| same PC (0 ms) | 4-7 frames | 0 | 0.9-1.9 frames old | 0.5 units (1.7 frames of travel) | - |
| 150 ms (317 ms) | 21 frames | 0 | 10.1 frames old, both sides | 3.5-4.0 units (9.4-9.7 frames) | mean 0.6-0.9, median 0.2 units (1.9-2.3 frames) |
| 500 ms + 20 ms jitter + 2% loss (1001 ms) | 60 frames | 0 | 33 frames old, both sides | not run | mean 7.8-8.3, median 3.7-6.0, p95 30 units (22-24 frames) |

- **Input delay is gone**: 21 frames (0.35 s) at a 317 ms ping and 60 frames (1 s) at a 1 s ping under lockstep (the
  lobby's automatic value, same lines), 0 with state sync. The room no longer waits for anyone.
- **What it costs**: the other racers are shown as old as the line is long. Linear prediction hides most of it at
  317 ms (the median error falls from ~10 frames of travel to under 1); at a 1 s ping it does not (half a second of
  straight-line guessing: p95 30 units off, visible jumps on corners). A 1 s ping stays a bad race, but the player
  keeps full control of their own racer, which lockstep cannot give.
- **Stable**: 14 races on state sync, every one ran to its end: no crash, no session end. The two players' laps were
  equal on both machines in every sample; a CPU racer's lap differed in 8 of ~2,900 samples on the delayed lines
  (the sample in which it crossed the line, seen a few frames late on the other machine). The
  pictures match: the same place on the track, the same race time, the other racer drawn with its model, pose and
  2P tag (0 ms: 4 of 4 pairs; 150 ms: 2 of 2 pairs with the racer on the track; when the guest fell off the course
  both sides showed it gone). Without the clock step the ages were 16.6 and 3.7 frames at 150 ms; with it 10.1 / 10.1.
- **Packet loss** needs no resend: 2% loss + jitter only dropped ~150 older packets per 300 frames; every packet
  carries everything.
- **Data**: a racer's bytes that ever differed from the baseline grow to ~1,300 (of 4,224) within 40 s; ~200-280
  change per frame. The prototype sends all 1,300 each frame: 2.0 KB a frame = 123 KB/s per player towards each
  other machine, and 6 KB a frame for a host with six CPU racers. Far too much for release; see below.
- **Addresses**: the words left alone were +0x6B8, +0x6E4, +0x710 (the same table a few entries apart; most of the
  cases), +0xF40 (the attack table entry, an address in the game's own data), and once or twice +0x188, +0x194,
  +0x61C, +0xDA4. The racers still animated correctly in the pictures. Addresses into the game's own code and data
  are the same on every machine and should be taken (+0xF40 matters for attacks); the prototype cannot tell them
  from heap addresses yet.
- **Not the same on both screens**: the ground effect around a racer (sparks on grass) showed only on its owner's
  machine in the pictures [likely: effects are tasks outside the racer record].

## Hits between players (boost attacks), added 2026-12-21

How the game does it: a racer's step (fn 81815C2C) runs its collision pass (the call at 81816280); when the racer
touches another racer that is attacking, that pass calls the attack routine 81896E54(attacker, victim, kind) once.
The routine does both sides: the attacker's reward or stop, and the victim's knock (state 22), air loss and speed.

**Before (hit messages off, `SR_SS_HITS=0`)** [confirmed, scripted attack]: the hit is lost. On the attacker's
screen the other racer is knocked for one frame, then its owner's next packet puts it back; the victim's own game
never notices, and the attacker keeps its reward.

**Now**: the attacker's machine decides.
- Its own racer hits a racer owned elsewhere: the game's routine runs there as usual, so the attacker's side
  happens and the victim's copy reacts at once on that screen. A message `M_HIT` (attacker, victim, kind) goes to the
  victim's owner every frame until `M_HITACK` comes back.
- The victim's owner runs the same game routine on its own racer, right after that racer's collision pass
  (patches.txt 81816298: the place the game's own hits happen; from the fuel step earlier in the function the knock
  did not last). So the victim is really hit, one network trip later, by the game's own code.
- A machine that sees a hit from a racer it does not own does not run it (patches.txt 8188B13C skips the call):
  the attacker's owner decides, so the two games cannot disagree. Hits between two racers of other machines are
  not run either; they arrive as state.
- After a hit the attacker's machine leaves the victim's copy alone until the owner's packets are from after the
  hit (the confirmation carries that race frame; 90 frames at most), and ignores repeats of the pair for 2 s.

Results [confirmed, PC, two players on the Running Gear with its files, Metal City]:

| line, one way | attacker's screen shows the hit | victim's own game takes the hit | confirmed back |
|---|---|---|---|
| same PC | same frame | 2-4 frames later | after 3-5 frames |
| 150 ms | same frame | 11 frames later | after 20-21 frames |

At 150 ms with the per-byte fix: the victim's own knock ran from race frame 1082 to 1133 (51 frames); on the
attacker's screen the copy was knocked from 1071 to 1142, one continuous knock that starts with the hit and ends one
line delay after the real one.

- Scripted attack (`SR_SS_TEST_ATTACK`: the attacker is put behind the other player, boosts, and the game's
  routine is called for the pair), Shadow's Shoes on Sonic's Shoes: the victim's own game shows the same result as
  the attacker's copy predicted (state 5 -> 22, air -30,000 twice, speed set to the attacker's).
- A hit found by the game's own collision code, no script: at the start (race frame 997) Sonic's Shoes dash hit
  Shadow. The host decided, the guest's game saw the same touch and did not run it, took the host's message 2
  frames later and knocked its own racer (state 5 -> 22, 40 frames). A hit between two CPU racers was seen and left
  to the host on the guest.
- Soap Shoes Sonic (seat 1) boosting right behind Shadow: the game's own code found the attack on the boost's
  first frame. With the first five hit messages and the first five confirmations thrown away on purpose
  (`SR_SS_TEST_DROP=5`) the sixth message got through: Shadow was knocked in his own game 6 frames after the hit
  (state 22 for 51 frames, speed 200 -> 30 km/h, air -30,000), and on Sonic's screen the copy was knocked from the
  frame of the hit until one frame after the owner's knock ended: one continuous knock, no snap back.
- When the game itself counts a boost as an attack depends on more than nearness: Shadow's Shoes boosting straight
  through Sonic did not attack (3 tries), Sonic boosting behind Shadow did. That is the game's rule, unchanged; the
  scripted test also calls the routine directly, so the message path is tested either way (the routine called that
  way gives a one-frame knock and takes the air twice, the same on both machines).

Not done for hits: the victim's machine applies a reported hit without checking its own racer's state (already
knocked, finished, invincible); attack types other than the boost attack (items, turbulence, bumps) have no
messages; three or more seats untested; the knock's sound and effects on the attacker's screen come from the
copy's own reaction and may play slightly differently from the owner's.

## The Running Gear's custom models and animations (user, 2026-12-21: tests must load them)

The first measurements above ran the Shoes gear (the self-driving flow's default: seat 1 Sonic's Shoes, others
Shadow's Shoes) but in bare test folders, so the custom models, skate / drift animations, jets and effects were
never loaded. `tools/test_state_sync.py` now hard-links them into every seat's folder (`--assets`, default
`build/net/assets`; the log must say "animation sidecar loaded"), and `--pick <seat>:<SR_AUTO_PICK>` sets a seat's
racer (e.g. `1:0,-1,soap` = Sonic's Soap Shoes).

With the files loaded [confirmed, PC]: the other player's racer is drawn with its custom model and pose on both
screens (Sonic running, Shadow skating with jets, tricks), and the position numbers are unchanged (150 ms with
prediction: mean 0.7 units = 1.4 frames of travel; a racer's record now differs in ~1,500 bytes).
**Not a bug, a test-camera effect (corrected 2026-12-21)**: in many pictures of the host's screen the other
player's Shadow was not drawn, only its "2P" tag, while the owner's screen showed it; first reported here as an open
bug of the custom models. It is the game's own rule: the multiplayer scene draws another racer as a full model only
near the view's own racer (distance / section cut, eight-players.md "Followed racer drawn as a marker"), and the
test points the host's camera at the other racer with `SR_CAMTARGET`, which does not move that rule. Evidence
[confirmed]: the model draw ran 120 times a second with a sound pose the whole time (probe in rr_anim.c, removed);
with the two players' racers 126-848 units apart it was missing in 8 of 8 pictures, at 23-115 apart in 2 of 16;
and **in lockstep, same camera, it was missing in 6 of 8 pictures too**. It also happened once without the files.
Whenever the racers were near each other the custom model was drawn with the right pose on both screens. The test
script now prints how far apart the two racers are at each picture and says when to expect a marker.

**A copy bug found on the way, fixed**: ranges kept local were skipped in whole 4-byte words, so the movement state
(+0x1034, next to the lighting byte +0x1036) and the CPU flag (+0xBC, next to the animation bank +0xBE) were never
taken from packets; a copy's state came only from the local game stepping it with the owner's controller. Now a
word with both kinds of bytes is copied byte by byte. All numbers in "Results" above were measured before this fix;
after it, same PC: position off by 0.3-0.4 units (1.0 frame of travel), was 0.5 (1.7).

**A crash that fix uncovered, fixed (addresses)**: with the state taken, the guest crashed once (race frame ~1860,
the first crash in ~45 races): a CPU racer was in a stick-spin section on the host, its state arrived, but the
section's address (+0x61C) was "left alone" like every address, so the state's routine (fn 818A33F8, reached from
the state table in fn 8189F498) followed an address the copy did not have [confirmed: crash stack]. A state and the
addresses it uses must arrive together or not at all. Rule now (statesync.inc `ss_addr_kind`):
- Another racer, or the REL's code and data (81800000-819FF380: tables, routines): taken as they are. (For one
  commit every address from 81800000 up was taken, the REL's bss with it; that was wrong, bss holds live objects.)
- Any other address: taken when the memory it points at (with the 16 bytes before it, an allocation's header) is
  unchanged since the switch on the owner's machine and on ours. Game memory was identical at the switch, and each
  machine keeps a copy of it from that frame (28 MiB), so "unchanged on both" means the same bytes on both: something
  loaded before the race (the stage's sections and rails, animation data), not something made since. The owner
  sends the list of its address words that fail the test in every packet; the receiver tests its own side.
- While the owner's racer holds an address that cannot be taken and ours holds none there, only its place and
  heading are taken and the game here keeps stepping it (the log says so; "racer-frames place only" in the summary).
After it: 5 full races (4,200 race frames each; three at 0 ms, two at 150 ms, one with Super Shadow) and 3 attack
runs, no crash. Address words left alone per 300 frames: 0-14 on the host, 0-60 on the guest (mostly two animation
words per CPU racer that point into different memory on the two machines). The place-only fallback was needed in
one race, for one CPU racer on the guest, 36 racer-frames (+0x898 held an address only the host had).
A knock's hold also ended one frame early (the packet of the frame the hit ran in was made before the hit): the
copy flickered out of the knock for a frame; fixed (the hold now waits for a later frame).
The Shoes' own state outside game memory (start charge, Soap switch, skate clocks: shoes_gear.c, rr_anim.c,
rr_run.c) is still not sent; rr_anim builds its pose render-only from what the game computed for that racer.

## Between racers, and the track's pickups (2026-12-22)

Asked for as "bumps and items". **Correction (user, the same day):** the first version of this section said the game
has no bumps between racers. It has; the user bumps racers all the time. The "soft push" in the code is the bump,
read the wrong way round (it moves the OTHER racer, not the one whose pass runs) and left untested. "Bumps" below
is the section written after that.

What the game has, read from the racer's collision pass (fn 81888D3C, racer r21: a switch on the kind of each
object it touches, the object's task +0x16):

| what | in the game | in state sync |
|---|---|---|
| two racers touch (kind 0) | three things: the attack test (-> the attack routine); a racer with flag +0xBB0 bit 8 knocks one without it (state 22, block at 8188920C); **the bump**: the stronger of the two pushes the other | attack: messages, the attacker's machine decides (above). Bump: messages, the pusher's machine decides ("Bumps" below). The knock: each machine applies it to its own racer from what it sees; not changed, not seen in any test race [untested] |
| another racer's object (kind 2020, owner's player number at work +0x5E) | puts the racer into state 23 | the same: the racer it happens to decides [untested] |
| item box (kind 2010), ring (kind 2100) | the object's own task sees a racer touch it and goes to "taken" (hidden, back later); the racer's pass, separately, gives it the item or the ring | **changed, below** |
| dash panels, ramps, stage objects | act on the racer that touches them | each machine for its own racers; moving stage objects are each machine's own [not looked at] |

### Bumps

In the pass of racer A, for a racer B it touches (neither knocked, A not boosting), the game works out a strength
for both (speed, weight, how far the other is off A's own heading) and, when A is the stronger, pushes B: fn
8188D8DC(B +0x5B8, a direction in B's own frame, two numbers), fn 8188D838(B, 0x10, 0) unless A's flag +0xBA8 bit
0x100 is set, and the bump sound. A contact is worked out on single frames, a few in a row at most, not for as
long as the two overlap.

What went wrong [confirmed, PC, the scripted bump `SR_SS_TEST_BUMP`]: the push lands on the OTHER racer, which on
the pusher's machine is a copy, so it was gone with the next packet. And the two machines do not agree who is the
stronger: at 0 ms, on the host's screen the host's racer was (478 against 334, race frame 1313), on the guest's
screen the guest's (503 against 295, race frame 1304). Each pushed the other's copy, both pushes were thrown away:
nobody was bumped.

Now the pusher's machine decides, as for attacks (`ss_bump`, patch at 8188957C): a push by our racer on a racer
owned elsewhere also goes to that racer's owner (`M_BUMP`, 18: direction and the routine's numbers; sent three
frames in a row, taken once), which runs the same three game functions on its own racer from that racer's step
(`ss_bump_tick`). A push by a racer owned elsewhere on ours is not worked out here. When both machines see their
own racer as the stronger, both racers are pushed. Nothing is held: the pusher sees the other give way when its
record comes back, one round trip later. `SR_SS_BUMPS=0`: off, as before.
Measured with the scripted bump at 150 ms [confirmed, PC]: before (one run), the host's racer pushed the
guest's on 3 frames and the guest's machine saw none of them; now (two runs) 4 of 4 and 3 of 3 pushes on the host's
screen were told and each ran on the guest's own racer 12-13 frames later (the game's function left the push 1.0 sideways in the racer's
+0x5B8). Two 80 s races of the self-driving players had no bump between racers of different machines at all, so
there is no count from a plain race. After it: two races with finishes and returns (same final
places, 4,178 checksums equal), the pickup counts (8 of 8 boxes, 65 of 65 rings), the attack test, and lockstep alone
with the new patch (7,796 checksums equal) [confirmed]. Not looked at: how it looks and feels (no moving pictures; nobody has
played it), pushes into walls or off the track, three and more racers in one pile.

### Item boxes and rings

Left alone, a copy takes them on the other machine at the place that machine has it.
Measured (`SR_SS_EVLOG=1`: both machines log every pickup, the test matches them), 150 ms, 80 s of Metal City:

| | boxes the host's racers took | the other machine | rings they took | the other machine |
|---|---|---|---|---|
| before | 4 | saw 0 of them, and 2 others that nobody took | 75 | saw 61, missed 14, and 5 that nobody took |
| now | 6 | 6, on average 13 frames later, none wrong | 77 (+3 of the guest's) | 77 (+3), none missed, none wrong |

A box nobody took was gone for 3 s on one screen, and a box that was taken stayed on the other for a second
player. Now the owner decides here too:
- a racer owned elsewhere takes nothing on this machine: not at the object's task (`ss_pick_gate`, item box task
  fn 8188043C at 818805C4, ring task fn 81848604 at 818488CC), not at the racer's side (`ss_pick_copy`);
- when our racer takes one, the object goes out with the racer's packets for 6 sends: a number made from its kind and
  its place on the track (from the stage's files, so the same everywhere; no addresses);
- a machine that hears of it makes that object's task run its own "taken" code (`ss_pick_force`, a jump from the
  task's entry into the game's code). The racer's rings, air and item effects are in its record, as before.
With 20% of the racer packets thrown away (`SR_SS_TEST_LOSS=20`): 7 of 7 boxes, 72 of 73 rings; the one ring was
heard of, but no ring task answered within 3 s (the game does not run the tasks of objects far from this machine's
own views [likely]); it comes back by itself like any ring.
Two players who take the same box within the network delay both get it. A copy shows no pickup effect of its own
(the game's effect code ran for it before, at the wrong moments) [not looked at on screen]. A ring that is moving
(the magnet item) has another number on each machine and is not found: it stays until it is taken there or its
owner's record makes no difference [untested]. `SR_SS_PICKUPS=0`: off, as before.

After it: three races with finishes and returns (the same final places, 4,180 checksums equal), the attack test,
and lockstep alone with the new patches (two races, 7,800 checksums equal) [confirmed].

Not looked at: turbulence (riding another racer's trail). By the same reasoning the rider's machine decides from
the trail of its copy; nothing was measured.

## Data size (2026-12-22)

The first version sent every byte of a racer that had ever changed, every frame: ~1,300 bytes in ~200 runs with
4-byte run headers, 3 packets a frame. Now (`ss_send_racer`):
- **Only what changed lately.** A word that changed in one of the last 3 sends (`SR_SS_WINDOW`), so a change
  survives two lost packets in a row; plus a part of the record in turns, so everything that ever changed is sent
  again within 60 sends (`SR_SS_REFRESH`, about a second): what a longer loss left stale is put right by itself.
  No acknowledgements, every packet still usable alone.
- **Never what the receiver ignores**: the ranges it keeps per device (lighting, animation slots) were sent and
  thrown away.
- **Whole 4-byte words.** Byte by byte, a number's top byte that never changes on the owner was never sent; a
  copy whose own stepping had changed it kept a mix of two numbers. [likely a real flaw of the first version, not
  seen as such]
- **Short run headers**: distance from the run before and length in 7-bit pieces, 2 bytes a run instead of 4.
Still no field knowledge. `SR_SS_HIST=1` logs which words change in most sends: 103 words (412 bytes) of a
player's racer in a race, in ~50 ranges all over the record.

Measured [PC, two players + 6 CPU racers, 150 ms line with 10 ms jitter and 1% loss, prediction on; race frames
1200-2400; data = what one machine sends to one other]:

| | a player's racer | the host (its racer + 6 CPU racers) | players' racers off by (mean, units) |
|---|---|---|---|
| first version (2026-12-21) | 123 KB/s, 3 packets a frame | 340-410 KB/s | 0.7 |
| short headers only (`SR_SS_DELTA=0`) | 90 KB/s, 2 packets | 258 KB/s | 1.5 / 1.9 |
| **now** | **36-37 KB/s, 1 packet** | **125 KB/s** | 0.6 / 0.6 |
| + CPU racers 10 times a second (`SR_SS_CPU_RATE=6`) | 37 KB/s | 86 KB/s | 0.8 / 0.6 |
| + players' racers 30 times a second too (`SR_SS_RATE=2`) | 21 KB/s | 69 KB/s | 0.9 / 1.0 |

The distance numbers move between runs (the self-driving players wander; 0.6 to 1.9 for the same quality), so the
lower rates are "no clear loss", not "equal": CPU racers at 10 a second were off by 1.0-1.5 units (20 a second:
0.9-1.2), p95 3.6-6.1 (1.8-3.9). Nobody has looked at moving pictures of 30 / 10 a second; the defaults stay 60 / 20.
Loss: `SR_SS_TEST_LOSS=20` throws away 20% of the racer packets a machine receives (the line's own loss also
breaks the existing lobby above 2%): two races with their finishes and returns, the final places of all 8 racers
the same on both machines, 3,579 checksums equal after the returns [confirmed]. A natural close finish showed up
in these runs (3 race frames apart, inside the delay): both first for a moment, then the same order everywhere.
The attack test and three more race-and-return cycles (60 and 30 a second) pass with the new packets.

For 8 seats: every machine needs the other 7 players' racers, 7 x 37 = ~260 KB/s to each machine at 60 a
second, ~150 KB/s at 30. The upload is one packet per racer since "Three to eight players" below (the server
copies it); the download still has to follow the room size (rate, or near racers only). Not built.

## The finish, the results and the way back to the menus (2026-12-22)

Until this step the prototype stopped at the race. Now a room races, sees its results, goes back to the menus and
races again, as often as it likes [tested on PC, two players; numbers below].

**The finish.** The game's lap routines (fn 818A06DC, and 818A021C in race kind 200; course object r3, racer r4;
called from the section-change routine fn 8189F92C) run when a racer passes the line. A pass with the lap byte
(+0x102A) already on the lap count (819D9378, low 7 bits) is the finish: place, the count of finished players
(81A16CB4) the race task waits for, flag +0xBA8 bit 0x00080000, hand-over to the CPU (+0xBC).
- With nothing built, at 0 ms both machines finished every racer anyway: the copy passes the line on the other
  machine a frame apart [confirmed, one run]. That is luck, not a rule: a copy is a little behind or ahead of the
  real racer, and a lost packet skips the pass.
- Now the owner decides, as for everything else about a racer. A pass that would finish a racer owned elsewhere is
  not run (`ss_lap_gate`, patches at the two routines' entries). When the owner's record says "finished" the same
  game routine runs here for the copy, from that racer's own step (`ss_finish_tick`), so this game counts the finish,
  shows it and ends its race too. No new message: "finished" is state, it arrives with the racer.
- Places: each machine places its own racer as it passes the line, from what it knows then. Two racers that finish
  within the network delay of each other would both take the same place. The owner sends the race frame of the
  finish with the racer (a run at "offset" 0xFFFE), and every machine applies one rule to the racers that have
  finished: earlier race frame first; same frame and same owner: that game's own order (+0xBC4, a finish score,
  higher = earlier); else the lower racer number. Same data, same rule, same places everywhere.

**Back to lockstep.** After the results every game goes back to the menus by itself (the existing
`native_end_menu` chooses Back to Menu; in state sync the load gate is off, each machine loads alone). The games
are no longer equal then. They never had to be: an in-game session starts from whatever each machine did before,
and its checksum covers the racers' main fields, the race phase, the player counts and the menu screen
(seats.c `seats_sim_hash`), not all of memory. So no memory is sent:
1. On its first menu frame after the race (screen 02) a machine stops and tells the host (`M_SSEND`, 16).
2. When every seat is there, the host names a frame number 64 above the highest any machine has reached
   (`M_SSGO`, 17; sent again to a guest that keeps asking).
3. Each machine does what a session start does (native_lobby.inc): racer records cleared, the random seed, game
   time moved on and the timers re-based, the audio interrupt phase, the load gate; and sets lockstep's counters
   so every frame before that number counts as played and confirmed. Lockstep goes on from there: vote, Player
   Entry, stage load. The next race switches to state sync again (packets carry a race number, so a late packet of
   the race before is ignored).
A machine that waits 20 s without the room ends the session as "Connection lost".

**Tests** [PC, two players + 6 CPU racers, the Running Gear with its files]. `SR_AUTO_LASTLAP=2` (new) puts every
racer on the lap count 5 s into the race, so the first pass of the line is the finish and a race lasts ~20 s
(the self-driving players are too slow to finish a real lap; lap times therefore show 00'00"00 in these runs).

| line of player 2 | races and returns in a row | finish on the other machine | wait at the meeting point | lockstep after |
|---|---|---|---|---|
| same PC | 2 | 0-4 frames later | 15-22 ms | 2,400 checksums equal |
| 150 ms, 10 ms jitter, 1% loss, prediction | 3 | 10-11 frames later | 334-358 ms | 4,199 equal |
| 500 ms, 20 ms jitter, 2% loss, prediction (Soap Shoes Sonic, Super Shadow, track vote 9) | 4 | 34-36 frames later | 1.06-1.08 s (0.1 s for the one that arrives last) | 4,800 equal |

Places were the same on both machines in every race. At 500 ms the host's CPU racers moved down a place 30 frames
after they finished, when the guest's earlier finish arrived: the rule at work.
Lockstep alone with the new patches in place (`--ss 0`, same switch): two races and returns, 7,799 checksums equal
[confirmed] (a control, and the reference for the screen order 02 -> 22 -> 10 -> 16 -> 18).
`SR_SS_TEST_FINISH=<race frame>[,<seat>]` (tests) finishes the own player's racer at that race frame through the
game's routine. With it on both machines both players finish in the same race frame, each first on its own
screen: both took 1st, 11-13 frames later the guest's game moved its racer to 2nd, standings equal.
That test ran 6 times at 150 ms: 5 clean, and once the guest's game crashed a few seconds after the finish (a read
through a racer register that held a number instead, right after the racer's state routine in the racer step
fn 81815C2C; the host went on) [confirmed once, not reproduced in the 5 runs after it, cause unknown]. The 9 races
with real passes of the line (the table) never crashed. A check around that state routine (`ss_state_pre` /
`ss_state_post`, patches 81816108 / 81816128; it logs `[ssdiag]` with the registers and the stack when the racer
register comes back changed) stays in the prototype until this is explained.

Not done here: the picture stands still while a machine waits at the meeting point (0.02-1.1 s); a player leaving
during a state-sync race or at the meeting point and more than two seats (both in "Three to eight players"
below since); save data (records, rings) differs between the machines
after a race, which nothing checks. `SR_SS_FINISH=0` turns the finish rule off (the old behaviour).

## Three to eight players (2026-12-22)

Nothing in the prototype was two-seat only, and the earlier line here ("a guest talks to the host only, so the
guests' racers need passing on") was wrong: guests learn every seat's address from the host (`M_SEATS`, once a
second, there for host hand-over) and `M_STATE`, `M_HIT` and `M_BUMP` are taken from any seat. A room of 3 raced on
the first try. What the rooms of 3-8 then showed, and what was built for it:

- **One packet for the whole room.** A racer's packet went out once per other seat (4 seats: 180 packets, 46-55
  KB/s up for a guest; 8 seats would be 420 packets, ~230 KB/s up). The online server's DATA message has always
  carried a seat mask (server/relay `data()`), so `send_seats()` (netplay.c, `relay_wrap_seats` in relay.c) sends
  one packet with the mask of every seat reached through the server; seats with a direct link and LAN seats still
  get their own. No server change. 8 seats now: **60 packets and ~32 KB/s up per player** in the race (541-551
  bytes a frame), 7 packets a frame down = ~230 KB/s (1.8 Mbit/s); the server passes ~1.8 MB/s on for a full
  room. `SR_SS_FAN=0` is the old per-seat sending. The download is the open part ("Data size": rate per room
  size, or only the near racers at 60 a second).
- **The return to lockstep in a big room on slow lines.** First 8-seat cycle (lines of 0-150 ms, 10 ms jitter,
  input delay 26 frames): race and places fine, but back in the menus the lockstep waits went from 0.1 to 5-22 ms
  a frame and the host dropped the seats at 120 and 150 ms ("fell behind") within ~1,000 frames. Cause:
  `ss_resume` set every counter to `go - 1`, so every machine owed every other the first 26 frames of all 8 seats
  at once (1,728 bytes; an input packet holds ~13 frames of 8 seats), and the far seats crawled at 3 frames per
  round trip. A session start avoids that: its first `g_delay` frames are neutral for all and never sent. The
  resume now does the same (frames `go .. go + g_delay - 1` neutral in every ring, counters at
  `go - 1 + g_delay`). After: waits 0.00-0.19 ms, nobody dropped [confirmed, 4 cycles of 8].
- **A player who leaves in the middle of a race.** Before: the racer of a closed game stood still on the others'
  machines, never finished, and the race never ended for anyone (3 seats, seat 3 closed at race frame 700: both
  others finished at ~2,600 and sat in the race until the test's time ran out). Lockstep's watch
  (`confirm_inputs`) does not run during a state-sync race, so `ss_watch` does it on the host, for both ways of
  leaving:
  - *closing the game or leaving from the menu* sends a goodbye (`M_BYE`): the host's `drop_seat` marks the seat
    and `ss_watch` takes the racer over in the same frame;
  - *a crash or a dead line*: `SR_SS_QUIET` seconds (8, the patience lockstep has with a quiet guest; user,
    2026-12-17) without a packet, then `drop_seat` and the same take-over.
  The racer's owner becomes the host and the game's CPU drives it from where it was (racer +0xBC = 1, what
  `seat_left_frame` does in lockstep); the host's packets for it carry flag 0x40 in byte 5 and the others take the
  host as owner from the first one (`ss_seat_gone`). Unanswered hit and bump messages follow the racer's owner. A
  copy that had passed the line on its last lap while its owner was silent (held back for a finish that never
  came) has that finish run at the take-over (`g_ss_fin_owed`); left alone it would ride one lap more.
  **The host leaving** has its own section now ("The host leaves in a race" below); the two "host" rows of the
  table are from before it.
- **Race number.** Packets carry which race of the session they belong to. It was the switch frame folded into
  one byte, and two races in a row got the same number in a test (frames 1399 and 5222 -> 72). Nothing went wrong
  (the checks that use it also look at whether a race is running), but it is now a plain count of the session's
  state-sync races, the same on every machine. `ss_session_reset` (called at a session start) also clears a
  state-sync race that a session ended in.

Tested [confirmed, PC, one machine, all seats through the local server with their own delay, Running Gear files
loaded, each seat its own character; the self-driving players, `SR_AUTO_LASTLAP=2` for the cycles]:

| Room | Lines (one way) | Result |
|---|---|---|
| 3 seats + 5 CPU, one race | 0 / 150 / 80 ms | pickups 1/1 boxes, 23+1 rings seen on both other machines, none wrong |
| 4 seats + 4 CPU, 3 cycles | 0 / 150 / 80 / 40 ms | places of all 8 the same on 4 machines each race; a natural close finish (9 race frames apart on two guests) sorted the same everywhere |
| 8 seats, one race | 0-150 ms | 10 of 10 bump frames told and applied (+4 to +19 frames); pickups all seen; racers shown 2-17 frames of travel behind (= the two lines' delay, no prediction) |
| 8 seats, 4 cycles (after the resume fix) | 0-150 ms, 10 ms jitter | places the same on 8 machines each race; 50,305 checksums equal on the host; bumps 7 of 7; pickups 301 of 308 (the 7: one ring taken after its taker's finish) |
| 3 seats, seat 3 closes its window (goodbye) | 0 / 150 / 80 ms | racer taken over in the frame the goodbye came; two runs of 2 cycles, places the same on both, 5,729 and 5,730 checksums equal; the next race starts with that racer as the host's |
| 3 seats, seat 3's game killed (no goodbye) | 0 / 150 / 80 ms | taken over 8 s later, finished 8th; 2 cycles, places the same (with the first 4 s setting: 3 cycles, 6,928 checksums) |
| 3 seats, seat 3's game stops on its own finish line (`SR_SS_TEST_DIE`) | 0 / 150 / 80 ms | its copies passed the line 6 and 15 frames later and were held; at the take-over 8 s later the held finish ran in the same frame; places the same on both, 2 cycles |
| 8 seats, seat 4 closes its window, seat 7 killed | 0-150 ms, 10 ms jitter | two runs of 4 cycles: places the same on the 6 machines left (38,916 checksums equal in the first); among the racers that kept their owner bumps 3 of 3, pickups 175 of 175 (second) |
| 8 seats, seats 5 and 8 killed (4 s setting) | 0-150 ms, 10 ms jitter | 4 cycles, places the same on the 6 machines left, 38,923 checksums equal |
| 3 seats, host closes its window | 0 / 150 / 80 ms | both guests at once: "the host left", back to Mode Select |
| 3 seats, host killed (4 s setting) | 0 / 150 / 80 ms | both guests: "the host stopped answering" after 6 s (now 10 s; not rerun), back to Mode Select |
| 3 seats, guest attacks guest (`SR_SS_TEST_ATTACK=1062,2,3`) | 0 / 150 / 80 ms | the hit went from seat 2 to seat 3 directly, ran on seat 3's racer, confirmed after 31 frames |
| 2 seats, after all of it | 0 / 150 ms, 10 ms jitter | four runs of 2-3 cycles: places equal, checksums equal (4,177-5,378 a run); in the last one (two Sonics of the same pace) natural bumps between the players: 6 of 6 and 4 of 4 frames told and applied 12 frames later; scripted attack delivered and confirmed after 20 frames; lockstep alone (`--ss 0`) 5,377 checksums equal |

**A pickup two players reach inside the delay goes to both.** In one 2-seat run each machine "missed" 5 of the
other's rings (14 of 19 and 10 of 15 seen). I removed that run's logs before looking (my mistake), taught the test
to count the case ("taken twice") and it came back in a later run, read from the logs this time: after a close
finish racer 1 took the row of 5 rings behind the line at race frames 1152-1177 on its machine and racer 2 the
same row at 1160-1179 on its own, 8 frames apart on a 150 ms line. Each machine had used the rings up for its own
racer when the other's message came, so both players have them [confirmed, two runs; in the second, two players
of the same pace, 18 rings in three races]. It follows from "the taker's
machine decides" and is the same for item boxes (both would get an item; not seen in a test). Having one machine
decide would cost every pickup a round trip. Open choice; nothing changed.

Bumps with delay, seen in the 8-seat runs: besides the pushes the pusher's machine told (all applied), the pushed
racer's own machine worked out a push from its copy of the other racer about as often (8 frames against 7 told,
6 of them with no told push near): the two screens disagree on whether they touched, and only the pusher's
screen counts. Letting the pushed machine apply its own as well (with the told ones of the same contact
dropped) is an open choice; it needs someone playing to judge.

Not done: a player leaving exactly at the meeting point is covered by the same watch but was not tested; 8 seats were 8 games on one PC, never 8 machines, no phones or Switch.
Test options: `--leave <seat>:<race frame>` (the window is closed: goodbye), `--kill <seat>:<race frame>` (no
goodbye), `--dies <seat>` (stops on its finish line). With a seat that left, the bump and pickup comparisons leave
out the racers that changed owner.

## The host leaves in a race (2026-12-22)

Until here the host's goodbye or silence ended the session for everyone. Now the room goes on:

- **Who.** The lowest seat still there, the rule of lockstep's own hand-over (`mig_next`). Every guest works it out
  by itself (`ss_host_gone`): on the host's goodbye (`M_BYE`, net_handle), or after `SR_SS_QUIET` + 2 s without a
  packet from it (`ss_watch`). A guest that missed the goodbye follows the others once it has not heard its host
  for 2 s: packets of seats that have moved on carry flag 0x20 in byte 5.
- **What.** Nothing is pieced together as in lockstep's hand-over (no shared input stream in a race, no
  `M_RESYNC`). The new host takes the old host's racers (its player's, which the game's CPU drives from there,
  and the racers nobody drives; flag 0x40 as for any seat that left), watches for silent seats, names the frame
  lockstep goes on from after the race, and is lockstep's host from then on (`g_is_host`, `g_host`; lockstep's
  counters are set on every machine by `ss_resume` anyway). One machine left: the session ends as before.
- **The room's input delay** was made for the lines to the old host. A host that took over works it out again
  from its own lines (the lobby's rule: slowest round trip in frames + 1; it only goes up) and sends it with the
  meeting frame (`M_SSGO` byte 5). Without it the menus waited 15-18 ms a frame after a hand-over to a seat on a
  150 ms line (3 seats); with it 0.00-0.04 ms.

What the tests turned up on the way, **the first three in code the normal mode shares**:

1. **After the race the room sat on "Game Data saved successfully. Press the A Button to continue" for good**
   (picture kept: build/ss/hl_p2_r2400.jpg). The results list, the end-of-race menu and that notice listen to
   player 1. `native_end_menu` already let the lowest seat still here answer for a player 1 who left, but
   `online_rules` silences every finished player except player 1, so that seat's A never arrived: the results
   list only went by its own time-out, and the notice (the card task 8196C8D4 in state 0x15, neither the results
   nor the menu task) was not covered at all. Now that seat is not silenced and answers until the menus are
   back. **Lockstep had the same bug**: a controlled pair, 3 seats, the host closes its window 10 s into the race,
   `--ss 0`: with `SR_TEST_NOLEADFIX=1` (the old behaviour) the two others reached the end-of-race menu at frame
   3,460 and were still in the race at frame 6,600; without it they were back in the menus at frame 3,666 and
   raced again [confirmed, PC]. This is in released versions; the fix is on this research branch only.
2. **The copy of a racer was not its owner's record after all.** `ss_apply` only wrote the words the owner had
   sent. A word that only this machine changed on its copy (its own run of the finish picks the goal animation by
   the place it has here) stayed for good next to the owner's state for everything else. A guest crashed in the
   second race after a hand-over, in a racer's state routine (fn 81874DE8) reading a table entry picked by
   the racer bytes +0x9F9 / +0x9FA / +0x9FE (tables 819E6564, 819E64E8): an index mix. It is the same place as
   the crash of the tie test ("The finish" above), which I had read one frame too high in the stack then. Now
   every word is taken: the owner sends everything that ever differed from the baseline, so what it never sent
   still holds the baseline there (`SR_SS_GOTONLY=1`: as before). [likely: the mechanism fits both crashes and
   the log shows such words being set back; the crash was 2 in ~50 runs, so its absence in the few runs since
   proves little.] Seen in the log since: words set back in the first seconds of a race, where this machine's
   own step is ahead of the owner's packets (e.g. flags +0xBA8 at GO); shown positions are about the same (9.7 and
   10.6 frames of travel at 150 ms; 9.5 and 9.9 in an earlier run).
3. **A far seat that stalled for a moment in a big room never caught up and was dropped** (8 seats after a
   hand-over to a host on a 150 ms line: at Player Entry seat 8 played 344 frames while the host played 1,250,
   then "fell behind"). When more inputs wait for a seat than a packet holds, lockstep sent the oldest 3 frames
   and the newest 10; what lay between moved up 3 frames per round trip. Every second packet now carries the
   next piece of that stretch, in turns (`net_send_input_to`, `SR_TEST_NOROTATE=1`: as before).

4. **The way out of a race depended on another machine's presses, and a machine that waited was taken for
   gone.** (My own design from "The finish" and from the watch above; it held in every test until a race of 8
   whose players came through their screens 13 s apart.) Each machine waited for player 1's A, or the answering
   seat's, on its results list and save notice, as received in that seat's racer packets. A machine that is
   through its own screens waits in the menus and sends no racer any more: the slower ones never got the A, and
   10 s later took the quiet host for gone and made a new one, while the old host dropped them all for the same
   reason. Now, in a state-sync race: every machine's **own player** answers its results list and its save notice
   (`native_end_menu`, `online_rules`: `ss_racing() && p == g_me`); the notice is answered for a player who does
   not press within 5 s; a machine that waits in the menus tells every seat it is still there four times a
   second (`M_SSEND` with byte 5 = 1); the wait may last 45 s (was 20). Lockstep is not changed by this item.

Tested [confirmed, PC, one machine, own delay per seat, Running Gear files, `SR_AUTO_LASTLAP=2`]:

| Room | Result |
|---|---|
| 3 seats (0 / 150 / 80 ms), host closes its window at race frame ~700 | seat 2 is the host as soon as the goodbye comes; 4 cycles, places the same on both, 5,970 and 6,000 checksums equal, waits 0.00-0.04 ms after the delay went up |
| 3 seats, host killed | hand-over after 10 s; 3 cycles, places the same, 4,776 checksums (run before the delay rule: waits 15 ms) |
| 2 seats, 4 seats (no one leaves), after all of it | 2-3 cycles each, places the same (4,181 and 17,966 checksums); attack delivered and confirmed after 21 frames; 4 seats: bumps 5 of 5, pickups 18 pairs: 3 rings of one racer at one moment were seen by no other machine (not taken twice; cause not found), 2 taken twice |
| lockstep alone, 2 seats | 5,382 checksums equal |
| 8 seats (0-150 ms, 10 ms jitter): host closes its window, seat 5 killed; three builds | before the re-send change: 3 cycles the same, then the far seats fell behind at Player Entry and the new host dropped them all; before item 4: 5 cycles the same, then the split described there; final build: **6 cycles, places the same on the 6 machines left, 36,269 checksums equal, nobody dropped**, input delay 25 -> 37 -> 38 frames at the hand-over, longest wait at the meeting point 3.4 s |
| final build: 3 seats host closes its window; 2 seats; 4 seats | 3 cycles (5,373 checksums), 2 cycles (4,179), 2 cycles (12,564): places the same every time |
| lockstep, 3 seats, host closes its window (final build) | back in the menus, races again, checksums equal; waits 16-17 ms a frame afterwards (lockstep's own hand-over keeps the old input delay: not changed here) |
| lockstep alone, 8 seats (same lines, 10 ms jitter), 3 races | 67,105 checksums equal on the host, nobody dropped (with the new re-send) |

Not done, not known: the host leaving exactly while it names the meeting frame (some guests have the frame, some
do not: those wait 45 s and end their session); the picture stands still while a machine waits for the others (up
to 3.4 s here; a player who never presses A holds the others for ~20 s: results list time-out + 5 s); an old host that was only silent and comes back keeps believing
it is the host until its own watch or the meeting point ends its session; everything on separate machines.
The first of the fixes above belongs in the released game: it needs its own change for main.

One run stalled for a reason outside this code [likely]: in the first try of the final 4-seat check a seat's game
never left the first frame of the session (its log stops before the session's first disc read and shows the game
thread running without a frame ending), and the room waited for it until the test's time was up. The repeat ran
normally. Seen once in ~70 runs of the day; cause not found.

## Up to date with main, and the added characters (2026-12-24)

- **Merged with main** (v0.15.6 and what came after, 78 commits). Conflicts only in notes and the online version
  number: this branch uses main's number + 1000 (1051), so a build of it never meets a released build online.
- **Test tool, two false alarms explained:** (1) since main's same-house link, test games on one PC linked up
  directly and went round the delay proxies (gaps of 2 frames instead of 12): the tool now sets `SR_DIRECT=0`
  (`--direct` keeps the link). (2) Events of different races paired up and showed as "missed": events are now
  compared inside one race. The "pickups no longer applied after the merge" of 12-22 was mostly (2).
- **A real one: rings that move.** main gave every Chaos Emerald rider the Super tuning online, and rings fly to
  Super Shadow: when taken they are somewhere else on each machine, and the object's name was made from its
  place. Of 63 rings he took, the other machine applied 11 [confirmed, 150 ms]. Now an object that was there at
  the switch is named by its task's address (the same on every machine, memory was equal then; `ss_obj_id`);
  objects made since keep the name from their place. After: 61 of 61, the host's 8 of 8, item boxes 2 of 2
  [confirmed]. Still "missed" and harmless [likely]: rings an item gives (they exist on the taker's machine only;
  the ring count comes with the racer) and pickups after the race is over on the other machine.
- **Checks on the merged build** [confirmed, PC]: 2 seats (2 cycles, 4,183 checksums), scripted attack, 3 seats
  with the host leaving (3 cycles, 5,372), 8 seats with one killed (5 cycles, 44,604 checksums, bumps 9 of 9),
  lockstep alone (5,381).
- **With the added characters** (branch `claude/blaze-character`, which holds Silver and Blaze; 130 commits ahead
  of main, 9 behind it): that branch changes nothing in netplay.c, native_lobby.inc, seats.c or the relay code.
  A local combination (the character branch + this branch's state-sync commits; its conflicts with main's newer
  files are that branch's own and were taken as that branch has them; never pushed) builds and ran, with the
  character files of the test folder linked in and `SR_CHARSLOT`:
  - Silver as the guest's racer, 2 seats, 150 ms: 2 cycles, places the same, 3,581 checksums, pickups 1 of 1 box
    and 68 of 71 rings (2 of the 3 taken twice); the other machine draws him as Silver [picture
    build/ss/silver_copy_vs_own.jpg].
  - Blaze as the host's racer, 3 seats: 2 cycles, places the same on all, 8,365 checksums, bumps applied.
  - Silver attacking the other player's racer: the game found the hit by itself, the message arrived, the hit ran
    on the victim's machine (state 5 -> 22), confirmed after 20 frames.
  Not checked: the look of the attack effects on the other machine, both characters in one room, their own
  Running Gear, the paged Player Entry in a room (the test switch sets the racer's character directly).
- Seen in the Silver picture: the start-charge glow of the other player is not drawn (state of our own code is
  not sent, item 6 of the list below).

## The default way a room races (user decision, 2026-12-24)

The user's plan: state sync replaces lockstep for races, with no switch for players ("Why does it need a switch
to turn on? If this is going to be replacing how online works"). So:

- A room's races run on state sync unless its **host** has `SR_SS=0` (a fallback no menu shows; on a phone or a
  console it goes in `env.txt`). The menus stay lockstep as before.
- The host's choice travels in the welcome (byte 7, bit 0x80; the Chaos Emerald options keep bits 0-5, Turbulence with Y has bit 6), and
  `g_ss_room` holds it for the session: every machine of a room does the same whatever its own setting.
- Checked [confirmed, PC, two copies]: nothing set = state sync on both; host with `SR_SS=0` = lockstep races on
  both (7,172 checksums); guest with `SR_SS=0` = state sync on both. Through the real online server with no
  settings at all: two cycles, places the same, 3,600 checksums.
- This branch's online version number stays apart from released builds (main's + 1000) until the mode is released.

Also since then:
- **The start charge travels with the racer** (12 bytes of shoes_gear.c's state, a list at "offset" 0xFFFC): the
  needle on a copy went its own way, because another machine's controller arrives a packet at a time. The values
  arrive [confirmed, log]; not seen in a picture (in the test the needle stayed under the point where the ball
  shows). The glow visible in the test pictures is another effect and is still drawn for the own racer only.
- **A black loading screen for the wait after a race: tried and taken out.** The picture that stands still while
  a machine waits for the others is the results list, not a menu [picture]. A black screen would flash after
  every race (waits are 0-0.6 s most of the time). Left as it is.
- **A full-length race** (3 laps, 11,090 race frames, 8 racers, 60 ms line; the game's CPU drove both players'
  racers, because the self-driving test players never get round a lap; `--cpu-seat`): places the same on both
  machines, bumps 6 of 6 and 10 of 10 told and applied, item boxes 55 of 56, rings 355 of 364 (7 of the 9 taken
  twice), back to the menus with checksums equal [confirmed, one run].

## Pace and the start line (2026-12-24, after the user's first play test)

The user played the new mode on the PC against the self-driving partner and saw **lag and slow motion**. Their log:
the race ran at 27-55 fps for 75 of 106 two-second samples, and one of the two copies was "catching up" nearly all
the time. A PC-against-phone run at the same time showed the PC host at race frame 1,146 when the phone was at
2,130. Causes [confirmed, logs and code]:

1. **A machine that drew too slowly ran slower.** An online session's frame end waits for the next retrace
   (frame_pacing.c, game time), so a late frame costs game speed. In lockstep that slows the whole room; in state
   sync that machine alone falls behind, its racers are seen in slow motion, and its player plays in slow motion.
2. **Catching up made it slower.** It was lockstep's catch-up pace: 80 retraces a second. With vsync on, or a busy
   GPU, a machine cannot draw 80 pictures a second; each frame then takes two or three retraces (40 or 27 fps).
3. **The clock estimate read 2-4 frames too far ahead** (a packet waits up to a frame before it is read; the usual
   round trip includes such waits at both ends), so the copies kept catching up with each other in turn.
4. **No start line.** Lockstep takes the machines to the switch frame at different moments; a copy that was slow
   in the menus started the race 21 s behind its host and crashed (the host's racers had finished while its own
   game was in the countdown; fn 81868054 on such a racer).

What a race does now (`SR_SS_PACE=0`: as before; `SR_SS_NOSTARTWAIT=1`: no start line):

- **Real time, 60 steps a second, on every machine.** A machine that is behind runs the next iteration without
  drawing and without waiting for the retrace (the game's own undrawn iteration, as the offline "keep game speed"
  mode; `netplay_ss_skip`, frame_pacing.c). Behind its own clock (retraces passed since the race began against
  race frames run): up to 4 undrawn steps in a row. Behind another machine: one undrawn step per drawn one (more
  when far behind) until level. The retraces stay at 60 a second. The game's 30 fps mode is game state, so
  frame_pacing.c puts it back before the menus (lockstep, checksums) go on.
- **The clock estimate** is the best of a seat's last 32 packets (one that did not wait) plus half the shortest
  round trip measured in the race.
- **The start line** (`ss_start_wait`, message `M_SSAT` 19): every machine stops at its first race frame until
  every other seat is there (30 s at most), then they go together. Usual waits: 0-0.4 s.
- The research build's online version is 1052.

Checked [confirmed, PC, copies on one machine]:
- A copy that draws at 33-37 fps all the time (`SR_TEST_GAME_LOAD_MS=22`, now also in online sessions): before, it
  crashed 21 s behind; now its host waits 22 s at the start line (the copy was that slow in the menus), then the
  race runs level: the slow copy leaves about 125 pictures out per 300 frames, stays 3-4 frames behind at most,
  the places are the same, checksums equal afterwards.
- Three copies (0/150/80 ms, 10 ms jitter): two cycles, places the same, pickups as before; with the usual round
  trip in the estimate every copy left ~120 pictures out per session to catch up with the others, with the
  shortest one 6-18 (nearly all at the start).
- Eight copies: three cycles, places the same, checksums equal. Two copies: 2-8 pictures left out in a race.
- Classic races (`SR_SS=0` on the host) unchanged: 4,789 checksums equal.

**PC host against the phone, real online server, after the fix** [confirmed, Galaxy S23 Ultra on Wi-Fi + PC]: the
PC's racers finished at its race frames 1146-1151 and the phone saw them at its frames 1149-1154 (before the fix:
2130-2140); both near 60 fps in the races (lowest sample 54-55), 17 + 20 pictures left out on the PC and 18 on
the phone in two races; places the same in both races, 3,598 checksums equal.

Not checked: vsync on in a visible window (the user's setup; tests run minimized), separate PCs, how it feels. A machine that cannot even run the steps in time (not only the drawing) still
falls behind; nothing here helps that case. Other racers still move unevenly on a shaky line (no smoothing yet).

**Back on Mode Select leaves the room** (user, 2026-12-24): in a room, a player's own Back on Mode Select's rows
calls the same `netplay_leave` as the F1 menu's "Return to Main Menu" (online_rules; a fresh press, after the rows
have stood for 20 frames; the game itself never gets Back there). Tested with a scripted press
(`SR_AUTO_MENUWAIT` + `SR_AUTO_BACK=<frame>`) for a guest and for the host [confirmed, PC]. This part is not
tied to state sync and could go to main on its own.

## The playout buffer (2026-12-24)

Other racers moved unevenly on a shaky line: packets do not arrive as evenly as they were sent, and a copy that
takes each packet as it comes stands for a frame (running on by itself) and then jumps. Measured on an 80 ms line
with 25 ms jitter (two copies): an owner's frame was 4 to 10 frames old when first used, changing all the time.

- A racer's packets now wait until their turn (`ss_playout`, `SR_SS_BUF=0`: off): the packet of the owner's race
  frame n is used at our race frame n + D. The clocks are level, so D is how late that seat's packets usually come:
  nearly all (97 %) of its last 120 arrived within D frames, at most 6 above the usual one; up at once, down one
  frame after three quiet seconds. A packet that comes later still is used at once. Clock samples, the start line
  and seat bookkeeping do not wait; hits and pushes are messages of their own and do not wait either.
- Same line with the buffer: a frame is 8-10 (or 10-11) frames old when used, 1-2 frames of spread instead of 6;
  the copy was off by 0.00-0.04 units when its owner's frame came, against 0.23 before (the host's view of the
  other player's racer). The price: about 2 frames (33 ms) more delay on the other racers on such a line.
- A racer the host owns for others (CPU racers) is sent every third frame as before; the buffer makes that even,
  it does not fill the two frames between (the copy runs by itself there, off by ~0.3 units when corrected).
- `[ssbuf]` in the log every 300 frames: how the frames came, their age, D for each seat.
- **A word changed here only is judged later.** The copy runs the same game, so at GO it changes some words at the
  same race frame as its owner, whose packet with them is still on its way. Setting such a word back to the
  start-of-race value right away (the all-words rule) put start values into a racer that had just started: one
  crash at GO in four runs with the buffer on the shaky line (fn 818C07DC, a table index out of range). Now a
  never-sent word is set back only once frames of its owner from after the change have been used. Three runs
  after that without a crash [likely fixed: the crash was not on every run].
- Checked [confirmed, PC]: 3 copies (0/150/80 ms, 10 ms jitter) two cycles, 8 copies three cycles: places the
  same, checksums equal, pickups and bumps as before.
- Not done: filling between the frames of racers that are sent every third frame; smoothing of the correction
  itself (a copy that was wrong still snaps). Not played.

## What is not built or tested (the real work)

1. **Things between racers.** Boost attacks and bumps have messages; item boxes and rings follow their taker's
   machine ("Between racers, and the track's pickups" above). Untested: the powered-up knock, the kind-2020
   object, turbulence.
2. **The race around the racers.** Item boxes and rings on the track live outside the racer records and are each
   machine's own. Finishes and places are decided now (section above); times on the results list are each
   owner's.
3. **After the race.** Done for two seats (section above): no memory is sent, the room meets on the first menu
   frame and goes on in lockstep, for 2-8 seats ("Three to eight players"). Open: the host leaving, a picture
   for the wait.
4. **Data size.** 36 KB/s up a player at 60 a second, 21 at 30, for any room size (the server copies one packet
   to the room). Open: the download in a room of 8 (~230 KB/s): rate per room size or near racers only.
5. **Smoothing.** The copy is written straight over the racer. With jitter the other racers step unevenly; a real
   version eases towards the predicted place and uses the track's shape, not a straight line.
6. **Our own gameplay code** (Running Shoes, levels, boost hold: state kept outside game memory, the same list as in
   rollback-feasibility.md) is not sent: a remote racer's start charge or Soap switch is unknown here.
7. **More players and devices.** 2-8 PC copies on one machine ran. Separate machines, phones and the Switch are
   untested. A device
   below 60 fps no longer slows the room, but its own race clock falls behind; the catch-up pace cannot fix that.
8. **Trust.** Each machine is believed about its own racer. Lockstep's checksum still compares builds and settings
   in the menus, so mismatched games are refused before a race, but nothing checks a race any more.

Rough phases after this prototype: wire format + smoothing + 3-8 seats (2 weeks); racer interactions and the race
flow from start to results and back to the room (3 weeks, most of the risk); devices, real-internet tests, lockstep
kept as a fallback, NET_COMPAT bump (2 weeks).

## Up to date with main's 66 (2026-12-24, night)

main's Silver, Blaze, hold to boost, boost bar and Turbulence with Y are merged in (research number 1066). The
welcome's byte 7: Chaos Emerald options bits 0-5, Turbulence with Y bit 6, classic races bit 7. Checked on PC in the
default mode: Silver as the second player's racer (2 copies, two races) and Blaze as the host's racer (3 copies, 0 /
150 / 80 ms with jitter, two races): places the same on every copy, about 60 fps [confirmed]. Classic fallback (host
`SR_SS=0`): a full lockstep race and the return to the menu, same finish frames and standings on both, no loss of
sync reported [confirmed]. Not run on this merge yet: 8 copies, Turbulence with Y in a room, both added characters
in one room (`SR_CHARSLOT` sets one racer), the phone.

## What another machine sends is checked (review, 2026-12-24 night)

An independent read of the code looked for values taken from a packet without a check. Nothing of it had gone wrong
in a test; a machine sending odd values could have stalled or sped up the others. Now:

- **Back to lockstep** (`M_SSEND` / `M_SSGO`): the host counts a seat's frame only within 36,000 frames of its own; a
  guest ends the session if the host's frame is not shortly after its own (within 80,000). `ss_resume` fills the first
  delay's inputs by counting the delay (a frame near 2^32 made its loops endless).
- **Clock**: a racer packet's race frame further than 600 from ours is no clock sample; the catch-up count is at most 60.
- **Controller in a racer packet**: lockstep's own bits (seat left 0x8000, CPU 0x0080, load state 0x6000) are cut.
- **Bumps**: the six numbers must be ordinary (not a NaN, under 10,000). **Hits**: kind 0 and 2 are not taken (never
  sent), one hit of a racer on another in 60 frames, and a hit that finds no free place is not marked as seen (its
  repeat is taken).
- **Start charge** (`shoes_charge_unpack`): needle, launch counter and glow values are kept inside their own ranges.
- **A session after another in one run of the game**: the seats' "I am in race N" answers are cleared
  (`ss_session_reset`); the second session's first race had skipped the start line.
- **A seat that leaves just before the race starts**: the host marks its racer as taken over (packet flag 0x40) from
  the start, so a machine that had not heard of the leaving yet follows the host's packets [not reproduced in a test].
- **Take-over in a race**: the host sends on every byte the old owner ever sent (the others kept the old owner's last
  value where the host's copy held the start value again) [not reproduced in a test].
- **30 fps flag** (frame_pacing.c): written only once this machine has left a picture out in this race; until then
  the game's own value stands, as without state sync.

Not checked by design: the racer's record itself is taken as its owner sends it (apart from the address rules), so a
changed program on one machine can still show the others nonsense for its own racer. Lockstep has the same trust.

## On the Switch (OLED, 2026-12-25)

Build v0.15.7-221-ge08f8194 of this branch as the Switch program, the PC as host of a public room on the real online
server, the Switch as a self-driving guest (`env.txt`: `SR_AUTO_ONLINE=join`, `SR_AUTO_PLAYERS=2`, `SR_AUTO_DRIVE=1`,
`SR_AUTO_LASTLAP=2`, `SR_SS_LOG=300`, `SR_LOGSYNC=1`). Console: handheld, its log's start line says CPU 1020.0 / GPU
307.2 / MEM 2133.0 MHz. Same content files on both sides (the Desktop test build's, without `characters/` and `gear/`,
see below). [confirmed on hardware]

- The Switch joins, the menus stay lockstep (3,600 checksums equal), the race switches to state sync on both at the
  same frame, the start line waits 0-174 ms. Two races: the same places on the PC and on the Switch in both
  (1 2 7 8 3 6 4 5 and 1 2 7 8 3 4 5 6); both go back to the menus together and into a third race.
- The PC is not held back: 60 fps, 0-6 pictures left out per 300 race frames.
- The Switch draws less than 60 pictures a second in parts of a race (samples of 18 to 55 fps) and leaves the missing
  pictures out instead of slowing the race: 27-110 per 300 race frames, at most 2 frames behind its own clock in the
  race, 13-17 around the countdown. In the classic mode, same console and files, its race samples were 20 to 48 fps
  too (6,000 checksums equal): the picture rate is the console at these clocks, not the new mode.
- Seen from the PC the Switch's racer is 7-9 frames old (the playout buffer waits 7 frames for that seat: a machine
  that leaves pictures out runs its steps in pairs, so its packets come in pairs). The Switch sees the PC's racers 2-3
  frames old. [open: send from a slow machine evenly, or count such pairs as one arrival]
- Not tested: docked, the overclocked profile, a Switch 2 (same online code, another platform layer), two consoles,
  three or more players, a full-length race, by hand.
- **Separate finding (main's added-content code, reported to its session):** with the test build's `characters/` or
  `gear/` folder on the card the Switch program closes at start-up ("The software was closed because an error
  occurred"). Crash report: data abort in the game's own unpack routine called from `racer_pack_unpack`
  (racer_pack.c) <- `char_slots_files` <- `mods_build_fst` <- `disc_open`, before the game thread exists; on the
  Switch the recompiled code takes the guest memory base from a register that is not set there yet [likely].

## A machine that cannot draw 60 pictures a second (2026-12-25)

Reproduced on PC with one copy made slow at drawing (`--seat-env 2:SR_TEST_GAME_LOAD_MS=22`, 8 ms line): it leaves
100-150 pictures out per 300 race frames, and the other copy showed its racer 4-8 frames old. Two changes:

- **No spare frame for such a machine** (`netplay_ss_skip`, `g_ss_slow`; `SR_SS_SLOWPACE=0` turns it off): a machine
  is let be one frame behind its own clock, so that one late frame costs no picture. One that leaves pictures out
  all the time sat that frame further behind for the whole race. Now it does not (a count that goes 8 up for a
  picture left out and 1 down for one drawn, above 60).
- **The playout wait comes down faster after a hitch** (`ss_playout`): two or more frames above what the last two
  seconds needed, it drops a frame every 45 frames (before: every 180; one 15-frame hitch kept 11 frames for 20 s).

Measured, one full race each, age of the slow copy's racer on the other screen per 300 race frames [confirmed, PC]:
off 8.7, 5.8, 5.0, 4.4, 4.0; on 5.5, 5.0, 4.5, 4.0, 4.0. The slow copy then needs no pull towards the other clock
(0-1 pictures against 3-87) and is at most 2 frames behind its own. Both end at 4 frames: a healthy copy on the same
line is 2-3. The rest needs the other racers predicted or smoothed [open]. Regression: 3 copies on shaky lines, two
races, same places. NOT run on the Switch (its numbers are from before these two changes).

Also checked after merging main's 68: the Running Gear boost bar now draws in a state-sync race on both copies
[confirmed by pictures, PC].

## On the Switch again, with the added characters (2026-12-25, later)

Build v0.15.7-230-geae6a99c (main 9fdb1b86 merged: the start-up fix for added characters on the Switch; the two
changes of the section above). OLED, handheld, log start line CPU 1020.0 / GPU 307.2 / MEM 2133.0 MHz; PC host on the
real online server; the Desktop test build's whole content on both sides, `characters/` and `gear/` included;
`SR_CHARSLOT=1:Silver` on both. [confirmed on hardware]

- The Switch starts with the added characters and gear on the card (it closed at start-up before), lists Silver and
  Blaze on Player Entry's third row, and races as Silver.
- Two races: the same places on PC and Switch (1 8 6 7 2 4 3 5 and 1 2 3 8 4 5 6 7); 3,597 menu checksums equal.
- The PC shows the Switch's racer 2-3 frames old in the race (playout wait 2-3), 6-7 for a moment around the
  countdown. The run before these changes: 7-9 all race. The Switch left 12-32 pictures out per 300 race frames
  (27-57 before; other stage, so only a rough comparison) and was at most 1 frame behind its own clock.
- Not tested: Blaze or the added gears in a race on the Switch, docked, the overclocked profile, a Switch 2, two
  consoles, by hand.

## The default from v0.16.0 on (user decision, 2026-12-25)

- The user decided to ship the mode in v0.16.0 as the way every room races. The branch was merged with main and its
  online version number left the research range: **NET_COMPAT 72** (older notes above say 1052 to 1070).
- **The original Switch has its Online row again** (`mode_online_enabled`, netplay.c; it was taken out on 2026-12-18
  because a console that could not keep up slowed a lockstep room). It still races in rooms of up to four
  (`small_console`). Switch 2 stays without the row: never tested online on its hardware.
- The fallback stays: a host with `SR_SS=0` gives its room lockstep races.
- **72** two hours later the same day: the handshake also compares the machines' added characters
  (docs/notes/custom-characters.md "A room where not every machine has the same added characters").
- **73** the same day: in a race `ss_step` did not run relay.c's `direct_pump` (the direct links' probes and the
  question to the server who is in the room). A machine whose links were all direct said nothing to the server for
  the whole race, the server let its seat go after its 20 s, and on the way back to the menus the room lost that
  player (OLED at home with a PC and a Mac; then PC and Mac once they had a direct link). Races of the tests before
  were under 20 s or went through the test's own server. `ss_step` and the two wait loops pump it now.
- Still open at release (see "What is not built or tested" above): smoothing or prediction of the other racers, a
  check of what another machine says about its own racer, the download in a room of eight, turbulence between
  players, a race by hand on separate networks.

## Half the tracks never switched to state sync (testers, 2026-12-25)

- Report (two testers, v0.16.0-test3, a room over the internet): "no lag" for two races, then "back to the previous
  netcode with lag" on Digital Dimension, Sega Carnival, Sega Illusion, Babylon Guardian, Sand Ruins, Dark Desert.
  Their log: the first race (track 4) logs `state sync on`; the races on track 7 and 3 never do and show
  `[timing] race phase 9 / 10 / D`, never E.
- Cause: the switch waited for `GAME_RACE_PHASE == 0xE`. That value depends on the track (game-addresses.md): eight
  of the sixteen never show it. Reproduced here with two copies voting for track 7.
- Fix (online version 74): `race_live()` in netplay.c: no menu, a racing mode, and the first racer's state (+0x1034)
  is 1 ("on the start line") three frames running; it stays on until a menu is back. The same sign now also frees
  lockstep's hold in a classic race (`g_hold_late`), resets the finish mask and drives `SR_AUTO_LASTLAP`.
- Tested (PC, two copies, local server, self-driving, `SR_AUTO_VOTE=all`): one room raced tracks 1 to 14 one after
  the other, every race on state sync, the same finishing places on both copies in all 14; track 15 (the boss stage)
  switched to state sync and ran 18,900 race frames (the self-driving players do not beat the boss; stopped by
  hand). A second room: track 16, then 1 and 2, all on state sync, the same places on both copies.
- Why no test caught it: every earlier room voted for track 1, 2 or 9, and `SR_AUTO_LASTLAP` waited for the same value.
  `SR_AUTO_VOTE=all[,<first>]` now takes a room through the tracks in order: use it before a release.

## Which race kinds run on state sync (2026-12-26)

`ss_kind()` (netplay.c): Free Race (700), the World Grand Prix (800), Tag Mode (300) and Survival (400 / 500).
Story Mode (100) is lockstep again since 2026-12-26 (below); `SR_SS_KINDS=all` switches it for tests.
- **A cup (800):** `ss_chain_kind`. Between races a machine is "between races" (`g_ss_inter`): nothing sent or taken
  but M_SSEND with 1 ("still here"); at the next start line `ss_begin` + `ss_start_wait` again.
- **A story (100), not on by default:** `ss_story_kind`. At the end of a race's scene `ss_hold` (the machines meet),
  lockstep until the next start line (`g_ss_keep_racers`, `g_race_live_reset`; the race phase is set to 0 there).
  Open fault: after a LOST story race each machine reaches the story's menu at its own pace (one stood on menu
  screen 02, the other on none; REL data pages 819D9000, 819E6000, 819F1000, 819F7000 differed) and lockstep ends
  with a mismatch. A won race carries on. Ideas: meet at the next start line as a cup does, with the host's
  result for racer 1 deciding won / lost on every machine.
- **Tag (300):** `ss_tag_air` (one owner per pair's air), `native_match_end` (the host answers what follows a
  match; the others follow its M_SSAT), and the next match begins on the start line like a cup's next race.
- **Survival (400 / 500):** `ss_surv`: the mode's book (Emerald holder, counts, hit points) is the host's, sent
  as M_SSBOOK every 6 frames and written over the others' every frame; matches chain like Tag's.
Details and tests: HISTORY 2026-12-26 (early).

## Reproduce

`go build -o build/riders-relay.exe .` in server/relay, then
`py -3 tools/test_state_sync.py --exe build/host-mingw/sonicriders.exe --iso <image.iso> --out build/ss/<name>
[--seat-ms 0,150] [--extrap] [--jitter-ms 20 --loss 0.02] [--ss 0] [--seat-env 1:SR_CAMTARGET=2]`.
It prints the `[ss]` summaries, the data sent, the per-racer distances (one race only: with several races in a run
the samples of different races mix) and, per finished race, the final places on every machine.
`--env SR_AUTO_LASTLAP=2 --race-frames 99000 --timeout 200` runs races with their finishes and returns until the
time is up. `--env SR_SS_TEST_ATTACK=1062,2` runs the scripted attack (seat 2 attacks), `--env SR_SS_HITS=0` turns hit messages
off, `--env SR_SS_TEST_DROP=5` loses the first five hit messages. `tools/test_online_room.py` does not run on this
branch (its lan/relay modes need the old overlay lobby; its direct mode loses sync at frame 1821 without `SR_SS`).
Seen in the existing lobby, before state sync starts [confirmed, not looked into]: 4 of ~35 runs stalled at session
frame 1-11 ("the game is held over 1 s"), and with 3-10% packet loss on both lines the host's public room never
appeared to the guest (3 of 3 runs; 2% worked).
