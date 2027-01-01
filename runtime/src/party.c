/* Party Race (maintainer, 2026-12-31): a row of its own on the Normal Race page, right under Free Race. It is Free Race with the items out of
 * the capsules (items.c) and the Running Gear's Special Abilities (gear_ability.c) on; everywhere else both are off. Story Mode and World
 * Grand Prix have an "Items" switch of their own inside their pages, beside CPU Difficulty (cpu_menu.c; settings items_story, items_gp).
 * Offline only: a room has neither.
 *
 * The row is an extra stop on Free Race's own index (work +0x0D stays 0 while the cursor is on it), as the Online row is one on Normal
 * Race's: the game's table of actions is not touched, A on it is the game's own Free Race press with `g_party` set. The flag holds from
 * that press until Mode Select is on the screen again, so it covers Player Entry, Track Select, the race and its menus.
 * The pictures: gx_party_menu.h. Tests: SR_PARTY=1 = every race is a Party Race (scripted routes open at Track Select). */
#include <stdatomic.h>
#include <stdlib.h>
#include "party.h"
#include "runtime.h"
#include "settings.h"

#define STEP      0x8021BB64u
#define HELP_LINE 0x819F1D20u   /* the text at the bottom, -1 = none */
#define HELP_ROWS 0x819F1DC4u   /* the Normal Race page: the text of each row */
#define KIND      0x81A16CA0u
enum { DOWN = 0x2020, UP = 0x1010, A = 1, B = 2, SE_MOVE = 0xA9000000u };

static int g_party, g_sel, g_where;   /* g_where: 1 the Story menu was the last of these pages, 2 World Grand Prix's Track Select, 0 neither */
static uint32_t g_seen;          /* step the page was last handled */
static _Atomic unsigned g_shown; /* 1 | sel << 4 | step << 16 */

int netplay_in_session(void);
int game_menu_screen(void);
void menu_help_custom(uint32_t id, const char* text);   /* shoes_gear.c */
void f_80089120(Cpu* c);
static void sound(Cpu* c, uint32_t id) { Cpu t = *c; t.r[3] = id; f_80089120(&t); }
static int forced(void) { static int v = -1; if (v < 0) { const char* e = getenv("SR_PARTY"); v = e ? atoi(e) : 0; } return v; }

void party_context(int where) { g_where = where; }     /* cpu_menu.c, while that page is up */
/* Items on always brings the Special Abilities (maintainer, 2027-01-01): Story Mode and World Grand Prix with their Items switch on count as Party Race */
int party_active(void) {
    if (netplay_in_session()) return 0;
    return g_party || forced() || (g_where == 1 && g_settings.items_story) || (g_where == 2 && g_settings.items_gp);
}
int party_items(void) { return party_active(); }
int party_theme(void) { return g_party && !netplay_in_session(); }
int party_menu_state(int* sel) {
    const unsigned s = atomic_load(&g_shown);
    if (!s || ((ld32(STEP) - (s >> 16)) & 0xFFFFu) > 4u) return 0;
    *sel = s >> 4 & 1;
    return (int)(s & 3u);
}
/* 81913E9C, the Normal Race page (work = the menu's, in = its input: +4 pressed, +0xC directions), before the game looks at them.
 * 1 = this step is ours */
int party_menu_normal(Cpu* c, uint32_t work, uint32_t in) {
    if (netplay_in_session()) return 0;
    const uint32_t step = ld32(STEP), dirs = ld32(in + 0xCu), press = ld32(in + 4u), free_help = ld32(HELP_ROWS);
    const unsigned row = ld8(work + 0x0Du);
    int ours = 0;
    if (step - g_seen > 20u) g_sel = g_party && row == 0u;                  /* the page has just come up: back from a Party Race the cursor is on its row */
    g_seen = step;
    if (row != 0u) g_sel = 0;
    if (g_sel) {
        ours = 1;
        if (dirs & UP) { g_sel = 0; sound(c, SE_MOVE); }                    /* to Free Race */
        else if (dirs & DOWN) { g_sel = 0; ours = 0; }                      /* the game's own step to Time Attack */
        else if (press & A) { if (!ld32(work + 0x28u)) g_party = 1; ours = 0; }   /* the game's own Free Race press */
        else if (press & B) ours = 0;
    } else if (row == 0u && (dirs & DOWN)) { g_sel = ours = 1; sound(c, SE_MOVE); }
    else if (row == 1u && (dirs & UP)) { g_sel = ours = 1; st8(work + 0x0Du, 0); sound(c, SE_MOVE); }   /* up from Time Attack */
    else if ((press & A) && !ld32(work + 0x28u)) g_party = g_where = 0;     /* Free Race, Time Attack, World Grand Prix as they are */
    menu_help_custom(free_help, g_sel ? "Race with items and Special Abilities." : NULL);
    if (ours && g_sel) st32(HELP_LINE, free_help);
    atomic_store(&g_shown, 1u | (unsigned)g_sel << 4 | (step & 0xFFFFu) << 16);
    return ours;
}
/* 81913C50, Mode Select is on the screen: Party Race is over */
int party_menu_mode(Cpu* c, uint32_t work, uint32_t in) {
    (void)c; (void)work; (void)in;
    if (!netplay_in_session()) g_party = g_sel = g_where = 0;
    return 0;
}
