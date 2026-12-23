/* Exercise the actual runtime with synthetic guest RAM; no game data required. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../runtime/src/game_levels.c"
#include "../runtime/src/auto_spin.c"
#include "../runtime/src/super_flight.c"

uint8_t* ppc_mem_base_var;
volatile int g_ring_cap = 999;
static int online;
static int legacy_emerald_start;
static int enable_flight;
static int classic = 1;
static unsigned super_opts = SUPER_OPT_ALL;  /* the defaults: 25-ring boost and every Limit Break part on */
static int emerald_online = 1;
static int legacy_balance;
static int super_top_revision = SUPER_TOP_CURRENT;
static int legacy_levels;
static int test_ring_thresholds;
static int replenish;
int settings_super_flight(void) { return enable_flight; }
int settings_auto_spin(void) { return 1; }
uint32_t ppc_detclock_steps(void) { return 0; }
uint32_t vi_field_count(void) { return 0; }
int netplay_no_cpus(void) { return online; }
int netplay_emerald_start_50(void) { return !online && !legacy_emerald_start; }
int settings_ring_replenish(void) { return replenish; }
int settings_super_classic(void) { return classic; }
int settings_limit_break(unsigned part) { return classic && (super_opts & part) != 0; }
int settings_emerald_boost_25(void) { return (super_opts & SUPER_OPT_BOOST_25) != 0; }
int settings_emerald_start_60(void) { return (super_opts & SUPER_OPT_START_60) != 0 && g_ring_cap != 100; }
int settings_emerald_tuning_online(void) { return emerald_online; }
int settings_boost_hold(void) { return 1; }
int settings_legacy_super_balance(void) { return legacy_balance; }
int settings_super_top_speed_revision(void) { return super_top_revision; }
int settings_legacy_gear_levels(void) { return legacy_levels; }
int settings_test_ring_thresholds(void) { return test_ring_thresholds; }
int settings_no_ring_drain(void) { return 0; }
/* the rest of what game_levels.c, auto_spin.c and boost_hold.c link against */
volatile int g_keep_level;
int settings_levels45(void) { return 1; }
int netplay_fair_capsules(void) { return 0; }
int netplay_no_ring_capsules(void) { return 0; }
int netplay_in_session(void) { return online; }
int netplay_view_player(void) { return 0; }
int shoes_countdown_active(void) { return 0; }
void shoes_lock_pad(int port, GcPad* p) { (void)port; (void)p; }
void auto_online_pad_port(int port, GcPad* p) { (void)port; (void)p; }
void prize_step(void) {}
int rs_racer_row(uint32_t racer) { (void)racer; return -1; }
uint64_t rt_ticks(void) { return 0; }
void f_8188CC74(Cpu* c) { (void)c; assert(0 && "unexpected magnetic barrier spawn"); }
void rt_log(const char* fmt, ...) { (void)fmt; }
void rr_move_step(uint32_t racer) { (void)racer; }
uint32_t mmio_read(uint32_t ea, int size) { (void)ea; (void)size; assert(0); return 0; }
void mmio_write(uint32_t ea, uint32_t v, int size) { (void)ea; (void)v; (void)size; assert(0); }
static uint32_t player(int i) { return GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE; }
static void stats(uint32_t p, uint32_t block, float top, float drift, float boost) {
    st32(p + block + OFF_TOP, f32_as_u32(top / 216.0f));
    st32(p + block + OFF_DRIFT, f32_as_u32(drift / 216.0f));
    st32(p + block + OFF_BOOST, f32_as_u32(boost / 216.0f));
}
static void expect(uint32_t p, uint32_t block, uint32_t off, float shown) {
    assert(fabsf(u32_as_f32(ld32(p + block + off)) * 216.0f - shown) < 0.001f);
}

