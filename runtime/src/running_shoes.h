/* Running Shoes: one table of every character that has them, one folder of their files, one on/off switch.
 *
 * Adding a character = one row in k_rs[] (running_shoes.c) + a folder running-shoes/<Folder>/ with its files.
 * Its gear is made at start-up like the others (a clone of the skate gear, only that character may pick it).
 *
 * Files (all optional, each is only a picture or an animation: never game state):
 *   running-shoes/<Folder>/shoes.glb       the shoe model (Player Entry card; worn in the race by RS_STYLE_AIR)
 *   running-shoes/<Folder>/skate.rrskate   sampled skating / running clips
 *   running-shoes/<Folder>/drift.rrdrift   drift clips            (RS_STYLE_RUN)
 *   running-shoes/<Folder>/entry.rrmot     Player Entry run loop  (RS_STYLE_RUN)
 *   running-shoes/<Folder>/entry.rrprofile its camera / placement  (RS_STYLE_RUN)
 *   running-shoes/<Folder>/boost-aura.glb  boost shell            (RS_STYLE_RUN)
 *   running-shoes/<Folder>/shoes.rrjets    flame points           (RS_STYLE_AIR)
 * Looked up in: every enabled mod's running-shoes/<Folder>/ (the mod listed last wins), then the game folder's
 * running-shoes/<Folder>/, then the file's name from before the folder existed (older installs). */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    RS_STYLE_RUN = 0,  /* runs on foot with his own sampled clips (Sonic) */
    RS_STYLE_AIR = 1,  /* the native skate rig with a worn shoe model (Shadow's Air Shoes) */
};

typedef struct {
    int character;          /* GAME_CHAR_* */
    const char* folder;     /* running-shoes/<folder>/ */
    const char* gear_name;  /* shown in menus and logs, and the Player Entry card's name */
    const char* description;  /* the card's Information box: the game's font, its own line breaks, four lines fit */
    int style;              /* RS_STYLE_* */
    const char* clips;      /* NULL, or the folder whose files are used where this row's own folder has none */
} RsChar;

/* The whole Running Gear category against the skate gear it is cloned from (user, 2026-12-24): every stat of the racer
 * and everything he pays in air, in percent. Every row of k_rs[] gets it, so an added character has it by itself.
 * Game state: a change here needs a new NET_COMPAT (net_compat.h). Applied in shoes_gear.c rs_stats_built. */
enum { RS_STAT_PERCENT = 110, RS_AIR_PERCENT = 120,
       /* two seconds (120 steps) of boost, in percent of the level's tank (user, 2026-12-24: hold to boost, as in Sonic
        * Frontiers): a full bar lasts four and a half seconds at every level (33 %, six seconds, was too cheap: user, same
        * day). 44 % (four and a half seconds) drained too fast: 37 %, about five and a half seconds (user, later that
        * day). Computer racers buy the two seconds at once */
       RS_BOOST_TANK_PERCENT = 41 };  /* 41 %: 4.9 seconds (user, that night: 5.5 was a little long) */

#define RS_MAX 2  /* rows with a card slot in game memory (shoes_gear.c); more rows need more slots there */

#define RS_ROWS 6  /* rows in all: the table's and those added characters bring (rs_add_row) */

int rs_count(void);
/* An added character's Running Shoes (char_slots.c, character.ini running_shoes = <gear name>): one more row, before
 * the game's tables are extended (rel_moves_linked). Returns the row, -1 = no room. Strings are copied. */
int rs_add_row(int character, const char* folder, const char* gear_name, const char* description, int style, const char* clips);
int rs_row_added(int row);                /* 1 = a row of an added character */
const RsChar* rs_row(int row);
int rs_row_of_character(int character);  /* -1 = no Running Shoes */
int rs_row_of_gear(uint32_t gear);        /* shoes_gear.c: -1 = another gear */
int rs_racer_row(uint32_t racer);         /* shoes_gear.c: the racer's own Running Shoes row, -1 = not on them */

/* the first place a file of this row is found, or NULL */
const char* rs_path(int row, const char* file, char* buf, size_t n);
FILE* rs_fopen(int row, const char* file);

/* the Running Shoes switch, decided once at start-up (settings, forced on online and in recordings) */
int rs_enabled(void);

#ifdef __cplusplus
}
#endif
