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
static int g_have_pick;  /* a pick is waiting for the story's next race */
static int32_t g_resume = -1;   /* story step counter to go on from, -1 = none */
static uint8_t g_port;  /* the story player's pad: the one whose A opened the story (menu work +0x3D) */
static uint8_t g_resume_story;  /* story byte 81A8C264 (0 Heroes, 1 Babylon) */
/* Split screen: up to four players who joined Player Entry race. The game's own story is 1P, so story_pick_after()
 * does for the other players what Player Entry does for a race (8193F5BC-8193F5D0). */
#define STORY_HUMANS 4
static int g_humans = 1;                       /* players on the last Player Entry */
static uint8_t g_picks[STORY_HUMANS][2];       /* their character and gear */
static uint32_t g_pads[8];                     /* every racer's pad pointer (+0x00) as Player Entry left it */
static int g_race_humans = 1;                  /* players in the running race */
static uint32_t g_opponent = 0xFF;             /* the main opponent's racer when it had to move, else 0xFF */
int netplay_story_together(void);  /* netplay.c: a room whose players all race in the story */
int netplay_in_session(void);
static int choose_on(void) {  /* the option (Game rules), or SR_STORY_CHOOSE=1/0 for tests; in a room everybody picks */
    if (netplay_in_session()) return netplay_story_together();
    const char* e = getenv("SR_STORY_CHOOSE");
    if (e && *e) return *e == '1';
    return settings_story_choose();
}
/* Menu sprites: table at *81A871F8, 128 entries of 0xC0, +0x4E group, +0x57 bit 0x04 shown; the menu shows
 * and hides whole groups with f_818F7F30(group, on) (Track Select's group 6 is hidden that way before Player
 * Entry). The Story screen's list, preview and label are group 5; Player Entry adds group 7. */
static void sprite_group_show(uint32_t group, int on) {
    uint32_t e = ld32(0x81A871F8u);
    if (e < 0x80000000u || e >= 0x81800000u) return;
    for (int i = 0; i < 128; i++, e += 0xC0u)
        if (ld8(e + 0x4Eu) == group) st8(e + 0x57u, (uint8_t)((ld8(e + 0x57u) & ~0x04u) | (on ? 0x04u : 0u)));
}
/* Opening Player Entry from the Story screen: hide the Story screen (shown again on Back). Screen 0x17 waits
 * for the menu task's +0x0C (int16) to be non-zero before it starts Player Entry; nothing in the menu writes
 * it: it is non-zero after the title's dialogs but 0 when the menu comes back from a race. */
static void open_entry(uint32_t task) {
    if (!ld16(task + 0x0Cu)) st16(task + 0x0Cu, 1);
    sprite_group_show(5, 0);
}
uint32_t story_pick_menu(uint32_t screen, uint32_t task, uint32_t menu_work) {
    if (!choose_on()) return screen;
    g_port = ld8(menu_work + 0x3Du);  /* set just before by the A press (loop 819141C4-819141F0) */
    g_choosing = 1;
    open_entry(task);
    rt_log("[story] Story menu: Player Entry first");
    return 0x17;  /* 0x17 starts the Player Entry task (fn 8193D3AC, menu work +0x24), then 0x18 runs it */
}
/* Player Entry's Back (B before joining) sends the menu to Track Select (0x16, block 81914B1C-81914B54);
 * when Player Entry came from the Story menu, go back there (0x11) and forget the story exit kind */
uint32_t story_pick_back(uint32_t screen, uint32_t menu_work) {
    if (!g_choosing) return screen;
    g_choosing = 0;
    g_have_pick = 0;
    g_resume = -1;  /* back on the Story menu: Heroes / Babylon start from the saved chapter as usual */
    st8(menu_work + 0x3Cu, 0);
    sprite_group_show(5, 1);
    rt_log("[story] Player Entry: back to the Story menu");
    return 0x11;
}
/* Before every chapter's race (idea B, the user's wish): after a story race's results the game restarts the
 * story manager (818AFF98, story step counter 819F3888 != -1). With choosing on, take the game's own way back
 * to the menu instead (818AFFB4, as after the last race): the menu's start (screen 0x02) returns to the Story
 * menu when 81A8744C / 10 == 5 (the Story menu's A writes 50 + story) and resets the counter to -1, so keep
 * it here. story_pick_resume (each menu frame, screen in r0) turns the Story menu's first frame into Player
 * Entry with the story exit kind, as the Story menu's A does; story_pick_exit puts the counter back. */
/* the story's next step is a race: sequence 819F3894[story] = byte pairs (kind, value): 0 a movie, 2 a scene staged
 * on a track, 3 a race, 5 the credits. The counter still names the step that has just ended; the story manager adds
 * one as it starts (8193B8C4). Until v0.16.5 this asked "did a staged scene just end?": Player Entry also came up
 * between two scenes with a movie between them and before the credits (a player's report, 2026-12-28). */