static void emerald_starting_fuel(void) {
    const uint32_t p = player(0);
    st8(p + 0x102E, 0);
    st32(p + 0x8DC + 0x1C, 110000);
    st8(p + GAME_RACER_GEAR, GAME_GEAR_CHAOS_EMERALD);
    /* 60 rings (the default), for every character on the gear, offline and online; not with the original rules */
    for (uint32_t character = GAME_CHAR_SHADOW; character <= GAME_CHAR_SUPER_SONIC; character++) {
        st8(p + GAME_RACER_CHARACTER, character);
        assert(lv_starting_fuel(p, 33000) == 66000);
        online = 1;
        assert(lv_starting_fuel(p, 33000) == 66000);
        online = 0;
    }
    g_ring_cap = 100;
    assert(lv_starting_fuel(p, 33000) == 55000);
    g_ring_cap = 999;
    super_opts = SUPER_OPT_ALL & ~SUPER_OPT_START_60;  /* the option off: 50 offline, the game's 30 online, as before */
    for (uint32_t character = GAME_CHAR_SHADOW; character <= GAME_CHAR_SUPER_SONIC; character++) {
        st8(p + GAME_RACER_CHARACTER, character);
        assert(lv_starting_fuel(p, 33000) == 55000);
    }
    online = 1;
    assert(lv_starting_fuel(p, 33000) == 33000);
    online = 0;
    legacy_emerald_start = 1;
    assert(lv_starting_fuel(p, 33000) == 33000);
    legacy_emerald_start = 0;
    super_opts = SUPER_OPT_ALL;
    st8(p + GAME_RACER_GEAR, 0);
    assert(lv_starting_fuel(p, 33000) == 33000);  /* another gear: untouched */
}

static void limit_break_super_progression(uint32_t character) {
    const uint32_t p = player(0), block = 0x8DC;
    lv_race_reset();
    classic = 1;
    st32(GAME_TOP_MODE, GAME_TOP_MODE_RACE);
    st32(GAME_RACE_PHASE, 14);
    st8(p + GAME_RACER_CHARACTER, character);
    st8(p + GAME_RACER_GEAR, GAME_GEAR_CHAOS_EMERALD);
    st8(p + 0xBC, 0);
    stats(p, block, 182, 100, 250);
    st32(p + block + OFF_COST, 20000);
    const uint32_t rings[] = {199, 200, 299, 300, 199};
    const int tier[] = {0, 1, 1, 2, 0};
    const float top[] = {195, 220, 240};
    const float drift[] = {110, 125, 140};
    const float boost[] = {270, 300, 330};
    for (unsigned i = 0; i < sizeof rings / sizeof *rings; i++) {
        st32(p + 0xB98, rings[i]);
        lv_racer_update(p);
        assert(lv_tier(p) == tier[i]);
        assert(ld32(p + block + OFF_COST) == 20000);
        expect(p, block, OFF_TOP, top[tier[i]]);
        expect(p, block, OFF_DRIFT, drift[tier[i]]);
        expect(p, block, OFF_BOOST, boost[tier[i]]);
    }
}

