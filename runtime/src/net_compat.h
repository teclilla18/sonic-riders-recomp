/* Shared by the runtime and PC launcher. Bump for changes to guest memory or deterministic
 * execution (recompiler, HLE, patches, gameplay). Platform/presentation changes need no bump. */
#pragma once
#define NET_COMPAT 65u /* 65: Running Gear's boost costs more, a tap is remembered, boosting with a held jump costs the same; 64: hold to boost on Running Gear; 63: Running Gear's boost price and its hits in the air / on rails, the rail boost's camera; 62: hills for Sonic's and Shadow's Shoes, Shadow's wings switch on the card; 61: with main's 51 (Running Gear +10 % stats, +20 % air); 60 (test numbering, Silver/Blaze branch): Sonic's Shoes boost on rails and break all a Power type can, Shadow's Shoes fly; 42: one retrace per game frame in a session (a guest waiting for inputs got extra ones); 41: the load gate (loader jobs finish on the same frame on every machine; two input bits); 40: ... and their live animation bank byte; 39: the in-game session checksum leaves out the racers' animation slot table; 38: native save packets include their header in the relay budget */
/* 37: eight-seat online (36 on its branch) merged with main's Shoes footwear switch (30 on main) */
/* main 30 (before this merge): 30: Shoes footwear switch (X) also on the browsing card (Soap picture added to the menu lists); 29: Shoes footwear switch (X) and its card prompt online, Air Shoe jets, shared boost cue */
/* 36 (eight-seat branch): seamless sessions share the host's save data and finish disc reads apart from music */
/* 35: keep timing all online racers after the fourth finish */
/* 34: places keep updating until every player in a 5-8 player room finishes */
/* 33: protect camera zone tables during the online panorama */
/* was 28 (v0.14.4): no Shoes card pose online (27 desynced rooms with different devices or files) */
