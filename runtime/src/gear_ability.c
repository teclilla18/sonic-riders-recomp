/* Special abilities of the Running Gear (user, 2026-12-26). When a player confirms a Running Gear that has abilities, its card
 * turns into a list like the gear list: left / right change the ability, A takes it (and the game confirms the gear), B goes back
 * to the gears. To add one: a line in k_ability and its number in a row of k_set. The ability itself asks ability_on().
 * shoes_gear.c draws the list (shoes_card_tick). The choice is kept outside game memory: off in online rooms and Time Attack. */
#include <stdlib.h>
#include <string.h>

#include "gear_ability.h"
#include "game_addrs.h"
#include "runtime.h"

static const Ability k_ability[ABILITIES] = {
    [ABILITY_NONE] = {"<None>", NULL},
    [ABILITY_EMERALDS] = {"Chaos Emeralds", "super-sonic/ability-card.png"},
    [ABILITY_EXCALIBUR] = {"Excalibur", "excalibur/ability-card.png"},
    [ABILITY_CHAOS_CONTROL] = {"Chaos Control", "chaos/card-control.png"},
    [ABILITY_CHAOS_SPEAR] = {"Chaos Spear", "chaos/card-spear.png"},
    [ABILITY_CHAOS_BLAST] = {"Chaos Blast", "chaos/card-blast.png"},
};
/* by the character of the Running Gear; the list shows them in this order */
static const struct { int character, n, id[8]; } k_set[] = {
    {0 /* Sonic */, 3, {ABILITY_NONE, ABILITY_EMERALDS, ABILITY_EXCALIBUR}},
    {10 /* Shadow */, 4, {ABILITY_NONE, ABILITY_CHAOS_CONTROL, ABILITY_CHAOS_SPEAR, ABILITY_CHAOS_BLAST}},
};

int rs_row_of_character(int character);
int netplay_in_session(void);
uint32_t netplay_menu_work(void);
extern unsigned long long g_game_frames_done;

static struct {
    int open, row, cursor, active, moved;
    uint16_t was, hold;  /* the pad before; buttons kept from the game until they are let go */
    uint32_t sound;
    unsigned long long seen, taken, since;
} g_seat[4];

enum { SETS = sizeof k_set / sizeof *k_set };
const char* registry_super_of_row(int row, char* picture, size_t n);
const char* registry_smash_of_row(int row, char* picture, size_t n);
const char* registry_dash_of_row(int row, char* picture, size_t n);
const char* registry_tornado_of_row(int row, char* picture, size_t n);
const char* registry_gear_ability(int row, char* picture, size_t n);   /* rows from GEAR_ABILITY_ROW on: added gears with an ability */
/* what this gear's list holds, NULL = no abilities */
static const int* set_of(int row, int* n) {
    for (int i = 0; i < SETS; i++) if (row >= 0 && rs_row_of_character(k_set[i].character) == row) { *n = k_set[i].n; return k_set[i].id; }
    static int own[6] = {ABILITY_NONE};     /* an added character's own ones */
    *n = 1;
    if (registry_smash_of_row(row, NULL, 0)) own[(*n)++] = ABILITY_PSYCHO_SMASH;
    if (registry_dash_of_row(row, NULL, 0)) own[(*n)++] = ABILITY_TELEPORT_DASH;
    if (registry_super_of_row(row, NULL, 0)) own[(*n)++] = ABILITY_OWN_EMERALDS;
    if (registry_tornado_of_row(row, NULL, 0)) own[(*n)++] = ABILITY_AXEL_TORNADO;
    if (registry_gear_ability(row, NULL, 0)) own[(*n)++] = ABILITY_MISSILES;
    return *n > 1 ? own : NULL;
}
int abilities_enabled(void) {
    int party_active(void);                                 /* party.c: only in Party Race (maintainer, 2026-12-31) */
    return party_active();
}
const Ability* ability_info(int id, int seat) {
    static char picture[4][600];
    static Ability own[4];
    if (id >= ABILITY_PSYCHO_SMASH && id <= ABILITY_OWN_EMERALDS && seat >= 0 && seat < 4) {
        own[seat].name = (id == ABILITY_PSYCHO_SMASH ? registry_smash_of_row : id == ABILITY_TELEPORT_DASH ? registry_dash_of_row : id == ABILITY_AXEL_TORNADO ? registry_tornado_of_row : id == ABILITY_MISSILES ? registry_gear_ability : registry_super_of_row)(g_seat[seat].row, picture[seat], sizeof picture[seat]);
        own[seat].picture = picture[seat];
        if (own[seat].name) return &own[seat];
    }
    return id >= 0 && id < ABILITY_PSYCHO_SMASH ? &k_ability[id] : &k_ability[0];
}

