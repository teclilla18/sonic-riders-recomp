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
