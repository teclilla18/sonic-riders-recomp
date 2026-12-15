/* Shared by the runtime and PC launcher. Bump for changes to guest memory or deterministic
 * execution (recompiler, HLE, patches, gameplay). Platform/presentation changes need no bump. */
#pragma once
#define NET_COMPAT 31u /* 31: run level updates for all eight online seats on every device */
/* was 28 (v0.14.4): no Shoes card pose online (27 desynced rooms with different devices or files) */
