/* Turbulence by button (Gameplay option, on by default): a player is no longer pulled into another racer's
 * turbulence. While the game would pull them in, their view shows a Y button, and pressing Y enters it.
 *
 * How the game enters turbulence: the stream behind a racer is a track surface of its own, type 24 (racer +0x6C0,
 * u16). A racer who touches it goes through one of three copies of the same entry code (fn 818616B8, and the type 24
 * cases at 8185CD20 and 8185F4A4 of the two surface functions 8185BB4C / 8185E1A8), which sets the status bit 0x800
 * (+0xBA8), puts the racer on the surface and starts the wind effect; the riding states then see the bit and switch
 * to state 16 (+0x1034). A racer on the Heavy Bike is never given that surface, so none of this runs for it.
 *
 * Before that, the racer's step (fn 81810A20) asks the streams first (fn 818BFB44): a hit takes the place of the
 * track's own collision for that step, and a second question starts the pull towards the stream (rumble, speed).
 *
 * The hooks (config/GXEE8P/patches.txt) stand after those two questions and, as a second lock, at the top of the
 * three entry sites: turb_button_gate() says whether the stream is left out this step. For a player kept out the
 * answers become "no hit", so the step goes on with the plain track: no pull, no rumble, no entry (leaving out the
 * entry alone, the first version, kept the pull and cost the racer its track collision: user's play test,
 * 2026-12-24). With the option off, for computer racers and for gears the game keeps out, the game runs as before.
 *
 * It decides from game memory (the racer, its controller struct) and one setting, on game steps: the same on every
 * machine of an online room, which uses the host's setting (settings_fix_turb_button, netplay.c), and in a
 * recording. The prompt (turb_button_prompt, drawn by gx_render.c in the player's own view) is picture only.
 *
 * A track's own stream is not a choice (maintainer, 2026-12-25): where the track itself carries every racer through
 * the air on one (Babylon Garden has such a section), the game goes on as before, no button and no prompt. A tester
 * who did not hold Y there fell through, the stream being the only floor. Which stream a racer has met is its
 * +0xE90: 0 .. racers-1 is the stream behind that racer, the number after them the track's (seen 2026-12-25, an
 * eight-racer Babylon Garden race: every racer met stream 8 once a lap at the same place, and never its own number;
 * the game's stream question fn 818BFB44 compares the same field with the racer count 8021B8C0). */
#include <stdint.h>
#include <stdlib.h>
#include "game_addrs.h"
#include "runtime.h"
#include "settings.h"

#define PAD_STRUCTS    0x801AF9F0u   /* the game's controller structs, 0x30 per port; racer +0x0 points to its own */
#define PAD_STRUCT_SZ  0x30u
#define PAD_HELD       0x8u          /* u32: held buttons */
#define PAD_Y          0x0008u       /* B 0x0002, X 0x0004 (boost_hold.c), Y 0x0008 */
#define R_CPU          0xBCu         /* u8: not 0 = a computer racer (the attract demo's racers too) */
#define R_INDEX        0x1029u       /* u8: racer number 0-7 */
#define R_STATE        0x1034u
#define R_STREAM       0xE90u        /* u32: the stream this racer has met (0 .. racers-1: that racer's; then the track's) */
#define SCENE_STEP     0x8021BB64u   /* counts the scene's game steps */
#define PROMPT_STEPS   4u            /* the prompt stays this many steps after the last refused entry (no flicker) */

static uint32_t g_refused[8];        /* SCENE_STEP + 1 of the last entry kept back, 0 = none (picture only) */
static int g_log = -1;

/* A racer who went in keeps the choice until they are back on the track: letting go of Y while riding, or a jump or
 * trick out of the stream and back onto it, is no new question (user, 2026-12-26: with Y no longer held, the racer
 * landed on the floor under the stream, and on Running Gear left it after a moment). Game memory and this note only,
 * on game steps: the same on every machine. */
#define R_STATUS       0xBA8u        /* u32: 0x800 = on a stream */
#define STATE_GROUND   5u
static uint8_t g_riding[8], g_tap[8];
static uint16_t g_wait[8];
static int g_old = -1;               /* SR_TURB_OLD=1 (tests): the choice lasts only while Y is held, as in v0.16.2 */
static int g_test_tap = -1;          /* SR_TURB_TEST_TAP=1 (tests, with SR_TURB_TEST_CPU=1): a refused racer taps Y for 6 steps */

