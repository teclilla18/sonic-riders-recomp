Sonic Riders for PS5 (unofficial port of teclilla18/sonic-riders-recomp)
=======================================================================

This folder goes to /data/homebrew/PPSA99280/ on a PS5 that runs homebrew (kstuff, and ShadowMountPlus to show it
on the home screen). It was built on your own PC from your own disc: eboot.bin holds the game's code, translated
from that disc. Keep it to yourself.

Your disc image
  Copy your Sonic Riders (USA) disc image into this folder as SonicRiders.iso (any name ending in .iso works;
  the largest one is used). It must be the clean 1.4 GB dump the build checked: no RVZ, CISO or trimmed images.
  Without it the game shows a notification and closes.

Controls (DualSense)
  Cross / Circle / Square / Triangle = A / B / X / Y     Options = START
  L2 / R2 = L / R (press fully to click, as on a GameCube)  R1 = Z
  Left stick = control stick     Right stick = C-stick     D-pad = D-pad
  Touch pad click = the settings menu (L1 / R1 change its tabs, Circle goes back)
  More players: sign in a user on each extra controller (players 2 to 4).

Files that come with the game
  running-shoes, achievements and the .glb / .rr... files hold the Running Shoes, boost effects and achievement
  pictures. Keep them beside eboot.bin.

Files the game makes here
  saves/card_a.raw     the memory card (your saves)
  settings.ini         the settings menu's choices
  sonicriders.log      this run's log (sonicriders.prev.log: the run before)
  env.txt              optional: KEY=VALUE debug switches, one per line (see NOTES.md in the source)

Your saves stay in the game's folder: updating the game never touches them. The card is the same file the
PC and Switch versions use (saves/card_a.raw there), so it can be copied between them over FTP.

Online: Mode Select > Online. Typing a name opens the PS5's keyboard. Everyone in a room needs the same
version of the game (v0.15.7).

Picture: settings menu > Display: resolution up to 4x, sharpening, bloom and colours.
Not on the PS5: the PC's extra picture effects, custom sky panoramas, leaderboard uploads.
