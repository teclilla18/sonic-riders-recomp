/* Story Mode: race as the character and gear you choose (#102, the user and a Discord player, 2026-12-13).
 *
 * The story race's racers come from a list in the race table (0x819D3504, 0x24 bytes per race: header
 * stage / laps / goal kind / main opponent entry (0xFF none), then 8 entries {character (17 ends the list),
 * original character (17 = the same), gear kind (-1 = the character's default), CPU strength}). The story
 * screen task (f_8193B84C) copies them into the racers in the loop 8193BD28-8193BDD0; entry 0 is the player.
 *
 * patches.txt hooks that loop: story_pick_char() gives entry 0's character (r26 == 0, r4 just loaded), so
 * the game itself then sets the original character and the character's default gear; story_pick_after()
 * (8193BDD4, after the loop) puts a chosen gear id in place. Nothing changes without a choice, so the story
 * runs exactly as before when the option is off.
 *
 * The choice: story_pick_set() (the picker screen), or SR_STORY_PICK=<character>[,<gear id>] (hex, tests). */
#include <stdint.h>
#include <stdlib.h>
#include "game_addrs.h"
#include "runtime.h"
#include "settings.h"

static int g_pick_char = -1;  /* character id 0..16, -1 = the story's own */
static int g_pick_gear = -1;  /* gear id, -1 = the character's default */

void story_pick_set(int character, int gear) { g_pick_char = character; g_pick_gear = gear; }

static void pick_from_env(void) {
    static int done;
    if (done) return;
    done = 1;
    const char* e = getenv("SR_STORY_PICK");
    if (!e || !*e) return;
    char* end;
    g_pick_char = (int)strtol(e, &end, 16);
    g_pick_gear = *end == ',' ? (int)strtol(end + 1, NULL, 16) : -1;
}

/* the character to put in list entry `entry` (r26), given the list's own (r4) */
uint32_t story_pick_char(uint32_t entry, uint32_t list_char) {
    pick_from_env();
    if (entry != 0 || g_pick_char < 0 || g_pick_char > 16 || (int8_t)list_char == 17) return list_char;
    rt_log("[story] racer 1: character %d instead of %d", g_pick_char, (int)(int8_t)list_char);
    return (uint32_t)g_pick_char;
}

/* The picker (idea A, pick once per story start): the Story menu's A (screen 0x11, block 819141F4-81914224)
 * sets menu exit kind 3 (work +0x3C, the story), then the menu screen (task +0x14) to 0 = fade out and exit.
 * With choosing on, the screen goes to 0x17 (start Player Entry, then 0x18) instead; Player Entry leaves exit kind 3 alone,
 * so when it is done the menu exits into the story as usual, and story_pick_exit (the menu's story exit case,
 * 819152C0) takes racer 1's character and gear from Player Entry. */
static int g_choosing;
static int choose_on(void) {  /* the option (Game rules), or SR_STORY_CHOOSE=1/0 for tests */
    const char* e = getenv("SR_STORY_CHOOSE");
    if (e && *e) return *e == '1';
    return settings_story_choose();
}
uint32_t story_pick_menu(uint32_t screen, uint32_t menu_work) {
    if (!choose_on()) return screen;
    g_choosing = 1;
    /* the Story list panel (task at menu work +0x00, fn 81938DC4) stays drawn over Player Entry: its task
     * reads the close command (task work +0x08 = 2) only in a later step; open, see the plan file */
    (void)menu_work;
    rt_log("[story] Story menu: Player Entry first");
    return 0x17;  /* 0x17 starts the Player Entry task (fn 8193D3AC, menu work +0x24), then 0x18 runs it */
}
/* Player Entry's Back (B before joining) sends the menu to Track Select (0x16, block 81914B1C-81914B54);
 * when Player Entry came from the Story menu, go back there (0x11) and forget the story exit kind */
uint32_t story_pick_back(uint32_t screen, uint32_t menu_work) {
    if (!g_choosing) return screen;
    g_choosing = 0;
    st8(menu_work + 0x3Cu, 0);
    rt_log("[story] Player Entry: back to the Story menu");
    return 0x11;
}
void story_pick_exit(void) {
    if (!g_choosing) return;
    g_choosing = 0;
    uint32_t r = GAME_PLAYERS;
    rt_log("[story] Player Entry done: racer 1 character %d gear %d", ld8(r + 0xBAu), ld8(r + 0xBBu));
    story_pick_set(ld8(r + 0xBAu), ld8(r + 0xBBu));
}

/* after the loop: the chosen gear (the original character follows the chosen one) */
void story_pick_after(void) {
    if (g_pick_char < 0 || g_pick_char > 16) return;
    uint32_t r = GAME_PLAYERS;
    st8(r + 0xBFu, (uint8_t)g_pick_char);
    if (g_pick_gear >= 0 && g_pick_gear < 0x40) {
        st8(r + 0xBBu, (uint8_t)g_pick_gear);
        rt_log("[story] racer 1: gear %d", g_pick_gear);
    }
}
