/* One-tap grind (Game rules option, off by default; players' request, 2026-12-26).
 *
 * Riders: after the jump a player presses A a second time in the air. The pad routine fn 818A699C turns that press
 * into racer +0xA28 bit 0x10000, which stays set until the landing; the racer's step tests it (818161B0) before it asks
 * for a rail (fn 8187C7D4: falling, above the rail, within 3 units). Computer racers get the bit from fn 818A3CCC
 * whenever a rail is in reach.
 *
 * Zero Gravity (read in its code, 2026-12-26; docs/notes/one-tap-grind.md): the step of a plain jump asks for a rail
 * every time, no button at all, so the A that jumps is the only one. In a trick jump (off a ramp) one A in the air is
 * needed, as in Riders. A rail is caught from 4.5 units away.
 *
 * With the option on a player gets those rules; every other condition of the game stays (falling, above the rail, a
 * gear that grinds, not on a rail already). A racer who only rode off an edge (state 7) keeps the original rule.
 *
 * It is game state. Online each player has their own choice: a joiner sends it with HELLO, the host hands out all of
 * them as one mask (settings_fix_one_tap_grind, netplay.c), so every machine runs every racer alike; a recording
 * keeps the mask. Nothing is remembered here from one step to the next: only the game's memory counts online. */
#include <stdint.h>
#include <stdlib.h>
#include "game_addrs.h"
#include "runtime.h"
#include "settings.h"

#define R_CPU          0xBCu     /* u8: not 0 = a computer racer */
#define R_ABILITY      0xBD0u    /* u32: bit 0 = this racer grinds */
#define R_INDEX        0x1029u   /* u8: racer number 0-7 */
#define R_STATE        0x1034u
#define SCENE_STEP     0x8021BB64u
#define REACH          4.5f      /* Zero Gravity's; Riders: 3 */
enum { ST_JUMP = 6, ST_TRICK_FIRST = 8, ST_TRICK_LAST = 13 };

static uint8_t g_asked[8];       /* this step's question to the rails is ours, not the game's */

/* 818161B0: may this racer catch a rail in this step? (game = the game's own answer, 0 / 1: A was pressed in the air) */
uint32_t one_tap_grind_gate(uint32_t racer, uint32_t game) {
    static int log = -1;
    if (log < 0) log = getenv("SR_GRAB_LOG") != NULL;
    uint32_t n = ld8(racer + R_INDEX);
    if (n >= 8) return game;
    uint32_t state = ld8(racer + R_STATE);
    int trick = state >= ST_TRICK_FIRST && state <= ST_TRICK_LAST, ask = 0;
    g_asked[n] = 0;
    if (log) {  /* tests: every change of state, with the place (a race's rails are found this way) */
        static uint8_t was[8];
        if (was[n] != state)
            rt_log("[grab] step %u racer %u cpu %u state %u -> %u at %.1f %.1f %.1f", ld32(SCENE_STEP), n, ld8(racer + R_CPU),
                   was[n], state, (double)ldf32(racer + 0x1E4u), (double)ldf32(racer + 0x1E8u), (double)ldf32(racer + 0x1ECu));
        was[n] = (uint8_t)state;
    }
    if (!ld8(racer + R_CPU) && (settings_one_tap_grind() >> n & 1u) && (ld32(racer + R_ABILITY) & 1u))
        ask = state == ST_JUMP || (trick && game);
    if (log && game && !ask) rt_log("[grab] step %u racer %u state %u: the game's own A", ld32(SCENE_STEP), n, state);
    if (!ask) return game;
    g_asked[n] = 1;
    return 1;
}

/* 8187C820: how far away the rail may be (reach = the game's) */
double one_tap_grind_reach(uint32_t racer, double reach) {
    uint32_t n = ld8(racer + R_INDEX);
    return n < 8 && g_asked[n] ? REACH : reach;
}

/* 8187C8A0: the racer is on the rail (tests: SR_GRAB_LOG=1) */
void one_tap_grind_caught(uint32_t racer) {
    static int log = -1;
    if (log < 0) log = getenv("SR_GRAB_LOG") != NULL;
    uint32_t n = ld8(racer + R_INDEX);
    if (log && n < 8)
        rt_log("[grab] step %u racer %u cpu %u state %u: on the rail, %s", ld32(SCENE_STEP), n, ld8(racer + R_CPU),
               ld8(racer + R_STATE), g_asked[n] ? "one-tap" : "original rule");
}