int ability_card(Cpu* c, unsigned seat, int row) {
    if (seat >= 4 || !abilities_enabled()) return -1;
    int n;
    const int* set = set_of(row, &n);
    const uint32_t menu = netplay_menu_work();
    if (!set || (menu && ld8(menu + 0x0Eu) == 1u)) {  /* none for this gear, or Time Attack */
        g_seat[seat].open = g_seat[seat].active = 0;
        return -1;
    }
    if (g_seat[seat].row != row) { g_seat[seat].row = row; g_seat[seat].open = 0; g_seat[seat].cursor = 0; }
    if (g_seat[seat].open && g_game_frames_done - g_seat[seat].seen > 3) g_seat[seat].open = 0;  /* the screen was left */
    g_seat[seat].seen = g_game_frames_done;
    if (!g_seat[seat].open && g_game_frames_done - g_seat[seat].taken > 30) g_seat[seat].active = 0;  /* choosing again */
    if (g_seat[seat].sound) {
        void f_80089120(Cpu* c);
        Cpu s = *c;
        s.r[1] -= 0x100u;
        s.r[3] = g_seat[seat].sound;
        g_seat[seat].sound = 0;
        f_80089120(&s);
    }
    return g_seat[seat].open ? set[g_seat[seat].cursor % n] : -1;
}

void chaos_pad(int port, GcPad* p);  /* chaos_shadow.c: left / right in a race on the Chaos Emerald */
void ability_pad(int port, GcPad* p) {
    chaos_pad(port, p);
    if (port < 0 || port >= 4 || !p || !abilities_enabled()) return;
    const uint16_t now = p->buttons, press = (uint16_t)(now & ~g_seat[port].was);
    g_seat[port].was = now;
    g_seat[port].hold &= now;
    p->buttons &= (uint16_t)~g_seat[port].hold;
    if (g_game_frames_done - g_seat[port].seen > 3 || !g_seat[port].seen) { g_seat[port].open = 0; return; }
    int n;
    const int* set = set_of(g_seat[port].row, &n);
    if (!set) return;
    if (!g_seat[port].open) {
        if (!(press & 0x100u) || g_game_frames_done - g_seat[port].taken <= 30) return;
        g_seat[port].open = g_seat[port].moved = 1;
        g_seat[port].active = 0;
        g_seat[port].hold |= 0x100u;
        g_seat[port].sound = 0xA9000100u;
        rt_log("[ability] player %d chooses (%d to pick from)", port + 1, n);
    } else {
        const int side = p->stick_x > 0x80 + 45 ? 1 : p->stick_x < 0x80 - 45 ? -1 : 0;
        const int go = press & 1u ? -1 : press & 2u ? 1 : side && !g_seat[port].moved ? side : 0;
        g_seat[port].moved = side != 0;
        if (go) {
            g_seat[port].cursor = (g_seat[port].cursor + go + n) % n;
            g_seat[port].sound = 0xA9000000u;
        }
        if (press & 0x200u) {  /* back to the gears */
            g_seat[port].open = 0;
            g_seat[port].hold |= 0x200u;
            g_seat[port].sound = 0xA9000200u;
        } else if (press & 0x100u) {  /* taken: this press goes on to the game, which confirms the gear */
            g_seat[port].open = 0;
            g_seat[port].active = set[g_seat[port].cursor % n];
            g_seat[port].taken = g_seat[port].since = g_game_frames_done;
            rt_log("[ability] player %d takes %s", port + 1, ability_info(g_seat[port].active, port)->name);
            p->buttons = 0x100u;
            p->stick_x = p->stick_y = 0x80;
            return;
        }
    }
    p->buttons = 0;
    p->stick_x = p->stick_y = 0x80;
    p->trig_l = p->trig_r = 0;
}

/* SR_ABILITY=<number> (tests): player 1 has that one without the card (gear_ability.h: 1 emeralds, 2 Excalibur, 3 to 5 Shadow's, 6 smash, 7 dash, 8 tornado, 9 missiles, 10 own emeralds) */
int ability_on(int seat) {
    static int test = -2;
    if (test == -2) { const char* e = getenv("SR_ABILITY"); test = e ? atoi(e) : -1; }
    if (test >= 0 && test < ABILITIES && seat == 0 && abilities_enabled()) return test;
    return seat >= 0 && seat < 4 && abilities_enabled() ? g_seat[seat].active : ABILITY_NONE;
}
int ability_age(int seat) { return seat >= 0 && seat < 4 ? (int)((g_game_frames_done - g_seat[seat].since) & 0x7FFFFFFF) : 0; }
int ability_on_racer(uint32_t racer) {
    const uint32_t pad = ld32(racer) - GAME_PAD_BASE;
    return pad % GAME_PAD_SIZE ? ABILITY_NONE : ability_on(pad / GAME_PAD_SIZE < 4 ? (int)(pad / GAME_PAD_SIZE) : -1);
}

static void cost(uint32_t a) { const float v = u32_as_f32(ld32(a)) * (float)ABILITY_STAT_PERCENT / 100.0f; uint32_t w; memcpy(&w, &v, 4); st32(a, w); }
void ability_cost_blocks(uint32_t racer) {
    static const uint8_t k_stat[] = {0x00, 0x04, 0x08, 0x0C, 0x10, 0x14, 0x18, 0x30, 0x34}, k_air[] = {0x20, 0x24, 0x28};
    for (uint32_t b = racer + 0x8DCu; b < racer + 0x8DCu + 3u * 0x38u; b += 0x38u) {
        for (unsigned i = 0; i < sizeof k_stat; i++) cost(b + k_stat[i]);
        for (unsigned i = 0; i < sizeof k_air; i++) st32(b + k_air[i], (ld32(b + k_air[i]) * ABILITY_AIR_PERCENT + 50u) / 100u);
    }
}
void ability_cost_corner(uint32_t racer) { for (uint32_t a = racer + 0x998u; a <= racer + 0x9A0u; a += 4) cost(a); }
