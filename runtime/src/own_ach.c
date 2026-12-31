/* Our own achievements (docs/notes/achievements-list.md): offline, no account, on every platform.
 *
 * Progress belongs to the game's save, not to the player: saves/achievements/save<number>.txt. A new save starts with
 * nothing, also one made in the place of a deleted one: that gets save<number>-2.txt and so on, the old list stays. The
 * game keeps no mark that tells two saves apart, only when it was saved last and how long it was played, so a file knows
 * both: the same date, or a play time that did not go back, is the same save (choose_list). No save loaded: nothing is
 * earned.
 *
 * Three sources, all only read:
 * - the game's save data (stories, missions, cups, gear, characters): checked twice a second outside online rooms (an
 *   online room races on the host's save);
 * - player 1's racer, every step of a race: the finish, its place, rails, tricks and so on;
 * - three hooks in the game's code (config/GXEE8P/patches.txt): an obstacle smashed with Power, a rival hit by a boost,
 *   the game's own reward for a perfect start.
 * A race counts only if nothing on the Cheats page was on at any time in it, and not the attract demo's. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#define MKDIR(p) mkdir(p, 0777)
#endif
#include "achievements.h"
#include "game_addrs.h"
#include "own_ach.h"
#include "running_shoes.h"
#include "runtime.h"
#include "settings.h"

/* _Main.rel at the runtime's address (USA rev 0) */
#define SAVE            0x81AAD000u  /* the loaded save, 0x7F0 bytes */
#define SAVE_STORIES    0x003u       /* bit 0 the Heroes story finished, bit 1 the Babylon story */
#define SAVE_CUPS       0x01Bu       /* best place in the World Grand Prix: low half the first cup, high half the second */
#define SAVE_MISSIONS   0x022u       /* 100 x 8 bytes: 0 not cleared, 1 bronze, 2 silver, 3 gold */
#define SAVE_JUNK       0x33Cu       /* 5 x 2 bytes: the junk from missions, by kind; a repair spends it */
#define SAVE_GEAR       0x348u       /* bit 0 owned (2: for sale); places 0-24, 40-49 and 70-75 */
#define SAVE_CHARS      0x3A0u
#define SAVE_DATE       0x6B8u       /* when it was saved last (8 bytes: year, month, day, h, m, s); 0 while there is none */
#define SAVE_PLAYED     0x6E4u       /* play time, only grows */
#define SAVE_NUMBER     0x819F73F0u  /* the loaded save's number on the card, 1 and up; 0 none */
#define JUNK_PRICES     0x819F2698u  /* 4 pointers to 5 x 2 bytes */
#define GAME_KIND       0x81A16CA0u  /* 100 story, 200 mission, 300 tag, 400 / 500 survival, 600 time attack, 700 free, 800 grand prix */
#define GAME_TRACK      0x81A16CA8u  /* 1-16 */
#define GAME_CUP        0x81A16CACu  /* 0 the first cup, 1 the second */
#define GAME_CUP_RACE   0x819F3DF0u  /* 0-4 */
#define GAME_OVER       0x81A16CC0u  /* != 0 once a race or match is decided */
#define GAME_LAPS       0x819D9378u  /* low 7 bits */
#define R_CPU     0x0BCu
#define R_AIR     0x984u
#define R_TRICK   0x9FFu   /* 6 = X */
#define R_ACTION  0xA28u   /* bit 0x400: boosting */
#define R_RINGS   0xB98u
#define R_STATE   0x1034u  /* 8-14 tricks, 16 turbulence, 18 rail, 19 flying, 26 shocked at the start */
#define R_LAPS    0x102Bu
#define R_PLACE   0x102Cu  /* 0 = first */
enum { K_STORY = 100, K_MISSION = 200, K_TAG = 300, K_SURVIVAL_A = 400, K_SURVIVAL_B = 500, K_TIME = 600, K_FREE = 700, K_CUP = 800 };

int netplay_in_session(void);
int netplay_own_save(void);
uint32_t netplay_local_racer(void);
int netplay_ports(void);
int mods_data_changes(void);
int shoes_racer_on(uint32_t racer);
int shadow_shoes_racer(uint32_t racer);
int super_shadow_racer(uint32_t racer);
int lv_level(uint32_t racer);  /* game_levels.c */

