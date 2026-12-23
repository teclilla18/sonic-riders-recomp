# Frozen-frame audit and fixes (2026-12-22)

User: sanity check every PC picture setting, fix what does not work, and racers look ugly with the settings on (too
glossy, or too dark and shadowy). Method: `SR_AUDIT` holds one race frame and draws it again with each option, so every
comparison is pixel for pixel on the same frame (tools/picture_audit/README.md; the old two-run comparisons had a
~30 % noise floor). Six Metal City frames (start line, city, grass, road, open sky, tunnel) and six on the night
track (stage 9), 76 option lines each, RTX 3060, 1920x1080. "Mean" = mean per-pixel difference from Original, 0-255.

Found, and what was done:
- **Racers shaded by the screen effects.** Sun shadows and ambient occlusion treated racers as scenery: Amy and the
  robot at the start line lost their colour. Now a racer mask (`racer_mask_pass`, the draws tagged GX_XR_RACER drawn
  again flat against the finished depth) holds 85 % of the occlusion and 75 % of the screen shadows off them. Measured
  on the racer pixels: 98-100 % of Original brightness with either on. The ray-traced part is drawn inside
  the graphics module (contact.comp): the mask goes to it in the alpha of the scene copy, announced by a sun
  direction of length 4 (the module only uses the direction, so old and new modules and games mix without an ABI
  change). Racers at Shadows / Ambient occlusion Ultra: 98-100 % (were 87-93 % in shaded places).
- **Modern racer light too bright (the glossy look).** Racers were 9-19 % brighter than the game's own lighting, 26 %
  at the start line with a preset. Shine and rim halved, fill 0.95 -> 0.20, nearby glow cap a third (gx.frag): now 0-8 %.
- **Sonic still glossy (user picture, same night).** Tested with the user's own settings, one removed at a time on a
  frozen close-up. Two causes, neither the Modern extras: (1) with per-pixel racer lighting (Smooth and Modern) the
  game's shine, colour channel 1, was worked out per pixel and became a thin bright streak down each quill; racers now
  keep channel 1 from the vertices (gx.frag), broad and soft as in Classic. (2) Remaster light opens up bright parts
  into highlights: on racers that step is 90 % off, the whole Remaster curve 75 % off and the neon grade 60 % off (the
  racer mask is drawn whenever Remaster or neon is on). Modern's own added shine is removed, its rim reduced.
- **Global illumination lifted whole scenes** (+19 of 255 in the orange tunnel, the daylight city pale). It is now
  added only where the arriving light is brighter than the surface. High: mean 1-5, tunnel 13.
- **Bloom and sun rays were a veil.** Bloom threshold 0.5 -> 0.62 and its mix x0.7; rays glow narrower and weaker when
  the sun is off screen. Bloom High: +3 to +6 (was +7 to +10); Volumetric light High at the open-sky frame +6 (was +10).
- **High and Ultra dimmed whole scenes** once the bounce light no longer hid it (-10 to -14). Screen shadows 78 % ->
  62 % at full, levels lowered (shadows 50/75/70+30/75+45, occlusion 25/45/20+35/25+48; second number = ray traced),
  and open ground gets a little light back in the midtones. Now High -8 to +4, Ultra -11 to +7 on the frames without open sky (with a preset the racers are 3-13 % brighter than Original, from the Lighting group).
- **Ambient occlusion levels were out of order** (ray tracing alone at High / Ultra shaded less than Medium). Every
  level now shades more than the one below (start line: 5.0, 8.9, 8.6, 11.1; High equals Medium there, more elsewhere).
- **"Effects" did not do what it said.** It only draws light streaks at the screen sides at speed (mean 0.2). Renamed
  **Speed lines**, described as such, streaks a little stronger.
- **Works as described, nothing changed:** Texture filtering (small: far road only), Lighting, Sky, Motion blur (at
  speed), Reflections and neon (night tracks, or with "On day tracks too"), rain (open sky only), depth of field,
  lens, sharpening, every upscaler, resolution, the four colour sliders, MSAA (tiny at 2x, not in the menu).
- Seen on the night track, not picture settings: the "Hold B for a launch!" hint drew with broken letters. Cause: the
  menu font was checked once, in the menus; in a race other memory can sit where its texture list points. Now checked
  at every use (shoes_gear.c `menu_dynamic_word_scan`), plain 5x7 letters ("HOLD B: LAUNCH!") when it is not there.
- Moving check: a night race on the High preset (FSR), consecutive pictures: racer sharp, no smears or dark patches.

