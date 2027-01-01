/* Sonic's Shoes: the extra Extreme Gear (docs/SONICS_SHOES_MASTER_SPEC.md, docs/notes/sonics-shoes-roadmap.md).
 *
 * The recompiler moves the game's gear table and its per-gear side tables into free memory above the REL bss
 * (config moves.txt), with room for both entries, and raises the bounds that walk them (imm.txt). After the REL
 * is linked (loader.c) this file appends the shoes, cloned from the player's own disc data:
 *   - the record: a copy of the first skate (type 1) gear Sonic may ride, Sonic only, its own model/flag index
 *     (one past the highest in use), no shop cost, no exhaust trails (the glowing streak);
 *   - every moved side table indexed by gear id gets the cloned gear's entry (model files, sounds, effects);
 *   - the gear -> flag table and the shop selector get the new flag.
 * Nothing here names a gear id: the source and the new id come from the data. Without the moves (another
 * edition) the tables keep their size and the shoes are not offered (shoes_gear_id() < 0). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "gear_icon.h"
#include "recomp_table.h"
#include "runtime.h"
#include "gear_ability.h"
#include "settings.h"
#include "running_shoes.h"

unsigned long long gx_frames_presented(void);

#define GEAR_REC 0x1D0u
#define GEAR_FLAG_TABLE 0x819D38B0u   /* u8 per gear: its flag index (status byte), Player Entry ownership */
#define GEAR_SELECTOR 0x819D55F8u     /* shop grid: (u16 flag, s16 character) */

/* One gear per Running Shoes row (running_shoes.c), in table order after the game's own gears. */
static int g_rs_gear[RS_ROWS] = {-1, -1, -1, -1, -1, -1};  /* its gear id, -1 = not added */
static int g_rs_flag[RS_ROWS] = {-1, -1, -1, -1, -1, -1};  /* its model / flag index (the save's gear status byte) */
static int g_clone = -1;  /* the skate gear every Running Shoes gear is cloned from */

int shoes_gear_id(void) { return g_rs_gear[0]; }
int shoes_gear_clone(void) { return g_clone; }
int rs_gear_of_row(int row) { return row >= 0 && row < RS_ROWS ? g_rs_gear[row] : -1; }
int shoes_gear_flag(void) { return g_rs_flag[0]; }

/* the Running Shoes row of a gear id, -1 = another gear */
int rs_row_of_gear(uint32_t gear) {
    for (int row = 0; row < rs_count(); ++row)
        if (g_rs_gear[row] >= 0 && (int8_t)gear == g_rs_gear[row]) return row;
    return -1;
}

/* the row of a racer (guest address) on its own character's Running Shoes, -1 = not */
int rs_racer_row(uint32_t racer) {
    int row = rs_row_of_gear(ld8(racer + GAME_RACER_GEAR));
    /* an added character's pair: only that character is offered the gear, and in the menus its seat still holds its
     * base's id (the Player Entry card of Blaze's Shoes stood still: the row was not found) */
    if (row >= 0 && rs_row_added(row)) return row;
    return row >= 0 && ld8(racer + GAME_RACER_CHARACTER) == rs_row(row)->character ? row : -1;
}

static const RecompMove* find_move(uint32_t from) {
    for (unsigned i = 0; i < g_data_move_count; i++)
        if (g_data_moves[i].from == from) return &g_data_moves[i];
    return NULL;
}

/* side tables indexed by gear id (each moved with room for one more entry): bytes per gear */
typedef struct { uint32_t from, stride; } SideTable;
static const SideTable k_side[] = {
    {GEAR_FLAG_TABLE, 1},
};

void rel_moves_linked(void) {
    const RecompMove* m = find_move(GAME_GEAR_TABLE);
    if (!m) { rt_log("[shoes] the gear table is not moved: Running Shoes not added"); return; }
    /* the Running Shoes switch (off: no Running Shoes gear exists, the gear tables stay as the disc has them) */
    if (!rs_enabled()) return;
    const uint32_t rows = (uint32_t)rs_count();
    uint32_t n = m->size / GEAR_REC;
    if ((n + rows) * GEAR_REC > m->cap) { rt_log("[shoes] no room in the moved gear table"); return; }
    for (size_t i = 0; i < sizeof k_side / sizeof k_side[0]; i++) {
        const RecompMove* s = find_move(k_side[i].from);
        if (!s || s->size < n * k_side[i].stride || s->cap < (n + rows) * k_side[i].stride) {
            rt_log("[shoes] side table %08X not moved: Running Shoes not added", k_side[i].from);
            return;
        }
    }
    uint32_t table = m->to;
    int src = -1, top = 0;
    for (uint32_t g = 0; g < n; g++) {
        uint32_t r = table + g * GEAR_REC;
        if (src < 0 && ld8(r + 0x04) == 1 && (ld32(r + 0x00) & 1u)) src = (int)g;
        if (ld8(r + 0x05) > top) top = ld8(r + 0x05);
    }
    if (src < 0) { rt_log("[shoes] no skate gear for Sonic in the table: Running Shoes not added"); return; }
    const RecompMove* sel = find_move(GEAR_SELECTOR);
    if (!sel || sel->size + 4 * rows > sel->cap || top + (int)rows >= 88) {
        rt_log("[shoes] selector or save status has insufficient capacity");
        return;
    }
    for (unsigned i = 0; i < rows; ++i) {
        uint32_t id = n + i, flag = (uint32_t)top + 1 + i;
        uint32_t dst = table + id * GEAR_REC;
        memcpy(mem_phys(dst), mem_phys(table + (uint32_t)src * GEAR_REC), GEAR_REC);
        st32(dst, 1u << rs_row((int)i)->character);  /* only its own character may pick it */
        st8(dst + 5, (uint8_t)flag);
        st16(dst + 6, 0);
        st8(dst + 0xC8 + 0x81, 0);
        st8(dst + 0xC8 + 0x84 + 0x81, 0);
        st8(find_move(GEAR_FLAG_TABLE)->to + id, (uint8_t)flag);
        st16(sel->to + sel->size + 4 * i, (uint16_t)flag);
        st16(sel->to + sel->size + 4 * i + 2, 0xFFFFu);
    }
    g_clone = src;
    for (unsigned i = 0; i < rows; ++i) {
        g_rs_gear[i] = (int)(n + i);
        g_rs_flag[i] = top + 1 + (int)i;
        rt_log("[shoes] %s added as gear %d (cloned from skate gear %d, flag %d)", rs_row((int)i)->gear_name, g_rs_gear[i],
               g_clone, g_rs_flag[i]);
    }
}

/* the gear record of a row (guest address), 0 = not added */
static uint32_t rs_gear_record(int row) {
    if (row < 0 || row >= rs_count() || g_rs_gear[row] < 0) return 0;
    return find_move(GAME_GEAR_TABLE)->to + (uint32_t)g_rs_gear[row] * GEAR_REC;
}

/* mods_data.c: [gear.<name>] of a Running Shoes gear ("Shadow's Shoes"), 0 = no such gear */
uint32_t rs_gear_record_named(const char* name) {
    for (int row = 0; row < rs_count(); ++row) {
        const char *a = rs_row(row)->gear_name, *b = name;
        while (*a && *b && (*a | 32) == (*b | 32)) a++, b++;
        if (!*a && !*b) return rs_gear_record(row);
    }
    return 0;
}

/* once a presented frame after the REL is linked: the shoes are owned from the start (in memory) */
static volatile unsigned g_frames;
void shoes_attack_trace(void);
int shadow_skate_model(void);  /* game_mods.c */
void shoes_gear_frame(void) {
    g_frames++;
    shoes_attack_trace();
    if (g_rs_gear[0] < 0) return;
    /* Online too since NET_COMPAT 21: both Shoes are ordinary game state, the same on every machine. Everything
     * that changes game memory for them follows only game memory and the session's fixed settings, never a local
     * file or a local option (the skate model: shadow_skate_model; Sonic's pace: rr_run.c). */
    for (int row = 0; row < rs_count(); ++row) {
        if (g_rs_gear[row] < 0) continue;
        /* only its own character may pick it, and it is owned from the start */
        st32(rs_gear_record(row), 1u << rs_row(row)->character);
        uint32_t status = GAME_GEAR_STATUS + (uint32_t)g_rs_flag[row];
        if (!(ld8(status) & 1)) st8(status, (uint8_t)(ld8(status) | 1));
    }
}

/* a gear id for a game list that holds only the game's own gears (#59): the Shoes read the entry of the skate gear
 * they were cloned from */
uint32_t shoes_side_gear(uint32_t gear) {
    if (rs_row_of_gear(gear) >= 0 && (int32_t)gear == (int8_t)gear) return (uint32_t)g_clone;
    {   /* added gears (gear/<Name>/): the entry of the gear their record was copied from */
        int char_slots_gear_source(uint32_t gear);
        const int from = char_slots_gear_source(gear);
        if (from >= 0) return (uint32_t)from;
    }
    return gear;
}

/* is this racer (guest address) on Running Shoes that run on foot (Sonic's) / that skate on air jets (Shadow's)? The
 * style-specific animation and gameplay code asks these; rs_racer_row() asks for any Running Shoes. */
int shoes_racer_on(uint32_t racer) {
    int row = rs_racer_row(racer);
    return row >= 0 && rs_row(row)->style == RS_STYLE_RUN;
}

/* on Running Shoes that run the way Sonic does: Sonic himself, or a character whose row borrows his clips */
int shoes_like_sonic(uint32_t racer) {
    int row = rs_racer_row(racer);
    if (row < 0 || rs_row(row)->style != RS_STYLE_RUN) return 0;
    return rs_row(row)->character == 0 || (rs_row(row)->clips && !strcmp(rs_row(row)->clips, "Sonic"));
}

int shadow_shoes_racer(uint32_t racer) {
    int row = rs_racer_row(racer);
    return row >= 0 && rs_row(row)->style == RS_STYLE_AIR;
}

/* ---- the category's stats (running_shoes.h RS_STAT_PERCENT / RS_AIR_PERCENT) ---- */
static int rs_buffed(uint32_t racer) {
    static int off = -1;
    if (off < 0) { const char* e = getenv("SR_SHOES_STATS"); off = e && *e == '0'; }  /* tests: 0 = the skate gear's own */
    return !off && settings_running_gear_stats() && rs_racer_row(racer) >= 0;
}

static float scale_f32(uint32_t addr, float k) {
    uint32_t bits = ld32(addr);
    float v;
    memcpy(&v, &bits, 4);
    v *= k;
    memcpy(&bits, &v, 4);
    st32(addr, bits);
    return v;
}

static uint32_t percent_u32(uint32_t v, uint32_t percent) { return (uint32_t)(((uint64_t)v * percent + 50) / 100); }

/* The end of the game's stat constructor (818F2604), which builds the racer's three level blocks from the character,
 * the gear and the course from nothing each time: so the percentages never add up. The tank keeps its size: a bigger
 * one would give back the air the higher costs take. */
