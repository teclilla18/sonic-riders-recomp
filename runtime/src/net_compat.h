/* Shared by the runtime and PC launcher. Bump for changes to guest memory or deterministic
 * execution (recompiler, HLE, patches, gameplay). Platform/presentation changes need no bump. */
#pragma once
#define NET_COMPAT 17u  /* Release ring thresholds. 16: test roster thresholds. 15: balanced Super Sonic ring tuning. */