/* The numbers are kept in the progress files: never reuse or change one. The order here is the list's. */
enum { FIRST = 1, WIN_CPU, RAIL, FLY, SMASH, DRAFT, TRICK_X, KNOCK, PAIR0, /* 9-16 */
       HEROES = 17, BABYLON, GUARDIAN, CUP, CUPS, TAG, SURVIVAL, TIME_ONE, TIME_ALL, START, LEADER, COMEBACK, AIR, NO_BOOST, THREE_TYPES,
       RINGS, NEW_GEAR, ALL_GEAR, ALL_CHARS, TEN_CHARS, SHOES_SONIC, SHOES_SHADOW, SUPER_SONIC, SUPER_SHADOW, ONLINE, ONLINE_WIN,
       ONLINE_FULL, ALL, RUN_CUP1, RUN_CUP2, M_STORM, M_WAVE, M_JET, M_GOLD, EMERALD,
       JUNK_ONE, JUNK_KINDS, JUNK_100, REPAIR_ONE, REPAIR_ALL, LEVEL4, LEVEL5, NO_DROP, SHOES_BLAZE,
       /* 61 and up (2026-12-25): the other race modes. The list of earned numbers is two words wide since then. */
       TAG_AIR, TAG_RUN, SURV_RACE, SURV_BATTLE, CUP_SWEEP, M_FIRST, STORY_TEAM, TAG_ROOM, SURV_ROOM, MAX_ID = SURV_ROOM };
typedef struct { int id; const char *title, *text; } Def;
static const Def k_defs[] = {
    {FIRST, "First Gust", "Finish any race."},
    {WIN_CPU, "Front of the Pack", "Win a race against CPU racers."},
    {RAIL, "Off the Road", "Grind a rail."},
    {FLY, "Open Sky", "Take a flying route."},
    {SMASH, "Coming Through", "Smash through an obstacle with Power."},
    {DRAFT, "Borrowed Wind", "Ride another racer's turbulence."},
    {TRICK_X, "Crowd Pleaser", "Land a trick with rank X."},
    {KNOCK, "Excuse Me", "Knock down a rival with a boost."},
    {PAIR0, "City Limits", "Win on Metal City and Night Chase."},
    {PAIR0 + 1, "River Deep", "Win on Splash Canyon and Red Canyon."},
    {PAIR0 + 2, "Overtime", "Win on Egg Factory and Ice Factory."},
    {PAIR0 + 3, "Cave Dweller", "Win on Green Cave and White Cave."},
    {PAIR0 + 4, "Sandstorm", "Win on Sand Ruins and Dark Desert."},
    {PAIR0 + 5, "Head in the Clouds", "Win on Babylon Garden and Sky Road."},
    {PAIR0 + 6, "Logged In", "Win on Digital Dimension."},
    {PAIR0 + 7, "High Score", "Win on SEGA Carnival and SEGA Illusion."},
    {HEROES, "Hero's Welcome", "Finish the Heroes story."},
    {BABYLON, "Rogue's Reward", "Finish the Babylon story."},
    {GUARDIAN, "Guardian Down", "Beat the Babylon Guardian."},
    {CUP, "World Class", "Win a World Grand Prix."},
    {CUPS, "Double Crown", "Win both World Grand Prix cups."},
    {TAG, "Two of a Kind", "Win in Tag Mode."},
    {TAG_AIR, "Shared Breath", "Win in Tag Mode without your pair's air running out."},
    {TAG_RUN, "In Step", "Win in Tag Mode on Running Gear."},
    {SURVIVAL, "Last One Riding", "Win in Survival."},
    {SURV_RACE, "Emerald Run", "Win a Survival Race Stage."},
    {SURV_BATTLE, "Arena Ace", "Win a Survival Battle Stage."},
    {CUP_SWEEP, "Five for Five", "Win all five races of a World Grand Prix."},
    {STORY_TEAM, "Better Together", "Finish a Story Mode race with two or more players."},
    {M_FIRST, "Odd Job", "Clear a mission."},
    {TIME_ONE, "On the Clock", "Finish a Time Attack run."},
    {TIME_ALL, "Around the World", "Finish a Time Attack run on all 15 race tracks."},
    {M_STORM, "Weathered the Storm", "Clear all of Storm's missions."},
    {M_WAVE, "Rode the Wave", "Clear all of Wave's missions."},
    {M_JET, "Jet Set", "Clear all of Jet's missions."},
    {M_GOLD, "Good as Gold", "Clear every mission with a gold medal."},
    {EMERALD, "Chaos Control", "Earn the Chaos Emerald gear."},
    {JUNK_ONE, "One Rogue's Trash", "Bring back your first piece of junk from a mission."},
    {JUNK_KINDS, "A Bit of Everything", "Bring back all five kinds of junk."},
    {JUNK_100, "Scrap Collector", "Bring back 100 pieces of junk."},
    {REPAIR_ONE, "Some Assembly Required", "Build a gear from junk."},
    {REPAIR_ALL, "Another Rogue's Treasure", "Build all four junk gears."},
    {START, "Right on Time", "Cross the start line at full speed right on GO."},
    {LEADER, "Never Look Back", "Win while leading at the end of every lap."},
    {NO_DROP, "Only Way Is Up", "Level up your gear and win without ever losing a level."},
    {COMEBACK, "Not Over Yet", "Win after starting the last lap in last place."},
    {AIR, "Air to Spare", "Win without ever running out of air."},
    {NO_BOOST, "No Shortcuts", "Win without boosting once."},
    {THREE_TYPES, "Three Ways to Ride", "Win on a board, on skates and on a bike."},
    {RINGS, "Pocket Change", "Finish a race with 100 rings or more."},
    {LEVEL4, "Fourth Gear", "Reach gear level 4 in a race."},
    {LEVEL5, "High Five", "Reach gear level 5 in a race."},
    {NEW_GEAR, "New Ride", "Get a new Extreme Gear."},
    {ALL_GEAR, "Full Garage", "Own every Extreme Gear."},
    {ALL_CHARS, "Everybody's Here", "Unlock every character."},
    {TEN_CHARS, "Many Faces", "Win with 10 different characters."},
    {SHOES_SONIC, "On Foot", "Win on foot with Running Gear."},
    {SHOES_SHADOW, "Hover Shoes", "Win as Shadow with Running Gear."},
    {SHOES_BLAZE, "Hot on Their Heels", "Win as Blaze with Running Gear."},
    {RUN_CUP1, "Why Hover When You Can Run?", "Finish the Heroes Cup using only Running Gear."},
    {RUN_CUP2, "Gear? What Gear?", "Finish the Babylon Cup using only Running Gear."},
    {SUPER_SONIC, "Golden Hour", "Win as Super Sonic."},
    {SUPER_SHADOW, "Second Dawn", "Win as Super Shadow."},
    {ONLINE, "Good Company", "Online extra: finish an online race."},
    {ONLINE_WIN, "Room Champion", "Online extra: win an online race."},
    {ONLINE_FULL, "Full House", "Online extra: finish an online race with 8 players."},
    {TAG_ROOM, "Partners Online", "Online extra: finish a Tag Mode match in a room."},
    {SURV_ROOM, "Crowded Arena", "Online extra: finish a Survival match in a room."},
    {ALL, "Rebuilt", "Earn every achievement except the online extras."},
};
#define N_DEFS ((int)(sizeof k_defs / sizeof *k_defs))
#define TRACKS_RACE 0x1BFFEu  /* bits 1-16 without 15, the Babylon Guardian */