void rs_stats_built(uint32_t racer) {
    if (racer < GAME_PLAYERS || (racer - GAME_PLAYERS) % GAME_PLAYER_SIZE || (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE >= 8)
        return;
    void char_slots_stats_built(uint32_t racer);
    char_slots_stats_built(racer);
    int row = rs_racer_row(racer);
    if (row < 0) return;
    const int on = rs_buffed(racer);
    const float k = on ? (float)RS_STAT_PERCENT / 100.0f : 1.0f;
    const uint32_t p = on ? RS_AIR_PERCENT : 100u;
    for (uint32_t lv = 0; lv < 3; ++lv) {
        uint32_t b = racer + 0x8DCu + lv * 0x38u;
        /* the three speed steps (+0x08 = top speed) and the acceleration in each, off-road, drift dash, boost */
        static const uint8_t k_f[] = {0x00, 0x04, 0x08, 0x0C, 0x10, 0x14, 0x18, 0x30, 0x34};
        float v[9];
        for (int i = 0; i < 9; ++i) v[i] = scale_f32(b + k_f[i], k);
        /* the boost's and the tornado's air; the steady drain (+0x20, +0x24): rs_air_drain */
        /* the boost's is a rate: 120 steps of it (shoes_hold_cost) */
        st32(b + 0x28u, on ? percent_u32(ld32(b + 0x1Cu), RS_BOOST_TANK_PERCENT) : ld32(b + 0x28u));
        st32(b + 0x2Cu, percent_u32(ld32(b + 0x2Cu), p));
        rt_log("[shoes] stats %s Lv. %u%s: top %.1f, drift dash %.1f, boost %.1f km/h, off-road %.1f, acceleration %.5f %.5f %.5f, "
               "air: tank %u, boost %u, tornado %u, a step riding %u, drifting %u, both x %u%%", rs_row(row)->gear_name, lv + 1,
               on ? "" : " (skate gear's own)", v[2] * 216.0f, v[7] * 216.0f, v[8] * 216.0f, v[6], v[3], v[4], v[5],
               ld32(b + 0x1Cu), ld32(b + 0x28u), ld32(b + 0x2Cu), ld32(b + 0x20u), ld32(b + 0x24u), p);
    }
    /* cornering: +0x998 the speed kept while turning at top speed, +0x99C / +0x9A0 the turn rate slow / fast */
    float c0 = scale_f32(racer + 0x998u, k), c1 = scale_f32(racer + 0x99Cu, k), c2 = scale_f32(racer + 0x9A0u, k);
    rt_log("[shoes] stats %s cornering: grip %.4f, turn %.5f slow %.5f fast", rs_row(row)->gear_name, c0, c1, c2);
    void emerald_stats_built(uint32_t racer);
    emerald_stats_built(racer);
    void chaos_stats_built(uint32_t racer);
    chaos_stats_built(racer);
}

/* 81815FB8: the air this step takes for riding, drifting and holding a jump. Whole units, 16 a step for riding: the
 * part under one unit is spread over the steps by the race's own step counter, so the sum is right and every machine
 * takes the same. */
uint32_t rs_air_drain(uint32_t racer, uint32_t drain) {
    if ((int32_t)drain <= 0 || !rs_buffed(racer)) return drain;
    uint32_t n = ld32(0x8021BB64u) % 100u, more = drain * (RS_AIR_PERCENT - 100u);
    return drain + (n + 1u) * more / 100u - n * more / 100u;
}

enum {
    R_AIR = 0x984,
    R_BOOST_COST = 0x904,
    R_LEVEL = 0x102E,
    R_ACTION = 0xA28,
    R_PREVIOUS_ACTION = 0xA2C,
    R_ACCELERATION = 0xAA8,
    R_SPEED = 0xAAC,
    BOOST_BUTTONS = 0x0006,
    BOOST_ACTIVE = 0x0400,
    BOOST_ACTION = 0x2400,  /* paid boost request and active boost, as set by native B/X input */
    BOOST_BUFFER_STEPS = 20,  /* a tap released up to 1/3 s before GO still fires at GO */
};

/* The director sets progress to the race kind + 3 as the countdown reaches GO. Kinds: 100 Story, 200 and up the
 * other modes (game-addresses.md, 'Next scene'); Story was left out before, so the Shoes never started there. */
static const uint32_t RACE_KIND = 0x81A16CA0u;
static const uint32_t RACE_PROGRESS = 0x81A16CA4u;
static const uint32_t SCENE_STEP = 0x8021BB64u;
static uint32_t boost_pressed[8];
static uint32_t boost_held[8];  /* B/X held on the previous countdown step: a new press is held now, not then */

int shoes_countdown_active(void);
static int shoes_local_racer(uint32_t racer);
int netplay_in_session(void);

/* Start charge (user, 2026-12-17): during the countdown a Running character holds A to curl into a spin ball and
 * raise a needle; letting go lets it fall. With the needle inside the green zone at GO the racer leaves the line
 * in the ball at 250 km/h, once, at no air cost. Whole numbers only, from the game's own held bits, so every
 * machine online gets the same result. */
enum {
    CHARGE_MAX = 65536,
    /* The needle has a speed of its own that eases towards "rising" while B is held and "falling" while it is up
     * (a fifth of the difference each step), so it never jumps: a hold climbs smoothly (empty to full in about
     * 2.2 s), taps hold it nearly still, and letting go sinks slowly. */
    CHARGE_RISE = 900,         /* per step, B held (user, 2026-12-17: the first tuning was too slow and too easy) */
    CHARGE_FALL = 700,         /* per step, B up */
    CHARGE_EASE = 4,
    CHARGE_GREEN_LO = 45875,   /* 70 % */
    CHARGE_GREEN_HI = 53740,   /* 82 %: above it at GO = the penalty */
    CHARGE_SHOW = 2000,        /* the ball shows from 3 % */
    CHARGE_PAD_B = 0x0002,     /* the game's held bits (A 0x0001, B 0x0002, X 0x0004) */
    CHARGE_LAUNCH_STEPS = 120, /* the spin dash is a real boost of the game's own length (its timer starts at 120) */
    CHARGE_LOCK_STEPS = 240,   /* no boost for 4 s after GO, and nobody is hurt by the blast-off (user, 2026-12-29: it was unfair) */
    CHARGE_LOCK_ROOMS = 120,   /* in rooms, until the online number is past 82: 2 s, as v0.16.7 has it */
    CHARGE_PENALTY_STEPS = 140,/* no input and no speed for 2.3 s after an overcharge (state 28 lasts about that) */
};
static const float CHARGE_LAUNCH_SPEED = 250.0f / 216.0f;
#define CHARGE_SOUND_ID 0xA9011E00u  /* the skate gear's Lv. 2 spin dash (PC log 2026-12-17, asked from 8189768C) */
static int32_t charge_needle[8], charge_vel[8], charge_launch[8], charge_sound[8], charge_lock[8], charge_penalty[8];
static uint8_t charge_a[8];  /* the ball is up (the needle is off the floor) */
/* after GO, for the aura only (gx_charge_aura.h): 2 launched from the green, 3 the charge failed; steps since; the
 * needle and zone it ended on */
static uint8_t aura_phase[8], aura_age[8], aura_level[8], aura_zone[8];
static uint32_t charge_air[8];  /* the air at GO, given back after the dash's boost has charged for itself */

/* netplay.c, when a session starts: every machine begins from the same charge state */
void shoes_charge_reset(void) {
    memset(charge_needle, 0, sizeof charge_needle); memset(charge_vel, 0, sizeof charge_vel);
    memset(charge_launch, 0, sizeof charge_launch); memset(charge_sound, 0, sizeof charge_sound);
    memset(charge_lock, 0, sizeof charge_lock); memset(charge_penalty, 0, sizeof charge_penalty);
    memset(charge_a, 0, sizeof charge_a); memset(charge_air, 0, sizeof charge_air);
    void shoes_grind_reset(void);
    shoes_grind_reset();
}
static int charge_on(void) {
    static int off = -1;
    if (off < 0) off = getenv("SR_NOSTARTCHARGE") != NULL;
    /* Online too since NET_COMPAT 47 (user, 2026-12-18): it reads each racer's own controller struct and keeps its
     * state per racer, so every machine computes the same thing; shoes_charge_reset clears it when a session starts. */
    return !off;
}

/* State sync (statesync.inc): a racer's start charge as its owner's machine has it. The charge is worked out here
 * for every racer from its controller, but another machine's controller arrives a packet at a time, so its copy's
 * needle went its own way and the ball and the glow of the other players were not shown (picture, 2026-12-24).
 * The owner sends these 12 bytes with the racer while there is anything to show; the others take them as they are.
 * Drawing and sound only: the dash itself comes with the racer's record. 0 = nothing to send. */
int shoes_charge_pack(unsigned seat, uint8_t* out) {
    if (seat >= 8) return 0;
    static uint8_t tail[8];  /* a few sends after it ends, so the others see it end */
    int on = charge_a[seat] || charge_needle[seat] || aura_phase[seat] || charge_launch[seat] > 0;
    if (on) tail[seat] = 6; else if (tail[seat]) tail[seat]--; else return 0;
    int32_t n = charge_needle[seat], l = charge_launch[seat];
    out[0] = (uint8_t)n; out[1] = (uint8_t)(n >> 8); out[2] = (uint8_t)(n >> 16); out[3] = (uint8_t)(n >> 24);
    out[4] = (uint8_t)l; out[5] = (uint8_t)(l >> 8);
    out[6] = charge_a[seat]; out[7] = aura_phase[seat]; out[8] = aura_zone[seat]; out[9] = aura_level[seat];
    out[10] = aura_age[seat]; out[11] = 0;
    return 12;
}
void shoes_charge_unpack(unsigned seat, const uint8_t* in, int n) {
    if (seat >= 8 || n < 12) return;
    /* numbers from another machine: kept inside what this file itself ever sets */
    int32_t nd = (int32_t)((uint32_t)in[0] | (uint32_t)in[1] << 8 | (uint32_t)in[2] << 16 | (uint32_t)in[3] << 24);
    int32_t la = (int16_t)(in[4] | in[5] << 8);
    charge_needle[seat] = nd < 0 ? 0 : nd > CHARGE_MAX ? CHARGE_MAX : nd;
    charge_launch[seat] = la < 0 ? 0 : la > CHARGE_LAUNCH_STEPS ? CHARGE_LAUNCH_STEPS : la;
    if (in[6] && !charge_a[seat]) charge_sound[seat] = 1;  /* the curl-up sound, once, as when it happens here */
    charge_a[seat] = in[6] != 0; aura_phase[seat] = in[7] & 3; aura_zone[seat] = in[8] > 2 ? 0 : in[8]; aura_level[seat] = in[9]; aura_age[seat] = in[10];
}

/* render and HUD side: 1 while the racer shows the ball (A held in the countdown, or the launch after GO) */
int shoes_charge_ball(uint32_t racer) {
    if (racer < GAME_PLAYERS) return 0;
    unsigned seat = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    if (seat >= 8) return 0;
    return (shoes_countdown_active() && charge_a[seat]) || charge_launch[seat] > 0;
}

/* the gauge takes its colours from the character in that seat */
/* The start charge as the aura shows it: 0 = none; else *packed = needle (0-255) | zone << 8 (0 under the green, 1 in
 * it, 2 over it) | phase << 10 (1 charging, 2 launched, 3 failed or let go) | steps into the phase << 12. Read only:
 * the charge itself (timing, zones, boost) is untouched. */
int shoes_charge_aura(uint32_t racer, uint32_t* packed) {
    unsigned seat = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    if (racer < GAME_PLAYERS || seat >= 8 || !charge_on()) return 0;
    if (shoes_countdown_active() && charge_a[seat]) {
        int32_t n = charge_needle[seat];
        uint32_t zone = n > CHARGE_GREEN_HI ? 2u : n >= CHARGE_GREEN_LO ? 1u : 0u;
        *packed = (uint32_t)(n * 255 / CHARGE_MAX) | zone << 8 | 1u << 10;
        return 1;
    }
    if (aura_phase[seat]) {
        *packed = aura_level[seat] | (uint32_t)aura_zone[seat] << 8 | (uint32_t)aura_phase[seat] << 10 | (uint32_t)aura_age[seat] << 12;
        return 1;
    }
    return 0;
}
int shoes_charge_character(unsigned seat) {
    return seat < 8 ? ld8(GAME_PLAYERS + seat * GAME_PLAYER_SIZE + GAME_RACER_CHARACTER) : -1;
}

/* The seat whose charge this screen shows (gauge, zoom): this machine's own racer online (netplay_seat: a guest is
 * not seat 0), the viewed player otherwise. Every HUD piece used seat 0, so online only the host saw a gauge and the
 * zoom followed the host's charge (user, 2026-12-19). */
int netplay_seat(void);
unsigned shoes_charge_local_seat(void) {
    int s = netplay_seat();
    return s >= 0 && s < 8 ? (unsigned)s : 0u;
}

/* the camera closes in on the character while it charges: a field-of-view factor, eased (picture only) */
float shoes_charge_zoom(void) {
    static float z = 1.0f;
    static unsigned long long last;
    unsigned long long f = gx_frames_presented();
    if (f != last) {
        last = f;
        float want = charge_on() && shoes_countdown_active() && charge_a[shoes_charge_local_seat()] ? 0.74f : 1.0f;
        z += (want - z) * (want < z ? 0.06f : 0.20f);
    }
    return z;
}

/* HUD: the needle 0..1 and the green zone, while the countdown runs for a Running character in that seat */
int shoes_charge_meter(unsigned seat, float* needle, float* lo, float* hi) {
    if (seat >= 8 || !charge_on() || !shoes_countdown_active()) return 0;
    if (!shoes_local_racer(GAME_PLAYERS + seat * GAME_PLAYER_SIZE)) return 0;
    *needle = (float)charge_needle[seat] / CHARGE_MAX;
    *lo = (float)CHARGE_GREEN_LO / CHARGE_MAX;
    *hi = (float)CHARGE_GREEN_HI / CHARGE_MAX;
    return 1;
}

/* Tag Mode (race kind 300): two partners share one air gauge, the game's own. Running Gear has no boost bar of its
 * own there and its tank counts as air again (maintainer, 2026-12-25). */
static int shoes_tag_mode(void) { return ld32(RACE_KIND) == 300u; }
/* HUD (gx_boost_gauge.h): the boost bar of a racer on Running Gear in that seat: how full its tank is (0..1), whether
 * it is boosting, and whether a boost can be paid now. 0 = no such racer there: the game's air meter stays. */
int shoes_boost_meter(unsigned seat, float* fill, int* boosting, int* ready, int* level) {
    if (seat >= 8) return 0;
    if (shoes_tag_mode()) return 0;  /* Tag Mode: the pair's shared air gauge is the game's own */
    const uint32_t racer = GAME_PLAYERS + seat * GAME_PLAYER_SIZE;
    if (!shoes_local_racer(racer)) return 0;
    const unsigned level_now = ld8(racer + 0x102Eu);
    const int32_t air = (int32_t)ld32(racer + 0x984u), max = (int32_t)ld32(racer + 0x8DCu + 0x38u * level_now + 0x1Cu);
    if (max <= 0) return 0;
    *fill = air <= 0 ? 0.0f : air >= max ? 1.0f : (float)air / (float)max;
    *boosting = (ld32(racer + 0xA28u) & 0x400u) != 0;
    *ready = *boosting || *fill > 0.03f;
    float emerald_meter(uint32_t racer);
    const float super = emerald_meter(racer);
    if (super >= 0.0f) {  /* Super Sonic: his air never ends, the bar is the time he has left, at its full length */
        *fill = super;
        *ready = 1;
        *level = 4;
        return 1;
    }
    {   /* the gear level as the player knows it, 1 to 5 (game_levels.c: the byte stays at 2 for levels 4 and 5) */
        int lv_level(uint32_t racer);
        *level = lv_level(racer) - 1;
    }
    return 1;
}

static int32_t shoes_start_phase(void) {
    uint32_t kind = ld32(RACE_KIND);
    return kind >= 100 ? (int32_t)(ld32(RACE_PROGRESS) - kind) : 0;
}

int shoes_countdown_active(void) { return shoes_start_phase() == 2; }
int shoes_race_started(void) { return shoes_start_phase() >= 3; }

static int shoes_local_racer(uint32_t racer) { return rs_racer_row(racer) >= 0; }

/* Sonic himself on his own Running Shoes */
int shoes_sonic_racer(uint32_t racer) {
    const int row = rs_racer_row(racer);
    return row >= 0 && !rs_row_added(row) && rs_row(row)->style == RS_STYLE_RUN && rs_row(row)->character == 0;
}

/* ---- Sonic's Shoes: boosting on a grind rail (user, 2026-12-24) ----
 * On a rail the game moves a racer at its speed, unchanged, and takes no boosts. Sonic's Shoes boost there: +40 km/h over
 * the grind's own speed (its base), at no air cost (user, 2026-12-25), tapped or (Hold to boost) held. A tapped boost that
 * runs out leaves him his momentum: the extra speed only fades slowly; boosting again brings it back to +40, it never
 * piles up. The base is whatever the game makes of the speed: a rail caught from a rail keeps the extra, and what the link
 * adds counts as base. Game state from the racer's own held buttons, in single steps, the same on every machine. */
enum { GRIND_FADE_STEPS = 600 };
static const float GRIND_EXTRA = 40.0f / 216.0f;
static struct { float extra, last, base; int32_t timer; uint32_t step, began, boosts; } g_grind[8];
void shoes_hit_reset(void);
static void shock_reset(void);
void shoes_grind_reset(void) { memset(g_grind, 0, sizeof g_grind); shock_reset(); shoes_hit_reset(); }
int shoes_grind_boosting(uint32_t racer) {
    const uint32_t d = racer - GAME_PLAYERS;
    if (d >= 8u * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE) return 0;
    static int look = -1;
    if (look < 0) { const char* e = getenv("SR_GRINDTEST"); look = e && atoi(e) == 3; }  /* tests: the boost's look while riding, on and off */
    if (look) return shoes_sonic_racer(racer) && ld8(racer + 0x1034u) == 5u && (ld32(SCENE_STEP) / 60u) % 2u;
    return g_grind[d / GAME_PLAYER_SIZE].timer > 0 && ld8(racer + 0x1034u) == 0x12u && ld32(SCENE_STEP) - g_grind[d / GAME_PLAYER_SIZE].step <= 2u;
}
/* Hold to boost, as in Sonic Frontiers (user, 2026-12-24): a player on Running Gear boosts for as long as B (or X) is held and
 * there is something left in the bar. Starting costs nothing by itself; each step takes the same small share. A tap is
 * good for a second and a half (user), paid the same way; after that, letting go ends it at once. A boost that something
 * interrupts goes on by itself while the button stays down, but an emptied bar asks for a new press. Always so for them, whatever the Hold to boost option says. Game state from the
 * racer's own buttons. boost_hold.c runs it in the game's boost tick; on rails shoes_grind_step does. */
#define TAP_STEPS 90u
#define TAP_MEMORY 12u  /* steps a press is remembered when the game cannot start a boost in that very step */
static struct { uint8_t want, dry, down, memory; uint32_t paid; } g_hold[8];
static uint32_t boost_button(uint32_t racer) {
    const uint32_t pad = ld32(racer);
    if (pad < GAME_PAD_BASE || pad >= GAME_PAD_BASE + 8u * GAME_PAD_SIZE || (pad - GAME_PAD_BASE) % GAME_PAD_SIZE) return 0;
    return ld32(pad + 8u) & BOOST_BUTTONS;
}
uint32_t shoes_boost_button(uint32_t racer) { return boost_button(racer); }
int shoes_hold_boost(uint32_t racer) {
    int racer_uses_super_tuning(uint32_t racer);
    const uint32_t d = racer - GAME_PLAYERS, pad = d < 8u * GAME_PLAYER_SIZE && d % GAME_PLAYER_SIZE == 0 ? ld32(racer) : 0u;
    return pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + 8u * GAME_PAD_SIZE && ld8(racer + 0xBCu) == 0 &&
           rs_racer_row(racer) >= 0 && !racer_uses_super_tuning(racer);
}
static uint32_t shoes_hold_cost(uint32_t racer) {  /* a step */
    const uint32_t lv = ld8(racer + R_LEVEL), cost = ld32(racer + R_BOOST_COST + 0x38u * (lv > 2u ? 2u : lv));
    return cost && cost <= 10000000u ? (cost + 119u) / 120u : 1u;
}
/* may a boost that has run `steps` steps go on? Takes this step's share; 0: let go, or nothing left (one unit always stays,
 * shoes_energy_floor) */
int shoes_hold_pay(uint32_t racer, uint32_t steps, uint32_t held) {
    const unsigned seat = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    const uint32_t now = ld32(SCENE_STEP) + 1u;
    uint32_t need = shoes_hold_cost(racer);
    const int32_t air = (int32_t)ld32(racer + R_AIR);
    /* a held jump (A) ends the game's boost and the held button starts it again, every other step: the step between
     * is paid for too, so boosting with A down costs what it costs without (user, 2026-12-24) */
    if (held && g_hold[seat].want && now - g_hold[seat].paid == 2u) need *= 2u;
    if (!held && steps >= TAP_STEPS) return 0;
    if (g_hold[seat].dry) return 0;
    if (g_hold[seat].paid == now) return 1;
    if (air <= (int32_t)need) { g_hold[seat].dry = 1; g_hold[seat].want = 0; return 0; }
    st32(racer + R_AIR, (uint32_t)air - need);
    g_hold[seat].paid = now;
    g_hold[seat].want = 1;
    return 1;
}
/* patches.txt: the game's own reads of the boost's price: what must be there to start one (and to show the button) ... */
uint32_t shoes_boost_gate(uint32_t racer, uint32_t price) { return shoes_hold_boost(racer) ? shoes_hold_cost(racer) + 1u : price; }
/* ... and what starting it takes */
uint32_t shoes_boost_charge(uint32_t racer, uint32_t price) { return shoes_hold_boost(racer) ? 0u : price; }
/* 818A6D60: the buttons pressed this step. An interrupted boost whose button is still down starts again; and a press
 * is remembered for a fifth of a second, so the quickest tap starts a boost even when it falls in a step in which the game
 * takes none (a landing, the last step of another boost; user, 2026-12-24: quick taps did nothing) */
uint32_t shoes_boost_pressed(uint32_t racer, uint32_t pressed) {
    if (!shoes_hold_boost(racer) || (ld32(racer + R_ACTION) & BOOST_ACTIVE)) return pressed;
    const unsigned seat = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    if (g_hold[seat].memory) pressed |= g_hold[seat].memory & BOOST_BUTTONS ? g_hold[seat].memory & BOOST_BUTTONS : CHARGE_PAD_B;
    if (!g_hold[seat].want) return pressed;
    return ld8(racer + 0x1034u) == 5u ? pressed | boost_button(racer) : pressed;
}
static void hold_step(uint32_t racer) {  /* every racer, every step */
    const unsigned seat = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    const uint32_t held = boost_button(racer);
    if (!held) g_hold[seat].want = g_hold[seat].dry = 0;
    /* the tap's memory: the low bits hold the button, the rest the steps left */
    if (ld32(racer + R_ACTION) & BOOST_ACTIVE) g_hold[seat].memory = 0;
    else if (held && !g_hold[seat].down) g_hold[seat].memory = (uint8_t)(TAP_MEMORY << 3 | (held & BOOST_BUTTONS));
    else if (g_hold[seat].memory >> 3) g_hold[seat].memory -= 8;
    if (!(g_hold[seat].memory >> 3)) g_hold[seat].memory = 0;
    g_hold[seat].down = held != 0;
}
/* The shockwave of every Running Gear boost (user, 2026-12-24: first Sonic's rail boost, then "all Running Gear users"), on
 * the road, in the air and on a rail: how many boosts this racer has started (the boom, boost_sfx.c) and the steps since the
 * last one (the ring, rr_anim.c; ~0 = none yet). Picture and sound only. */
static struct { uint32_t count, began, grinds, last; uint8_t was; } g_shock[8];
uint32_t shoes_shock_count(uint32_t racer) {
    const uint32_t d = racer - GAME_PLAYERS;
    return d >= 8u * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE ? 0u : g_shock[d / GAME_PLAYER_SIZE].count;
}
uint32_t shoes_shock_age(uint32_t racer) {
    const uint32_t d = racer - GAME_PLAYERS;
    if (d >= 8u * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE || !g_shock[d / GAME_PLAYER_SIZE].count) return ~0u;
    return ld32(SCENE_STEP) - g_shock[d / GAME_PLAYER_SIZE].began;
}
static void shock_reset(void) { memset(g_shock, 0, sizeof g_shock); memset(g_hold, 0, sizeof g_hold); }
static void shock_step(uint32_t racer) {
    static int look = -1;  /* SR_GRINDTEST=3: the rail boost's whole look on the road, one second on and one off */
    if (look < 0) { const char* e = getenv("SR_GRINDTEST"); look = e && atoi(e) == 3; }
    const unsigned seat = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    const uint32_t now = ld32(SCENE_STEP);
    if (look && shoes_grind_boosting(racer)) {
        void boost_hold_grind(uint32_t racer, unsigned age);
        if (now / 60u != g_grind[seat].step) { g_grind[seat].step = now / 60u; g_grind[seat].began = now; g_grind[seat].boosts++; }
        if (seat == 0) boost_hold_grind(racer, now - g_grind[seat].began);
    }
    int char_slots_gear_boost(uint32_t racer);  /* an added gear that asks for the Running Gear boost's look */
    const int on = (rs_racer_row(racer) >= 0 || char_slots_gear_boost(racer)) && (ld32(racer + R_ACTION) & BOOST_ACTIVE) != 0;
    const int fresh = now - g_shock[seat].last > 20u;  /* not when one goes on after a bump, or from the road to a rail */
    if (on || shoes_grind_boosting(racer)) g_shock[seat].last = now;
    if (((on && !g_shock[seat].was) || g_grind[seat].boosts != g_shock[seat].grinds) && fresh) {
        void boost_hold_shock_start(uint32_t racer);
        g_shock[seat].count++;
        g_shock[seat].began = now;
        boost_hold_shock_start(racer);
        if (getenv("SR_GRINDLOG") || look) rt_log("[shock] step %u racer %u state %u", now, seat, ld8(racer + 0x1034u));
    }
    g_shock[seat].was = (uint8_t)on;
    g_shock[seat].grinds = g_grind[seat].boosts;
}
/* Running Gear's bar is a boost gauge, not an air tank (user, 2026-12-24). The game calls a tank low below the price of one
 * boost and then blinks it red, shows DANGER!!, sounds two alarms and shakes the rider; each of those asks here for that
 * price, and Running Gear answers 0: never low. The boost's own price is read elsewhere. */
uint32_t shoes_low_air(uint32_t racer, uint32_t price) {
    if (shoes_tag_mode()) return price;  /* the pair's air: low is low for both, whatever they ride */
    return rs_racer_row(racer) >= 0 ? 0u : price;
}
/* round the game's own change of a rail speed: its rule is about the grind's own speed */
void shoes_grind_law(uint32_t racer, int after) {
    static float away[8];
    const uint32_t d = racer - GAME_PLAYERS;
    if (d >= 8u * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE) return;
    const unsigned seat = d / GAME_PLAYER_SIZE;
    if (!after) {
        away[seat] = ld8(racer + 0x1034u) == 0x12u && ld32(SCENE_STEP) - g_grind[seat].step <= 2u ? g_grind[seat].extra : 0.0f;
        if (away[seat] > 0) stf32(racer + R_SPEED, ldf32(racer + R_SPEED) - away[seat]);
    } else if (away[seat] > 0) {
        stf32(racer + R_SPEED, ldf32(racer + R_SPEED) + away[seat]);
        away[seat] = 0;
    }
}
void shoes_grind_step(uint32_t racer) {
    const uint32_t d = racer - GAME_PLAYERS, now = ld32(SCENE_STEP);
    if (d >= 8u * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE) return;
    const unsigned seat = d / GAME_PLAYER_SIZE;
    static int log = -1, test = -1;
    if (log < 0) log = getenv("SR_GRINDLOG") != NULL;
    if (test < 0) { const char* e = getenv("SR_GRINDTEST"); test = e ? atoi(e) : 0; }  /* tests, for a racer without a pad: 1 taps, 2 holds */
    float speed = ldf32(racer + R_SPEED);
    const int entry = now - g_grind[seat].step > 2u || now < g_grind[seat].step;
    if (log && entry)
        rt_log("[grind] step %u racer %u on a rail at %.0f km/h, place %.1f %.1f %.1f, states %u %u %u", now, seat, speed * 216.0f, ldf32(racer + 0x1E4u), ldf32(racer + 0x1E8u), ldf32(racer + 0x1ECu),
               ld8(racer + 0x1035u), ld8(racer + 0x1043u), ld8(racer + 0x1044u));
    if ((!shoes_sonic_racer(racer) && !test) || !isfinite(speed)) { g_grind[seat].step = now; g_grind[seat].extra = 0; g_grind[seat].timer = 0; return; }
    if (entry) {
        /* from rail to rail (only the air between them) the extra speed is still in what he brings along */
        const uint32_t before = ld8(racer + 0x1035u);
        const int linked = before >= 6u && before <= 13u && (ld8(racer + 0x1043u) == 0x12u || ld8(racer + 0x1044u) == 0x12u);
        if (!linked) g_grind[seat].extra = 0;
        g_grind[seat].base = speed - g_grind[seat].extra;
        g_grind[seat].timer = 0;
        if (log) rt_log("[grind] base %.0f km/h%s, extra %.0f", g_grind[seat].base * 216.0f, linked ? " (linked)" : "", g_grind[seat].extra * 216.0f);
    } else g_grind[seat].base += speed - g_grind[seat].last;  /* whatever the game itself changed */
    g_grind[seat].step = now;
    uint32_t held = boost_button(racer);
    if (test) held = test == 2 || now % 97u < 5u ? CHARGE_PAD_B : 0;
    /* with something in the bar he boosts: while held (also when the button was down before the rail), a tap's length at least */
    const int runs = g_grind[seat].timer > 0;
    /* free on a rail (user, 2026-12-25): no air is taken and none is needed; a tap still lasts its length */
    const int go = held || (runs && now - g_grind[seat].began < TAP_STEPS);
    if (go && !runs) {
        g_grind[seat].began = now;
        g_grind[seat].boosts++;
        if (log) rt_log("[grind] step %u boost: base %.0f, now %.0f km/h, air %d", now, g_grind[seat].base * 216.0f, speed * 216.0f, (int)(int32_t)ld32(racer + R_AIR));
    }
    g_grind[seat].timer = go;
    if (go) {
        void boost_hold_grind(uint32_t racer, unsigned age);
        boost_hold_grind(racer, now - g_grind[seat].began);  /* the view opens at once (boost_hold.c; picture only) */
        if (g_grind[seat].extra < GRIND_EXTRA) {
            g_grind[seat].extra += GRIND_EXTRA / 12.0f;  /* a fifth of a second to get there */
            if (g_grind[seat].extra > GRIND_EXTRA) g_grind[seat].extra = GRIND_EXTRA;
        }
    } else if (g_grind[seat].extra > 0) {
        g_grind[seat].extra -= GRIND_EXTRA / (float)GRIND_FADE_STEPS;
        if (g_grind[seat].extra < 0) g_grind[seat].extra = 0;
    }
    speed = g_grind[seat].base + g_grind[seat].extra;
    if (g_grind[seat].extra > 0 || speed != ldf32(racer + R_SPEED)) stf32(racer + R_SPEED, speed);
    g_grind[seat].last = speed;
    if (log && now % 15u == 0) rt_log("[grind] step %u base %.0f extra %.1f = %.0f km/h, boost %d, air %d", now, g_grind[seat].base * 216.0f, g_grind[seat].extra * 216.0f, speed * 216.0f, g_grind[seat].timer, (int32_t)ld32(racer + R_AIR));
}

/* ---- Momentum after a boost (user, 2026-12-24) ------------------------------------------------------------------
 *
 * Sonic and Shadow on their Running Shoes keep their speed when a boost ends and lose it slowly. The game eases every
 * racer above his top speed back down (fn at 818159F4, once per step: speed -= c + k x over^2); for these two that
 * loss is a fraction of the game's until they are back at top speed. Only a boost starts it; walls, hits, off-road
 * and braking cost what they always do. Shared game state: the same on every machine online. */
#define MOMENTUM_SHARE 0.4f  /* of the game's own loss */
static uint8_t g_momentum[8];
/* Hills (user, 2026-12-24, after a Sonic Frontiers physics mod's feel; our own code and numbers): while they ride without
 * boosting, a climb costs speed and a descent adds a lot of it, past top speed too; on the flat it then only fades. The
 * slope is the racer's own way over the last steps: shared game state. */
#define HILL_DOWN 0.55f    /* km/h a step at a straight drop (1.6 was far too much by hand, user 2026-12-24) */
#define HILL_UP 0.3f       /* on top of the game's own loss */
#define HILL_OVER 45.0f    /* km/h past top speed where a descent stops adding; it adds less and less on the way there */
#define HILL_FLAT 0.04f    /* gentler than this is flat */
static struct { float x, y, z, slope, last; uint32_t step; uint8_t on, boost, fast; } g_hill[8];
static void shoes_hill_step(uint32_t racer, unsigned seat, unsigned state) {
    static float down = -1, up;
    if (down < 0) { const char* e = getenv("SR_HILLS"); down = HILL_DOWN; up = HILL_UP; if (e) sscanf(e, "%f,%f", &down, &up); }  /* tests */
    const uint32_t now = ld32(SCENE_STEP);
    const float x = ldf32(racer + 0x1E4u), y = ldf32(racer + 0x1E8u), z = ldf32(racer + 0x1ECu);
    const float dx = x - g_hill[seat].x, dy = y - g_hill[seat].y, dz = z - g_hill[seat].z, way = sqrtf(dx * dx + dy * dy + dz * dz);
    const int boost = (ld32(racer + R_ACTION) & BOOST_ACTIVE) != 0;
    float speed = ldf32(racer + R_SPEED);
    if (g_hill[seat].on && now == g_hill[seat].step) return;
    const int follows = g_hill[seat].on && now == g_hill[seat].step + 1u && state == 5u && isfinite(way) && way > 0.05f && way < 4.0f;
    g_hill[seat].slope = follows ? g_hill[seat].slope + (dy / way - g_hill[seat].slope) * 0.25f : 0.0f;
    const float slope = g_hill[seat].slope;
    /* a boost sets its own speed, some steps after its flag: never a slower one than he already has */
    if (!boost) g_hill[seat].fast = 0;
    else if (g_hill[seat].boost < 10u && follows && g_hill[seat].last > speed) {
        stf32(racer + R_SPEED, speed = g_hill[seat].last);
        g_hill[seat].fast = 1;
    }
    if (follows && !boost && speed > 0.0f) {
        const float over = (speed - ldf32(racer + 0xAB4u)) * 216.0f;
        if (slope < -HILL_FLAT && over < HILL_OVER) {
            speed += -slope * down / 216.0f * (over > 0.0f ? 1.0f - over / HILL_OVER : 1.0f);
            stf32(racer + R_SPEED, speed);
            if (speed > ldf32(racer + 0xAB4u)) g_momentum[seat] = 1;
        } else if (slope > HILL_FLAT && speed * 216.0f > 60.0f) stf32(racer + R_SPEED, speed -= slope * up / 216.0f);
    }
    g_hill[seat].x = x; g_hill[seat].y = y; g_hill[seat].z = z;
    g_hill[seat].last = speed; g_hill[seat].step = now; g_hill[seat].boost = (uint8_t)(!boost ? 0 : g_hill[seat].boost < 255u ? g_hill[seat].boost + 1 : 255); g_hill[seat].on = 1;
}
/* A ceiling for chained speed (testers, 2026-12-25: "boost chaining (hitting boost while drifting) repeatedly makes
 * you go ridiculously fast ... need to have a cap", found in Tag Mode). A boost on Running Gear never sets a slower
 * speed than the racer has, and what he has fades slowly, so a drift dash and a boost could be stacked without end.
 * On the ground (riding or drifting) a racer on Running Gear is never faster than CHAIN_CAP times the faster of his
 * gear level's boost and drift-dash speeds. Jumps, tricks, rails, flight, turbulence and the track's own paths are
 * left alone. Shared game state: the same on every machine. SR_SHOES_CAP=<percent> (tests; 0 = no ceiling). */
#define CHAIN_CAP 1.2f
static void shoes_speed_cap(uint32_t racer, unsigned state) {
    static float over = -1.0f;
    if (over < 0.0f) { const char* e = getenv("SR_SHOES_CAP"); over = e ? (float)atof(e) / 100.0f : CHAIN_CAP; }
    if (over <= 0.0f || (state != 5u && state != 6u) || rs_racer_row(racer) < 0) return;
    const unsigned lv = ld8(racer + 0x102Eu);
    if (lv > 2u) return;
    const uint32_t b = racer + 0x8DCu + lv * 0x38u;
    const float boost = ldf32(b + 0x34u), dash = ldf32(b + 0x30u), cap = (boost > dash ? boost : dash) * over;
    const float speed = ldf32(racer + R_SPEED);
    if (cap > 0.0f && isfinite(speed) && speed > cap) {
        static int log = -1;
        if (log < 0) log = getenv("SR_MOMENTUMLOG") != NULL;
        if (log) rt_log("[momentum] step %u racer %u: %.1f km/h held to the ceiling %.1f", ld32(SCENE_STEP), (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE, speed * 216.0f, cap * 216.0f);
        stf32(racer + R_SPEED, cap);
    }
}
/* patches.txt 818160CC, every racer once per step */
void shoes_momentum_note(uint32_t racer) {
    const uint32_t d = racer - GAME_PLAYERS;
    if (d >= 8u * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE) return;
    {   /* SR_RAMPLOG=1 (tests): where and when any racer takes off from a flight ramp or lands */
        static int rl = -1; static uint8_t was[8];
        if (rl < 0) rl = getenv("SR_RAMPLOG") != NULL;
        const uint8_t st = ld8(racer + 0x1034u); const unsigned i = d / GAME_PLAYER_SIZE;
        if (rl && (st == 0x13u) != (was[i] == 0x13u))
            rt_log("[ramp] step %u frame %llu racer %u %s (state %u -> %u) at %.1f %.1f %.1f, %.0f km/h", ld32(SCENE_STEP), (unsigned long long)gx_frames_presented(), i,
                   st == 0x13u ? "flies" : "is down", was[i], st, ldf32(racer + 0x1E4u), ldf32(racer + 0x1E8u), ldf32(racer + 0x1ECu), ldf32(racer + R_SPEED) * 216.0f);
        was[i] = st;
    }
    {   /* SR_RAMPTOW=<racer>:<from step>:<to step> (tests): racer 1 follows that racer's line 25 steps behind, to take the ramp it takes */
        static int who = -1; static unsigned a, z; static struct { uint32_t w[18]; float speed; } h[32];
        if (who < 0) { const char* e = getenv("SR_RAMPTOW"); who = 0; if (e && sscanf(e, "%d:%u:%u", &who, &a, &z) != 3) who = 0; }
        const uint32_t step = ld32(SCENE_STEP);
        if (who > 0 && d == (uint32_t)who * GAME_PLAYER_SIZE) {
            for (uint32_t k = 0; k < 18u; k++) h[step % 32u].w[k] = ld32(racer + 0x1C0u + k * 4u);
            h[step % 32u].speed = ldf32(racer + R_SPEED);
        }
        if (who > 0 && d == 0 && step >= a && step <= z) {
            const uint32_t n = (step - 25u) % 32u;
            for (uint32_t k = 0; k < 18u; k++) if (k < 5u || k >= 9u) st32(racer + 0x1C0u + k * 4u, h[n].w[k]);
            stf32(racer + R_SPEED, h[n].speed);
        }
    }
    hold_step(racer);
    shock_step(racer);
    if (ld8(racer + 0x1034u) == 0x13u && rs_racer_row(racer) >= 0) {
        void boost_hold_fly(uint32_t racer);
        boost_hold_fly(racer);  /* picture only */
    }
    uint8_t* m = &g_momentum[d / GAME_PLAYER_SIZE];
    static int log = -1;
    if (log < 0) log = getenv("SR_MOMENTUMLOG") != NULL;
    const unsigned state = ld8(racer + 0x1034u);
    shoes_speed_cap(racer, state);
    if (log && d == 0 && ld32(SCENE_STEP) % 10u == 0)
        rt_log("[momentum] step %u state %u speed %.1f top %.1f boost %d kept %d slope %.2f place %.1f %.1f %.1f", ld32(SCENE_STEP), state,
               ldf32(racer + R_SPEED) * 216.0f, ldf32(racer + 0xAB4u) * 216.0f, (ld32(racer + R_ACTION) & BOOST_ACTIVE) != 0, *m, g_hill[0].slope,
               ldf32(racer + 0x1E4u), ldf32(racer + 0x1E8u), ldf32(racer + 0x1ECu));
    if (!shoes_sonic_racer(racer) && !shadow_shoes_racer(racer)) { *m = 0; g_hill[d / GAME_PLAYER_SIZE].on = 0; return; }
    if (state == 16u) {  /* riding turbulence: the game brings a rider to the stream's own speed. Speed kept from a boost
                          * carried a racer on Running Gear out at the front after a moment (user, 2026-12-26) */
        static int old = -1, fast;  /* SR_TURB_OLD=1: as before; SR_TURB_TEST_FAST=<km/h>: racer 0 goes in at that speed, just boosted (tests) */
        static uint32_t last;
        if (old < 0) { old = getenv("SR_TURB_OLD") != NULL; const char* e = getenv("SR_TURB_TEST_FAST"); fast = e ? atoi(e) : 0; }
        if (d == 0) {
            if (fast && ld32(SCENE_STEP) > last + 30u) { stf32(racer + R_SPEED, (float)fast / 216.0f); *m = 1; }
            last = ld32(SCENE_STEP);
        }
        if (!old) { *m = 0; g_hill[d / GAME_PLAYER_SIZE].on = 0; g_hill[d / GAME_PLAYER_SIZE].fast = 0; return; }
    }
    shoes_hill_step(racer, d / GAME_PLAYER_SIZE, state);
    if (ld32(racer + R_ACTION) & BOOST_ACTIVE) *m = 1;
    /* a jump keeps it (its own ceiling is higher); a trick off a ramp has its own speeds */
    else if (*m && ((state >= 8u && state <= 13u) || state == 0x16u || (state == 5u && ldf32(racer + R_SPEED) <= ldf32(racer + 0xAB4u)))) *m = 0;
}
int shoes_momentum_kept(uint32_t racer) {
    const uint32_t d = racer - GAME_PLAYERS;
    return d < 8u * GAME_PLAYER_SIZE && g_momentum[d / GAME_PLAYER_SIZE];
}
/* patches.txt 81815ABC: the speed after the game's easing, from the speed before it */
float shoes_momentum_ease(uint32_t racer, float before, float after) {
    const uint32_t d = racer - GAME_PLAYERS;
    if (d >= 8u * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE || !g_momentum[d / GAME_PLAYER_SIZE] || !(after < before)) return after;
    if (ld32(racer + R_ACTION) & BOOST_ACTIVE) {  /* the boost's own speed, unless he came in faster: that fades slowly */
        if (!g_hill[d / GAME_PLAYER_SIZE].fast) return after;
    } else if (g_hill[d / GAME_PLAYER_SIZE].slope < -HILL_FLAT) return before;  /* downhill nothing is lost */
    static float share = -1;
    if (share < 0) { const char* e = getenv("SR_MOMENTUM"); share = e ? (float)atof(e) : MOMENTUM_SHARE; }  /* tests: 1 = the game's own */
    return before - (before - after) * share;
}

/* Read the added Power bit only at obstacle checks. The racer's stored class stays Speed. */
uint32_t shoes_obstacle_types(uint32_t racer, uint32_t types, uint32_t site) {
    const uint32_t power = 0x04u;
    static int dbg = -1;
    if (dbg < 0) dbg = getenv("SR_SHOES_OBSLOG") != NULL;
    if (dbg) {  /* test aid: one line per site and frame */
        static uint32_t last_site; static unsigned long long last_frame;
        unsigned long long f = gx_frames_presented();
        if (site != last_site || f != last_frame)
            rt_log("[shoes-obs] frame %llu site %08X racer %08X types %08X boost %d shoes %d", f, site, racer, types,
                   (ld32(racer + R_ACTION) & BOOST_ACTIVE) != 0, shoes_local_racer(racer));
        last_site = site; last_frame = f;
    }
    if (!shoes_sonic_racer(racer)) return types;
    int emerald_super(uint32_t racer);
    if (emerald_super(racer)) return types | power;  /* Super Sonic breaks them all the time, as the game's own does (user, 2026-12-27) */
    /* Sonic alone (user, 2026-12-24): his boost on the Shoes breaks and knocks down whatever a Power type can. Shadow's
     * and the added characters' boosts no longer do. */
    return (types & ~power) | ((ld32(racer + R_ACTION) & BOOST_ACTIVE) || shoes_grind_boosting(racer) ? power : 0u);
}

void shoes_start_reset(uint32_t racer) {
    if (!shoes_local_racer(racer)) return;
    boost_pressed[(racer - GAME_PLAYERS) / GAME_PLAYER_SIZE] = 0;
    boost_held[(racer - GAME_PLAYERS) / GAME_PLAYER_SIZE] = 0;
    unsigned seat = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    if (seat < 8)
        charge_needle[seat] = charge_vel[seat] = charge_launch[seat] = charge_sound[seat] = charge_lock[seat] =
            charge_penalty[seat] = charge_a[seat] = 0;
}

/* The skate gear's own Lv. 2 spin attack animation (a boost at Lv. 2 asks for 65; PC log 2026-12-17), asked from
 * the game for the charge and the dash, so it is the real one, in the character's own colours. SR_SPINANIM=<id>. */
/* NOT USED for the charge (PC test 2026-12-17): at the start line the racer is in its on-foot state, whose
 * animation bank has no spin attack (animation 38 there is a standing pose), and after GO the game's pose brings
 * the skate gear back into view. The charge draws the Shoes' own curled roll instead (rr_run.c), spun as fast as
 * the game's attack. Kept for a later try with the bank switched.
 * The same three calls the boost makes for its own animation (8186E5C0-8186E60C): empty the racer's animation
 * queue, add an entry (animation, flags 8 as the boost's held animation has, blend and start values from the
 * game's constant), start it. The spin attack itself is animation 38 (set at 818C8EE0). */
void f_818B6730(Cpu* c);  /* empty the queue (r3 racer) */
void f_818B6704(Cpu* c);  /* add (r3 racer, r4 animation, r5 flags, f1 blend, f2 start) */
void f_818B6688(Cpu* c);  /* start the queue's entry (r3 racer) */
static void charge_spin_anim(Cpu* c, uint32_t racer, int on) {
    static int id = -1;
    if (id < 0) { const char* e = getenv("SR_SPINANIM"); id = e && *e ? atoi(e) : 38; }
    const double k = (double)ldf32(0x819C5690u), ride = (double)ldf32(0x819C569Cu);
    Cpu call = *c;
    call.r[3] = racer;
    f_818B6730(&call);
    call = *c;
    call.r[3] = racer;
    call.r[4] = on ? (uint32_t)id : 1u;  /* 1 = the ordinary ride, as the boost queues it first */
    call.r[5] = on ? 8u : 0u;
    call.f[1].ps0 = call.f[1].ps1 = on ? k : ride;
    call.f[2].ps0 = call.f[2].ps1 = k;
    f_818B6704(&call);
    call = *c;
    call.r[3] = racer;
    f_818B6688(&call);
}

/* Start charge: the spin sound, once per press of A (the game's own sound request, so every machine online asks
 * for it on the same step). */
void f_80089120(Cpu* c);
void shoes_charge_sound(Cpu* c, uint32_t racer) {
    if (racer < GAME_PLAYERS) return;
    unsigned seat = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    if (seat >= 8 || !charge_sound[seat]) return;
    charge_sound[seat] = 0;
    int char_slots_no_spinball(uint32_t racer);
    if (char_slots_no_spinball(racer)) return;
    Cpu sound = *c;
    sound.r[3] = CHARGE_SOUND_ID;
    f_80089120(&sound);
}

/* Called after the native standing-state setup. While waiting, skip its on-foot input and movement update. */
int shoes_start_step(uint32_t racer) {
    if (!shoes_local_racer(racer)) return 0;
    uint32_t pad = ld32(racer);
    unsigned seat = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    if (pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + 8 * GAME_PAD_SIZE) {  /* 8 controller structs: seats 5-8 online */
        /* the game's own "pressed" bits are not reliable here (a scripted tap was never seen): use the edge */
        uint32_t held = ld32(pad + 8) & BOOST_BUTTONS;
        if (held & ~boost_held[seat]) { boost_pressed[seat] = ld32(SCENE_STEP) + 1; }
        boost_held[seat] = held;
        if (charge_on() && seat < 8 && shoes_countdown_active()) {
            int b = (ld32(pad + 8) & CHARGE_PAD_B) != 0;
            int32_t want = b ? CHARGE_RISE : -CHARGE_FALL;
            charge_vel[seat] += (want - charge_vel[seat]) / CHARGE_EASE;
            int32_t n = charge_needle[seat] + charge_vel[seat];
            if (n <= 0) { n = 0; if (charge_vel[seat] < 0) charge_vel[seat] = 0; }
            if (n >= CHARGE_MAX) { n = CHARGE_MAX; if (charge_vel[seat] > 0) charge_vel[seat] = 0; }
            charge_needle[seat] = n;
            /* once he has curled up he keeps spinning until GO (user, 2026-12-17), whatever the needle does */
            if (n >= CHARGE_SHOW && !charge_a[seat]) { charge_sound[seat] = 1; charge_a[seat] = 1; }
        }
    }

    st32(racer + R_ACCELERATION, 0);
    st32(racer + R_SPEED, 0);
    /* The start hook takes the ground transition directly. Lap counting stays with the track. */
    return shoes_race_started() ? 2 : 1;
}

void f_8186E3A0(Cpu* c);
void f_81895FF4(Cpu* c);

/* Overcharge penalty (user, 2026-12-17: "just like Mario Kart"): the racer is knocked flat at the line with the
 * game's own hit reaction and cannot move for a few seconds. SR_PENALTY=<state>[:<attack type>] (tests). */
void f_818D1AAC(Cpu* c);  /* the game's set-state (r3 racer, r4 state) */
static int penalty_state = -1, penalty_type;
static void charge_flatten(Cpu* c, uint32_t racer) {
    if (penalty_state < 0) {
        const char* e = getenv("SR_PENALTY");
        penalty_state = e && *e ? atoi(e) : 28;  /* 28: shocked on the spot, about 2 s, then gets up by itself */
        penalty_type = e && strchr(e, ':') ? atoi(strchr(e, ':') + 1) : 0;
    }
    st32(racer + R_SPEED, 0);
    st32(racer + R_ACCELERATION, 0);
    if (penalty_state == 22) {  /* the knockdown: its reaction entry, and its own hold flag keeps it going */
        st32(racer + 0xF40u, 0x819E73E4u + 0x9Cu * (uint32_t)penalty_type);
        st8(racer + 0x8DAu, 1);
        {   /* the reaction reads its attacker (+0xF38): the racer itself, or SR_PENALTY_BY=<seat> (tests) */
            const char* e = getenv("SR_PENALTY_BY");
            st32(racer + 0xF38u, e && *e ? GAME_PLAYERS + (uint32_t)atoi(e) * GAME_PLAYER_SIZE : racer);
        }
    }
    Cpu set = *c;
    set.r[3] = racer;
    set.r[4] = (uint32_t)penalty_state;
    f_818D1AAC(&set);
}

/* Once per racer step (the fuel step). SR_ANIMSCAN=<first id> (tests): during the penalty the racer is held in the
 * plain hit state and shown one animation after another, 20 steps each, to find a reaction by eye. */
void shoes_penalty_step(Cpu* c, uint32_t racer) {
    static int scan = -2;
    if (scan == -2) { const char* e = getenv("SR_ANIMSCAN"); scan = e && *e ? atoi(e) : -1; }
    if (racer < GAME_PLAYERS) return;
    unsigned seat = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    if (seat >= 8) return;
    /* the spin dash after GO: the spin animation again once the race state has set its own, the ride at its end */
    (void)charge_spin_anim;
    if (scan < 0 || charge_penalty[seat] <= 0) return;
    int elapsed = 620 - charge_penalty[seat];
    Cpu call = *c;
    if (elapsed % 60 == 0) { call.r[3] = racer; call.r[4] = 23; f_818D1AAC(&call); call = *c; }
    if (elapsed % 20 == 1) {
        call.r[3] = racer;
        call.r[4] = (uint32_t)(scan + elapsed / 20);
        f_818B6688(&call);
        rt_log("[animscan] step %u animation %u", ld32(SCENE_STEP), call.r[4]);
    }
}

/* si.c / netplay.c (through auto_spin_pad): B is taken out of a Running character's controller input for 1.5 s
 * after GO, and for the length of the overcharge penalty every button and the stick are. Input only. */
void zg_menu_pad(int port, uint16_t* buttons, uint8_t* stick_x, uint8_t* stick_y);  /* zg_menu.c: R in Track Select */
void gravity_pad(int port, uint16_t* buttons);  /* gravity.c: X on the stages converted from Zero Gravity */
/* rules newer than the online number the players have: not in rooms before it moves on (net_compat.h) */
#include "net_compat.h"
int next_rules(void) { return NET_COMPAT > 86 || !netplay_in_session(); }
/* patches.txt 8188B13C: 1 = this racer's boost hits nobody: a Running Gear racer in the first seconds after GO */
int shoes_blast_off(uint32_t racer) {
    const uint32_t d = racer - GAME_PLAYERS;
    return d < 8u * GAME_PLAYER_SIZE && d % GAME_PLAYER_SIZE == 0 && next_rules() && charge_lock[d / GAME_PLAYER_SIZE] > 0;
}
void shoes_lock_pad(int port, GcPad* p) {
    if (!p || port < 0 || port >= 8) return;
    gravity_pad(port, &p->buttons);
    zg_menu_pad(port, &p->buttons, &p->stick_x, &p->stick_y);
    for (unsigned seat = 0; seat < 8; seat++) {
        if (charge_lock[seat] <= 0 && charge_penalty[seat] <= 0) continue;
        uint32_t racer = GAME_PLAYERS + seat * GAME_PLAYER_SIZE;
        if (ld32(racer) != GAME_PAD_BASE + GAME_PAD_SIZE * (uint32_t)port) continue;
        if (charge_lock[seat] > 0) p->buttons &= (uint16_t)~(next_rules() ? 0x0600u : 0x0200u);  /* B, and X, which boosts as well */
        if (charge_penalty[seat] > 0) {
            p->buttons &= 0x1000u;  /* START still pauses */
            p->stick_x = p->stick_y = 0x80;
            p->trig_l = p->trig_r = 0;
        }
    }
}

int shoes_finish_start(Cpu* c, uint32_t racer) {
    if (!shoes_local_racer(racer)) return 0;

    /* Use the regular paid boost on GO. Recreate the action's rising edge for a held or recently tapped button. */
    unsigned seat = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    uint32_t pressed = boost_pressed[seat];
    boost_pressed[seat] = 0;
    boost_held[seat] = 0;
    uint32_t pad = ld32(racer);
    if (seat < 8) {
        int32_t n = charge_needle[seat];
        int green = charge_on() && n >= CHARGE_GREEN_LO && n <= CHARGE_GREEN_HI;
        int over = charge_on() && n > CHARGE_GREEN_HI;
        if (charge_on() && n)
            rt_log("[shoes] GO: P%u start charge %d %%: %s", seat + 1, (int)(n * 100 / CHARGE_MAX),
                   green ? "in the green, 250 km/h spin dash" : over ? "over the green, flattened" : "under the green");
        if (charge_on() && n) {  /* what the aura does after GO */
            aura_phase[seat] = green ? 2 : 3;
            aura_zone[seat] = green ? 1 : over ? 2 : 0;
            aura_level[seat] = (uint8_t)(n * 255 / CHARGE_MAX);
            aura_age[seat] = 0;
        }
        charge_needle[seat] = charge_vel[seat] = 0;
        charge_a[seat] = 0;
        if (charge_on()) charge_lock[seat] = next_rules() ? CHARGE_LOCK_STEPS : CHARGE_LOCK_ROOMS;
        if (over) {
            charge_flatten(c, racer);
            charge_penalty[seat] = getenv("SR_ANIMSCAN") ? 620 : CHARGE_PENALTY_STEPS;
            return 1;
        }
        if (green) {
            uint32_t bits;
            memcpy(&bits, &CHARGE_LAUNCH_SPEED, 4);
            st32(racer + R_SPEED, bits);
            charge_launch[seat] = CHARGE_LAUNCH_STEPS;
            {   /* the game's own boost (timer, effects, attack), paid back: the dash costs no air */
                uint32_t air = ld32(racer + R_AIR), cost = ld32(racer + R_BOOST_COST + 0x38u * ld8(racer + R_LEVEL));
                if ((int32_t)air < (int32_t)cost) st32(racer + R_AIR, cost);
                st32(racer + R_ACTION, ld32(racer + R_ACTION) | BOOST_ACTION);
                st32(racer + R_PREVIOUS_ACTION, ld32(racer + R_PREVIOUS_ACTION) & ~BOOST_ACTION);
                Cpu boost = *c;
                boost.r[3] = racer;
                f_81895FF4(&boost);
                boost.r[3] = racer;
                f_8186E3A0(&boost);
                st32(racer + R_AIR, air);
                charge_air[seat] = air;
                st32(racer + R_SPEED, bits);
            }
            return 1;
        }
    }
    if (charge_on()) return 1;  /* B is the charge button now: no boost bought at GO, and B rests for 1.5 s */
    if (pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + 8 * GAME_PAD_SIZE) {  /* 8 controller structs: seats 5-8 online */
        int held = (ld32(pad + 8) & BOOST_BUTTONS) != 0;
        int buffered = pressed && ld32(SCENE_STEP) + 1 - pressed <= BOOST_BUFFER_STEPS;
        uint32_t cost = ld32(racer + R_BOOST_COST + 0x38u * ld8(racer + R_LEVEL));
        int fire = (held || buffered) && cost && ld32(racer + R_AIR) >= shoes_boost_gate(racer, cost);
        rt_log("[shoes] GO at step %u (frame %llu): P%u boost %s", ld32(SCENE_STEP), gx_frames_presented(), seat + 1, fire ? (held ? "held" : "tapped") : held || buffered ? "pressed, not enough air" : "not pressed");
        if (fire) {
            st32(racer + R_ACTION, ld32(racer + R_ACTION) | BOOST_ACTION);
            st32(racer + R_PREVIOUS_ACTION, ld32(racer + R_PREVIOUS_ACTION) & ~BOOST_ACTION);
            Cpu boost = *c;
            boost.r[3] = racer;
            f_81895FF4(&boost);  /* initialize the timer and effects before the first ground-state tick */
            boost.r[3] = racer;
            f_8186E3A0(&boost);
        }
    }
    return 1;
}

/* One unit displays as empty, stays below the paid boost costs, and bypasses the stock on-foot fallback. */
int shoes_launching(uint32_t racer) {  /* the start's own dash: free, and not held */
    const uint32_t d = racer - GAME_PLAYERS;
    return d < 8u * GAME_PLAYER_SIZE && charge_launch[d / GAME_PLAYER_SIZE] > 0;
}
void shoes_energy_floor(uint32_t racer) {
    if (racer >= GAME_PLAYERS) {  /* once per racer step: the launch ball's clock */
        unsigned seat = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
        if (seat < 8 && charge_launch[seat] > 0) {
            /* the dash keeps its 250 km/h for the first half second, then the racer's own speed takes over */
            uint32_t bits = ld32(racer + R_SPEED), want;
            float now;
            memcpy(&now, &bits, 4);
            memcpy(&want, &CHARGE_LAUNCH_SPEED, 4);
            if (now < CHARGE_LAUNCH_SPEED) st32(racer + R_SPEED, want);  /* a literal 250 km/h for the whole boost */
            if (charge_launch[seat] >= CHARGE_LAUNCH_STEPS - 2 && (int32_t)ld32(racer + R_AIR) < (int32_t)charge_air[seat])
                st32(racer + R_AIR, charge_air[seat]);
            charge_launch[seat]--;
        }
        if (seat < 8 && aura_phase[seat] && ++aura_age[seat] >= 40) aura_phase[seat] = 0;
        if (seat < 8 && charge_lock[seat] > 0) charge_lock[seat]--;
        if (seat < 8 && charge_penalty[seat] > 0) {
            st32(racer + R_SPEED, 0);
            if (--charge_penalty[seat] == 0 && penalty_state == 22) st8(racer + 0x8DAu, 0);  /* get up */
        }
    }
    if (shoes_local_racer(racer) && (int32_t)ld32(racer + R_AIR) <= 0) st32(racer + R_AIR, 1);
}

/* The native reverse event scan starts at the last 0x30-byte record. An absent or invalid table has no events. */
int motion_event_table_valid(uint32_t motion) {
    uint32_t events = ld32(motion + 0x0Cu), count = ld32(motion + 0x20u);
    if (!count) return 0;
    uint32_t physical = events & PPC_PHYS_MASK;
    if (events && physical < GUEST_RAM_SIZE && count <= (GUEST_RAM_SIZE - physical) / 0x30u) return 1;
    static unsigned logged;
    if (logged < 4) {
        logged++;
        rt_log("[motion] skipped invalid event table (base %08X, count %u)", events, count);
    }
    return 0;
}

/* config patches.txt, the SDK's path lookup (DVDConvertPathToEntrynum): a racer file named after the shoes' model
 * number, "P" + character letter + two digits (+ "M" for the CPU / multiplayer version), is rewritten in place
 * (same length) to "00", the character's own default gear file: Sonic with his real shoes (the board is hidden
 * by rr-anim). The skate model files break the CPU-skinned body when rr-anim poses it [PC, 2026-12-04]. */
void shoes_path(Cpu* cpu) {
    uint32_t name = cpu->r[3];
    if (g_rs_gear[0] < 0 || (name & 0xC0000000u) != 0x80000000u) return;
    char s[32];
    int n = 0;
    while (n < 31 && (s[n] = (char)ld8(name + (uint32_t)n)) != 0) n++;
    s[n] = 0;
    const char* base = strrchr(s, '/');
    int b = base ? (int)(base - s) + 1 : 0, len = n - b;
    if ((len != 4 && !(len == 5 && (s[b + 4] == 'M' || s[b + 4] == 'm'))) || (s[b] != 'P' && s[b] != 'p')) return;
    if (s[b + 2] < '0' || s[b + 2] > '9' || s[b + 3] < '0' || s[b + 3] > '9') return;
    int flag = (s[b + 2] - '0') * 10 + (s[b + 3] - '0');
    int row = -1;
    for (int i = 0; i < rs_count(); ++i)
        if (g_rs_flag[i] == flag) row = i;
    if (row < 0) return;
    if (rs_row(row)->style == RS_STYLE_AIR) {  /* the skate model, worn with the shoe model drawn on (rr_anim.c) */
        shadow_skates_prepare(cpu);
        st8(name + (uint32_t)b + 2, shadow_skate_model() ? '7' : '0');
        st8(name + (uint32_t)b + 3, '0');
        /* Two or more players (split screen, online): the game asks for the lighter "M" model. Its skeleton is not the
         * one the custom animations were made on (the signature check failed, so every multiplayer race fell back to
         * the stock skating animations and had no start stance). The Shoes racers get the full model there too. */
        if (len == 5) st8(name + (uint32_t)b + 4, 0);
        return;
    }
    /* RS_STYLE_RUN */
    char was[8];
    memcpy(was, s + b, (size_t)len);
    was[len] = 0;
    /* the character's own default file: his real shoes, no skates. An added character: its file for the Shoes (98) */
    st8(name + (uint32_t)b + 2, rs_row_added(row) ? '9' : '0');
    int char_slots_shoes_bare(int row);
    st8(name + (uint32_t)b + 3, rs_row_added(row) ? (char_slots_shoes_bare(row) ? '7' : '8') : '0');  /* 97: under a worn model */
    if (len == 5) st8(name + (uint32_t)b + 4, 0);  /* the full model in multiplayer too (see Shadow's above) */
    static int logged;
    if (logged++ < 16) rt_log("[shoes] file %s served as the character's own %c%c00%s", was, s[b], s[b + 1],
                               len == 5 ? " (full model instead of the multiplayer one)" : "");
}

/* ---- Player Entry: the shoes as a native gear card --------------------------------------------------------------
 *
 * The card is the game's own 2D object (Sys2d, GraphicalObject 0xC0 bytes): its sprite slots (+0x88 picture,
 * +0x90 name label in the browse path, +0x8E name in the confirmed path) index the menu file's sprite records
 * (graphicalData +0xC: u32 count, u32, then 0x14-byte records {u32 texture, f32 x, y, w, h} in 0..1 of the texture),
 * whose texture index picks a 0x40-byte entry of the menu's texture list (object +0x44: u32 count, ptr; entry +8
 * id 0x2800 + index, +0xC u16 w/h, +0x10 GXTexObj, +0x30 image header). Per gear the game reads three tables built
 * for 40 gears + 17 default gears (picture u8 at 819D3780, name u8 at 819D37BC, description text id u16 at
 * 819D37F8, index gear - 1): the shoes' id would land on Sonic's default entries, so the three reads are hooked.
 * The description is a string of the menu font (gasSubFont[1], 801AFCA8: header {u16, u16, glyph, u8 width,
 * u8, u32 count}, then an array of string pointers; a glyph is (flags | width, cell), 0x80 0 ends, 0x80 2 = space).
 *
 * Nothing is replaced: the menu's texture list, sprite list and the font's string array are copied once per load
 * into free guest RAM above the REL (moves.txt notes: backed up to 81C00000) with the shoes' entries appended, and
 * the game's pointers and counts are pointed at the copies. The picture and the name label are RGBA8 textures
 * written there too, made from the player's own disc: Sonic's shoe texture sheet (captured when the game creates
 * its texture object) and the menu font's glyphs. */
#define NATIVE_TEXLIST 0x81B00000u  /* texture entries, 0x40 each */
#define NATIVE_TEXLIST_CAP 0x200u
#define NATIVE_SPRITES 0x81B08000u  /* sprite list header + records */
#define NATIVE_SPRITES_CAP 0x600u
#define NATIVE_FONTPTR 0x81B10000u  /* the font's string pointers */
#define NATIVE_FONTPTR_CAP 0x1000u
#define NATIVE_TEXT 0x81B14000u     /* our description glyphs */
#define SHADOW_PIC 0x81AD0000u      /* second card, after the moved gear tables */
#define SHADOW_LABEL 0x81AE0000u
#define SHADOW_TEXT (NATIVE_TEXT + 0x400u)
#define NATIVE_PIC 0x81B20000u      /* 128 x 128 RGBA8 */
#define NATIVE_LABEL 0x81B30000u    /* LABEL_W x LABEL_H RGBA8 */
#define NATIVE_NAME4 0x81B34000u    /* LABEL_W x LABEL_H C4: the name in the game's own gear-name lettering */
#define SOAP_PIC 0x81BA0000u        /* 128 x 128 RGBA8: Sonic's card picture with the Soap Shoes (X while browsing) */
#define WINGS_PIC 0x81BB0000u       /* the same for Shadow's card: his wings (X) */
#define SUBFONT1 0x801AFCA8u
enum { PIC_W = 128, PIC_H = 128, LABEL_W = 128, LABEL_H = 16 };

static uint32_t g_inst_td, g_inst_gd, g_inst_fonthdr;  /* the loaded menu data we extended */
static int g_pic_sprite = -1, g_name_sprite = -1, g_text_id = -1;
static int g_sheet_ok, g_art_dirty;  /* g_sheet_ok: the picture is rendered */
static uint8_t g_shadow_pic[128 * 128 * 4];
static uint8_t g_pic[128 * 128 * 4];
static uint8_t g_soap_pic[128 * 128 * 4];
static int g_soap_ok, g_soap_sprite = -1;
static uint8_t g_usual_pic[128 * 128 * 4];
static int g_usual_ok;
static uint8_t g_wings_pic[128 * 128 * 4];
static int g_wings_ok, g_wings_sprite = -1;
/* the X prompt ("X Shoes") as host pixels, put on Sonic's card pictures (prompt_art) */
enum { PROMPT_W = 168, PROMPT_H = 40 };
static uint8_t g_prompt_px[2][PROMPT_W * PROMPT_H * 4];  /* "X Shoes" (Sonic), "X Wings" (Shadow) */
static int g_prompt_x0[2] = {-1, -1}, g_prompt_w[2];

void gx_decode_guest(uint8_t* out, uint32_t addr, int fmt, uint32_t w, uint32_t h);
void f_80031E2C(Cpu* c);  /* GXInitTexObj */
uint64_t texpack_xxh64(const uint8_t* p, size_t len);

static void native_art(void);
static int appearance_available(int row);

/* RGBA (straight) -> GX RGBA8 tiles in guest memory */
static void put_rgba8(uint32_t addr, const uint8_t* px, int w, int h) {
    for (int by = 0; by < h; by += 4)
        for (int bx = 0; bx < w; bx += 4) {
            for (int i = 0; i < 16; i++) {
                const uint8_t* s = px + ((by + i / 4) * w + bx + i % 4) * 4;
                st8(addr + 2 * (uint32_t)i, s[3]);
                st8(addr + 2 * (uint32_t)i + 1, s[0]);
                st8(addr + 32 + 2 * (uint32_t)i, s[1]);
                st8(addr + 32 + 2 * (uint32_t)i + 1, s[2]);
            }
            addr += 64;
        }
}

/* each card's name and description come from the Running Shoes table (running_shoes.c) */

/* The Player Entry menu font (subfont 1, USA rev 0): a 1024 x 32 C4 strip of glyph slots, charWidth (14) pixels wide
 * and 16 tall, 73 per row, ordered by width. The cells of the letters we use, read from the strip; its own strings
 * agree (Blue Star's "By Robotnik Corp." gives B 37, y 18, R 3C, o 26, b 20, t 08, n 25, i 00, k 14, C 38, r 0E ...).
 * A disc with another strip is noticed by its hash and keeps its own texts (logged). */
#define FONT_HASH_UNSET 0
static uint64_t g_font_hash = FONT_HASH_UNSET;  /* filled on first sight, checked against k_font_hash */
static const uint64_t k_font_hash = 0xa8465ca9686396dfull; /* USA rev 0 subfont strip */
static int font_cell(char ch) {
    static const char* const k_order = "il',.Ifjt!()/:r\"*-_cksvxyzFLTXYabdeghnopqu+0123456789?ABCEKPRSVDGHNUw";
    if (ch == 'O') return 0x46;
    if (ch == 'M') return 0x47;
    if (ch == 'm') return 0x48;
    if (ch == 'W') return 0x49;
    const char* p = strchr(k_order, ch);
    return p && ch ? (int)(p - k_order) : -1;
}
static uint8_t g_font_w[256];
static uint32_t g_font_w_hdr;
static int font_width(int cell) {
    uint32_t fh = ld32(SUBFONT1), fp = ld32(SUBFONT1 + 4);
    if (g_font_w_hdr != fh) {  /* every glyph in the font's strings carries its width */
        memset(g_font_w, 0, sizeof g_font_w);
        uint32_t n = ld32(fh + 8);
        for (uint32_t i = 0; i < n && i < 4096; i++) {
            uint32_t s = ld32(fp + 4 * i);
            if (s >> 24 != 0x80 && s >> 24 != 0x81) continue;
            for (uint32_t k = 0; k < 2048; k += 2) {
                uint8_t f = ld8(s + k), c = ld8(s + k + 1);
                if (f & 0x80) { if (!c) break; continue; }
                if (f & 0x40) g_font_w[c] = f & 0x3F;
            }
        }
        g_font_w_hdr = fh;
    }
    return g_font_w[cell & 0xFF] ? g_font_w[cell & 0xFF] : ld8(fh + 6);
}

/* the description as a font string; 0 if a character has no glyph */
static int build_text(uint32_t at, const char* description) {
    uint32_t n = 0;
    for (const char* s = description; *s; s++) {
        if (*s == ' ' || *s == '\n') { st8(at + n, 0x80); st8(at + n + 1, *s == ' ' ? 2 : 1); n += 2; continue; }
        int cell = font_cell(*s);
        if (cell < 0) return 0;
        st8(at + n, (uint8_t)(0x40 | font_width(cell)));
        st8(at + n + 1, (uint8_t)cell);
        n += 2;
    }
    st8(at + n, 0x80);
    st8(at + n + 1, 0);

    return 1;
}

/* Mode Select uses the larger subfont 0. The two menu fonts carry the
 * same strings in different cell orders. Match the live glyphs (including
 * widths) by position, without assuming a particular large font atlas. */
static const char* g_help_custom;   /* menu_help_custom: selected -1 */
static int menu_help_text(uint32_t dest, uint32_t large, uint32_t small, int selected) {
    static const char* const hints[] = {
        "Race online with up to 8 players.",
        "Change your name and the race rules.",
        "Find a race with other players.",
        "Browse open rooms.",
        "Host a race anyone can enter.",
        "Host a race with a private code.",
        "Enter a private room code.",
        "Race on the same network.",
        "Connect with a friend.",
        "Select the number of players.",
        "Fill empty places with racers.",
        "Allow hundred ring capsules.",
        "Allow more rings and levels.",
        "Gain rings from air rewards.",
        "Use the classic super rules.",
        "Fly when using super form.",
        "Turn the stick automatically.",
        "Change your player name.",
        "Type it or select letters, then Done.",
        "Select a player or start the race.",
        "Could not connect. Please try again."
    };
    if (selected != -1 && (selected < 1 || selected > (int)(sizeof hints / sizeof hints[0]))) return 0;
    const char* help = selected == -1 ? g_help_custom : hints[selected-1];
    if (!help || strlen(help) > 200) return 0;
    uint16_t glyph[256] = {0};
    for (unsigned i = 606; i < 635; ++i) {
        uint32_t a = ld32(small + 4*i), b = ld32(large + 4*i);
        if (a < 0x80000000u || a > 0x81FFFE00u || b < 0x80000000u || b > 0x81FFFE00u) continue;
        for (unsigned j = 0; j < 512; j += 2) {
            uint16_t x = ld16(a+j), y = ld16(b+j);
            if (x == 0x8000 || y == 0x8000) break;
            if ((x & 0xC000) == 0x4000 && (y & 0xC000) == 0x4000) glyph[x & 255] = y;
        }
    }
    for (unsigned i = 0; help[i]; ++i) {
        int cell = font_cell(help[i]);
        if (help[i] != ' ' && (cell < 0 || !glyph[cell])) { if (selected == -1) { static int said; if (!said++) rt_log("[menu] no letter '%c' for the help text '%s'", help[i], help); } return 0; }
        st16(dest + 2*i, help[i] == ' ' ? 0x8002 : glyph[cell]);
    }
    st16(dest + 2*strlen(help), 0x8000);
    return 1;
}

/* party.c: the help text number `id` reads `text` (the menu's own letters) until it is called with NULL */
void menu_help_custom(uint32_t id, const char* text) {
    const uint32_t SUBFONT0 = SUBFONT1 - 12, dest = NATIVE_TEXT + 0xA00u;
    static uint32_t original, slot;
    const uint32_t large = ld32(SUBFONT0 + 4), small = ld32(SUBFONT1 + 4);
    if (large < 0x80000000u || large > 0x81FFF000u) { slot = 0; return; }
    if (!text) { if (slot && ld32(slot) == dest) st32(slot, original); slot = 0; return; }
    if (small < 0x80000000u || small > 0x81FFF000u || id >= 635u) return;
    for (unsigned i = 0; i < 2; ++i) {
        const uint32_t hdr = ld32(i ? SUBFONT1 : SUBFONT0);
        if (hdr < 0x80000000u || hdr > 0x81FFFFF0u || ld32(hdr + 8) < 635) return;
    }
    const uint32_t entry = large + 4 * id;
    if (slot == entry && ld32(entry) == dest) return;
    g_help_custom = text;
    if (!menu_help_text(dest, large, small, -1)) return;
    if (slot && ld32(slot) == dest) st32(slot, original);
    original = ld32(entry); slot = entry;
    st32(entry, dest);
}

/* Only redirect Normal Race's help while Online is highlighted. */
void menu_online_help(int selected) {
    enum { NORMAL_HELP = 607 };
    const uint32_t SUBFONT0 = SUBFONT1 - 12;
    const uint32_t text = NATIVE_TEXT + 0x800u;
    static uint32_t original, slot;
    uint32_t large = ld32(SUBFONT0 + 4), small = ld32(SUBFONT1 + 4);
    if (large < 0x80000000u || large > 0x81FFF000u) return;
    uint32_t entry = large + 4 * NORMAL_HELP, current = ld32(entry);
    if (!selected) {
        if (entry == slot && current == text) st32(entry, original);
        slot = 0;
        return;
    }
    if (small < 0x80000000u || small > 0x81FFF000u) return;
    for (unsigned i = 0; i < 2; ++i) {
        uint32_t hdr = ld32(i ? SUBFONT1 : SUBFONT0);
        if (hdr < 0x80000000u || hdr > 0x81FFFFF0u || ld32(hdr + 8) < 635) return;
    }
    /* Leave translated or reordered messages alone. */
    uint32_t hint = ld32(small + 4 * NORMAL_HELP);
    if (hint < 0x80000000u || hint > 0x81FFFFE0u) return;
    const char *prefix = "Select a track";
    for (unsigned i = 0; prefix[i]; ++i) {
        int cell = prefix[i] == ' ' ? 2 : font_cell(prefix[i]);
        if (ld8(hint + 2*i + 1) != cell) return;
    }
    if (!menu_help_text(text, large, small, selected)) return;
    if (current != text) original = current;
    slot = entry;
    st32(entry, text);
}

/* The name label: "Sonic's Shoes" drawn with the menu font's own glyphs (black, as the game's gear labels), 1:1.
 * Returns the text width in pixels, 0 if the font is not there. */
static int g_font_scan;  /* widths measured from the glyphs' own pixels (in a race the font's strings, where the
                          * widths are normally read, are not the menu's) */
static int label_render(uint8_t* px, const char* name) {
    uint32_t tl = ld32(0x801AFC64u);  /* the subfont's texture list (gpasTexList_SubFont + 4) */
    if (tl >> 24 != 0x80 && tl >> 24 != 0x81) return 0;
    uint32_t e = ld32(tl + 4);
    if (e >> 24 != 0x80 && e >> 24 != 0x81) return 0;
    uint32_t img0 = ld32(e + 0x18), img3 = ld32(e + 0x1C), fmt = ld32(e + 0x24);
    uint32_t tw = (img0 & 0x3FF) + 1, th = ((img0 >> 10) & 0x3FF) + 1, slot = ld8(ld32(SUBFONT1) + 6);
    if (g_font_scan) slot = 14;  /* the known strip's slot width; the font header is the menu's, not valid in a race */
    if (fmt != 8 || tw != 1024 || th != 32 || slot == 0) return 0;
    const uint8_t* src = mem_phys((img3 & 0xFFFFFFu) << 5);
    if (g_font_hash == FONT_HASH_UNSET) {
        g_font_hash = texpack_xxh64(src, tw * th / 2);
        rt_log("[shoes] menu font strip %016llx%s", (unsigned long long)g_font_hash,
               g_font_hash == k_font_hash ? "" : " (not the known font: no Sonic's Shoes label)");
    }
    if (g_font_hash != k_font_hash) return 0;
    int per_row = (int)(tw / slot), x = 1;
    for (const char* s = name; *s; s++) {
        if (*s == ' ') { x += (int)slot / 2; continue; }
        int cell = font_cell(*s), w = cell < 0 ? 0 : g_font_scan ? 0 : font_width(cell);
        if (cell < 0) return 0;
        int sx = (cell % per_row) * (int)slot, sy = (cell / per_row) * 16;
        if (g_font_scan) {
            for (int y = 0; y < 15; y++)  /* the strip's last row holds marks that are not part of the letters */
                for (int xx = 0; xx < (int)slot; xx++) {
                    int u = sx + xx, v = sy + y;
                    uint8_t byte = src[((v / 8) * (int)(tw / 8) + u / 8) * 32 + (v % 8) * 4 + (u % 8) / 2];
                    if (((u & 1) ? byte & 15 : byte >> 4) && xx + 1 > w) w = xx + 1;
                }
            if (!w) w = (int)slot / 2;
        }
        for (int y = 0; y < (g_font_scan ? 15 : 16) && y < LABEL_H; y++)
            for (int xx = 0; xx < w && x + xx < LABEL_W; xx++) {
                int u = sx + xx, v = sy + y;
                uint8_t byte = src[((v / 8) * (int)(tw / 8) + u / 8) * 32 + (v % 8) * 4 + (u % 8) / 2];
                int a = ((u & 1) ? byte & 15 : byte >> 4) * 17;
                for (int k = 0; k < 2 && x + xx + k < LABEL_W; k++) {  /* bold: the glyph twice, a pixel apart */
                    uint8_t* d = px + (y * LABEL_W + x + xx + k) * 4;
                    if (a > d[3]) { d[0] = 22; d[1] = 30; d[2] = 64; d[3] = (uint8_t)a; }
                }
            }
        x += w + 1;
    }
    return x + 2;
}

/* Names and codes include characters absent from the Mode Select sheet.
 * Read them from the game's menu subfont at its original pixel size. */
int menu_dynamic_word(uint8_t* out, const char* text);
/* char_slots.c: whether the menu font has this letter (it lacks some capitals) */
int menu_font_has(char ch) { return font_cell(ch) >= 0; }
/* the same, usable in a race (gx_render.c, the start charge gauge's instruction) */
static int fallback_word(uint8_t* out, const char* text);
int menu_dynamic_word_scan(uint8_t* out, const char* text, const char* short_text) {
    /* In a race the menu font may no longer be where its texture list says: the strip is checked now, every time.
     * The check made once in the menus let other memory be read as letters ("Hold B for a launch!" with broken
     * letters, seen twice on the night track, 2026-12-19 and 2026-12-22). Not the font: the plain 5x7 letters. */
    uint32_t tl = ld32(0x801AFC64u), e = (tl >> 24 == 0x80 || tl >> 24 == 0x81) ? ld32(tl + 4) : 0;
    int known = 0;
    if (e >> 24 == 0x80 || e >> 24 == 0x81) {
        uint32_t img0 = ld32(e + 0x18), img3 = ld32(e + 0x1C);
        uint32_t phys = (img3 & 0xFFFFFFu) << 5;
        if (ld32(e + 0x24) == 8 && (img0 & 0x3FF) + 1 == 1024 && ((img0 >> 10) & 0x3FF) + 1 == 32 && phys + 1024 * 32 / 2 <= 0x01800000u)
            known = texpack_xxh64(mem_phys(phys), 1024 * 32 / 2) == k_font_hash;
    }
    static int misses;  /* give the font 1.5 s to appear before settling for the plain letters */
    /* the plain letters are wider: 16 of them fit the label (the launch hint lost its last letters) */
    if (!known) return ++misses > 90 ? fallback_word(out, strlen(text) > 16 && short_text ? short_text : text) : 0;
    g_font_scan = 1;
    int ok = menu_dynamic_word(out, text);
    g_font_scan = 0;
    return ok;
}
/* A plain 5x7 font for the few labels drawn from the game's menu font (the vote's seconds and player tags, the
 * start charge's hint): when the font strip in memory is not the one we know (another language or edition: the
 * user saw the vote's seconds on only one of two machines, 2026-12-19), those labels used to vanish. Drawn at twice
 * the size, white with a dark edge like the menu font. SR_TEST_FONTFALLBACK=1 forces it. */
static const char k_fb_chars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ!?.-:/\'+,";
static const uint8_t k_fb_rows[][7] = {
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},
    {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E},
    {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C},
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F},
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},
    {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C},
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},
    {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11},
    {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11},
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},
    {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D},
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E},
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04},
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A},
    {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},
    {0x11, 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04},
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F},
    {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04},
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04},
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C},
    {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00},
    {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00},
    {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10},
    {0x04, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00},
    {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00},
    {0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08}
};
static int fallback_word(uint8_t* out, const char* text) {
    memset(out, 0, 196 * 24 * 4);
    int left = 2;
    for (; *text && left + 12 < 196; text++) {
        char ch = *text >= 'a' && *text <= 'z' ? (char)(*text - 32) : *text;
        if (ch == ' ') { left += 8; continue; }
        const char* at = strchr(k_fb_chars, ch);
        if (!at || !ch) at = strchr(k_fb_chars, '?');
        const uint8_t* g = k_fb_rows[at - k_fb_chars];
        for (int y = 0; y < 14; y++)
            for (int x = 0; x < 10; x++) {
                if (!(g[y / 2] & (0x10 >> (x / 2)))) continue;
                uint8_t* d = out + 4 * (196 * (y + 5) + left + x);
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        uint8_t* edge = d + 4 * (dy * 196 + dx);
                        if (!edge[0]) edge[3] = 255;
                    }
                d[0] = d[1] = d[2] = d[3] = 255;
            }
        left += 12;
    }
    return 1;
}
int menu_dynamic_word(uint8_t* out, const char* text) {
    static int force = -1;
    if (force < 0) force = getenv("SR_TEST_FONTFALLBACK") != NULL;
    if (force || (g_font_hash != FONT_HASH_UNSET && g_font_hash != k_font_hash)) return fallback_word(out, text);
    const char* text0 = text;
    int left = 2;
    memset(out, 0, 196*24*4);
    for (; *text && left < 195; text++) {
        if (*text == ' ') { left += 6; continue; }
        uint8_t px[LABEL_W*LABEL_H*4] = {0};
        char ch = *text;
        if (font_cell(ch) < 0 && ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        if (font_cell(ch) < 0) ch = '?';
        int w = label_render(px, (char[]){ch, 0}) - 3;
        if (w <= 0) return g_font_hash != FONT_HASH_UNSET && g_font_hash != k_font_hash ? fallback_word(out, text0) : 0;
        if (left + w >= 196) break;
        for (int y = 0; y < LABEL_H; y++) for (int x = 0; x < w; x++) {
            uint8_t a = px[4*(LABEL_W*y + x + 1) + 3];
            if (!a) continue;
            uint8_t* d = out + 4*(196*(y+4) + left+x);
            for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                uint8_t* edge = d + 4*(dy*196 + dx);
                if (!edge[0] && edge[3] < a) edge[3] = a;
            }
            d[0] = d[1] = d[2] = 255;
            d[3] = a;
        }
        left += w;
    }
    return 1;
}

