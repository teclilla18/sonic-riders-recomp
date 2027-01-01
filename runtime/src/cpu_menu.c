/* The "CPU Difficulty" button in the game's own menus (user, 2026-12-30): right under Rule Settings on Track Select (Free Race and
 * World Grand Prix), and a third row in the Story menu: every place from which a race with the levels of cpu_racers.c starts.
 * A (or Left / Right) goes Original -> Hard -> Expert -> Unfair -> Original; the choice is the setting of the Game rules page, saved.
 *
 * The game's cursor stays on its last row while ours is lit (a value of our own there made Grand Prix show another cup's result);
 * ours is kept here, and the picture dims the row the game lights:
 * - Free Race, Track Select task fn 81938DC4 state 3: work +0x0E (0 the row of tracks, 1 Rule Settings, 2 the pair);
 * - World Grand Prix, the same task in state 8: work +0x0D (0 / 1 the cups, 2 Rule Settings);
 * - Mode Select in a room (screen 0x0F, cpu_menu_room): a button on the right side; the host changes the level for the whole room between races;
 * - Story menu (screen 0x11): menu work +0x0D (0 Heroes, 1 Babylon).
 * The picture is made from the game's own pieces of the same frame (gx_render.c cpu_menu_frame). Not in a room (the host's level is
 * the room's) and not in a recording: the level is fixed there. */
#include <stdatomic.h>
#include "cpu_menu.h"
#include "runtime.h"
#include "settings.h"

#define STEP      0x8021BB64u
#define HELP_LINE 0x819F1D20u   /* the text at the bottom, -1 = none */
enum { DOWN = 0x2020, UP = 0x1010, LEFT = 0x4040, RIGHT = 0x8080, A = 1, B = 2, SE_MOVE = 0xA9000000u, SE_OK = 0xA9000100u };

static _Atomic unsigned g_shown;   /* for the picture: screen | on << 4 | level << 8 | the step << 16 */
static int g_row;               /* the cursor is on it */
static uint32_t g_row_step;

int netplay_in_session(void);
void f_80089120(Cpu* c);
static void sound(Cpu* c, uint32_t id) { Cpu t = *c; t.r[3] = id; f_80089120(&t); }

static void turn(Cpu* c, int by) {
    g_settings.cpu_level = (g_settings.cpu_level + 4 + by) % 4;
    settings_apply();
    sound(c, SE_OK);
}
int netplay_cpu_menu(void);
void netplay_cpu_level(int level);
static void show(int screen, int on) {
    atomic_store(&g_shown, (unsigned)screen | (unsigned)on << 4 | (unsigned)settings_cpu_level() << 8 | (ld32(STEP) & 0xFFFFu) << 16);
}
/* what the picture needs; 0 = no button on the screen */
int cpu_menu_state(int* on, int* level) {
    unsigned s = atomic_load(&g_shown);
    if (!s || ((ld32(STEP) - (s >> 16)) & 0xFFFFu) > ((s & 7u) == 4u ? 4u : 40u)) return 0;  /* Mode Select: gone at once with its rows */
    *on = s >> 4 & 3; *level = s >> 8 & 3;   /* on: 1 the cursor is on CPU Difficulty, 2 on the Items switch */
    return (int)(s & 7u);
}
static int offered(void) { return !settings_cpu_level_fixed() && !netplay_in_session(); }
/* The "Items" switch of Story Mode and World Grand Prix (maintainer, 2027-01-01: "put the toggle within their sections"): in the Story menu a
 * fourth row under CPU Difficulty, on World Grand Prix's Track Select a button beside it. On = the capsules hold items and the Running
 * Gear has its Special Abilities there, as in Party Race (party.c; settings items_story, items_gp). g_row 2 = the cursor is on it. */
void party_context(int where);   /* party.c: 1 the Story menu is up, 2 World Grand Prix's Track Select, 0 Free Race's */
static _Atomic unsigned g_items; /* for the picture: 1 | lit << 1 | on << 2 | the step << 16 */
int cpu_menu_items(int* lit, int* value) {
    const unsigned s = atomic_load(&g_items);
    if (!s || ((ld32(STEP) - (s >> 16)) & 0xFFFFu) > 40u) return 0;
    *lit = s >> 1 & 1; *value = s >> 2 & 1;
    return 1;
}
static int items_button(Cpu* c, uint32_t dirs, uint32_t press, int* value) {
    if ((dirs & (LEFT | RIGHT)) || (press & A)) { *value = !*value; settings_apply(); sound(c, SE_OK); }
    else if (press & B) return 0;
    st32(HELP_LINE, 0xFFFFFFFFu);
    return 1;
}

/* the button itself: A or Right one on, Left one back. 1 = the press was for it (or there was none) */
static int button(Cpu* c, uint32_t dirs, uint32_t press) {
    if (dirs & LEFT) turn(c, -1);
    else if ((dirs & RIGHT) || (press & A)) turn(c, 1);
    else if (press & B) return 0;
    st32(HELP_LINE, 0xFFFFFFFFu);
    return 1;
}