static int step_is_race(int32_t step) {
    uint32_t seq = ld32(0x819F3894u + 4u * ld8(0x81A8C264u));
    return step >= 0 && seq >= 0x80000000u && seq < 0x81800000u + 0x00800000u && ld8(seq + 2u * (uint32_t)step) == 3;
}
static int next_step_is_race(void) { return (int32_t)ld32(0x819F3888u) >= 0 && step_is_race((int32_t)ld32(0x819F3888u) + 1); }
int story_step_is_race(void) { return step_is_race((int32_t)ld32(0x819F3888u)); }  /* the running step */
int story_pick_after_race(void) {
    if (!choose_on() || !next_step_is_race()) return 0;
    if (g_have_pick) return 0;  /* picked for this race already (cleared when the race sets its racers) */
    g_resume = (int32_t)ld32(0x819F3888u);
    g_resume_story = ld8(0x81A8C264u);
    st32(0x81A8744Cu, 0x32u + g_resume_story);  /* the menu's start: back to the Story menu */
    rt_log("[story] after the race: back to Player Entry (story %d, step %d)", g_resume_story, g_resume);
    return 1;
}
uint32_t story_pick_resume(uint32_t screen, uint32_t task, uint32_t menu_work) {
    /* wait until the Story menu has been up for 30 frames and takes input (work +0x28 clear, as its A checks) */
    static int frames;
    if (g_resume < 0 || screen != 0x11) { frames = 0; return screen; }
    if (++frames < 30 || ld32(menu_work + 0x28u)) return screen;
    open_entry(task);
    /* the story keeps listening to the pad that started it (the game's loop over +0x0C bit 1 only finds
     * the pad pressing A at that moment; nobody presses here, so it would fall back to port 1) */
    st8(menu_work + 0x3Du, g_port);
    st8(menu_work + 0x3Cu, 3);
    st32(0x81A16CA0u, 1);
    st8(task + 0x14u, 0x17);
    g_choosing = 1;
    rt_log("[story] Story menu: Player Entry for the next race (pad %d)", g_port + 1);
    return 0x17;
}
/* Player Entry's own end (8193F6C0): its humans are now the first racers. The menu's story exit that follows
 * (81915220) puts the counts back to one player and hands the pads out again, the story opener's first, so keep
 * the players, their picks and their pads here. */
void story_pick_entry_done(uint32_t humans) {
    if (!g_choosing) return;
    g_humans = humans < 1 ? 1 : humans > STORY_HUMANS ? STORY_HUMANS : (int)humans;
    for (uint32_t i = 0; i < 8; i++) g_pads[i] = ld32(GAME_PLAYERS + i * GAME_PLAYER_SIZE);
    for (int i = 0; i < g_humans; i++) {
        uint32_t q = GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE;
        g_picks[i][0] = ld8(q + 0xBAu);
        g_picks[i][1] = ld8(q + 0xBBu);
        rt_log("[story] Player Entry: player %d of %d, character %d gear %d, pad %u", i + 1, g_humans, g_picks[i][0],
               g_picks[i][1], (g_pads[i] - GAME_PAD_BASE) / GAME_PAD_SIZE + 1);
    }
}

void story_pick_exit(void) {
    if (!g_choosing) return;
    g_choosing = 0;
    if (g_resume >= 0) {  /* go on with the story where the race left it */
        st32(0x819F3888u, (uint32_t)g_resume);
        st8(0x81A8C264u, g_resume_story);
        g_resume = -1;
    }
    uint32_t r = GAME_PLAYERS;
    rt_log("[story] Player Entry done: racer 1 character %d gear %d", ld8(r + 0xBAu), ld8(r + 0xBBu));
    g_have_pick = 1;
    story_pick_set(ld8(r + 0xBAu), ld8(r + 0xBBu));
}

/* The story's own dialog is up (FAILED / Retry?, pause state 81A16CCE = 3). The 1P HUD then leaves the pause menu
 * alone (818242C4); the two-player HUD (818201C8) never met a story race and would open it on top. */
int story_pick_dialog(void) { return g_race_humans > 1 && ld8(0x81A16CCEu) == 3; }

/* MISSION COMPLETE / FAILED (81927B94): the game has one, player 1's, and puts it in that player's part of a split screen. In a room
 * everybody has a whole picture: with 3 or 4 players it stands where it does for one player; with two, whose pictures are the two
 * halves, it is drawn in both. Every copy does the same, whoever is watching. */
