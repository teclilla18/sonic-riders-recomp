/* Shared by the runtime and PC launcher. Bump for changes to guest memory or deterministic
 * execution (recompiler, HLE, patches, gameplay). Platform/presentation changes need no bump. */
#pragma once
#define NET_COMPAT 32u /* 32: host-confirmed inputs for every seat */
/* was 28 (v0.14.4): no Shoes card pose online (27 desynced rooms with different devices or files) */
