# Modding toolkit

Open **Models** in the Windows launcher to browse the full-detail racer packs found on the linked disc. **Choose disc** accepts a GameCube ISO or GCM. The character and gear lists reflect discovered packs. Filter the list, select a row, drag to orbit the preview, and scroll to zoom. **Export GLB** runs the same hidden game mode as the command below. After each export, **Open folder** reveals the saved file. **Open exports** reveals the last saved file, or opens the Exports folder before the first export. The game folder holds `Exports/Characters`, `Exports/Gear` and `Exports/Stages`. Files use the menu names. Animation clips go under `Exports/Characters/<Name>/animations` and use the motion set and clip number.

The viewer uses the game build next to the launcher. Gear parts are identified by a separate low branch in the racer model when the format supports the split. Packs with a geometry layout the reader cannot identify report an error in the page.

The Windows game executable has a hidden exporter for racer model packs from the same USA revision of the disc used by the game. Run it from the game worktree with the player's own disc image available. It exits after export. It starts before the renderer, audio, controller polling, and save loading. A normal launch follows the regular game path.

Set `SR_EXPORT=<asset>,build/modkit-test`, where `<asset>` is a path in the disc filesystem. Optionally add `#node=N` to export just the geometry assigned to a node, or `#without-node=N` to export the rigged model with that geometry omitted. Use `#racer` or `#gear` for the same automatic split used by the launcher. The exit code is 0 on success and 2 for an invalid request or an unsupported pack. The GLB embeds the textures and includes the bind-pose skin for a rigged export.

Open the result with Blender's glTF importer. Keep development exports, validation reports and reference captures in the ignored `build/modkit-test/` directory. The viewer and exporter show one hand pose on each wrist. They use the disc’s single enabled pose where it exists. If several are enabled, they prefer the third pose when enabled and otherwise use the first enabled pose. If all six are disabled in the bind data, they use the third pose. Alternate meshes are separate named nodes such as `hand_L_pose_1` with their scale set to zero. In Blender, set an alternate’s scale to 1 to reveal it. The initial format support covers indexed GX racer meshes, their rigid and weighted skinning, and non-paletted textures. Materials carry the base texture, the game's diffuse colour as `baseColorFactor` (scaled so the game's usual 0.75 grey reads as white; plain-colour parts always get an explicit factor) and its see-through amount (alpha below 1 switches the material to BLEND, as for the coloured goggle lenses). The raw ambient, diffuse, specular, power, alpha and every texture stage with its GX flags are kept in the material's `extras.riders_material`; extra stages (a shine layer on some gear) are embedded as images too. Material records are 23 words (flags, ambient RGB, alpha, diffuse RGB, specular RGB, power, ...) followed by 5 words per texture stage (`0x400cXXXX` flags, texture). None of the 17 stock racer packs has vertex colours. Per character (racer only): one image for NiGHTS, AiAi, Ulala, Amy, Rouge and Shadow; two for the other eleven. Every character's fur and skin are in its 128 x 128 texture. The first editable export is Sonic’s Shoes.

## Edit Sonic’s Shoes

1. Open **Models → Gear → Sonic's Shoes** in the Windows launcher. Click **Export GLB** to save `Exports/Gear/Sonic's Shoes.glb` next to the game. The pair includes the full tongue and collar. Export a fresh copy if you have an older GLB with clipped uppers.
2. In Blender, import the file with **File → Import → glTF 2.0**. Select both shoes, switch to **Edit Mode**, and move or reshape the existing vertices. Keep both object names, both UV maps and all faces. The second UV map carries the IDs that attach edits to the original vertices. Move overlapping vertices together where the shoe material changes.
3. Select the two shoes in Object Mode and export with **File → Export → glTF 2.0**. Set the format to **glTF Binary (.glb)** and enable **Selected Objects**. Save as `mods/My Shoe Edit/gear/Sonic's Shoes.glb` in the game folder. One GLB is enough to register the pack. Leave mesh compression off.
4. Restart to load changes once the build has the Sonic’s Shoes replacement hook. Disable the pack in Mods and restart to restore the stock shoes.

This first pass applies position edits to both shoes. It uses the original materials, UVs, normals, triangle layout and rig. A file with missing vertex IDs, different faces or inconsistent edits across a shared vertex falls back to stock. The last enabled pack with the file in `mods/mods.ini` takes precedence.

The Windows reader is ready for the Shoes branch. Call `modkit_apply_sonic_shoes` after mod discovery and after decompressing the selected Sonic’s Shoes racer archive, before relocating the model or uploading its vertices. Pass the archive used to build the Player Entry card and the one used for the race when Sonic equips the Shoes. The reader validates both parts against the disc-model topology before changing any position bytes. The card and race render hooks are still pending on `claude/sonics-shoes`. The ModKit worker can check the same reader offline using `SR_EXPORT=sonics-shoes-edited,build/modkit-test`.

## Animation and stage viewing

In **Models**, select a character, choose the gear motion set and clip number, and click **Export animation**. Open the result in Blender and play the imported action. The exporter reads the disc's node translations, rotations and scales and samples them at twice the source frame rate. Visibility, events and non-skeletal tracks are outside this export.

Under **Stages**, select an archive for an orbitable collision preview. Turn on **Visual geometry** to inspect supported static meshes. **Export GLB** saves the current view for inspection in Blender. Stage visuals are currently untextured, and some archives only provide a collision preview.

The equivalent worker requests are `SR_EXPORT=<racer>#motion=<set><index>,build/modkit-test` and `SR_EXPORT=stage/<number>,build/modkit-test`. Sets use B for bike, O for board, P for Opa Opa, and S for skates. Add `/visuals` to a stage request for the static geometry view.

## Fresh reference captures

Run `py -3 tools/modkit_reference.py --disc <local-iso> --card <isolated-test-card> --software-gl <mesa-x64-dir>`. The tool copies the PC executable, SDL2, and the two x64 Mesa OpenGL DLLs into an ignored reference folder. It uses software OpenGL at 1x scale, a hidden drawable, scripted input, no audio, and no physical gamepads. A copy of the test card is used for the entire run. Add `--shot <frame>` for each alternate frame you need.

On the tested Windows NVIDIA setup, the renderer stalled during draw execution even with the minimized window swap removed. Mesa llvmpipe completed the quiet Player Entry shots without using that OpenGL driver. The software DLLs are local test inputs and do not ship with the game or launcher.

Gear labels use the name indices and sprites from the local disc. Amy’s legacy indexed strips and interleaved weights are supported.