typedef struct {
    uint64_t done[2];                    /* bit = number (two words since number 61, 2026-12-25) */
    uint32_t won, timed, chars, types;   /* tracks won, tracks with a Time Attack run, characters and gear types that won */
} Progress;
static Progress g_p;
static int g_on, g_loaded, g_dirty, g_fresh;
static uint32_t g_slot;
static int g_file;                 /* 1 = save01.txt, 2 = save01-2.txt, ... */
static uint64_t g_date;            /* the save's date and play time when that date was first seen */
static uint32_t g_played;
static char g_dir[256];
static unsigned g_serial = 1;
static const char* g_pause = "";
static int g_missions[4], g_gear, g_chars, g_junk, g_kinds, g_built;  /* for the progress texts */

/* Blaze is an added character (characters/Blaze): her Running Gear is a row the table gets at start-up. Without her nobody
 * can earn hers, so it is not listed and "Rebuilt" does not ask for it. */
static int blaze_row(void) {
    for (int i = 0; i < rs_count(); i++)
        if (!strcmp(rs_row(i)->folder, "Blaze")) return i;
    return -1;
}
static int listed(int id) { return id != SHOES_BLAZE || blaze_row() >= 0; }

static int has(int id) { return id >= 0 && id < 128 && (int)(g_p.done[id >> 6] >> (id & 63) & 1); }
/* the online extras: nobody needs them for the "every achievement" one */
static int online_extra(int id) { return id == ONLINE || id == ONLINE_WIN || id == ONLINE_FULL || id == TAG_ROOM || id == SURV_ROOM; }

const char* own_ach_saves_dir(void) { return g_dir; }  /* cpu_racers.c (learned laps); "" before the saves are open */

static void path_of(char* out, size_t n, uint32_t slot, int file) {
    if (file < 2) snprintf(out, n, "%s/achievements/save%02u.txt", g_dir, slot);
    else snprintf(out, n, "%s/achievements/save%02u-%d.txt", g_dir, slot, file);
}