static void balanced_super_progression(uint32_t character) {
    const uint32_t p = player(0), block = 0x8DC;
    classic = 0;
    replenish = 1;
    legacy_balance = 0;
    lv_race_reset();
    st32(GAME_TOP_MODE, GAME_TOP_MODE_RACE);
    st32(GAME_RACE_PHASE, 14);
    st8(p + GAME_RACER_CHARACTER, character);
    st8(p + GAME_RACER_GEAR, GAME_GEAR_CHAOS_EMERALD);
    online = 1;
    assert(racer_uses_super_tuning(p));  /* decided by the gear: every character, online too */
    emerald_online = 0;                  /* the replay of an older online recording */
    assert(racer_uses_super_tuning(p) == (character == GAME_CHAR_SUPER_SONIC));
    emerald_online = 1;
    online = 0;
    st8(p + 0xBC, 0);
    stats(p, block, 182, 100, 250);
    st32(p + block + 0x1C, 110000);
    st32(p + block + OFF_COST, 9000);
    const uint32_t rings[] = {119, 120, 179, 180, 179, 119};
    const unsigned tier[] = {0, 1, 1, 2, 1, 0};
    const float top[] = {190.0f, 200.0f, 210.0f};
    for (unsigned i = 0; i < sizeof rings / sizeof *rings; i++) {
        st32(p + 0xB98, rings[i]);
        lv_racer_update(p);
        assert(g_lv[0].ext == tier[i]);
        assert(ld32(p + block + OFF_COST) == 25 * 1100);  /* the 25-ring boost, on by default */
        expect(p, block, OFF_TOP, top[tier[i]]);
        expect(p, block, OFF_BOOST, k_super_balanced.boost[tier[i]]);
    }
    const uint32_t rewards[] = {20000, 30000, 40000, 45000, 50000, 60000, 100000};
    const uint32_t fuel[] = {6600, 9900, 13200, 14850, 16500, 19800, 33000};
    for (unsigned i = 0; i < sizeof rewards / sizeof *rewards; i++)
        assert(lv_super_rewards(p, rewards[i], 0) == fuel[i]);
    assert(lv_super_rewards(p, 150000, 0) == 33000);
    g_site_raw[0] = 50000;
    assert(lv_super_rewards(p, 50000, 0) == 0);

    lv_race_reset();
    test_ring_thresholds = 1;
    st32(p + 0xB98, 100); lv_racer_update(p); assert(g_lv[0].ext == 1);
    st32(p + 0xB98, 150); lv_racer_update(p); assert(g_lv[0].ext == 2);
    test_ring_thresholds = 0;
    /* the 25-ring boost off: 40 rings, as before the option */
    super_opts = SUPER_OPT_LB_ALL;
    lv_racer_update(p);
    assert(ld32(p + block + OFF_COST) == 40 * 1100);
    super_opts = SUPER_OPT_ALL;
    lv_racer_update(p);
    assert(ld32(p + block + OFF_COST) == 25 * 1100);
    lv_race_reset();
    legacy_balance = 1;
    super_opts = SUPER_OPT_LB_ALL;  /* an older recording: no 25-ring boost */
    super_top_revision = SUPER_TOP_RELEASE_012;
    st32(p + 0xB98, 150); lv_racer_update(p);
    assert(g_lv[0].ext == 0 && ld32(p + block + OFF_COST) == 50 * 1100);
    expect(p, block, OFF_TOP, 186.0f);
    st32(p + 0xB98, 200); lv_racer_update(p); assert(g_lv[0].ext == 1);
    st32(p + 0xB98, 300); lv_racer_update(p); assert(g_lv[0].ext == 2);
    expect(p, block, OFF_TOP, 195.0f);
    assert(lv_super_rewards(p, 100000, 0) == 25 * 1100);
    super_top_revision = SUPER_TOP_FIRST_TEST;
    assert(super_top_speed(&k_super_balanced, 0) == 206.0f);
    assert(super_top_speed(&k_super_balanced, 1) == 205.0f);
    assert(super_top_speed(&k_super_balanced, 2) == 205.0f);
    super_top_revision = SUPER_TOP_CURRENT;
    legacy_balance = 0;
    super_opts = SUPER_OPT_ALL;
    lv_race_reset();
    assert(ld32(p + block + OFF_COST) == 9000);
}

