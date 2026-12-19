# PC picture options and Night City

Open `F1 > Picture`. These effects are opt-in. This branch (`claude/visual-pack-taa-wip`) is for PC.
The optional Vulkan module runs on Windows. The ordinary OpenGL build needs no extra SDKs.
The tests below cover scripted offline play.

## Metal City and Night Chase skies on Windows

The optional Windows installer downloads the two selected 4K HDR skies directly from Poly Haven
(CC0). Run `./tools/install_pc_skies.ps1` in PowerShell. Add `-Track MetalCity` or `-Track NightChase`
for a single course, and `-IncludeQwantani` for the alternate night view. It verifies SHA-256
before installing each file and leaves existing files alone. The game makes no sky downloads.
For a future PC release, include the installer as an optional tool alongside these manual instructions.

For a manual install, download **4K HDR** panoramas. Keep the files outside the checkout,
under `%LOCALAPPDATA%/RidersRebuilt/Graphics/Skies`. Restart after adding files.

- Metal City uses [Sunflowers](https://polyhaven.com/a/sunflowers_puresky) as `sunflowers_puresky_4k.hdr`.
- Night Chase uses [Rogland Clear Night](https://polyhaven.com/a/rogland_clear_night) as
  `rogland_clear_night_4k.hdr` with **Milky Way** selected. The game adjusts contrast using the
  brightness of each sample and keeps the photographed colours. No purple tint is applied.
- Turn off **Milky Way** to use [Qwantani Night](https://polyhaven.com/a/qwantani_night_puresky)
  as `qwantani_night_puresky_4k.hdr`. This is also the fallback if Rogland is absent.

**Night sky brightness** starts at 35% and applies to both night panoramas. The night sky bypasses
the neon and colour grade. Use 100% for the brighter view.

Under **F1 > Picture**, enable **Metal City clouds** or **Night Chase stars** independently.
Turn either switch off to restore that track's original sky. The sliders are optional. Leave
**City skies** at 100% for the full replacement or reduce it to blend with the original.
**Night sky brightness** controls the exposure of the replacement without changing Metal City.
For the tested look, use 100% blend and 35% night brightness with **Milky Way** on.
On Windows the default is 100% for installed skies in solo and online races. Saved settings
still win, including zero and the Original preset. Local split-screen keeps the game sky.
The renderer reads the local viewport's camera rotation, including the borrowed camera for
seats 5–8. New tracks can reuse this path without changing the list of stages in the GX
frame builder. Register the sky in the Windows renderer and provide the local panorama.
Both skies follow camera rotation, including photo mode. Track depth keeps buildings and bridges in
front. Thin edges and effects drawn without depth can still show seams. These are backgrounds only.
The original game lighting, shadows and screen-space reflections still use the game scene.

**Distance clarity** reduces far blur, speed blur and lens colour separation in the distance.
It measures contrast before the lens shift so a moving red or blue edge does not become an
extra sharpening signal. Balanced selects 70%.

**Wet streets** samples depth on the jittered grid, then starts the reflected ray where the
fixed pixel-centre ray meets the local road plane. It skips this correction at large depth breaks.
After refining a hit, the renderer checks how far the reflected ray landed behind the visible
surface. It starts blending toward the blurred fallback at a quarter of the depth tolerance
and uses only the fallback at the limit. This reduces abrupt changes where a racer hides the road.
It uses the previous reflection where the current frame has coverage
and colours agree. It compares the same screen position with the position predicted by motion vectors.
Missing off-screen surfaces and uncovered silhouettes remain limitations of screen-space tracing.

**Remaster** and **Neon night** soften channels above 80% after grading. This keeps more
detail in sunlit buildings, rails and neon signs before conversion to the display buffer.
The stronger effect sets the amount, so using both applies the curve just once. Replacement
skies already have their own curve, so the Remaster contribution fades out as the replacement
sky fades in. This does not recover detail already lost in the
original image or change the Windows HDR setting.

### Compare consecutive frames

Use matching settings, camera, presentation rate and numbered race captures. Check each frame
against vanilla with `tools/compare_pc_picture.py` and inspect enlarged crops. For a sequence,
install NumPy and Pillow and run the following from the repository root.

```powershell
py -3 tools/compare_pc_motion.py build/runs/before build/runs/after 7596 7609 --crop 1200 900 240 200 --crop 1890 485 124 64 --radius 40
```

For a third setting add `--also build/runs/third` to the same command. Repeat for more runs.
Separate pairwise comparisons can follow different paths. The tool checks all complete RAMHASH
logs for equality. The starting rectangle uses top-left pixel coordinates, width and height.
It searches the average image of all runs for a single displacement
on every step. The residual is the average absolute luma change after integer translation.
Lower values can also mean lost detail. Check edge energy, inspect the endpoints and discard
tracks where a different object takes over. Increase the search radius if the motion hits the
limit. For reflections, compare normal captures and repeat with `SR_WET_VIEW=1` on both sides.
In PowerShell use `Remove-Item Env:SR_WET_VIEW,Env:SR_MV_VIEW -ErrorAction SilentlyContinue`
before normal captures. Empty variables can still enable debug views. Inspect the actual frames
even when the game checks match.

## Cloud drift and volumetric sunlight

Both controls start off. Under **F1 > Picture**, turn on **Metal City clouds** to reveal **Cloud
drift**. It rotates the daytime panorama once per 100,000 game ticks (about 28 minutes at 60 Hz).
It does not simulate weather, cast cloud shadows or move the Night Chase stars.

Under hardware ray tracing, enable **Sun shadows** and try **Volumetric sunlight** at 50%.
Use the matching Windows graphics module. Earlier modules ignore this control. It needs a scene
with a sun. Adaptive shading skips the effect as soon as it lowers quality. For a clean comparison,
hold the other light settings fixed and look toward the Metal City stadium entrance.

The ray-query pass samples shadow visibility in the air before temporal upscaling. A workgroup
shares a 6 by 6 grid at six depths, up to 216 extra rays per 30 by 30 output pixels. It interpolates
the samples, stops at the visible surface and weights light toward the sun. Fixed depth slices may
show bands, and geometry absent from the acceleration structure cannot cast shadows. High strength
can obscure distant detail. Set the slider to zero to skip the extra rays.

## Road roughness and light scattering

Both controls start at zero. They are independent implementations in the existing PC picture passes.

- **Road roughness** spreads reflected lights more along the road than across it. It needs Wet
  streets on an eligible track. The half-resolution filter reuses its nine samples and reduces
  widening near uncertain hits. It cannot recover reflections of objects outside the view.
- **Light scattering** softens strong bloom and spreads its broad halo into the distance.
  It also reduces sun shafts over nearby geometry. Enable Bloom or Sun rays to see the effect.
  It estimates scattering from screen depth. It does not trace a volume through the scene.

## Experimental Windows display options

The game can still use OpenGL without the module. To build the optional presenter, use an x64 Visual
Studio developer shell with the Windows SDK. Omit `-Nvapi` to build without NVIDIA driver pacing.

```powershell
./tools/build_pc_display.ps1 -Nvapi C:/SDK/nvapi
cl /EHsc /std:c++17 tools/pc_display_probe.cpp /Fo:build/ /Fe:build/pc_display_probe.exe dxgi.lib user32.lib
./build/pc_display_probe.exe
```

The script puts `rr_display.dll` in the same local Graphics folder as `rr_graphics.dll`. Keep the SDK,
libraries and DLLs outside Git. **F1 > Frame rate** shows whether each option is active. Both start off.
The module needs a compatible GL and D3D11 adapter with WGL_NV_DX_interop2. It shares the final image
with a DXGI flip swap chain. Unavailable modes fall back to SDR or the ordinary GL presenter.

- **HDR output** checks the Windows HDR state for the window's display. It expands bright coloured
  lights from the finished SDR image to FP16 scRGB. Paper white sets the neutral brightness. Detail
  already clipped in SDR cannot be recovered. Screenshots still contain the SDR image.
- **NVIDIA Reflex (experimental)** requests NVAPI driver sleep before host input, with input, submission
  and present markers. Guest simulation runs independently. Driver status cannot prove physical latency.
- The read-only probe lists active displays and measures vertical blanks. A selected FPS cap, a Windows
  inventory entry or a minimized benchmark cannot prove the frame rate actually seen on a panel.

## Choosing a PC profile

Start with **Balanced 60 FPS** for racing. It keeps your colour grade and wet streets, limits blur,
uses at most 3x output and removes light bounce and ray-traced contact shading. At 3x it keeps your
chosen temporal upscaler or selects the built-in one. Try **Performance** for 2x without ray tracing.
**Original** uses 1x and removes the extra lighting. Both keep the selected screen shape and field of view.
**High** uses 3x reconstructed output. **Ultra** uses 4x reconstructed output, while **Cinematic** uses
4x native TAA with rain and depth of field. Those last two can be expensive, especially on ultrawide screens.

Choosing a preset saves it. **Show before** and **Show after** switch between the starting picture and your
edited preset. The visible settings are saved. **Custom / Undo preset** restores the controls affected
by presets. The comparison is kept only for this session. Field of view, audio, input and course exposure
remain independent.

### Automatic quality and performance

- **Fixed quality** is the default. **Adaptive shading** reduces light bounce, hardware contact shading
  and duplicate shadow work first. At higher load it can also drop hardware shadows, rays and AO.
  **Shading and resolution** can additionally reduce 3x temporal input from 2x to 1x. Distant signs
  can lose detail here. Output and HUD stay at 3x. Other scales keep their resolution.
  Switching input size resets temporal history but keeps the full-size buffers allocated.
  The updated Windows graphics module can keep one DLSS instance for each of the two inputs.
  The second instance cost about 272 MiB in a 3438×1584 output test. At each switch the module
  checks the Vulkan memory budget for the image heap. Reuse requires more than 1 GiB of headroom
  or 192 bytes per output pixel, whichever is larger. Without this information or with less space,
  it recreates DLSS as before. Changing output size or switching providers releases both instances.
  A switch can still hitch, especially the first time the smaller input is used.
- The renderer samples GPU work asynchronously. After 90 warmup pictures, two 60-picture windows above
  15.5 ms trigger a reduction. Restoration takes at least six windows under budget, with a longer delay
  after a failed recovery. Paused menu and photo frames are excluded. The target is 60 FPS.
  Automatic changes leave the selected preferences intact.
- The menu shows GPU time, the current input and output scales, and an estimate of main buffer use.
  Driver overhead, post-processing scratch, vendor buffers, replacement textures and the menu are extra.
  The menu suggests High only after measuring a full window at 3x output or above with no
  adaptive reduction. Returning to full quality starts a fresh window. This reflects recent load. It cannot predict every course.
- The PC frame rate page accepts custom limits from 61 through 360. Interpolated pictures share the
  game's simulation clock. Automatic sync follows the display when suitable. VSync off lets a compatible
  driver and display handle variable refresh and may tear otherwise. Short GPU queue waits up to 16 ms
  for the last draw. Test it on your GPU as it may cost FPS. This uses an OpenGL fence.
- Windows draws the PC overlay at twice the linear resolution and uploads only changed content bounds.
  HUD textures retain their source art. The HD pack queue favours recently visible requests, reserving
  every fourth dequeue for the oldest. The upload budget is 8 MiB per frame with one oversize item
  allowed on an empty frame. The ready cache targets 64 textures and 128 MiB, with the same oversize exception.
  When one image fills the cache, the worker waits up to 34 ms for the renderer to take it before
  decoding more. The renderer signals the worker when it takes that image.
  On Windows, the pack scan and loaders use extended absolute paths so textures nested deep in a mod
  can load past the traditional 260-character limit. The scan still uses a 1024-byte path buffer
  and descends at most eight levels under the texture folder.

Run an offline benchmark in PowerShell with your own executable and disc image.

```powershell
./tools/pc_benchmark.ps1 -Game ./build/host-mingw/sonicriders.exe -Disc ./baserom/game.iso -Window 1920x1080
```

The script reads picture settings beside the executable or from the optional `-Settings` path.
It runs two minimised AI demos in a fresh working folder at normal game rate with fixed quality.
The report in `build/benchmark-*/build/perftest.json` includes game FPS, measured GPU time,
game work and step intervals. The latter include waits. They do not measure physical display latency.
The recommendation is advisory. The script leaves saves, installed mods and preferences alone.

### Lighting and photography

**Nearby glow** uses the previous bloom image for directional light and highlights on lit racers.
Use Modern character lighting and enable Bloom or Neon night. **Speed trails and ripples** puts
light streaks near the edges at speed. Wet streets plus rain add moving distortion in reflections.
**Track exposure** appears during races. It stores one brightness adjustment per stage ID.
Tracks that use the same ID share it. Zero restores the normal grade.

On Green Cave, White Cave, Egg Factory and Sand Ruins, Remaster keeps detail from the scene
before colour grading in dark areas. The effect fades out on brightly lit surfaces. It follows
the Remaster slider up to 50% and leaves the saved track exposure alone. Set Remaster to zero
to disable it.

In an offline race, open **F1 > Picture > Photo mode**. Move and turn the camera, adjust exposure,
focus and blur, then save a clean PNG under `build/`. Resume or close the menu to continue.
The camera reuses visible geometry, so moving too far can reveal missing scenery. Photo mode
uses native scale and omits HUD, temporal reconstruction and hardware rays. It is disabled online.

## Choosing anti-aliasing

| Temporal anti-aliasing | `taa` | What changes in a race |
|---|---|---|
| Off | 0 | Each picture stands alone. |
| TAA | 1 | Keep the selected resolution and MSAA. Use previous pictures to smooth edges in motion. |
| Temporal upscale | 2 | Render fewer pixels and reconstruct the scene in OpenGL. At 1x this works like TAA. |
| NVIDIA DLSS | 3 | Reconstruct with NVIDIA NGX on a compatible RTX GPU. |
| AMD FSR 3.1 | 4 | Reconstruct with FidelityFX Super Resolution. This is upscaling only. |

Above 1x the three upscalers replace MSAA during the race. They render at two thirds of the selected scale,
rounded down to a whole number (1x for 2x, 2x for 3x or 4x). Try 3x first. The HUD is drawn at output scale.
Sharpen is a separate final filter. At zero the PC renderer uses a linear blit.
Above zero it also runs EASU when enlarging the image. At 50% it applies one full RCAS pass.
Above 50% a second pass ramps up with both slider strength and local contrast. It measures
the widest channel range across the centre and four neighbours, skipping the extra boost at
4/255 or less and applying the full requested boost at 24/255 or more. This keeps the second
pass from exaggerating film grain in dark gradients. Thin signs can still shimmer.

The renderer retains the previous race frame, matches draws and projects depth-writing surfaces into both
pictures. It offsets the sampling point each frame and uses these motion vectors to look up the previous colour.
The GL pass limits the contribution from old samples near changing edges. History restarts on mode and size
changes. Temporal sampling needs paired frames and a single scene pass before the HUD. It preserves frame pacing.

### DLSS motion check

If buildings appear to ripple even when the view is stationary, update **rr_graphics.dll**.
This fix lives in the optional bridge. Existing NVIDIA runtime files can stay in place.
The bridge receives the offset from the jittered depth sample back to the original ray.
The NVIDIA evaluation call needs the opposite offset, the displacement applied to the
rendered geometry in input pixels. Both axes change sign there. The textures keep their
row order as they pass from GL to Vulkan. FSR, ray queries and motion vector scales are unchanged.

To check for a regression, replay one unchanged draw list with identical current and previous
poses while advancing the sampling pattern. Let history settle, then compare a stationary
building across consecutive pictures. Track apparent translation separately from brightness
changes and check a normal race too. Disabling jitter can hide drift while losing subpixel detail.

## Optional Windows graphics module

1. Use an x64 Visual Studio developer shell with a Windows SDK, installed Vulkan loader, Vulkan headers
   (including `vk_video`) and `glslc`. The tested headers came from Android NDK 27.3. Use the NGX SDK from
   [Streamline](https://github.com/NVIDIAGameWorks/Streamline/tree/625db07d4bca5abc67d781c42af7e7fb0761f1b6/external/ngx-sdk) and
   [FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/tree/7539ae8b6568ad29ed78a753404351daf3b5cca7/Kits/FidelityFX).
2. From the checkout, adjust the example paths and run the command below. It builds `rr_graphics.dll` in
   `%LOCALAPPDATA%/RidersRebuilt/Graphics`. Rebuild it alongside changes to `host/pc_graphics.h`.
3. Keep the official runtime DLLs outside the checkout in that same directory. For DLSS use the release
   `nvngx_dlss.dll` from [NVIDIA](https://github.com/NVIDIA/DLSS). For FSR use AMD's matching Vulkan
   `amd_fidelityfx_loader_vk.dll` and `amd_fidelityfx_upscaler_vk.dll`. Check their signatures before use.
   Restart the game. Select a mode and check the Picture page status during a race.

```powershell
./tools/build_pc_graphics.ps1 -VulkanInclude C:/SDK/include -Ngx C:/SDK/Streamline/external/ngx-sdk -FidelityFX C:/SDK/FidelityFX-SDK/Kits/FidelityFX -Glslc C:/SDK/bin/glslc.exe
```

The module matches the GL device UUID to a Vulkan device and shares colour, depth, velocity and output
textures through Win32 KMT memory handles. Win32 semaphores synchronise the APIs. If the module or requested
upscaler fails, the renderer uses the built-in temporal pass. Hardware effects require Vulkan ray queries.

Under **Hardware ray tracing**, Sun shadows (`rt_shadows`) and Contact shading (`rt_ao`) each range from 0
to 100. The module builds acceleration structures from submitted depth-writing race triangles in eye space
each frame. The compute shader traces towards the sun and samples six nearby directions for occlusion.
It samples on a two-pixel grid. Neighbouring tiles share an edge, and each pixel blends samples at similar
depth to avoid spreading shadows across the rider's silhouette. Contact rays fade out between 90 and
180 units. The renderer reduces darkening on bright signs. Try 42 and 55 respectively, with ordinary contact shading and sun
shadows at zero to avoid applying both. For Night City try Neon night 90, Wet streets 72, Rain 38,
Remaster 52, Haze 36, Far blur 12 and Bloom 52. Reduce wet streets if reflections cover track markings.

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
| Speed blur (`speed_blur`) | eight samples with a clear central area, radial blur towards the edges, 120 to 270 km/h + boost step; GxFrame.speed_blur from boost_hold_view_speed (online: this machine's racer; split screen off; no human racer: racer 1) | `SR_SPEEDBLUR` |
| Sun rays (`sun_rays`) | GPU Gems 3 light shafts from the frame's far light (the farthest light of lit 3D draws, > 1,000 units, eye space); off screen: from just past the edge in its direction. Every stage seen has its sun nearly overhead | `SR_SUNRAYS`, `SR_SUNLOG` |
| Sun shadows (`sun_shadows`) | 24-step trace towards the sun through depth; only on-screen casters | `SR_SUNSHADOWS`, `SR_SHADOW_LEN`, `SR_SHADOW_VIEW` |
| Sun position (`sun_pos` 0-3) | the renderer's copy of far lights tilted to 25 degrees above the horizon, camera-relative (ahead / right / behind); game memory untouched | `SR_SUNPOS` |
| Remaster light (`remaster`) | local contrast (large-scale log brightness from the 1/4-size blur pulled 12% towards a pivot, detail x1.2), bounded inverse tonemap (only sRGB brightness above 0.6, by brightness, at most 5x), auto exposure, Gran Turismo (Uchimura) curve (toe c 1.33 for deeper darks; brightness-preserving mixed into per-channel by brightness), cool shadows / warm highlights, vibrance, less colour in the brightest tenth, triangular dither | `SR_REMASTER=light,haze,blur` |
| Auto exposure (`auto_exposure`) | eye adaptation: centre-weighted average of a small mip, eased (k 0.04) in a 1x1 ping-pong target; exposure (0.42 / avg)^1.6 clamped 0.45..1.15 (brights come down, darks barely up); needs remaster light | `SR_AUTOEXP` |
| Distance haze (`haze`) | towards the average visible sky colour, 60% at most, scale 380 units | `SR_HAZE_VIEW` |
| Far blur (`far_blur`) | softens distant scenery from 60 to 250 units, with a lower maximum in the centre to keep the road ahead readable | |
| Wet streets (`wet`) | screen-space reflections on surfaces facing up (normal from depth vs the far light or eye up), 28 stable steps with shorter intervals near the rider, four refinement steps, Fresnel, edge fade, half size, 5x5 confidence filter; rays that find nothing use a blurred vertical mirror of the picture (environment fallback); hits blur more with distance | `SR_WET`, `SR_WET_VIEW` (1 reflection, 2 masks) |
| Neon night (`neon`, `neon_all` = night group on every track) | coloured lights pass bloom at a lower threshold, neon adds up to 36% of remaining glow so the Bloom slider stays responsive, haze takes the lights' colour, teal shadows / warm highlights, horizontal light streaks; by default based on the brightest ambient light seen on racers (<= 0.21 night, >= 0.25 day, eased ~4 s; night city 0.18-0.20, a dark forest track 0.17-0.19, day tracks 0.28-0.56) | `SR_NEON`, `SR_NEON_ALL` |
| Sharpen (`sharpness`, existing) | 0-50% AMD RCAS up to its strongest; 50-100% a second RCAS pass up to 0.75 (RCAS alone was hard to see) | `SR_SHARPNESS` |
| Character lighting (`char_light` 0/1/2) | 1 Smooth = GX lighting per pixel (close to the original on most models); 2 Modern = Smooth + sun shine and rim light, only on racers (GX_XR_RACER tag set by rr_anim_draw .. rr_anim_draw_end) | `SR_CHARLIGHT` |
| Ray-traced light bounce (`gi`) | screen-space ray tracing: 8 cosine rays x 10 growing steps (40 units) through depth, first hit's colour (mip 2), one-third resolution, depth-aware colour blur, added lit by the surface colour (cap +0.26). Independent of the Vulkan shadow and contact passes | `SR_GI`, `SR_GI_RADIUS`, `SR_GI_VIEW` |
| Rain (`rain`) | three layers of downward slanted streaks lit by the picture blurred at 1/4 size; night group | `SR_RAIN` |
| Bloom (`bloom`, existing) | now four sizes (1/4 to 1/32 of native) with a soft knee (0.15) and firefly damping 1/(1+0.5 luma) | `SR_BLOOM` |
| Lens (`lens`) | edge colour fringes, vignette, faint moving grain | `SR_LENS` |

`SR_TEST_MENU_SCROLL=<px>` opens the menu page scrolled (page pictures, `build/menuscroll.ps1` in the worktree).

## Known limits

- Reflections, light bounce and the ordinary sun/contact effects are screen-space. The reflection fallback
  can smear bright objects along the road. Hardware shadows and contact shading only see submitted geometry.
  Cutouts that write depth can cast a solid shadow.
- Fine details can soften or leave brief trails during fast motion. The new effects cannot add street detail
  or change the track layout. The cost of rebuilding the ray tracing structures varies with the scene.
- Sun position is camera-relative (the renderer does not know the game's world axes).
- The tracks' painted-in light stays; only lit racers/boards/objects react to the sun.
- Still to check on this branch: hands-on play, split screen, online, full-screen frame pacing, Linux,
  other graphics cards and 4K performance.

## Optimising a race

Try **F1 > Picture > Balanced 60 FPS** before turning down the colours or wet reflections. It targets
the game's normal pace (Auto), caps resolution at 3x, switches off MSAA and keeps a selected upscaler.
At 3x it selects the built-in temporal upscaler if none was in use. It keeps hardware sun shadows if
selected, avoids drawing screen-space shadows over them, and uses screen-space contact shading up to 55%.
It turns off hardware contact shading, light bounce and far blur. Speed blur, lens effects and sharpness
are capped at 25%, 20% and 50%. **Undo preset** restores the affected controls in the same session.
The button changes saved settings. Take note of your old values before quitting if you want to go back later.

When using hardware shadows and contact shading, try disabling their screen-space counterparts first.
Each is a separate pass. If the road ahead looks too soft, lower Far blur and Speed blur. During upscaling
the selected MSAA value is saved for native modes. Extra details everywhere (named Night effects on every track before v0.15.1) lets you preview Wet streets,
Rain and Neon on a bright stage. Auto exposure needs Remaster light above zero.

The GL post passes share one depth resolve and one set of scene mipmaps. The velocity pass sets its own
depth and blend state once, then applies viewport, scissor and culling only for matching draws. Reflections,
occlusion and sun effects use the same field of view correction as the scene.

## Comparing pictures

Use the same race inputs, camera, pacing and output size, changing one setting at a time. Save numbered
screenshots under each run's `build` directory and the `SR_RAMHASH` output in `error.txt`. With Pillow and
NumPy installed, run the example below. Inspect the enlarged pairs in `build/picture-comparisons` (off left,
on right). They stay local. Edge energy measures the mean absolute horizontal and vertical change in the average
of RGB. A lower number can indicate either smoother edges or lost detail. Check signs, the rider and the HUD.

```powershell
py -3 tools/compare_pc_picture.py build/runs/off build/runs/on 5451 7001
```

Windows RTX 3060, scripted AI races, 1280 x 960 captures. RAMHASH matched throughout each shared range.

| Pair | Shared steps | Observation |
|---|---:|---|
| Native TAA off/on | 7,040 | Frame 7001 edge energy fell from 2.33 to 2.02 in Night City and 3.18 to 2.49 in Metal City. |
| Native 3x vs GL upscale, DLSS, FSR 3.1.6 | 7,168 | Night City frame 6201 measured 3.65 vs 2.46, 2.75 and 2.74 respectively. |
| Sun shadows or contact shading alone at 100 | 7,040 | Mean absolute RGB change at frame 5451 was 8.90 and 8.66 respectively, on a 0–255 scale. |
| Native 3x vs combined night settings, DLSS and both hardware effects | 8,420 | Frame 7601 measured 6.03 vs 5.61 with a mean absolute RGB change of 23.87. |

Forcing GL with `SR_NO_VK=1` while DLSS was selected reproduced the built-in upscale capture.
Separate runs covered MSAA 4x with native TAA and FSR with both hardware effects. With the 16:9 projection
at 110% field of view the combined settings matched 8,420 steps. At frame 7601 edge energy fell from
17.40 to 13.99 on the striped sign and rose from 7.04 to 9.41 around the rider and wet road.

At 1920 x 1080 with the same 110% field of view, the preset changed full-frame edge energy from 5.17 to
4.56 at frame 7601. In separate runs with both ray effects enabled, DLSS and FSR recreated their targets
while switching from 3x to 2x, 4x and back to 3x. Each of these three runs matched 8,420 baseline RAM
checks. To repeat the size changes set `SR_SCALEAT=5750:2,6550:4,7200:3` and inspect frames 6201, 7001 and 7601.

## Night Chase performance check

On the Windows RTX 3060, an offline AI race at 3440 x 1440, 110% field of view and 3x with DLSS,
both hardware effects, screen-space shading and night lighting used a 180 FPS target. Seven rate samples
from the start of the Vulkan race pass averaged 56.4 displayed pictures per second before optimisation
and 75.8 after. The lowest sample rose from 47.5 to 71.7. These rates include interpolation. The game
simulation runs up to 60 Hz. At 1920 x 1080 the displayed rate after step 5200 averaged 77.5 then 97.9.
The two builds and the ultrawide Balanced preset matched all 8,130 shared game memory checks per comparison
at the same aspect ratio. With Balanced, game rate samples after step 5200 averaged 59.2 FPS.
A separate timing run without memory hashing or mid-race captures averaged 59.75 pictures per second
over 3,999 host swap intervals (5201–9199). Median 16.62 ms, 99th percentile 24.35 ms, worst 86.58 ms.
That run predated the Windows timing changes. Its six hitches included unmeasured sleep in the
game-code column. Timing runs are separate from memory comparisons. Minimised tests can miss display and input costs.

At normal game pacing in 1080p, frame 7601 showed more detail on the distant sign (edge energy 13.54 to
15.28) and a smoother road below the racer (5.22 to 4.40 over 320 x 141 pixels at 800,805). In a separate
fixed-frame check at 2x, moving Bloom from 0 to 50 and 50 to 100 with Neon enabled produced mean absolute
RGB changes of 3.88 and 4.57. Effects such as sun rays can still be faint on a dark course.

## Windows frame pacing

The Windows video clock uses the high-resolution timer already used by the audio system. When a retrace
is due and the fixed-clock game is idle, the clock wakes the scheduler directly. The scheduler still
delivers pending events in the same order. The two-millisecond timeout remains as a fallback.
The FPS drop report now counts fixed-clock condition waits as guest idle time. Other unmeasured delays,
including time the OS schedules elsewhere, can still appear in the game-code column.

For PC timing comparisons use matching executable names and check for periodic stalls even
in the menus. A Windows test saw long swap waits every four seconds under the standard name
on two builds. The pattern followed the filename when the builds traded names. Keep isolated
spikes in the summary too. A short GPU query does not exclude a long presentation wait.

For the Night Chase sharpening check, use frames 7596–7609 and the road rectangle
`1200 900 240 200`. On each 50% frame, mark pixels whose maximum absolute luma difference
from their four immediate neighbours is at most 6 as flat and at least 40 as strong edges
(8-bit luma). Reuse those masks for all settings. On flat areas average the absolute difference
from the four-neighbour mean. At strong edges average the maximum neighbour difference.
These fixed-screen measurements complement the moving crops.

Time Attack uploads can enable fixed timing for an entire session. For a repeatable offline test use
`SR_DETCLOCK=1` without uploads. Test normal Auto pacing separately with uploads off and `SR_DETCLOCK=0`.
For each timing pair, keep the same camera, picture rate, route, resolution and effects. Enable
`SR_PC_BALANCED=1`, `SR_PRESENT_TIMES=1` and `SR_PACE_TRACE=1`. Add `SR_VI_COARSE=1` only to the control run.
Keep memory hashing off in the timing run and verify game memory separately with fixed timing.
Compare a continuous range of presented pictures away from loads and captures.

```powershell
py -3 tools/pc_frame_times.py 5801 8399 build/runs/before/error.txt build/runs/after/error.txt
```

Use the host intervals for pacing. The 99th percentile is the interval at or below which 99% of samples
fell. A few intervals exceeding 22.22 ms do not by themselves imply a sustained drop to 45 FPS.
`[vi-time]` measures how late the video clock ran. `[step-time]` splits slow simulation steps into game
work and the frame end, including waits. Game steps, video fields and displayed pictures have separate counters.

The fixed-clock comparison below used the same Night Chase route on Windows, RTX 3060, 3440 x 1440,
3x, DLSS, Balanced 60 FPS, AI player 1. Each row is one minimised offline race. Pictures 5801–8399
contain 2,599 consecutive swap intervals without screenshots or memory hashing.

| Windows timing | Mean FPS | 99th percentile | Worst | Over 1/45 s | Over 1/30 s |
|---|---:|---:|---:|---:|---:|
| Original waits | 59.74 | 23.64 ms | 80.33 ms | 33 | 11 |
| Direct wake and precise timer | 59.88 | 23.00 ms | 56.52 ms | 32 | 8 |
| Plus clock priority and fewer idle polls | 59.92 | 22.45 ms | 54.60 ms | 27 | 2 |

In a separate run, all 8,130 numbered RAM checks matched the previous Balanced build. At picture 7601
the road and distant sign crops had unchanged edge energy to two decimals (3.72 and 12.35) with mean
absolute RGB changes of 0.08 and 0.27 on a 0–255 scale.

In the last timing run the slowest picture coincided with 48 ms of guest idle time. The cause of that
long wait is still open. These samples do not establish a frame-rate guarantee in fullscreen play.

## Sources of ideas

Typical settings of modern HDR remasters (ACES tonemapping, slightly raised exposure, subtle bloom, warm white balance,
light vignette and colour fringes, AO, reflections on smooth surfaces, contact shadows, volumetric fog, far depth of
field) and the 2026-12-12 research of other recomps' picture options. Local study notes are not in the repo.

## PC controls regression checks

Use the same fixed clock, race inputs, field of view and window for both runs. Capture normal-rate
pictures with a fixed settings file, then repeat with one override at a time. Test timing separately.
See [debug variables](debug-variables.md) and `tools/compare_pc_picture.py`.

- On Night Chase at 3440 x 1440, switch presets with
  `SR_PC_PRESET_AT=5150:1,5550:2,5950:3,6350:4,6750:5,7150:6,7650:0`.
  Inspect game frames 5451, 5851, 6201, 6651, 7001, 7451 and 7901. The last restores the settings.
  History and exposure need time to converge, so the restored image can differ slightly.
- With 3x DLSS, `pc_adapt=2` and `SR_QUALITY_LEVEL=3` lowered input from 2292 x 1056 to 1146 x 528.
  Output stayed 3438 x 1584 before fitting the window. In a 125 x 63 crop at 1550,600 on frame 7601,
  edge energy fell from 16.98 to 13.86. Signs looked softer. Prefer Adaptive shading to keep resolution.
- With 3x built-in reconstruction, rain 80 and wet streets 43, varying `pc_effects` from 0 to 50 to 100
  raised frame 7601 edge energy in a 119 x 62 crop at 180,1026 from 2.58 to 2.77 to 3.25.
  The side streak was visible in the enlarged crop. Edge energy can also rise with noise.
  Exposure at `track_light_9=20` raised the mean absolute RGB difference by 9.53 levels at frame 7601.
- On the test PC two successive shader preparations took 233 and 4 ms. The driver controls cache reuse.
  Optional upscalers can still need setup when the first race starts.
- Compile `tests/test_pc_balanced.c` with `runtime/src/settings.c` to test recovery, undo, comparison
  and custom frame limits without a game image.

A separate minimised RTX 3060 run used the Performance preset and Short GPU queue at 3440 x 1440
with the fixed clock, no RAM hashing and no mid-run captures. With `SR_PRESENT_TIMES=1` and
`SR_FPS_AT=5400:117,6100:120,6800:144,7500:180,8200:0`, host rates averaged 116.1, 120.0, 141.6
and 152.8 pictures/s after discarding the first 50 and last 10 intervals of each cap. These were
different course sections. The cap is a ceiling. It cannot guarantee a rate or verify physical scanout.

## BSL shader feasibility on PC

Reviewed the free [BSL 10.1.9 archive](https://modrinth.com/shader/bsl-shaders/version/UOovZBcu)
from capttatsu. The [author's terms](https://www.curseforge.com/minecraft/shaders/bsl-shaders)
allow personal modification and require permission to distribute the pack or publish a modified
version. Keep the ZIP and its contents outside the project. No BSL code is included.

The Minecraft Iris/OptiFine pipeline supplies named render targets, material data, shadow maps and
camera uniforms. Loading the ZIP or converting GLSL to SPIR-V would leave those inputs missing.
Use original implementations in `runtime/src/platform/host/render_gl.c` for comparable effects.

| Effect | What the BSL passes expect | Riders approach |
| --- | --- | --- |
| Wet ground and rough reflections | Wetness, world position, noise, multiple colour buffers, depth and previous camera transforms | Start with `k_post_ssr` and `k_post_wet_filter`. Use confidence-weighted roughness on existing taps. Anchor puddles to tracked road surfaces before adding noise. Screen-space rays still miss hidden geometry. |
| Sun shafts and fog | Shadow textures, transforms into light space, weather and camera position | Light scattering uses the sun mask. Optional Volumetric sunlight samples visibility at six depths with hardware ray queries. |
| Bloom, colour and contact shadows | Intermediate images, scene depth and light information | Tune `k_post_bright`, `k_post_comp` and `k_post_ao`. Preserve the separate HUD and sky exposure. |
| Block lighting and materials | Minecraft block IDs, voxel light and material classifications | These have no direct equivalent in GX draws. Use confirmed surface and light classifications per track. |

The first implementation varies reflection roughness on wet surfaces using
the existing half-resolution neighbourhood. Compare 14 consecutive frames below the board in Night
Chase, check ghosting on a turn, then measure GPU time in separate capture-free runs. Keep the
control off until the measured cost and the appearance justify it.