Menu (same day): "On day tracks too" under Reflections (was Extras > Extra details everywhere; a Reflections level
no longer resets it); Dynamic resolution inside Upscaling, turning Temporal upscale on when no upscaler is; presets
leave depth of field, lens, rain and the day-track switch alone; Volumetric light Ultra and Shadows High move
together (`settings_pc_group_set`); notes when the graphics module or ray tracing is not available; sections in the
order Upscaling, Display, Camera and weather, Colours. Tests: tests/test_pc_groups.c.

NOT tested: other graphics cards, macOS (16 texture units: the mask shares the neon-streak unit there, untested),
DLSS and plain TAA in motion (FSR was), the menu by hand with a controller, split screen.

---

# PC picture settings: presets and quality groups (2026-12-18)

Laid out like the graphics menus of current PC games (model: an Unreal Engine 5 game's menu: one overall preset,
then Shadows / Global illumination / Reflections / Post-processing / Effects ... each with its own level, plus an
upscaler). Code: `runtime/src/settings.c` `pc_group_values` (what each level of each group sets) and `preset_values`
(a level for every group); menu `runtime/src/menu.cpp` `tab_picture_pc` (Preset row, Quality rows, then every
slider under Advanced). Photo mode is out of the menu (user, 2026-12-18).

Presets: Original, Low (1x + sharpen, only the nearly free upgrades), Medium (FSR / DLSS, lighting, bloom,
volumetric light, night reflections, light occlusion), High (plus shadows from a lower sun, occlusion, bounced
light; recommended), Ultra (ray-traced shadows and occlusion added on Windows, sunbeams, everything highest).

GPU time, RTX 3060, 1920x1080 window, Metal City, AI race, average over game frames 5600-6260 (one run each; the
numbers moved by up to 1 ms between sessions): Original 7.0 ms, Low 4.7-6.6, Medium 8.2, High 8.4, Ultra 9.7.
Single groups at their top level over Original: Shadows Medium +0.4, Ultra +1.2; Ambient occlusion Medium +0.5,
Ultra +1.4; Global illumination +0.3-0.5; Volumetric light Medium +0.5, Ultra (with ray-traced shadows) +1.4;
Bloom +0.4; Sky, Effects, Motion blur +0.3; Lighting and Texture filtering: no measurable cost.

Audit findings (build/audit: `groups.sh`, `sheet.py`; the effect buffers alone: `SR_SHADOW_VIEW`, `SR_AO_VIEW`,
`SR_GI_VIEW`):
- Two runs of the same race are NOT frame-identical once a picture option changes (the shot lands a frame or two
  apart, rings differ by one), so pixel-difference scores have a noise floor of ~30 % of pixels. Judge by eye on
  sheets of the same moment; the menu does not pause a race, so there is no one-frame A/B yet.
- Screen-traced sun shadows, ambient occlusion and bounced light had real content in their buffers but were mixed
  in so weakly that their top levels could hardly be told from off. Now: shadows take up to 78 % of the light (was
  50 %), occlusion is applied as its 2.2 power, bounced light x2.2. After that each is visible on its own.
- Ray-traced shadows alone read weaker than the screen-traced Medium, so High and Ultra add them to it.
- Lighting Low washed daylight out without auto exposure; every Lighting level has it now.
- Not checked this round: night tracks (Reflections, Bloom, Sky at night), Motion blur and Effects by eye, other
  graphics cards.

Consoles and phones: a Graphics quality row (Original / Low / Medium / High) on their Picture page over the
upgrades they have (sharpening, colours, glow, modern light on the racers). The PC post stack (shadows, occlusion,
volumetrics, reflections, upscalers) lives in `render_gl.c` only; porting it to Vulkan and deko3d is separate work.

## Second round, same night (user: Ultra grey and washed out on Splash Canyon, light flickering)

Captures on Splash Canyon (stage 2), SEGA Carnival (8), a dark track (9) and Metal City, Original against High / Ultra:
- High and Ultra looked duller than the original game: the forced low sun put whole streets in shade, the shade was
  grey, ray-traced occlusion at 85 greyed building fronts, haze 30 lifted the blacks. Tunnels and the dark track
  were nearly black at Ultra.
- Now: presets keep the stage's own sun (`sun_pos` 0); shade is cool-toned (`c *= 1 - k * (0.86, 0.78, 0.60)`) and
  held back on dark pixels; ray-traced occlusion 35 / 55, ray-traced shadows 50 / 80; haze 10-20, scatter 35-50;
  saturation 112. `g_sunlit` (from the stage ambient, 0 in tunnels and at night, 1 in daylight, eased) scales sun
  shadows and ray shading. After: the four tracks keep their colour and brightness at High and Ultra.