/* Limit Break's four parts, one at a time: a part that is off uses the balanced numbers. */
static void limit_break_parts(uint32_t character) {
    const uint32_t p = player(0), block = 0x8DC;
    classic = 1;
    replenish = 1;
    lv_race_reset();
    st32(GAME_TOP_MODE, GAME_TOP_MODE_RACE);
    st32(GAME_RACE_PHASE, 14);
    st8(p + GAME_RACER_CHARACTER, character);
    st8(p + GAME_RACER_GEAR, GAME_GEAR_CHAOS_EMERALD);
    st8(p + 0xBC, 0);
    stats(p, block, 182, 100, 250);
    st32(p + block + 0x1C, 110000);
    st32(p + block + OFF_COST, 20000);
    /* every part on = Limit Break as before: its speeds, Lv. 4 at 200 rings, the gear's own boost cost, X trick 75 rings */
    super_opts = SUPER_OPT_ALL;
    st32(p + 0xB98, 150); lv_racer_update(p);
    assert(g_lv[0].ext == 0 && ld32(p + block + OFF_COST) == 20000);
    expect(p, block, OFF_TOP, 195); expect(p, block, OFF_BOOST, 270); expect(p, block, OFF_DRIFT, 110);
    assert(lv_super_rewards(p, 100000, 0) == 75 * 1100);
    /* speed off: balanced speeds and Lv. 4 at 120 rings; cost and rewards stay Limit Break's */
    super_opts = SUPER_OPT_ALL & ~SUPER_OPT_LB_SPEED;
    lv_racer_update(p);
    assert(g_lv[0].ext == 1 && ld32(p + block + OFF_COST) == 20000);
    expect(p, block, OFF_TOP, 200); expect(p, block, OFF_BOOST, 280); expect(p, block, OFF_DRIFT, 105);
    assert(lv_super_rewards(p, 100000, 0) == 75 * 1100);
    /* cost off: 25 rings with the 25-ring boost, 40 without; speeds stay Limit Break's */
    super_opts = SUPER_OPT_ALL & ~SUPER_OPT_LB_COST;
    lv_racer_update(p);
    assert(g_lv[0].ext == 0 && ld32(p + block + OFF_COST) == 25 * 1100);
    expect(p, block, OFF_TOP, 195);
    super_opts = SUPER_OPT_LB_ALL & ~SUPER_OPT_LB_COST;
    lv_racer_update(p);
    assert(ld32(p + block + OFF_COST) == 40 * 1100);
    /* rings off: the balanced trick reward (X = 30 rings), nothing from grinding */
    super_opts = SUPER_OPT_ALL & ~SUPER_OPT_LB_RINGS;
    lv_racer_update(p);
    assert(ld32(p + block + OFF_COST) == 20000);
    assert(lv_super_rewards(p, 100000, 0) == 30 * 1100);
    uint32_t pad_was = ld32(p);
    st32(p, 0x801AF9F0u);  /* a player's pad: the reward sites only tune players */
    st32(p + 0x988, 0);
    assert(lv_reward_site(0x8187BCACu, p, 10000) == 0 && g_site_paid[0] == 0);  /* grinding pays nothing */
    g_site_paid[0] = g_site_raw[0] = 0;
    super_opts = SUPER_OPT_ALL;
    assert(lv_reward_site(0x8187BCACu, p, 10000) == 7000 && g_site_paid[0] == 7000);  /* 7/10 of it */
    g_site_paid[0] = g_site_raw[0] = 0;
    st32(p, pad_was);
    /* Limit Break off: the parts do nothing */
    classic = 0;
    lv_racer_update(p);
    assert(g_lv[0].ext == 1 && ld32(p + block + OFF_COST) == 25 * 1100);
    expect(p, block, OFF_TOP, 200);
    classic = 1;
    lv_race_reset();
    assert(ld32(p + block + OFF_COST) == 20000);
}