/* Extend the loaded Player Entry data once per load: texture entries, sprite records, the font string. */
/* Sonic's own racer file (PS00, his default gear: the model with his real shoes) is unpacked by the game's own
 * decompressor (the REL's streaming loader: init 81959DB8, unpack 819594F4; file header 0x20 bytes: {u32 0x80000000 | width,
 * u32 unpacked size, ...}) into free RAM, and the card's picture is rendered from the shoes of that model (gear_icon.c) the first
 * time it is highlighted (the game itself loads the file only once the gear is confirmed). Read through the
 * virtual disc, so a replaced PS00 from the mods folder is the one used. */
void f_81959DB8(Cpu* c);
void f_819594F4(Cpu* c);
#define PRE_STATE 0x81B3F000u
#define PRE_SRC 0x81B40000u
#define PRE_SRC_CAP 0x20000u
#define PRE_DST 0x81B60000u
#define PRE_DST_CAP 0x40000u
#define PRE_SKIP 0x20u  /* the packed file's header; the stream follows */
static int disc_picture(Cpu* c, const char* path, const GearIconView* view, uint8_t* picture) {
    uint32_t off, size;
    if (!disc_find(path, &off, &size) || size < 0x40 || size > PRE_SRC_CAP) {
        rt_log("[shoes] racer file not found: the card's picture waits for his model");
        return 0;
    }
    uint8_t* raw = malloc(size);
    if (!raw) return 0;
    size_t got = disc_read(off, raw, size);
    if (got != size) { free(raw); return 0; }
    uint32_t h0 = (uint32_t)raw[0] << 24 | raw[1] << 16 | raw[2] << 8 | raw[3];
    uint32_t out = (uint32_t)raw[4] << 24 | raw[5] << 16 | raw[6] << 8 | raw[7];
    if (got != size || !(h0 & 0x80000000u) || out < 0x2000 || out > PRE_DST_CAP) {
        rt_log("[shoes] racer file is not a packed file (%08X %08X)", h0, out);
        free(raw);
        return 0;
    }
    mem_write_bytes(PRE_SRC, raw, size);
    free(raw);
    for (uint32_t i = 0; i < 0x50; i += 4) st32(PRE_STATE + i, 0);
    st32(PRE_STATE + 0x40, size);  /* bytes arrived: all of them */
    Cpu g = *c;
    g.r[3] = PRE_STATE; g.r[4] = PRE_DST; g.r[5] = h0 & 3; g.r[6] = out; g.r[7] = 0; g.r[8] = 0;
    f_81959DB8(&g);
    g = *c;
    g.r[3] = PRE_STATE; g.r[4] = PRE_SRC + PRE_SKIP; g.r[5] = size - PRE_SKIP; g.r[6] = PRE_STATE + 0x40;
    g.r[7] = PRE_STATE + 0x44;
    f_819594F4(&g);
    uint32_t done = ld32(PRE_STATE + 4) - ld32(PRE_STATE);
    rt_log("[shoes] card model unpacked by the game's decompressor: %u of %u bytes (returned %u)", done, out, g.r[3]);
    if (done != out) return 0;
    return gear_icon_render(PRE_DST, out, view, NULL, 0, picture, PIC_W, PIC_H);
}

