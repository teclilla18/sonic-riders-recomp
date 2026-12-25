# Online roadmap

## Online requirements for every contributor (2026-12-15)

One slow device or poor link, including the host, must never slow or stop the other
players. Test lobby, selection, loading, racing, results and Retry separately. Check
the pace of unaffected players and whether each active seat's controls arrive.
Matching recordings alone can hide a seat stuck on neutral. Host stalls remain an
open blocker for main while the host simulation advances the shared input clock.

A three-client loopback test at dfe490d dropped both directions for one guest,
then the host, during menus (650 ms), loading (850 ms) and racing (1.6 s).
During guest loss the other guest acknowledged 39, 51 and 96 new host frames.
During host loss both guests acknowledged at most one. Throttle reached both
guests on just 9 of the 96 racing frames during host loss. Dropping two of every
three packets on one guest link for eight seconds preserved all 480 throttle
samples on the healthy seats but only 320 on that guest. All 6,500 records
matched. A host-side network thread alone cannot cover loss of the host link.
A surviving machine or the relay must be able to confirm each frame once.

### Independent clock experiment (PC loopback only)

Run the following from the checkout with a fresh output directory and a unique
copy of the PC executable. Run it alone to avoid competing for CPU and GPU time.

```
py -3 tools/test_online_room.py --mode direct --coordinator --players 3 --port 37650 --exe <exe> --iso <iso> --out <fresh-dir> --frames 6500 --timeout 540
```

The test assigns each player a separate loopback socket. Only a direct loopback
join with SR_TEST_COORDINATOR=1 can take seat zero. P1 is still human and drives
the selected course. One submitted seat gives one ticket. This harness covers
one vote, and uses fixed rules and an eight-frame input delay. It bypasses
matchmaking and keeps history for the duration of the test.

The test server decides a vector every 1/60 second, using neutral for missing
samples. Its ACK is the last immutable decision. A client catching up proposes
inputs one delay beyond that decision. Sending for the decision itself lost
menu presses and steering in the first experiment. Production hosts advertise
future samples and keep their previous behavior.

Compare each client's latest simulated frame from its outgoing checksum with
its receive ACK. The test reports both deltas during each outage, checks for
lost steering and A, and counts throttle in the actual stored inputs. It allows
four frames of sampling jitter on the simulated delta. The server does not echo
checksums. Compare complete recordings after the run. The test does not prove
continuous pacing inside a window or delivery of every edge.

With the regular host at 07092f1, P2 and P3 received 8 and 9 throttle samples
out of 96 during P1 isolation. In the isolated three-player experiment they
received 96 each. Both healthy seats also received 480/480 when two packets
out of three were dropped for eight seconds on either link. P2's A press
lasted 39/40 frames. Concurrent rooms on one PC can miss entire button presses
and fall behind even with moving ACKs. Test separate devices and simulated
slow rendering before proposing production transport changes. The live relay,
normal direct rooms and compatibility numbers are unchanged.

For a longer run use --finish --frames 27000 --press-a-from 24500 --timeout 1000.
One isolated run finished P2, P1, P3 and all entered Retry at 24,761. During P1
cuts at 21,500 and 24,600, the guests simulated 96/95 and 95/96 ticks. With
concurrent tests a guest advanced only 67/96 during results. The finish script
adds more inputs at 4,800. For the initial controls only, count frames 4,301
through 4,800 separately. Steering lasted 80/80/79 ticks and A lasted 39/38/40.
Investigate brief presses while clients reschedule proposals during catch-up.

## Native Online from Mode Select (user direction, 2026-12-15)

**Online** now sits below **Normal Race** on Mode Select (0x0F). The user moved this
ahead of the remaining slow-host work. Host resilience still blocks a merge.

Mode Select displays six plates at the original 38-unit spacing and scrolls
through eight services. The English labels use runs of letters from the
live Mode Select texture at their original resolution. The sheet lacks a
complete Q and lowercase w. Q uses the rounded D and the leg of R, and w
uses two overlapping v shapes. Player limits are written out in English.
Keep the normal and highlighted tints, the original help bar and the
proportional Player Entry artwork when adding pages.

Race Settings runs inside Mode Select. Choose a limit of two to eight
players for this session, or change the CPU, ring items, Riders Rebuilt,
ring gain, Limit Break, flight and Auto Spin settings. Dashes indicate
rules that require Riders Rebuilt. Back from capacity cancels an edit.
Back from settings returns to the Race Settings row. The settings are
shared with the existing port options. Name editing is available as a scrolling character list.

The native service path now polls the lobby on the game thread. GX gets a copy
of the visible rows. Native rooms set bit 32 of the discovery compatibility
value to separate them from boot clients. Keep the original card writer on the
file-backed slot and switch to an in-memory card at the handoff. Verify actual
save isolation on returning offline. Never call boot_after_render twice.

PC loopback, 2026-12-16. Public host, browse, join, ready and start reached a
race with 3600 matching simulation checksums at delay 5. Another run at delay 2
diverged at frame 858. Compare PADRead and 81A0E7CC initialization relative
to the handoff on both machines. Native seeds at 819BC3F0 and 8183BCF8 use
the shared frame. Different offline histories still need testing. The direct
room test bypasses Mode Select. Native button motion follows the original
sequence 0x1D: the pressed plate is drawn last (on top), and every other row is
hidden once it and the pressed row have reached the top, as the game does; plates
and labels are re-issued row by row with their own draw state (gx_render.c
mode_defer/mode_emit). A new Online page fades in where its rows sit, as the game's
own pages do. Online pages, as the game's (user choice 2026-12-16, tab + five
rows): the pressed plate stays as a title tab in the top row, moved 24 units left
(169 -> 142 px in a 960-wide capture, frames 16-19 after A, the same as Normal
Race); five rows below it scroll. B fades the rows out (cursor bar a frame later),
the tab stays, and slides back right (frames 26-29) only when Mode Select comes
back. Tag bits: ONLINE_OPENING 0x800, ONLINE_CLOSING 0x800000, title 24-27 (0
Online, 1 + service, 15 Player Name; Race Settings on its own page), first row
8-10. PC frame-by-frame comparisons with the game's Normal Race and Story Mode
presses (2026-12-16). Not like the game: the frame around the page's rows (our rows
keep the Mode Select plates) and the header stays Mode Select. Voting still uses
the old panel.