static void store(void) {
    char path[320], tmp[330];
    if (!g_loaded || !g_dirty) return;
    snprintf(path, sizeof path, "%s/achievements", g_dir);
    MKDIR(path);
    path_of(path, sizeof path, g_slot, g_file);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE* f = fopen(tmp, "w");
    if (!f) { g_dirty = 0; rt_log("[ach] cannot write %s", tmp); return; }
    fprintf(f, "version 1\nsaved %08x %08x\nplayed %x\nwon %x\ntimed %x\nchars %x\ntypes %x\n", (unsigned)(g_date >> 32), (unsigned)g_date,
            g_played, g_p.won, g_p.timed, g_p.chars, g_p.types);
    for (int i = 1; i <= MAX_ID; i++) if (has(i)) fprintf(f, "done %d\n", i);
    int bad = ferror(f);
    bad |= fclose(f);
    if (bad) { remove(tmp); rt_log("[ach] cannot write %s", path); }
    else { remove(path); if (rename(tmp, path)) rt_log("[ach] cannot replace %s", path); }
    g_dirty = 0;
}

/* one list from its file: 0 = there is none */
static int read_list(uint32_t slot, int file, uint64_t* date, uint32_t* played) {
    char path[320], line[64], tmp[330];
    memset(&g_p, 0, sizeof g_p);
    *date = 0;
    *played = 0;
    path_of(path, sizeof path, slot, file);
    FILE* f = fopen(path, "r");
    if (!f) { snprintf(tmp, sizeof tmp, "%s.new", path); f = fopen(tmp, "r"); }  /* stopped between the two steps of store() */
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        unsigned v, w;
        if (sscanf(line, "done %u", &v) == 1) { if (v >= 1 && v <= MAX_ID) g_p.done[v >> 6] |= 1ull << (v & 63); }
        else if (sscanf(line, "saved %x %x", &v, &w) == 2) *date = (uint64_t)v << 32 | w;
        else if (sscanf(line, "played %x", &v) == 1) *played = v;
        else if (sscanf(line, "won %x", &v) == 1) g_p.won = v;
        else if (sscanf(line, "timed %x", &v) == 1) g_p.timed = v;
        else if (sscanf(line, "chars %x", &v) == 1) g_p.chars = v;
        else if (sscanf(line, "types %x", &v) == 1) g_p.types = v;
    }
    fclose(f);
    return 1;
}

/* the list that belongs to the save now loaded: the one with its date; else (it was played where this build was not) the
 * one in use now, or the newest one, whose play time it has at least reached; else a new one */
static void choose_list(uint32_t slot, uint64_t date, uint32_t played, int current) {
    const int keep = current && played >= g_played;
    int pick = 0, exact = 0, n = 1;
    uint64_t d;
    uint32_t t, exact_played = 0;
    Progress mine = g_p, best = {0};
    for (; n < 100 && read_list(slot, n, &d, &t); n++) {
        if (d != date && (t > played || !played)) continue;  /* a save never played yet is a new one */
        pick = n;
        best = g_p;
        if (d == date) { exact = 1; exact_played = t; break; }
    }
    if (!exact && keep) { pick = current; best = mine; }
    g_fresh = !pick;
    g_file = pick ? pick : n;
    g_p = best;
    g_slot = slot;
    g_date = date;
    g_played = exact ? exact_played : played;
    g_loaded = 1;
    g_dirty = !exact;
    g_serial++;
    int got = 0, all = 0;
    for (int i = 1; i <= MAX_ID; i++) got += listed(i) && has(i);
    for (int i = 0; i < N_DEFS; i++) all += listed(k_defs[i].id);
    rt_log("[ach] save %u, list %d: %s, %d of %d", g_slot, g_file, g_fresh ? "new" : "read", got, all);
}

static int g_quiet, g_quiet_n;  /* the first look at a save: what it already holds comes as one message */
static void unlock(int id) {
    if (!g_loaded || has(id)) return;
    if (id < 0 || id >= 128) return;
    g_p.done[id >> 6] |= 1ull << (id & 63);
    g_dirty = 1;
    g_serial++;
    for (int i = 0; i < N_DEFS; i++)
        if (k_defs[i].id == id) {
            rt_log("[ach] unlocked %d: %s", id, k_defs[i].title);
            if (g_quiet) g_quiet_n++;
            else ach_push_own(id == ALL ? ACH_TOAST_COMPLETE : ACH_TOAST_UNLOCK, k_defs[i].title, k_defs[i].text, i + 1);
        }
    if (id == ALL) return;
    for (int i = 0; i < N_DEFS; i++) {
        int k = k_defs[i].id;
        if (k != ALL && !online_extra(k) && listed(k) && !has(k)) return;
    }
    unlock(ALL);
}

static int cheating(void) {
    return settings_inf_air() || settings_inf_rings() || settings_no_ring_drain() || settings_keep_level();
}