/* The card pixels come from each player's own files (a mod's shoe model, the shipped GLBs), and only the GPU reads
 * them: the online and SR_RAMHASH checksums count those bytes as zero. */
static void shoes_ignore_pixels(void) {
    void ram_hash_ignore(uint32_t lo, uint32_t hi);
    ram_hash_ignore(SHADOW_PIC, SHADOW_PIC + PIC_W * PIC_H * 4);
    ram_hash_ignore(SHADOW_LABEL, SHADOW_LABEL + LABEL_W * LABEL_H * 4);
    ram_hash_ignore(NATIVE_PIC, NATIVE_PIC + PIC_W * PIC_H * 4);
    ram_hash_ignore(NATIVE_LABEL, NATIVE_LABEL + LABEL_W * LABEL_H * 4);
    ram_hash_ignore(SOAP_PIC, SOAP_PIC + PIC_W * PIC_H * 4);
    ram_hash_ignore(WINGS_PIC, WINGS_PIC + PIC_W * PIC_H * 4);
}
static const GearIconView k_view = {.yaw = -72.0f, .pitch = 24.0f, .roll = 20.0f,
                                   .cut = 0.21f, .dx = 0.0f, .dz = -0.28f,
                                   .fill = 0.76f, .toe_in = 13.0f, .ox = -0.06f, .oy = 0.03f,
                                   .ink = 0.8f, .crease = 0.45f};
