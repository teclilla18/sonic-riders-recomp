# Your own music: the easy guide

Every stage, the title screen, the main menu and the results screen can play your own songs, instead of the game's
music or mixed with it. **No songs come with the game:** add music you own or downloaded yourself.

![Three steps: get your songs, add them, race.](images/music/overview.svg)

**Jump to your device:** [PC (Windows)](#pc-windows) · [Android](#android) · [Switch](#switch) ·
[Switch 2](#switch-2) · [Linux and Steam Deck](#linux-and-steam-deck) ·
[Choose what plays (in the game)](#choose-what-plays-in-the-game) · [Online races](#online-races) ·
[Something's wrong?](#somethings-wrong)

---

## Before you start

1. Songs can be **MP3, OGG, FLAC, WAV or ADX**. The game converts them by itself the first time.
2. Songs up to about **8 minutes** work. Longer ones are skipped.
3. Each stage or menu can have as many songs as you like. With several, the game **shuffles**: each race picks one,
   and the same song never plays twice in a row.
4. Your songs replace the game's music only where you add them. Everywhere else the game's own music plays.

---

## PC (Windows)

The launcher does everything for you.

![The launcher's Custom Music page: 1 Custom Music, 2 pick a stage, 3 Add songs, 4 how often, 5 PLAY.](images/music/pc-launcher.svg)

1. Open the **Sonic Riders** launcher (the shortcut you use to play) and click **Custom Music** on the left.
2. Click a stage (for example **Metal City**) or a menu (**Title screen**, **Main menu**, **Results**).
3. Click **Add songs…** and pick your songs. You can also drag songs from a folder onto the window.
   Your own files stay where they are: the launcher copies them.
4. Optional: set each song to **Off, Rare, Normal or Often** (see below).
5. Press **PLAY**. Your songs play from the next race.

Tip: the round **▶** button in front of a song plays it, so you can check it's the right one.

### Choose how often each song plays

![Shuffle, the Off to Often buttons and the What plays next panel.](images/music/pc-chances.svg)

1. **Shuffle every race** (on for stages): each race picks one of the songs.
2. **Off / Rare / Normal / Often** next to each song: how often it comes up. **Off** never plays.
   **Original game song** is the game's own music. It starts on **Rare**; set it to **Off** to hear only your songs.
3. **What plays next** (on the right) shows each song's chance. **Try 5 races** shows five example races.

- With shuffle off, one song plays every time: click **Use this** on that song.
- To remove a song, right-click it.
- The search box at the top finds a stage or a song by name.

---

## Android

### In the game (both apps)

![Android: open the menu, Music, Add songs, pick a stage, Add songs, choose files, restart.](images/music/android.svg)

1. Start the game and open the **Riders Rebuilt menu** (the button at the top left of the screen, or hold Back on a
   controller). Choose **Music**.
2. Tap **Add songs**.
3. Tap the stage or menu you want.
4. Tap **Add songs…**.
5. Pick your songs. You can pick several at once.
6. Close the game and start it again. Your songs now play.

To remove a song, open its stage in the same screen and tap **Remove** next to it.

### No-PC app: also on the start screen

![The No-PC app's start screen with its Custom Music button.](images/music/android-nopc.svg)

The No-PC app has a **Custom Music** button on its start screen. It opens the same screen as above.

---

## Switch

The game makes a folder for every stage and menu the first time it starts. You put your songs in those folders.

![The folders: mods, My Music, music, then one folder per stage and menu.](images/music/folders.svg)

![Switch: put the SD card in the PC, open the folder, copy your songs.](images/music/switch-sd.svg)

1. **Start the game once** on the Switch, then close it. This makes the folders.
2. Turn the Switch off and put its **SD card in your PC** (or copy over the network with an FTP app, if you use one).
3. On the SD card, open `switch` → `sonicriders` → `mods` → `My Music` → `music`.
4. Open the folder of the stage or menu you want, for example **`01 Metal City`** or **`Main menu`**.
5. Copy your songs into it.
6. Put the card back in the Switch and start the game. Your songs now play.

## Switch 2

The same as the Switch, in the Switch 2 app's folder: on the SD card open `switch` → `sonicriders-switch2` → `mods`
→ `My Music` → `music`, then the stage or menu folder. Start the game once first so the folders exist.

## Linux and Steam Deck

1. Start the game once, then close it. It makes the folders.
2. In the game's folder (where you installed it) open `mods` → `My Music` → `music`.
3. Open the folder of the stage or menu, for example **`01 Metal City`**, and copy your songs in.
4. Start the game. Your songs now play.

On a Steam Deck you can do this in **Desktop Mode** with the Dolphin file manager.

---

## Choose what plays (in the game)

Every device, the PC too, has a **Music** page in the Riders Rebuilt menu.

![The in-game Music page: the list of stages, then a stage's shuffle and song settings.](images/music/in-game.svg)

1. Open the menu (hold **F1** on a PC, hold **Back / View** on a controller, hold **−** on a Switch, the top-left
   button on a phone) and choose **Music**. You see every stage and menu that has songs of yours.
2. Pick one. **Shuffle every race** turns shuffle on or off.
3. Under **How often each song plays**, press **A** on a song to step it through **Off › Rare › Normal › Often**.
   The number next to it is its chance. With shuffle off, choose the one song that plays.

Changes apply the next time the music starts. The **Music** volume on the **Sound** page also sets the volume of
your songs.

### Pick a song for one race with the D-pad

![Hold a direction on the D-pad while a race loads to pick one of the first four songs.](images/music/dpad.svg)

While a stage is loading, player 1 can **hold a direction on the D-pad**: that race plays one of the stage's first
four songs instead of the shuffle's pick.

---

## Online races

Your own songs are **not used in online races**: every player hears the game's own music there. Every player's game
must read exactly the same data, so songs that only one player has would break the online race. Offline
everything works as usual.

---

## Music packs (for sharing)

A music pack is a mod with a `music` folder: `mods/<pack name>/music/<stage or menu>/`, with the same folder names
as `My Music`. Turn packs on and off on the **Mods** page like any other mod. A pack can set its own defaults with a
`music.ini` in a stage folder (`shuffle = on`, `original = rare`, `my song.ogg = often`). Your own choices always
win.

---

## Something's wrong?

| What you see | What to do |
|---|---|
| My song doesn't play | Check the file type (MP3, OGG, FLAC, WAV or ADX) and that it's in the right stage's folder. On Android, close and restart the game after adding songs. |
| A song is skipped and set to Off | It could not be read, or it is longer than about 8 minutes. The game's own song plays instead. The game's log (`sonicriders.log`) has a `[music]` line saying why. |
| A song added by hand doesn't show up | Use plain letters and numbers in the file name, and put it directly in the stage folder (not in a folder inside it). |
| No `My Music` folder on my Switch / Linux | Start the game once and close it; it makes the folders. |
| The menu song keeps playing on character select | That's normal: the main menu's song keeps playing through the other menus, like the game's own. |
| No custom music online | That's on purpose, see [Online races](#online-races). |

Still stuck? Ask on [Discord](https://discord.gg/nUuvcCXcRj) or [open an issue](https://github.com/teclilla18/sonic-riders-recomp/issues).