static int cleared(int from, int to, int medal) {
    int n = 0;
    for (int i = from; i < to; i++) n += ld8(SAVE + SAVE_MISSIONS + (uint32_t)i * 8u) >= medal;
    return n;
}

static void look_at_save(void) {
    static uint32_t seen_slot;
    static uint64_t seen_date;
    const uint32_t slot = ld8(SAVE_NUMBER), played = ld32(SAVE + SAVE_PLAYED);
    const uint64_t date = (uint64_t)ld32(SAVE + SAVE_DATE) << 32 | ld32(SAVE + SAVE_DATE + 4);
    if (slot != seen_slot || date != seen_date) {  /* the game is loading or saving: look again when it has settled */
        seen_slot = slot;
        seen_date = date;
        return;
    }
    if (!slot || !date) {
        if (g_loaded) { store(); g_loaded = 0; g_slot = 0; g_serial++; memset(&g_p, 0, sizeof g_p); }
        return;
    }
    if (!g_loaded || slot != g_slot || date != g_date) {
        store();  /* saved just now, or another save */
        choose_list(slot, date, played, g_loaded && slot == g_slot ? g_file : 0);
        g_quiet = g_fresh;
        g_quiet_n = 0;
    }
    if (cheating() || mods_data_changes()) return;
    const int stories = ld8(SAVE + SAVE_STORIES), cups = ld8(SAVE + SAVE_CUPS);
    if (stories & 1) unlock(HEROES);
    if (stories & 2) unlock(BABYLON);
    if (!(cups & 0x0F) || !(cups & 0xF0)) unlock(CUP);
    if (!cups) unlock(CUPS);
    static const uint8_t group[5] = {0, 40, 80, 100, 0};
    for (int g = 0; g < 3; g++) {
        int n = cleared(group[g], group[g + 1], 1);
        if (n != g_missions[g]) { g_missions[g] = n; g_serial++; }
        if (n == group[g + 1] - group[g]) unlock(M_STORM + g);
    }
    if (g_missions[0] + g_missions[1] + g_missions[2] > 0) unlock(M_FIRST);
    int gold = cleared(0, 100, 3);
    if (gold != g_missions[3]) { g_missions[3] = gold; g_serial++; }
    /* both at once, as the game gives the gear; its own flag may come from our Chaos Emerald option or an unlock code */
    if (gold == 100) { unlock(M_GOLD); unlock(EMERALD); }
    int gear = 0, chars = 0, emerald = gold == 100;
    for (uint32_t i = 0; i < 76; i++)
        if (i <= 24 || (i >= 40 && i <= 49) || i >= 70) gear += i == GAME_GEAR_CHAOS_EMERALD ? emerald : ld8(SAVE + SAVE_GEAR + i) & 1;
    for (uint32_t i = 0; i < 17; i++) chars += i == GAME_CHAR_SUPER_SONIC ? 0 : ld8(SAVE + SAVE_CHARS + i) == 1;
    if (gear != g_gear || chars != g_chars) { g_gear = gear; g_chars = chars; g_serial++; }
    /* junk: what is there now, and what each finished repair took (the game's own prices, tcopu16RepairJunkTbl) */
    static const uint8_t built[4] = {4, 5, 3, 14};
    int junk = 0, kinds = 0, repaired = 0;
    for (uint32_t k = 0; k < 5; k++) {
        int n = ld16(SAVE + SAVE_JUNK + k * 2);
        for (uint32_t t = 0; t < 4; t++)
            if (ld8(SAVE + SAVE_GEAR + built[t]) & 1) n += ld16(ld32(JUNK_PRICES + t * 4) + k * 2);
        junk += n;
        kinds += n > 0;
    }
    for (int t = 0; t < 4; t++) repaired += ld8(SAVE + SAVE_GEAR + built[t]) & 1;
    if (junk != g_junk || kinds != g_kinds || repaired != g_built) { g_junk = junk; g_kinds = kinds; g_built = repaired; g_serial++; }
    if (junk) unlock(JUNK_ONE);
    if (kinds == 5) unlock(JUNK_KINDS);
    if (junk >= 100) unlock(JUNK_100);
    if (repaired) unlock(REPAIR_ONE);
    if (repaired == 4) unlock(REPAIR_ALL);
    if (gear > 1) unlock(NEW_GEAR);
    if (gear == 41) unlock(ALL_GEAR);
    if (chars == 16) unlock(ALL_CHARS);
    if (g_quiet) {
        g_quiet = 0;
        if (g_quiet_n) {
            char text[96];
            snprintf(text, sizeof text, "This save already earned %d of them.", g_quiet_n);
            ach_push_own(ACH_TOAST_MESSAGE, "Achievements", text, 0);
        }
        g_dirty = 1;
    }
}

