# Sonic's Shoes — Complete Modern Sonic Gameplay System for Riders Rebuilt

Master specification written by the project owner (2026-12-04). Saved word for word. Every agent (Claude Code,
Codex) follows it. The living status is in `docs/notes/sonics-shoes-roadmap.md`. The local shared handoff is
AI_HANDOFF.md.

To resume: "Read docs/SONICS_SHOES_MASTER_SPEC.md, the current development roadmap and the latest AI handoff.
Inspect the existing worktree and continue development from where the previous agent left off. Work autonomously
according to the master specification. Do not stop for routine technical decisions. Continue until the next
designated player-testing checkpoint or until you encounter a genuine blocker that requires my involvement."

---

## 1. Project vision

I want to introduce a new, fully functional Extreme Gear called Sonic's Shoes, exclusive to Sonic.

When equipped, I want the player to feel like they are playing a modern 3D Sonic game inside Sonic Riders.

Sonic should run, sprint, boost, jump, grind, perform existing skating Extreme Gear tricks and interact naturally with the existing race tracks.

He should also have the built-in ability to transform into Super Sonic after collecting 100 rings, fly and boost using recognizable Modern Super Sonic animations, and transform back into normal Sonic when his rings are depleted.

I approve the proposed Blender animation export/import system and the launcher Animation Studio.

This document is the master specification that Claude Code and Codex should follow throughout development.

## 2. Autonomous development — minimize my involvement

I want to be as hands-off as reasonably possible throughout development.

My primary responsibilities should be creative direction and gameplay testing at meaningful checkpoints, not technical decision-making or repetitive testing.

You have my approval to independently perform the research, planning, implementation, debugging, local asset analysis, compilation, automated testing and documentation necessary to accomplish this specification.

### Work independently

* Make reasonable technical decisions without repeatedly asking for my approval.
* Independently locate necessary files, installed games, development tools and existing documentation.
* Research unfamiliar systems and file formats yourself.
* Configure ordinary development dependencies where appropriate and permitted.
* Create tools that automate repetitive development and testing tasks.
* Independently reproduce, diagnose and fix bugs.
* Perform automated gameplay tests, screenshot comparisons and visual inspections wherever possible.
* Use scripted inputs and test races to verify functionality.
* Study existing implementations before creating replacement systems.
* Investigate alternative solutions when an approach fails.
* Make sensible, reversible decisions where I have not specified exact implementation details.
* Document your assumptions and decisions.
* Continue working through related tasks instead of stopping after every minor accomplishment.
* Do not require me to approve each development phase, individual commit or routine technical decision.
* Do not ask me to manually perform tasks that you can accomplish using your available tools.

I do not have extensive programming or animation experience. Do not make me responsible for selecting technical architectures, identifying memory addresses, locating animation files, manually extracting assets or running repetitive developer tests.

### When to interrupt me

Only require my involvement when:

* You reach a designated player-testing checkpoint.
* A genuine blocker requires hardware, access, credentials or permissions that only I can provide.
* A significant creative decision cannot reasonably be inferred from this specification.
* Continuing would risk destroying important work or causing an irreversible change.
* You have exhausted reasonable alternatives to a genuine technical blocker.

Do not interpret autonomous development as permission to spend money, publish releases, distribute proprietary game assets, overwrite unrelated work or merge unfinished changes into main.

Within each active development session, continue independently as far as available tools and usage limits allow.

If a session must end, leave a comprehensive, resumable handoff so another agent can continue immediately without requiring me to explain the project again.

## 3. Preserve all existing development work

Do not start from scratch.

Continue from the existing worktree and branch claude/modest-chaplygin-b6d01f, or its verified successor if development has progressed.

The previously documented commit was b9eaeb6. Independently verify the current branch, commits, worktree and uncommitted changes before proceeding.

Review:

* Existing source code.
* Previous development reports.
* Architecture roadmap.
* Shared AI handoff.
* Existing animation implementation.
* Private Sonic Animation References library.
* Existing test builds and captures.
* Previous Claude Code and Codex research.

Preserve all useful existing work, including:

* The 71-bone skeletal animation implementation.
* CPU and GPU skinning fixes.
* Render isolation.
* Game memory preservation.
* Procedural animation systems.
* Leg inverse kinematics.
* Existing running, sprinting and boosting poses.
* Race-start animations.
* Animation blending.
* F1 animation controls.
* Live configuration reloading.
* Camera and animation testing tools.
* Reference measurements and research.
* Automated tests.
* Experimental trick animation work.

The existing prototype is the foundation of this feature, not disposable experimental work.

Fix remaining visual problems, including the glowing board trail behind Sonic's feet.

Preserve useful experimental implementations even when a different implementation becomes preferable.

Do not unnecessarily repeat work already completed by either agent.

## 4. Sonic's Shoes — Actual Extreme Gear implementation

The official name is Sonic's Shoes.

Implement it as a legitimate, additional, selectable Extreme Gear.

### Requirements

* Exclusive to Sonic.
* Available by default without requiring an unlock.
* Do not replace any existing Extreme Gear.
* Use skating-type Extreme Gears as the architectural foundation rather than board-type gears.
* Reuse existing skating functionality wherever appropriate.
* Give Sonic's Shoes its own gear registration, name, description, stats, icon and selection entry.
* Use Sonic's actual original in-game shoes as the visual representation.
* Generate the selection icon using the literal original in-game shoe texture or textured shoe model obtained locally from the player's game data.
* Do not use AI-generated artwork, generic shoe artwork or unrelated replacement assets.
* Prevent incompatible characters from equipping it.
* Selecting Sonic's Shoes automatically activates its complete gameplay and animation system.
* Selecting another gear restores normal Sonic Riders gameplay.
* Ordinary players must not need developer settings, environment variables, special launch arguments, Blender or external animation packs to use the feature.

Suggested description:

> Sonic doesn't need Extreme Gear to prove he's the fastest thing alive. Run, boost and unleash the power of Super Sonic using nothing but his legendary shoes.

Avoid hardcoding gear identifiers that could conflict with existing or imported Extreme Gears.

### Native Extreme Gear integration (correction, 2026-12-04)

Sonic's Shoes must be a real entry in the original game's own gear selection, the way Tournament Edition 3.0 adds its custom gears:

* While Sonic browses gears in Player Entry he can highlight Sonic's Shoes like Blue Star or any other gear.
* Before confirming, the original interface shows, in its own places, fonts, layout and navigation: the name "Sonic's Shoes", an icon made from Sonic's real red and white in-game shoes, a native description, the gear statistics, the skating type and Sonic-only compatibility. A gear model preview, if the screen has one, includes the shoes too.
* The icon matches the original gear icons (size, texture format, transparency, orientation, framing, loading) and is built locally from the player's own game data (shoe textures, and textured shoe geometry where it helps). No AI art, generic shoes, placeholders or overlay-drawn substitutes.
* No overlay presentation or selection: no overlay description, overlay icon, overlay gear picker, text-replaced existing gear, custom selection screen or developer toggle. The overlay stays for optional settings (Auto Accelerate, animation tuning, developer tests) only.
* A genuine additional gear (never a replacement) that takes part in gear enumeration, menu navigation, selection, character restrictions, statistics, unlocking and availability, save data, race start, gear-specific gameplay, local and online multiplayer, and imported editions; skating-type foundation; every other requirement of this specification still applies.
* Before asking the player to test, verify on our own: the shoes appear in the original gear menu with icon, description and statistics before confirming; the original UI highlights and selects them; other characters cannot equip them; every other gear is present and unchanged; the gear works without opening the overlay; selecting it turns the running system on and another gear turns it off; no menu crash, invalid gear index or save corruption. Keep screenshots of the native gear screen with the shoes highlighted but not yet selected.

**Implementation status (2026-12-04, Windows Checkpoint 1).** The native card's 3D picture is implemented and tested on PC. It renders the textured shoe geometry from the player's Sonic model, with padding inside the gear card. The unlocked-save route reaches the highlight and confirms the gear. See the [Shoes roadmap](notes/sonics-shoes-roadmap.md) for coverage and pending tests.

### Native gear-name lettering (correction, 2026-12-04)