static void fresh(void) {  /* the screen has just come up, or came back from Rule Settings */
    uint32_t step = ld32(STEP);
    if (step - g_row_step > 20u) g_row = 0;
    g_row_step = step;
}

/* 81938F50 (kind 0) and 81939384 (kind 2), before the task looks at the buttons (in = the menu's input, +4 pressed, +0xC directions).
 * 1 = this step is ours */
int cpu_menu_tracks(Cpu* c, uint32_t work, uint32_t in) {
    unsigned kind = ld8(work + 0x1Bu);
    if (kind == 0u || kind == 2u) party_context(kind ? 2 : 0);
    if ((kind != 0u && kind != 2u) || !offered() || ld8(work + 0x0Cu) < 2u) return 0;
    fresh();
    uint32_t dirs = ld32(in + 0xCu), press = ld32(in + 4u);
    unsigned cur = ld8(work + (kind ? 0x0Du : 0x0Eu)), rules = kind ? 2u : 1u;
    int ours = 0;
    if (cur != rules) g_row = 0;
    if (g_row) {
        ours = 1;
        if (dirs & UP) g_row = g_row == 2 ? 1 : 0, sound(c, SE_MOVE);
        else if (dirs & DOWN) { if (kind && g_row == 1) g_row = 2, sound(c, SE_MOVE); else if (kind) g_row = ours = 0; }  /* Grand Prix: on to the Items switch, then round: the game's own step to the first cup */
        else ours = g_row == 2 ? items_button(c, dirs, press, &g_settings.items_gp) : button(c, dirs, press);
    } else if (cur == rules && (dirs & DOWN)) {
        g_row = ours = 1;
        sound(c, SE_MOVE);
    } else if (kind && !cur && (dirs & UP)) g_row = 2;         /* round the other way: the game steps to Rule Settings */
    show(kind ? 2 : 1, g_row);
    if (kind) atomic_store(&g_items, 1u | (unsigned)(g_row == 2) << 1 | (unsigned)(g_settings.items_gp != 0) << 2 | (ld32(STEP) & 0xFFFFu) << 16);
    return ours;
}

/* 819140F4, the Story menu (work = the menu's, in as above, both = Babylon's story is open). 1 = this step is ours */
int cpu_menu_story(Cpu* c, uint32_t work, uint32_t in, uint32_t both) {
    party_context(1);
    if (!offered()) return 0;
    fresh();
    uint32_t dirs = ld32(in + 0xCu), press = ld32(in + 4u);
    unsigned row = ld8(work + 0x0Du), last = both ? 1u : 0u;
    int ours = 0;
    if (g_row) {
        ours = 1;
        if ((dirs & UP) && g_row == 2) g_row = 1, sound(c, SE_MOVE);
        else if ((dirs & DOWN) && g_row == 1) g_row = 2, sound(c, SE_MOVE);
        else if (dirs & UP) { g_row = 0; if (row == last) sound(c, SE_MOVE); else ours = 0; }
        else if (dirs & DOWN) { g_row = 0; if (row == 0u) sound(c, SE_MOVE); else ours = 0; }  /* else the game's own step to the first row */
        else ours = g_row == 2 ? items_button(c, dirs, press, &g_settings.items_story) : button(c, dirs, press);
    } else if ((dirs & DOWN) && row == last) {
        g_row = ours = 1;
        sound(c, SE_MOVE);
    } else if ((dirs & UP) && row == 0u) {                  /* round the other way: to the last of ours */
        g_row = 2; ours = 1;
        sound(c, SE_MOVE);
    }
    show(3, g_row);
    atomic_store(&g_items, 1u | (unsigned)(g_row == 2) << 1 | (unsigned)(g_settings.items_story != 0) << 2 | (ld32(STEP) & 0xFFFFu) << 16);
    return ours;
}

/* 81913C50, Mode Select (work = the menu's, in as above), in a room whose copies all know the button: on the right side, beside the rows, so that it has the same
 * place however many rows there are (the maintainer). Right goes to it, A or Right turns it, Left (or Up / Down) goes back to the row. The menus run in
 * step there: every copy sees the host's press in the same step and changes its level alike. 1 = this step is ours */
int cpu_menu_room(Cpu* c, uint32_t work, uint32_t in) {
    if (ld8(work + 0x39u) != 0u || !netplay_cpu_menu()) return 0;
    fresh();
    const uint32_t dirs = ld32(in + 0xCu), press = ld32(in + 4u);
    int ours = 0;
    if (g_row) {
        ours = 1;
        if (dirs & (LEFT | UP | DOWN)) g_row = 0, sound(c, SE_MOVE);
        else if ((dirs & RIGHT) || (press & A)) { netplay_cpu_level((settings_cpu_level() + 1) % 4); sound(c, SE_OK); }
        else if (press & B) ours = 0;
        if (ours) st32(HELP_LINE, 0xFFFFFFFFu);
    } else if (dirs & RIGHT) {
        g_row = ours = 1;
        sound(c, SE_MOVE);
    }
    show(4, g_row);
    return ours;
}