The offline menu uses the original row draw and input callbacks. Online shares the
Normal Race action index until confirmed, so later entries keep their IDs. The label
uses live letter regions from the English menu atlas. Mission Mode unlock changes the
row spacing. Keep this local to offline Mode Select. Online races and replays must
never launch another session.

The first implementation restarts into matchmaking because the room must be agreed
before synchronized frame zero. The regular Switch forwarder consumes online.once
on the next start. Do not restart unrelated titles. The full-screen lobby uses the
port’s portable UI renderer in menu.cpp. It does not yet run as a guest menu task.
The home page separates automatic matching, public browsing, public and code-only
hosting, code entry, settings, LAN and direct connections. Host setup uses
lan_room_limit(). Room chat, returning parties and readiness reuse the existing relay.

PC checks on a loopback relay covered code, public browsing, Quick Race and all
eight ready slots. With the relay unreachable, PC showed an error, retried and
opened Local Network. The relay tests cover reclaiming the same room, releasing a
missing seat and rejoining from a new address. Still test the full party return in game.
Android at 82e4395 showed seven rows with Mission Mode unlocked. Touch opened
Online and Join by Code, cancelled a partial code and restarted offline.

On PC, Online now has its own help in the native English font. Mode Select reads
entry 607 of subfont 0 (0x801AFC9C), while Player Entry uses subfont 1 (0x801AFCA8).
The same messages use different cell orders. Match positions in messages 606–634
to get the larger glyphs and widths, including the digit 8 in 606. Restore the
original pointer on leaving Online. Checked both directions through Story Mode,
Online and Normal Race. Check the new hint on devices. Return straight to Mode
Select on cancel and move more of the pre-race UI to the game’s own assets.
Keep the following design targets for the remaining work.

1. Trace the existing Normal Race row creation, selection, cursor bounds, animation and return
   path. Insert a sibling row using the same draw callbacks, spacing, sound and focus transitions.
   Compose the label with the game’s font. Preserve the existing action IDs and save data.
2. Open a lobby drawn in the game’s menu system. Reuse panel, tab, button prompt and cursor
   textures from the player’s own game at runtime where possible. Keep extracted art out of Git.
   Use the current lobby state and networking functions, with no second matchmaking service.
3. Put Quick race, Browse, Create and Join by code on the first page. Keep LAN and direct
   connections accessible. Show room occupancy, ping, availability and compatible builds in the
   list. Keep join errors beside the room. B returns one step without losing the selection.
4. Inside a room show eight colored seats in the same order as Player Entry, with name, host,
   connection and ready state. Show empty seats up to the host’s limit. Keep rule changes,
   invite code and Start in the room, with controller prompts and touch targets. Use one limit
   for host setup, invitations and admission. Preserve existing lobby features including chat.
5. On Free Race Track Select (0x16), use the game’s eight course pairs. Left/right move by
   pair, up/down choose the alternate, A votes. Draw colored seat badges next to the two
   choices, a countdown, then the winning highlight. Keep private cursor movement local.
   The host draws one valid submitted vote uniformly at random and sends one shared result.
   Count each connected seat once, using its latest vote. A course chosen by three of eight
   voters has a 3/8 chance. Every other voted course remains eligible. Ignore abstentions
   and departed seats. With no votes, keep the current course. Use native Track Select
   throughout, with no voting overlay.
6. Verify cold boot through Online, full and incompatible rooms, leave and rejoin, eight seats,
   race and return to lobby, and B back to Mode Select. Test ordinary offline Normal Race too.
   Keep offline player counts unchanged.


## Relay roadmap (user's plan, 2026-11-28; branch `claude/online-relay`)

Goal (user): online feels native. Launch, pick Online, find players, race: no IP addresses, no codes swapped, no
router setup, no website needed. Decisions: one free server first (Oracle Cloud Always Free, US East); lobby + relay
before four-player online is finished; live counts on the website, launcher and in game; no accounts; LAN and direct
codes stay as alternatives; every line our own (OpenSmash-Ultimate, GPL-3.0, is inspiration only, no code taken).
Nothing goes public (main, release, deployed server) without the user's OK.

| # | Milestone | State |
| --- | --- | --- |
| 1 | Quick wins: docs/MULTIPLAYER.md, in-race connection box, check-digit codes, same-house join of an internet room | implemented, PC-tested (see below); pictures wait for the user's OK |
| 2 | Lobby + relay server (own protocol, up to 4 players, one socket per client, counts-only HTTPS status) | implemented, PC-tested (docs/notes/online-relay.md); not deployed |
| 3 | Four-player online on the relay (main already has the 4P transport, rooms limited by LAN_ROOM_LIMIT 2) | in progress: 3-4P rooms, own picture, departures, ready ticks, stage voting PC-tested (below); hardware and crossplay next |
| 4 | Native online menus: Quick Race, Browse rooms, Create room, Join private room, Direct, LAN | after 3 |
| 5 | Website, README, launcher: headline, three steps, feature cards, one legal line, Online Now box | after the server runs |
| 6 | Speed and reliability: split device, sync, latency, loss, jitter, buffering, relay time; NAT matrix; desync files | ongoing |
| 7 | Later: online achievements and stats (never with Cheats), leaderboards (trust model first), more regions by measured demand, Discord presence (PC), rollback research | roadmap only |

### Milestone 3 notes (2026-11-28, PC only so far)

