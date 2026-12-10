# Playing online

[← README](../README.md) · [Install guide](INSTALL.md) · [Playing](PLAYING.md) · [Reporting bugs](REPORTING-BUGS.md)

## Find people to race

**[Join the public Race Room chat](https://teclilla18.github.io/sonic-riders-recomp/race-room.html#race-public-title).** Select **Looking for a race** so other players know you’re available. Agree on an open room in chat, then select it in the game.

You can also meet players on the [official Discord server](https://discord.gg/nUuvcCXcRj).

Two to four people can race together on Windows, Linux / Steam Deck, Android, Nintendo Switch and Switch 2 (experimental). Each player needs v0.11.0, their own device and a working offline installation.

## Open the online lobby

- **Windows and Android:** open the settings menu (**F1** on PC or the menu button on Android), choose **Online**, then **Open Online**.
- **Linux / Steam Deck:** launch **Sonic Riders Online**.
- **Switch and Switch 2:** start the separate **Sonic Riders Online** app from the Homebrew Menu.

Pick a name on your first visit. Online uses a separate save.

## Choose a race

| Who do you want to race? | What to choose in the lobby |
| --- | --- |
| Anyone | Select **Quick race** for matchmaking, or **Join** beside a race under **Open rooms**. |
| People you met in public chat | Choose **Create a room** and tell the chat your in-game name. Other players can find your room by that name under **Open rooms**. |
| Invited friends | Choose **Private room**. Send the room code to your friends, who select **Join with a room code**. The server-issued code keeps your network address away from everyone outside the room. |
| Players on your Wi-Fi or router | Select **Home network**. One person chooses **Host a race** and the others join from **Races on your network**. |

When everyone is in the room and ready, the host selects **Start race**.

### Add someone between races

If a public room is racing and has a free seat, select **Request to join** to notify the host and racers. Each player can send a request once every 90 seconds. Watch **Open rooms** and select **Join** when the room reopens.

The host can choose **Return to lobby together** in the settings menu’s **Online** tab once the race is over. The same room reopens with the current party, and a private room keeps its code. If your game asks you to reopen **Sonic Riders Online** manually, do it within 90 seconds to reclaim your seat. Once the party is back, wait for the new player before selecting **Start race**.

The generated online save starts with the race announcer off.

### Room chat

The starting lobby shows the latest room message. Select **Room chat** to see the conversation and send a message. During a race, new messages wrap in a small panel on the left for about seven seconds. Close chat to resume your controls, or select **Mute chat** to hide messages.

- **Switch and Switch 2:** Double-tap **Minus** to open chat. With a single sideways right Joy-Con, double-tap **Plus**.
- **PC:** Press **/** (the default key) or double-tap your controller’s **Back** button. The left stick and D-pad both navigate the overlay. Use **Enter** or **Send** to post.
- **Android:** Tap the floating chat bubble on the upper-left edge. Tap **Message the room** to type with your Android keyboard, then tap **Send**.

Press **Start** on a controller to send your draft. On Switch and Switch 2, use **Plus** on a full controller.

**Keyboard** on PC and Switch has a QWERTY layout, a **Caps** toggle, with **Y** for Space and **X** for Backspace on the controller. **Quick chat** sends phrases such as “Good luck!” and “Nice trick!” with one selection.

During play, the latest message appears at the middle left for seven seconds. Longer messages wrap within the preview. Open **Room chat** to read earlier messages.

On Windows, change the **Room chat** key in the launcher's **Controls** page. You can also set `key.CHAT=F8` in `saves/controls.ini` before opening the game. Use `key.CHAT=none` to disable the shortcut.

### Rules in an online race

- **The host's settings count for everyone:** Riders Rebuilt, Hold to boost, Ring Replenish, Super Sonic flight and
  **Limit Break Super Sonic**. The lobby shows them before the race.
- Every player picks their own character and board. **Auto spin** is each player's own choice.
- Each player starts with their own racer. Music packs are off online.
- With **Riders Rebuilt**, the main roster reaches level 4 at **140 rings** and level 5 at **200 rings**.
- **Super Sonic** is balanced: a boost costs **40 rings**, and he boosts at 270 / 280 / 300 km/h at base, level 4
  (**120 rings**) and level 5 (**180 rings**). His ring magnet collects rings and trick landings award up to **30 rings**
  for X rank. **Limit Break Super Sonic** brings back held boost and the
  overpowered Super Sonic from v0.9.0.

### Faster links between nearby players

In an **Online** room the games also try to reach each other directly, so players who live close together don't
send every button press through the server first (for example two players in Europe and our server in the USA).
It happens by itself: when it works, the ping in the room drops and the game picks a shorter input delay. When a
router or mobile data blocks it, the race simply stays on the server, as before. To do this, the players in the
same room learn each other's internet address. Nobody outside the room does.

### Using a direct connection

The optional **Direct code** mode connects players without the online server. Its invite code contains the host’s internet address. Share direct codes privately. If a direct connection fails, switch to **Online** and use a private room.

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

**If someone leaves** a race of 3 or 4, the others keep racing: you see *Player N left. The race goes on.* A CPU takes over
the departing guest’s racer. If the host leaves, the race ends for everyone. To leave yourself: settings menu,
**Online**, *Leave and go back to the lobby* (PC and Android); on Switch, close the app.

## If something goes wrong

| What you see | What to do |
| :--- | :--- |
| *Different online version. Install the same Online Beta on both devices.* | Update both devices to the same version. |
| *No race answered. Check both devices are on the same home network.* | Both devices must be on the same Wi-Fi. A guest Wi-Fi often blocks this: use the main one, or **Join by address**. |
| *Searching... Ask the other player to choose Host a race.* stays on screen | The host has not started hosting yet, or a guest Wi-Fi blocks the search. Try **Join by address**. |
| *A code has 11 or 16 numbers.* or *One number in that code is wrong.* | A number was mistyped or two were swapped. Check the code with your friend. |
| *That code is not valid.* | The code is not an internet code. Ask your friend to copy it again. |
| *Could not reach your friend's code.* | For a direct connection, try swapping hosts, or use a private room under **Online**. |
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
> before you post it, and **never post a direct connection code**.

More detail for developers: [docs/notes/online-beta.md](notes/online-beta.md) and [docs/ONLINE.md](ONLINE.md).