uint32_t story_pick_text_views(uint32_t views) { return ld32(0x81A16CA0u) == 100u && netplay_solo_count(views) && netplay_story_together() ? 1u : views; }
void f_8000833C(Cpu* c);
void story_pick_text_draw(Cpu* c) {  /* before 819280D4: the sprite's corners in r3-r6, y in r4 and r6 */
    if (ld32(0x81A16CA0u) != 100u || ld32(0x8021B8C8u) != 2u || !netplay_story_together()) return;
    Cpu keep = *c;
    c->r[4] += 240u;
    c->r[6] += 240u;
    f_8000833C(c);
    *c = keep;
}

/* players 2-4 take racers 2-4; returns the race's racer count */
static uint32_t add_players(uint32_t header, uint32_t count) {
    uint32_t humans = (uint32_t)g_humans, opponent = ld8(header + 3u);
    if (opponent != 0xFFu && opponent < humans) {  /* the main opponent sits in a player's place: first one behind them */
        uint32_t from = GAME_PLAYERS + opponent * GAME_PLAYER_SIZE, to = GAME_PLAYERS + humans * GAME_PLAYER_SIZE;
        st8(to + 0xBAu, ld8(from + 0xBAu));
        st8(to + 0xBFu, ld8(from + 0xBFu));
        st8(to + 0xBBu, ld8(from + 0xBBu));
        st8(to + 0x08u, ld8(from + 0x08u));
        st8(to + 0xBCu, 1);  /* CPU: with four players in a four-racer race this one is a fifth racer */
        st8(to + 0xBDu, 1);
        g_opponent = humans;
        if (count <= humans) count = humans + 1;
    }
    if (count < humans) count = humans;
    for (uint32_t i = 0; i < 8; i++) st32(GAME_PLAYERS + i * GAME_PLAYER_SIZE, g_pads[i]);
    for (uint32_t i = 1; i < humans; i++) {
        uint32_t q = GAME_PLAYERS + i * GAME_PLAYER_SIZE;
        st8(q + 0xBAu, g_picks[i][0]);
        st8(q + 0xBFu, g_picks[i][0]);
        st8(q + 0xBBu, g_picks[i][1]);
        st8(q + 0xBCu, 0);  /* not CPU */
        st8(q + 0xBDu, 0);
        st8(q + 0x08u, 0);
    }
    st32(GAME_HUMAN_COUNT, humans);
    st32(0x8021B8C4u, humans);
    st32(0x8021BB74u, 1);  /* multiplayer */
    g_race_humans = (int)humans;
    rt_log("[story] split screen: %u players, %u racers, main opponent %d", humans, count,
           opponent == 0xFFu ? -1 : (int)(g_opponent != 0xFFu ? g_opponent : opponent) + 1);
    return count;
}
/* the main opponent's racer number for the race (8193BE04, 0xFF = none) */
uint32_t story_pick_opponent(uint32_t index) { return g_opponent != 0xFFu ? g_opponent : index; }
/* The story manager judges the race by one racer (8193BE24: r4 = racer 1): finished (+0xBA8 bit 0x80000) or the
 * goal reached (+0xBB0 bit 0x80). In split screen any player's win counts (user's rule for shared story). A win ends
 * the race phase and stops the clock (8193C384), so after a win at the finish line the manager waits (0) until every
 * player is in, like a normal split-screen race. A goal reached without the finish line counts at once. */
uint32_t story_pick_judge(uint32_t racer) {
    uint32_t winner = 0;
    int finished = 0;
    if (g_race_humans < 2) return racer;
    for (int i = 0; i < g_race_humans; i++) {
        uint32_t q = GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE;
        int in = (ld32(q + 0xBA8u) & 0x80000u) != 0;
        finished += in;
        if (!in && (ld32(q + 0xBB0u) & 0x80u)) return q;
        if (in && !winner) winner = q;
    }
    if (!winner || story_pick_dialog()) return racer;
    return finished == g_race_humans ? winner : 0;
}

/* A story race with 3-4 players has more racers than views, which the game's own 3-4 player races never have
 * (at most 4 racers): patches.txt 818129EC and 8183BF70. Offline with the option, and in rooms where everybody races. */
int story_pick_many(void) { return ld32(0x8021B8C4u) >= 3 && choose_on(); }

/* after the loop: the chosen gear (the original character follows the chosen one) and the other players; `count` =
 * the list's racers, returns the race's */
uint32_t story_pick_after(uint32_t header, uint32_t count) {
    g_race_humans = 1;
    g_opponent = 0xFF;
    g_have_pick = 0;  /* the pick is used by this race; the next race asks again */
    if (g_pick_char < 0 || g_pick_char > 16) return count;
    uint32_t r = GAME_PLAYERS;
    st8(r + 0xBFu, (uint8_t)g_pick_char);
    if (g_pick_gear >= 0 && g_pick_gear < 0x40) {
        st8(r + 0xBBu, (uint8_t)g_pick_gear);
        rt_log("[story] racer 1: gear %d", g_pick_gear);
    }
    return g_humans > 1 && choose_on() ? add_players(header, count) : count;
}
