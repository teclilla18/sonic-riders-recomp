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

- Lobby, vote, Player Entry and the stage load stay on lockstep, unchanged. When a race runs (race phase 0xE, no
  menu, 30 frames in a row; read from game memory that lockstep kept equal) every machine switches at the same
  session frame. The racer records (8 x 0x1080 bytes at 81A0D740) at that frame are equal everywhere: the baseline.
- Ownership: a machine owns its seat's racer; the host owns the racers no seat drives (CPU racers).
- Sender: every byte of an owned racer that has ever differed from the baseline goes out each frame as
  (offset, length, bytes) runs in packets of at most 1000 bytes (the online server passes 1024), each usable alone.
  The seat's own racer every frame with its controller; CPU racers 20 times a second in turns. New message type
  `M_STATE` (13), accepted from any seat, so it uses direct links where they exist.
- Receiver: the runs land in a copy of the racer. At each frame end the copy is written over the live racer word by
  word, except (a) words holding an address in game memory on either side, outside the racer array (heap addresses
  differ once the games differ), (b) the ranges the drawing code and loader keep per device (the list in seats.c).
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
  `SR_SS_ONLY=...` (hex offsets: more local ranges / only these ranges), `SR_SS_NEARPTR=<hex>` (take an address word
  within that distance of ours).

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

## What is not built or tested (the real work)

1. **Things between racers.** Attacks, bumps, turbulence, items. Each machine also steps the others' racers, so a
   hit on the local racer by a remote one happens by itself on the victim's machine [uncertain, not tested]; the
   attacker's side (rewards, the hit it expected) needs messages, and both sides can disagree at long pings.
2. **The race around the racers.** Race phase, finish order and times, results, item boxes and rings on the track
   live outside the racer records and are each machine's own now. The host must decide finishes and results.
3. **After the race.** The games differ once a race has run on state sync, so the lockstep menus cannot simply
   resume. Options: the host's state sent to the guests at the results screen (the rollback harness proved a full
   restore at a frame end exact on PC; ~1-2 MB differ), or results and the way back driven by host messages.
   The prototype stops at the race: nothing after the finish line was run.
4. **Data size.** Send only bytes that changed since the receiver's last acknowledged frame plus a slow refresh,
   20-30 times a second with the game stepping in between: about 10-15 KB/s per racer [likely, from the 200-280
   changed bytes a frame]. The server's limits (1024-byte payload, 910 packets/s per session) must hold for 8 seats.
5. **Smoothing.** The copy is written straight over the racer. With jitter the other racers step unevenly; a real
   version eases towards the predicted place and uses the track's shape, not a straight line.
6. **Our own gameplay code** (Running Shoes, levels, boost hold: state kept outside game memory, the same list as in
   rollback-feasibility.md) is not sent: a remote racer's start charge or Soap switch is unknown here.
7. **More players and devices.** Only two PC copies ran. 3-8 seats, phones and the Switch are untested. A device
   below 60 fps no longer slows the room, but its own race clock falls behind; the catch-up pace cannot fix that.
8. **Trust.** Each machine is believed about its own racer. Lockstep's checksum still compares builds and settings
   in the menus, so mismatched games are refused before a race, but nothing checks a race any more.

Rough phases after this prototype: wire format + smoothing + 3-8 seats (2 weeks); racer interactions and the race
flow from start to results and back to the room (3 weeks, most of the risk); devices, real-internet tests, lockstep
kept as a fallback, NET_COMPAT bump (2 weeks).

## Reproduce

`go build -o build/riders-relay.exe .` in server/relay, then
`py -3 tools/test_state_sync.py --exe build/host-mingw/sonicriders.exe --iso <image.iso> --out build/ss/<name>
[--seat-ms 0,150] [--extrap] [--jitter-ms 20 --loss 0.02] [--ss 0] [--seat-env 1:SR_CAMTARGET=2]`.
It prints the `[ss]` summaries and the per-racer distances. `tools/test_online_room.py` does not run on this
branch (its lan/relay modes need the old overlay lobby; its direct mode loses sync at frame 1821 without `SR_SS`).
