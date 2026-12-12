/* Shared by the runtime and PC launcher. Bump for changes to guest memory or deterministic
 * execution (recompiler, HLE, patches, gameplay). Platform/presentation changes need no bump. */
#pragma once
#define NET_COMPAT 25u  /* 25: the 100-ring capsules room rule (WELCOME bit 64). 24: the Shoes racers' full model in multiplayer on top of 23 (23 without the per-player inputs = the 2026-12-11 Switch test builds). 23: inputs travel per player (PROTO 7), half the input delay in 2-player rooms; input delay up to 20 frames. 22: the Shadow release: Shoes gears, Super Shadow, held-boost drain steps, pass-through hits, CPU racers room rule (21 was used by two different test lines). 20: Online announcer default. 19: Super Sonic 190/200/210. 18: first speed test. */