- **Rooms of up to 4** (`LAN_ROOM_LIMIT` 4, lan_lobby.h): LAN, invite-code and relay rooms all admit 4.
- **One picture per player in 3-player rooms too.** The private four-player work (online-beta.md "Four-player solo
  HUD") switched the solo HUD tasks and the full-screen own camera on only for exactly 4 humans; 3-player rooms
  still enlarged a split-screen quarter (blurry HUD). `netplay_solo_count(n)` (3 or 4) now drives every one of
  those patches (patches.txt), `online_hud_begin`, `online_result_begin` and gx_render.c's `solo_camera`.
  `register_hud_group` registers HUD instances only for the seats in use.
- **Only the own picture is drawn.** `solo_camera_frame` already clipped the other views to an empty scissor; it now
  also leaves their draws out of the frame (about 6,000 of ~8,000 draws per frame in a 4-player Metal City race,
  logged every 600 frames as `[gx] own picture: N draws ... left out`). The game still computes every view (all
  machines must compute the same game); only GPU work is saved. Captures before / after look the same.
- **A guest leaving no longer ends the race for everyone** (rooms of 3-4). The host drops a guest who says goodbye
  (M_BYE) or stops answering (SR_NET_TIMEOUT, 10 s) while at least one other guest remains: from the first frame it
  has not sent yet, that seat's controller is neutral with button bit 0x8000 (`PAD_SEAT_LEFT`, never a real
  button), so every machine and a replay see the departure in the same frame (`seat_left_frame`): banner
  "Player N left. The race goes on." for 5 s, and the racer stands still until everyone else has crossed the line,
  then is handed to the CPU (+0xBC = 1) so the race ends with the leaver last. First try handed it over at once and
  the CPU won the race. The host leaving still ends the session (it is the hub). No protocol change: older guests
  just see a neutral controller (NET_COMPAT unchanged).
- **Back to the lobby** (F1 > Online, PC / Android): "Leave and go back to the lobby" says goodbye, then reopens
  Online. Switch: close the app (the in-game restart is impossible there).
- **Ready ticks** in a relay room: each seat shows "ready / not ready"; guests press I'm ready; the host's button
  reads "Start anyway" until all guests are ready. The relay already carried ready flags (T_READY, ROOM).
- Tests (`tools/test_online_room.py --mode relay`, all copies on one PC, minimized and silent): 4 players and
  3 players, 5,400 equal input/checksum records each; `--leave-at 5000 --finish`: player 4 killed at frame 5,000,
  the three others saw "left" at the same frame and raced to the finish, all checksums equal (results below).
