/* Super Sonic tuning (Riders Rebuilt): every balance number in one place, two presets.
 *   balanced (default, 2026-11-25, the user's spec for the four-player Online Beta): stats a little above vanilla,
 *     boost 270 / 280 / 300 km/h, no held-boost climb, rings back only from the ring magnet and (much smaller)
 *     trick landings: nothing from grinding, flying, smashed objects or spin turns.
 *   classic (option "Limit Break"): the overpowered numbers of v0.9.0, when he first joined.
 * Limit Break is four parts, each with its own switch (settings.h SUPER_OPT_LB_*, all on by default); a part that is
 * off uses the balanced numbers:
 *   speed: top / drift / boost speeds, and the rings Lv. 4 and Lv. 5 need
 *   hold:  held boost (boost_hold.c), its climb to 350 km/h and its cost
 *   rings: ring rewards (smashed objects, spin turns, grinding, flying, trick landings)
 *   cost:  the boost costs what the gear itself asks (20000 fuel, about 18 rings)
 * Without Limit Break's cost part a boost costs 25 rings (option "25-ring boost", on by default) or 40.
 * The numbers apply to every racer on the Chaos Emerald gear (game_levels.c racer_uses_super_tuning), whoever rides it.
 * Online the host's choices are used by everyone (netplay.c WELCOME / recording header), so all of this is game
 * state: a change here must bump NET_COMPAT (net_compat.h) if two different builds could meet online.
 * Used by game_levels.c (stats, tiers, ring rewards, boost cost) and boost_hold.c (held boost). */
#ifndef SUPER_TUNING_H
#define SUPER_TUNING_H
#include <stdint.h>
#include "settings.h"

typedef struct SuperTune {
    float top[3], drift[3], boost[3];   /* km/h at base / Lv. 4 / Lv. 5 (vanilla Super Sonic: 182, 100, 250) */
    int hold_climb;                     /* held boost climbs to 350 km/h (classic) or stays at the boost speed */
    uint32_t hold_cost_num, hold_cost_den;  /* held boost costs this times the gear's rate */
    uint32_t replenish_num, replenish_den;  /* smashed objects / air rewards: share kept */
    uint32_t reward_max_rings;          /* one step's smashed-object rewards count up to this many rings */
    uint32_t spin_fuel;                 /* fuel per counted spin turn (1100 = about 1 ring) */
    uint32_t grind_num, grind_den;      /* grinding: share kept */
    uint32_t fly_knee, fly_growth_num, fly_growth_den, fly_num, fly_den;  /* flying: growth cut above the knee */
} SuperTune;

typedef struct SuperRingTune {
    uint32_t lv4_rings, lv5_rings;
    uint32_t trick_x_rings;            /* lower ranks scale proportionally */
    uint32_t boost_cost_rings;         /* 0 uses the gear's own cost */
} SuperRingTune;

enum { SUPER_TRICK_X_REWARD = 100000, SUPER_BOOST_25_RINGS = 25 };
static const SuperRingTune k_super_rings_balanced = {120u, 180u, 30u, 40u};
static const SuperRingTune k_super_rings_test     = {100u, 150u, 30u, 40u};
static const SuperRingTune k_super_rings_legacy   = {200u, 300u, 25u, 50u};
static const SuperRingTune k_super_rings_classic  = {200u, 300u, 75u, 0u};

static const SuperTune k_super_balanced = {
    {190.0f, 200.0f, 210.0f}, {102.0f, 105.0f, 108.0f}, {270.0f, 280.0f, 300.0f},
    0, 45u, 10u,
    0u, 1u, 0u, 0u,               /* no smashed-object / air rewards, no spin turns */
    0u, 1u,                       /* no grinding */
    260u, 3u, 4u, 0u, 1u,         /* no flying */
};

static const SuperTune k_super_classic = {   /* v0.9.0 */
    {195.0f, 220.0f, 240.0f}, {110.0f, 125.0f, 140.0f}, {270.0f, 300.0f, 330.0f},
    1, 29u, 10u,
    1u, 2u, 8u, 1600u,
    7u, 10u,
    260u, 3u, 4u, 9u, 20u,
};

int settings_super_classic(void);  /* settings.c: the option, or the room's / recording's value */
int settings_legacy_super_balance(void);  /* playback of older balanced recordings */
int settings_test_ring_thresholds(void);
static inline const SuperTune* super_tune_part(unsigned part) {
    return settings_limit_break(part) ? &k_super_classic : &k_super_balanced;
}
static inline const SuperTune* super_speed_tune(void)  { return super_tune_part(SUPER_OPT_LB_SPEED); }  /* top, drift, boost */
static inline const SuperTune* super_hold_tune(void)   { return super_tune_part(SUPER_OPT_LB_HOLD); }   /* hold_* */
static inline const SuperTune* super_reward_tune(void) { return super_tune_part(SUPER_OPT_LB_RINGS); }  /* the rest */

static inline float super_top_speed(const SuperTune* tune, int tier) {
    if (tune == &k_super_balanced) {
        static const float release_top[] = {186.0f, 190.0f, 195.0f};
        static const float first_test_top[] = {206.0f, 205.0f, 205.0f};
        const int revision = settings_super_top_speed_revision();
        if (revision == SUPER_TOP_RELEASE_012) return release_top[tier];
        if (revision == SUPER_TOP_FIRST_TEST) return first_test_top[tier];
    }
    return tune->top[tier];
}

static inline const SuperRingTune* super_ring_tune_part(unsigned part) {
    if (settings_limit_break(part)) return &k_super_rings_classic;
    if (settings_legacy_super_balance()) return &k_super_rings_legacy;
    return settings_test_ring_thresholds() ? &k_super_rings_test : &k_super_rings_balanced;
}
static inline const SuperRingTune* super_level_rings(void) { return super_ring_tune_part(SUPER_OPT_LB_SPEED); }  /* lv4 / lv5 */
static inline uint32_t super_trick_x_rings(void) { return super_ring_tune_part(SUPER_OPT_LB_RINGS)->trick_x_rings; }
/* rings a boost costs; 0 = the gear's own cost (Limit Break's cost part) */
static inline uint32_t super_boost_cost_rings(void) {
    const SuperRingTune* t = super_ring_tune_part(SUPER_OPT_LB_COST);
    if (!t->boost_cost_rings) return 0;
    return settings_emerald_boost_25() ? SUPER_BOOST_25_RINGS : t->boost_cost_rings;
}

#endif
