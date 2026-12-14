/* Offline cheats on the F1 menu's Cheats page (the user, 2026-12-12): "Infinite air" and "Infinite rings".
 *
 * Both act once per racer per game step, at the end of the racer's fuel step (fn 81815C2C, racer r29; patches.txt
 * 81816108): the step has spent and gained air (+0x984), clamped the rings (+0xB98) and, for ring-powered gear
 * (+0x9D4 bit 0x400: the Chaos Emerald), mirrored the fuel into the rings; the racer's state handler runs next.
 * Only the local players' racers are touched (CPU flag +0xBC clear and a controller attached), and only while
 * the cheat is in effect (settings_inf_air / settings_inf_rings: never online, in recordings or replays, which run
 * on the deterministic clock), so a race with both off runs exactly as before.
 *
 *  - Infinite air: the tank is put back to the level's max air (level block racer +0x8DC + level x 0x38, +0x1C).
 *    Ring-powered gear runs on rings: its fuel is kept at least at one full tank (100 rings) and the ring mirror
 *    follows; more rings than that (999 cap) are kept.
 *  - Infinite rings: the rings are held at the most a racer may hold (g_ring_hold: 999 with "999 rings", else
 *    100). The game's own level check then raises the level as usual. Ring-powered gear: its fuel is set to that
 *    many rings' worth (max air x rings / 100), the ring mirror with it. */
#include <stdint.h>
#include "game_addrs.h"
#include "runtime.h"
#include "settings.h"

extern volatile int g_ring_hold;

static int local_player(uint32_t racer) {
    uint32_t d = racer - GAME_PLAYERS;
    if (d >= 8 * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE) return 0;
    uint32_t pad = ld32(racer);
    return ld8(racer + 0xBCu) == 0 && pad >= 0x801AF9F0u && pad < 0x801AF9F0u + 4u * 0x30u;
}

static uint32_t max_air(uint32_t racer) {
    uint32_t lv = ld8(racer + 0x102Eu);
    if (lv > 2) lv = 2;
    return ld32(racer + 0x8DCu + lv * 0x38u + 0x1Cu);
}

void cheats_fuel_step(uint32_t racer) {
    int air = settings_inf_air(), rings = settings_inf_rings();
    if ((!air && !rings) || !local_player(racer)) return;
    uint32_t full = max_air(racer);
    if (!full || full > 100000000u) return;
    int ring_gear = (ld32(racer + 0x9D4u) & 0x400u) != 0;
    uint32_t hold = (uint32_t)g_ring_hold;
    if (ring_gear) {
        int32_t fuel = (int32_t)ld32(racer + 0x984u);
        uint32_t want = fuel < 0 ? 0 : (uint32_t)fuel;
        if (rings) want = (uint32_t)((uint64_t)full * hold / 100u);
        if (air && want < full) want = full;
        if (want != (uint32_t)fuel) {
            st32(racer + 0x984u, want);
            st32(racer + 0xB98u, (uint32_t)((uint64_t)want * 100u / full));
        }
        return;
    }
    if (air && ld32(racer + 0x984u) != full) st32(racer + 0x984u, full);
    if (rings && ld32(racer + 0xB98u) != hold) st32(racer + 0xB98u, hold);
}

/* Wrong way ("No wrong-way fall", Game rules, on by default, offline only: settings.c g_ww_no_fall; the user
 * 2026-12-12: the sign and its sound go with it). The racer update fn 81810A20
 * (racer r30) sets racer +0xBA8 bit 0x10000000 while the racer faces against the course (818128D0); while it is set
 * (and a few other conditions hold) it counts racer +0xFEC up once a step and refreshes a grace time at +0xFF0;
 * going the right way lets +0xFF0 run out and then clears the count. At 81812BF4 a count of 5 seconds' worth
 * (5 x the steps per second at 8021B8E8, 300) makes the racer stop and fall: speed 0, +0xBA8 bit 0x40000000,
 * state 3 (fn 818D1AAC), whose handler (fn 81871D0C) puts him back on the course through the respawn fn 81817264
 * with his rings lost. The HUDs draw the turn-around sign from the same bit (818232C4 in fn 81822078, racer r22;
 * 81821628 in fn 818201C8, racer r29). */
extern volatile int g_ww_no_fall;  /* the sign goes with the fall (the user, 2026-12-12) */

int ww_no_fall(uint32_t racer) { return g_ww_no_fall && local_player(racer); }
int ww_no_sign(uint32_t racer) { return g_ww_no_fall && local_player(racer); }