/* ---- one race ---- */
static struct {
    int on, over, clean, started, state;
    int kind, track, online, laps, lead, last, shocked, boosted, empty;
    unsigned steps, players;
    int level, top, low, dropped;  /* the gear's level: now, the highest so far, steps below it, a level was lost */
} r;
static uint32_t g_local;
static int g_cup_feet, g_cup_next;  /* a grand prix on Running Gear so far, and its next race */
static int g_cup_sweep;             /* every race of this grand prix won so far */

static int on_shoes(uint32_t p) { return shoes_racer_on(p) || shadow_shoes_racer(p); }

static void win(uint32_t p) {
    int chr = ld8(p + GAME_RACER_CHARACTER), gear = ld8(p + GAME_RACER_GEAR);
    if (!r.online && ld32(GAME_TOP_MODE) > ld32(GAME_HUMAN_COUNT)) unlock(WIN_CPU);
    if (r.track == 15) unlock(GUARDIAN);
    if (r.track >= 1 && r.track <= 16 && r.track != 15 && (r.kind == K_FREE || r.kind == K_CUP) && !r.online) g_p.won |= 1u << r.track;
    for (int i = 0; i < 8; i++)
        if ((g_p.won >> (i + 1) & 1) && (i == 6 || (g_p.won >> (i + 9) & 1))) unlock(PAIR0 + i);
    if (super_shadow_racer(p)) unlock(SUPER_SHADOW);
    if (chr == GAME_CHAR_SUPER_SONIC) { unlock(SUPER_SONIC); chr = 0; }
    if (shoes_racer_on(p)) unlock(SHOES_SONIC);
    if (shadow_shoes_racer(p)) unlock(SHOES_SHADOW);
    if (blaze_row() >= 0 && rs_racer_row(p) == blaze_row()) unlock(SHOES_BLAZE);
    if (chr < 32) g_p.chars |= 1u << chr;
    int n = 0;
    for (uint32_t b = g_p.chars; b; b &= b - 1) n++;
    if (n >= 10) unlock(TEN_CHARS);
    if (gear < 41) {
        uint32_t type = ld8(GAME_GEAR_TABLE + gear * 0x1D0u + 4u);
        if (type < 3 && !on_shoes(p)) g_p.types |= 1u << type;
        if (g_p.types == 7) unlock(THREE_TYPES);
    }
    if (r.laps > 1 && r.lead == r.laps) unlock(LEADER);
    if (r.last) unlock(COMEBACK);
    if (!r.empty) unlock(AIR);
    if (!r.boosted) unlock(NO_BOOST);
    if (r.top > r.level && !r.dropped) unlock(NO_DROP);
}

static void finished(uint32_t p) {
    int place = ld8(p + R_PLACE);
    r.over = 1;
    rt_log("[ach] race over: cup race %d kind %d track %d place %d laps %d%s%s", (int)ld32(GAME_CUP_RACE), r.kind, r.track, place + 1, r.laps, r.online ? " online" : "",
           r.clean ? "" : " (a cheat was on: not counted)");
    if (!r.clean) return;
    unlock(FIRST);
    if (ld32(p + R_RINGS) >= 100) unlock(RINGS);
    if (r.online) {
        unlock(ONLINE);
        if (!place && r.players > 1) unlock(ONLINE_WIN);
        if (r.players >= 8) unlock(ONLINE_FULL);
    } else if (r.kind == K_TIME) {
        unlock(TIME_ONE);
        if (r.track >= 1 && r.track <= 16) g_p.timed |= 1u << r.track;
        if ((g_p.timed & TRACKS_RACE) == TRACKS_RACE) unlock(TIME_ALL);
    } else if (r.kind == K_CUP) {
        int race = (int)ld32(GAME_CUP_RACE);
        if (race == 0) { g_cup_feet = on_shoes(p); g_cup_next = 0; g_cup_sweep = 1; }
        if (race != g_cup_next || !on_shoes(p)) g_cup_feet = 0;
        if (race != g_cup_next || place) g_cup_sweep = 0;
        g_cup_next = race + 1;
        if (race == 4 && g_cup_feet) unlock(ld32(GAME_CUP) ? RUN_CUP2 : RUN_CUP1);
        if (race == 4 && g_cup_sweep) unlock(CUP_SWEEP);
    }
    if (r.kind == K_STORY && (ld32(GAME_HUMAN_COUNT) > 1 || (r.online && r.players > 1))) unlock(STORY_TEAM);
    if (!place && ld32(GAME_TOP_MODE) > 1 && r.kind != K_TIME && r.kind != K_MISSION) win(p);
    g_dirty = 1;
    g_serial++;
}

