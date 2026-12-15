/* Shared by the runtime and PC launcher. Bump for changes to guest memory or deterministic
 * execution (recompiler, HLE, patches, gameplay). Platform/presentation changes need no bump. */
#pragma once
#define NET_COMPAT 30u /* 30: online rooms of up to eight, native eight-seat Player Entry */
/* was 28 (v0.14.4): no Shoes card pose online (27 desynced rooms with different devices or files) */
