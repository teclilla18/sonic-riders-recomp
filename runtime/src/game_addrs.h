/* Addresses in Sonic Riders (GXEE8P rev 0) main.dol that the native runtime uses. Found with
 * decomp-toolkit + tools/showfn.py; see NOTES.md "SDK map". Low-memory globals are the Dolphin OS ABI. */
#pragma once

/* OS globals (low memory) */
#define OS_CURRENT_CONTEXT  0x800000D4u  /* OSContext* */
#define OS_CURRENT_THREAD   0x800000E4u  /* OSThread*  */
#define OS_INTERRUPT_MASK   0x800000C4u  /* __OSInterruptMask (OS) */
#define OS_USER_MASK        0x800000C8u  /* user interrupt mask */

/* OSThread.c statics */
#define OS_RUNQUEUE         0x801B31F8u
#define OS_IDLE_CONTEXT     (OS_RUNQUEUE + 0x730)
#define OS_DEFAULT_THREAD   (OS_RUNQUEUE + 0x418)
#define OS_RUNQUEUE_BITS    0x8021BCF8u
#define OS_RUNQUEUE_HINT    0x8021BCFCu
#define OS_RESCHEDULE       0x8021BD00u

/* _Main.rel: the unlock data (REL bss at the runtime's fixed 819FF380; a GameCube runs it from 805FB080,
 * where these are 806A9048 / 806A90A0). One status byte per Extreme Gear (0 locked, 1 the default gear,
 * 2 owned) and per character. The Chaos Emerald is gear 18: race code tests the player's gear
 * (player +0xBB) against 18 and 19, the two gears that run on rings. +0x1034 is an ability mask. */
#define GAME_GEAR_STATUS     0x81AAD348u
#define GAME_GEAR_CHAOS_EMERALD 18
#define GAME_RACER_GEAR       0xBBu
#define GAME_RACER_CHARACTER  0xBAu
#define GAME_CHAR_SHADOW      10
#define GAME_CHAR_SUPER_SONIC 11
#define GAME_CHAR_STATUS     0x81AAD3A0u
#define GAME_PLAYERS         0x81A0D740u  /* _Main.rel bss: the 8 racers (code indexes it by i * 0x1080) */
#define GAME_PLAYER_SIZE     0x1080u
#define GAME_HUMAN_COUNT     0x8021B8C8u
#define GAME_PAD_BASE        0x801AF9F0u
#define GAME_PAD_SIZE        0x30u
#define GAME_GEAR_TABLE      0x819EA240u  /* _Main.rel data: 41 Extreme Gear records of 0x1D0 bytes (game_mods.c) */

/* main.dol .sdata: the game's top-level mode. 1 on the intro, title, attract screens and menus (Player Entry
 * seen), 8 in races (demo and Free Race seen; 2026-11-03). Other modes not looked at yet. */
#define GAME_TOP_MODE        0x8021B8C0u
#define GAME_TOP_MODE_MENUS  1u
#define GAME_TOP_MODE_RACE   8u   /* demo and Free Race seen (notes/game-addresses.md) */
#define GAME_TOP_MODE_MULTIPLAYER 4u /* local 3P/4P Free Race, confirmed in PC RAM */
/* 8021B8C0 is in fact the race's racer count: Player Entry stores 8 (1-2 players) or 4 (3-4 players) at 8193F6DC
 * (2026-11-22), the menus 1. Online races have no CPU racers (patches.txt: the count = the human players, 2-4), so
 * the runtime reads it through GAME_MODE(): 2 counts as 8 (the 1-2 player race), 3 as 4. */
/* Since the number of computer racers can be chosen (cpu_menu.c) any number from 1 to 8 is a race of one or two players' kind, 3 and 4 with three or four
 * players the split screen's; a race alone (1) is told from the menus by cpu_menu.c. */
unsigned game_mode_of(unsigned racers);  /* cpu_menu.c */
#define GAME_MODE() game_mode_of(ld32(GAME_TOP_MODE))
/* mode 8 is not "racing": it can stay on in menus (Player Entry seen; the user's Extras/Theater after
 * story mode). This .sdata word is 1 in every menu dumped and 0 in races, paused or not (2026-11-07,
 * RAM dumps: Free Race, pause, quit dialog vs title, Player Entry, Normal Race, Extras) [likely]. */
#define GAME_MENU_FLAG       0x8021C1ACu
/* main.dol .bss: 0x10 before a race, 0xE during it (Free Race; 1P and 2P demo races), 0xA from the moment the
 * player crosses the finish line through the results screen; never flickered over a whole 3-lap Free Race
 * (2026-11-07, SR_RAMSAMPLE every step) [likely]. Story/Tag/Survival and 2P with one player finished: not
 * seen. Rejected: 0x8021C1B8 and the racer array at 0x801D746C (both flip for seconds during races). */
#define GAME_RACE_PHASE      0x801DFC80u
#define GAME_LAP_TOTAL       0x819D9378u  /* low 7 bits: the laps of this race (the lap routines compare racer +0x102A with it) */
#define GAME_RACE_FINISHED   0xAu

/* dvd.c statics (hang dumps only) */
#define DVD_EXECUTING        0x8021BD80u  /* DVDCommandBlock* */
#define DVD_PAUSE_FLAG       0x8021BD8Cu
#define DVD_PAUSING_FLAG     0x8021BD90u
#define DVD_FATAL_ERROR_FLAG 0x8021BD98u
#define DVD_CURR_COMMAND     0x8021BD9Cu
#define DVD_RESUME_FROM_HERE 0x8021BDA8u
#define DVD_DUMMY_BLOCK      0x801B3D00u

/* functions */
#define FN_OSSaveContext                 0x8000BB78u
#define FN_OSLoadContext                 0x8000BBF8u
#define FN_OSExitThread                  0x80010868u
#define FN_DecrementerExceptionCallback  0x8000A7E8u
#define FN_OSReschedule                  0x80010650u

/* OSContext layout */
#define CTX_GPR   0x000
#define CTX_CR    0x080
#define CTX_LR    0x084
#define CTX_CTR   0x088
#define CTX_XER   0x08C
#define CTX_FPR   0x090
#define CTX_SRR0  0x198
#define CTX_SRR1  0x19C
#define CTX_STATE 0x1A2
#define CTX_GQR   0x1A4

#define MSR_EE 0x8000u