/* A racer on another gear never gets the Chaos Emerald boost cost. */
static void other_gear_boost_cost(void) {
    const uint32_t p = player(0);
    lv_race_reset();
    classic = 0;
    super_opts = SUPER_OPT_ALL;
    st32(GAME_TOP_MODE, GAME_TOP_MODE_RACE);
    st32(GAME_RACE_PHASE, 14);
    st8(p + GAME_RACER_CHARACTER, GAME_CHAR_SHADOW);
    st8(p + GAME_RACER_GEAR, 0);
    st8(p + 0x102E, 2);
    stats(p, 0x8DC, 162, 50, 200); stats(p, BLK3, 180, 100, 250);
    st32(p + 0x8DC + OFF_COST, 25000); st32(p + BLK3 + OFF_COST, 40000);
    const uint32_t rings[] = {0, 150, 250};
    for (unsigned i = 0; i < 3; i++) {
        st32(p + 0xB98, rings[i]);
        lv_racer_update(p);
        assert(ld32(p + 0x8DC + OFF_COST) == 25000 && ld32(p + BLK3 + OFF_COST) == 40000);
    }
    lv_race_reset();
}
static void roster_progression(void) {
    const uint32_t p = player(0);
    lv_race_reset();
    st32(GAME_TOP_MODE, GAME_TOP_MODE_RACE);
    st32(GAME_RACE_PHASE, 14);
    st8(p + GAME_RACER_CHARACTER, 0);
    st8(p + GAME_RACER_GEAR, 0);
    st8(p + 0x102E, 2);
    stats(p, BLK3, 180, 100, 250);
    const uint32_t rings[] = {139, 140, 199, 200, 199, 139};
    const unsigned tier[] = {0, 1, 1, 2, 1, 0};
    for (unsigned i = 0; i < sizeof rings / sizeof *rings; i++) {
        st32(p + 0xB98, rings[i]);
        lv_racer_update(p);
        assert(g_lv[0].ext == tier[i]);
    }
    lv_race_reset();
    test_ring_thresholds = 1;
    st32(p + 0xB98, 100); lv_racer_update(p); assert(g_lv[0].ext == 1);
    st32(p + 0xB98, 200); lv_racer_update(p); assert(g_lv[0].ext == 2);
    test_ring_thresholds = 0;
    lv_race_reset();
    legacy_levels = 1;
    st32(p + 0xB98, 100); lv_racer_update(p); assert(!g_lv[0].ext);
    st32(p + 0xB98, 200); lv_racer_update(p); assert(g_lv[0].ext == 1);
    st32(p + 0xB98, 300); lv_racer_update(p); assert(g_lv[0].ext == 2);
    lv_race_reset();
    legacy_levels = 0;
}