- **Stage voting** (netplay.c `vote_frame`, menu.cpp `vote_box`). Track Select facts (RAM dumps of scripted presses,
  2026-11-28, `SR_MENULOG=1` logs each menu screen): a row of 8 tracks, the cursor stops at both ends; A opens a
  second choice, the track (top) or its pair (bottom); u32 **81A16CA8** = the stage chosen now, 1-16 (pairs k / k+8:
  Metal City / Night Chase, Egg Factory / Ice Factory 11, Digital Dimension / Babylon Guardian 15, SEGA Carnival /
  SEGA Illusion 16 seen; 10, 12-14 by the same rule [likely]); byte **803E0FFE** non-zero while the pair choice is
  open [likely: one run; heap address, check it after a race]. Rule Settings is below the row (Down).
  Voting opens when the session reaches Track Select: each machine's own controller moves its choice (Left / Right
  through 1, 9, 2, 10, ... 16; A votes) and the game hears nothing from it (the host's B still goes back). Guests
  send M_VOTE 8 to the host; the host sends M_VOTES 9 (seconds left, result, every seat's vote) four times a second;
  older builds ignore both. After 15 seconds, or one second once everyone has voted, the host draws
  one connected player's vote uniformly. With no votes the current track stays selected. The host's game then presses for itself every half second, each press chosen from
  what the game shows now (row: Left / Right to the pair, A; pair choice: Up / Down, A) until Track Select closes.
  These are ordinary host inputs, so every machine and a replay load the same track; nothing is written to game
  memory. `SR_NOVOTE=1` turns it off (the host's controller drives Track Select as before).
  Tested: two copies both voting Ice Factory reached Player Entry with stage 11; the 4-player relay harness race
  (everyone votes Metal City) 5,400 equal records. Not tried with a controller by hand yet.
- Racer tags ("1P"-"4P", "COM"): placed per split-screen quarter, so in the one-picture view they float in the
  wrong places (user saw a red COM on the S23 and a blue 3P on the OLED, 2026-11-28). Now left out (gx_render.c
  solo_camera_frame drops draws using the tag sheet texture); placing them properly for one picture is open.
- Hardware race 1 (2026-11-28, Home network, OLED host handheld CPU 1785 / GPU 614.4 / MEM 2133, S23, PC bot killed
  mid-race): 30,236 checksums equal, leaver 3rd, vote ran [confirmed]. Fixed after, PC-checked only: 3-view speed
  trail smear, floating tags, 9.9 s pause on a vanished guest (now 4 s). Race 2 on hardware is next.
- Hardware race 2 (2026-11-29, same setup, OLED handheld CPU 1785 / GPU 614.4 / MEM 2133, build f82f7a99-dirty
  NET_COMPAT 11 on all three; logs `build/hw-m3/race2/`): no mismatch (OLED 44,984 compared vs 2 peers, S23 24,148);
  user: no smear, no floating tags [confirmed]. Vote: OLED track 2, S23 + PC track 1, track 1 loaded. The bot was
  killed at frame 20,988, after both humans had finished (15,868 / 15,931), so this run did not repeat a true
  mid-race leave (race 1 did). Stall: one 3.87 s (OLED) / 3.91 s (S23) frame at 20,990, then the CPU finished the
  leaver, 3rd [confirmed]. fps median 59.9 on all; worst stretches ~47 fps at ~2,400 draws/frame; OLED GPU 5.8 ms.
  The S23 then logged "connection lost" + session end at 24,152 and the OLED log stops near 24,000 without a closing
  line, so the second vote the user saw after results is not in either log [uncertain: log tail not flushed?].
- Hardware race 3 (2026-11-29 retry, same setup and clocks; logs + overlay shots `build/hw-m3/race3/`): bot killed
  in lap 2 at frame 8,830: one 3.86 s (OLED) / 3.92 s (S23) stall, then neutral input [confirmed]. Humans finished at
  29,660 / 31,711; only then did the CPU take the leaver's racer, and it drove its remaining laps: **results came
  ~162 s after the last human finished** [confirmed]. Vote 2 worked (OLED track 2, S23 track 1, random tie pick ->
  track 2). Race B (OLED + S23 only): **the game fell back to the 2-view split on both devices** (netplay.c
  netplay_solo_count is true only for 3-4 humans; ~3,500-5,900 draws/frame, OLED GPU 14-15 ms) [confirmed]. User
  closed the S23 mid-race B: **OLED froze 10.0 s** (2-player rooms have no 4 s seat drop; the 10 s timeout ends the
  session) then raced on offline in the 2-view split; its frozen frame showed the track smeared into blocks (speed
  trail / blur left on, OLED shot_25403) [likely]. Checksums: no mismatch anywhere (OLED 60,716 compared). fps median
  59.5-59.9; one shared 0.5 s spike at frame 23,523 (OLED GX draws 483 ms) [likely]. Start-up: vote result to race
  start ~20 s (race A, after a full 15 s vote because the bot voted last) and ~12 s (race B); network, disc,
  shaders (all specialized; S23 647 pipelines prewarmed in 225 ms) are not the cost: the game's own screens are.
  Logs have no wall-clock times, so finer splits need timestamps [likely].
- To fix (user, 2026-11-29, in order of what they hit):
  - **A leaver's racer becomes a CPU at once** (not frozen until every human finishes; that made everyone wait
    ~2.7 min for results). netplay.c departure path (neutral input -> CPU takeover).
  - **Race start-up is far too slow** ("abysmally slow"): add timestamps to [lobby]/[vote]/stage-load lines, then
    cut screens/waits (vote ends early when everyone has voted; skip Player Entry steps that only wait).
  - **When a room drops to 2 players, keep one picture per device** (no return to the 2-view split; also halves the
    draws) and give 2-player rooms the same short drop as 3-4 (10 s freeze now).
  - **Air tank in the one-picture view**: drawn as one very tall bar down the left edge (Lv box to lap counter) and
    its fill stays at the level-1 size and red-warning point while the level rises (OLED + S23 shots). Our HUD
    stretch of the split-screen gauge, not the game's rules [likely]; fix with the trick ranks below.
  - **Air tank on the S23 not filling fully** (race 2 report): probably the same drawing bug [likely].
  - **Trick ranks placed oddly, too near the screen edge, easy to miss on every screen**: the one-picture view takes
    the game's split-screen solo HUD (gx_render.c solo_camera_frame), so trick-rank sprites keep split-screen
    offsets. Place them for the full picture (same work as the racer tags).
  - **Wish: player markers over other racers' heads with an accurate distance** (user, 2026-11-29): build on the
    racer tag sheet once tags are placed for one picture (gx_texture.c racer tag sheet), distance from racer
    positions.
  - **Wish (gameplay, not online-only): held boost survives a ledge drop** (user, 2026-11-29): when a racer
    holding boost drops off a ledge (not a ramp jump), the boost resumes on landing, and air does not drain while
    falling. Belongs with Hold to boost (runtime/src, SR_BOOSTLOG); needs a way to tell a ledge drop from a ramp.
- Fixes after races 2-3 (4cb2b36, NET_COMPAT 12): leaver = CPU racer at once; own view = the racer this
  controller drives (game_addrs: racer index, not seat); 4 s drop in any race; menu screen + race phase lines with
  times online. PC: 3 copies, leaver at 5,000 raced on as CPU (finished 1st), results right after the humans,
  checksums equal; 2 copies: one 3.9 s freeze then offline, and (next commit) the other racer is a CPU racer.
- Hardware race 4 (2026-11-29, OLED handheld 1785 / 614.4 / 2133 after sys-clk applied ~100 s in; logs
  `build/hw-m3/race4/`): leaver at 22,628 = CPU on that frame, one 3.88 s stall [confirmed]; 2-player race after a
  vote showed one picture per device (user) [confirmed]. Start-up (race C): Track Select vote 7.5 s, **Player Entry
  7.8 s** (14.7 s in race A), loading 2 s: Player Entry + vote are the cost [confirmed by the new time lines].
  New bugs (user): **Retry on the results menu = no HUD except the map on both devices** (S23 shot_52247; the retry
  race never drew the four-view layout: no "own picture" lines, game mode 4 kept; the race is set up by another
  path than the one our solo-HUD hooks catch: study with a scripted PC Retry); **the auto-path spin icon draws in
  the middle of the screen** (an untagged split-HUD element, like the left red air warnings); after the S23 closed
  in a 2-player race the OLED's copy of its racer drove straight (neutral pad): fixed, racers of a finished session
  are CPU racers (PC-tested). Ideas for start-up: keep each player's last character and auto-confirm Player Entry
  after the first race (user to choose), vote 15 s -> 10 s.
- Hardware race 5 (2026-11-30, build 8acde1c, OLED host handheld 1785 / 614.4 / 2133, S23, PC bot; logs
  `build/hw-m3/race5/`): ~299,000 checksums equal on all three [confirmed]. No red bars on the left (user)
  [confirmed]. Retry race: solo HUD registered again and HUD-tagged draws kept (log) [likely: HUD shown; the user
  did not mention a missing HUD]. Bot left mid-race 1 -> CPU at once (3.9 s stall); S23 closed in race 2 -> its
  racer a CPU (user saw it) [confirmed]. Air tank shots: S23 Lv 1 / Lv 2 show a growing capacity mark, OLED Lv 3 the
  whole tube (compare with an offline 1P picture before calling it fixed) [uncertain]. Speed: 3P ~59.5 fps; the
  S23 fell to ~52.5 fps halfway through the long first race and stayed there (it never waited on the others,
  OLED/PC waited 8-16 ms per frame): likely heat [likely]; race 2 ~45 fps on both. Shared hitches at the same
  frames on all three (133,30x ~0.5-0.6 s, 15,99x ~0.45 s) [uncertain cause].
  New from the user: the OLED shows the S23 player's **item capsule icon** and **wrong-way icon** (untagged
  split-HUD pieces, like the spin icon). Decisions: **Player Entry stays as it is**; vote stays 15 s (already ends
  1 s after everyone voted). Wishes: going the wrong way should not respawn you or cost rings (rule change: its
  own option + NET_COMPAT); better performance and less heat on Android (study other recomps); Linux / Steam Deck
  in online crossplay.
- Finding the untagged HUD pieces: `SR_HUDTASK=1` (debug) marks each draw with the first function the current
  guest task (8021C314) calls (cpu.c dispatch -> gx_fifo.c marker XF 0x1078) and logs per 600 frames the untagged
  whole-screen draws by function; `SR_HIDE_TASK=<hex>,...` leaves those out (gx_render.c hudtask_debug). PC 3P
  race: 81818A58 (map, expected), 818201C8 (scene renderer), 818C27A0 (1 draw per frame), 81817BD0 (on and off),
  8181C6A8 / 8181F020 / 8192FCB0 (start of the race).
- Results (PC, 3 copies, checksums equal every run): the **action icons** (blue box, yellow arrow) come from
  the multiplayer scene renderer 818201C8: its racer loops (r29 = racer) at 818203A0, 81820720, 81820A08 and
  81821278 now tag each pass with the racer's seat (netplay.c online_racer_tag): **the other players' icons are
  gone** [confirmed on PC: P3 lost P2's top-right icon]. Not yet proven for the item capsule and wrong-way icons
  (the scripted racers never show them) [likely the same loops]. **Own icon still at its split-screen quarter**
  (P2 top right, P3 left middle); forcing the human count to 1 at 81821660 / 81821894 / 818219D4 did not move it,
  so the spot comes from elsewhere (per-racer view index or a table) [open]. **Trick rank** = task 81817BD0 (one
  per racer, work +0x13 racer, +0x14 state 1-4, +0x10 = 643C00xx, +0x15 = 73; drawn by 81817E10 with a table at
  819E84B4 and work +0x10 / +0x15): its draws are tagged per seat (online_trick_begin), but a P3 capture still
  shows a rank over the Lv box [open: whose rank, and its 1P spot]. Air tank level 2/3: not started on PC.
- Later the same day (PC, all checksums equal; 3P, 4P, 2P regression, 3P leave at 6000): the trick rank is task
  **8181F020** (not 81817BD0: hiding one function at a time showed it). Work +0x0C = racer, +0x00/+0x02 and
  +0x04/+0x06 = its two screen spots, +0x0E = scale, +0x12 / +0x15 = split flags; 1P (offline, SR_TRICKLOG=1):
  419,364 / 114,130, scale 100, flags 0; 3P racer 2: 74,378 / 64,319, scale 50, +12 = 1, +15 = 2. netplay.c
  online_trick_begin (patch 8181F050, end 8181FDD4) writes the 1P values for every racer on every machine and tags
  the draws per seat: **own rank in the 1P spots at full size, the others' ranks hidden** [confirmed on PC].
  NET_COMPAT 13 (HUD task work written). **Own action icon**: racer_tag flag 0x10 (GX_XR_HUD_SEAT bit 4) = placed
  from the racer's split view; gx_render.c solo_camera_frame maps own ones p' = 2 (p - quarter corner) at twice the
  size: the icon now sits over the track feature in the own picture [likely right; compare on hardware]. The
  human-count reads 81821660 / 81821894 / 818219D4 were left as they were (forcing 1 changed nothing visible).
  **Air tank**: rings poked to 45 / 80 (SR_POKEAT) in 3P online and 1P offline: the Lv 2 / Lv 3 capacity marks sit
  at the same height as in the 1P race; only the fill differs (air used) [confirmed on PC: fine].
  **Open, older than these changes**: the 4th copy's picture in a 4P PC room has its HUD pulled in and the race
  timer under the map (also in the old m3-tags-4p capture) [uncertain cause: seat 4 / view 3 placement].
- **Rear-view icons (2026-12-25).** The faces of the racers close behind, on the black ruler at the bottom middle,
  are another piece the one-picture views misplaced (user, 2026-12-24: "around the middle of the screen"). They are
  not a task of their own: the racer tag code draws them in its racer loop, after a racer's head tag, with three
  sprite calls (helper 80008C3C) per HUD kind: solo HUD tag function 8183377C at 81834718 /
  818347DC / 81834938, split-screen tag function 8182DAC8 (called by the 2-player HUD 8182FEEC and the 3-4 player
  HUD 8182B474) at 8182EC78 / 8182ED3C / 8182EEA4. Found with `SR_OVLOG` (2-player draws by viewport) and a
  temporary marker at each sprite call. They come from the racer tag sheet, so both views took them for head tags:
  - **2 players (gx_render.c ownview_frame):** the split HUD draws them inside the player's half viewport (centre
    y -0.508 of the half, x -0.5..0.5, size by distance). 2D in the own half "follows the 3D" (y scale 0.5 about
    the middle), which is right for head tags; the icons landed at y -0.25 of the screen while the ruler, a
    full-screen HUD piece, went to the bottom [confirmed, PC, both seats].
  - **3-8 players (solo_camera_frame):** the seat's solo HUD pass lays them out as in a 1-player race, already in
    the right place; the racer-tag rule then treated them as head tags (twice the distance from the middle, which
    is below the screen, or left out) [likely, from the code]. Seen: no icons at all [confirmed, PC 3 copies: none
    through the countdown, where the fixed build shows them on every seat].
  Fix: their draws carry `GX_HUD_REAR_ICON` (0x20 on the HUD seat marker; netplay.c `hud_rear_icon`, six patch
  points). ownview_frame moves a flagged draw with the ruler (y' = y / 2 - 0.5, own size); solo_camera_frame keeps a
  flagged draw of this seat where it is (other seats' are hidden by their seat as before); wide_anchor keeps
  flagged draws with the middle (an icon slides past the ruler's ends, x up to +-0.5: past the 0.3 dead zone a wide
  mode sent it to the screen's edge). Presentation only (a host marker, no game memory): no NET_COMPAT change.
  The flag is set in every race, offline too (user, 2026-12-25: "Fix offline too"), because the dead-zone jump was
  the same offline: 1-player demo in a 16:9 window, the icon lay over the lap plate at the left edge; now it sits
  by the ruler's end [confirmed, same frames with and without the flag: only the icon's place differs]. Local
  split screen is pixel-identical with and without the flag, icons past the dead zone included [confirmed, 2-player
  demo]. Tests: `SR_REARSHOT=<n>` (a picture whenever an own icon is drawn), `SR_TEST_NOREARFIX=1` (no flag: the
  old picture, same build).
  **Open:** 4 and 8 copies were not run (three test games at most on the PC); seats 5-8 use the same solo HUD pass
  [likely fine, untested].

### Milestone 1 notes (2026-11-28)

- **Connection box** (netplay.c `ping_tick` / `conn_update`, menu.cpp `connection_box`): new race-time messages
  M_PING 6 / M_PONG 7, four times a second to every machine we talk to (older builds ignore unknown types, so
  NET_COMPAT is unchanged; nothing touches guest memory). Round trip = median of the last 5 samples. Colour is
  from lockstep's own limit, not fixed ping bands: margin = input delay x 16.7 ms - RTT (through the host, since 2026-12-10). Red: margin < 0,
  10 %+ of the last 120 frames waited over 3 ms, RTT > 250 ms, or nothing heard for 1.5 s. Yellow: margin under one
  frame, 2 %+ frames waited, or RTT > 150 ms. Green otherwise (4 bars up to 80 ms, else 3). A colour changes only
  after holding 4 samples (1 s). Setting `hide_connection` (Performance page), default shown. Redraws only when
  the shown value changes (5 ms steps).
- **Codes** (inet.c): new codes = the old number + one Damm check digit (11 or 16 digits, groups of 4). Damm
  catches every single wrong digit and every swap of neighbours (tests/inet_code_test.c). Old 10 / 15 digit codes
  still decode. Readers map O to 0, I / L to 1, ignore spaces, dashes, dots. A code is still the host's public
  address: the guide and the lobby say so.
- **Same house, internet room** (lan_lobby.c CODEFIND 12 / CODEHERE 13 on the discovery port 7779): most home
  routers do not loop a packet sent to their own public address back inside (no hairpin NAT), so a joiner in the
  host's house never reached it. The joiner now also broadcasts CODEFIND (the code's IP + port) once a second
  while joining; a host whose own public IP + port match answers CODEHERE with its game port, and the joiner
  switches to the host's home address. Host approval and the session id work as before. Older hosts ignore it.

## Earlier plan (2026-11-21): 3-4 players, Super Sonic online rule, quick chat, stage voting, rematches

Status: the transport and first own-view pass are in the [four-player PC candidate](online-beta.md#four-player-pc-candidate).
The remaining sections preserve decisions from the 2026-11-21 plan and describe future work.

## Ground rules for every phase

- **Determinism first.** Anything that changes game memory runs on game steps from data every machine has
  (synced inputs, the host's fixed settings, values sent in WELCOME). Everything else (chat, votes in flight, the
  lobby, pictures) is presentation-only and never touches guest memory.
- **One phase per branch** from `codex/online-beta` (`claude/online-4p`, `claude/online-chat`, ...), each
  merged only after its tests and the user's OK. **Rollback point** = the last merged phase; every phase can be
  turned off by build flag or setting until accepted.
- **NET_COMPAT** goes up with every change to what the game does in a session (protocol, guest memory, rules).
  Old and new builds then refuse each other with the existing "different online version" message.
- **Compatibility kept:** LAN discovery (SRLB v1), internet codes, the PC launcher's lobby, cross-play
  PC / Switch / Android (Switch 2 when its GPU crash is fixed), 2-player sessions exactly as today.
- **Weak devices:** a feature that costs frame time on Switch 1 / phones has an off switch or a light mode; 4
  players is allowed on capable devices even if a weak one cannot run it (the lobby says so).

## Suggested order (and why it differs a little from the user's list)

1. Finish 2P: stale-code keepalive (done on the branch, needs a device check), LAN regression, docs, zips.
2. Switch 2 online GPU crash (frame ~700): it blocks Switch 2 from every later phase.
3. **Super Sonic online rule**: tiny, independent, lowers risk for all later racing tests.
4. **Session events channel** (new, small): one reliable, ordered host->all message stream inside netplay
   (sequence numbers + acks). Chat, votes, ready flags and "player left at frame F" all ride on it. Building it
   once before 3P avoids three ad-hoc protocols. 2P can use it immediately (chat in 2P is a good first test).
5. 3P networking, then 4P (star through the host).
6. Own full-screen view for 3-4P.
7. Lobby for up to 4 + stage voting (voting needs the events channel and the host-driven Track Select).
8. Quick chat UI and reaction bubbles (the transport exists since step 4; this is mostly UI).
9. Rematch / persistent lobby polish, departures without ending the race.
10. Cross-platform performance, stability and compatibility passes (and before each release: cold Sandbox).

## 1. Super Sonic online rules (online only: no held boost, Ring Replenish at half value)

Facts: `runtime/src/boost_hold.c`. A held boost is armed on the boost's first tick (`boost_hold_tick`,
`g_armed[i] = settings_boost_hold() ? held buttons : 0`); Super Sonic's 350 km/h climb, FOV and extra cost only
run while a hold is armed (`super_racer()`: racer character == GAME_CHAR_SUPER_SONIC).

Plan: when the session has the online rules (`g_online_rules` in netplay.c: set for live sessions and for
recordings made with them, identical on every machine), never arm a hold for a Super Sonic racer. His tap boost,
ring magnet, Ring Replenish, flight option, handling and speeds stay exactly as they are; every other character
keeps hold-to-boost. The check is on the racer, not on buttons, so no remapping or alternative input reaches it.
Expose `netplay_online_rules()`; bump NET_COMPAT. Offline code path: unchanged (the new condition is false).

**Ring Replenish at half value online (user, 2026-11-21: "half the value of everything replenish-wise").** All
of Super Sonic's Ring Replenish gains pass two places in `runtime/src/game_levels.c`: `lv_super_rewards()` (every
reward site: grinding, flying, smashed objects, air boxes, plus the trick landing; for ring-powered gear the game
throws these rewards away, so the whole returned amount is the Replenish part) and the spin-section turn
(`SPIN_FUEL`, about 1.45 rings a turn). Online: both halved (integer halving, the same on every machine). The
offline tuning constants stay as they are; ring magnet, caps and the drain are unchanged. Tests: the same
scripted Super Sonic route offline vs online (`SR_BOOSTLOG=1` `[trick]` lines and his ring count each lap):
online gains are half of offline's for grind, flight, objects, tricks and spin turns; checksums equal.

The boost change only decides whether an already-started boost is *extended*; it never touches how a boost starts, so
the tap boost (the game's own code path) cannot be affected. That is checked, not assumed:

Tests (PC pair online, `SR_BOOSTLOG=1`, scripted inputs, both machines' logs compared):
- **Taps**: Super Sonic taps B repeatedly: every tap boosts exactly as offline (same timer 120, same air cost,
  same boost speed), compared frame by frame with an offline run of the same inputs.
- **Held B**: Super Sonic holds B continuously for 10 s: one boost of the normal length, then it ends; no 350 km/h
  climb, no wider camera, no extra cost, and holding B does not start new boosts (the game needs a fresh press);
  releasing and pressing again boosts normally.
- **X as boost and every input method** (pad, keyboard, touch boost button): same results, since the rule looks
  at the racer, not the button.
- Other characters (e.g. Knuckles) holding B in the same race: hold-to-boost still works.
- Checksums equal through a full race; an online recording replays identically; offline Super Sonic still
  climbs to 350 km/h (regression).

## 2. 3 and 4 players

Plan Mario Kart-style eight-player rooms after the four-player beta is released (user, 2026-11-24).
Carry forward the requirements for independent displays, presentation FPS, and the single-player HUD.

What exists: `MAXP 4` input rings, INPUT packets carry the player number, online menu rules already loop over
`g_ports`, `netplay_view_player()` shows the own half of a 2P split. Limits: one peer address, one
`g_recv_upto` / `g_peer_ack`, one checksum stream, `g_players != 2` refused, lobby `names[2]`.

**Topology: star through the host** (each joiner punches only to the host, so internet codes and the
both-codes fallback keep working per joiner; a full mesh would need N*(N-1)/2 punches and fails more often).
- Joiner -> host: its own inputs + its checksums (as today).
- Host -> each joiner: a bundle per frame range with every player's inputs, sent once the host has all of them,
  plus the host's checksums. Joiners wait only for bundles. Cost: joiner-to-joiner latency = two hops.
- Per-player state on the host: address, acked frame, received-up-to, checksum ring, last-heard time.
- Delay: from the slowest pair: `max over joiners i,j of (rtt_i + rtt_j) / 2` (host to joiner: rtt_i / 2), plus
  2x the worst jitter, as in 2P. Manual - / + stays.
- Checksums: the host compares every joiner against itself; a joiner compares against the host's.
- Handshake: the lobby hands the host a list of approved addresses; WELCOME carries the player number and count;
  the session starts when all have said HELLO (timeout: back to the lobby with a plain message).
- Protocol 6 (bundle message), NET_COMPAT bump. 2P keeps working through the same code (a star with one joiner).

**Benchmark first (no network):** an offline 4-player split race (SR_PADS=4, scripted inputs) on PC, Switch 1
(state mode + clocks), Switch 2, S23: fps, CPU/GPU split. This tells whether 4 views fit on each device. Then 3P.

**Views:** step 1 = the own quarter scaled to the screen (extend the copy-rows trick in `gx_render.c` to rows and
columns; low resolution but cheap). Step 2 = the own quarter laid out full-frame like `ownview_frame` does for 2P
(viewport classes 0-3 instead of top/bottom; HUD moved to the edges). Presentation-only: other quarters' draws
can be skipped on each machine to save GPU (never changes guest memory).

**Departures:** first version: anyone leaving ends the race for all (as now). Later: the host announces on the
events channel "player p is neutral from frame F" with F a little in the future; every machine switches that
player's input to neutral at F (deterministic), the race goes on, the player is dropped at the next menu.

Tests: 3 then 4 PC copies on loopback (two-copy runner extended), a race with all checksums equal; packet loss and
delay injected with a test proxy (`SR_NET_LOSS`, `SR_NET_LAG` on the socket send path, test builds only);
disconnect of a joiner and of the host; desync injection (`SR_NET_TEST_DESYNC`); then PC + OLED + S23 (+ Switch 2).

## 3. Session events channel (supports 4, 5, 7, 8)

`M_EVENT`: host-ordered, numbered, acked, resent; joiners send requests (chat, vote, ready) to the host, the host
re-broadcasts them in order. Small payloads (<= 32 bytes). Two kinds, kept strictly apart:
- **Presentation events** (chat, emoji, votes, ready ticks): drawn by the overlay, never read by game code, never
  written to guest memory. They may arrive at different times on different machines; that is harmless.
- **Game events** (a player becomes neutral, a session rule changes): carry an **effect frame F** chosen by the
  host far enough ahead (> input delay + resend margin, e.g. F = host frame + 2 x delay + 30). Every machine
  applies the event exactly at frame F inside `netplay_latch` (the same place inputs are applied). If a machine
  reaches F without having the event acknowledged, it waits like it waits for missing inputs; it never applies
  it late. Game events are included in the checksummed state's inputs, so a mistake shows up as a desync at once.
Stage voting and rematches need **no** game events: their result reaches the game only as the host's own
generated pad presses, which travel like any other input.
Rate limits are enforced by the host (drops extras), so a modified client cannot spam others.

## 4. Quick chat and reactions

- **Preset messages only**, stored as numbers (message id, emoji id): no free text, no voice, nothing typed.
  Each build shows its own translation of the id; an unknown id is ignored.
- Sets (wheel pages): Greetings & reactions (Hey! / Good luck! / Nice race! / GG! / Well played! / That was
  close! / Wow! / What a finish! / So fast! / Nice trick!), Ready (Ready! / One more race? / Let's go again! /
  Rematch? / Give me a minute! / Be right back!), Leaving (Last race for me! / I have to go! / Thanks for
  playing! / See you next time!), Emoji (😂 😮 🔥 👍 ❤️ 👏 😎 🏁). Emoji are drawn as small textures in the
  Riders Plus overlay style (no system emoji font needed on Switch).
- Input: one button opens a radial/grid wheel (Switch/pads: a free button not used in races, e.g. the right
  stick click or minus; PC: a key + mouse; touch: a small chat button in the corner, tap a choice). Closes on
  choice or after 3 s. Never on START/B/A/X so racing inputs are untouched.
- Display: a bubble next to the sender's name in the lobby; in races a small bubble at the screen edge for 2.5 s
  with the sender's name, never over the centre. Option "Show reactions: on / lobby only / off".
- Spam: 1 message per 2 s per player, at most 5 per 20 s, duplicates within 5 s dropped; enforced by the host.
- Determinism: chat goes on the events channel, is drawn by the overlay only, and never enters guest memory.

## 5. Stage voting (day and night)

Facts: Grand Prix stages 1-16; stage *k* and *k+8* share their song (`docs/notes/music.md`) and are paired
variants of one theme (Metal City 1 / Night Chase 9 [confirmed ids]). Only some pairs are a true day/night
version of the same place (Metal City / Night Chase and Sand Ruins / Dark Desert [likely]); others are different
courses in the same theme [uncertain, to be checked by playing each pair]. The vote screen groups the pairs and
labels a pair "Day / Night" only where that is true; the rest are shown as two normal choices. Current stage: u32 at REL bss + 0x17928. Track Select is menu screen 0x16;
today only the host's pad drives it (`online_rules`).

Plan:
- Voting happens in our overlay while the game sits at Track Select (the game is in lockstep but nothing moves
  there until the host's pad presses). 16 choices in 8 paired cards; pictures are made at
  run time from the player's own disc (the game's track-select thumbnails), never shipped.
- Each player has one vote (changeable until the countdown ends, 20 s); counts or each player's choice shown
  live. Votes travel on the events channel; the host is the only tally.
- Result: most votes wins; ties: the host picks among the tied ones with a random draw and announces the result
  (only the host's choice matters, so no shared random seed is needed). A late or disconnected player's vote is
  simply not counted; duplicates are replaced.
- Applying it: the host's **own pad presses are generated** (cursor moves + A) to pick that stage on Track
  Select. Those presses are the host's inputs, sent to everyone like any input, so every machine loads the same
  stage by construction (no memory poke). Verified by reading the current-stage value on every machine after
  loading (logged; a mismatch would already be a desync).
- Concern: the Track Select cursor layout (grid order, locked stages on a fresh online save) must be read from
  the game's menu work, not assumed; first step is mapping it with `SR_INPUT` runs on PC.

## 6. Rematch and persistent sessions

- The session already continues across races (lockstep never stops between races). After the results, the
  host's pad is the one that matters in the end-of-race menu. Plan: a small overlay "Rematch?" with ready ticks
  per player; when all are ready (or the host presses Start anyway), the host's generated presses choose
  "back to Track Select", where voting starts again.
- Leaving gracefully: "Leave" sends the Leaving preset + a game event (neutral from frame F) and then closes;
  others see "<name> left". First version: leaving during a race ends the race for everyone (documented).
- Later (persistent rooms): dropped players are removed at the next menu; new players cannot join a running
  session (no save states: a joiner's game must start from boot, see docs/ONLINE.md "Joining"); a full room
  restart through the lobby is the way to add someone.

## Technical concerns

- **4 views on weak devices**: unknown until measured; the game runs all 4 viewports' logic on every machine.
- **Star latency**: joiner-to-joiner is two hops; on mobile data this may need 8-12 frames of delay. Rollback
  (ONLINE.md phase 6) is the long-term answer, not in scope here.
- **NAT**: each joiner must reach the host; carrier NATs that change ports for every destination cannot be
  traversed without a relay (seen once in testing; the keepalive fixed a stale-code case, not that one).
- **Menu automation** (voting, rematch) depends on menu layouts and the online save's unlocks; mapped first, then
  automated, with a fallback where the host navigates by hand.
- **Emoji pictures** must be drawn by us (no system emoji on Switch) and fit the overlay style.
- **PC launcher lobby** (launcher/lobby.cpp, SRLB v1, 2 players): needs the same 4-player LIST change or stays 2P.

## Test checklist per phase (minimum)

Protocol tests (`tools/test_online_protocol.py`) extended per phase; PC copies on loopback with checksums through
a full race; packet loss/lag proxy runs; PC + Switch 1 + Android over LAN and over the internet (state mode +
clocks for Switch); offline regression (a normal race and a recording replay byte-identical); LAN regression.

## A guest that falls behind the room (2026-12-25)
- **Seen:** PC host + OLED guest (handheld, CPU 1785 / GPU 614 / MEM 2133 MHz), self-driving, 8 racers with Running
  Gear and an added character (6,000-10,000 draws a frame at the start line, GP thread 19-30 ms a frame). The guest ran
  about 200 frames further behind the host after every race (220, 416, 474 ... 920 frames = 15 s) and never came
  back. Its catch-up was on from frame 785 to the end, but its steps stayed at 60 a second: every picture shown waits
  for the screen. Once it was over 512 frames behind, its checksums arrived outside the window (`RING / 2`) and none
  was compared any more (the host's count stopped at about frame 11,000 of each session); in one of three rooms a
  "games no longer matched" came up at that point.
- **Now** (netplay.c, vi.c, gx_render.c; pictures and pace only, no game state, no protocol change):
  - `netplay_backlog()`: how many confirmed frames a guest has not played yet beyond the input delay.
  - In catch-up it leaves pictures out whatever its draw work, in the menus too: 1 of 2 when over 12 frames behind,
    2 of 3 over 45, 3 of 4 over 90, 5 of 6 over 180 (efb_copy). The catch-up clock is 80 retraces a second, 120 when
    over 90 frames behind (vi.c).
  - Checksums are accepted up to `RING - 64` frames from this machine's frame (was `RING / 2`).
  - The guest logs `[net] frame N: up to X frames behind the room in the last 600 (now Y)` every ten seconds while behind.
- **Results:** PC + PC, the guest slowed with `SR_GPSLOW=6`: up to 230-320 frames behind in a race (500 before), back
  to 1-2 after each; 16,668 of 16,800 checksums compared, all equal. PC + 2 PC guests at full speed, 4 races: no
  "behind" line, every checksum equal. **PC + OLED, 9 races: 100-156 frames behind at each race start, back to 5-8
  within about 1,000 frames, never adding up; 30,501 checksums compared on the console (every frame), all equal**
  [tested, hardware]. While it catches up the console shows 10-30 pictures a second.
- **Still true in this mode:** a device that cannot run the game's steps at 60 a second sees the race late until it has
  caught up (2 s at a race start on the OLED with this content). Leaving out the game's own drawing would change the
  race (docs/ONLINE.md, 2026-11-15), so lockstep cannot do better; the state-sync mode (docs/notes/state-sync.md,
  branch claude/state-sync) is the answer: every machine on its own clock.
- Test aid: a self-driving PC host for a device or for slowed PC copies is described in docs/notes/build-and-test.md
  ("Room starts in a loop"); `SR_GPSLOW=<n>` makes a copy's GP thread n times slower.
