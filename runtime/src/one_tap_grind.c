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
 * One rule is ours: in a jump off a rail every other rail comes first, and the one left takes the racer back only from
 * 1.5 units (3 after an A in the air). Zero Gravity takes the nearest rail, which is the old one for most of the hop: rails
 * side by side were hard to change (user, 2026-12-26: Night Chase, 3.3 units apart, and the desert).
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
#define R_STATE_BEFORE 0x1035u   /* u8: the state before this one (fn 818D1AAC) */
#define R_RAIL_ENTRY   0x61Cu    /* the search's result at +0x5EC: the rail's data, */
#define R_RAIL_FOUND   0x624u    /* u16: found one, */
#define R_RAIL_NUMBER  0x628u    /* u16: its number; both stay as they are until another rail is found */
#define SCENE_STEP     0x8021BB64u
#define RAIL_LIST      0x81A17088u
#define REACH          4.5f      /* Zero Gravity's */
#define REACH_GAME     3.0f      /* Riders' */
#define REACH_BACK     1.5f      /* ours: back onto the rail just left, without A */
enum { ST_JUMP = 6, ST_TRICK_FIRST = 8, ST_TRICK_LAST = 13, ST_RAIL = 18 };

/* Inside one step only: */
static uint8_t g_asked[8];       /* this step's question to the rails is ours, not the game's */
static uint8_t g_pressed[8];     /* the game's own answer */
static int g_skip = -1;          /* the rail the search leaves out, -1 = none */
static uint32_t g_skip_entry;

/* Tests: the points of the stage's rails */
static void log_rails(void) {
    uint32_t list = ld32(RAIL_LIST);
    if (!list) return;
    for (uint32_t i = 0, count = ld32(list + 8u); i < count && i < 256u; i++) {
        uint32_t rail = ld32(list + 0xCu + 4u * i), points = ld32(rail + 4u), last = ld16(rail + 0x1Cu) - 1u;
        for (uint32_t k = 0; k <= last && k < 100u; k++) {
            uint32_t at = points + 0xCu * k;
            rt_log("[rail] %u: %u %.1f %.1f %.1f", i, k, (double)ldf32(at), (double)ldf32(at + 4u), (double)ldf32(at + 8u));
        }
    }
}

int g_rail_test;
uint8_t g_rail_ask[8];           /* gravity.c rail_over: on his way from one rail to the next */
/* 818161B0: may this racer catch a rail in this step? (game = the game's own answer, 0 / 1: A was pressed in the air) */
uint32_t one_tap_grind_gate(uint32_t racer, uint32_t game) {
    static int log = -1;
    if (log < 0) log = getenv("SR_GRAB_LOG") != NULL;
    uint32_t n = ld8(racer + R_INDEX);
    if (n >= 8) return game;
    if (g_rail_ask[n]) { g_asked[n] = 1; return 1; }
    if (g_rail_test && !n) { g_asked[0] = 1; return 1; }
    uint32_t state = ld8(racer + R_STATE);
    int trick = state >= ST_TRICK_FIRST && state <= ST_TRICK_LAST, ask = 0;
    g_asked[n] = 0;
    g_pressed[n] = game != 0;
    if (log) {  /* tests: every change of state, with the place (a race's rails are found this way) */
        static uint8_t was[8];
        if (n == 0 && state == 1 && was[0] != 1) log_rails();
        if (was[n] != state)
            rt_log("[grab] step %u racer %u cpu %u state %u -> %u at %.1f %.1f %.1f", ld32(SCENE_STEP), n, ld8(racer + R_CPU),
                   was[n], state, (double)ldf32(racer + 0x1E4u), (double)ldf32(racer + 0x1E8u), (double)ldf32(racer + 0x1ECu));
        was[n] = (uint8_t)state;
    }
    /* he jumps off a rail with left or right held: he wants to leave it. No rail in that jump, but with a second A in the air (user, 2026-12-30). Rooms: with
     * the next online number. It hangs on the game's memory and the step before alone, so it is the same on every machine */
    static uint8_t last[8], leaves[8];
    int next_rules(void);
    if (state != ST_JUMP) leaves[n] = 0;
    else if (last[n] == ST_RAIL && next_rules()) {
        const uint32_t pad = ld32(racer);
        const int own = pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + 8u * GAME_PAD_SIZE, x = own ? (int8_t)ld8(pad + 0x18u) : 0;
        leaves[n] = own && (x > 40 || x < -40 || (ld32(pad + 8u) & 3u));
        if (log) rt_log("[grab] step %u racer %u jumps off a rail, stick %d: %s", ld32(SCENE_STEP), n, x, leaves[n] ? "leaves it" : "stays with rails");
    }
    last[n] = (uint8_t)state;
    if (!ld8(racer + R_CPU) && (settings_one_tap_grind() >> n & 1u) && (ld32(racer + R_ABILITY) & 1u))
        ask = (state == ST_JUMP && (!leaves[n] || game)) || (trick && game);
    if (log && game && !ask) rt_log("[grab] step %u racer %u state %u: the game's own A", ld32(SCENE_STEP), n, state);
    if (!ask) return game;
    g_asked[n] = 1;
    return 1;
}

/* 8187C820, before the search (fn 818655CC): how far away the rail may be (reach = the game's). In a jump off a rail
 * that rail is left out: it is the nearest one for most of the hop and took the racer back every time. */
double one_tap_grind_reach(uint32_t racer, double reach) {
    uint32_t n = ld8(racer + R_INDEX);
    g_skip = -1;
    if (n >= 8 || !g_asked[n]) return reach;
    if (ld8(racer + R_STATE_BEFORE) == ST_RAIL) {
        g_skip = ld16(racer + R_RAIL_NUMBER);
        g_skip_entry = ld32(racer + R_RAIL_ENTRY);
    }
    return REACH;
}

/* 8186565C, in the search: is this the rail to leave out? */
int one_tap_grind_skip(uint32_t rail) { return g_skip >= 0 && (rail & 0xFFFFu) == (uint32_t)g_skip; }

/* 8187C824, after the search. No other rail in reach: the one left counts again, if A was pressed in the air (the
 * original rule) or the racer comes down right on it. The reach for a second search, 0 = none */
double one_tap_grind_again(uint32_t racer) {
    uint32_t n = ld8(racer + R_INDEX);
    if (g_skip < 0 || ld16(racer + R_RAIL_FOUND) || n >= 8) return 0.0;
    g_skip = -1;
    return g_pressed[n] ? REACH_GAME : REACH_BACK;
}

/* 8187C8E8, the end of the catch: a rail that was found but not caught must not pass for the one left */
void one_tap_grind_done(uint32_t racer, uint32_t caught) {
    if (g_skip >= 0 && !caught) {
        st16(racer + R_RAIL_NUMBER, (uint16_t)g_skip);
        st32(racer + R_RAIL_ENTRY, g_skip_entry);
    }
    g_skip = -1;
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