/* the start-up helper (char_slots.c preload_thread): the three pictures sheet_preload asks for, drawn ahead */
void shoes_pictures_ahead(void) {
    char path[512];
    GearIconView air = k_view;
    air.fill = 0.63f;
    air.oy = 0.08f;
    const char* glb = rs_path(rs_row_of_character(GAME_CHAR_SHADOW), "shoes.glb", path, sizeof path);
    if (glb) gear_icon_ahead(1, glb, &air, PIC_W, PIC_H);
    glb = rs_path(rs_row_of_character(0), "shoes.glb", path, sizeof path);
    if (glb) gear_icon_ahead(1, glb, &k_view, PIC_W, PIC_H);
    glb = rs_path(rs_row_of_character(0), "soap.glb", path, sizeof path);
    if (glb) gear_icon_ahead(1, glb, &k_view, PIC_W, PIC_H);
}
static void sheet_preload(Cpu* c) {
    static int tried;
    int netplay_in_session(void);
    const int online = netplay_in_session();
    static int online_tried;
    if (g_sheet_ok || tried || (online && online_tried++)) return;
    /* Online (2026-12-11: the cards showed no picture in an online room): the pictures come only from the shipped
     * GLB files. The disc fallback runs the game's decompressor, which only machines without those files would run,
     * so their game memory would differ. The pixels themselves are left out of the online checksum
     * (shoes_ignore_pixels). Offline the fallback is tried later as before. */
    if (!online) tried = 1;
    static int ignored;
    if (!ignored++) shoes_ignore_pixels();
    /* the pair of shoes from his model, posed like the built-in skate pictures (Cannonball, Darkness): seen from the
     * side and a little above, toes down-left and heels up-right on a diagonal, the second shoe behind and up-right,
     * large enough to spill over the frame, with dark line art */
    GearIconView view = k_view;
    const char* ve = getenv("SR_GEARICON_VIEW");  /* test aid: yaw,pitch,roll,cut,dx,dz,fill,toe_in[,ox,oy[,ink,crease]] */
    if (ve && sscanf(ve, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", &view.yaw, &view.pitch, &view.roll, &view.cut, &view.dx,
                     &view.dz, &view.fill, &view.toe_in, &view.ox, &view.oy, &view.ink, &view.crease) >= 8)
        rt_log("[shoes] Player Entry picture view from SR_GEARICON_VIEW");
    GearIconView air_view = view;
    air_view.fill = 0.63f;
    air_view.oy = 0.08f;
    static int shadow_ok;
    char path[512];
    const char* glb = rs_path(rs_row_of_character(GAME_CHAR_SHADOW), "shoes.glb", path, sizeof path);
    if (!shadow_ok && glb && gear_icon_render_shoe_glb(glb, &air_view, g_shadow_pic, PIC_W, PIC_H)) shadow_ok = 1;
    if (!shadow_ok && !online) shadow_ok = disc_picture(c, "PD00", &view, g_shadow_pic);
    if (!g_wings_ok && (glb = rs_path(rs_row_of_character(GAME_CHAR_SHADOW), "wings/card.png", path, sizeof path))) {  /* his wings' picture */
        unsigned char* stbi_load(char const* filename, int* x, int* y, int* comp, int req_comp);
        void stbi_image_free(void* p);
        int w, h, n;
        uint8_t* px = stbi_load(glb, &w, &h, &n, 4);
        if (px && w == PIC_W && h == PIC_H) { memcpy(g_wings_pic, px, sizeof g_wings_pic); g_wings_ok = 1; }
        else rt_log("[shoes] %s: not a %d x %d picture, left out", glb, PIC_W, PIC_H);
        if (px) stbi_image_free(px);
    }
    // The card model: an enabled mod's running-shoes/Sonic/shoes.glb, else the shipped one (running_shoes.c). The
    // race still uses the normal racer model; without a file the picture is made from the racer model below.
    glb = rs_path(rs_row_of_character(0), "shoes.glb", path, sizeof path);
    if (glb && gear_icon_render_shoe_glb(glb, &view, g_pic, PIC_W, PIC_H)) {
        g_sheet_ok = 1;
        g_art_dirty = 1;
        rt_log("[shoes] Player Entry picture from %s", glb);
        /* the Soap Shoes picture, same pose (the X switch is shown on the card while browsing, user 2026-12-15) */
        const char* soap = rs_path(rs_row_of_character(0), "soap.glb", path, sizeof path);
        g_soap_ok = soap && gear_icon_render_shoe_glb(soap, &view, g_soap_pic, PIC_W, PIC_H);
        if (g_soap_ok) rt_log("[shoes] Player Entry Soap Shoes picture from %s", soap);
        const char* usual = rs_path(rs_row_of_character(0), "normal.glb", path, sizeof path);
        g_usual_ok = usual && gear_icon_render_shoe_glb(usual, &view, g_usual_pic, PIC_W, PIC_H);
        return;
    }
    if (!online && disc_picture(c, "PS00", &view, g_pic)) {
        g_sheet_ok = 1;
        g_art_dirty = 1;
    }
}

/* ---- The name in the game's own gear-name lettering ----
 * The built-in gear names are pre-drawn pictures: 94 x 15 cells of one C4 sheet (512 x 256, palette: low indices
 * the soft shadow, 9 the dark outline, 0xB-0xF the white bevelled fill), one sprite record per name. "Sonic's Shoes"
 * is put together from letters of those names (cut where the fill breaks, sharing the outline column between
 * letters, as the game's own lettering does), squeezed to the cell width if needed and centred like the game's
 * names; the result is a C4 texture that uses the sheet's own palette. Only for the known sheet (hash). */
#define NAME_SHEET_HASH 0xda6f1be45b388f69ull  /* the USA rev 0 gear-name sheet (C4 indices) */
static uint64_t g_sheet_name_hash;
static int g_name4 = 0;  /* 1 = NATIVE_NAME4 holds the name */
#define NAME_MAX_W 84  /* columns the name may take of the 94-wide name cell */
static uint32_t g_name_atlas = ~0u;
static int c4_at(uint32_t img, uint32_t tw, uint32_t x, uint32_t y) {
    uint32_t tile = (y / 8) * (tw / 8) + x / 8;
    uint8_t v = ld8(img + tile * 32 + (y % 8) * 4 + (x % 8) / 2);
    return (x & 1) ? v & 15 : v >> 4;
}
/* letter k (counted by fill runs) of the name in sprite record rec: its columns [s - 1, e] into out[], 15 rows */
static int name_letter(uint32_t sp, uint32_t rec, int k, uint32_t img, uint32_t tw, uint32_t th, uint8_t out[][15],
                       int cap, int apostrophe) {
    uint32_t r = sp + 8 + rec * 0x14;
    float fx, fy;
    uint32_t u = ld32(r + 4); memcpy(&fx, &u, 4);
    u = ld32(r + 8); memcpy(&fy, &u, 4);
    int x0 = (int)(fx * (float)tw + 0.5f), y0 = (int)(fy * (float)th + 0.5f), n = 0, s = -1;
    for (int x = 0; x <= 94; x++) {
        int fill = 0;
        for (int y = 0; y < 15 && x < 94; y++) fill |= c4_at(img, tw, (uint32_t)(x0 + x), (uint32_t)(y0 + y)) >= 13;
        if (fill && s < 0) s = x;
        if (!fill && s >= 0) {
            if (n++ == k) {
                int w = 0;
                for (int cx = s - 1; cx <= x && w < cap; cx++, w++)
                    for (int y = 0; y < 15; y++) {
                        int v = cx < 0 ? 0 : c4_at(img, tw, (uint32_t)(x0 + cx), (uint32_t)(y0 + y));
                        /* the apostrophe: the top of an "l" closed with that letter's own bottom rows */
                        if (apostrophe) v = y < 6 ? v : y < 9 ? c4_at(img, tw, (uint32_t)(x0 + cx), (uint32_t)(y0 + y + 5)) : 0;
                        out[w][y] = (uint8_t)v;
                    }
                return w;
            }
            s = -1;
        }
    }
    return 0;
}
/* ---- Any name in that lettering (added gears: char_slots.c gear_cards_extend) ----
 * The game's gear names by sprite record (the order of its name sheet). A name is cut into its letters where the
 * white fill breaks; a record is used only when it has as many letters as its name here (two letters that touch,
 * or a sheet in another language, leave it out). A wanted letter is taken from the first name that has it. */
static uint32_t g_game_sp, g_game_te;  /* the game's own sprite and texture lists (native_install) */
static const char* const k_gear_names[] = {
    "Blue Star", "Yellow Tail", "Red Rock", "Pink Rose", "Type-J", "Type-S", "Type-W", "Temptation", "Smile",
    "High Booster", "Auto-Slider", "Powerful Gear", "Fastest", "Turbo Star", "Speed Balancer", "Blue Star II",
    "Access", "Beginner", "Accelerator", "Trap Gear", "Light Board", "Slide Booster", "Legend", "Magic Carpet",
    "Air Broom", "Hovercraft", "Chaos Emerald", "Faster", "Gambler", "Power Gear", "Opa Opa", "The Crazy",
    "Night Sky", "BANANA", "E-gearG", "E-gearR", "Channel5", "Berserker", "E-Rider", "Air Tank", "Heavy Bike",
    "Destroyer", "Omnipotence", "Cover-S", "Cover-F", "Cover-P", "Hang-On", "Super Hang-On", "Darkness", "Grinder",
    "Advantage-S", "Advantage-F", "Advantage-P", "Cannonball"};
enum { GEAR_NAMES = sizeof k_gear_names / sizeof k_gear_names[0] };
static int name_letter(uint32_t sp, uint32_t rec, int k, uint32_t img, uint32_t tw, uint32_t th, uint8_t out[][15],
                       int cap, int apostrophe);
