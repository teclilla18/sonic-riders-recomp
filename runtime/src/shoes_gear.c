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
static int g_clone_model; /* the cloned gear's model / flag index (its files) */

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
    g_clone_model = ld8(table + (uint32_t)src * GEAR_REC + 0x05);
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

/* Player Entry (patches.txt: the gear card and the model preview of a racer, each frame). The overlay (menu.cpp) shows the shoes'
 * name and description while any player's choice is on them; the game's own name and picture sprites for the
 * new gear are still its default gear's. */
void shoes_entry_seen(uint32_t racer) {
    uint32_t d = racer - GAME_PLAYERS;
    if (d >= 8 * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE || !shoes_racer_on(racer)) return;
    g_seen_frame[d / GAME_PLAYER_SIZE] = g_frames + 1;
}
/* render thread: bit i = player i's choice is on the shoes (seen in the last few presented frames) */
int shoes_entry_mask(void) {
    int m = 0;
    for (int i = 0; i < 8; i++)
        if (g_seen_frame[i] && g_frames + 1 - g_seen_frame[i] < 4) m |= 1 << i;
    return m;
}
