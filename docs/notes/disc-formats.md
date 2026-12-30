# The disc's file formats (GXEE8P)

What every file on the USA disc is, found with Asset Explorer (`asset_explorer/`, 2026-12-29). All of it is read by structure, not by
fixed offsets. [confirmed] unless marked. Code: the function names in brackets.

## Overview: 1,669 files + the system area

| Files | Kind |
|---|---|
| 1,562 without extension | Packed archive: `80000001`, unpacked size, 0x20 header, then LZ77 bits, MSB first: 0 + 8 = a byte; 1 + 8 distance + 8 length (`unpack`) |
| TSGMS | The same archive, not packed |
| 72 `.ADX` / `.AFS` / 27 `.DAT` / 11 `.SFD` | Music / voice archives / sound banks / movies |
| `_Main.rel`, `opening.bnr`, `SonicR.str`, `NULL.bin` | Program, banner, small helpers |

**Archive** (`archive_parts`): u32 groups; u8 count per group; align 4 (`(groups + 7) & ~3`); u16 first part per group; u16 type per group;
u32 offset per part (0 = empty). A part ends where the next offset starts.

## Parts

- **NGIF** (Ninja for GameCube; chunk sizes little-endian, contents big-endian, pointers from 8 + first size). Chunks: NGOB model, NGTL texture
  names, NGMO node motion, NGMA material motion, NGMT face shapes, NGMM face shape motion, NGCA + NGMC camera, NFN0 the original file name.
- **NGOB** (`read_model`): vertex arrays of 8 bytes each (u16 type, u16 count, pointer): position, normal, colour, uv 1, uv 2, weights. Position type 1
  float, n >= 2: s16 with 2 (n - 2) fraction bits; uv 2: /256, 3: /1024. Materials: kind has 17 bits + one per texture stage; stage flags: 1 / 2
  clamp, 4 / 8 repeat, 10 / 20 mirror in bits 16-21.
- **Joint angles:** the node flags give the order: 0x100 = x, z, y; 0x200 = z, x, y; else x, y, z. The rest pose alone is ambiguous (story scene eyes).
- **NGMO tracks** (40 bytes): flags bits 0-1 frame type (1 float, 2 s16), 0x1C value type (0x10 s16 angle, 8 s32 angle, else float), 0x700 place,
  0x3800 turn, 0x4000 quaternion, 0x38000 size, **0x100000 hide this node (1 = hidden)**. Interpolation 4 = steps, 0x10 = Bezier (two handles per key).
  A few clips hold one key with a negative frame out of order; it is left out.
- **NGMT**: per shape one entry per vertex list; 4 = unchanged, 2 = absolute positions (type 0x109: s16, 14 fraction bits).
- **Texture set** (`texture_set`): u16 count, u16 flag (1: one byte each follows), u32 offsets, names, GCIX + GVRT.
- **Text** (types 411xx, 412xx; `text_table`): u16 sheet width, u8 letters per row at +4, u8 cell at +6, u32 count at +8, offsets. u16 letters: low byte
  = which cell, high byte - 0x40 = width; 0x8000 end, 0x8001 new line, 0x8002 / 0x8003 space. The next texture set is the font.
- **Object list** (type 305 slot 0; `objects_csv`): u16 0x8000, u16 count, then 48 bytes each: u16 **object id = the part type of its model in the
  same archive**, two bytes, two u32, place, turn (degrees [likely]), size (0 = 1 [likely]). After them one u16 per object.
- **Rails** (`01024743`; 201-204): count, offsets; each: segments (from, to, length: 28 bytes), points (12), directions; u16 point count at +28.
- **Path** (`47430000`; 210, 220, 46xxx, 48xxx): points from the offset at +8 up to the one at +12.
- **Collision** (`01010001`; 110, 113, 114): u16 count, 48-byte pieces: centre, radius, strips, points, normals; strips are (1 = strip or 0 = triangles, triangles).
- **Track geometry:** part types 100-109 and 160-169, already in world position, sky 13x. Pieces without NGTL share the last texture set of their group.

## File names

`<n>` track n (1-16), `M` 3-4 players, `V` 2 players, `M<n>` Mission Mode, `TG<n>` Tag, `SVR<n>` Survival; `S<n>F` story scene n's actors, `S<n>S<k>F` its
moves (`f1_cut02_snc` belongs to `snc`), `J` the Japanese one; `P<letter><model>` racer on a gear, `P<letter>O/B/S/P` moves on board / bike / skates /
Opa Opa, `MO/MB/MS` shared moves, `ME` Eggman's; `S<n>L<E F G I J S>` scene texts per language.

## Sound and movies

- **ADX** type 3, 4-bit, 18-byte frames: scale = (value & 0x1FFF) + 1; the two filter terms are shifted separately (identical to a reference decoder).
- **Sound banks** (`gcaxDTPK`): table at the offset at 0xB8: count - 1, then 0x44 bytes: data offset, loop start, end, 16 coefficients, +0x3A kind (bits 4 / 1:
  0 DSP ADPCM, 4 16-bit, 5 8-bit), +0x3C rate, +0x40 bytes. **+4 is the loop start, not a kind**: `tools/zg_voice.py` skips looped sounds because of that.
- **SFD**: MPEG-1 program stream, video E0, ADX C0. ENDING, OPENING, STORY and TITLE_G store block DC with 11 bits (the encoder writes `IDCPREC` ... `3`
  into the user data); a plain MPEG-1 decoder shows garbage. They have no sound of their own (`OP_E.ADX` etc.).

## Riders Rebuilt's own files (`asset_explorer/core/extras.cpp`; little-endian)

- `.rrskate` (`RSK2`): skeleton signature, bone count (21), clip count, bone numbers; per clip: frames, fps, local quaternions, then body heights (added to joint 3's y).
- `.rrdrift` (`RDR1`): 6 clips of 65 numbers a frame: hip place, 8 world turns, 10 limb directions; put on the skeleton as `drift_pose` in rr_run.c does.
- `.rrpose` (`RSC1`): per joint a world turn and an extra move. `.rrfx` (`RFX1`): pictures, meshes, layers of 96 numbers (1 = mesh, 2 = picture).
- `.rrsnd` (`RBS1`), `.rrjetfx` (`AJF1`), `.rrjets` (`AJT1`): sounds, the jets' picture and places. `.pack`: a racer archive as on the disc; texture names end in `.gvr`.

## Not worked out

Screen layouts (`028001E0`, 76 parts), particle settings (33xxx, 564), lights and fog (305 slots 1-2, 146), rails-like tables (42010, 42011, 11031...; 64), object
settings (`O2DS`, 24), small tables (120, 121, 300, 301, 304, 306, 2130, 9000, 42013: 280 parts).