int shoes_name_lettering(const char* text, uint8_t* rgba) {
    const uint32_t sp = g_game_sp, te = g_game_te;
    if (!sp || !te || !text || ld32(sp) < GEAR_NAMES) return 0;
    const uint32_t tex = ld32(sp + 8);
    const uint32_t e = te + tex * 0x40u, img0 = ld32(e + 0x18), img = (ld32(e + 0x1C) & 0xFFFFFFu) << 5 | 0x80000000u;
    const uint32_t tw = (img0 & 0x3FF) + 1, th = ((img0 >> 10) & 0x3FF) + 1, pal = ld32(e + 0x30);
    if (ld32(e + 0x24) != 8 || tw != 512 || th != 256 || (pal & 0xC0000000u) != 0x80000000u) return 0;
    static signed char usable[GEAR_NAMES];  /* 0 not looked at, 1 its letters are as its name here says, -1 not */
    static uint8_t g[40][15], cols[220][15];
    static int log = -1;
    if (log < 0) log = getenv("SR_NAMELOG") != NULL;
    int w = 0;
    for (const char* q = text; *q; q++) {
        if (*q == ' ') {  /* the space between words */
            for (int k = 0; k < 3 && w < 220; k++, w++) memset(cols[w], 0, 15);
            continue;
        }
        int gw = 0;
        for (int r = 0; r < GEAR_NAMES && !gw; r++) {
            if (ld32(sp + 8 + (uint32_t)r * 0x14u) != tex) continue;
            if (!usable[r]) {
                int letters = 0, runs = 0;
                for (const char* n = k_gear_names[r]; *n; n++) letters += *n != ' ';
                while (runs <= letters && name_letter(sp, (uint32_t)r, runs, img, tw, th, g, 40, 0) >= 2) runs++;
                usable[r] = runs == letters ? 1 : -1;
                if (log) rt_log("[names] record %d \"%s\": %d letters, %d found%s", r, k_gear_names[r], letters, runs, runs == letters ? "" : " (not used)");
            }
            if (usable[r] < 0) continue;
            int k = 0;
            for (const char* n = k_gear_names[r]; *n && !gw; n++) {
                if (*n == ' ') continue;
                if (*n == *q) gw = name_letter(sp, (uint32_t)r, k, img, tw, th, g, 40, 0);
                k++;
            }
        }
        if (gw < 2) {
            if (log) rt_log("[names] \"%s\": no letter '%c' in the game's gear names", text, *q);
            return 0;
        }
        int from = 0;
        if (w > 0 && q > text && q[-1] != ' ') {  /* neighbours share the outline column, as in the game's names */
            for (int y = 0; y < 15; y++) if (g[0][y] > cols[w - 1][y]) cols[w - 1][y] = g[0][y];
            from = 1;
        }
        for (int k = from; k < gw && w < 220; k++, w++) memcpy(cols[w], g[k], 15);
    }
    if (!w) return 0;
    /* a name wider than the game's longest: squeezed as "Sonic's Shoes" is (build_name4) */
    for (int pass = 0; w > NAME_MAX_W; pass++) {
        int dup[220], nd = 0;
        static const uint8_t blank[15];
        for (int j = 1; j < w; j++)
            if (!memcmp(cols[j], cols[j - 1], 15) && memcmp(cols[j], blank, 15)) dup[nd++] = j;
        if (!nd) break;
        int j = dup[(pass * 7) % nd];
        memmove(cols[j], cols[j + 1], (size_t)(w - j - 1) * 15);
        w--;
    }
    const int n = w < NAME_MAX_W ? w : NAME_MAX_W, off = (94 - n) / 2;
    memset(rgba, 0, 94 * 15 * 4);
    for (int x = 0; x < n; x++) {
        const int sx = x * w / n;
        for (int y = 0; y < 15; y++) {
            const unsigned c = ld16(pal + 2u * cols[sx][y]);
            uint8_t* d = rgba + 4 * (y * 94 + off + x);
            if (c & 0x8000) { d[0] = ((c >> 10) & 31) * 255 / 31; d[1] = ((c >> 5) & 31) * 255 / 31; d[2] = (c & 31) * 255 / 31; d[3] = 255; }
            else { d[0] = ((c >> 8) & 15) * 17; d[1] = ((c >> 4) & 15) * 17; d[2] = (c & 15) * 17; d[3] = ((c >> 12) & 7) * 255 / 7; }
        }
    }
    rt_log("[names] \"%s\" in the game's gear-name lettering (%d columns, shown %d)", text, w, n);
    return 1;
}
static void build_name4(uint32_t sp_game, uint32_t te_game) {
    /* letters: sprite record, letter number (the cells of Smile 8, Access 16, Legend 22, Night Sky 32, Cover-S 43) */
    static const struct { uint8_t rec, k, apos; } seq[] = {
        {8, 0, 0}, {43, 1, 0}, {22, 4, 0}, {8, 2, 0}, {16, 1, 0}, {8, 3, 1}, {16, 4, 0}, {255, 0, 0},
        {8, 0, 0}, {32, 3, 0}, {43, 1, 0}, {8, 4, 0}, {16, 4, 0}};  /* Access's first s: its last one touches the cell's edge */
    uint32_t tex = ld32(sp_game + 8 + 8 * 0x14);
    for (unsigned i = 0; i < sizeof seq / sizeof seq[0]; i++)
        if (seq[i].rec != 255 && ld32(sp_game + 8 + seq[i].rec * 0x14u) != tex) return;
    uint32_t e = te_game + tex * 0x40u, img0 = ld32(e + 0x18), img = (ld32(e + 0x1C) & 0xFFFFFFu) << 5 | 0x80000000u;
    uint32_t tw = (img0 & 0x3FF) + 1, th = ((img0 >> 10) & 0x3FF) + 1;
    if (ld32(e + 0x24) != 8 || tw != 512 || th != 256) return;
    if (!g_sheet_name_hash) {
        g_sheet_name_hash = texpack_xxh64(mem_phys(img & 0x1FFFFFFFu), tw * th / 2);
        rt_log("[shoes] gear-name sheet: texture %u, hash %016llx; entry %08X %08X %08X %08X %08X %08X %08X %08X %08X "
               "%08X %08X %08X", tex, (unsigned long long)g_sheet_name_hash, ld32(e + 0x10), ld32(e + 0x14),
               ld32(e + 0x18), ld32(e + 0x1C), ld32(e + 0x20), ld32(e + 0x24), ld32(e + 0x28), ld32(e + 0x2C),
               ld32(e + 0x30), ld32(e + 0x34), ld32(e + 0x38), ld32(e + 0x3C));
    }
    if (NAME_SHEET_HASH && g_sheet_name_hash != NAME_SHEET_HASH) return;
    static uint8_t cols[200][15];
    int w = 0;
    for (unsigned i = 0; i < sizeof seq / sizeof seq[0]; i++) {
        if (seq[i].rec == 255) {  /* the space between the words */
            for (int k = 0; k < 3 && w < 200; k++, w++) memset(cols[w], 0, 15);
            continue;
        }
        static uint8_t g[40][15];
        int gw = name_letter(sp_game, seq[i].rec, seq[i].k, img, tw, th, g, 40, seq[i].apos);
        if (gw < 2) return;
        int from = 0;
        if (w > 0 && i > 0 && seq[i - 1].rec != 255) {  /* the shared outline column */
            for (int y = 0; y < 15; y++) if (g[0][y] > cols[w - 1][y]) cols[w - 1][y] = g[0][y];
            from = 1;
        }
        for (int k = from; k < gw && w < 200; k++, w++) memcpy(cols[w], g[k], 15);
    }
    /* the game's longest names keep a few pixels clear of the card's frame on each side; ours is longer, so it is
     * squeezed to that width (SR_SHOES_NAME_W overrides, for tests) */
    static int maxw = 0;
    if (!maxw) {
        const char* e = getenv("SR_SHOES_NAME_W");
        maxw = e && atoi(e) >= 40 && atoi(e) <= 94 ? atoi(e) : NAME_MAX_W;
    }
    /* squeeze by first dropping columns that repeat their left neighbour (the flat middles of wide letters), spread
     * along the name, so outlines and gaps stay; even sampling only for what is left */
    for (int pass = 0; w > maxw; pass++) {
        int dup[200], nd = 0;
        static const uint8_t blank[15];
        for (int j = 1; j < w; j++)  /* never the gap between the words */
            if (!memcmp(cols[j], cols[j - 1], 15) && memcmp(cols[j], blank, 15)) dup[nd++] = j;
        if (!nd) break;
        int j = dup[(pass * 7) % nd];
        memmove(cols[j], cols[j + 1], (size_t)(w - j - 1) * 15);
        w--;
    }
    int n = w < maxw ? w : maxw, off = (94 - n) / 2;
    for (uint32_t i = 0; i < LABEL_W * LABEL_H / 2; i++) st8(NATIVE_NAME4 + i, 0);
    for (int x = 0; x < n; x++) {
        int sx = x * w / n;
        for (int y = 0; y < 15; y++) {
            uint32_t X = (uint32_t)(off + x), Y = (uint32_t)y, tile = (Y / 8) * (LABEL_W / 8) + X / 8;
            uint32_t a = NATIVE_NAME4 + tile * 32 + (Y % 8) * 4 + (X % 8) / 2;
            uint8_t v = ld8(a), idx = cols[sx][y];
            st8(a, (X & 1) ? (uint8_t)((v & 0xF0) | idx) : (uint8_t)((v & 0x0F) | idx << 4));
        }
    }
    g_name4 = 1;
    g_name_atlas = tex;
    rt_log("[shoes] Player Entry: name built in the game's gear-name lettering (%d columns, shown %d)", w, n);
}

/* The confirmed card has a free area under the character name. Reuse its native
 * sprite, GameCube button cell and subfont. While browsing, the same X key and label sit in the corner of
 * Sonic's shoe picture and X switches the picture (user, 2026-12-15); Y Information stays. */
#define RS_PROMPT 0x81AF0000u
static int prompt_sprite = -1;
int netplay_in_session(void);
void si_camera_pad(int ch, GcPad* p);

/* Online (2026-12-14, user: "make sure it works online. Everything"): the footwear switch is the same on every
 * machine. X is read from the step's latched pad (si_camera_pad: the synced input), the choice lives in this
 * session only (everyone starts on the Riders shoes; the saved choice is the offline one) and the prompt does not
 * depend on local files, so every machine changes the card the same way. Only the drawing of the Soap Shoes needs
 * the local model (rr_anim.c soap_model); a machine without it shows the Riders shoes. */
static unsigned g_net_appearance[RS_MAX];
static int g_net_appearance_session;
static unsigned* appearance_bits(int row) {
    if (!netplay_in_session()) { g_net_appearance_session = 0; return &g_settings.running_appearance[row]; }
    if (!g_net_appearance_session) { memset(g_net_appearance, 0, sizeof g_net_appearance); g_net_appearance_session = 1; }
    return &g_net_appearance[row];
}
/* what X switches on this row's card: 1 Sonic's footwear, 2 Shadow's wings in a boost (user, 2026-12-24), 0 nothing */
static int appearance_kind(int row) {
    if (row < 0 || row >= RS_MAX) return 0;
    return row == rs_row_of_character(0) ? 1 : row == rs_row_of_character(GAME_CHAR_SHADOW) ? 2 : 0;
}
static int appearance_available(int row) {
    static int wings = -1;
    const int kind = appearance_kind(row);
    if (!kind || netplay_in_session()) return kind;
    if (kind == 1) return gear_soap_shoes() ? kind : 0;
    char path[512];
    if (wings < 0) wings = rs_path(row, "wings/character.glb", path, sizeof path) != NULL;
    return wings ? kind : 0;
}

/* Sonic's usual shoes, his third pair (user, 2026-12-27): with running-shoes/Sonic/normal.glb. Offline: online the choice moves the
 * card's picture number, which every machine has to do alike, so there X stays between the first two for now. */
static int usual_shoes_offered(int row) { return appearance_kind(row) == 1 && !netplay_in_session() && gear_usual_shoes() != NULL; }
static int appearance_selected(uint32_t racer, int seat, int kind) {
    int row = rs_racer_row(racer);
    if (seat < 0) {
        uint32_t pad = ld32(racer);
        if (pad < GAME_PAD_BASE || (pad - GAME_PAD_BASE) % GAME_PAD_SIZE) return 0;
        seat = (int)((pad - GAME_PAD_BASE) / GAME_PAD_SIZE);
    }
    if (seat >= 4 || appearance_available(row) != kind) return 0;
    const int bits = (int)((*appearance_bits(row) >> (2*seat)) & 3u);
    return bits & 2 ? bits : 0;
}
int rs_soap_selected(uint32_t racer, int seat) {
    const int bits = appearance_selected(racer, seat, 1);
    return bits == 3 && usual_shoes_offered(rs_racer_row(racer)) ? 2 : bits != 0;
}
int rs_wings_selected(uint32_t racer, int seat) { return appearance_selected(racer, seat, 2); }

/* game frame + 1 of the last time a Shoes card could switch its look (0: never): the phones' touch X shows then */
static unsigned long long g_switch_seen;
int shoes_switch_on_screen(void) {
    extern unsigned long long g_game_frames_done;
    return g_switch_seen && g_game_frames_done + 1 - g_switch_seen <= 10;
}

static int g_usual_card = -1;  /* the second picture of Sonic's card shows his usual shoes; he is picked once, so one is enough */
static void appearance_input(int row, unsigned seat) {
    static uint16_t previous[4];
    static unsigned long long last[4];
    extern unsigned long long g_game_frames_done;
    if (!g_switch_seen) rt_log("[appearance] X switches the Shoes look here (phones: the touch X shows)");
    g_switch_seen = g_game_frames_done + 1;
    GcPad pad;
    si_camera_pad((int)seat, &pad);
    unsigned pressed = g_game_frames_done - last[seat] > 3 ? 0 : pad.buttons & ~previous[seat];
    previous[seat] = pad.buttons;
    last[seat] = g_game_frames_done;
    if (!(pressed & 0x400)) return;
    unsigned* bits = appearance_bits(row);
    unsigned shift = 2*seat, value = *bits;
    const unsigned was = (value >> shift) & 3u;
    unsigned choice = !(was & 2u) ? 2u : was == 2u && usual_shoes_offered(row) ? 3u : 0u;
    if (appearance_kind(row) == 1) { g_usual_card = choice == 3u; g_art_dirty = 1; }
    *bits = (value & ~(3u << shift)) | (choice << shift);
    if (!netplay_in_session()) settings_save();
    rt_log("[appearance] seat %u gear %d selection %u", seat+1, row, choice);
}

static int card_cell(uint8_t* out, uint32_t te, unsigned index, int x, int y, int w, int h, int dx, int dy) {
    uint32_t e = te + index*64, stride = ld16(e+12);
    uint32_t image = (ld32(e+28)&0xffffffu)*32, palette = ld32(e+48);
    if (ld32(e+36) != 9 || stride != 256 || ld16(e+14) < y+h ||
        image > GUEST_RAM_SIZE - 256*512 || (palette & PPC_PHYS_MASK) > GUEST_RAM_SIZE-512) return 0;
    for (int j=0; j<h; ++j) for (int i=0; i<w; ++i) {
        unsigned u=x+i, v=y+j;
        unsigned cell=ld8(0x80000000u+image+((v/4)*(stride/8)+u/8)*32+(v%4)*8+u%8);
        unsigned c=ld16(palette+2*cell);
        uint8_t* d=out+4*((dy+j)*PROMPT_W+dx+i);
        if (c & 0x8000) {
            d[0]=((c>>10)&31)*255/31; d[1]=((c>>5)&31)*255/31; d[2]=(c&31)*255/31; d[3]=255;
        } else {
            d[0]=((c>>8)&15)*17; d[1]=((c>>4)&15)*17; d[2]=(c&15)*17; d[3]=((c>>12)&7)*255/7;
        }
    }
    return 1;
}

static int prompt_art(uint32_t te, int which) {
    static uint8_t px[PROMPT_W*PROMPT_H*4];
    memset(px,0,sizeof px);
    uint8_t label[LABEL_W*LABEL_H*4]={0};
    int w=label_render(label, which ? "Wings" : "Shoes");
    if (w <= 0 || w > 140) return 0;
    /* Right-align against the preview edge of the native 162-pixel name cell. */
    const int x = 160 - w - 20;
    if (!card_cell(px,te,2,0,0,162,16,0,0) ||
        !card_cell(px,te,4,2,109,18,18,x,18)) return 0;
    /* Entry has the grey GC Y key and a blue PlayStation cross. Mirror the
     * grey key for X, reflecting its upper fork to finish the lower strokes. */
    for (int j=0; j<18; ++j) {
        uint8_t* row = px+4*((18+j)*PROMPT_W+x);
        uint8_t key[18*4];
        memcpy(key,row,sizeof key);
        for (int i=0; i<18; ++i)
            memcpy(row+4*i,key+4*(17-i),4);
    }
    for (int j=10; j<=13; ++j) {
        uint8_t* lower = px+4*((18+j)*PROMPT_W+x);
        const uint8_t* upper = px+4*((18+18-j)*PROMPT_W+x);
        memcpy(lower+4*4,upper+4*4,10*4);
    }
    for (int k=0;k<16;++k)
        memcpy(px+4*((19+k)*PROMPT_W+x+20),label+4*k*LABEL_W,w*4);
    if (!which) put_rgba8(RS_PROMPT,px,PROMPT_W,PROMPT_H);
    memcpy(g_prompt_px[which],px,sizeof px);
    g_prompt_x0[which] = x;
    g_prompt_w[which] = 20 + w;
    g_art_dirty = 1;
    return 1;
}

/* ---- the ability list on a Running Gear's card (gear_ability.c): one picture and one name per player, rewritten as he goes
 * through the list, so any number of abilities needs no more room ---- */
#define ABILITY_PIC(seat) (0x81BC0000u + (uint32_t)(seat) * 0x10000u)   /* 128 x 128 RGBA8 each, to 81C00000 */
#define ABILITY_LABEL(seat) (0x81AE2000u + (uint32_t)(seat) * 0x2000u)  /* LABEL_W x LABEL_H RGBA8 each */
static int g_ability_sprite[4] = {-1, -1, -1, -1}, g_ability_shown[4] = {-1, -1, -1, -1};  /* picture; the name is the next one */

static void ability_sprites(Cpu* c, uint32_t td, uint32_t te, uint32_t nt, uint32_t ns) {
    for (int s = 0; s < 4; s++) g_ability_sprite[s] = g_ability_shown[s] = -1;
    if (!abilities_enabled() || ld32(td) + 8 > NATIVE_TEXLIST_CAP || ld32(NATIVE_SPRITES) + 8 > NATIVE_SPRITES_CAP) return;
    void ram_hash_ignore(uint32_t lo, uint32_t hi);
    static int once;
    if (!once++) {
        ram_hash_ignore(ABILITY_PIC(0), ABILITY_PIC(4));
        ram_hash_ignore(ABILITY_LABEL(0), ABILITY_LABEL(4));
    }
    for (int k = 0; k < 8; k++) {
        const int name = k & 1, seat = k / 2;
        const uint32_t t = ld32(td), sprite = ld32(NATIVE_SPRITES), e = NATIVE_TEXLIST + t * 64u, image = name ? ABILITY_LABEL(seat) : ABILITY_PIC(seat);
        memcpy(mem_phys(e), mem_phys(NATIVE_TEXLIST + (nt + (uint32_t)name) * 64u), 64);
        st32(e + 8, 0x2800u + t);
        Cpu g = *c;
        g.r[3] = e + 16; g.r[4] = image; g.r[5] = name ? LABEL_W : PIC_W; g.r[6] = name ? LABEL_H : PIC_H;
        g.r[7] = 6; g.r[8] = g.r[9] = g.r[10] = 0;
        f_80031E2C(&g);
        st32(e + 16, ld32(te + 16));
        st32(e + 48, image - 32);
        st32(td, t + 1);
        /* the records of Sonic's picture and of Shadow's name (a whole RGBA8 label) */
        const uint32_t r = NATIVE_SPRITES + 8 + sprite * 0x14u;
        memcpy(mem_phys(r), mem_phys(NATIVE_SPRITES + 8 + (ns + (name ? 3u : 0u)) * 0x14u), 0x14);
        st32(r, t);
        st32(NATIVE_SPRITES, sprite + 1);
        if (!name) g_ability_sprite[seat] = (int)sprite;
    }
    rt_log("[ability] Player Entry: sprites %d to %d added", g_ability_sprite[0], g_ability_sprite[3] + 1);
}

/* a name in the menu font; the font has no < and >, they are drawn */
static int ability_name(uint8_t* px, const char* name) {
    if (name[0] != '<') return label_render(px, name);
    char in[32];
    const size_t n = strlen(name);
    if (n < 3 || n > sizeof in) return 0;
    memcpy(in, name + 1, n - 2);
    in[n - 2] = 0;
    static uint8_t word[LABEL_W * LABEL_H * 4];
    memset(word, 0, sizeof word);
    const int w = label_render(word, in);
    if (w <= 0 || w + 20 > LABEL_W) return 0;
    for (int y = 0; y < LABEL_H; y++) memcpy(px + 4 * (y * LABEL_W + 9), word + 4 * y * LABEL_W, 4u * (size_t)w);
    for (int k = 0; k < 2; k++) for (int y = 0; y < 9; y++) for (int i = 0; i < 2; i++) {
        const int d = abs(y - 4), x = k ? 9 + w + 5 - d + i : 1 + d + i;
        uint8_t* p = px + 4 * ((y + 3) * LABEL_W + x);
        p[0] = 22; p[1] = 30; p[2] = 64; p[3] = 255;
    }
    return w + 17;
}

static void ability_art(int seat, int id) {
    if (g_ability_shown[seat] == id) return;
    g_ability_shown[seat] = id;
    const Ability* a = ability_info(id, seat);
    static uint8_t px[PIC_W * PIC_H * 4], label[LABEL_W * LABEL_H * 4];
    memset(px, 0, sizeof px);
    int w = 0, h = 0, comp;
    unsigned char* stbi_load(const char* path, int* x, int* y, int* comp, int req_comp);
    void stbi_image_free(void* p);
    unsigned char* file = a->picture ? stbi_load(a->picture, &w, &h, &comp, 4) : NULL;
    if (file && w == PIC_W && h == PIC_H) memcpy(px, file, sizeof px);
    else if (a->picture) rt_log("[ability] %s: no 128 x 128 picture", a->picture);
    else for (int y = 0; y < PIC_H; y++) for (int x = 0; x < PIC_W; x++) {  /* nothing: a ring with a bar */
        const float dx = (float)x - 63.5f, dy = (float)y - 67.5f, r = sqrtf(dx * dx + dy * dy);
        const float ring = 4.0f - fabsf(r - 17.0f), bar = r < 17.0f ? 4.0f - fabsf(dx - dy) * 0.7071f : -1.0f, in = ring > bar ? ring : bar;
        uint8_t* d = px + 4 * (y * PIC_W + x);
        d[0] = 112; d[1] = 128; d[2] = 164;
        d[3] = in <= 0.0f ? 0 : in >= 1.0f ? 255 : (uint8_t)(255.0f * in);
    }
    if (!a->picture) {  /* right under "None" (user, 2026-12-30): every ability costs a tenth of the statistics, without one the gear has them all */
        memset(label, 0, sizeof label);
        w = label_render(label, "Stats boosted");
        const int x0 = (PIC_W - w) / 2, y0 = 27;
        if (w > 0) for (int y = 0; y < LABEL_H && y0 + y < PIC_H; y++) for (int x = 0; x < w && x < LABEL_W; x++) {
            const uint8_t* t = label + 4 * (y * LABEL_W + x);
            if (x0 + x < 0 || x0 + x >= PIC_W || !t[3]) continue;
            uint8_t* d = px + 4 * ((y0 + y) * PIC_W + x0 + x);
            d[0] = 10; d[1] = 118; d[2] = 60; d[3] = t[3];      /* green: something good */
        }
    }
    if (file) stbi_image_free(file);
    /* what this list is, on a dark blue bar like the card's own */
    memset(label, 0, sizeof label);
    w = label_render(label, "Special Ability");
    if (w > 0) {
        const int x0 = (PIC_W - w) / 2, y0 = PIC_H - 34;  /* where the gear has "X Shoes"; the name is above */
        for (int y = -2; y < 18; y++) for (int x = -6; x < w + 6; x++) {
            if (x0 + x < 0 || x0 + x >= PIC_W || ((y == -2 || y == 17) && (x < -4 || x >= w + 4))) continue;
            const unsigned t = y >= 0 && y < LABEL_H && x >= 0 && x < w && x < LABEL_W ? label[4 * (y * LABEL_W + x) + 3] : 0;
            uint8_t* d = px + 4 * ((y0 + y) * PIC_W + x0 + x);
            d[0] = (uint8_t)(16 + (239 * t) / 255); d[1] = (uint8_t)(40 + (215 * t) / 255); d[2] = (uint8_t)(150 + (105 * t) / 255);
            d[3] = 235;
        }
    }
    put_rgba8(ABILITY_PIC(seat), px, PIC_W, PIC_H);
    memset(label, 0, sizeof label);
    w = ability_name(label, a->name);
    const int width = w > NAME_MAX_W ? NAME_MAX_W : w;
    if (w > width) for (int y = 0; y < LABEL_H; ++y) {  /* a long name is set narrower, as Shadow's Shoes is */
        uint8_t* row = label + y * LABEL_W * 4;
        for (int x = 0; x < width; ++x) memmove(row + 4 * x, row + 4 * (x * w / width), 4);
        memset(row + 4 * width, 0, (size_t)(LABEL_W - width) * 4);
    }
    put_rgba8(ABILITY_LABEL(seat), label, LABEL_W, LABEL_H);
    stf32(NATIVE_SPRITES + 8 + (uint32_t)(g_ability_sprite[seat] + 1) * 0x14u + 12, (float)(width > 0 ? width : 1) / LABEL_W);
}

/* 1 = the card shows the list */
extern unsigned long long g_game_frames_done;
static unsigned long long g_browse_frame[4];  /* the card was in the gear list in this frame (shoes_card_browse) */
static int ability_tick(Cpu* c, uint32_t obj, unsigned seat) {
    extern unsigned long long g_game_frames_done;
    if (g_ability_sprite[seat] < 0 || g_browse_frame[seat] != g_game_frames_done + 1) return 0;
    const int slot = ld16(obj + 0x88);
    static int last_row[4], open[4];
    int row = -1;
    for (int r = 0; r < 2; r++) {
        const int other = appearance_kind(r) == 2 ? g_wings_sprite : g_soap_sprite;
        if (slot == g_pic_sprite + 2 * r || (appearance_kind(r) && slot == other)) row = r;
    }
    int registry_shoes_card(int slot, int row, int* pic, int* name);
    int pic = -1, name = -1;
    int registry_gear_card(int slot, int row, int* pic, int* name);
    if (row < 0) row = registry_shoes_card(slot, -1, &pic, &name);
    if (row < 0) row = registry_gear_card(slot, -1, &pic, &name);
    if (slot == g_ability_sprite[seat]) row = last_row[seat];
    if (row < 0) return 0;
    last_row[seat] = row;
    const int id = ability_card(c, seat, row);
    if (id < 0) {
        if (open[seat]) {  /* closed: the gear again */
            if (registry_shoes_card(-1, row, &pic, &name) < 0 && registry_gear_card(-1, row, &pic, &name) < 0) { pic = g_pic_sprite + 2 * row; name = g_name_sprite + 2 * row; }
            st16(obj + 0x88, (uint16_t)pic);
            if (name >= 0) st16(obj + 0x90, (uint16_t)name);
        }
        open[seat] = 0;
        return 0;
    }
    open[seat] = 1;
    ability_art((int)seat, id);
    st16(obj + 0x88, (uint16_t)g_ability_sprite[seat]);
    st16(obj + 0x90, (uint16_t)(g_ability_sprite[seat] + 1));
    return 1;
}

