# Remaster look: PC picture options added 2026-12-12/13 (branch claude/visual-pack)

Kind: Working note. Goal (user): the game should look like a modern HD remaster (reference: modern HDR remasters)
and the night city track like a neon city at night. All options are **PC (render_gl.c) only, draw-only, off by
default**, saved in settings.ini, on the Picture page. None changes game memory: every test compared RAMHASH with the
option off and on (equal). Online is unaffected (picture only). Not ported to Switch (render_deko.c) or Android
(render_vk.c) yet.

## Where it runs

`post_process(u3d)` runs after the last perspective draw before each picture copy (the HUD is drawn after it), so
every effect touches the 3D picture only. `u3d` = the uniforms of that last 3D draw: projection P0..P5 (XF
0x20-0x25) and depth viewport zscale/zoffset (XF 0x1C/0x1F). Distance from the EFB depth d:
`|P5 / ((d - zo/2^24-1) * (2^24-1)/zs + P4)|` (the inverse of gx.vert's z). Eye-space position uses the viewport
flips sign(xs)/sign(ys). With MSAA the multisampled depth is blitted into the EFB depth texture first.
Scale: Metal City backgrounds are ~200-300 units away, near 0.5, far 10,000; a racer is about 10 units.

## Options (settings keys, test variables)

| Option (key) | How | Test variable |
|---|---|---|
| Distant textures (`aniso` 0/8/16) | smooth-filtered 3D textures get mipmaps made from level 0 (the game's own levels are not decoded) + anisotropic filtering; copies and 2D untouched | `SR_ANISO` |
| Contact shading (`ao`) | SAO-style AO from depth, 12 spiral samples, radius 12 units, half size, depth-aware blur | `SR_AO`, `SR_AO_RADIUS`, `SR_AO_VIEW` |
| Speed blur (`speed_blur`) | radial blur from the point ahead of the followed racer, 120 to 270 km/h + boost step; GxFrame.speed_blur from boost_hold_view_speed (online: this machine's racer; split screen off; no human racer: racer 1) | `SR_SPEEDBLUR` |
| Sun rays (`sun_rays`) | GPU Gems 3 light shafts from the frame's far light (the farthest light of lit 3D draws, > 1,000 units, eye space); off screen: from just past the edge in its direction. Every stage seen has its sun nearly overhead | `SR_SUNRAYS`, `SR_SUNLOG` |
| Sun shadows (`sun_shadows`) | 24-step trace towards the sun through depth; only on-screen casters | `SR_SUNSHADOWS`, `SR_SHADOW_LEN`, `SR_SHADOW_VIEW` |
| Sun position (`sun_pos` 0-3) | the renderer's copy of far lights tilted to 25 degrees above the horizon, camera-relative (ahead / right / behind); game memory untouched | `SR_SUNPOS` |
| Remaster light (`remaster`) | revised after a study of modern games (`.local/srx-study/games-study.md`, local): local contrast (large-scale log brightness from the 1/4-size blur pulled 12% towards a pivot, detail x1.2), bounded inverse tonemap (only sRGB brightness above 0.6, by brightness, at most 5x), auto exposure, Gran Turismo (Uchimura) curve (toe c 1.33 for deeper darks; brightness-preserving mixed into per-channel by brightness), cool shadows / warm highlights, vibrance, less colour in the brightest tenth, triangular dither | `SR_REMASTER=light,haze,blur` |
| Auto exposure (`auto_exposure`) | eye adaptation: centre-weighted average of a small mip, eased (k 0.04) in a 1x1 ping-pong target; exposure (0.42 / avg)^1.6 clamped 0.45..1.15 (brights come down, darks barely up); needs remaster light | `SR_AUTOEXP` |
| Distance haze (`haze`) | towards the average visible sky colour, 60% at most, scale 380 units | `SR_HAZE_VIEW` |
| Far blur (`far_blur`) | picture blurred at 1/4 size mixed in from 90 to 600 units | |
| Wet streets (`wet`) | screen-space reflections on surfaces facing up (normal from depth vs the far light or eye up), 28+4 march steps, Fresnel, edge fade, half size; rays that find nothing use a blurred vertical mirror of the picture (environment fallback); hits blur more with distance | `SR_WET`, `SR_WET_VIEW` (1 reflection, 2 masks) |
| Neon night (`neon`, `neon_all` = night group on every track) | coloured lights pass bloom at a lower threshold, bloom at least 35-75%, haze takes the lights' colour, teal shadows / warm highlights, horizontal light streaks; by default only where the visible sky is dark (sky by the racers' ambient light (each stage's own): <= 0.21 night, >= 0.25 day, eased ~4 s; night city 0.18-0.20, a dark forest track 0.17-0.19, day tracks 0.28-0.56) | `SR_NEON`, `SR_NEON_ALL` |
| Sharpen (`sharpness`, existing) | 0-50% AMD RCAS up to its strongest; 50-100% a second RCAS pass up to 0.75 (RCAS alone was hard to see) | `SR_SHARPNESS` |
| Character lighting (`char_light` 0/1/2) | 1 Smooth = GX lighting per pixel (close to the original on most models); 2 Modern = Smooth + sun shine and rim light, only on racers (GX_XR_RACER tag set by rr_anim_draw .. rr_anim_draw_end) | `SR_CHARLIGHT` |
| Ray-traced light bounce (`gi`) | screen-space ray tracing: 8 cosine rays x 10 growing steps (40 units) through depth, first hit's colour (mip 2), half size, depth-aware colour blur, added lit by the surface colour (cap +0.18). Real hardware ray tracing would need the scene rebuilt in Vulkan RT; not done | `SR_GI`, `SR_GI_RADIUS`, `SR_GI_VIEW` |
| Rain (`rain`) | three layers of slanted streaks lit by the picture blurred at 1/4 size; night group | `SR_RAIN` |
| Bloom (`bloom`, existing) | now four sizes (1/4 to 1/32 of native) with a soft knee (0.15) and firefly damping 1/(1+0.5 luma) | `SR_BLOOM` |
| Lens (`lens`) | edge colour fringes, vignette, faint moving grain | `SR_LENS` |

`SR_TEST_MENU_SCROLL=<px>` opens the menu page scrolled (page pictures, `build/menuscroll.ps1` in the worktree).

## Known limits

- Screen-space only: reflections, shadows and rays use what is on screen; nothing off screen reflects or casts.
- Sun position is camera-relative (the renderer does not know the game's world axes).
- The tracks' painted-in light stays; only lit racers/boards/objects react to the sun.
- Not seen: split screen, hands-on play, 4K cost on weak GPUs, Linux.

## Sources of ideas

Typical settings of modern HDR remasters (ACES tonemapping, slightly raised exposure, subtle bloom, warm white balance,
light vignette and colour fringes, AO, reflections on smooth surfaces, contact shadows, volumetric fog, far depth of
field) and the 2026-12-12 research of other recomps' picture options. Local study notes are not in the repo.
