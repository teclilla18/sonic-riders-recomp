/* Sonic's Shoes: the extra Extreme Gear (docs/SONICS_SHOES_MASTER_SPEC.md, docs/notes/sonics-shoes-roadmap.md).
 *
 * The recompiler moves the game's gear table and its per-gear side tables into free memory above the REL bss
 * (config moves.txt), with room for one more entry, and raises the bounds that walk them (imm.txt). After the REL
 * is linked (loader.c) this file appends the shoes, cloned from the player's own disc data:
 *   - the record: a copy of the first skate (type 1) gear Sonic may ride, Sonic only, its own model/flag index
 *     (one past the highest in use), no shop cost, no exhaust trails (the glowing streak);
 *   - every moved side table indexed by gear id gets the cloned gear's entry (model files, sounds, effects);
 *   - the gear -> flag table and the shop selector get the new flag.
 * Nothing here names a gear id: the source and the new id come from the data. Without the moves (another
 * edition) the tables keep their size and the shoes are not offered (shoes_gear_id() < 0). */
#include <string.h>

#include "game_addrs.h"
#include "recomp_table.h"
#include "runtime.h"

#define GEAR_REC 0x1D0u
#define GEAR_FLAG_TABLE 0x819D38B0u   /* u8 per gear: its flag index (status byte), Player Entry ownership */
#define GEAR_SELECTOR 0x819D55F8u     /* shop grid: (u16 flag, s16 character) */

static int g_shoes = -1;  /* gear id of the shoes record, -1 = not added */
static int g_clone = -1;  /* the skate gear it was cloned from */
static int g_flag = -1;   /* its model / flag index */

