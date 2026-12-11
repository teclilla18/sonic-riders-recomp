# Your own music

Every stage, the title screen, the main menu and the results screen can play your own songs instead of (or mixed
with) the game's music. **No songs come with the game: add music you own or downloaded yourself.**

Songs can be **MP3, OGG, FLAC, WAV or ADX**.

## On a PC: the launcher's Custom Music page

1. Open the launcher and click **Custom Music** on the left.
2. Click a stage (for example **Metal City**) or a menu.
3. Drag your songs onto the window, or click **Add songs…** and choose them.
4. Press **PLAY**. The songs play from the next race.

That is all. The launcher copies the songs for you (your own files stay where they were) and gets them ready for
the game in the background.

What you see on the page:

- **Shuffle every race** (on for stages): each race picks one of the stage's songs. The same song never plays twice
  in a row.
- **Off / Rare / Normal / Often** next to each song: how often it plays. **Off** never plays.
- **Original game song** is the game's own music. It starts on Rare; set it to Off to hear only your songs.
- With shuffle off, one song plays every time: click **Use this** on the song you want.
- **What plays next** (on the right) shows each song's chance, and **Try 5 races** shows five example races.
- The round button at the left of a song plays it, so you can check it is the right one.
- Right-click one of your songs to remove it.
- The search box at the top finds a stage or a song by name.

## On an Android phone (no PC needed)

1. In the game, open the Riders Rebuilt menu and choose **Music**, then **Add songs**.
   (In the No-PC app you can also tap **Custom Music** on its start screen.)
2. Tap a stage or a menu, then **Add songs…**, and pick your songs. You can pick several at once.
3. Close the game and start it again. Your songs now play.

## On a Switch, Switch 2, Linux or Steam Deck

The first time the game runs it makes a folder for every stage and menu:

```
mods/
  My Music/
    music/
      01 Metal City/
      02 Splash Canyon/
      ...
      Title screen/
      Main menu/
      Results/
```

1. Copy your songs into the folder of the stage or menu you want.
   On a Switch, `mods` is in the game's folder on the SD card (for example `/switch/sonicriders/mods/`).
2. Start the game. Your songs now play there.

## Choosing what plays, in the game

Open the Riders Rebuilt menu and choose **Music**. Pick a stage or menu, then:

- **Shuffle every race**: on or off.
- Each song: press A to step through **Off, Rare, Normal, Often**. The number next to it is its chance.
- With shuffle off: choose the one song that plays.

During a stage's loading screen you can also **hold a direction on the D-pad** to pick song 1, 2, 3 or 4 for that
race.

The Music volume in the menu's **Sound** page also sets the volume of your songs.

## Online races

Your own songs are **not used in online races**: every player hears the game's own music there. This keeps all
players' games exactly in step. Offline everything works as usual.

## Music packs

A music pack is a mod with a `music` folder: `mods/<pack name>/music/<stage or menu>/`. Turn packs on and off on the
Mods page like any other mod. A pack can set its own defaults with a `music.ini` in a stage folder
(`shuffle = on`, `original = rare`, `my song.ogg = often`); your own choices always win.

## If a song does not play

- Check the file type (MP3, OGG, FLAC, WAV or ADX).
- Songs added by hand: use plain letters and numbers in the file name.
- A song that cannot be read, or is longer than about 8 minutes, is skipped and set to Off; the game's own song
  plays instead. The log (`sonicriders.log`) has a `[music]` line saying why.
- The main menu's song keeps playing through the other menus and character select, as the game's own does.