static void native_install(Cpu* c, uint32_t obj) {
    sheet_preload(c);
    uint32_t gd = ld32(obj + 0x40), td = ld32(obj + 0x44);
    if ((gd >> 24 != 0x80 && gd >> 24 != 0x81) || (td >> 24 != 0x80 && td >> 24 != 0x81)) return;
    if (gd != g_inst_gd || td != g_inst_td || ld32(gd + 0xC) != NATIVE_SPRITES || ld32(td + 4) != NATIVE_TEXLIST) {
        uint32_t nt = ld32(td), te = ld32(td + 4), sp = ld32(gd + 0xC), ns = ld32(sp);
        if (nt + 8 > NATIVE_TEXLIST_CAP || ns + 7 > NATIVE_SPRITES_CAP || te == NATIVE_TEXLIST || sp == NATIVE_SPRITES) {
            if (gd != g_inst_gd) rt_log("[shoes] Player Entry data not extended (%u textures, %u sprites)", nt, ns);
            g_inst_gd = gd;
            g_inst_td = td;
            return;
        }
        /* textures: the game's entries, then the picture and the name label (initialised by the game's own
         * GXInitTexObj, RGBA8, clamped, no mipmaps; the first entry's filter setting is kept) */
        for (uint32_t i = 0; i < nt * 0x40u; i += 4) st32(NATIVE_TEXLIST + i, ld32(te + i));
        g_name4 = 0;
        g_game_sp = sp;
        g_game_te = te;
        build_name4(sp, te);
        for (int k = 0; k < 4; k++) {
            uint32_t e = NATIVE_TEXLIST + (nt + (uint32_t)k) * 0x40u, img = (uint32_t[]){NATIVE_PIC, NATIVE_LABEL, SHADOW_PIC, SHADOW_LABEL}[k];
            uint32_t w = k % 2 ? LABEL_W : PIC_W, h = k % 2 ? LABEL_H : PIC_H;
            for (uint32_t i = 0; i < 0x40; i += 4) st32(e + i, 0);
            st32(e + 8, 0x2800u + nt + (uint32_t)k);
            st16(e + 0xC, (uint16_t)w);
            st16(e + 0xE, (uint16_t)h);
            Cpu g = *c;
            g.r[3] = e + 0x10;
            g.r[4] = img;
            g.r[5] = w;
            g.r[6] = h;
            g.r[7] = 6;  /* GX_TF_RGBA8 */
            g.r[8] = g.r[9] = 0;  /* clamp */
            g.r[10] = 0;  /* no mipmaps */
            f_80031E2C(&g);
            st32(e + 0x10, ld32(te + 0x10));  /* mode0 (filters, wrap) as the menu's own pictures */
            st32(e + 0x30, img - 0x20);
        }
        if (g_name4) {  /* the lettered name: the sheet's own entry (format, palette, filters), our size and image */
            uint32_t e = NATIVE_TEXLIST + (nt + 4) * 0x40u, a = te + g_name_atlas * 0x40u;
            for (uint32_t i = 0; i < 0x40; i += 4) st32(e + i, ld32(a + i));
            st32(e + 8, 0x2800u + nt + 4);
            st16(e + 0xC, LABEL_W);
            st16(e + 0xE, LABEL_H);
            st32(e + 0x18, (ld32(a + 0x18) & 0xFFF00000u) | (LABEL_W - 1) | (LABEL_H - 1) << 10);
            st32(e + 0x1C, (ld32(a + 0x1C) & 0xFF000000u) | ((NATIVE_NAME4 & 0x1FFFFFFFu) >> 5));
            uint32_t lc = ld16(a + 0x2C), atlas_tiles = 512 / 8 * (256 / 8), our_tiles = LABEL_W / 8 * (LABEL_H / 8);
            st16(e + 0x2C, (uint16_t)(lc == atlas_tiles ? our_tiles : lc * our_tiles / atlas_tiles));
            st32(e + 0x30, NATIVE_NAME4 - 0x20);
            uint32_t hd = ld32(a + 0x30);  /* in front of the picture: its 16-colour palette (the menu loads it from there) */
            for (uint32_t i = 0; i < 0x20; i += 4) st32(NATIVE_NAME4 - 0x20 + i, ld32(hd + i));
        }
        st32(td, nt + 4 + (uint32_t)g_name4);
        st32(td + 4, NATIVE_TEXLIST);
        /* sprites: the game's records, then the picture (whole texture) and the label (its text width) */
        for (uint32_t i = 0; i < 8 + ns * 0x14u; i += 4) st32(NATIVE_SPRITES + i, ld32(sp + i));
        g_pic_sprite = (int)ns;
        g_name_sprite = (int)ns + 1;
        uint32_t r = NATIVE_SPRITES + 8 + ns * 0x14u;
        float one = 1.0f, zero = 0.0f;
        uint32_t f1, f0;
        memcpy(&f1, &one, 4);
        memcpy(&f0, &zero, 4);
        st32(r, nt); st32(r + 4, f0); st32(r + 8, f0); st32(r + 12, f1); st32(r + 16, f1);
        st32(r + 0x14, nt + 1); st32(r + 0x18, f0); st32(r + 0x1C, f0); st32(r + 0x20, f1); st32(r + 0x24, f1);
        memcpy(mem_phys(r + 0x28), mem_phys(r), 0x28);
        st32(r + 0x28, nt + 2);
        st32(r + 0x3C, nt + 3);
        if (g_name4) {  /* exactly the game's name size: 94 x 15 */
            float nw = 94.0f / LABEL_W, nh = 15.0f / LABEL_H;
            uint32_t uw, uh;
            memcpy(&uw, &nw, 4);
            memcpy(&uh, &nh, 4);
            st32(r + 0x14, nt + 4); st32(r + 0x20, uw); st32(r + 0x24, uh);
        }
        prompt_sprite = -1;
        if (nt >= 5 && ns > 114 && prompt_art(te, 0)) {  /* online too: the same on every machine (no local files) */
            uint32_t t = ld32(td), e = NATIVE_TEXLIST + t*64;
            memcpy(mem_phys(e),mem_phys(NATIVE_TEXLIST+nt*64),64);
            st32(e+8,0x2800u+t);
            st16(e+12,PROMPT_W); st16(e+14,PROMPT_H);
            Cpu g = *c;
            g.r[3]=e+16; g.r[4]=RS_PROMPT; g.r[5]=PROMPT_W; g.r[6]=PROMPT_H;
            g.r[7]=6; g.r[8]=g.r[9]=g.r[10]=0;
            f_80031E2C(&g);
            st32(e+48,RS_PROMPT-32);
            st32(td,t+1);
            memcpy(mem_phys(r+80),mem_phys(r),20);
            st32(r+80,t);
            prompt_sprite=(int)ns+4;
        }
        {   /* Sonic's Soap Shoes picture: always added (online every machine has the same lists; only the pixels
             * come from local files), so the sprite index the game stores is the same everywhere */
            uint32_t t = ld32(td), e = NATIVE_TEXLIST + t*64;
            memcpy(mem_phys(e),mem_phys(NATIVE_TEXLIST+nt*64),64);
            st32(e+8,0x2800u+t);
            Cpu g = *c;
            g.r[3]=e+16; g.r[4]=SOAP_PIC; g.r[5]=PIC_W; g.r[6]=PIC_H;
            g.r[7]=6; g.r[8]=g.r[9]=g.r[10]=0;
            f_80031E2C(&g);
            st32(e+16,ld32(te+16));
            st32(e+48,SOAP_PIC-32);
            st32(td,t+1);
            g_soap_sprite=(int)ns+4+(prompt_sprite >= 0);
            uint32_t sr = NATIVE_SPRITES + 8 + (uint32_t)g_soap_sprite * 0x14u;
            memcpy(mem_phys(sr),mem_phys(r),20);
            st32(sr,t);
        }
        if (prompt_sprite >= 0) prompt_art(te, 1);  /* "X Wings", drawn onto his pictures */
        {   /* Shadow's wings: the picture. Always added, like the one above */
            uint32_t t = ld32(td), e = NATIVE_TEXLIST + t*64;
            memcpy(mem_phys(e),mem_phys(NATIVE_TEXLIST+nt*64),64);
            st32(e+8,0x2800u+t);
            Cpu g = *c;
            g.r[3]=e+16; g.r[4]=WINGS_PIC; g.r[5]=PIC_W; g.r[6]=PIC_H;
            g.r[7]=6; g.r[8]=g.r[9]=g.r[10]=0;
            f_80031E2C(&g);
            st32(e+16,ld32(te+16));
            st32(e+48,WINGS_PIC-32);
            st32(td,t+1);
            g_wings_sprite = g_soap_sprite + 1;
            uint32_t sr = NATIVE_SPRITES + 8 + (uint32_t)g_wings_sprite * 0x14u;
            memcpy(mem_phys(sr),mem_phys(r),20);
            st32(sr,t);
        }
        g_art_dirty = 1;  /* (re)write the pictures: the free RAM they live in is scratch in races */
        st32(NATIVE_SPRITES, ns + 6 + (prompt_sprite >= 0));
        st32(gd + 0xC, NATIVE_SPRITES);
        {   /* added characters' card pictures (char_slots.c), after ours so our sprite numbers stay the same */
            void char_slots_menu_extend(Cpu* c, uint32_t td, uint32_t sp, uint32_t tmpl, uint32_t tex_cap, uint32_t sprite_cap);
            char_slots_menu_extend(c, td, NATIVE_SPRITES, NATIVE_TEXLIST + nt * 0x40u, NATIVE_TEXLIST_CAP, NATIVE_SPRITES_CAP);
        }
        ability_sprites(c, td, te, nt, ns);
        g_inst_gd = gd;
        g_inst_td = td;
        g_art_dirty = 1;
        rt_log("[shoes] Player Entry: texture %u and sprites %d, %d added", nt, g_pic_sprite, g_name_sprite);
    }
    /* the font: its string pointers, then ours */
    uint32_t fh = ld32(SUBFONT1), fp = ld32(SUBFONT1 + 4);
    if ((fh >> 24 == 0x80 || fh >> 24 == 0x81) && fp != NATIVE_FONTPTR) {
        uint32_t n = ld32(fh + 8);
        if (n + 2 <= NATIVE_FONTPTR_CAP && build_text(NATIVE_TEXT, rs_row(0)->description) &&
            build_text(SHADOW_TEXT, rs_row(1)->description)) {
            for (uint32_t i = 0; i < n; i++) st32(NATIVE_FONTPTR + 4 * i, ld32(fp + 4 * i));
            st32(NATIVE_FONTPTR + 4 * n, NATIVE_TEXT);
            st32(NATIVE_FONTPTR + 4 * (n + 1), SHADOW_TEXT);
            st32(fh + 8, n + 2);
            st32(SUBFONT1 + 4, NATIVE_FONTPTR);
            g_text_id = (int)n;
            g_inst_fonthdr = fh;
            g_art_dirty = 1;  /* the label uses the font texture */
            rt_log("[shoes] Player Entry: description is text %d", g_text_id);
        } else if (fh != g_inst_fonthdr) {
            g_inst_fonthdr = fh;
            rt_log("[shoes] Player Entry: the menu font has no glyph for the description, text left out");
        }
    }
    if (g_art_dirty) native_art();
}

/* "X Shoes" in the bottom-right corner of a card picture (blended over it) */
static void put_prompt(uint8_t* pic, int which) {
    if (g_prompt_x0[which] < 0) return;
    const int w = g_prompt_w[which], h = 19, dx = PIC_W - w - 12, dy = PIC_H - h - 16;
    if (dx < 3) return;
    /* a dark blue backing like the card's bottom bar, so the white letters read on the white box */
    for (int j = -2; j < h + 2; ++j) for (int i = -3; i < w + 3; ++i) {
        const int corner = (j < 0 || j >= h) && (i < -1 || i >= w + 1);
        if (corner) continue;
        uint8_t* d = pic + 4 * ((dy + j) * PIC_W + dx + i);
        static const uint8_t bar[3] = {16, 40, 150};
        const unsigned a = 220;
        for (int k = 0; k < 3; ++k) d[k] = (uint8_t)((bar[k] * a + d[k] * (255 - a)) / 255);
        d[3] = (uint8_t)(a + d[3] * (255 - a) / 255);
    }
    for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) {
        const uint8_t* s = g_prompt_px[which] + 4 * ((18 + j) * PROMPT_W + g_prompt_x0[which] + i);
        uint8_t* d = pic + 4 * ((dy + j) * PIC_W + dx + i);
        const unsigned a = s[3];
        for (int k = 0; k < 3; ++k) d[k] = (uint8_t)((s[k] * a + d[k] * (255 - a)) / 255);
        d[3] = (uint8_t)(a + d[3] * (255 - a) / 255);
    }
}

/* (Re)write the picture and the label into their textures */
static void native_art(void) {
    {
        static uint8_t px[PIC_W * PIC_H * 4];
        if (g_sheet_ok) memcpy(px, g_pic, sizeof px);
        else memset(px, 0, sizeof px);
        const int prompt = appearance_available(rs_row_of_character(0));
        if (prompt) put_prompt(px, 0);
        put_rgba8(NATIVE_PIC, px, PIC_W, PIC_H);
        if (g_usual_card < 0) {  /* from the saved choice */
            g_usual_card = 0;
            for (int seat = 0; seat < 4; seat++) if (((g_settings.running_appearance[rs_row_of_character(0)] >> (2 * seat)) & 3u) == 3u) g_usual_card = 1;
        }
        if (g_usual_card && g_usual_ok && !netplay_in_session()) memcpy(px, g_usual_pic, sizeof px);
        else if (g_soap_ok) memcpy(px, g_soap_pic, sizeof px);
        else if (g_sheet_ok) memcpy(px, g_pic, sizeof px);
        else memset(px, 0, sizeof px);
        if (prompt) put_prompt(px, 0);
        put_rgba8(SOAP_PIC, px, PIC_W, PIC_H);
        memset(px, 0, LABEL_W * LABEL_H * 4);
        int tw = label_render(px, rs_row(0)->gear_name);
        put_rgba8(NATIVE_LABEL, px, LABEL_W, LABEL_H);
        if (g_name_sprite >= 0 && tw > 0 && !g_name4) {  /* the label sprite covers the text, as the game's own labels do */
            float fw = (float)tw / LABEL_W, fh2 = 15.0f / LABEL_H;
            uint32_t r = NATIVE_SPRITES + 8 + (uint32_t)g_name_sprite * 0x14u, u;
            memcpy(&u, &fw, 4); st32(r + 12, u);
            memcpy(&u, &fh2, 4); st32(r + 16, u);
        }
        const int wings = appearance_available(rs_row_of_character(GAME_CHAR_SHADOW));
        memcpy(px, g_shadow_pic, sizeof px);
        if (wings) put_prompt(px, 1);
        put_rgba8(SHADOW_PIC, px, PIC_W, PIC_H);
        memcpy(px, g_wings_ok ? g_wings_pic : g_shadow_pic, sizeof px);
        if (wings) put_prompt(px, 1);
        put_rgba8(WINGS_PIC, px, PIC_W, PIC_H);
        memset(px, 0, LABEL_W * LABEL_H * 4);
        tw = label_render(px, rs_row(1)->gear_name);
        const int width = tw > NAME_MAX_W ? NAME_MAX_W : tw;
        if (width > 0 && tw > width) {
            for (int y = 0; y < LABEL_H; ++y) {
                uint8_t* row = px + y * LABEL_W * 4;
                for (int x = 0; x < width; ++x)
                    memmove(row + 4 * x, row + 4 * (x * tw / width), 4);
                memset(row + 4 * width, 0, (LABEL_W - width) * 4);
            }
        }
        put_rgba8(SHADOW_LABEL, px, LABEL_W, LABEL_H);
        if (g_name_sprite >= 0 && tw > 0) {
            stf32(NATIVE_SPRITES + 8 + (uint32_t)(g_name_sprite + 2) * 0x14u + 12, (float)width / LABEL_W);
        }
        g_art_dirty = 0;
    }
}

/* the card slot of a Running Shoes gear (its row; slots exist for RS_MAX rows), -1 = another gear */
static int card_slot(uint32_t gear) { int row = rs_row_of_gear(gear); return row < RS_MAX ? row : -1; }
/* any Running Shoes gear (a row past the card slots too: its card is drawn by char_slots.c, its confirmed state counts) */
int shoes_gear_value(uint32_t gear) { return rs_row_of_gear(gear) >= 0; }

/* char_slots.c: an added character's card may come before any gear card has extended the menu lists */
void shoes_menu_install(Cpu* c, uint32_t obj) { native_install(c, obj); }

/* patches.txt, Player Entry card (browse path 81940898, before the slot stores): picture and name label */

void shoes_card_browse(Cpu* c, uint32_t obj, uint32_t gear, uint32_t* pic, uint32_t* name) {
    int registry_gear_has_ability(int gear);
    if (!shoes_gear_value(gear)) {
        if (registry_gear_has_ability((int)gear) && ld8(obj + 0x37) < 4) { native_install(c, obj); g_browse_frame[ld8(obj + 0x37)] = g_game_frames_done + 1; }
        return;
    }
    native_install(c, obj);
    const unsigned seat = ld8(obj + 0x37);
    extern unsigned long long g_game_frames_done;
    if (seat < 4) g_browse_frame[seat] = g_game_frames_done + 1;
    const int row = card_slot(gear);
    if (row < 0) return;  /* a row without a card slot here (an added character's: char_slots_gear_card draws it) */
    if (g_pic_sprite >= 0) *pic = (uint32_t)g_pic_sprite + 2u * (uint32_t)row;
    if (g_name_sprite >= 0) *name = (uint32_t)g_name_sprite + 2u * (uint32_t)row;
    const int kind = appearance_available(row), other = kind == 2 ? g_wings_sprite : g_soap_sprite;
    if (seat < 4 && other >= 0 && kind && ((*appearance_bits(row) >> (2*seat)) & 2u)) *pic = (uint32_t)other;
}
/* patches.txt 81940928: the card's update, every game frame. While Sonic's or Shadow's Shoes are browsed (their picture is in the
 * card's picture slot), X switches the footwear before the gear is confirmed too (user, 2026-12-15), the same switch
 * as on the confirmed card; the picture follows. Reads the synced pad (appearance_input), so online stays equal. */
void shoes_card_tick(Cpu* c, uint32_t obj) {
    const unsigned slot = ld16(obj + 0x88), seat = ld8(obj + 0x37);
    if (seat >= 4 || ability_tick(c, obj, seat) || g_pic_sprite < 0 || g_soap_sprite < 0) return;
    for (int kind = 1; kind <= 2; kind++) {
        const int row = rs_row_of_character(kind == 1 ? 0 : GAME_CHAR_SHADOW), other = kind == 1 ? g_soap_sprite : g_wings_sprite;
        if (row < 0 || other < 0 || appearance_available(row) != kind) continue;
        const int own = g_pic_sprite + 2 * row;
        if (slot != (unsigned)own && slot != (unsigned)other) continue;
        appearance_input(row, seat);
        st16(obj + 0x88, (uint16_t)(((*appearance_bits(row) >> (2*seat)) & 2u) ? other : own));
        return;
    }
}
/* the confirmed card (81940274): the name label */
static unsigned long long g_confirm_frame[4];
/* rr_anim.c: this Player Entry player has the shoes confirmed (their confirmed card was drawn just now) */
extern unsigned long long g_game_frames_done;  /* game frames, not pictures: the same on every machine online */
int shoes_menu_confirmed(unsigned player) {
    return player < 4 && g_confirm_frame[player] && g_game_frames_done - g_confirm_frame[player] <= 3;
}
void shoes_card_confirmed(Cpu* c, uint32_t obj, uint32_t gear, uint32_t* name) {
    if (!shoes_gear_value(gear)) return;
    unsigned seat = ld8(obj + 0x37);
    if (seat < 4) g_confirm_frame[seat] = g_game_frames_done;
    native_install(c, obj);
    int row = card_slot(gear);
    if (row < 0) return;
    /* Sonic only: Shadow's name takes both lines, no place for the prompt, and nothing on this card shows his wings */
    if (seat < 4 && appearance_available(row) == 1) {
        appearance_input(row, seat);
        if (prompt_sprite >= 0 && ld16(obj+0x88) == 72) st16(obj+0x88, (uint16_t)prompt_sprite);
    }
    if (g_name_sprite >= 0) *name = (uint32_t)g_name_sprite + 2u * (uint32_t)card_slot(gear);
}
/* the Information box (81940418): the description's text id */
void shoes_card_text(uint32_t gear, uint32_t* text) {
    if (shoes_gear_value(gear) && card_slot(gear) >= 0 && g_text_id >= 0 && ld32(SUBFONT1 + 4) == NATIVE_FONTPTR) *text = (uint32_t)g_text_id + (uint32_t)card_slot(gear);
}

/* patches.txt 81897094: boost attacks by the Shoes take the native pass-through branch (user, 2026-12-05: like Super
 * Sonic, he flies past and the rival is still knocked down). Offline only, like the rest of the Shoes. */
static uint32_t g_atk_victim, g_atk_frames;
/* Super Shadow with the flight option flies through rivals like Super Sonic instead of stopping in his attack (user,
 * 2026-12-06), while he has rings (out of rings he is plain Shadow on his skates). */
static int shadow_pass_through(uint32_t racer) {
    return super_shadow_racer(racer) && settings_super_flight() && ld32(racer + 0xB98u) > 0;
}

static int pass_through_racer(uint32_t racer) {
    const int air_shoes_boost = shadow_shoes_racer(racer) && (ld32(racer + R_ACTION) & BOOST_ACTIVE);
    int char_slots_boost_pass(uint32_t racer);  /* added characters (character.ini boost_pass) */
    return shoes_racer_on(racer) || air_shoes_boost || shadow_pass_through(racer) || char_slots_boost_pass(racer);
}

/* Blue Sonic with Excalibur: on the ground his hit is the game's stopping attack, the one with the camera on the two of them
 * (user, 2026-12-27); in the air or on a rail it stays a pass-through one, as that attack needs the road. [attacker] */
static uint8_t g_stop_attack[8];
uint32_t shoes_attack_pass(uint32_t racer, uint32_t flag) {
    if ((racer - GAME_PLAYERS) / GAME_PLAYER_SIZE < 8u && g_stop_attack[(racer - GAME_PLAYERS) / GAME_PLAYER_SIZE]) return 0;
    if (!pass_through_racer(racer)) return flag;
    if (!flag) rt_log("[shoes] boost attack passes through (racer %08X)", racer);
    return 1u;
}

/* The rival's reaction uses the entry stored at +0xF40. For flying Shadow, use the same skate attack
 * reaction as the Shoes (type 0). The separate branch hook keeps the attacker's pass-through. */