/* patches.txt, once a step for each racer (818160CC) */
void turb_button_step(uint32_t racer) {
    const uint32_t n = ld8(racer + R_INDEX), state = ld8(racer + R_STATE);
    if (n >= 8) return;
    if (g_old < 0) { g_old = getenv("SR_TURB_OLD") != NULL; g_test_tap = getenv("SR_TURB_TEST_TAP") != NULL; }
    const int on = state == 16 || (ld32(racer + R_STATUS) & 0x800u) != 0;
    if (g_log > 0) {
        static uint8_t was[8], was_on[8];
        if (was[n] != state || was_on[n] != on)
            rt_log("[turb] step %u racer %u gear %u: state %u -> %u, %s the stream, mode %u", ld32(SCENE_STEP), n, ld8(racer + 0xBBu), was[n],
                   state, on ? "on" : "off", ld8(racer + 0x102Fu));
        was[n] = (uint8_t)state; was_on[n] = (uint8_t)on;
    }
    {   /* SR_TURB_TEST_HAND=1 (tests): the computer driver of racer 0 hands over to player 1's controller when it is on a
         * stream, and takes over again two seconds after the ride */
        static int hand = -1, left;
        if (hand < 0) hand = getenv("SR_TURB_TEST_HAND") != NULL;
        if (hand && n == 0) {
            if (on) left = 120; else if (left) left--;
            if (left == 120 && ld8(racer + R_CPU)) st8(racer + R_CPU, 0);
            else if (!left && state >= STATE_GROUND && !ld8(racer + R_CPU)) st8(racer + R_CPU, 1);
        }
    }
    if (g_tap[n]) g_tap[n]--;
    if (g_wait[n]) g_wait[n]--;
    if (on) g_riding[n] = 1;
    else if (state <= STATE_GROUND) g_riding[n] = 0;
}

/* 1 = this racer stays out of the turbulence it has just touched (the prompt shows); 0 = the game goes on */
int turb_button_gate(uint32_t racer) {
    static int test_cpu = -1;  /* SR_TURB_TEST_CPU=1 (tests): computer racers count as players who never press Y */
    if (test_cpu < 0) test_cpu = getenv("SR_TURB_TEST_CPU") != NULL;
    if (g_log < 0) g_log = getenv("SR_TURB_LOG") != NULL;
    if (!settings_turb_button() || (ld8(racer + R_CPU) && !test_cpu)) return 0;
    uint32_t n = ld8(racer + R_INDEX), pad = ld32(racer);
    if (n >= 8) return 0;
    {   /* the track's own stream: not a choice */
        uint32_t racers = ld32(GAME_TOP_MODE), stream = ld32(racer + R_STREAM);
        if (racers < 1 || racers > 8) racers = 8;
        if (stream >= racers) {
            if (g_log) rt_log("[turb] step %u racer %u: stream %u is the track's own: the game goes on", ld32(SCENE_STEP), n, stream);
            g_refused[n] = 0;
            return 0;
        }
    }
    uint32_t held = 0;
    if (pad >= PAD_STRUCTS && pad < PAD_STRUCTS + 8 * PAD_STRUCT_SZ && (pad - PAD_STRUCTS) % PAD_STRUCT_SZ == 0 && !ld8(racer + R_CPU))
        held = ld32(pad + PAD_HELD);
    if (g_log)
        rt_log("[turb] step %u racer %u state %u held %04X: %s", ld32(SCENE_STEP), n, ld8(racer + R_STATE), held,
               held & PAD_Y ? "enters" : g_riding[n] && g_old <= 0 ? "stays" : "kept out");
    if (test_cpu && g_test_tap > 0) {
        if (!g_wait[n]) { g_tap[n] = 6; g_wait[n] = 400; }
        if (g_tap[n]) held |= PAD_Y;
    }
    if ((held & PAD_Y) || (g_riding[n] && g_old <= 0)) {
        g_refused[n] = 0;
        return 0;
    }
    g_refused[n] = ld32(SCENE_STEP) + 1;
    return 1;
}

/* picture: does this racer's view show the Y button now? (SR_TURB_SHOW=1: always, to check where it sits) */
int turb_button_prompt(unsigned racer_index) {
    static int show = -1;
    if (show < 0) show = getenv("SR_TURB_SHOW") != NULL;
    if (show) return racer_index < 8;
    if (racer_index >= 8 || !g_refused[racer_index] || !settings_turb_button()) return 0;
    uint32_t now = ld32(SCENE_STEP) + 1;
    if (now < g_refused[racer_index] || now - g_refused[racer_index] > PROMPT_STEPS) {
        g_refused[racer_index] = 0;
        return 0;
    }
    return ld8(GAME_PLAYERS + racer_index * GAME_PLAYER_SIZE + R_CPU) == 0;
}
