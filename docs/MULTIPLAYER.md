# Playing online

[← README](../README.md) · [Install guide](INSTALL.md) · [Playing](PLAYING.md) · [Reporting bugs](REPORTING-BUGS.md)

<p align="center"><img src="images/v0.10.0/online-crossplay.jpg" width="80%" alt="Sonic on his Extreme Gear above Metal City, with the words Online Crossplay"></p>

Race a friend on **Windows PC, Nintendo Switch (original, Lite, OLED) and Android (64-bit)**. Any of them can race
any other. An online race has **2 to 4 players** (3 and 4 players are tested on PC so far). With 3 or 4
players, each device shows only its own racer, full screen.

Not online yet: Switch 2, iPhone / iPad, Linux / Steam Deck.

Looking for someone to race? Ask in the [Race Room](https://teclilla18.github.io/sonic-riders-recomp/race-room.html).

> [!IMPORTANT]
> **Internet invite codes contain the host's internet (IP) address.** Send a code only in a private message, to
> someone you trust. Never post it in a public chat, an issue or a picture. The newer, easier-to-read codes are
> still the same address written differently: they are **not** more private. A server that hides addresses is
> being built.

## Choose how to play

| Where are you? | What to pick | What you need |
| :--- | :--- | :--- |
| **Same house** (same Wi-Fi or router) | The host picks **Host a race**. The other player picks the race from the list. | Nothing else. |
| **Different homes** | The host picks **Host an internet race** and sends the code privately. The friend picks **Join with a code**. | Usually nothing. Some routers need the friend's code too ([below](#if-your-friend-cant-get-in)). |
| **Same house, but you got an internet code** | Type the code as usual. The game also looks for the host on your home network (new in this version). | If it still fails, use **Host a race** instead. |

## Before you start

1. **Both players install the same version.** Different versions refuse to connect, with the message
   *"Different online version. Install the same Online Beta on both devices."*
2. **Each device uses its own copy of the game**, set up from your own Sonic Riders disc.
3. **Check that the game works offline first.**

## Start online

- **PC and Android:** open the settings menu (**F1** on PC, the menu button on a phone), go to **Online** and press
  **Open Online**. The game restarts into the online lobby. Your offline save is kept.
- **Switch:** start **Sonic Riders Online** from its own icon on the HOME menu (or from the Homebrew Menu).

The first time, pick a name. Only this name is shown to other players.

## Host and join

**Same house**

1. The host picks **Host a race**. The screen says *"Waiting for a player to join..."*
2. The other player waits on **Races on your network** and picks the host's race, then **Join**.
3. If the race does not appear, pick **Join by address** and type the address shown on the host's screen
   (it looks like `10.0.0.114`).

**Different homes**

1. The host picks **Host an internet race**. After a moment the screen shows an invite code like
   `1234-5678-901`.
2. The host sends the code **privately** to the friend.
3. The friend picks **Join with a code** and types the numbers. Letters that look like numbers are forgiven
   (O is read as 0, I or L as 1), and spaces or dashes do not matter.
4. The host sees the friend's name and presses **Let them in**.
5. The host picks **Start race**.

### Rules in an online race

- **The host's settings count for everyone:** Riders Rebuilt, Hold to boost, Ring Replenish, Super Sonic flight and
  **Limit Break Super Sonic**. The lobby shows them before the race. The host chooses the track.
- Every player picks their own character and board. **Auto spin** is each player's own choice.
- **No CPU racers** online: only the players race. Music packs are off online.
- **Super Sonic** is balanced: he boosts at 270 / 280 / 300 km/h, a boost costs **50 rings**, he gets rings back only
  from his ring magnet and from tricks, and he has no held boost. **Limit Break Super Sonic** brings back the
  overpowered Super Sonic from v0.9.0.

### If your friend can't get in

Some home routers block a friend who knocks first. Then:

1. The friend reads the code on **their own** screen and sends it to the host.
2. The host picks **Add friend's code** and types it.
3. Both keep the lobby open: the two games open the way through both routers at the same time.

If it still does not connect, swap: the friend hosts and you join. Mobile networks and some internet providers
share one address between many customers; those cannot reach each other without the server that is being built.

## During the race

A small box at the top left shows the connection:

| What you see | What it means |
| :--- | :--- |
| Green bars | Smooth. The other player's moves arrive in time. |
| Yellow bars | Close to the limit. The race may slow down for a moment now and then. |
| Red bars | Moves arrive late, so the race slows down to wait for them. |
| `48 ms` | How long a message takes to go to the other device and back. |
| `4f` | Input delay: your button presses count 4 frames (about 67 ms) later, so both games stay the same. |

The colour changes only after it has held for about a second, so one late message does not flash red. You can
hide the box: settings menu, **Performance**, *Show the connection in online races*.

**Why the whole race slows down:** both games must run exactly the same race. If one device is slower, or its
messages are late, the other one waits for it. To keep a race smooth:

- Use a wired connection or sit close to the Wi-Fi router.
- On a PC, a lower resolution (1x or 2x) and anti-aliasing off help a slow graphics card.
- On a phone, a lower resolution helps.
- Turn texture packs off for online races (their first loads can pause the game).

**Choosing the track:** at Track Select everyone votes. Press Left / Right to pick one of the 16 tracks and A to
vote. After 15 seconds, or as soon as everyone has voted, the track with the most votes wins (a tie is drawn) and
the game goes there by itself.

**If someone leaves** a race of 3 or 4, the others keep racing: you see *Player N left. The race goes on.* Their
racer stops and places last. If the host leaves, the race ends for everyone. To leave yourself: settings menu,
**Online**, *Leave and go back to the lobby* (PC and Android); on Switch, close the app.

## If something goes wrong

| What you see | What to do |
| :--- | :--- |
| *Different online version. Install the same Online Beta on both devices.* | Update both devices to the same version. |
| *No race answered. Check both devices are on the same home network.* | Both devices must be on the same Wi-Fi. A guest Wi-Fi often blocks this: use the main one, or **Join by address**. |
| *Searching... Ask the other player to choose Host a race.* stays on screen | The host has not started hosting yet, or a guest Wi-Fi blocks the search. Try **Join by address**. |
| *A code has 11 or 16 numbers.* or *One number in that code is wrong.* | A number was mistyped or two were swapped. Check the code with your friend. |
| *That code is not valid.* | The code is not an internet code. Ask your friend to copy it again. |
| *Could not reach your friend's code.* | Ask your friend to add **your** code ([above](#if-your-friend-cant-get-in)), or swap who hosts. |
| *Your code changed because your network moved the game's port.* | Send the new code. |
| *Your network has two routers (or a mobile network).* | Let your friend host. |
| *Your network changes ports for each connection (strict).* | Let your friend host, and both add each other's codes. |
| *Could not open the game's internet port (UDP 7777 and 7787 are busy).* | Close other copies of the game, then try again. |
| *The host said no.* | The host did not let you in. Ask them. |
| *This race is full.* | Four players are already in. |
| *Waiting for (name)...* during a race | The other device is late. If it lasts, the session ends by itself after 10 seconds. |
| *Connection lost: a player stopped answering.* | The other device closed the game or lost its connection. Start a new lobby. (With 3 or 4 players, only the host leaving ends the race.) |
| *Desync: the two games no longer match.* | The two races became different. Please [report it](REPORTING-BUGS.md) with the log from **both** devices. |

## Reporting an online problem

Save the log from **each** device before starting the game again: on PC, settings menu (F1), **About**,
**Save a bug report**; on Switch, `switch/sonicriders/sonicriders.log` on the SD card (the Online app writes there too); on Android, the crash
report the app shows after a crash, or `sonicriders.log` in `Android/data/net.srnative.sonicriders/files`
(`...sonicriders.standalone/files` for the no-PC app). [Reporting bugs](REPORTING-BUGS.md) has the details. Tell us which devices and versions raced, and whether it was the same house or
the internet.

> [!WARNING]
> Logs can contain network details. Internet addresses are shortened in our logs (`203.0.x.x`), but read a log
> before you post it, and **never post an invite code**.

More detail for developers: [docs/notes/online-beta.md](notes/online-beta.md) and [docs/ONLINE.md](ONLINE.md).
