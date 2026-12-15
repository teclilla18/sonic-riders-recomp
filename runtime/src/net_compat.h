/* Shared by the runtime and PC launcher. Bump for changes to guest memory or deterministic
 * execution (recompiler, HLE, patches, gameplay). Platform/presentation changes need no bump. */
#pragma once
#define NET_COMPAT 33u /* 33: protect camera zone tables during the online panorama */
/* was 28 (v0.14.4): no Shoes card pose online (27 desynced rooms with different devices or files) */
