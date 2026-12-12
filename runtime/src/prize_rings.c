/* Prize rings (#55, offline option): rings for the Shop by finishing place. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "game_addrs.h"
#include "runtime.h"
#include "settings.h"
#include "overlay.h"

#define SAVE_BASE 0x81AAD000u
#define SAVE_SIZE 0x6F0u

/* SR_SAVEWATCH=1 (investigation): every change of the save data struct, with the race phase and player 1's rings
 * and place. Log only. */
static void save_watch(void) {
    static int on = -1;
    static uint8_t prev[SAVE_SIZE];
    static unsigned lines;
    if (on < 0) { const char* e = getenv("SR_SAVEWATCH"); on = e && atoi(e); if (on) memcpy(prev, mem_phys(SAVE_BASE), SAVE_SIZE); }
    if (!on || lines > 400) return;
    const uint8_t* now = mem_phys(SAVE_BASE);
    if (!memcmp(prev, now, SAVE_SIZE)) return;
    for (uint32_t o = 0; o < SAVE_SIZE; o += 4)
        if (memcmp(prev + o, now + o, 4)) {
            lines++;
            rt_log("[savewatch] step %u phase %u +0x%03X: %02X%02X%02X%02X -> %08X (P1 rings %u place %u mode %u)", ld32(0x8021BB64u),
                   ld32(GAME_RACE_PHASE), o, prev[o], prev[o + 1], prev[o + 2], prev[o + 3], ld32(SAVE_BASE + o),
                   ld32(GAME_PLAYERS + 0xB98u), ld8(GAME_PLAYERS + 0x102Cu) + 1u, (unsigned)GAME_MODE());
        }
    memcpy(prev, now, SAVE_SIZE);
}

/* The Shop's ring total: save data +0x6E8 (the results screen shows it; found in a memory card, 2026-12-11) */
#define SHOP_RINGS (SAVE_BASE + 0x6E8u)
#define SHOP_RINGS_MAX 999999u  /* the results screen shows six digits */

static uint32_t prize_for_place(unsigned place) {  /* 0 = 1st (user's amounts, 2026-12-10) */
    static const uint32_t k[8] = {200, 140, 100, 60, 20, 20, 20, 20};
    return place < 8 ? k[place] : 0;
}

/* a racer driven by a controller (not a CPU racer) */
static int human_racer(uint32_t racer) {
    uint32_t pad = ld32(racer);
    return pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + 4 * GAME_PAD_SIZE && (pad - GAME_PAD_BASE) % GAME_PAD_SIZE == 0;
}

/* Each player who crosses the finish line gets rings for the Shop by place. The game hands a finished racer to the
 * computer (racer +0xBC set), which is the moment of the finish for every player, also in split screen. Offline
 * only (settings_prize_rings: never online or in a recording); not in Time Attack (one racer). */
static void prize_rings(void) {
    static uint8_t was_cpu[8], armed[8];
    uint32_t mode = GAME_MODE();
    int race = mode == GAME_TOP_MODE_RACE || mode == GAME_TOP_MODE_MULTIPLAYER;
    for (unsigned i = 0; i < 8; i++) {
        uint32_t r = GAME_PLAYERS + i * GAME_PLAYER_SIZE;
        uint8_t cpu = ld8(r + 0xBCu) != 0;
        if (!race || ld32(GAME_RACE_PHASE) == 0x10u) {  /* menus, or before the start: a new race arms the human seats */
            armed[i] = race && !cpu && human_racer(r);
            was_cpu[i] = cpu;
            continue;
        }
        if (armed[i] && cpu && !was_cpu[i]) {
            armed[i] = 0;
            unsigned place = ld8(r + 0x102Cu);
            uint32_t add = prize_for_place(place);
            if (add && settings_prize_rings()) {
                uint32_t have = ld32(SHOP_RINGS), now = have + add > SHOP_RINGS_MAX ? SHOP_RINGS_MAX : have + add;
                st32(SHOP_RINGS, now);
                rt_log("[prize] P%u finished %u%s: +%u Shop rings (%u -> %u)", i + 1, place + 1,
                       place == 0 ? "st" : place == 1 ? "nd" : place == 2 ? "rd" : "th", add, have, now);
                char msg[96];
                snprintf(msg, sizeof msg, "Prize: +%u rings for the Shop", add);
                overlay_join_notice(msg);
            }
        }
        was_cpu[i] = cpu;
    }
}

void prize_step(void) { save_watch(); prize_rings(); }
