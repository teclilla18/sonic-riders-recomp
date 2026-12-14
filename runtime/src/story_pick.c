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
