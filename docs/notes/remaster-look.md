# PC picture options and Night City

Open `F1 > Picture`. These effects are opt-in. This branch (`claude/visual-pack-taa-wip`) is for PC.
The optional Vulkan module runs on Windows. The ordinary OpenGL build needs no extra SDKs.
The tests below cover scripted offline play.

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
Sharpen is a separate final filter. Too much can make small signs shimmer.

The renderer retains the previous race frame, matches draws and projects depth-writing surfaces into both
pictures. It offsets the sampling point each frame and uses these motion vectors to look up the previous colour.
The GL pass limits the contribution from old samples near changing edges. History restarts on mode and size
changes. Temporal sampling needs paired frames and a single scene pass before the HUD. It preserves frame pacing.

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
the selected MSAA value is saved for native modes. Night effects on every track lets you preview Wet streets,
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