* The name "Sonic's Shoes" uses the same lettering as Blue Star and the other built-in names: the game stores those as pre-drawn name pictures (sprites in the Player Entry texture sheets), not as font text. Ours is built through the same system (a name picture in the same format, palette, size and placement, made from the game's own lettering) so it cannot be told apart from a built-in gear. A font-drawn label is only a fallback when the lettering source is not the known one.
* Verify with screenshots: the shoes in the real gear menu, icon visible while browsing, the name matching Blue Star's style, the description in the native box.

### Character selection preview (correction, 2026-12-04)

* Skating is the gameplay archetype (tricks, scoring, ramps, physics), not the look. Sonic's own Modern Sonic animations are used for the selection preview, standing, walking, jogging, running, sprinting, boosting, the start-line stance and blast-off; Super Sonic uses his own flight animations.
* Once Sonic's Shoes is confirmed, the ready-screen preview shows Sonic's full-speed arms-back run (the existing running system, asked for directly, not derived from a racer's speed), looping, framed in the original window, no board or skates, no foot sliding. Only for a player with the shoes confirmed; other characters, gears and menu elements unchanged; backing out restores the normal preview; works with several players; later accepts custom running animations from the Animation Studio.
* Verify by a frame sequence of the whole sequence: highlight Sonic, select, browse, highlight the shoes, confirm, ready screen running, back out, pick a normal gear, original preview back.

### Animation quality corrections (2026-12-04)

* Standing: naturally extended legs (not locked, not crouched), knees aligned over the feet, feet planted, relaxed arms, a subtle breath, Modern Sonic silhouette. Check front, side, rear and three-quarter views against the reference idle measurements.
* Run to arms-back (around 120 km/h): the swing dies down, the shoulders roll back, the elbows straighten, the arms travel behind the body and the torso leans in, as one coordinated, deliberate move; the same in reverse when slowing. No flailing, snapping, twisting or back-and-forth near the threshold (speed hysteresis). New transition settings appear in the Animation overlay; the defaults must already look right.
* Review whole sequences in motion (standing, walking, jogging, 60 / 90 / 110 / 120 / 130 / 150 km/h, top running speed, boosting, slow acceleration and deceleration through the transition, speed wobbling around it) with the camera tools and the race harness; compare with the reference measurements.


### Custom Extreme Gear framework (vision, 2026-12-04)

Long-term goal: players and modders add their own Extreme Gears through the launcher, with no source changes, memory patching or recompiling. Riders Rebuilt provides an asset-neutral import framework only: it never ships, downloads or redistributes commercial models, textures or animations, and never provides ripping tools or extraction tutorials; public examples use original or openly licensed assets; the game-data guards stay.

* Sonic's Shoes is built as the first gear of this framework: registration, ids, name, name lettering, description, icon, model and texture loading, stats, category, character compatibility, animation assignments, menu preview, availability, save data and multiplayer are made generic where practical. Its running, start-line boost, energy floor and Super Sonic stay gear-specific behaviours, not requirements for every gear.
* Future launcher page "Extreme Gear Manager": view, create, import, edit, preview (model, textures, icon), enable/disable, export, remove, restore defaults, and clear messages for invalid packages. A creation wizard covers basic info (name, description, creator, version, credits, licence), visual assets (model, textures, icon generated from the textured model with framing/orientation/scale controls, native-looking name lettering), an archetype (board, skates, bike, ...) that supplies physics, animations and tricks, validated stats with sensible defaults, character compatibility (all, some, exclusive) and optional custom animations that fall back to the archetype's.
* Formats: standard ones (glTF/GLB models, PNG textures and icons, the Animation Studio's formats, a documented text manifest); the launcher validates and converts. A portable package (manifest, model, textures, icon, optional animations, creator, licence, compatibility) that reuses the mods system; no manual internal ids, no changes to the original files.
* In game every enabled gear is a native entry (navigation, name, lettering, icon before selection, description, stats, compatibility, preview, selection animation, race start); no overlay.
* Registration is dynamic and safe: stable string ids, no overwriting, menu capacity, duplicates, conflicts, registration order, versions, coexistence with imported editions (Bring your own Riders). Removing a gear never corrupts a save; a missing gear falls back to a valid one.
* Online: cosmetic assets are separate from gameplay data; gameplay configurations are hashed and must match (stable network ids, versions, stats, mechanics); no silent mismatches; assets are never sent between players; a player without the package gets a clear explanation. Exact policy decided in a later milestone.
* Packages are declarative: no arbitrary code; gameplay comes from built-in behaviours.
* A creator guide (Blender preparation, formats, orientation and scale, textures, attachment points, archetypes, stats, compatibility, animations, import, testing, export, online rules, troubleshooting) with an original example gear.
* Milestone after the Sonic's Shoes checkpoints. Acceptance: an original test gear made in Blender, exported, imported in the launcher, given name, description, archetype, stats and icon, enabled; it appears natively in the gear menu, races, and can be disabled or removed without affecting other gears or saves; no code changes or recompiling.


## 5. Modern Sonic movement

When Sonic's Shoes are equipped, Sonic should move and animate like Modern Sonic while preserving the existing structure and mechanics of Sonic Riders races.

Implement and refine:

* Analog movement.
* Forward input acceleration.
* Speed-dependent movement.
* Gradual deceleration when forward input is released.
* Backward input braking.
* Responsive steering.
* Natural turning and body leaning.
* Smooth transitions between standing, walking, jogging, running, sprinting and boosting.
* Appropriate acceleration and deceleration animations.
* Natural ground contact.
* Appropriate behavior on slopes and uneven surfaces.

Reuse existing skating-gear physics and racing systems wherever practical.

Do not unnecessarily rewrite the entire game.

Sonic must never appear to be riding an invisible board.

The animation system must not accidentally return to inappropriate board-riding poses during ordinary gameplay.

## 6. Auto Accelerate overlay option

Add an Auto Accelerate toggle to the normal in-game overlay.

This is an ordinary gameplay setting, not a developer-only animation setting.

It should be easy to find and usable on supported platforms.

### Auto Accelerate OFF

* Forward analog stick input accelerates Sonic.
* Releasing forward input gradually slows him down.
* Pulling backward brakes.
* Steering remains responsive.

### Auto Accelerate ON

* Sonic automatically accelerates during normal racing, similar to conventional Sonic Riders gameplay.
* Players can focus on steering, boosting, jumping, tricks and shortcuts.
* Holding L or R brakes. Pulling backward on the analog stick does not slow Sonic down.
* Auto Accelerate cannot bypass the starting countdown movement lock.

Use manual acceleration as the initial default, subject to future gameplay testing.

Save the preference between sessions.

Ensure the setting behaves appropriately for both normal Sonic and transformed Super Sonic.

Investigate whether Auto Accelerate can safely operate as a local input preference online or requires synchronized settings.

Do not allow it to introduce multiplayer desynchronization or unintended advantages.

Do not change the behavior of existing Extreme Gears.

## 7. Inherit existing skating Extreme Gear tricks

This is an important requirement.

Sonic's Shoes are fundamentally similar to skating-type Extreme Gears.

I want Sonic to perform the same tricks that the existing skating Extreme Gears perform.

Do not spend unnecessary development time creating a separate trick system or replacing suitable existing trick animations.

Investigate the original skating gear implementations and inherit their functionality wherever possible.

Reuse their existing:

* Trick animations.
* Trick choreography.
* Trick selection logic.
* Trick inputs.
* Trick directions.
* Trick combinations.
* Flips and rotations.
* Trick timing.
* Trick ranks.
* Scoring.
* Applicable ring rewards.
* Air rewards, adapted into Boost Energy where appropriate.
* Ramp interactions.
* Successful landings.
* Failed landings.
* Trick sound effects.
* Relevant visual effects.
* Gameplay state transitions.

The player should recognize these as the original Sonic Riders skating tricks.

If an existing skating animation depends on visible skating equipment, adapt only what is necessary to make it look natural with Sonic's ordinary shoes.

Preserve the recognizable original choreography.

The custom procedural tricks already developed for the prototype can be preserved as experimental references or optional Animation Studio material, but they should not replace the existing skating tricks by default.

Ensure transitions into and out of tricks blend naturally with Sonic's running animations.

Example:

Running → Jump → Existing skating trick → Landing → Running.

While transformed into Super Sonic, preserve the same underlying trick mechanics, inputs, scoring and gameplay progression.

Reuse skating trick animations where appropriate, adapting only what is necessary for Super Sonic's model and floating presentation.

Also investigate reusing suitable skating functionality for rail grinding, braking, cornering, damage, landing and recovery.

The objective is to build upon the original game rather than unnecessarily duplicate its systems.

## 8. Complete animation coverage

I want a comprehensive gameplay animation system, not just a few running cycles.

Implement, inherit, verify and refine all applicable states.

Not every state requires a newly created animation. Reuse appropriate original skating animations when they already accomplish the desired result.

Custom animation work should primarily focus on what makes Sonic's Shoes unique.

### Ground locomotion

* Standing.
* Natural breathing.
* Idle animations and variations.
* Walking.
* Jogging.
* Running.
* High-speed arms-back sprinting.
* Modern Sonic boost running.
* Starting from a complete stop.
* Gradual acceleration.
* Gradual deceleration.
* Coming to a complete stop.
* Turning left and right.
* Sharp cornering.
* Speed-dependent body leaning.
* Braking.
* Skidding.
* Recovering from skidding.
* Running uphill.
* Running downhill.
* Appropriate foot contact on uneven surfaces.
* Running with depleted Boost Energy.

### Jumping and airborne movement

* Regular jumping.
* Spin jumping.
* Jump anticipation.
* Jump takeoff.
* Rising through the air.
* Falling.
* Ramp launches.
* High-speed ramp launches.
* Airborne directional movement.
* Existing skating Extreme Gear tricks.
* Existing skating trick combinations.
* Trick transitions.
* Preparing to land.
* Normal landing.
* Hard landing.
* Failed landing.
* Landing recovery.
* Returning naturally to running.

### Track-specific gameplay

* Rail grinding using Sonic's shoes.
* Entering rails.
* Exiting rails.
* Balancing while grinding.
* Jumping between rails where supported.
* Appropriate flight-section animations where applicable.
* Spin mechanics.
* Turbulence and slipstream interactions.
* Dash panels.
* Sudden acceleration.
* Environmental launches.
* Existing track gimmicks.
* Speed-type abilities and shortcuts.
* Falling off the track.
* Respawning.
* Returning to normal running after recovery.

### Damage and recovery

* Stumbling.
* Tripping.
* Colliding with another racer.
* Colliding with walls.
* Taking damage.
* Being struck by items.
* Losing balance.
* Being knocked backward.
* Recovering from damage.
* Returning to normal running.

### Race presentation

* Character selection idle.
* Gear selection presentation.
* Sonic's Shoes selection animation.
* Pre-race introduction.
* Getting into the starting stance.
* Countdown ready pose.
* Explosive race-start animation.
* Crossing the finish line.
* Victory animations.
* Defeat animations.
* Results-screen presentation.
* Appropriate post-race idle and movement animations.

Independently investigate every gameplay and animation state the original game can place Sonic into.

Add coverage for additional states discovered during development without requiring me to identify them.

Maintain an animation coverage table identifying:

* Existing inherited animations.
* Custom animations.
* Implemented states.
* Missing states.
* Fallback states.
* Automatically tested states.
* Manually verified states.

An animation is not complete simply because it exists. It must trigger correctly, transition naturally and work during actual gameplay.

## 9. Unique starting-line behavior

Sonic's Shoes should have a unique starting-line experience inspired by Modern Sonic games.

### Countdown sequence

When the stage finishes loading and the starting countdown immediately begins:

1. Sonic immediately begins his getting-into-starting-stance animation.
2. He lowers himself into an appropriate athletic starting position.
3. Once the stance animation finishes, he maintains a natural ready pose.
4. Sonic cannot move before the countdown reaches zero.
5. Auto Accelerate cannot bypass the movement restriction.
6. At the exact moment the countdown reaches zero, movement and boost controls become available.
7. Accelerating produces a powerful launch from the starting stance.
8. Activating boost produces a high-speed Modern Sonic-style blastoff.

The stance animation must begin when the countdown begins, not merely during its final moments.

The movement lock must be enforced by gameplay logic, not merely by a stationary animation.

Make the countdown, ready stance and launch transitions seamless.

### Boosting before the Extreme Gear activation line

This is particularly important.

The original Sonic Riders starting area forces racers into an on-foot state where they cannot normally ride their Extreme Gear or boost until reaching the appropriate activation area.

Sonic's Shoes must be an exception to that restriction.

Because Sonic is already running on foot:

* His Boost Energy meter must be visible as soon as the race begins.
* He must begin with usable Boost Energy.
* He must not need to reach the conventional Extreme Gear activation line before using his abilities.
* Boosting must become available immediately when the countdown reaches zero.
* The player must be able to initiate a boost blastoff directly from the starting stance.
* Investigate appropriate input buffering so a held boost input can activate at GO without allowing an early start.
* Crossing the conventional activation line must not interrupt his movement or animations.
* He must not perform the original animation of jumping onto a board.
* He must not lose access to Boost Energy while crossing the activation area.
* He must not receive an unintended second starting boost or energy refill.
* He must not encounter conflicting gearless and equipped gameplay states.

Implement this cleanly within the existing race-start state machine.

All other characters and Extreme Gears must retain their original starting behavior.

Test multiple tracks, countdown conditions, starting inputs and multiplayer configurations.

## 10. Boost Energy system

When Sonic's Shoes are equipped, adapt the original Air system into a Modern Sonic-style Boost Energy system.

Requirements:

* Display Boost Energy instead of Air where appropriate.
* Provide usable Boost Energy from the starting countdown onward.
* Sonic must continue running when Boost Energy reaches zero.
* Running must never require remaining Boost Energy.
* Sonic must not be forced into the original gearless state when energy is depleted.
* Boosting should produce recognizable Modern Sonic running animations.
* Add appropriate boost effects, sound effects, camera feedback and speed feedback.
* Remove inappropriate board-specific effects.
* Investigate appropriate energy recovery through existing rings, items, skating tricks and other mechanics.
* Maintain a balanced energy economy.
* Prevent infinite boost exploits.

Integrate the existing Riders Rebuilt Hold-B Boost setting where appropriate.

Respect existing multiplayer restrictions.

Do not globally modify boost behavior for other Extreme Gears.

Keep normal Sonic's Boost Energy separate from the Super Sonic ring-based boost system.

## 11. Built-in Super Sonic transformation

Sonic's Shoes must automatically include the ability to transform into Super Sonic.

This is a built-in feature of the gear, not a separate Extreme Gear, character selection option, external mod or unlock requirement.

### Transformation requirements

* Sonic must have at least 100 rings.
* Once he reaches 100 rings, indicate that transformation is available.
* The player presses Z, or its corresponding mapped control on the platform, to initiate transformation.
* Transformation is voluntary, not automatic.
* The player must be able to transform while moving during a race.
* Prevent repeated input from restarting or duplicating the transformation.
* Do not require a separate Super Sonic character or gear.
* Preserve existing Super Sonic implementations without modifying their behavior.

The 100-ring requirement is a transformation threshold, not an additional 100-ring payment.

Sonic retains his current rings upon transforming. Ring drain begins when the transformation enters its active state.

Investigate and resolve possible input conflicts involving Z without unnecessarily changing unrelated controls.

### Transformation animation

I want a proper, polished transformation animation.

Do not simply swap the character model or turn Sonic yellow instantly.

Study transformation sequences used in other Sonic games, particularly those that make the most logistical sense for a real-time racing game.

Use my private animation reference library and installed Sonic games to investigate:

* Transformation poses.
* Floating and levitation.
* Body positioning.
* Arm movement.
* Leg movement.
* Quill movement.
* Facial expressions.
* Energy buildup.
* Transformation timing.
* Golden aura effects.
* Transitions from running into flight.

Independently choose the strongest reference based on how well it can be adapted to a transformation that occurs while moving at racing speeds.

I do not need to personally select the source animation unless there is a substantial creative decision that cannot reasonably be inferred.

Sonic should rise into a floating position while the transformation animation plays.

The transformation must:

* Be recognizable as an authentic Sonic-to-Super-Sonic transformation.
* Allow Sonic to continue traveling through the race.
* Preserve appropriate forward momentum.
* Avoid teleportation.
* Avoid resetting his race position.
* Avoid abruptly stopping the race.
* Avoid clipping through the ground or geometry.
* Work at different movement speeds.
* Transition naturally into Super Sonic's flight animation.
* Avoid unnecessarily long cinematic camera interruptions.
* Handle turns, ramps, collisions and other gameplay events safely.

Use a real-time transformation state integrated with gameplay rather than simply playing an unrelated cutscene.

If transformation cannot safely occur during a particular state, handle it gracefully without incorrectly consuming rings or breaking Sonic's gameplay state.

## 12. Super Sonic flight and gameplay

Once transformed, Sonic should stop running on the ground.

He should fly and move like Super Sonic in other modern 3D Sonic games while remaining compatible with Sonic Riders racing mechanics.

Study relevant Super Sonic reference animations.

Prioritize:

* Floating idle.
* Hovering.
* Starting from a stationary floating position.
* Slow forward flight.
* Normal forward flight.
* High-speed flight.
* Super Sonic boost flight.
* Acceleration.
* Deceleration.
* Banking left and right.
* Sharp turns.
* Braking.
* Rising and falling.
* Airborne movement.
* Ramp interactions.
* Rail and shortcut interactions.
* Existing skating trick mechanics.
* Appropriate trick transitions.
* Collision and recovery behavior.
* Victory animations.
* Defeat animations.
* Returning to normal Sonic.

Super Sonic must have his own appropriate locomotion animation set rather than simply using normal Sonic's running animations while floating.

Pay particular attention to:

* Iconic Super Sonic flight poses.
* Fist and arm positioning.
* Forward body lean.
* Leg placement.
* Quill positioning.
* Golden aura.
* Boost effects.
* Smooth transitions between flight speeds.

Use locally available original Super Sonic models and textures where appropriate.

Ensure that Super Sonic has the correct quill geometry, facial appearance and visual presentation. Do not assume recoloring normal Sonic is sufficient.

His flight should feel authentic without allowing him to bypass the course, checkpoints, boundaries or intended race progression.

This is a racing transformation, not unrestricted free flight.

Do not automatically grant complete invulnerability or unrestricted access to every character-specific shortcut.

Investigate the existing systems and independently implement reasonable, reversible balance decisions.

## 13. Super Sonic ring mechanics

Super Sonic uses rings as the energy source that sustains his transformation.

### Transformation threshold

* Minimum rings: 100.
* Transformation input: Z or the mapped equivalent.
* Ring count is preserved when transforming.
* Transformation itself does not deduct an additional 100 rings.

### Passive ring drain

While transformed, Sonic loses rings every second.

Use an initial default of one ring per second, adjustable for development and balancing.

The passive ring drain must:

* Use deterministic gameplay time instead of rendering frame count.
* Work consistently at 30, 60, 120 FPS and unlimited FPS.
* Continue correctly through applicable race states and tricks.
* Respect the game's pause and multiplayer simulation rules.
* Stop when Sonic is no longer transformed.
* Never produce negative ring counts.
* Avoid charging multiple times due to rendering, split screen or duplicate state updates.

### Super Sonic boost cost

Every Super Sonic boost costs exactly 20 rings.

* Deduct 20 rings for every accepted boost activation.
* Do not deduct 20 rings every rendered frame while the button is held.
* Do not allow a boost when Sonic cannot afford its complete ring cost.
* If a boost consumes the final 20 rings, immediately begin the appropriate detransformation sequence.
* Prevent duplicate charges caused by repeated inputs, animation transitions or network events.
* Centralize the boost cost rather than hardcoding it throughout the codebase.

Respect the existing online restriction against unrestricted Hold-B Boost for Super Sonic.

Super Sonic's boost should use discrete, properly charged activations unless a future explicitly synchronized game rule permits another behavior.

Do not silently charge both rings and normal Sonic's Boost Energy.

### Ring collection while transformed

Super Sonic should still be capable of collecting rings during a race.

Collected rings can extend the transformation duration.

Respect Riders Rebuilt's existing ring cap and ring-level systems.

Do not unintentionally break levels 4 and 5 or their associated speed behavior.

Do not introduce unlimited ring regeneration or bypass existing Super Sonic balance rules.

### Zero-ring detransformation

When Super Sonic's ring count reaches zero:

1. Disable further Super Sonic boost activation.
2. Begin a proper Super Sonic-to-normal-Sonic transformation animation.
3. Naturally remove the golden aura and transformation-specific effects.
4. Transition from flight into normal Sonic.
5. Safely return Sonic to an appropriate running, airborne or landing state.
6. Preserve race progress and appropriate momentum.
7. Restore normal Sonic's movement system.
8. Restore normal Sonic's Boost Energy system.
9. Resume ordinary on-foot racing.

Super Sonic must never remain transformed indefinitely at zero rings.

Do not:

* Automatically refill his rings.
* Duplicate transformation events.
* Restore an invisible board.
* Grant unintended energy refills.
* Leave Sonic stuck in an invalid flight state.

If Sonic collects 100 rings again later in the race, he should be able to transform again.

## 14. HUD and gameplay feedback

Players should understand Sonic's Shoes and its abilities without needing to read extensive documentation.

Implement clear, polished HUD feedback for:

* Normal Sonic's Boost Energy.
* Current ring count.
* Transformation availability at 100 rings.
* A contextual Z-to-transform indicator.
* Super Sonic's active transformation state.
* Ring drain.
* The 20-ring boost cost.
* Insufficient rings for boosting.
* Low-ring warnings.
* Detransformation.

Use appropriate controller button prompts for each supported platform.

Ensure HUD compatibility with:

* Different resolutions.
* Fit to Screen.
* Widescreen.
* Ultrawide.
* Two-player split screen.
* Three-player split screen.
* Four-player split screen.
* Handheld devices.
* Mobile devices.

Each player must receive the appropriate information for their own character and gear.

Reuse Riders Rebuilt's existing HUD architecture and visual style wherever possible.

## 15. Animation quality and reference research

Continue using my existing private Sonic Animation References library.

Previously documented location:

Documents\Sonic Animation References

Review its catalog, measurements, videos and handoff documentation before repeating research.

The library already contains thousands of catalogued animations and dozens of measured clips.

Study my legally owned installed Sonic games, including:

* Sonic Frontiers.
* Sonic X Shadow Generations.
* Sonic Colors Ultimate.
* Sonic Adventure 2, where useful.
* Other locally available appropriate reference material.

Independently locate the installed games and necessary files.

Expand the reference library to cover relevant Super Sonic animations, transformation sequences and any missing locomotion states.

Study:

* Animation timing.
* Silhouettes.
* Body mechanics.
* Stride length.
* Foot contact.
* Foot sliding.
* Body weight.
* Hip movement.
* Shoulder movement.
* Arm positioning.
* Quill movement.
* Acceleration.
* Deceleration.
* Flight poses.
* Transformation poses.
* Boost behavior.
* Animation transitions.

I want normal Sonic and Super Sonic's unique animations to resemble the quality and recognizable movement of modern Sonic games as closely as reasonably possible.

Do not simply reuse the original Sonic Riders on-foot running animation as the primary running animation.

This restriction does not apply to the skating tricks and other appropriate original animations that I have specifically requested you reuse.

Create original, reference-informed animations adapted to Sonic Riders' skeleton and gameplay.

If private retargeting or direct comparison helps development, keep the proprietary reference material strictly local.

Do not distribute extracted commercial animations, models, textures or other proprietary game assets through the repository or releases.

Use the player's locally provided game data where original Riders assets are necessary.

## 16. Animation Studio and Blender support

Proceed with the proposed launcher Animation page and Blender integration.

I want both ordinary players and experienced animators to contribute without needing to modify source code.

Build upon the existing proposed GLB-based architecture.

### Export functionality

Support:

* Exporting Sonic's complete textured model.
* Exporting Sonic's correctly weighted skeleton.
* Exporting Super Sonic's model and skeleton where necessary.
* Exporting existing built-in animation clips as editable starting points.
* Readable bone names.
* Correct bone hierarchy.
* Correct bone orientation.
* Correct skinning weights.
* Appropriate model scale.
* Clear animation slot names.

Generate original game assets locally from the player's supplied game data.

### Import functionality

Support:

* Creating and editing animations in Blender using normal keyframe tools.
* Importing custom GLB animation clips through the launcher.
* Automatically identifying compatible animation slots.
* Previewing animations.
* Testing animations in-game.
* Enabling and disabling animation packs.
* Separate animation sets for normal Sonic and Super Sonic.
* Adjusting procedural animation settings.
* Live reloading where practical.
* Resetting to built-in defaults.
* Sharing original animation-only packs without proprietary game assets.
* Clear validation messages for incompatible files.
* Skeleton compatibility checks.
* Animation pack conflict handling.

An animator should be able to replace a single animation without recreating the entire animation system.

An animator should also be able to animate only selected bones, such as Sonic's arms, while preserving appropriate animation on the rest of the body.

### Animation slots

Expand the existing proposed animation slots to support the complete gameplay state system.

Include appropriate slots for:

* Idle.
* Walking.
* Jogging.
* Running.
* Sprinting.
* Boosting.
* Turning.
* Braking.
* Skidding.
* Ready stance.
* Race start.
* Boost blastoff.
* Jumping.
* Falling.
* Grinding.
* Tricks.
* Landing.
* Damage.
* Recovery.
* Transformation.
* Detransformation.
* Super Sonic hovering.
* Super Sonic flight.
* Super Sonic boost.
* Race completion.
* Victory.
* Defeat.

Inherited skating tricks should remain the default. Custom animation packs may optionally replace compatible animation slots without altering gameplay mechanics.

Automatically discover additional necessary animation slots during development.

## 17. Animation state machine and fallback system

This is especially important.

The animation system must remain reliable even when a custom animation is missing, incomplete, incompatible, interrupted, corrupted or unexpectedly ends.

Implement appropriate:

* Animation state machines.
* Blend trees.
* Transition rules.
* Animation blending.
* Looping animation handling.
* Non-looping animation handling.
* Animation interruption handling.
* Per-bone fallback.
* Skeleton compatibility validation.
* Appropriate fallback priorities.
* State-dependent procedural fallback.
* Graceful rejection of invalid animation files.

The gameplay state should determine the required animation, not the other way around.

Do not rely exclusively on animation completion to trigger important gameplay events.

For example, if a custom transformation animation is shorter or longer than the default, it must not change ring costs, movement rules or multiplayer synchronization.

Prevent:

* T-poses.
* Frozen limbs.
* Detached shoes.
* Detached gloves.
* Broken skeletons.
* Excessive stretching.
* Sudden animation snapping.
* Permanent animation loops.
* Animations continuing after their gameplay state has ended.
* Unexpected returns to board-riding poses.
* Normal Sonic running animations appearing during inappropriate Super Sonic flight states.
* Super Sonic animations continuing after detransformation.
* Custom animation packs affecting gameplay physics.

The default Sonic's Shoes experience must be complete without Blender, external animation packs or community contributions.

Design the Animation Studio to remain extensible enough to eventually support other characters and custom Extreme Gears.

## 18. Developer and automated testing tools

Preserve existing animation debugging tools and expand them wherever useful.

Create development-only functionality for:

* Previewing individual animation states.
* Scrubbing through animation clips.
* Slowing animation playback.
* Freezing animations at specific frames.
* Viewing skeletons.
* Inspecting foot contact.
* Inspecting animation blending.
* Testing transitions.
* Testing different movement speeds.
* Simulating starting countdown conditions.
* Testing starting-area boost.
* Setting ring counts for local testing.
* Triggering transformation and detransformation locally.
* Testing transformation at different movement speeds.
* Testing low-ring conditions.
* Testing exact Super Sonic boost deductions.
* Comparing normal Sonic and Super Sonic poses.
* Comparing current animations with measured references.
* Detecting unexpected animation fallback.
* Detecting invalid gameplay state transitions.
* Detecting memory corruption.
* Comparing deterministic gameplay results.

Use automated inputs, scripted race scenarios, logs, screenshots and video captures to independently verify as much functionality as possible.

Continue improving existing camera tools so animations can be inspected from multiple angles.

Clearly distinguish developer testing tools from ordinary player settings such as Auto Accelerate.

Developer tools must not allow cheating in normal online races.

I should not be required to manually operate these tools unless a specific gameplay test genuinely requires my involvement.

## 19. Compatibility and multiplayer

Eventually support all currently supported Riders Rebuilt platforms, including:

* Windows.
* Android.
* Nintendo Switch.
* Experimental Nintendo Switch 2 support.

Support applicable game modes:

* Single-player.
* AI-controlled racers.
* Two-player split screen.
* Three-player split screen.
* Four-player split screen.
* LAN.
* Online multiplayer.
* Cross-platform multiplayer.

Do not assume that successful render-only memory comparisons prove gameplay-affecting changes are automatically safe for multiplayer.

Separate cosmetic animation changes from deterministic gameplay changes.

Synchronize all relevant gameplay state, including:

* Gear selection.
* Movement.
* Acceleration.
* Starting-line restrictions.
* Starting-area boost availability.
* Boost Energy.
* Boost activation.
* Ring collection.
* Transformation eligibility.
* Transformation input.
* Transformation state.
* Passive ring drain.
* Super Sonic boost deductions.
* Detransformation.
* Collision behavior.
* Recovery.
* Race progression.
* Relevant gameplay settings.

Ensure gameplay-affecting behavior is deterministic across devices, rendering frame rates and multiplayer configurations.

Custom cosmetic animation packs should not affect race physics or cause desynchronization.

A player using a custom animation should still be able to race a player using the default animation set.

Use existing compatibility and version-gating mechanisms where appropriate.

Test multiple Sonic players using Sonic's Shoes simultaneously.

Ensure that one player's transformation, ring count, Boost Energy, animations or gear settings cannot incorrectly affect another player.

## 20. Imported Sonic Riders editions

Preserve compatibility with the Bring Your Own Riders Edition launcher initiative.

Avoid hardcoding gear IDs, character IDs, asset locations or assumptions that could conflict with imported editions.

Investigate how custom gear registration can coexist with existing modded gear tables.

Do not overwrite existing custom gears.

Use the original game's structures and reusable extension mechanisms wherever appropriate.

Test imported editions available in my local reference collection.

If an edition is incompatible, implement clear detection, informative messaging and graceful handling rather than allowing crashes or corrupted saves.

Document compatibility results.

## 21. Balance and preservation of the original game

Sonic's Shoes should provide a unique Modern Sonic gameplay experience without making every other Extreme Gear obsolete.

Balance:

* Acceleration.
* Maximum speed.
* Handling.
* Cornering.
* Boost strength.
* Boost Energy consumption.
* Boost Energy recovery.
* Starting-area boost.
* Ring acquisition.
* Trick rewards.
* Super Sonic flight speed.
* Transformation availability.
* Transformation duration.
* Passive ring drain.
* Super Sonic boost strength.
* Recovery behavior.

Keep balancing values centralized, documented and adjustable for development.

Do not arbitrarily change my explicitly requested 100-ring transformation threshold or 20-ring Super Sonic boost cost.

The initial one-ring-per-second passive drain is a provisional balancing default.

Respect existing ring caps, gear-level systems and online Super Sonic restrictions.

Do not globally modify:

* Other Extreme Gears.
* Existing Super Sonic implementations.
* Unrelated characters.
* Unrelated gameplay systems.
* Existing multiplayer rules.

Preserve the original Riders experience for everyone who does not equip Sonic's Shoes.

Where exact balance values are unspecified, independently choose reasonable initial defaults and document them for later playtesting.

## 22. Development roadmap and player-testing checkpoints

Organize development into internal milestones and larger player-testing checkpoints.

Internal milestones are your responsibility. Complete their implementation, testing, documentation and commits independently.

Do not require my approval after each internal milestone.

Only bring me in at the following meaningful gameplay checkpoints, unless a genuine blocker requires my involvement.

### CHECKPOINT 1 — Sonic's Shoes is a real, playable Extreme Gear

Complete the following before asking me to test:

* Audit and preserve the existing prototype.
* Verify and fix remaining visual problems.
* Remove the inappropriate board trail.
* Implement Sonic's Shoes as an actual selectable skating-type gear.
* Add the gear icon, name, description and selection logic.
* Integrate the existing running animations.
* Implement manual acceleration.
* Implement the Auto Accelerate overlay toggle.
* Implement the starting-line movement lock.
* Implement the countdown stance animation.
* Implement starting-area Boost Energy.
* Implement boosting immediately when the countdown reaches zero.
* Verify ordinary gears remain unaffected.
* Perform automated gameplay and regression tests.

What I should personally test

* Select Sonic's Shoes through the normal game menu.
* Observe Sonic getting into his starting stance.
* Confirm he cannot move before GO.
* Blast off using boost immediately at GO.
* Run normally through a race.
* Test manual acceleration.
* Toggle Auto Accelerate.
* Evaluate how the running and boosting feel.
* Select a different gear and confirm normal Riders gameplay.

Provide me with a ready-to-play build and simple instructions.

Do not make me configure developer settings or launch parameters.

### CHECKPOINT 2 — Complete normal Sonic gameplay

Continue independently through:

* Complete normal Sonic locomotion.
* Existing skating trick integration.
* Jumping.
* Spin jumping.
* Landing.
* Rail grinding.
* Appropriate track-specific mechanics.
* Braking and skidding.
* Damage and recovery.
* Respawning.
* Boost Energy depletion and recovery.
* Race presentation.
* Animation blending and fallback.
* Visual effects and sound improvements.
* Automated tests across representative tracks and gameplay states.

What I should personally test

* Play several complete races.
* Perform skating tricks.
* Grind rails.
* Jump and land.
* Boost until energy runs out.
* Confirm Sonic keeps running without energy.
* Try different movement styles.
* Evaluate animation quality.
* Observe damage and recovery.
* Observe victory and defeat animations.

I should be evaluating the gameplay experience, not performing repetitive developer diagnostics.

### CHECKPOINT 3 — Complete Super Sonic experience

Continue independently through:

* Expand the Super Sonic reference library.
* Research suitable transformation animations.
* Implement 100-ring transformation eligibility.
* Implement Z transformation input.
* Implement the moving transformation animation.
* Integrate correct Super Sonic models and textures.
* Implement floating and flight animations.
* Implement Super Sonic boost.
* Implement passive ring drain.
* Implement the exact 20-ring boost cost.
* Implement ring collection while transformed.
* Implement zero-ring detransformation.
* Restore normal Sonic gameplay seamlessly.
* Implement transformation HUD feedback.
* Verify repeated transformations.
* Verify relevant edge cases and gameplay interactions.

What I should personally test

* Collect 100 rings during a race.
* Press Z while moving.
* Observe the transformation.
* Fly as Super Sonic.
* Boost as Super Sonic.
* Confirm each boost costs 20 rings.
* Observe passive ring drain.
* Collect additional rings.
* Allow rings to reach zero.
* Observe detransformation.
* Continue racing as normal Sonic.
* Evaluate how authentic the transformation, flight and boost feel.

Provide an optional local testing mode that lets me quickly experience transformation without having to collect 100 rings repeatedly.

The normal gameplay rules must remain unchanged outside that test mode.

### CHECKPOINT 4 — Animation Studio and customization

Implement the following before requesting my review:

* Launcher Animation page.
* Blender skeleton export.
* Textured model export.
* Existing animation export.
* GLB animation import.
* Animation playback.
* Per-bone animation fallback.
* Animation validation.
* Animation pack management.
* Normal Sonic animation sets.
* Super Sonic animation sets.
* Preview and testing functionality.
* Original animation-only pack sharing.
* User-friendly documentation.

The underlying Animation Studio architecture can be developed earlier whenever technically beneficial.

I do not need to approve every implementation phase.

What I should personally test

* Open the launcher Animation page.
* Export Sonic.
* Open the exported model in Blender.
* Inspect the available animation controls.
* Import a prepared example animation pack.
* Enable and disable it.
* Observe it in-game.
* Restore the default animations.

Provide simple instructions suitable for someone without animation or coding experience.

Do not require me to create an animation from scratch just to verify the system.

### CHECKPOINT 5 — Final compatibility, multiplayer and polish

Complete as much independent verification as possible before requesting my involvement.

Cover:

* Local multiplayer.
* AI racers.
* Split screen.
* LAN.
* Online multiplayer.
* Cross-platform multiplayer.
* Deterministic movement.
* Starting-area synchronization.
* Transformation synchronization.
* Ring synchronization.
* Boost synchronization.
* Cosmetic animation compatibility.
* Imported edition compatibility.
* Balance.
* Performance.
* HUD positioning.
* Regression testing.
* Supported platform builds.
* Documentation.
* Release readiness.

What I should personally test

* Play on my available devices.
* Test multiplayer and crossplay.
* Observe other players using Sonic's Shoes.
* Verify transformations are visible and synchronized.
* Test split-screen behavior.
* Evaluate overall balance.
* Confirm the feature feels polished and complete.

Use automated tests and locally available hardware wherever possible before involving me.

If some physical hardware tests cannot be independently performed, clearly identify the specific remaining tests that genuinely require me.

## 23. Checkpoint delivery requirements

Whenever you reach a player-testing checkpoint, provide:

1. A ready-to-play build.
2. A clearly identified shortcut or executable.
3. Simple instructions for launching it.
4. A short explanation of what has changed.
5. A concise list of what I should personally test.
6. Known limitations relevant to my test.
7. A summary of the automated verification already performed.
8. A clear way to find the relevant logs if something goes wrong.

Where practical, maintain a dedicated desktop shortcut named:

Play Sonic's Shoes — Test Build

Ensure it launches the latest designated checkpoint build without requiring me to manually configure environment variables or locate executables.

Keep the last known-good checkpoint build available as a fallback.

If possible, provide straightforward local test scenarios so I can quickly inspect features such as:

* Starting-line boost.
* Manual movement.
* Auto Accelerate.
* Skating tricks.
* Transformation at 100 rings.
* Super Sonic boost.
* Zero-ring detransformation.

Make local test scenarios clearly separate from normal gameplay and online racing.

Do not overwhelm me with implementation details when I am only being asked to test gameplay.

Keep technical details in the development reports and handoff documents.

After I provide feedback, independently investigate it, implement fixes, verify them and continue toward the next appropriate checkpoint.

## 24. Shared Claude Code and Codex workflow

Maintain a single authoritative development roadmap and shared AI handoff.

Both agents must be able to continue each other's work without requiring me to act as an intermediary.

Maintain documentation containing:

* Current branch.
* Current worktree.
* Latest verified commit.
* Current implementation status.
* Completed internal milestones.
* Current player-testing checkpoint.
* Outstanding work.
* Known bugs.
* Failed approaches.
* Architectural decisions.
* Test evidence.
* Relevant source files.
* Private reference library locations.
* Build instructions.
* Latest playable build location.
* Instructions for resuming work.
* The next recommended development task.

Update the handoff before ending a development session.

Before starting work, each agent must read the latest handoff and inspect the current Git state.

Avoid:

* Duplicating work.
* Repeating completed research.
* Conflicting edits.
* Overwriting another agent's uncommitted work.
* Reverting existing fixes.
* Creating unnecessary competing implementations.
* Accidentally changing unrelated project functionality.

If both agents are working simultaneously, coordinate through clearly separated tasks, branches or worktrees.

Commit meaningful verified changes regularly.

Do not require me to manually coordinate ordinary technical responsibilities between agents.

## 25. Verification and completion standards

After each internal milestone:

* Build the project.
* Run appropriate automated tests.
* Perform actual gameplay testing where possible.
* Inspect relevant screenshots or video captures.
* Verify animation behavior.
* Check for unintended changes to other gears.
* Check for regressions.
* Document changes.
* Document remaining limitations.
* Update the roadmap.
* Update the shared handoff.
* Commit verified work.

Maintain clear distinctions between:

* Planned.
* Research completed.
* Implemented.
* Compiled.
* Automatically tested.
* Visually inspected.
* Manually playtested.
* Multiplayer verified.
* Cross-platform verified.
* Fully completed.

Do not mark something as complete simply because it compiles, produces a screenshot or works during one scripted race.

The original render-only memory verification is useful evidence, but new gameplay systems require their own appropriate verification.

For the Super Sonic system, specifically test:

* Transformation attempted with 99 rings.
* Transformation at exactly 100 rings.
* Transformation above 100 rings.
* Repeated Z input.
* Transformation while moving.
* Transformation during applicable airborne states.
* Transformation during collisions or interruptions.
* Ring collection during transformation.
* Passive ring drain at different FPS settings.
* Boosting with fewer than 20 rings.
* Boosting with exactly 20 rings.
* Multiple boost activations.
* Reaching zero rings through passive drain.
* Reaching zero rings through a boost.
* Detransformation while airborne.
* Detransformation during other gameplay states.
* Transforming again after collecting 100 rings.
* Multiple transformed players.
* Multiplayer synchronization.

For race-start behavior, specifically test:

* Manual movement before GO.
* Auto Accelerate before GO.
* Boost input before GO.
* Boost activation at GO.
* Held boost input through the countdown.
* Crossing the conventional Extreme Gear activation area.
* Prevention of unintended second boosts or energy refills.
* Correct behavior of other racers and gears.

For skating tricks, specifically verify:

* Correct inherited animations.
* Correct trick inputs.
* Correct trick combinations.
* Correct scoring.
* Correct trick ranks.
* Correct rewards.
* Successful landings.
* Failed landings.
* Smooth transitions back to running.
* No visible unwanted skating equipment.
* Correct behavior while transformed where applicable.

Independently expand this test coverage when additional edge cases are discovered.

## 26. Release protection

Keep this feature isolated from the current public release and main branch until it has been thoroughly tested.

Do not:

* Publish an unfinished release.
* Modify the current public release.
* Merge into main without my approval.
* Upload extracted proprietary game assets.
* Distribute commercial animation files.
* Overwrite unrelated project functionality.
* Remove existing features to simplify this implementation.

Continue running the existing repository game-data guards and appropriate asset checks.

Prepare a release-ready implementation only after all major requirements have been completed and verified.

My explicit approval is required before final integration into the public release.

## 27. Final acceptance criteria

The completed experience should work as follows:

A player launches Riders Rebuilt, selects Sonic and equips Sonic's Shoes.

The gear uses Sonic's actual red shoes as its visual representation and behaves as a legitimate skating-type Extreme Gear.

When the stage loads and the countdown begins, Sonic immediately gets into his starting stance.

He cannot move before the countdown reaches zero.

His Boost Energy is already visible and available.

At GO, Sonic can immediately blast off using boost, even before reaching the conventional Extreme Gear activation line.

He runs naturally through the race using recognizable Modern Sonic locomotion.

Players can choose between manual acceleration and Auto Accelerate through the in-game overlay.

Sonic can jump, grind, brake, skid, recover from collisions, interact with the existing tracks and perform the same tricks as the existing skating Extreme Gears.

When Boost Energy runs out, Sonic continues running.

When Sonic collects at least 100 rings, the player can press Z to initiate transformation.

Sonic rises into the air while continuing through the race, performs a recognizable transformation animation and becomes Super Sonic.

Super Sonic uses appropriate modern flight and boost animations.

His rings gradually drain every second, and each boost consumes exactly 20 rings.

He can continue collecting rings to extend his transformation.

When his rings reach zero, he naturally transforms back into normal Sonic and resumes on-foot racing.

All appropriate gameplay states have suitable animations and reliable fallbacks.

Players and community animators can optionally customize animations through the launcher and Blender without modifying source code.

The feature works across supported platforms, local multiplayer and online multiplayer without breaking the original game.

Sonic's Shoes should feel like an intentional, polished gameplay feature, not an experimental animation replacement.

## 28. Begin work

Begin by independently reviewing the current implementation, existing documentation, private reference library, Git state and shared handoff.

Update the development roadmap to reflect this complete specification.

Identify which requirements are already implemented, which can be inherited from skating Extreme Gears and which require new development.

Preserve existing work and continue directly into the next appropriate development tasks.

You do not need to stop after presenting a plan.

You do not need to request my approval for routine technical decisions.

You have approval to continue independently through the internal milestones until reaching the next meaningful player-testing checkpoint.

When that checkpoint is ready, provide me with a playable build and simple instructions.

My goal is to spend my time playing and evaluating Sonic's Shoes while Claude Code and Codex handle the development process.