static void race_step(void) {
    const int phase = (int)ld32(GAME_RACE_PHASE), kind = (int)ld32(GAME_KIND);
    const int online = netplay_in_session();
    const uint32_t p = online ? netplay_local_racer() : GAME_PLAYERS;
    static int seen_phase = -1;
    if (phase != seen_phase && getenv("SR_ACHLOG")) rt_log("[ach] phase %X kind %d track %u", phase, kind, ld32(GAME_TRACK));
    seen_phase = phase;
    /* That value is no "racing" sign: it is 0xE in some races of a cup and something else in others. The racer tells: every
     * race, also the next of a cup and a restart, begins with it lined up (state 1). GAME_TOP_MODE is the number of
     * racers: 1 in the menus, but also in Time Attack and missions. */
    if (GAME_MODE() == GAME_TOP_MODE_MENUS && kind != K_TIME && kind != K_MISSION && kind != K_STORY) {
        if (r.on) store();
        r.on = 0;
        g_local = 0;
        return;
    }
    const int now = p ? ld8(p + R_STATE) : 0;
    if (r.on && now == 1 && r.started) {
        store();
        r.on = 0;
    }
    if (!r.on) {
        if (now != 1) return;
        memset(&r, 0, sizeof r);
        r.on = 1;
    }
    if (!r.started) {  /* on the start line */
        r.clean = ld8(p + R_CPU) == 0 || getenv("SR_ACHTEST");  /* the demo's racers are all the CPU's */
        r.kind = kind;
        r.track = (int)ld32(GAME_TRACK);
        r.online = online;
        r.players = online ? (unsigned)netplay_ports() : 1;
        g_local = p;
        if (now < 2) return;
        r.started = 1;
        r.over = !r.clean;
        rt_log("[ach] race on: kind %d track %d laps %u racers %u%s", kind, r.track, ld32(GAME_LAPS) & 127u, ld32(GAME_TOP_MODE),
               r.clean ? "" : " (not the player's)");
    }
    g_local = p;
    if (r.over || !p) return;
    if (online != r.online) { r.over = 1; return; }  /* the room ended in the middle of the race */
    if (cheating() || mods_data_changes()) r.clean = 0;
    if (r.kind == K_TAG || r.kind == K_SURVIVAL_A || r.kind == K_SURVIVAL_B) {
        r.steps++;
        if (r.steps > 120 && (int32_t)ld32(p + R_AIR) <= 0) r.empty = 1;  /* Tag Mode: the pair's shared air */
        if (!ld32(GAME_OVER)) return;
        const int place = ld8(p + R_PLACE);
        r.over = 1;
        rt_log("[ach] match over: kind %d place %d%s%s", r.kind, place + 1, r.online ? " online" : "", r.empty ? ", air ran out" : "");
        if (r.clean && !r.online) {
            if (r.kind == K_TAG || r.kind == K_SURVIVAL_A) unlock(FIRST);
            if (!place) unlock(r.kind == K_TAG ? TAG : SURVIVAL);
            if (!place && r.kind == K_TAG && !r.empty) unlock(TAG_AIR);
            if (!place && r.kind == K_TAG && on_shoes(p)) unlock(TAG_RUN);
            if (!place && r.kind != K_TAG) unlock(r.kind == K_SURVIVAL_A ? SURV_RACE : SURV_BATTLE);  /* 400 the Race Stage, 500 the Battle Stage [likely: 400 is the kind the list already counts as a race] */
        }
        if (r.clean && r.online && r.players > 1) unlock(r.kind == K_TAG ? TAG_ROOM : SURV_ROOM);
        return;
    }
    const int state = ld8(p + R_STATE), laps = (int)(ld32(GAME_LAPS) & 127u), done = ld8(p + R_LAPS);
    if (state == 26) r.shocked = 1;
    r.steps++;
    if (ld32(p + R_ACTION) & 0x400u) r.boosted = 1;
    if (r.steps > 120 && (int32_t)ld32(p + R_AIR) <= 0) r.empty = 1;
    if (r.steps > 1 && done < laps && !race_phase_finished()) {  /* the finish takes levels 4 and 5 away */
        const int level = lv_level(p);
        if (!r.level) r.level = r.top = level;  /* the one it started with */
        if (level > r.top) r.top = level;
        r.low = level < r.top ? r.low + 1 : 0;
        if (r.low == 5 && !r.dropped) { r.dropped = 1; if (getenv("SR_ACHLOG")) rt_log("[ach] level lost: %d -> %d", r.top, level); }
        if (r.clean && level >= 4) unlock(LEVEL4);
        if (r.clean && level >= 5) unlock(LEVEL5);
    }
    if (r.clean) {
        if (state == 18) unlock(RAIL);
        if (state == 19) unlock(FLY);
        if (state == 16) unlock(DRAFT);
        if ((state == 5 || state == 16) && r.state >= 8 && r.state <= 14 && ld8(p + R_TRICK) == 6) unlock(TRICK_X);  /* landed: back on the ground or in turbulence */
    }
    if (state != r.state && getenv("SR_ACHLOG")) rt_log("[ach] state %d -> %d rank %d place %d laps %d", r.state, state, ld8(p + R_TRICK), ld8(p + R_PLACE) + 1, done);
    r.state = state;
    if (done > r.laps) {
        r.laps = done;
        if (!ld8(p + R_PLACE)) r.lead++;
        const uint32_t racers = ld32(GAME_TOP_MODE);
        if (done == laps - 1) r.last = racers > 3 && ld8(p + R_PLACE) == racers - 1;
    }
    if (laps && done >= laps) finished(p);
}

