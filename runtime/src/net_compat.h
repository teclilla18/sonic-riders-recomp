/* Shared by the runtime and PC launcher. Bump for changes to guest memory or deterministic
 * execution (recompiler, HLE, patches, gameplay). Platform/presentation changes need no bump. */
#pragma once
/* Research branch claude/state-sync ONLY: above 1000 (1052 since the start line, 2026-12-24; main's number + 1000 at
 * first), so a build of this branch never meets a released or main build
 * online (with SR_SS=1 its races are not lockstep, and its rooms on the real server would be open to them).
 * main's number is the 51 described below; it comes back when this work is merged. */
#define NET_COMPAT 1052u /* 51: Running Gear has 10 % more of every stat and uses 20 % more air (running_shoes.h); 50: Chaos Emerald boost costs 25 rings and a race starts with 60 (options), Limit Break in four parts, and every Chaos Emerald rider uses the Super tuning online (before: Super Sonic only); 42: one retrace per game frame in a session (a guest waiting for inputs got extra ones); 41: the load gate (loader jobs finish on the same frame on every machine; two input bits); 40: ... and their live animation bank byte; 39: the in-game session checksum leaves out the racers' animation slot table; 38: native save packets include their header in the relay budget */
/* 37: eight-seat online (36 on its branch) merged with main's Shoes footwear switch (30 on main) */
/* main 30 (before this merge): 30: Shoes footwear switch (X) also on the browsing card (Soap picture added to the menu lists); 29: Shoes footwear switch (X) and its card prompt online, Air Shoe jets, shared boost cue */
/* 36 (eight-seat branch): seamless sessions share the host's save data and finish disc reads apart from music */
/* 35: keep timing all online racers after the fourth finish */
/* 34: places keep updating until every player in a 5-8 player room finishes */
/* 33: protect camera zone tables during the online panorama */
/* was 28 (v0.14.4): no Shoes card pose online (27 desynced rooms with different devices or files) */
