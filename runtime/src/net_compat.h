/* Shared by the runtime and PC launcher. Bump for changes to guest memory or deterministic
 * execution (recompiler, HLE, patches, gameplay). Platform/presentation changes need no bump. */
#pragma once
#define NET_COMPAT 14u  /* 3-4P rooms: the air gauge runs its single-player sequence (HUD task work changed); 13: 3-4P rooms: trick ranks use the solo layout (HUD task work written alike on every machine); 12: a player who leaves mid-race is a CPU racer at once; 11: balanced Super Sonic boost costs 50 rings; 10: 2-player rooms, held boost online (Super Sonic only with Limit Break); 9: Super Sonic balanced or classic (host picks); 8: online progression continues until each racer finishes; held boost disabled */
