# Modding toolkit

The Windows game executable has a hidden exporter for racer model packs from the same USA revision of the disc used by the game. Run it from the game worktree with the player's own disc image available. It exits after export. It starts before the renderer, audio, controller polling, and save loading. A normal launch follows the regular game path.

Set `SR_EXPORT=<asset>,build/modkit`, where `<asset>` is a path in the disc filesystem. Optionally add `#node=N` to export just the geometry assigned to a node, or `#without-node=N` to export the rigged model with that geometry omitted. These selectors are useful for packs that contain both a character and its gear. The exit code is 0 on success and 2 for an invalid request or an unsupported pack. The GLB embeds the textures and includes the bind-pose skin for a rigged export.

Open the result with Blender's glTF importer. Keep GLBs, validation reports, and reference captures in the ignored `build/modkit/` directory. The initial format support covers indexed GX racer meshes, their rigid and two-joint skinning, and non-paletted textures. Materials use the base texture and the geometry group's alpha mode. Animation clips, stages, and importing edited GLBs are later phases.
