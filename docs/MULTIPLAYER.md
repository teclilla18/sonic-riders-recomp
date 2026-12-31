# Playing online

[← README](../README.md) · [Install guide](INSTALL.md) · [Playing](PLAYING.md) · [Reporting bugs](REPORTING-BUGS.md)

## Find people to race

**[Join the public Race Room chat](https://teclilla18.github.io/sonic-riders-recomp/race-room.html#race-public-title).** Select **Looking for a race** so other players know you’re available. Agree on an open room in chat, then select it in the game.

You can also meet players on the [official Discord server](https://discord.gg/nUuvcCXcRj).

This guide covers v0.16.9. Online play was rebuilt in v0.16.0: your racer answers the moment you press, and a slow device or connection no longer slows the room. Rooms of more than four players are still a **beta** (bugs still exist). Everyone needs **v0.16.8 or v0.16.9** (online version 86): these two race together, but not with v0.16.7 or older.
Online works on Windows PC, Linux / Steam Deck, Android (both apps), Mac, iPhone and iPad. The original Nintendo Switch
can play online again, in rooms of up to four players. Switch 2 is offline only.
The [v0.14.4 guide](https://github.com/teclilla18/sonic-riders-recomp/blob/v0.14.4/docs/MULTIPLAYER.md) covers the previous lobby.

## Open the online lobby

Start the game, then choose **Mode Select → Online**. Two to eight people can race together.
Each person needs a separate device and a working offline installation.

Pick a name on your first visit. Online uses a separate save.

## Choose a race

| Who do you want to race? | What to choose in the lobby |
| --- | --- |
| Anyone | Select **Quick Race** for matchmaking, or pick a room under **Open Rooms**. A room marked **Racing** is in a race; one marked **Version** runs another version of the game. |
| People you met in public chat | Choose **Host Public** and tell the chat your in-game name. Other players can find your room by that name under **Open Rooms**. |
| Invited friends | Choose **Host Private**. Send the room code to your friends, who select **Join by Code**. The server-issued code keeps your network address away from everyone outside the room. |
| Players on your Wi-Fi or router | Select **Local Network**. One person chooses **Host Race** and the others pick that room from the list. |

When everyone is in the room and ready, the host selects **Start Race**.

### Which address do I share?

Most players never need one: use **Quick Race** or a room code. **Enter Address** under **Local Network** is for these cases:

- **Same Wi-Fi, but the race is not in the list:** the host's room shows **Address** with numbers. Type those.
- **A VPN such as ZeroTier or Hamachi:** the host shares the address the VPN program shows for their device. The address in the
  game's room is the home network's, which friends elsewhere cannot use.
- **Your own server or tunnel:** share the name and port that service gave you, such as `play.example.com:12345`. It must
  send UDP to port 7778 on the host's device.

### Add someone between races

If a public room is racing and has a free seat, select **Request to join** to notify the host and racers. Each player can send a request once every 90 seconds. Watch **Open rooms** and select **Join** when the room reopens.

If you need to regroup, return to **Mode Select → Online** and join the host’s room again.

The generated online save starts with the race announcer off.

### Room chat

In an online room, a box on the left edge of the screen always shows how to open the chat and the last messages. It is see-through, and turns solid for five seconds when somebody writes. Turn it off in F1 with **Online chat box**; a new message then shows alone for seven seconds. **Mute chat** hides all messages. Close the chat to resume your controls.

- **PC:** Press **/** (the default key) or double-tap your controller’s **Back** button. The left stick and D-pad both navigate the overlay. Use **Enter** or **Send** to post.
- **Android, iPhone and iPad:** Tap the floating chat bubble on the upper-left edge. Tap **Message the room** to type, then tap **Send**.
- **Switch:** Press **MINUS** twice (**PLUS** on a single right Joy-Con).
- **PS5:** Press the left stick (**L3**) twice.

Press **Start** on a controller to send your draft.

**Keyboard** on PC has a QWERTY layout, a **Caps** toggle, with **Y** for Space and **X** for Backspace on the controller. **Quick chat** sends phrases such as “Good luck!” and “Nice trick!” with one selection.

On Windows, change the **Room chat** key in the launcher's **Controls** page. You can also set `key.CHAT=F8` in `saves/controls.ini` before opening the game. Use `key.CHAT=none` to disable the shortcut.

### Rules in an online race

- **The host's settings count for everyone:** Riders Rebuilt, Hold to boost, Ring Replenish, Super Sonic flight,
  **Limit Break** with its four parts, the **25-ring boost**, **Start with 60 rings** and **Turbulence with Y**. The lobby shows the main
  ones before the race; the F1 menu's Game rules page shows the room's Chaos Emerald numbers during it.
- Every player picks their own character and board. **Auto spin** and **One-tap grind** are each player's own choice.
- Each player starts with their own racer. Music packs are off online.
- **Story Mode:** everybody races, in rooms of up to four players.
  1. The host opens a room and, once everybody is in, picks **Story Mode** and a story on the menu.
  2. **Player Entry** opens before every story race: each player picks a character and gear.
  3. Everybody races in their own full picture. Win and the story goes on; lose and the host answers **Retry?**
  4. The host's START skips the scenes. If a guest leaves, the others go on.
  With five to eight players in the room, only the host races and the others watch.
- With **Riders Rebuilt**, the main roster reaches level 4 at **140 rings** and level 5 at **200 rings**.
- **Super Sonic and Super Shadow** (anyone on the Chaos Emerald) are balanced: they start with **60 rings** (30 if
  the host turned **Start with 60 rings** off), a boost costs **25 rings** (40 if the host turned the **25-ring
  boost** off), and they boost at 270 / 280 / 300 km/h at base, level 4 (**120 rings**) and
  level 5 (**180 rings**). The ring magnet collects rings and trick landings award up to **30 rings** for X rank.
- **Limit Break** brings back the overpowered Super Sonic from v0.9.0. It has four parts, each with its own switch
  (all on by default): **Higher speeds** (up to 240 km/h, boost up to 330, levels at 200 and 300 rings), **Held
  boost** (climbs to 350 km/h), **More ring rewards** (grinding, flying, smashed objects, spin turns, bigger trick
  rewards) and **Cheaper boost** (about 18 rings, as in the original game).

### Faster links between nearby players

In an **Online** room the games also try to reach each other directly, so players who live close together don't
send every message through the server first (for example two players in Europe and our server in the USA).
It happens by itself: when it works, the ping in the room drops. When a
router or mobile data blocks it, the race simply stays on the server, as before. To do this, the players in the
same room learn each other's internet address. Nobody outside the room does.

### Using a direct connection

The optional **Direct Connection** mode connects players without the online server. Its invite code contains the host’s internet address. Share direct codes privately. If a direct connection fails, switch to **Online** and use a private room.

## During the race

A small box at the top left shows the connection:

| What you see | What it means |
| :--- | :--- |
| Green bars | Smooth. The other racers' messages arrive in time. |
| Yellow bars | Messages arrive a little late now and then. |
| Red bars | Messages arrive late. Your own race keeps its speed. |
| `48 ms` | How long a message takes to go to the other device and back. |

The colour changes only after it has held for about a second, so one late message does not flash red. You can
hide the box: settings menu, **Performance**, *Show the connection in online races*.

**No input delay, and nobody slows the room:** every game runs its own race at full speed and tells the others
where its racer is, many times a second. Your racer answers the moment you press, however far away the others are.
You see the other racers a split second in the past. A slow device or connection no longer slows the room, and
nobody plays in slow motion: a device that cannot keep up shows fewer pictures. Boost attacks, bumps, item boxes,
rings, places and results still count the same for everyone. To keep a race smooth:

- Use a wired connection or sit close to the Wi-Fi router.
- On a PC, a lower resolution (1x or 2x) and anti-aliasing off help a slow graphics card.
- On a phone, a lower resolution helps.
- Turn texture packs off for online races (their first loads can pause the game).

**Choosing the track:** at Track Select everyone votes. Press Left / Right to pick one of the 16 tracks and A to
vote. After 15 seconds, or as soon as everyone has voted, the track with the most votes wins (a tie is drawn) and
the game goes there by itself.

**If a guest leaves** a race with at least three players, a CPU can take over that racer. If the host leaves a room of three or more, another player's game takes over as host
and the race goes on. After each race the room goes back to the track vote by itself. To leave, open the settings
menu (F1 on PC) and choose **Return to Main Menu**; the others race on without you.

## If something goes wrong

| What you see | What to do |
| :--- | :--- |
| *Different online version. Install the same Online Beta on both devices.* | Update every device to v0.16.9 (v0.16.8 works with it, v0.16.7 and older do not). |
| *No race answered. Check the address, and that both devices are on the same home network.* | Both devices must be on the same Wi-Fi. A guest Wi-Fi often blocks this: use the main one, or **Enter Address**. The address can be a number (`10.0.0.114`) or a name, with a port if it needs one (`play.example.com:12345`). The host listens on UDP port 7778. |
| *Searching... Ask the other player to choose Host a race.* stays on screen | The host has not started hosting yet, or a guest Wi-Fi blocks the search. Try **Join by address**. |
| *A code has 11 or 16 numbers.* or *One number in that code is wrong.* | A number was mistyped or two were swapped. Check the code with your friend. |
| *That code is not valid.* | The code is not an internet code. Ask your friend to copy it again. |
| *Could not reach your friend's code.* | For a direct connection, try swapping hosts, or use a private room under **Online**. |
| *Your code changed because your network moved the game's port.* | Send the new code. |
| *Your network has two routers (or a mobile network).* | Let your friend host. |
| *Your network changes ports for each connection (strict).* | Let your friend host, and both add each other's codes. |
| *Could not open the game's internet port (UDP 7777 and 7787 are busy).* | Close other copies of the game, then try again. |
| *The host said no.* | The host did not let you in. Ask them. |
| *This race is full.* | Eight players are already in. |
| *Waiting for (name)...* during a race | The other device is late. If it lasts, the session ends by itself after 10 seconds. |
| *Connection lost: a player stopped answering.* | The other device closed the game or lost its connection. Start a new lobby. (With three or more players, the race goes on without that player.) |
| *Desync: the two games no longer match.* | The two races became different. Please [report it](REPORTING-BUGS.md) with the log from **both** devices. |

## Reporting an online problem

Save the log from **each** device before starting the game again: on PC, settings menu (F1), **About**,
**Save a bug report**; on Android, the crash
report the app shows after a crash, or `sonicriders.log` in `Android/data/net.srnative.sonicriders/files`
(`...sonicriders.standalone/files` for the no-PC app). [Reporting bugs](REPORTING-BUGS.md) has the details. Tell us which devices and versions raced, and whether it was the same house or
the internet.

> [!WARNING]
> Logs can contain network details. Internet addresses are shortened in our logs (`203.0.x.x`), but read a log
> before you post it, and **never post a direct connection code**.

More detail for developers: [docs/notes/online-beta.md](notes/online-beta.md) and [docs/ONLINE.md](ONLINE.md).
