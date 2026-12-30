# Asset Explorer

<img src="../asset_explorer/art/logo.png" width="180" align="right" alt="Asset Explorer logo">

A small Windows app that takes your own Sonic Riders disc apart. You get the **tracks, racers, gears and objects as 3D models, the
pictures, the music, voices and sounds, the movies and the game's numbers** in formats that normal programs open.

It is a separate app. You don't need Riders Rebuilt to use it, and there is nothing to install.

## How to use it

1. Right-click the zip, pick **Extract All**, and open **Asset Explorer.exe**. If Windows says *"Windows protected your PC"*, press **More info**, then **Run anyway**.
2. Press **Choose the file...** and pick your Sonic Riders disc image (`.iso`, `.gcm`, `.rvz` or `.wia`). Dropping it on the window works too.
3. Press **Choose the folder...** and pick where the files should go.
4. Leave everything ticked, or untick what you don't want.
5. Press **Take it all out**. When it is done, press **Open the folder**.

Everything together needs about 6 GB. It takes one to a few minutes; the movies take the longest. **Stop** works at any time and keeps what is finished.

> The files are from your own disc and for your personal use. Please don't share or upload them.
> Everything stays on your computer, and your disc image is never changed.

## What you get

| Folder | What is in it |
|---|---|
| `Tracks` | A folder for each track: the track as a 3D model, once empty and once with its objects in place, then the objects, pictures, collision, rails and lists |
| `Racers` | Every racer on every Extreme Gear, and their animations |
| `Story scenes` | The actors and places of the story scenes, with their movements and faces |
| `Menus and other` | Menu pictures, and the game's texts as pictures you can read |
| `Sound` | Music, voices and sound effects (WAV) |
| `Movies` | The videos (MP4) |
| `Riders Rebuilt` | What this project added: Black Shot, Black Shot II, Flame Lance and Psychic Wave, the Running Gear with its running, skating and drifting moves, Shadow's wings, boost effects, the voices of Silver and Blaze. Credits are next to each one |
| `Data` | Extreme Gear and racer numbers (open in Excel), words found in the program |
| `Disc files` | Every file exactly as it is on the disc |
| `Unpacked parts` | The pieces inside the packed files, in the game's own formats |

**`index.csv`** lists every single thing on the disc: where it was, which file it became, where its original is, or why it could not be converted.

### Silver and Blaze

The Riders Rebuilt game builds their bodies from your own Zero Gravity disc, so they can't come with this app. If your game has them, press
**Add my Riders Rebuilt folder...** and pick the folder your game is in. Then you get them as 3D models too.

### Using Riders Rebuilt's extras

They were made by the people named in the `CREDITS` files next to them. Ask them before you use their work elsewhere.

## Opening the files

- **3D models (`.glb`)**: [Blender](https://www.blender.org) (free): *File > Import > glTF 2.0*. Tracks are big: press *Home* to see all of it,
  and set *View > Clip End* (press `N`) to 10000 when parts are cut off. Switch the view to *Material Preview* to see the pictures.
- **Animations** are inside the same `.glb`. In Blender, pick one in the *Action Editor*.
- Racers have several hands that take turns. The ones not in use are folded away; the shape key **Hidden** brings them back (set it to 0).
- **Lists (`.csv`)** open in Excel or LibreOffice.

## Questions

**A folder seems to miss a picture or a sound.** The same thing is often on the disc many times. It is written once; `index.csv` says where.

**"This is not Sonic Riders for the GameCube."** Pick the GameCube game, not another one. The app is made for the American disc; other versions and changed copies are tried too.

**"This copy is not complete."** Your disc image is cut off. Dump the disc again, or copy the file again.

**There are no movies.** Windows "N" editions have no video encoder. Install Microsoft's free *Media Feature Pack*. The original movie files are in `Disc files`.

**What can't be converted yet?** Positions of menu pictures, the numbers for sparks, smoke, lights and fog, and a few small tables. They are kept in the game's own format in `Unpacked parts`.
Moving textures (flowing water, blinking signs) and camera paths come as numbers (`.json`), because `.glb` has no place for them.

**"Riders Rebuilt's own extras" can't be ticked.** The folder `Riders Rebuilt content` has to stay next to the app. Extract the whole zip again.

**Does it run on Mac, Linux or phones?** Not yet: Windows 10 and 11 only.