int shoes_gear_id(void) { return g_shoes; }
int shoes_gear_clone(void) { return g_clone; }
int shoes_gear_flag(void) { return g_flag; }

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
    if (!m) { rt_log("[shoes] the gear table is not moved: Sonic's Shoes not added"); return; }
    uint32_t n = m->size / GEAR_REC;
    if ((n + 1) * GEAR_REC > m->cap) { rt_log("[shoes] no room in the moved gear table"); return; }
    for (size_t i = 0; i < sizeof k_side / sizeof k_side[0]; i++) {
        const RecompMove* s = find_move(k_side[i].from);
        if (!s || s->size < n * k_side[i].stride || s->cap < (n + 1) * k_side[i].stride) {
            rt_log("[shoes] side table %08X not moved: Sonic's Shoes not added", k_side[i].from);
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
    if (src < 0) { rt_log("[shoes] no skate gear for Sonic in the table: Sonic's Shoes not added"); return; }
    uint32_t dst = table + n * GEAR_REC;
    memcpy(mem_phys(dst), mem_phys(table + (uint32_t)src * GEAR_REC), GEAR_REC);
    st32(dst + 0x00, 1u);                 /* Sonic only */
    /* type 0 (board) for now: with type 1 the game draws some of Sonic's rigid parts (head, quills) in its own
     * skating pose over rr-anim's running pose [PC, 2026-12-04]. The skate's stats stay; inheriting the skate
     * tricks (Checkpoint 2) needs that draw path solved first. */
    st8(dst + 0x04, 0);
    st8(dst + 0x05, (uint8_t)(top + 1));  /* own model / flag index */
    st16(dst + 0x06, 0);                  /* no shop cost */
    st8(dst + 0xC8 + 0x81, 0);            /* exhaust trails: none while cruising */
    st8(dst + 0xC8 + 0x84 + 0x81, 0);     /* ... nor while tricking */
    for (size_t i = 0; i < sizeof k_side / sizeof k_side[0]; i++) {
        const RecompMove* s = find_move(k_side[i].from);
        uint32_t st = k_side[i].stride;
        memcpy(mem_phys(s->to + n * st), mem_phys(s->to + (uint32_t)src * st), st);
    }
    st8(find_move(GEAR_FLAG_TABLE)->to + n, (uint8_t)(top + 1));
    const RecompMove* sel = find_move(GEAR_SELECTOR);
    if (sel && sel->size + 4 <= sel->cap) {
        st16(sel->to + sel->size, (uint16_t)(top + 1));
        st16(sel->to + sel->size + 2, 0xFFFFu);
    }
    g_shoes = (int)n;
    g_clone = src;
    g_flag = top + 1;
    rt_log("[shoes] Sonic's Shoes added as gear %d (cloned from skate gear %d, flag %d)", g_shoes, g_clone, g_flag);
}

/* once a presented frame after the REL is linked: the shoes are owned from the start (in memory) */
static volatile unsigned g_seen_frame[8], g_frames;
void shoes_gear_frame(void) {
    g_frames++;
    if (g_shoes < 0) return;
    uint32_t a = GAME_GEAR_STATUS + (uint32_t)g_flag;
    if (!(ld8(a) & 1)) st8(a, (uint8_t)(ld8(a) | 1));
}

/* is this racer (guest address) on Sonic's Shoes? */
int shoes_racer_on(uint32_t racer) {
    return g_shoes >= 0 && (int8_t)ld8(racer + GAME_RACER_GEAR) == g_shoes;
}

enum {
    R_AIR = 0x984,
    R_BOOST_COST = 0x904,
    R_LEVEL = 0x102E,
    R_ACTION = 0xA28,
    R_PREVIOUS_ACTION = 0xA2C,
    R_ACCELERATION = 0xAA8,
    R_SPEED = 0xAAC,
    R_START_LINE = 0x102A,
    BOOST_BUTTONS = 0x0006,
    BOOST_ACTION = 0x2400,  /* paid boost request and active boost, as set by native B/X input */
    BOOST_BUFFER_STEPS = 12,
};

/* The director sets progress to the race kind + 3 as the countdown reaches GO. */
static const uint32_t RACE_KIND = 0x81A16CA0u;
static const uint32_t RACE_PROGRESS = 0x81A16CA4u;
static const uint32_t SCENE_STEP = 0x8021BB64u;
static uint32_t boost_pressed[8];

static int32_t shoes_start_phase(void) {
    uint32_t kind = ld32(RACE_KIND);
    return kind >= 200 ? (int32_t)(ld32(RACE_PROGRESS) - kind) : 0;
}

int shoes_countdown_active(void) { return shoes_start_phase() == 2; }
int shoes_race_started(void) { return shoes_start_phase() >= 3; }

static int shoes_local_racer(uint32_t racer) {
    return shoes_racer_on(racer) && !netplay_in_session();
}

void shoes_start_reset(uint32_t racer) {
    if (shoes_local_racer(racer)) boost_pressed[(racer - GAME_PLAYERS) / GAME_PLAYER_SIZE] = 0;
}

/* Called after the native standing-state setup. While waiting, skip its on-foot input and movement update. */
int shoes_start_step(uint32_t racer) {
    if (!shoes_local_racer(racer)) return 0;
    uint32_t pad = ld32(racer);
    if (pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + 4 * GAME_PAD_SIZE && (ld32(pad + 0xC) & BOOST_BUTTONS))
        boost_pressed[(racer - GAME_PLAYERS) / GAME_PLAYER_SIZE] = ld32(SCENE_STEP) + 1;

    st32(racer + R_ACCELERATION, 0);
    st32(racer + R_SPEED, 0);
    if (!shoes_race_started()) {
        st8(racer + R_START_LINE, 0);
        return 1;
    }
    st8(racer + R_START_LINE, 1);
    return 2;
}

void f_8186E3A0(Cpu* c);
void f_81895FF4(Cpu* c);

int shoes_finish_start(Cpu* c, uint32_t racer) {
    if (!shoes_local_racer(racer)) return 0;

    /* Use the regular paid boost on GO. Recreate the action's rising edge for a held or recently tapped button. */
    unsigned seat = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    uint32_t pressed = boost_pressed[seat];
    boost_pressed[seat] = 0;
    uint32_t pad = ld32(racer);
    if (pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + 4 * GAME_PAD_SIZE) {
        int held = (ld32(pad + 8) & BOOST_BUTTONS) != 0;
        int buffered = pressed && ld32(SCENE_STEP) + 1 - pressed <= BOOST_BUFFER_STEPS;
        uint32_t cost = ld32(racer + R_BOOST_COST + 0x38u * ld8(racer + R_LEVEL));
        if ((held || buffered) && cost && ld32(racer + R_AIR) >= cost) {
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
void shoes_energy_floor(uint32_t racer) {
    if (shoes_local_racer(racer) && (int32_t)ld32(racer + R_AIR) <= 0) st32(racer + R_AIR, 1);
}

/* config patches.txt, the SDK's path lookup (DVDConvertPathToEntrynum): a racer file named after the shoes' model
 * number, "P" + character letter + two digits (+ "M" for the CPU / multiplayer version), is rewritten in place
 * (same length) to "00", the character's own default gear file: Sonic with his real shoes (the board is hidden
 * by rr-anim). The skate model files break the CPU-skinned body when rr-anim poses it [PC, 2026-12-04]. */
void shoes_path(uint32_t name) {
    if (g_shoes < 0 || (name & 0xC0000000u) != 0x80000000u) return;
    char s[32];
    int n = 0;
    while (n < 31 && (s[n] = (char)ld8(name + (uint32_t)n)) != 0) n++;
    s[n] = 0;
    const char* base = strrchr(s, '/');
    int b = base ? (int)(base - s) + 1 : 0, len = n - b;
    if ((len != 4 && !(len == 5 && (s[b + 4] == 'M' || s[b + 4] == 'm'))) || (s[b] != 'P' && s[b] != 'p')) return;
    if (s[b + 2] < '0' || s[b + 2] > '9' || s[b + 3] < '0' || s[b + 3] > '9') return;
    if ((s[b + 2] - '0') * 10 + (s[b + 3] - '0') != g_flag) return;
    char was[8];
    memcpy(was, s + b, (size_t)len);
    was[len] = 0;
    st8(name + (uint32_t)b + 2, '0');  /* the character's own default file: his real shoes, no skates */
    st8(name + (uint32_t)b + 3, '0');
    static int logged;
    if (logged++ < 16) rt_log("[shoes] file %s served as the character's own %c%c00%s", was, s[b], s[b + 1],
                               len == 5 ? "M" : "");
}

/* Show the Shoes panel while the Player Entry preview or gear card is updating for this racer. */
int shoes_entry_seen(uint32_t racer) {
    uint32_t d = racer - GAME_PLAYERS;
    if (d >= 8 * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE || !shoes_local_racer(racer)) return 0;
    g_seen_frame[d / GAME_PLAYER_SIZE] = g_frames + 1;
    return 1;
}
/* render thread: bit i = player i's choice is on the shoes (seen in the last few presented frames) */
int shoes_entry_mask(void) {
    int m = 0;
    for (int i = 0; i < 8; i++)
        if (g_seen_frame[i] && g_frames + 1 - g_seen_frame[i] < 4) m |= 1 << i;
    return m;
}