- Flicker: automatic quality switched bounce light, ray shading, occlusion and sun rays off and on as GPU time
  crossed its line. It now only draws smaller under an upscaler ("Dynamic resolution"); effects are never switched.
- Cloud sky on Splash Canyon and SEGA Carnival as on Metal City (`day_sky_stage`).
- Menu: the sliders behind the Quality levels and MSAA are no longer listed (`kAllSliders` in menu.cpp brings them
  back); left: Display, Upscaling and sharpness, Extras (Extra details everywhere = `neon_all`, depth of field, lens, rain; v0.15.1), Colours, Dynamic resolution.
- GPU ms after (1920x1080, RTX 3060): Metal City Original 7.0, High 8.4, Ultra 9.6; SEGA Carnival High 8.2,
  Ultra 8.8; Splash Canyon Ultra 8.6; dark track Ultra 9.2.
- Test tracks: `build/audit/groups.sh <day|splash|carnival|night> name=preset:groups`; poke 81A16CAB = stage number.
  NOT checked: Night Chase by name (stage 9 showed an indoor start), reflections and neon by eye, motion.

---

(Older notes, presets of 2026-12-14: superseded by the above.)

# PC picture presets: what each does and the measurements behind it

Remade 2026-12-14 (user: presets that make sense and work as intended, with visual and FPS proof).
Code: `runtime/src/settings.c` `preset_values`; menu text `runtime/src/menu.cpp` (Quick look).

## Measurements (RTX 3060, 2560x1080, Metal City, scripted race with the AI driving, game frames 5460-6400)

Drawn FPS = pictures shown per second with the frame-rate cap off (`SR_FPS=-1`); GPU = average GPU ms per picture.

| Preset | Job | GPU ms | Drawn FPS | Old preset (GPU ms, capped run) |
|---|---|---|---|---|
| Original | the game as it was, 2x | 3.7 | 264 | 7.5 |
| Fast | most FPS: 1x + sharpen, adaptive detail, free extras (skies, colours, texture filtering) | 2.7 | 314 | 7.8 (slower than Original) |
| Balanced | glow, Remaster light, haze, sun rays, modern character light, night neon/wet, FSR or DLSS | 7.4 | 130 | 9.4 |
| Beautiful | Balanced + low sun with sun shadows, contact shadows, light bounce | 7.8 | 123 | 12.0 |
| Ultra | ray-traced sun shadows, sunbeams, ray-traced contact shadows (Windows), stronger light | 9.5 | 103 | 14.2 |
| Photo | Ultra + depth blur, lens, night rain (pictures) | 9.4 | 100 | 16.2 |

Findings that shaped them:
- At a 1080p-class screen 2x is already screen size. The upscalers (temporal upscale, FSR, DLSS) draw at 2/3 of
  the chosen size (`render_gl.c` `efb_config`), so 3x/4x cost a lot and added no sharpness. Presets stay at 2x (Fast 1x).
- One option at a time at full strength vs all off (luma difference on two race frames): sun shadows, bloom,
  scattering, volumetric light, sharpening, Remaster and smoothing change the picture most; MSAA, anisotropic
  filtering, sun position alone and character light are nearly invisible in daylight. Old Fast's 4x MSAA cost
  0.7 ms for no visible change.
- Old Balanced, Beautiful and Ultra looked the same in 1:1 crops; the new Beautiful's sun shadows (90) and Photo's
  depth blur (65) are strong enough to see.

## How to repeat

`build/presets/presets.ps1 -Track day -Tag _pic -Capped` (pictures at the same game moment), then
`-Tag _fps` (uncapped), `py -3 build/presets/parse.py _fps day`, `build/presets/sheet.py` for the side-by-side
sheet. Needs the optional graphics module and skies in `%LOCALAPPDATA%\RidersRebuilt\Graphics` (without them
FSR/DLSS fall back to the game's own smoothing and the custom skies are plain).

## Tester logs (same change)

F9 = Mark a problem: `reports/problem-N-<time>.jpg` (<= 1280 wide) plus `[tester] PROBLEM #N` log lines (frame,
preset, every picture setting, GPU ms, drawn FPS, automatic detail level). Every 10 s of racing: one `[picture]`
line. Every picture-setting change: `[picture] settings:`. F1 > Report a bug zips the marked pictures and adds the
graphics card and screen to info.txt. Test hook: `SR_MARK_AT=<picture>` presses F9 there, then saves a report.
