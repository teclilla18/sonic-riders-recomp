/* Shared by the runtime and PC launcher. Bump for changes to guest memory or deterministic
 * execution (recompiler, HLE, patches, gameplay). Platform/presentation changes need no bump. */
#pragma once
#define NET_COMPAT 36u /* 36: seamless sessions share the host's save data and finish disc reads apart from music */
/* 35: keep timing all online racers after the fourth finish */
/* 34: places keep updating until every player in a 5-8 player room finishes */
/* 33: protect camera zone tables during the online panorama */
/* was 28 (v0.14.4): no Shoes card pose online (27 desynced rooms with different devices or files) */