/* ---- the hooks (patches.txt), on the game thread ---- */
void own_ach_smash(uint32_t player) {
    if (r.on && !r.over && r.clean && g_local && ld8(g_local + 0x1029u) == player) unlock(SMASH);
}
void own_ach_hit(uint32_t attacker) {
    if (r.on && !r.over && r.clean && g_local && attacker == g_local) unlock(KNOCK);
}
void own_ach_start(uint32_t racer) {
    if (r.on && !r.over && r.clean && g_local && racer == g_local && !r.shocked) unlock(START);
}

/* ---- */
void own_ach_init(const char* saves_dir) {
    if (getenv("SR_REPLAY") || getenv("SR_NET") || getenv("SR_PERFTEST")) return;
    snprintf(g_dir, sizeof g_dir, "%s", saves_dir);
    g_on = 1;
}

void own_ach_frame(void) {
    static unsigned tick;
    if (!g_on) return;
    race_step();
    if (netplay_own_save() && ++tick % 30 == 0) look_at_save();
    if (g_dirty && !(r.on && !r.over)) store();  /* not in the middle of a race: a card write can take a moment */
    const char* why = cheating() ? "Paused: something on the Cheats page is on."
                    : mods_data_changes() ? "Paused: a mod that changes the game's rules is on." : "";
    if (why != g_pause) { g_pause = why; g_serial++; }
}

int own_ach_on(void) { return g_on; }
const char* own_ach_title(int number) { return number > 0 && number <= N_DEFS ? k_defs[number - 1].title : NULL; }
unsigned own_ach_serial(void) { return g_serial; }
int own_ach_slot(void) { return g_loaded ? (int)g_slot : 0; }
const char* own_ach_paused(void) { return g_pause; }

static int bits(uint32_t v) { int n = 0; for (; v; v &= v - 1) n++; return n; }

int own_ach_items(AchItem* out, int max) {
    int n = 0;
    if (!g_loaded) return 0;
    for (int pass = 0; pass < 2; pass++)  /* still to get first, then the earned ones */
        for (int i = 0; i < N_DEFS && n < max; i++) {
            const Def* d = &k_defs[i];
            if (!listed(d->id) || has(d->id) != pass) continue;
            AchItem* a = &out[n++];
            memset(a, 0, sizeof *a);
            a->id = (unsigned)d->id;
            a->unlocked = pass;
            snprintf(a->title, sizeof a->title, "%s", d->title);
            snprintf(a->text, sizeof a->text, "%s", d->text);
            a->number = i + 1;
            int have = -1, of = 0;
            if (d->id >= PAIR0 && d->id < PAIR0 + 8 && d->id != PAIR0 + 6) {
                int k = d->id - PAIR0;
                have = (int)(g_p.won >> (k + 1) & 1) + (int)(g_p.won >> (k + 9) & 1), of = 2;
            }
            if (d->id == TIME_ALL) have = bits(g_p.timed & TRACKS_RACE), of = 15;
            if (d->id >= M_STORM && d->id <= M_JET) have = g_missions[d->id - M_STORM], of = d->id == M_JET ? 20 : 40;
            if (d->id == M_GOLD) have = g_missions[3], of = 100;
            if (d->id == JUNK_KINDS) have = g_kinds, of = 5;
            if (d->id == JUNK_100) have = g_junk < 100 ? g_junk : 100, of = 100;
            if (d->id == REPAIR_ALL) have = g_built, of = 4;
            if (d->id == ALL_GEAR) have = g_gear, of = 41;
            if (d->id == ALL_CHARS) have = g_chars, of = 16;
            if (d->id == TEN_CHARS) have = bits(g_p.chars), of = 10;
            if (d->id == THREE_TYPES) have = bits(g_p.types), of = 3;
            if (have >= 0 && !pass) snprintf(a->progress, sizeof a->progress, "%d of %d", have, of);
        }
    return n;
}