static void shadow_held_boost(void) {
    void boost_hold_tick(uint32_t racer);
    float boost_hold_fov(void);
    const uint32_t p = player(0), timer = 0x8AC, fuel = 0x984;
    memset(mem_phys(p), 0, GAME_PLAYER_SIZE * 8);
    st32(p, GAME_PAD_BASE);
    st8(p + GAME_RACER_GEAR, GAME_GEAR_CHAOS_EMERALD);
    st8(p + GAME_RACER_CHARACTER, GAME_CHAR_SHADOW);
    st32(p + 0xA28, 0x400);  /* active native boost */
    stats(p, 0x8DC, 210, 100, 330);
    st32(p + 0x8DC + OFF_COST, 20000);
    for (int round = 0; round <= 2; round++) {  /* Limit Break off; on without its held-boost part; on */
        classic = round != 0;
        super_opts = round == 1 ? SUPER_OPT_ALL & ~SUPER_OPT_LB_HOLD : SUPER_OPT_ALL;
        int held = round == 2;
        st32(GAME_PAD_BASE + 8, 2);  /* B */
        st32(p + fuel, 100000);
        st32(p + timer, 119);
        boost_hold_tick(p);
        assert(boost_hold_fov() > 1.17f);
        st32(p + timer, 3);  /* the native tick is about to reach the hold window */
        boost_hold_tick(p);
        assert(ld32(p + timer) == (held ? 4u : 3u));
        assert(ld32(p + fuel) == (held ? 99516u : 100000u));
    }
    classic = 1;
    st32(GAME_PAD_BASE + 8, 0);
    st32(p + timer, 3);
    boost_hold_tick(p);
    assert(ld32(p + timer) == 3 && ld32(p + fuel) == 99516);
}
static void finished_race(int super) {
    uint32_t p = player(0), block = super ? 0x8DC : BLK3;
    lv_race_reset();
    st32(GAME_TOP_MODE, GAME_TOP_MODE_RACE); st32(GAME_RACE_PHASE, 14);
    st8(p + GAME_RACER_CHARACTER, super ? GAME_CHAR_SUPER_SONIC : 0);
    st8(p + GAME_RACER_GEAR, super ? GAME_GEAR_CHAOS_EMERALD : 0);
    st8(p + 0x102E, super ? 0 : 2); st32(p + 0xB98, 568);
    stats(p, block, super ? 182 : 180, 100, 250);
    lv_racer_update(p);
    assert(g_lv[0].ext == 2 && g_lv[0].levelup);
    /* Finish with feedback pending: all native hooks must retire it before consuming it. */
    st32(GAME_RACE_PHASE, GAME_RACE_FINISHED);
    lv_player_update(p);
    assert(!lv_super_player_update(p));
    expect(p, block, OFF_TOP, super ? 182 : 180);
    assert(!g_lv[0].applied && !g_lv[0].levelup && !g_lv[0].ext);
    uint8_t before[GAME_PLAYER_SIZE];
    for (unsigned b = 0; b < sizeof before; b++) before[b] = ld8(p + b);
    for (int repeat = 0; repeat < 100; repeat++) {
        /* Both orders occur: per-racer native hooks and simulation-step retirement. */
        if (repeat & 1) lv_racers_frame();
        lv_racer_update(p); lv_player_update(p); assert(!lv_super_player_update(p));
        if (!(repeat & 1)) lv_racers_frame();
        for (unsigned b = 0; b < sizeof before; b++) assert(ld8(p + b) == before[b]);
        assert(!g_lv[0].ext && !g_lv[0].levelup && !g_lv[0].applied);
    }
    /* A new race reapplies once; returning to a menu also retires before any hook. */
    st32(GAME_RACE_PHASE, 14); lv_racer_update(p); assert(g_lv[0].ext == 2);
    st32(GAME_TOP_MODE, 0); lv_player_update(p);
    assert(!lv_super_player_update(p) && !g_lv[0].applied);
    expect(p, block, OFF_BOOST, 250);
    st32(GAME_TOP_MODE, GAME_TOP_MODE_RACE);
    lv_race_reset();
}
int main(void) {
    ppc_mem_base_var = calloc(1, 32 * 1024 * 1024);
    assert(ppc_mem_base_var);
    st32(GAME_TOP_MODE, GAME_TOP_MODE_RACE);
    uint32_t p = player(0), q = player(1);
    st8(p + GAME_RACER_CHARACTER, GAME_CHAR_SUPER_SONIC);
    st8(p + GAME_RACER_GEAR, GAME_GEAR_CHAOS_EMERALD);
    st8(p + 0x1034, 5); /* shared ability mask is deliberately not a gear identifier */
    stats(p, 0x8DC, 182, 100, 250); stats(p, BLK3, 200, 100, 250);
    st32(p + 0x984, 12345); st32(p + 0x988, 67890);
    assert(lv_super_air_cap(p, 220000, 110000, 110000) == 220000);
    assert(lv_super_air_cap(p, 1200000, 110000, 110000) == 1098900);
    assert(lv_super_air_cap(p, UINT32_MAX, 110000, 0) == 0);
    assert(lv_super_air_cap(q, 220000, 110000, 110000) == 110000);
    const uint32_t rings[] = {0, 99, 100, 199, 200, 299, 300, 999, 300, 299, 199, 0};
    for (unsigned t = 0; t < sizeof rings / sizeof rings[0]; t++) {
        int e = rings[t] >= 300 ? 2 : rings[t] >= 200 ? 1 : 0;
        st32(p + 0xB98, rings[t]);
        uint8_t before[GAME_PLAYER_SIZE];
        for (unsigned b = 0; b < sizeof before; b++) before[b] = ld8(p + b);
        for (int repeat = 0; repeat < 100; repeat++) lv_racer_update(p);
        for (unsigned b = 0; b < sizeof before; b++) {
            int speed_field = 0;
            for (int f = 0; f < 3; f++)
                if (b >= 0x8DC + k_off[f] && b < 0x8DC + k_off[f] + 4) speed_field = 1;
            if (!speed_field) assert(ld8(p + b) == before[b]);
        }
        const float target[3][3] = {{195,110,270},{220,125,300},{240,140,330}};
        expect(p, 0x8DC, OFF_TOP, target[e][0]);
        expect(p, 0x8DC, OFF_DRIFT, target[e][1]);
        expect(p, 0x8DC, OFF_BOOST, target[e][2]);
        expect(p, BLK3, OFF_TOP, 200);
        assert(ld8(p + 0x102E) == 0 && ld32(p + 0xB98) == rings[t]);
        assert(ld32(p + 0x984) == 12345 && ld32(p + 0x988) == 67890);
        if (e) {
            assert(lv_hud_cell(p, 0x1234, 1) != 0x1234);
            assert(lv_hud_cell(p, 0x1234, 0) != 0x1234);
        }
        else assert(lv_hud_cell(p, 0x1234, 1) == 0x1234);
    }
    st32(p + 0xB98, 300); lv_racer_update(p);
    assert(lv_super_player_update(p) == 1 && lv_super_player_update(p) == 0);
    assert(ld8(p + 0x102E) == 0 && ld32(p + 0x988) == 67890);
    /* A partial stat rebuild uses the new boost baseline without compounding the other fields. */
    st32(p + 0x8DC + OFF_BOOST, f32_as_u32(280.0f / 216.0f)); lv_racer_update(p);
    expect(p, 0x8DC, OFF_TOP, 240); expect(p, 0x8DC, OFF_BOOST, 369.6f);
    g_ring_cap = 100; lv_racers_frame();
    assert(lv_super_air_cap(p, 220000, 110000, 110000) == 110000);
    expect(p, 0x8DC, OFF_TOP, 182); expect(p, 0x8DC, OFF_BOOST, 280);
    assert(!lv_super_player_update(p));
    /* Base-tier writes also need ownership: toggle, partial mods and constructor/reset restore originals. */
    g_ring_cap = 999; st32(p + 0xB98, 0); lv_racer_update(p);
    expect(p, 0x8DC, OFF_TOP, 195); expect(p, 0x8DC, OFF_BOOST, 302.4f);
    assert(!lv_super_player_update(p)); /* Base balance itself never queues level-up feedback */
    st32(p + 0x8DC + OFF_DRIFT, f32_as_u32(120.0f / 216.0f));
    for (int repeat = 0; repeat < 100; repeat++) lv_racer_update(p);
    expect(p, 0x8DC, OFF_TOP, 195); expect(p, 0x8DC, OFF_DRIFT, 132);
    lv_racer_reset(p); expect(p, 0x8DC, OFF_TOP, 182); expect(p, 0x8DC, OFF_DRIFT, 120);
    lv_racer_update(p); g_ring_cap = 100; lv_racers_frame();
    expect(p, 0x8DC, OFF_TOP, 182); expect(p, 0x8DC, OFF_DRIFT, 120);
    /* Standard Blue Star retains the original Lv.3 baseline and feedback mechanism. */
    g_ring_cap = 999; stats(q, BLK3, 180, 100, 250); st8(q + 0x102E, 2); st32(q + 0xB98, 300);
    lv_racer_update(q); lv_racer_update(p);
    expect(q, BLK3, OFF_TOP, 215); expect(q, BLK3, OFF_BOOST, 300);
    expect(p, 0x8DC, OFF_TOP, 195); /* still below 200 rings */
    lv_player_update(q); assert(ld8(q + 0x102E) == 1); st8(q + 0x102E, 2);
    /* A gear/character change restores only our still-owned fields. */
    st8(p + GAME_RACER_GEAR, 0); st8(p + GAME_RACER_CHARACTER, 0); lv_racer_update(p);
    expect(p, 0x8DC, OFF_TOP, 182); expect(p, 0x8DC, OFF_BOOST, 280);
    lv_race_reset(); expect(q, BLK3, OFF_TOP, 180);
    st32(q + 0xB98, 300); lv_racer_update(q);
    lv_racer_reset(q); /* new gear's unscaled top is exactly the old gear's raised top */
    st8(q + GAME_RACER_GEAR, 1); stats(q, BLK3, 215, 100, 250); lv_racer_update(q);
    expect(q, BLK3, OFF_TOP, 215 * k_top[2]);
    lv_race_reset(); expect(q, BLK3, OFF_TOP, 215);
    /* All eight racers have independent ownership; a race reset precedes identical rebuilds. */
    for (int i = 0; i < 8; i++) {
        uint32_t a = player(i); stats(a, BLK3, 180 + i, 100, 250);
        st8(a + 0x102E, 2); st32(a + 0xB98, i & 1 ? 200 : 140); lv_racer_update(a);
    }
    lv_race_reset();
    for (int i = 0; i < 8; i++) expect(player(i), BLK3, OFF_TOP, (float)(180 + i));
    assert(racer_index(GAME_PLAYERS + 1) == -1 && racer_index(GAME_PLAYERS + 8 * GAME_PLAYER_SIZE) == -1);
    finished_race(0); finished_race(1);
    online = 1;
    st32(GAME_TOP_MODE, 2);
    st32(GAME_RACE_PHASE, GAME_RACE_FINISHED);
    for (int i = 0; i < 2; i++) {
        uint32_t p = player(i);
        st32(p, GAME_PAD_BASE + GAME_PAD_SIZE * i);
        st8(p + GAME_RACER_GEAR, 0);
        st8(p + GAME_RACER_CHARACTER, i);
        st8(p + 0xBC, i == 0);
        st8(p + 0x102E, 2);
        st32(p + 0xB98, 140);
        stats(p, BLK3, 180, 100, 250);
    }
    lv_racers_frame();
    assert(!g_lv[0].ext && g_lv[1].ext == 1);
    st32(player(1) + 0xB98, 200);
    lv_racers_frame();
    assert(g_lv[1].ext == 2);
    GcPad pad = { .stick_x = 128, .stick_y = 128 };
    st16(player(1) + RACER_SPIN, 1);
    st8(player(1) + RACER_STATE, STATE_SPIN);
    auto_spin_pad(1, &pad, 150);
    assert(pad.stick_x != 128 || pad.stick_y != 128);
    pad.stick_x = pad.stick_y = 128;
    auto_spin_pad(0, &pad, 150);
    assert(pad.stick_x == 128 && pad.stick_y == 128);
    st8(player(1) + GAME_RACER_CHARACTER, GAME_CHAR_SUPER_SONIC);
    st8(player(1) + GAME_RACER_GEAR, GAME_GEAR_CHAOS_EMERALD);
    st8(player(1) + RACER_STATE, 5);
    assert(super_flight_anim(player(1), 1) == 1);
    enable_flight = 1;
    assert(super_flight_anim(player(1), 1) == 34);
    st8(player(1) + RACER_STATE, 18);
    assert(super_flight_anim(player(1), 27) == 27);
    st8(player(1) + 0xBC, 1);
    lv_racers_frame();
    assert(!g_lv[1].ext && !g_lv[1].applied);
    online = 0;
    roster_progression();
    emerald_starting_fuel();
    limit_break_super_progression(GAME_CHAR_SUPER_SONIC);
    limit_break_super_progression(GAME_CHAR_SHADOW);
    balanced_super_progression(GAME_CHAR_SUPER_SONIC);
    balanced_super_progression(GAME_CHAR_SHADOW);
    limit_break_parts(GAME_CHAR_SUPER_SONIC);
    limit_break_parts(GAME_CHAR_SHADOW);
    other_gear_boost_cost();
    shadow_held_boost();
    puts("game_levels: thresholds, ownership/mods, resource isolation, finished-phase retirement, feedback, reset and eight racers PASS");
    free(ppc_mem_base_var);
}
