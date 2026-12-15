# Photo Mode: research findings

Research date 2026-12-14. Design and roadmap: [photo-mode-plan.md](photo-mode-plan.md).

Labels: **[V]** verified technical finding (source code we read, or our own tests), **[O]** observable
behaviour (official posts, guides, footage), **[I]** engineering inference, **[P]** proposed original
implementation for Riders Rebuilt. Facts are paraphrased; each links its public source.

## 0. Sources and limits

- Public material only: PlayStation Blog posts, patch notes, guides, engine and emulator documentation,
  open-source code, conference talks.
- No game files of any other game were decompiled, disassembled, run, unpacked or decoded. Everything
  about other games comes from public posts, guides, documentation and footage.

## 1. Marvel's Spider-Man 2 photo mode (main reference)

Lineage **[O]**: photo mode arrived in Marvel's Spider-Man (2018 day-one patch), grew in Miles Morales
(2020), and was refined in Spider-Man 2 (PS5 2023, PC 2025)
([GamingBolt](https://gamingbolt.com/marvels-spider-man-2-photo-mode-details-revealed-action-figure-mode-coming-later)).
Main source below: [PlayStation Blog, SM2 photo mode](https://blog.playstation.com/2023/10/19/marvels-spider-man-2-photo-mode-features-detailed-tips-to-get-started/)
("PSB-SM2") and [PlayStation Blog, Miles Morales tips](https://blog.playstation.com/?p=343566) ("PSB-MM").

### 1.1 Free camera
- **[O]** The camera moves freely while the world is paused and can go far from the hero for landscapes
  (PSB-SM2; [Gizmodo](https://gizmodo.com/spider-man-2-ps5-photo-mode-tips-and-tricks-marvel-sony-1850951586/3)).
  It is locked during story missions and partly in cutscenes
  ([Charlie INTEL](https://charlieintel.com/games/how-to-use-marvels-spiderman-2-photo-mode-features-280648)).
- **[O]** Camera types: guides use an "orbit" type for selfie-like shots, so there are at least free and
  orbit types (Charlie INTEL). The 2018 game had free and selfie types
  ([Kotaku](https://kotaku.com/the-comic-book-touches-that-make-spider-mans-photo-mode-1828892119)).
- **[O]** A Precision option lowers stick and trigger response for fine moves (PSB-SM2).
- **[O]** Before opening photo mode, game-speed shortcuts (70 / 50 / 30 %) help catch a moment (PSB-SM2).
- Not public, only by playing: which stick moves and which turns, what the triggers do, smoothing or
  inertia, the leash radius and height limits.

### 1.2 Lens: FOV, roll, depth of field
- **[O]** Lens tab: field of view, exposure, depth of field, filters, frames (PSB-SM2). Tilt (roll) is on
  the Camera tab and wraps around when held on the D-pad (PSB-SM2).
- **[O]** Depth of field: aperture plus near-range and near-aperture controls in SM2 (PSB-SM2); Miles
  Morales had separate near and far depth of field (PSB-MM). No autofocus is documented. Developer
  advice: compose first, then sun, then lights, focus and aperture last (PSB-MM).
- Not public: numeric ranges for FOV, aperture, exposure.

### 1.3 Freezing time
- **[O]** Entering photo mode pauses gameplay; the camera and renderer keep running (Gizmodo).
- **[O]** Effects pause is a separate toggle: smoke, moving lights and the symbiote suit ripple can keep
  playing while characters stay frozen (PSB-SM2).
- **[O]** Miles Morales on PS5 switches to its fidelity mode (4K, ray tracing) on entry, even from the
  performance mode (PSB-MM). Unconfirmed for SM2.
- **[O]** Time of day: tied to story at launch; patch 1.002.000 (March 2024) added a time-of-day choice
  ([TheSixthAxis](https://www.thesixthaxis.com/2024/03/07/spider-man-2-patch-1-002-adds-new-game-mission-replay-new-suits/));
  sources disagree whether it is in photo mode or in gameplay settings
  ([Sportskeeda](https://sportskeeda.com/esports/how-change-time-day-marvel-s-spider-man-2)). Miles Morales
  had sun intensity, elevation, rotation and ambient light (PSB-MM).

### 1.4 Characters
- **[O]** Hero and enemy visibility toggles; suit and suit-style swaps; ground and air pose sets that can
  be rotated; expressions (eyes only in masked suits); gaze set by where the gameplay camera pointed
  before entry; solid-colour backgrounds; Action Figure mode (patch 1.002.000) (PSB-SM2, Charlie INTEL,
  TheSixthAxis). No documented animation scrubbing.

### 1.5 Lighting, filters and overlays
- **[O]** Three placed lights, each spot or sphere, with intensity, colour, and (per guides) distance and
  shadows (PSB-SM2, Charlie INTEL). Lights were added because players used city lights in shots (PSB-MM).
- **[O]** Filters (noir, vintage, pop art and similar), advised at about 25 % strength; comic frames;
  stickers in four groups; Overlays tab with vignette, film grain and sharpening (PSB-SM2, Kotaku, PSB-MM).

### 1.6 HUD, capture, controls, menu
- **[O]** The game HUD is never drawn in photo mode. Triangle hides the photo UI and locks it; Touchpad
  resets (PSB-SM2).
- **[O]** PS5: no in-game capture; the player hides the UI and uses the console's Create button
  (Gizmodo). PC: public patch notes fixed photo-mode input issues (input device switching, a capture bound
  to the middle mouse button, an off-screen sticker) ([SteamDB](https://steamdb.info/patchnotes/17695354)),
  which **[I]** suggests an in-game capture action on PC. Output size on PC is not documented.
- **[O]** Opened from the pause menu or a D-pad shortcut. Four modes cycled with one face button
  (Camera, Character, Lighting, Sticker); inside Camera mode, shoulder buttons switch tabs (Camera, Lens,
  Overlays); D-pad changes values (PSB-SM2).
- **[O]** No public talk explains how Insomniac built it.

## 2. Other photo modes (short)

- **Ghost of Tsushima [O]**: characters freeze but an "animated environment" option keeps wind, grass,
  water and particles moving; wind direction and speed are controls; a tracking shot moves the camera
  through up to 16 keyframes, each with its own focal length; music from the score can play
  ([PlayStation Blog](https://blog.playstation.com/2020/07/16/ghost-of-tsushima-photo-mode-gallery-and-tips-guide/)).
  The wind comes from the game's own simulation
  ([Game Developer](https://gamedeveloper.com/design/using-vorticles-to-simulate-wind-in-i-ghost-of-tsushima-i-);
  [GDC Vault talk](https://gdcvault.com/play/1027350/Blowing-from-the-West-Simulating)).
- **Horizon Forbidden West [O]**: tilt, Precision, a composition grid, poses and expressions, focal-length
  presets, autofocus, time of day (locked in scripted moments), frames; settings remembered between
  sessions ([GamePressure](https://www.gamepressure.com/horizon-forbidden-west/photo-mode/z5f627)). A patch
  added a 5 cm minimum focus distance
  ([Game Informer](https://gameinformer.com/2022/03/09/horizon-forbidden-west-patch-107-includes-new-photo-mode-options-performance-mode));
  another fixed frozen controls when photo mode opened during a special move
  ([GameSpot](https://www.gamespot.com/articles/horizon-forbidden-west-patch-1-08-is-now-live/1100-6501568/)):
  entering at any moment is a known bug source.
- **Forza [O]**: shutter speed blurs whatever moves relative to the camera, so a panning shot keeps the car
  sharp; aperture and bokeh shape; the guide says to let the picture finish rendering before saving
  ([Forza photo guide](https://forza.net/news/forza-photo-guide)). **[I]** The final image is accumulated
  from many samples over the shutter interval. For a racing game this is the strongest "speed" look.
- **Gran Turismo Scapes [O]**: cars placed into real HDR photographs and lit by them
  ([GTPlanet](https://gtplanet.net/polyphony-digital-creates-gt-sport-photo-scapes-sony-alpha-cameras)).
  Not applicable to us; an example of a "studio" mode.

## 3. Engineering references

### 3.1 Dolphin free look (closest to our situation: an outside camera on a GameCube game)
- **[V]** (read in its public source) `Source/Core/VideoCommon/FreeLookCamera.cpp` has three controllers:
  six-axis (accumulated 4x4), first person (position + yaw/pitch quaternion) and orbital (around a pivot,
  forward changes distance, clamped at 0), plus a speed value and separate X/Y FOV multipliers
  ([source](https://raw.githubusercontent.com/dolphin-emu/dolphin/master/Source/Core/VideoCommon/FreeLookCamera.cpp)).
- **[V]** `VertexShaderManager.cpp` multiplies the free-look view into the projection only when the GX
  projection is perspective, so orthographic HUD draws stay
  ([source mirror](https://sources.debian.org/src/dolphin-emu/2512%2Bdfsg-2/Source/Core/VideoCommon/VertexShaderManager.cpp)).
  Our prototype makes the same split with XF register 0x26.
- **[O]** Limits: the game still culls and picks detail with its own camera, so scenery outside the view is
  missing; games that draw HUD with a perspective projection break
  ([Dolphin forum](https://forums.dolphin-emu.org/Thread-wad-games-dont-free-camera-as-well?pid=421210)). No
  roll in the main build. Remappable free-look input since 2021
  ([progress report](https://dolphin-emu.org/blog/61)). Dolphin does not freeze the game itself; the
  user pauses emulation.

### 3.2 Injectors, emulators, ports
- **[O]** ReShade reads the game's depth buffer to drive DOF (physically motivated focus, bokeh shapes,
  scatter-as-gather) ([qUINT thread](https://reshade.me/forum/shader-presentation/4393-quint);
  [Cinematic DOF](https://reshade.me/forum/shader-presentation/4535-new-shader-cinematic-depth-of-field)).
  Known failure: games that clear depth in menus make DOF blur everything. It cannot move the camera.
- **[O]** Zelda64Recomp 1.1.0 added a right-stick free camera that drives the game's own camera (resets at
  doorways); no photo mode
  ([Nintendo Life](https://www.nintendolife.com/news/2024/05/zelda-64-recompiled-majoras-mask-gets-an-exciting-new-update-version-1-1-0)).
- No documented free camera or photo mode found for PPSSPP, Ship of Harkinian, Unleashed Recompiled or
  the Perfect Dark port [uncertain].

### 3.3 Open engines
- **[O]** Unreal `HighResShot N` / `WxH` renders tiles at full resolution and stitches them (multiplier
  capped at 10 in 4.27); the Ansel plugin strips post effects that break tiles
  ([docs](https://dev.epicgames.com/documentation/en-us/unreal-engine/taking-screenshots-in-unreal-engine);
  [Ansel overview](https://docs.unrealengine.com/4.26/en-US/WorkingWithMedia/Ansel/Overview)).
- **[O]** Unity HDRP physical camera: aperture (f-number) and focus distance drive depth of field, or manual
  near/far ranges ([DOF docs](https://docs.unity3d.com/Packages/com.unity.render-pipelines.high-definition@17.1/manual/Post-Processing-Depth-of-Field.html)).
- **[O]** Godot 4 `CameraAttributesPhysical`: aperture (default f/16), shutter, sensitivity, focal length
  (35 mm) and focus distance (10 m); focal length sets FOV and DOF together
  ([docs](https://docs.godotengine.org/ko/4.x/classes/class_cameraattributesphysical.html)).

### 3.4 Graphics techniques
- **Thin-lens circle of confusion [O]**: c = A * |S - S_f| / S * f / (S_f - f), A = f / N; store signed
  CoC (near negative, far positive) per pixel from linear depth
  ([Circle of confusion](https://en.wikipedia.org/wiki/Circle_of_confusion)).
- **Gather bokeh [O]**: half-resolution gather with separate near and far layers and a pre-dilated near
  CoC so foreground edges blur over the background correctly (Jimenez, "Next Generation Post Processing in
  Call of Duty: Advanced Warfare", SIGGRAPH 2014,
  [course page](https://advances.realtimerendering.com/s2014/index.html)).
- **Physical exposure [O]**: EV100 from aperture, shutter and ISO, one aperture value driving both DOF and
  brightness (Lagarde & de Rousiers, "Moving Frostbite to PBR", section on a physically based camera,
  [slides](https://blog.selfshadow.com/publications/s2014-shading-course/frostbite/s2014_pbs_frostbite_slides.pdf));
  exact constants unconfirmed. **[P]** For us, exposure stays an artistic EV slider; the game's lighting
  is not physical.
- **Colour grading [O]**: 3D LUTs (16³-33³) sampled after tonemapping, blended with identity by an
  intensity slider ([GPU Gems 2 ch. 24](https://developer.nvidia.com/gpugems/GPUGems2/gpugems2_chapter24.html)).
- **Tiled screenshots [O]**: N x N off-centre sub-frusta (shift and scale the projection), stitch; turn off
  or redo in full-image space anything tied to screen position: vignette, lens flare, bloom radius,
  screen-space AO / reflections, TAA history, grain ([NVIDIA Ansel](https://developer.NVIDIA.com/ansel)).
  Simpler: one offscreen target at k x resolution when memory allows.
- **Camera smoothing [O]**: critically damped springs reach the target fast with no overshoot and are
  frame-rate independent ([Holden, Spring-It-On](https://theorangeduck.com/page/spring-roll-call);
  [Allen Chou](https://allenchou.net/2015/04/game-math-precise-control-over-numeric-springing)).

### 3.5 Design writing
- **[O]** Common pieces: freeze the game, a detached camera with a leash and collision, post overrides,
  overlays drawn after DOF, a quality boost on entry, tiled capture
  ([Lemnis Gate Unreal photo mode](https://ratloopgamescanada.com/dev-blog/photo-mode-unreal)).
- **[O]** Design advice: rule-of-thirds grid, saved camera slots, sun position (not only time of day), fill
  lights, a quick-snap mode for casual players
  ([Game Developer](https://gamedeveloper.com/art/how-to-help-players-shoot-better-in-game-photos-for-no-cost)).
- No GDC or SIGGRAPH talk by Insomniac, Sucker Punch, Guerrilla or Playground about building their photo
  mode was found; nearest are NVIDIA's Ansel sessions ([GDC Vault](https://gdcvault.com/browse/gdc-18/play/1024807)).

## 4. What this means for Riders Rebuilt (summary; details in the plan)

| Modern idea | Our situation |
|---|---|
| Freeze simulation, keep drawing | **[V]** we already do it more strictly: the guest thread is parked (`rt_host_pause`) |
| Effects keep moving while frozen (SM2, Tsushima) | **[I]** possible only for our own host-side effects (`picture_tick`) |
| Detached free / orbit camera, Precision | **[P]** host-side matrix on the replayed frame, springs, our own control layout |
| Camera collision | **[P]** depth-buffer probe; game collision code cannot be called |
| Missing scenery outside the view (Dolphin) | **[V]** same limit; **[P]** research a guest-assisted redraw |
| Physical DOF, exposure, LUT filters | **[P]** thin-lens CoC from our depth buffer, EV slider, own filters |
| Quality boost on entry, tiled capture | **[P]** offscreen 2x/4x and tiles on PC |
| Shutter-speed motion blur (Forza) | **[I]** needs several game steps; only with an explicit offline "step" option |
| Poses, expressions, suits | **[I]** game state; not a fit |

## 5. Questions only play can answer (for the user, if wanted)

If the user wants to compare by hand in a game they own: which stick moves and which turns the camera;
what the triggers do; how far the camera may go and whether it stops at walls; FOV / aperture / exposure
ranges; whether a capture key exists on PC and what size it saves. None of this changes the plan; our
layout and limits are our own.