#define SKATE_ATTACK_TABLE 0x819E73E4u
#define ATTACK_LEVEL_SIZE 0x34u
/* The rival's knockdown (state 22) lasts while its attacker is in the stopping attack (state 21, its target link
 * +0xF3C set) or while the rival's own hold flag +0x8DA is set; 818C8868 ends it otherwise. A pass-through attacker
 * never enters state 21, so the knockdown ended on the next frame (user, 2026-12-05: the Shoes' boost went through
 * rivals without hurting them). For a hit by the Shoes the knockdown is held for the length of a stopping attack. */
#define SHOES_KNOCK_STEPS 56
static uint32_t g_knock_victim[8], g_knock_attacker[8], g_knock_until[8];
static int knock_matches(uint32_t seat, uint32_t victim, uint32_t attacker) {
    return seat < 8 && g_knock_victim[seat] == victim && g_knock_attacker[seat] == attacker;
}

static uint32_t g_hit_step[8][8];  /* [attacker][rival]: the step of the last hit, 0 = none */
uint32_t shoes_attack_entry(uint32_t racer, uint32_t victim, uint32_t entry) {
    {
        const uint32_t a = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE, b = (victim - GAME_PLAYERS) / GAME_PLAYER_SIZE;
        if (a < 8 && b < 8) g_hit_step[a][b] = ld32(SCENE_STEP);
    }
    {   /* added characters' attack / damage voice lines (char_slots.c; read only) */
        void char_slots_attack(uint32_t attacker, uint32_t victim);
        char_slots_attack(racer, victim);
    }
    if (getenv("SR_ATKLOG")) {
        rt_log("[atklog] attack by %08X (state %u) on %08X (state %u): entry %08X pass %u", racer, ld8(racer + 0x1034), victim,
               ld8(victim + 0x1034), entry, ld8(entry + 0x24));
        g_atk_victim = victim;
        g_atk_frames = 90;
    }
    uint32_t v = (victim - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    {
        int excalibur_blue(uint32_t racer);
        void excalibur_struck(uint32_t victim);
        const uint32_t a = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
        const int stop = excalibur_blue(racer) && ld8(racer + 0x1034u) == 5 && ld8(victim + 0x1034u) == 5;
        excalibur_struck(victim);
        if (a < 8) g_stop_attack[a] = (uint8_t)stop;
        if (stop) {
            if (knock_matches(v, victim, racer)) g_knock_victim[v] = 0;
            return SKATE_ATTACK_TABLE;
        }
    }
    int shadow = shadow_pass_through(racer);
    if (!pass_through_racer(racer)) {
        if (knock_matches(v, victim, racer)) g_knock_victim[v] = 0;
        return entry;
    }
    if (v < 8) {
        g_knock_victim[v] = victim;
        g_knock_attacker[v] = racer;
        g_knock_until[v] = g_frames + SHOES_KNOCK_STEPS;
    }
    /* Every pass-through attacker uses the skate attack's Lv. 1 entry, at every level. The Lv. 2 and Lv. 3 entries
     * (native pass-through ones) throw the rival forward at full speed instead of stopping it: in the user's play
     * log a rival hit at Lv. 2 stayed at 1.1 to 1.3 (240 to 280 km/h) through its whole knockdown, against 0.8
     * falling to 0.2 at Lv. 1 ("boost at level 2 and higher ... don't damage anyone", 2026-12-10). */
    (void)shadow;
    return SKATE_ATTACK_TABLE;
}

/* Running Gear's boosts hit whoever they reach (user, 2026-12-24: "some hits dont register").
 * The game's own test (818980D8) only counts a hit while both racers ride on the ground (state 5): a boost in the air,
 * in flight or on a rail passed through everybody, and so did any boost into a rival who was jumping, doing tricks or
 * grinding. The rail boost never had the game's attack object at all. For these racers the test is repeated here
 * without that, with the attack's own reach (radius 3 round the racer), and the game's own hit is asked for. Kept from
 * the game: no hit on a rival who is down or still protected after a hit, none on the own team. The mission and battle
 * modes keep the game's rules. Game state in single steps, the same on every machine. */
void f_81896E54(Cpu* c);  /* the boost attack: r3 attacker, r4 rival, r5 1 */
#define HIT_REACH 3.0f
#define HIT_AGAIN 120u  /* steps before the same racer can hit the same rival again */
static int hit_state(unsigned s) { return s >= 5u && s <= 13u; }  /* riding, jumping, falling, tricks */
/* The knockdown (state 22) needs ground: with none under the rival the game turns it into a plain fall on the same step
 * (81891728) and nothing shows. Such a hit is remembered and done again where the rival lands. */
#define HIT_LATE 180u  /* steps a rival may stay in the air */
static struct { uint32_t by, step; } g_hit_late[8];  /* [rival]: the attacker (guest address), when */
void shoes_hit_reset(void) { memset(g_hit_late, 0, sizeof g_hit_late); memset(g_hit_step, 0, sizeof g_hit_step); }
static void hit_call(Cpu* c, uint32_t racer, uint32_t victim) {
    int items_block(uint32_t victim, uint32_t attacker);  /* items.c: a shield takes it */
    if (items_block(victim, racer)) return;
    Cpu call = *c;
    call.r[3] = racer;
    call.r[4] = victim;
    call.r[5] = 1;
    f_81896E54(&call);
}
static void hit_landed(Cpu* c, uint32_t victim, unsigned seat, uint32_t now) {
    const uint32_t by = g_hit_late[seat].by, age = now - g_hit_late[seat].step;
    const unsigned st = ld8(victim + 0x1034u);
    if (!by) return;
    if (age > HIT_LATE || (st == 0x16u && age > 4u) || !(st == 0x16u || st == 5u || hit_state(st) || st == 0x12u)) { g_hit_late[seat].by = 0; return; }
    if (st != 5u || age < 2u) return;
    g_hit_late[seat].by = 0;
    const uint32_t gain = ld32(by + 0x988u), own = ld32(victim + 0x988u);  /* its air was paid with the first */
    hit_call(c, by, victim);
    st32(by + 0x988u, gain);
    st32(victim + 0x988u, own);
    if (getenv("SR_ATKLOG")) rt_log("[atklog] step %u: racer %u lands from its hit %u steps ago", now, seat, age);
}
void shoes_hit_step(Cpu* c, uint32_t racer) {
    const uint32_t d = racer - GAME_PLAYERS;
    if (d >= 8u * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE) return;
    const unsigned me = d / GAME_PLAYER_SIZE;
    const uint32_t kind = ld32(RACE_KIND), now = ld32(SCENE_STEP);
    hit_landed(c, racer, me, now);
    if (kind == 400u || kind == 500u || !shoes_race_started() || rs_racer_row(racer) < 0 || shoes_blast_off(racer)) return;
    int ability_boost_harmless(uint32_t r);  /* chaos_shadow.c */
    if (ability_boost_harmless(racer)) return;
    static int want = -2, log = -1;  /* SR_HITWANT=<state> (tests): player 1 hits any rival found in that state, near or not */
    if (want == -2) { const char* e = getenv("SR_HITWANT"); want = e ? atoi(e) : -1; }
    if (log < 0) log = getenv("SR_ATKLOG") != NULL;
    const unsigned st = ld8(racer + 0x1034u);
    const int test = want >= 0 && me == 0;
    int excalibur_look(uint32_t racer);
    const int sword = excalibur_look(racer);  /* with Excalibur he strikes on the ground only (user, 2026-12-27), and only by boosting (2026-12-30) */
    if (sword && st != 5u && st != 0x12u && !test) return;
    const int on = shoes_grind_boosting(racer) || ((ld32(racer + R_ACTION) & BOOST_ACTIVE) && (hit_state(st) || st == 0x12u || st == 0x13u));
    if (log && me == 0 && now % 60u == 0) {  /* tests: what the test sees */
        char line[256]; int k = 0;
        for (unsigned i = 0; i < 8; i++) { const uint32_t v = GAME_PLAYERS + i * GAME_PLAYER_SIZE; k += snprintf(line + k, sizeof line - (size_t)k, " %u:%08X:%08X", ld8(v + 0x1034u), ld32(v + 0xBA8u), ld32(v + 0xBB0u)); }
        rt_log("[atklog] step %u kind %u racers %u on %d:%s", now, kind, ld32(0x8021B8C0u), on, line);
    }
    if (!on && !test) return;
    uint32_t n = ld32(0x8021B8C0u);
    if (n > 8u) n = 8u;
    for (unsigned i = 0; i < n; i++) {
        const uint32_t v = GAME_PLAYERS + i * GAME_PLAYER_SIZE;
        const unsigned vs = ld8(v + 0x1034u);
        if (i == me || (kind == 300u && i / 2u == me / 2u)) continue;
        if (test ? vs != (unsigned)want : !(hit_state(vs) || vs == 0x12u || vs == 0x13u)) continue;
        if (sword && !test && st == 5u && vs != 5u) continue;  /* nor one who is in the air */
        if (g_hit_step[me][i] && now - g_hit_step[me][i] < HIT_AGAIN) continue;
        if ((ld32(v + 0xBA8u) & 0x00400000u) || (ld32(v + 0xBB0u) & 0x8u)) continue;
        float d2 = 0;
        for (uint32_t k = 0; k < 3; k++) {
            const float x = ldf32(v + 0x1E4u + 4u * k) - ldf32(racer + 0x1E4u + 4u * k);
            d2 += x * x;
        }
        if (!test && !(d2 < HIT_REACH * HIT_REACH)) continue;
        if (log) rt_log("[atklog] step %u: racer %u (state %u) reaches racer %u (state %u) at %.1f", now, me, st, i, vs, sqrtf(d2));
        hit_call(c, racer, v);
        if (vs != 5u) { g_hit_late[i].by = racer; g_hit_late[i].step = now; }
        if (test) return;
    }
}

uint32_t shoes_knock_type(uint32_t victim, uint32_t type) {
    int chaos_burnt(uint32_t v);  /* chaos_shadow.c: Chaos Blast chars him, as Wave's level 3 attack */
    if (chaos_burnt(victim)) return (uint32_t)chaos_burnt(victim);
    uint32_t v = (victim - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    uint32_t attacker = ld32(victim + 0xF38u);
    /* The knockdown's kind goes by the attacker's character. A character on its Running Shoes runs through rivals as
     * Sonic does, whoever it is built on: Blaze's rivals got Wave's dynamite kind, which ends at once when the
     * attacker does not stop, and rode on unhurt (user, 2026-12-24). */
    /* ... and so does an added character that flies through them (character.ini boost_pass): Silver's rivals got
     * Shadow's kind and rode on (user, same day) */
    int char_slots_boost_pass(uint32_t racer);
    return knock_matches(v, victim, attacker) && (super_shadow_racer(attacker) || shoes_racer_on(attacker) || char_slots_boost_pass(attacker)) ? 0u : type;
}

/* patches.txt 818C8918 (before): r4 = this, 0 keeps the knockdown going */
uint32_t shoes_knock_hold(uint32_t victim, uint32_t attacker, uint32_t keep_flag) {
    uint32_t v = (victim - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    if (!knock_matches(v, victim, attacker)) return keep_flag;
    if ((int32_t)(g_knock_until[v] - g_frames) <= 0) { g_knock_victim[v] = 0; return keep_flag; }
    /* A rival hit by a pass-through boost kept its full speed for the whole hold and only slowed when it ended, far
     * behind the attacker: it looked as if nothing had happened (user, 2026-12-10; play log: state 22 at 0.9 for
     * 54 steps, then 0.2). It loses its speed from the first step of the hit instead, down to the speed the game
     * leaves it with. Game state, the same on every machine. */
    {
        float sp = ldf32(victim + 0xAACu);
        if (isfinite(sp) && sp > 0.2f) stf32(victim + 0xAACu, sp * 0.90f > 0.2f ? sp * 0.90f : 0.2f);
    }
    return 0;
}

void shoes_attack_after(uint32_t victim) {
    if (getenv("SR_ATKLOG")) rt_log("[atklog] after set-state: victim %08X state %u prev %u +1037 %u", victim, ld8(victim + 0x1034), ld8(victim + 0x1035), ld8(victim + 0x1037));
}

void shoes_state_probe(uint32_t racer, uint32_t state, uint32_t lr) {
    if (g_atk_frames && racer == g_atk_victim) rt_log("[atklog] set-state %08X -> %u from %08X (now %u)", racer, state, lr, ld8(racer + 0x1034));
}

/* SR_HITTEST=<steps after GO> (test aid, off by default; the only place here that moves a racer): at that step
 * player 1 is put 0.6 units from the nearest other racer, on the line towards it, so a scripted boost meets a
 * rival for certain. Used with SR_ATKLOG=1 to check the knockdown of a pass-through boost. */
static void hit_test_aim(void) {
    static int at = -2, since;
    if (at == -2) { const char* e = getenv("SR_HITTEST"); at = e ? atoi(e) : -1; }
    if (at < 0 || !shoes_race_started() || since++ != at) return;
    uint32_t me = GAME_PLAYERS, best = 0;
    float mine[3], best_d = 1e30f, to[3] = {0, 0, 0};
    for (int k = 0; k < 3; k++) mine[k] = ldf32(me + 0x1E4u + 4u * (uint32_t)k);
    for (uint32_t r = 1; r < 8; r++) {
        uint32_t other = GAME_PLAYERS + r * GAME_PLAYER_SIZE;
        float d[3], d2 = 0;
        for (int k = 0; k < 3; k++) { d[k] = ldf32(other + 0x1E4u + 4u * (uint32_t)k) - mine[k]; d2 += d[k] * d[k]; }
        if (!(d2 > 0.01f) || d2 >= best_d) continue;
        best_d = d2; best = other;
        memcpy(to, d, sizeof to);
    }
    if (!best) return;
    float len = sqrtf(best_d);
    for (int k = 0; k < 3; k++) {
        float v = mine[k] + to[k] * (len > 0.6f ? (len - 0.6f) / len : 0.0f);
        uint32_t u;
        memcpy(&u, &v, 4);
        st32(me + 0x1E4u + 4u * (uint32_t)k, u);
    }
    rt_log("[atklog] hit test: player 1 moved %.1f units towards racer %08X (state %u)", len > 0.6f ? len - 0.6f : 0.0f, best,
           ld8(best + 0x1034));
}

void shoes_attack_trace(void) {  /* SR_ATKLOG: the rival's state for 1.5 s after the hit */
    hit_test_aim();
    if (!g_atk_frames) return;
    g_atk_frames--;
    if (g_atk_frames % 2 == 0)
        rt_log("[atklog] victim %08X state %u speed %.1f; attacker state %u", g_atk_victim, ld8(g_atk_victim + 0x1034), ldf32(g_atk_victim + 0xAAC), ld8(GAME_PLAYERS + 0x1034));
}

/* patches.txt (80089120, the game's sound request; r3 = sound id): Sonic's Shoes come from a skate gear whose
 * level-2 boost requests a spin-dash sound (user, 2026-12-06: not wanted). SR_SELOG=1 logs every request with
 * player 1's boost state, to identify ids. The muted ids are only dropped while player 1 rides the Shoes and has
 * just started a boost. SR_SHOES_MUTE=<hex>,<hex> replaces the built-in list (testing). */
static uint32_t g_mute[8];
static int g_nmute = -1;
/* SR_SELOG=2 (tests): every sound request with who asked for it: the caller behind the request wrapper (its
 * return address is in the frame above) and the callee-saved registers, which often hold the racer. One line per
 * distinct (id class, caller); used to find which request is a gear's rolling sound. */
void se_probe(Cpu* c) {
    static int on = -1;
    if (on < 0) { const char* e = getenv("SR_SELOG"); on = e && (e[0] == '2' || e[0] == '3') ? e[0] - '1' : 0; }  /* 3: every one, not only the first of its kind */
    if (!on) return;
    static struct { uint32_t key, caller; unsigned n; } seen[160];
    static int nseen;
    uint32_t id = c->r[3], sp = c->r[1], up = sp >= 0x80000000u && sp < 0x81800000u ? ld32(sp) : 0;
    uint32_t caller = up >= 0x80000000u && up < 0x81800000u ? ld32(up + 4) : 0;
    uint32_t key = (id >> 24) == 0xA9u ? id : id & 0xFFF00000u;  /* one-shot sounds: each id */
    for (int i = 0; on == 1 && i < nseen; i++)
        if (seen[i].key == key && seen[i].caller == caller) { seen[i].n++; return; }
    if (nseen == 160 && on == 2) nseen = 0;
    if (nseen == 160) return;
    seen[nseen].key = key; seen[nseen].caller = caller; seen[nseen++].n = 1;
    rt_log("[se2] step %u id %08X lr %08X caller %08X r28 %08X r29 %08X r30 %08X r31 %08X", ld32(0x8021BB64u), id, c->lr, caller, c->r[28], c->r[29],
           c->r[30], c->r[31]);
}

/* The gear's own loop sound. Each racer gets one when the race is set up (requests A5000000, A6000000, A5100000
 * from 818170A0 / B0 / C0, racer in r29) and the game updates its pitch and volume every step (A60000vv, A51000vv
 * from 81815D74 / 84, racer in r29). For a skate-type gear that loop is the rolling of the skates, which the Shoes
 * are built on: it played while Sonic ran, stood still or rode turbulence, and under Shadow's Air Shoes (user,
 * 2026-12-10). For a racer on Sonic's or Shadow's Shoes these requests are not made at all. The choice depends only
 * on the racer's gear, so every machine of an online race drops the same requests. SR_SHOES_LOOP=keep: as before. */
int shoes_loop_drop(Cpu* c) {
    static int keep = -1;
    if (keep < 0) { const char* e = getenv("SR_SHOES_LOOP"); keep = e && !strcmp(e, "keep"); }
    if (keep) return 0;
    uint32_t id = c->r[3], top = id >> 20;
    if (top != 0xA50u && top != 0xA60u && top != 0xA51u && top != 0xA57u) return 0;  /* A57: asked with the others at set-up */
    uint32_t sp = c->r[1], up = sp >= 0x80000000u && sp < 0x81800000u ? ld32(sp) : 0;
    uint32_t caller = up >= 0x80000000u && up < 0x81800000u ? ld32(up + 4) : 0;
    if (caller != 0x818170A0u && caller != 0x818170B0u && caller != 0x818170C0u && caller != 0x81815D74u && caller != 0x81815D84u) return 0;
    uint32_t racer = c->r[29], d = racer - GAME_PLAYERS;
    if (d >= 8u * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE) return 0;
    /* Super Shadow on his skates is Shadow's Shoes in gold (user, 2026-12-15), so no rolling-skate loop either. Offline
     * only (super_shadow_racer), like the rest of him. */
    int bike_gear_on(uint32_t racer);  /* bike_gear.c: an added bike has its own engine */
    int drop = shoes_local_racer(racer) || bike_gear_on(racer) || (super_shadow_racer(racer) && super_shadow_uses_default_model());
    static unsigned told;
    if (getenv("SR_SELOG") && told < 12) {
        told++;
        rt_log("[se] gear loop request %08X from %08X for racer %d (gear %u): %s", id, caller, (int)(d / GAME_PLAYER_SIZE), ld8(racer + 0xBBu), drop ? "dropped" : "kept");
    }
    return drop;
}

/* patches.txt 81816454: the hum of the rivals' boards is left out while every player is on Running Gear or an added bike or machine (user, 2026-12-30) */
int rivals_quiet(void) {
    int bike_gear_on(uint32_t racer), players = 0;
    for (uint32_t r = GAME_PLAYERS; r < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; r += GAME_PLAYER_SIZE) {
        const uint32_t pad = ld32(r);
        if (ld8(r + 0xBDu) || pad < GAME_PAD_BASE || pad >= GAME_PAD_BASE + 8u * GAME_PAD_SIZE) continue;
        players++;
        if (!shoes_local_racer(r) && !bike_gear_on(r) && !super_shadow_racer(r)) return 0;
    }
    return players > 0;
}
/* Tails' whip of his tails in a level 2 boost (81836188, racer r31): in the Cyclone he sits on them (user, 2026-12-30) */
int racer_sound_drop(Cpu* c) {
    int mech_racer(uint32_t racer);
    const uint32_t d = c->r[31] - GAME_PLAYERS;
    const int drop = c->r[3] == 0xA9010D00u && c->lr == 0x81836188u && d < 8u * GAME_PLAYER_SIZE && d % GAME_PLAYER_SIZE == 0 && mech_racer(c->r[31]);
    if (drop && getenv("SR_SELOG")) rt_log("[se] step %u: his tails' whip left out", ld32(0x8021BB64u));
    return drop;
}
/* The swing itself, for as long as that boost lasts: the named channel 0x26 + player (racer +0x1029), Tails' alone (81895E28), played by a helper
 * that knows no racer (818E0934). Without the whip above it could still be heard (user, 2026-12-30). */
int tails_channel_drop(Cpu* c) {
    int mech_racer(uint32_t racer);
    const uint32_t player = c->r[3] - 0x26u;
    if (c->lr != 0x818E0934u || player > 3u) return 0;
    for (uint32_t i = 0; i < 8u; i++) {
        const uint32_t racer = GAME_PLAYERS + i * GAME_PLAYER_SIZE;
        if (ld8(racer + 0x1029u) != player || !mech_racer(racer)) continue;
        if (getenv("SR_SELOG")) rt_log("[se] step %u: his tails' swing left out (player %u)", ld32(0x8021BB64u), player + 1u);
        return 1;
    }
    return 0;
}
/* Who boosts on Running Gear (or an added machine or bike) is safe from a rival's boost attack, as in the game; nothing else is kept off
 * (user, 2026-12-30: "not an all protecting shield"). Offline, and in rooms only where everybody has this rule. */
int shoes_boost_guard(uint32_t racer) {
    int bike_gear_on(uint32_t racer);
    const uint32_t d = racer - GAME_PLAYERS, state = ld8(racer + 0x1034u);
    if (d >= 8u * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE || !next_rules()) return 0;
    if (!shoes_local_racer(racer) && !bike_gear_on(racer) && !super_shadow_racer(racer)) return 0;
    return shoes_grind_boosting(racer) || ((ld32(racer + R_ACTION) & BOOST_ACTIVE) && (hit_state(state) || state == 0x12u || state == 0x13u));
}
int shoes_sound_drop(uint32_t id, uint32_t lr) {
    static int log = -1;
    if (log < 0) log = getenv("SR_SELOG") != NULL;
    if (g_nmute < 0) {
        g_nmute = 0;
        const char* e = getenv("SR_SHOES_MUTE");
        while (e && *e && g_nmute < 8) {
            char* end;
            g_mute[g_nmute++] = (uint32_t)strtoul(e, &end, 16);
            e = *end == ',' ? end + 1 : NULL;
        }
    }
    const uint32_t racer = GAME_PLAYERS;
    if (!shoes_local_racer(racer)) return 0;
    const int boost = (ld32(racer + R_ACTION) & BOOST_ACTIVE) != 0;
    static unsigned boost_lines;  /* temporary (2026-12-06): boost requests are logged without the variable */
    if (log || (boost && boost_lines++ < 400))
        rt_log("[se] step %u id %08X from %08X boost %d level %u", ld32(0x8021BB64u), id, lr, boost, ld8(racer + 0x102E));
    if (!boost) return 0;
    for (int i = 0; i < g_nmute; i++)
        if (g_mute[i] == id) return 1;
    return 0;
}
