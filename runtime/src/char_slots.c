/* Character slots: added characters as real roster entries with their own character ids (docs/notes/custom-characters.md,
 * "Character slots"; design: notes/roster.md "Recommended design", approved 2026-11-14).
 *
 * Each added character (characters/<Name>/character.ini, in an enabled mod or beside the game) gets its own id from
 * 17 up, held in the racer like any native id (+0xBA). Every byte load of a racer's id goes through char_id_seen()
 * (the recompiler routes them, config char_slots.txt): loads listed there as "real" see the added id; every other
 * load sees the character's base id. So everything not yet grown for added ids (animation slots, per-character
 * tables, special cases) behaves exactly as for the base character (roster design point 2, "inherit from a base"),
 * and nothing ever reads past the end of a 17-row table. Each table grown for added ids makes its readers "real".
 *
 * Grown so far: the character info table (moved, config moves.txt): the added character's row is its base's row with
 * its own file letter. Files: P<letter><gear>[M] = the character's own racer pack completed per gear from the base's
 * pack on the player's disc (racer_pack.c), served from the virtual disc (mods.c). Animation sets P<letter>O/B/P/S:
 * aliases of the base's own sets (the game names them after the model file's letter; without them the race load
 * waits forever, PC test 2026-12-19).
 *
 * character.ini:
 *   [character]
 *   name = Blaze          ; shown name (later: Player Entry, results)
 *   base = Amy            ; native character whose skeleton, animations and (for now) statistics it uses
 *   pack = PA00           ; its racer pack in this folder (packed or unpacked)
 *   rebind = 28:9         ; optional, repeatable: meshes on node 28 follow node 9 (see racer_pack.c)
 *   card = card.png       ; optional (this is the default): the Player Entry card picture, any size (shown square)
 *   full_name = Blaze the Cat  ; optional: the card's name plate (default: name), shown in capitals
 *   name_color = B060E0   ; optional: the plate's letter colour (default: the card picture's strongest colour)
 *   order = 2             ; optional: place on the added characters' grid page (lower first; then by name)
 *   face = 30 20 37 30    ; optional: where the face is on the card picture (x y w h in percent): grid tile and
 *                         ; results face are cut from it (default: guessed from the top of the figure)
 *   tile = tile.png       ; optional: a ready grid tile picture instead
 * Test switch until the select screen lists added characters: SR_CHARSLOT=<racer>:<Name>[@frame] (sets the racer's id). */
#include <dirent.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "game_addrs.h"
#include "racer_pack.h"
#include "recomp_table.h"
#include "running_shoes.h"
#include "runtime.h"
#include "voice_bank.h"

#define FIRST_ADDED 17
#define BOARDLESS "NB"          /* P<letter>NB[M]: a racer file without its board, for gears with their own model */
#define MAX_ADDED 15            /* ids 17..31: the moved info table has 32 rows */
#define INFO_TABLE 0x819C4CC0u  /* character info, 0x20 bytes per id (+3 file letter) */
#define INFO_ROW 0x20u
#define RACERS 0x81A0D740u
#define RACER_SIZE 0x1080u
/* voice file tables (Japanese, English): 0x1C bytes per id {file name[16], header size, data size, 0}; REL .data
 * offsets (the REL cannot be replaced, so these are fixed) */
#define VOICE_ROW 0x1Cu
static const uint32_t k_voice_tables[2] = {0x819E9CE0u, 0x819E9EBCu};
static const uint32_t k_voice_rel[2] = {0x12220u, 0x123FCu};

typedef struct {
    char name[32], dir[512], pack[64];
    char silent[2][16];  /* voice = none: the silent copies of the base's banks (file names on the virtual disc) */
    char default_gear[48];
    uint64_t no_gears;      /* gear ids never offered to it (character.ini no_gears) */
    int no_gears_set;
    int base, id, voice_none, gltf, unavailable;
    int type;                   /* -1: the base's; 0 speed, 1 fly, 2 power (info +0, +1) */
    int stars[4][3], has_stars[4];  /* dash, limit, power, cornering per gear level (info +0x10.. +0x1F) */
    float camera, speed;
    int has_camera, has_speed;
    char letter;
    RacerRebind rebind[8];
    int nrebind;
    char card[64];          /* Player Entry picture (PNG in the folder; default card.png) */
    uint8_t* card_px;       /* its pixels (RGBA), loaded on first use */
    int card_w, card_h, card_tried, card_sprite;
    char full_name[48];     /* the card's name plate (default: name), shown in capitals */
    uint8_t* name_px;       /* the plate, rendered once from the menu font */
    int name_sprite;
    int order;              /* place on the added characters' grid page (then by name); ids follow it */
    char tile[64];          /* grid tile picture (default: the face cut from the card picture) */
    char map_icon[64];      /* map_icon = <png>: its marker on the course map (default map-icon.png; none: its base's) */
    int map_rect;           /* 1 = it has a cell of its own on the face sheet (MAP_RECTS) */
    float face[4];          /* face = x y w h, in percent of the card picture (default: found from its top) */
    int has_face;
    uint32_t name_color;    /* name_color = RRGGBB: the name plate's letters (default: from the card picture) */
    int has_name_color;
    char files[64];         /* files = <folder>: the character's own native racer files (P?<suffix>: 00, 70-75, O, S, B,
                             * P, X, CB, CO ...), as on a Riders-format disc; used as they are under its letter */
    uint8_t own_set[26];    /* the set letters its files folder brings (P?<letter>) */
    int boost_pass;         /* boost_pass = <level 1-3>: from that gear level its boost goes through rivals and still hits them */
    int boost_snd, attack_snd[3];  /* boost_sound, attack_sound_<1-3> = <file.wav> [, <gain dB>]: voice_bank.c handles */
    char shoes_model[48];   /* running_shoes_model = <folder in the character's>: character.glb + motion-map.ini drawn on the Shoes */
    int shoes_model_ok;     /* that folder has a character.glb */
    char shoes_wear[64];    /* running_shoes_model_body = <pack>: the model is only WORN (footwear): the game draws this body
                             * (the character's without what the model replaces) and our renderer the model over it */
    int shoes_wear_ok;      /* that body was made (P<l>97) */
    int shoes_wear_keep;    /* running_shoes_model_keep = <node>: of that game-drawn body only the parts on this node of
                             * the racer skeleton show (9: the head, so the face still animates); 0 = all of it */
    uint8_t has_model[100]; /* it has a racer file for this gear model (P<letter><model>); all 0: not made here */
    char flight_model[48];  /* flight_model = <folder in the character's>: the figure it becomes while it flies off a
                             * flight ramp on its Running Shoes (character.glb with a looping clip, motion-map.ini) */
    int flight_ok;          /* that folder has a character.glb */
    char super_model[48], super_name[32];  /* super_model = <folder in the character's>, <name>: the special ability of its Running
                             * Gear (gear_ability.c): character.glb + motion-map.ini, the figure it turns into (emerald_form.c),
                             * emeralds.rrgems, the gems it carries, ability-card.png */
    int super_ok;           /* that folder is complete */
    char smash_dir[48], smash_name[32];  /* smash = <folder in the character's>, <name>: the Psycho Smash of its Running Gear (chaos_shadow.c) */
    char dash_name[32];     /* teleport_dash = <the same folder>, <name>: its Teleport Dash */
    int smash_ok, dash_ok;
    char tornado_dir[48], tornado_name[32];  /* tornado = <folder>, <name>: its Axel Tornado (chaos_shadow.c) */
    int tornado_ok;
    int steps[6], nsteps, step_was, gear_boost, gear_loop;  /* running_shoes_steps = <name of steps/<name>-1..6.wav>, <dB>; running_shoes_boost = <start.wav>, <loop.wav>, <dB> */
    int no_spinball;        /* spinball = no: it never curls up (start charge, jumps on the Shoes) and has no spin sound */
    int shoes_types;        /* running_shoes_type = fly | power | speed ...: type flags its Running Shoes add (+0xBD0) */
    char shoes_name[48], shoes_pack[64], shoes_clips[32];  /* running_shoes = <gear name>, running_shoes_pack, running_shoes_clips */
    int base_start;         /* running_shoes_start = base: on its Running Gear it walks to the start line as the base racer does on skates */
    float shoes_size;       /* running_shoes_size = <size>: how large its Shoes model is drawn, 1 = as it is */
    float glide[2];         /* running_shoes_glide = <from> <to>: km/h in which its run turns into the last gait (a glide wants it quick) */
    float shoes_fill;       /* running_shoes_picture = <size>: of that picture, 1 = as the others' */
    uint8_t *shoes_pic_px, *shoes_label_px;  /* its Running Shoes' card: shoes-card.png, else shoes.glb drawn; the name */
    int shoes_pic_w, shoes_pic_h, shoes_card_tried, shoes_pic_sprite, shoes_label_sprite;
    float* shoes_rest;      /* <running_shoes_pack>'s .rest beside it: 71 inverse bind matrices of the skeleton its clips were made on */
    int shoes_row;          /* its Running Shoes row (running_shoes.c), -1 = none */
    int boost_level;        /* boost_level = <1-3>: boost_effect and boost_sound only from that gear level (default 1) */
    int boost_fx;           /* boost_effect = fire: 2 (a cone of flame round the racer while it boosts); psychic: 1 (the attack's cyan
                             * light); with boost_level = 4 only on its Running Shoes */
    int attack_fx;          /* attack_effect = psychic: 1 (a cyan aura on the attacker and on the racer it hits) */
    uint8_t* tile_px;
    int tile_sprite;
} Added;

static Added g_added[MAX_ADDED];
static int g_nadded;
static uint8_t g_base_of[256];  /* id -> the id loads see unless they are "real" */

/* ---- added Extreme Gear (gear/<Name>/gear.ini): rows appended to the moved gear table after the game's own gears and
 * the Running Shoes (shoes_gear.c), as the Shoes add theirs. gear.ini: name, kind = board or bike (bike_gear.c),
 * stats_from = <gear id> (its record is copied: statistics and the model it shows), riders = all (or a list of
 * character ids), available = yes|no, list = first (it comes before the game's gears in its riders' gear list,
 * several in name order: char_slots_gear_step), boost = running-gear (a boost on it is drawn and heard as a boost
 * on its rider's Running Gear: char_slots_gear_boost), trails = <x> <y> <z> (where its two trail lights start, one on
 * each side at x and -x, in gear.glb's own coordinates: gear_trails). Record byte +5 is both the gear's status flag (ownership, kept in memory) and
 * the model number in racer file names (P<l><nn>): file names with an added gear's number read the stats_from gear's. */
#define GEAR_TABLE 0x819EA240u
#define GEAR_REC 0x1D0u
#define GEAR_SELECTOR 0x819D55F8u   /* Player Entry gear list: (u16 flag, s16 character) */
#define GEAR_FLAGS 0x819D38B0u      /* u8 per gear id: its flag */
#define GEAR_STATUS 0x81AAD348u     /* u8 per flag: bit 0 owned */
#define MAX_GEARS 16
typedef struct {
    char name[48], dir[512];
    int stats_from, kind, id, flag, from_model;
    uint32_t own_files;        /* a bike: the characters (by id) with a file of the copied bike without it */
    int glb;  /* it has its own model (gear.glb, drawn by the custom gear renderer): racers load their boardless file */
    char card[64];           /* card = <png>: the gear card's picture (default: rendered from gear.glb) */
    uint8_t *card_px, *label_px;
    int card_w, card_h, card_tried, card_sprite, label_sprite, label_w, label_h;
    uint32_t riders;
    int restricted;            /* riders = a list: only those characters (native ids in `riders`, added ones by name) */
    int first;                 /* list = first: before the game's gears in its riders' Player Entry gear list */
    int second;                /* list = second: right after the gear the list opens on, where a Running Gear stands (gear_running) */
    int trails;                /* trails = x y z: its own places for the two trail lights; none: it has no trail lights (-1) */
    float trail[3];
    float speed;               /* speed = <factor>: its top speed and boost, that much of the copied gear's */
    char ability_dir[32], ability_name[32];   /* ability = <folder in the gear's>, <name>: its special ability (homing_missiles.h) */
    int rg_boost;              /* boost = running-gear: a boost on it looks and sounds like a Running Gear boost */
    char rider_names[96];      /* ",Name,Name," of added characters in the list */
} AddedGear;
static AddedGear g_gears[MAX_GEARS];
static int g_ngears, g_gear_last = 42;  /* the Player Entry cycler's last gear id (shoes_gear.c's imm.txt value) */

static const char* const k_names[17] = {"Sonic", "Tails", "Knuckles", "Amy", "Jet", "Storm", "Wave", "Eggman", "Cream",
                                        "Rouge", "Shadow", "Super Sonic", "NiGHTS", "AiAi", "Ulala", "E-10000G",
                                        "E-10000R"};
static const char k_letters[] = "STKAJMWECRDP012ZO";  /* native file letters by id (info table +3) */

/* site: the load's address. SR_IDSITES=1 (research): each site that reads an added character's id is logged once
 * with the game mode, to find the reads a screen uses (the ones to make real in char_slots.txt). */
static int g_select_racer = -1;
uint32_t char_id_seen(uint32_t id, uint32_t ea, uint32_t site) {
    /* only an added character's id is translated: every other value (the game's 0xFF "none" too) is the game's own */
    if (id < FIRST_ADDED || id >= FIRST_ADDED + (uint32_t)g_nadded || ea - (RACERS + 0xB0u) >= 8u * RACER_SIZE) return id;
    switch (site) {  /* Player Entry: the id fetched for the game's own "selected" line (f_8193FA1C, kind 6) */
    case 0x8193DFD4u: case 0x8193E160u: case 0x8193E280u: case 0x8193E2D8u:
    case 0x8193E8F4u: case 0x8193EAD0u: case 0x8193EBF0u: case 0x8193EC48u:
        g_select_racer = (int)((ea - RACERS) / RACER_SIZE);  /* char_slots_mute_select plays the character's own */
        break;
    default: break;
    }
    static int log = -1;
    if (log < 0) log = getenv("SR_IDSITES") != NULL;
    if (log) {
        static uint32_t seen[512];
        static int n;
        int k = 0;
        while (k < n && seen[k] != site) k++;
        if (k == n && n < 512) {
            seen[n++] = site;
            rt_log("[idsite] %08X reads id %u (racer %u +0x%X), mode %u phase %X step %u", site, id,
                   (ea - RACERS) / RACER_SIZE, (ea - RACERS) % RACER_SIZE, GAME_MODE(), ld32(GAME_RACE_PHASE),
                   ld32(0x8021BB64u));
        }
    }
    return g_base_of[id];
}

int char_slots_count(void) { return g_nadded; }

/* A room whose machines do not all have the same added characters races without them (user's release, 2026-12-25):
 * the third row and its cursor are menu state, which runs in lockstep, and a racer with an id another machine does
 * not know ended the session ("the games no longer matched", reproduced: the host picks Silver, the guest has no
 * Silver). netplay.c compares char_slots_roster_sig() of every machine in the handshake; while netplay_added_off()
 * is 1 Player Entry has the game's own two rows, on every machine alike. */
int netplay_added_off(void);
static int room_off(void) { return netplay_added_off(); }
static uint32_t sig_file(uint32_t h, const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return h * 16777619u ^ 0xFFu;
    static uint8_t buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        for (size_t i = 0; i < n; i++) h = (h ^ buf[i]) * 16777619u;
    fclose(f);
    return h;
}
/* what this machine's added characters are: names, ids, settings files and body packs (0: none). The same number
 * on two machines = the same characters, built from the same files. */
uint32_t char_slots_roster_sig(void) {
    static uint32_t sig;
    static int done;
    if (done) return sig;
    done = 1;
    if (!g_nadded) return sig = 0;
    uint32_t h = 2166136261u;
    for (int i = 0; i < g_nadded; i++) {
        const Added* a = &g_added[i];
        char p[700];
        for (const char* s = a->name; *s; s++) h = (h ^ (uint8_t)(*s | 0x20)) * 16777619u;
        h = (h ^ (uint32_t)a->id) * 16777619u;
        snprintf(p, sizeof p, "%s/character.ini", a->dir);
        h = sig_file(h, p);
        if (a->pack[0]) {
            snprintf(p, sizeof p, "%s/%s", a->dir, a->pack);
            h = sig_file(h, p);
        }
    }
    return sig = h ? h : 1;
}
/* The same for added gears (2026-12-27). A gear list is stepped through in lockstep, and a gear only some machines have
 * (or that comes first in only their lists: gear.ini list = first) makes the same stick press land on another gear
 * there; the race then loads apart ("the games no longer matched": the PC's Shadow on Black Shot II, the PS5's on gear
 * 37). netplay.c compares this number too; while netplay_gears_off() is 1 no list offers an added gear, on every
 * machine alike. Only gears one of the game's own characters may ride count: the others belong to added characters,
 * which a room has or has not by itself. The ids need not agree. */
int netplay_gears_off(void);
int netplay_gear_order(void);
static int gear_counts(const AddedGear* g) { return !g->restricted || g->riders; }
uint32_t char_slots_gear_sig(void) {
    static uint32_t sig;
    static int done;
    if (done) return sig;
    done = 1;
    uint32_t h = 2166136261u;
    int n = 0;
    for (int i = 0; i < g_ngears; i++) {  /* in name order, as they are listed */
        const AddedGear* g = &g_gears[i];
        if (!gear_counts(g)) continue;
        n++;
        for (const char* s = g->name; *s; s++) h = (h ^ (uint8_t)(*s | 0x20)) * 16777619u;
        const uint32_t v[] = {(uint32_t)g->stats_from, g->riders, (uint32_t)(g->first != 0), (uint32_t)(g->restricted != 0)};
        for (int k = 0; k < 4; k++) h = (h ^ v[k]) * 16777619u;
    }
    return sig = n ? (h ? h : 1) : 0;
}
/* the names of those gears, for the player's message: the i-th, NULL past the last */
const char* char_slots_gear_shared(int i) {
    for (int k = 0; k < g_ngears; k++)
        if (gear_counts(&g_gears[k]) && i-- == 0) return g_gears[k].name;
    return NULL;
}
/* the attack effect of the added character with this id (character.ini attack_effect): 0 none, 1 psychic */
/* 1 = this racer's boost attack passes through its rival at the racer's current gear level (character.ini boost_pass) */
int char_slots_boost_pass(uint32_t racer) {
    const int id = ld8(racer + 0xBAu);
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].id == id) return g_added[i].boost_pass > 0 && (int)ld8(racer + 0x102Eu) + 1 >= g_added[i].boost_pass;
    return 0;
}
/* patches.txt 818F2458 (the racer's stats are set up, r3 = racer): the type read from the character's info row
 * (0 speed, 1 fly, 2 power) becomes the racer's type flag +0xBD0, together with the types its gear adds. An added
 * character reads its base's row there: give its own type (character.ini type). */
/* patches.txt 818F2470 (the type flags are made: 1 speed, 2 fly, 4 power, the gear's own added): the types an added
 * character's Running Shoes give it (character.ini running_shoes_type) */
uint32_t char_slots_gear_types(uint32_t racer, uint32_t flags) {
    int rs_row_of_gear(uint32_t gear);
    if (racer < RACERS || (racer - RACERS) % RACER_SIZE || (racer - RACERS) / RACER_SIZE >= 8u) return flags;
    int shadow_shoes_racer(uint32_t racer);
    if (shadow_shoes_racer(racer)) {  /* Shadow on his Shoes flies too (user, 2026-12-24) */
        rt_log("[shoes] Shadow's Shoes: type flags %X -> %X", flags, flags | 2u);
        return flags | 2u;
    }
    const int id = ld8(racer + 0xBAu);
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].id == id && g_added[i].shoes_types && g_added[i].shoes_row >= 0 && rs_row_of_gear(ld8(racer + 0xBB)) == g_added[i].shoes_row) {
            rt_log("[chars] %s on its Running Shoes: type flags %X -> %X", g_added[i].name, flags, flags | (uint32_t)g_added[i].shoes_types);
            return flags | (uint32_t)g_added[i].shoes_types;
        }
    return flags;
}
uint32_t char_slots_type(uint32_t racer, uint32_t type) {
    if (racer < RACERS || (racer - RACERS) % RACER_SIZE || (racer - RACERS) / RACER_SIZE >= 8u) return type;
    const int id = ld8(racer + 0xBAu);
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].id == id && g_added[i].type >= 0) {
            if ((uint32_t)g_added[i].type != type) rt_log("[chars] %s: type %d (its base's is %u)", g_added[i].name, g_added[i].type, type);
            return (uint32_t)g_added[i].type;
        }
    return type;
}
/* patches.txt 8199E984 (the spoken line of a racer from the game's voice archive, 51 lines per character, e.g. at the
 * finish): 1 = this racer is an added character, whose base's line must not play (its own comes from voices/<Name>/) */
int char_slots_added_racer(uint32_t racer) {
    if (racer < RACERS || (racer - RACERS) % RACER_SIZE || (racer - RACERS) / RACER_SIZE >= 8u) return 0;
    const int id = ld8(racer + 0xBAu);
    for (int i = 0; i < g_nadded; i++) if (g_added[i].id == id) return 1;
    return 0;
}
/* the boost effect of this racer now: its character's boost_effect while it boosts with air left, at boost_level or above */
static int boost_fx_now(const Added* a, uint32_t racer) {
    int rs_row_of_gear(uint32_t gear);
    /* on its own Running Shoes the effect belongs to every boost, whatever the level */
    const int on_shoes = a->shoes_row >= 0 && rs_row_of_gear(ld8(racer + 0xBBu)) == a->shoes_row;
    return (ld32(racer + 0xA28u) & 0x400u) && ld32(racer + 0x984u) != 0 && (on_shoes || (int)ld8(racer + 0x102Eu) + 1 >= a->boost_level);
}
/* 1 = a character of fire (character.ini boost_effect = fire), whatever it is doing */
int char_slots_fire_character(uint32_t racer) {
    const int id = ld8(racer + 0xBAu);
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].id == id) return g_added[i].boost_fx == 2;
    return 0;
}
/* 1 = this racer's character never turns into a spin ball (character.ini spinball = no) */
int char_slots_no_spinball(uint32_t racer) {
    int excalibur_look(uint32_t racer);  /* nor does Sonic with Excalibur: he has the sword (user, 2026-12-27) */
    if (excalibur_look(racer)) return 1;
    const int id = ld8(racer + 0xBAu);
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].id == id) return g_added[i].no_spinball;
    return 0;
}
/* 1 = this racer's character brings a boost effect of its own (so the Running Shoes' shared one is not drawn too) */
int char_slots_own_boost_fx(uint32_t racer) {
    const int id = ld8(racer + 0xBAu);
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].id == id) return g_added[i].boost_fx != 0;
    return 0;
}
static int racer_in_flight_form(int racer, const Added* a);
int char_slots_boost_fx(uint32_t racer) {
    const int id = ld8(racer + 0xBAu);
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].id == id) {
            /* in its flight form the character's fire is round it all the way (user, 2026-12-23) */
            if (g_added[i].boost_fx && racer >= RACERS && racer_in_flight_form((int)((racer - RACERS) / RACER_SIZE), &g_added[i])) return g_added[i].boost_fx;
            return g_added[i].boost_fx && boost_fx_now(&g_added[i], racer) ? g_added[i].boost_fx : 0;
        }
    return 0;
}
/* how strong the psychic light round a racer is that floats on its own Running Gear (boost_effect = psychic; Silver; user,
 * 2026-12-29): 0 none, up to 130 at full speed, over the road and in the air. His boost has the full light (boost_fx above). */
int char_slots_float_light(uint32_t racer) {
    int rs_row_of_gear(uint32_t gear);
    const int id = ld8(racer + 0xBAu), state = ld8(racer + 0x1034u);
    for (int i = 0; i < g_nadded; i++) {
        const Added* a = &g_added[i];
        if (a->id != id || a->boost_fx != 1) continue;
        if (a->shoes_row < 0 || rs_row_of_gear(ld8(racer + 0xBBu)) != a->shoes_row || state < 5 || state == 0x15 || state == 0x16) return 0;
        const uint32_t bits = ld32(racer + 0xAACu);
        float v;
        memcpy(&v, &bits, 4);
        v = (fabsf(v) * 216.0f - 100.0f) / 60.0f;  /* he takes off between 110 and 165 km/h (rr_run.c spd_sprint) */
        return v <= 0 || v != v ? 0 : v >= 1 ? 130 : 40 + (int)(v * 90.0f);
    }
    return 0;
}
/* rr_anim.c: the inverse bind matrices (71 x 12 floats) an added character's Running Shoes clips are read against,
 * NULL = the model's own */
/* an added character's own running clips: skate.rrskate in its Running Shoes model's folder (as running-shoes/Sonic/'s, on Sonic's
 * joints); without the file it runs with Sonic's. Returns the character's place in the list (0..), -1 = none. */
/* rr_anim.c: how large its Shoes model is; the speeds of its last gait (0 = the usual ones) */
float char_slots_shoes_size(uint32_t racer) {
    const int id = ld8(racer + 0xBAu);
    for (int i = 0; i < g_nadded; i++) if (g_added[i].id == id) return g_added[i].shoes_size > 0.3f && g_added[i].shoes_size < 3.0f ? g_added[i].shoes_size : 1.0f;
    return 1.0f;
}
int char_slots_glide(uint32_t racer, float* from, float* to) {
    const int id = ld8(racer + 0xBAu);
    for (int i = 0; i < g_nadded; i++) if (g_added[i].id == id && g_added[i].glide[1] > g_added[i].glide[0]) { *from = g_added[i].glide[0]; *to = g_added[i].glide[1]; return 1; }
    return 0;
}
/* a file beside its running clips: rr_run.c's whole-body moves */
int char_slots_own_moves(uint32_t racer, char* path, size_t n) {
    char p[700];
    int char_slots_own_clips(uint32_t r, char* out, size_t m);
    const int i = char_slots_own_clips(racer, p, sizeof p);
    if (i < 0) return -1;
    char* cut = strrchr(p, '/');
    if (!cut) return -1;
    if (path) snprintf(path, n, "%.*s/moves.rrflight", (int)(cut - p), p);
    return i;
}
/* its own move before the countdown, beside those too: intro.rrflight, intro.wav. 0 = none */
int char_slots_own_intro(uint32_t racer, const char* file, char* path, size_t n) {
    if (char_slots_own_moves(racer, path, n) < 0) return 0;
    char* cut = strrchr(path, '/');
    if (!cut) return 0;
    snprintf(cut + 1, n - (size_t)(cut + 1 - path), "%s", file);
    struct stat st;
    return stat(path, &st) == 0;
}
int char_slots_own_clips(uint32_t racer, char* path, size_t n) {
    static signed char there[MAX_ADDED];  /* 0 not looked for, 1, -1 */
    const int id = ld8(racer + 0xBAu);
    for (int i = 0; i < g_nadded; i++) {
        const Added* a = &g_added[i];
        if (a->id != id || !a->shoes_model[0]) continue;
        char p[700];
        snprintf(p, sizeof p, "%s/%s/skate.rrskate", a->dir, a->shoes_model);
        if (!there[i]) { FILE* f = fopen(p, "rb"); there[i] = f ? 1 : -1; if (f) fclose(f); }
        if (there[i] < 0) return -1;
        if (path) snprintf(path, n, "%s", p);
        return i;
    }
    return -1;
}
const float* char_slots_shoes_rest(uint32_t racer) {
    const int id = ld8(racer + 0xBAu);
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].id == id) return g_added[i].shoes_rest;
    return NULL;
}
int char_slots_attack_fx(int id) {
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].id == id) return g_added[i].attack_fx;
    return 0;
}
const char* char_slots_name(int id) {
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].id == id) return g_added[i].name;
    return id >= 0 && id < 17 ? k_names[id] : "";
}
int char_slots_base(int id) { return id >= 0 && id < 256 ? g_base_of[id] : id; }

/* the added character a racer (0-7) is, by its stored id; NULL for a native character */
static const Added* racer_added(int racer) {
    if (racer < 0 || racer >= 8) return NULL;
    uint32_t id = ld8(RACERS + (uint32_t)racer * RACER_SIZE + 0xBA);
    for (int i = 0; i < g_nadded; i++)
        if ((uint32_t)g_added[i].id == id) return &g_added[i];
    return NULL;
}
/* render = gltf: our renderer draws this racer (custom_racer.c); the character's name / folder for its files */
/* On its Running Shoes a character may wear another model (running_shoes_model): our renderer draws that one, on the
 * skeleton as the Shoes pose it; the name is then "<Name>/<folder>" (a folder under characters/). */
static int racer_on_shoes_model(int racer, const Added* a) {
    int rs_row_of_gear(uint32_t gear);
    return a && a->shoes_row >= 0 && a->shoes_model_ok && !ld32(0x8021C1ACu) /* not in the menus */ &&
           rs_row_of_gear(ld8(RACERS + (uint32_t)racer * RACER_SIZE + 0xBB)) == a->shoes_row;
}
/* On its Running Shoes, flying off a flight ramp (state 0x13), a character may become another figure (flight_model) */
static int racer_in_super_form(int racer, const Added* a) {
    int rr_emerald_age(uint32_t racer);
    return a && a->super_ok && racer_on_shoes_model(racer, a) && rr_emerald_age(RACERS + (uint32_t)racer * RACER_SIZE) >= 54 /* EMERALD_GOLD */;
}
static int racer_in_flight_form(int racer, const Added* a) {
    int rs_row_of_gear(uint32_t gear);
    const uint32_t r = RACERS + (uint32_t)racer * RACER_SIZE;
    return a && a->flight_ok && a->shoes_row >= 0 && !ld32(0x8021C1ACu) && ld8(r + 0x1034u) == 0x13u &&
           rs_row_of_gear(ld8(r + 0xBB)) == a->shoes_row && !racer_in_super_form(racer, a);
}
int registry_flight_form(int racer) { const Added* a = racer_added(racer); return racer_in_flight_form(racer, a); }
/* 1 = an added character with a form of its own (super_model); the folder's file of that name (gear_ability.c, gx_emeralds.h) */
int registry_super(int racer) { const Added* a = racer_added(racer); return a && a->super_ok; }
int registry_super_file(int racer, const char* file, char* out, size_t n) {
    const Added* a = racer_added(racer);
    if (!a || !a->super_ok) return 0;
    snprintf(out, n, "%s/%s/%s", a->dir, a->super_model, file);
    return 1;
}
const char* registry_super_of_row(int row, char* picture, size_t n) {
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].super_ok && row >= 0 && g_added[i].shoes_row == row) {
            if (picture) snprintf(picture, n, "%s/%s/ability-card.png", g_added[i].dir, g_added[i].super_model);
            return g_added[i].super_name;
        }
    return NULL;
}
/* the Psycho Smash of an added character's Running Gear: its name and picture; a file of its folder (the first character's that has one) */
const char* registry_smash_of_row(int row, char* picture, size_t n) {
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].smash_ok && row >= 0 && g_added[i].shoes_row == row) {
            if (picture) snprintf(picture, n, "%s/%s/ability-card.png", g_added[i].dir, g_added[i].smash_dir);
            return g_added[i].smash_name;
        }
    return NULL;
}
const char* registry_dash_of_row(int row, char* picture, size_t n) {
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].dash_ok && row >= 0 && g_added[i].shoes_row == row) {
            if (picture) snprintf(picture, n, "%s/%s/dash-card.png", g_added[i].dir, g_added[i].smash_dir);
            return g_added[i].dash_name;
        }
    return NULL;
}
const char* registry_tornado_of_row(int row, char* picture, size_t n) {
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].tornado_ok && row >= 0 && g_added[i].shoes_row == row) {
            if (picture) snprintf(picture, n, "%s/%s/ability-card.png", g_added[i].dir, g_added[i].tornado_dir);
            return g_added[i].tornado_name;
        }
    return NULL;
}
const char* registry_tornado_file(const char* file, char* out, size_t n) {
    out[0] = 0;
    for (int i = 0; i < g_nadded; i++) if (g_added[i].tornado_ok) { snprintf(out, n, "%s/%s/%s", g_added[i].dir, g_added[i].tornado_dir, file); break; }
    return out;
}
/* a foot comes down (rr_anim.c, its own running clips): only people are heard, and nobody in a boost, where the fire is louder */
void char_slots_step(uint32_t racer, float kmh) {
    const int id = ld8(racer + 0xBAu), r = (int)((racer - RACERS) / RACER_SIZE);
    if (ld8(racer + 0xBCu)) return;
    for (int i = 0; i < g_nadded; i++) {
        Added* a = &g_added[i];
        if (a->id != id || !a->nsteps || kmh < 4.0f) continue;
        a->step_was = (a->step_was + 1 + (int)(ld32(0x8021BB64u) * 7u % (uint32_t)(a->nsteps > 2 ? a->nsteps - 1 : 1))) % a->nsteps;  /* never the same one twice */
        voice_bank_sound(r, a->steps[a->step_was], 1);
    }
}
const char* registry_smash_file(const char* file, char* out, size_t n) {
    out[0] = 0;
    for (int i = 0; i < g_nadded; i++) if (g_added[i].smash_ok || g_added[i].dash_ok) { snprintf(out, n, "%s/%s/%s", g_added[i].dir, g_added[i].smash_dir, file); break; }
    return out;
}
/* shoes_gear.c: which added character's Running Gear shows with this picture on a card (its row; -1 none), and its two sprites */
int registry_shoes_card(int slot, int row, int* pic, int* name) {
    for (int i = 0; i < g_nadded; i++) {
        const Added* a = &g_added[i];
        if (a->shoes_row < 0 || a->shoes_pic_sprite <= 0 || (slot >= 0 ? a->shoes_pic_sprite != slot : a->shoes_row != row)) continue;
        *pic = a->shoes_pic_sprite; *name = a->shoes_label_sprite;
        return a->shoes_row;
    }
    return -1;
}
/* An added gear with a special ability of its own: its row for the ability list is 100 + its number (a Running Gear's rows are 0 to 15) */
enum { GEAR_ABILITY_ROW = 100 };
const char* registry_gear_ability(int row, char* picture, size_t n) {
    const int i = row - GEAR_ABILITY_ROW;
    if (i < 0 || i >= g_ngears || !g_gears[i].ability_name[0]) return NULL;
    if (picture) snprintf(picture, n, "%s/%s/ability-card.png", g_gears[i].dir, g_gears[i].ability_dir);
    return g_gears[i].ability_name;
}
const char* registry_gear_ability_file(const char* file, char* out, size_t n) {
    out[0] = 0;
    for (int i = 0; i < g_ngears; i++) if (g_gears[i].ability_name[0]) { snprintf(out, n, "%s/%s/%s", g_gears[i].dir, g_gears[i].ability_dir, file); break; }
    return out;
}
int registry_gear_index(int gear);
int registry_gear_has_ability(int gear) { const int i = registry_gear_index(gear); return i >= 0 && g_gears[i].ability_name[0] != 0; }
int registry_gear_card(int slot, int row, int* pic, int* name) {   /* as registry_shoes_card */
    for (int i = 0; i < g_ngears; i++) {
        const AddedGear* g = &g_gears[i];
        if (!g->ability_name[0] || g->card_sprite <= 0 || (slot >= 0 ? g->card_sprite != slot : row != GEAR_ABILITY_ROW + i)) continue;
        *pic = g->card_sprite; *name = g->label_sprite;
        return GEAR_ABILITY_ROW + i;
    }
    return -1;
}
int registry_render_gltf(int racer) { const Added* a = racer_added(racer); return a && (a->gltf || racer_on_shoes_model(racer, a) || racer_in_flight_form(racer, a)); }
const char* registry_racer_name(int racer) {
    static char name[8][96];
    const Added* a = racer_added(racer);
    if (!a) return NULL;
    if (racer_in_flight_form(racer, a)) { snprintf(name[racer], sizeof name[racer], "%s/%s", a->name, a->flight_model); return name[racer]; }
    if (a->gltf || !racer_on_shoes_model(racer, a)) return a->name;
    if (racer_in_super_form(racer, a)) { snprintf(name[racer], sizeof name[racer], "%s/%s", a->name, a->super_model); return name[racer]; }
    snprintf(name[racer], sizeof name[racer], "%s/%s", a->name, a->shoes_model);
    return name[racer];
}
/* Player Entry's confirmed card: the model this seat's character wears on the Running Shoes it picked, NULL = none */
const char* registry_card_shoes_model(int racer) {
    int rs_row_of_gear(uint32_t gear);
    static char name[8][96];
    const Added* a = racer_added(racer);
    if (!a || a->gltf || a->shoes_row < 0 || !a->shoes_model_ok || a->shoes_wear_ok) return NULL;
    if (rs_row_of_gear(ld8(RACERS + (uint32_t)racer * RACER_SIZE + 0xBB)) != a->shoes_row) return NULL;
    snprintf(name[racer], sizeof name[racer], "%s/%s", a->name, a->shoes_model);
    return name[racer];
}
int registry_shoes_model(int racer) { const Added* a = racer_added(racer); return racer_on_shoes_model(racer, a) && !racer_in_flight_form(racer, a); }
/* 1 = that model is worn over the game's body, which stays drawn */
int registry_shoes_model_over(int racer) { const Added* a = racer_added(racer); return racer_on_shoes_model(racer, a) && a->shoes_wear_ok && !racer_in_flight_form(racer, a); }
/* rr_anim.c: the one node of the game-drawn body that shows under a worn model (0 = all) */
int registry_shoes_model_keep(int racer) { const Added* a = racer_added(racer); return a ? a->shoes_wear_keep : 0; }
/* shoes_gear.c: the Shoes row's body file is the one without what the worn model replaces (97), in a race */
int char_slots_shoes_bare(int row) {
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].shoes_row == row) {
            /* the menus' card keeps the whole body; a race's load (the menu flag is still set then) is told by the mode */
            const uint32_t mode = GAME_MODE();
            const int race = mode == GAME_TOP_MODE_RACE || mode == GAME_TOP_MODE_MULTIPLAYER;
            if (getenv("SR_PATHLOG")) rt_log("[chars] Shoes body asked: model %d, body %d, mode %u (race %d)", g_added[i].shoes_model_ok, g_added[i].shoes_wear_ok, (unsigned)mode, race);
            return g_added[i].shoes_model_ok && g_added[i].shoes_wear_ok && race;
        }
    return 0;
}
const char* registry_racer_dir(int racer) { const Added* a = racer_added(racer); return a ? a->dir : NULL; }
const char* registry_default_gear(int racer) { const Added* a = racer_added(racer); return a ? a->default_gear : NULL; }

static void trim(char* s) {
    char* e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    size_t lead = strspn(s, " \t");
    if (lead) memmove(s, s + lead, strlen(s + lead) + 1);
}

static int base_id(const char* v) {
    char* end;
    long n = strtol(v, &end, 10);
    if (end != v && !*end && n >= 0 && n < 17 && n != 11) return (int)n;
    for (int i = 0; i < 17; i++)
        if (i != 11 && !strcasecmp(v, k_names[i])) return i;
    return -1;
}

int voice_bank_sound_load(const char* path, float gain_db);
static int read_ini(Added* a, const char* dir, const char* folder) {
    char path[600], line[256];
    snprintf(path, sizeof path, "%s/character.ini", dir);
    FILE* f = fopen(path, "r");
    if (!f) return 0;
    memset(a, 0, sizeof *a);
    a->base = -1;
    a->order = 1000;
    a->type = -1;
    snprintf(a->name, sizeof a->name, "%s", folder);
    snprintf(a->dir, sizeof a->dir, "%s", dir);
    while (fgets(line, sizeof line, f)) {
        char* c = strpbrk(line, ";#");
        if (c) *c = 0;
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = line, *v = eq + 1;
        trim(k);
        trim(v);
        if (!strcasecmp(k, "name") && *v) snprintf(a->name, sizeof a->name, "%s", v);
        else if (!strcasecmp(k, "base")) a->base = base_id(v);
        else if (!strcasecmp(k, "pack")) snprintf(a->pack, sizeof a->pack, "%s", v);
        else if (!strcasecmp(k, "files")) snprintf(a->files, sizeof a->files, "%s", v);
        else if (!strcasecmp(k, "letter") && *v) a->letter = *v;  /* tests: e.g. the base's own letter (its own files) */
        else if (!strcasecmp(k, "voice")) a->voice_none = !strcasecmp(v, "none");
        else if (!strcasecmp(k, "render")) a->gltf = !strcasecmp(v, "gltf");
        else if (!strcasecmp(k, "available")) a->unavailable = !strcasecmp(v, "no") || !strcmp(v, "0");
        else if (!strcasecmp(k, "type")) a->type = !strcasecmp(v, "speed") ? 0 : !strcasecmp(v, "fly") ? 1 : !strcasecmp(v, "power") ? 2 : -1;
        else if (!strcasecmp(k, "camera_height")) a->has_camera = sscanf(v, "%f", &a->camera) == 1;
        else if (!strcasecmp(k, "speed_tweak")) a->has_speed = sscanf(v, "%f", &a->speed) == 1;
        else if (!strcasecmp(k, "rebind") && a->nrebind < 8 &&
                 sscanf(v, "%d:%d", &a->rebind[a->nrebind].from, &a->rebind[a->nrebind].to) == 2)
            a->nrebind++;
        else if (!strcasecmp(k, "default_gear")) snprintf(a->default_gear, sizeof a->default_gear, "%s", v);
        else if (!strcasecmp(k, "no_gears")) {  /* gear ids it is never offered, e.g. "18, 25"; "none" = no list */
            a->no_gears = 0;
            a->no_gears_set = 1;
            for (const char* q = v; *q; q++)
                if (*q >= '0' && *q <= '9') {
                    int g = atoi(q);
                    if (g < 64) a->no_gears |= 1ull << g;
                    while (q[1] >= '0' && q[1] <= '9') q++;
                }
        }
        else if (!strcasecmp(k, "card")) snprintf(a->card, sizeof a->card, "%s", v);
        else if (!strcasecmp(k, "full_name")) snprintf(a->full_name, sizeof a->full_name, "%s", v);
        else if (!strcasecmp(k, "order")) a->order = atoi(v);
        else if (!strcasecmp(k, "tile")) snprintf(a->tile, sizeof a->tile, "%s", v);
        else if (!strcasecmp(k, "map_icon")) snprintf(a->map_icon, sizeof a->map_icon, "%s", v);
        else if (!strcasecmp(k, "name_color")) a->has_name_color = sscanf(v, "%x", &a->name_color) == 1;
        else if (!strcasecmp(k, "boost_pass")) a->boost_pass = atoi(v);
        else if (!strcasecmp(k, "boost_sound") || !strncasecmp(k, "attack_sound_", 13)) {
            char file[128], wav[800];
            float db = 0;
            if (sscanf(v, "%127[^,],%f", file, &db) >= 1) {
                size_t n = strlen(file);
                while (n && (file[n - 1] == ' ' || file[n - 1] == '\t')) file[--n] = 0;
                snprintf(wav, sizeof wav, "%s/%s", dir, file);
                int h = voice_bank_sound_load(wav, db);
                if (!h) rt_log("[chars] %s: sound %s not loaded (PCM 16-bit WAV wanted)", dir, file);
                if (k[0] == 'b' || k[0] == 'B') a->boost_snd = h;
                else if (k[13] >= '1' && k[13] <= '3') a->attack_snd[k[13] - '1'] = h;
            }
        }
        else if (!strcasecmp(k, "running_shoes_start")) a->base_start = !strcasecmp(v, "base");
        else if (!strcasecmp(k, "running_shoes_size")) a->shoes_size = (float)atof(v);
        else if (!strcasecmp(k, "running_shoes_glide")) sscanf(v, "%f %f", &a->glide[0], &a->glide[1]);
        else if (!strcasecmp(k, "running_shoes_picture")) a->shoes_fill = (float)atof(v);
        else if (!strcasecmp(k, "running_shoes")) snprintf(a->shoes_name, sizeof a->shoes_name, "%s", v);
        else if (!strcasecmp(k, "running_shoes_model")) snprintf(a->shoes_model, sizeof a->shoes_model, "%s", v);
        else if (!strcasecmp(k, "running_shoes_pack")) snprintf(a->shoes_pack, sizeof a->shoes_pack, "%s", v);
        else if (!strcasecmp(k, "running_shoes_model_body")) snprintf(a->shoes_wear, sizeof a->shoes_wear, "%s", v);
        else if (!strcasecmp(k, "running_shoes_model_keep")) a->shoes_wear_keep = atoi(v);
        else if (!strcasecmp(k, "spinball")) a->no_spinball = !strcasecmp(v, "no") || !strcmp(v, "0");
        else if (!strcasecmp(k, "flight_model")) snprintf(a->flight_model, sizeof a->flight_model, "%s", v);
        else if (!strcasecmp(k, "smash")) {
            if (sscanf(v, "%47[^,], %31[^\r\n]", a->smash_dir, a->smash_name) < 2) snprintf(a->smash_name, sizeof a->smash_name, "Psycho Smash");
        }
        else if (!strcasecmp(k, "teleport_dash")) {
            if (sscanf(v, "%47[^,], %31[^\r\n]", a->smash_dir, a->dash_name) < 2) snprintf(a->dash_name, sizeof a->dash_name, "Teleport Dash");
        }
        else if (!strcasecmp(k, "tornado")) {
            if (sscanf(v, "%47[^,], %31[^\r\n]", a->tornado_dir, a->tornado_name) < 2) snprintf(a->tornado_name, sizeof a->tornado_name, "Axel Tornado");
        }
        else if (!strcasecmp(k, "running_shoes_steps")) {
            char base[128], wav[800];
            float db = -12.0f;
            if (sscanf(v, "%127[^,],%f", base, &db) >= 1)
                for (int q = 1; q <= 6; q++) {
                    snprintf(wav, sizeof wav, "%s/%s-%d.wav", dir, base, q);
                    const int h = voice_bank_effect_load(wav, db, 0, 0);
                    if (h) a->steps[a->nsteps++] = h;
                }
            rt_log("[chars] %s: %d footsteps", dir, a->nsteps);
        }
        else if (!strcasecmp(k, "running_shoes_boost")) {
            char from[128], over[128], wav[800];
            float db = -8.0f, seconds = 0;
            if (sscanf(v, "%127[^,], %127[^,],%f,%f", from, over, &seconds, &db) >= 3) {
                snprintf(wav, sizeof wav, "%s/%s", dir, from);
                a->gear_boost = voice_bank_effect_load(wav, db, 0, 0);
                snprintf(wav, sizeof wav, "%s/%s", dir, over);
                a->gear_loop = voice_bank_effect_load(wav, db, 0.001f, seconds);
            }
        }
        else if (!strcasecmp(k, "super_model")) {
            if (sscanf(v, "%47[^,], %31[^\r\n]", a->super_model, a->super_name) < 2) snprintf(a->super_name, sizeof a->super_name, "Emeralds");
        }
        else if (!strcasecmp(k, "running_shoes_type")) a->shoes_types = (strstr(v, "speed") ? 1 : 0) | (strstr(v, "fly") ? 2 : 0) | (strstr(v, "power") ? 4 : 0);
        else if (!strcasecmp(k, "running_shoes_clips")) snprintf(a->shoes_clips, sizeof a->shoes_clips, "%s", v);
        else if (!strcasecmp(k, "boost_level")) a->boost_level = atoi(v);
        else if (!strcasecmp(k, "boost_effect")) a->boost_fx = !strcasecmp(v, "fire") ? 2 : !strcasecmp(v, "psychic") ? 1 : 0;
        else if (!strcasecmp(k, "attack_effect")) a->attack_fx = !strcasecmp(v, "psychic") ? 1 : !strcasecmp(v, "fire") ? 2 : 0;
        else if (!strcasecmp(k, "face"))
            a->has_face = sscanf(v, "%f %f %f %f", &a->face[0], &a->face[1], &a->face[2], &a->face[3]) == 4 &&
                          a->face[2] > 1 && a->face[3] > 1;
        else {
            static const char* const groups[4] = {"dash", "limit", "power", "cornering"};
            for (int g = 0; g < 4; g++)
                if (!strcasecmp(k, groups[g]))
                    a->has_stars[g] = sscanf(v, "%d %d %d", &a->stars[g][0], &a->stars[g][1], &a->stars[g][2]) == 3;
        }
    }
    fclose(f);
    if (!a->card[0]) snprintf(a->card, sizeof a->card, "card.png");
    a->card_sprite = a->name_sprite = a->tile_sprite = -1;
    if (a->gltf && !a->pack[0] && !a->letter && a->base >= 0) a->letter = k_letters[a->base];  /* drawn by our renderer */
    if (a->unavailable) { rt_log("[chars] %s: available = no, left out", dir); return 0; }
    if (a->base < 0 || (!a->pack[0] && !a->letter && !a->files[0])) {
        rt_log("[chars] %s: character.ini needs base = <native character> and pack = <file>", dir);
        return 0;
    }
    if (a->gltf) {  /* its model is built on the player's machine (launcher: Add Silver and Blaze): not listed until then */
        char p[700];
        snprintf(p, sizeof p, "%s/character.glb", dir);
        FILE* gf = fopen(p, "rb");
        if (!gf) { rt_log("[chars] %s: character.glb is not there yet, left out", dir); return 0; }
        fclose(gf);
    }
    if (a->files[0] && !a->gltf) {  /* its native files are brought by the player: not listed without them */
        char p[700];
        snprintf(p, sizeof p, "%s/%s", dir, a->files);
        DIR* d = opendir(p);
        if (!d) { rt_log("[chars] %s: its files folder %s is not there, left out", dir, a->files); return 0; }
        closedir(d);
    } else
    if (a->pack[0] && !a->letter) {  /* its model removed (e.g. on a creator's request): not listed, not a hang */
        char p[700];
        snprintf(p, sizeof p, "%s/%s", dir, a->pack);
        FILE* pf = fopen(p, "rb");
        if (!pf) { rt_log("[chars] %s: its pack %s is missing, left out", dir, a->pack); return 0; }
        fclose(pf);
    }
    return 1;
}

static void scan_root(const char* root) {
    DIR* d = opendir(root);
    if (!d) return;
    struct dirent* e;
    while ((e = readdir(d)) && g_nadded < MAX_ADDED) {
        if (e->d_name[0] == '.') continue;
        char dir[512];
        snprintf(dir, sizeof dir, "%s/%s", root, e->d_name);
        int dup = 0;
        for (int i = 0; i < g_nadded; i++) dup |= !strcasecmp(g_added[i].name, e->d_name);
        Added a;
        if (dup || !read_ini(&a, dir, e->d_name)) continue;
        for (int i = 0; i < g_nadded; i++) dup |= !strcasecmp(g_added[i].name, a.name);
        if (dup) continue;
        g_added[g_nadded++] = a;
    }
    closedir(d);
}

static uint8_t* read_file(const char* path, size_t* n) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long s = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* b = s > 0 ? malloc((size_t)s) : NULL;
    if (b && fread(b, 1, (size_t)s, f) != (size_t)s) { free(b); b = NULL; }
    fclose(f);
    *n = (size_t)s;
    return b;
}

static uint8_t* disc_file(const char* name, size_t* n) {
    uint32_t off, size;
    if (!disc_find(name, &off, &size)) return NULL;
    uint8_t* b = malloc(size);
    if (b && disc_read(off, b, size) != size) { free(b); return NULL; }
    *n = size;
    return b;
}

static int letter_free(char l) {
    for (int i = 0; i < 17; i++)
        if (k_letters[i] == l) return 0;
    for (int i = 0; i < g_nadded; i++)
        if (g_added[i].letter == l) return 0;
    char name[8];
    uint32_t off, size;
    snprintf(name, sizeof name, "P%c00", l);
    return !disc_find(name, &off, &size);
}

static void make_dir(const char* p) {
#ifdef _WIN32
    int _mkdir(const char*);
    _mkdir(p);
#else
    mkdir(p, 0777);
#endif
}

/* the base character's voice file names, read from the game's own voice tables in _Main.rel on the disc */
static int rel_voice_name(int table, int id, char out[16]) {
    size_t n = 0;
    uint8_t* rel = disc_file("_Main.rel", &n);
    int ok = 0;
    if (rel && n > 0x40) {
        uint32_t nsec = (uint32_t)rel[0xC] << 24 | rel[0xD] << 16 | rel[0xE] << 8 | rel[0xF];
        uint32_t tab = (uint32_t)rel[0x10] << 24 | rel[0x11] << 16 | rel[0x12] << 8 | rel[0x13];
        if (nsec > 3 && tab + 8 * 4 <= n) {
            const uint8_t* e = rel + tab + 8 * 3;
            uint32_t off = ((uint32_t)e[0] << 24 | e[1] << 16 | e[2] << 8 | e[3]) & ~1u;
            uint32_t at = off + k_voice_rel[table] + (uint32_t)id * VOICE_ROW;
            if (off && at + 16 <= n) {
                memcpy(out, rel + at, 16);
                out[15] = 0;
                ok = out[0] != 0;
            }
        }
    }
    free(rel);
    return ok;
}

/* voice = none: a copy of each base bank (gcax DTPK) with the sample chunk (gcaxPCMD) zeroed: the same layout and sizes,
 * so the game loads and plays it as the base's, without a sound */
static void make_silent_voice(Added* a, const char* cache, void (*add)(const char*, const char*, uint64_t)) {
    for (int t = 0; t < 2; t++) {
        char name[16];
        size_t n = 0;
        if (!rel_voice_name(t, a->base, name)) { rt_log("[chars] %s: voice table %d has no file for its base", a->name, t); continue; }
        uint8_t* bank = disc_file(name, &n);
        if (!bank) { rt_log("[chars] %s: voice file %s (table %d) is not on the disc", a->name, name, t); continue; }
        size_t pcm = 0;
        for (size_t i = 0; i + 16 <= n; i += 0x20)
            if (!memcmp(bank + i, "gcaxPCMD", 8)) { pcm = i; break; }
        if (!pcm || memcmp(bank, "gcaxDTPK", 8)) { free(bank); rt_log("[chars] %s: %s is not a known voice bank", a->name, name); continue; }
        uint32_t len = (uint32_t)bank[pcm + 12] << 24 | bank[pcm + 13] << 16 | bank[pcm + 14] << 8 | bank[pcm + 15];
        size_t from = pcm + 0x20, to = from + len < n ? from + len : n;
        memset(bank + from, 0, to - from);
        snprintf(a->silent[t], sizeof a->silent[t], "1Z%s", name + 2);
        char host[800];
        snprintf(host, sizeof host, "%s/%s", cache, a->silent[t]);
        FILE* f = fopen(host, "wb");
        int ok = f && fwrite(bank, 1, n, f) == n;
        if (f) fclose(f);
        free(bank);
        if (!ok) { a->silent[t][0] = 0; continue; }
        add(a->silent[t], host, n);
        rt_log("[chars] %s: silent voice %s (a copy of %s, %zu sample bytes zeroed)", a->name, a->silent[t], name, to - from);
    }
}

/* body's model and textures with the ground shadow of `with` (type 9), which a skates' file has none of: without it the game takes the
 * rider for a skater, and its race reads past the file's end. Archive: groups, parts of each (u8), first part and type of each (u16), offsets. */
static uint8_t* body_with_shadow(const uint8_t* body, size_t bn, const uint8_t* with, size_t wn, size_t* outn) {
#define W32(p) ((uint32_t)(p)[0] << 24 | (uint32_t)(p)[1] << 16 | (uint32_t)(p)[2] << 8 | (p)[3])
    static const uint8_t two[16] = {0, 0, 0, 2, 2, 1, 0, 0, 0, 0, 0, 2, 0, 0, 0, 9};
    if (bn < 0x20 || wn < 0x20 || W32(body) != 1 || body[4] != 2 || memcmp(with, two, 16)) return NULL;
    const uint32_t b0 = W32(body + 12), b1 = W32(body + 16), w2 = W32(with + 24);
    if (b0 != 0x20 || b1 <= b0 || b1 >= bn || w2 >= wn) return NULL;
    const size_t end = (bn + 31) & ~(size_t)31, n = end + (wn - w2);
    uint8_t* o = calloc(n, 1);
    if (!o) return NULL;
    memcpy(o + 0x20, body + 0x20, bn - 0x20);
    memcpy(o + end, with + w2, wn - w2);
    memcpy(o, two, 16);
    const uint32_t at[3] = {b0, b1, (uint32_t)end};
    for (int i = 0; i < 3; i++) for (int k = 0; k < 4; k++) o[16 + 4 * i + k] = (uint8_t)(at[i] >> (24 - 8 * k));
    *outn = n;
    return o;
#undef W32
}
static void scan_gears(const char* root) {
    DIR* d = opendir(root);
    if (!d) return;
    struct dirent* e;
    while ((e = readdir(d)) && g_ngears < MAX_GEARS) {
        if (e->d_name[0] == '.') continue;
        char path[700], line[256];
        snprintf(path, sizeof path, "%s/%s/gear.ini", root, e->d_name);
        FILE* f = fopen(path, "r");
        if (!f) continue;
        AddedGear g;
        memset(&g, 0, sizeof g);
        snprintf(g.name, sizeof g.name, "%s", e->d_name);
        snprintf(g.dir, sizeof g.dir, "%s/%s", root, e->d_name);
        g.riders = 0xFFFFFFFFu;
        g.kind = 0;
        g.speed = 1.0f;
        {
            char glb[700];
            snprintf(glb, sizeof glb, "%s/gear.glb", g.dir);
            FILE* gf = fopen(glb, "rb");
            g.glb = gf != NULL;
            if (gf) fclose(gf);
        }
        int off = 0;
        while (fgets(line, sizeof line, f)) {
            char* c = strpbrk(line, ";#");
            if (c) *c = 0;
            char* eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            char *k = line, *v = eq + 1;
            trim(k);
            trim(v);
            if (!strcasecmp(k, "name") && *v) snprintf(g.name, sizeof g.name, "%s", v);
            else if (!strcasecmp(k, "card")) snprintf(g.card, sizeof g.card, "%s", v);
            else if (!strcasecmp(k, "stats_from")) g.stats_from = atoi(v);
            else if (!strcasecmp(k, "list")) { g.first = !strcasecmp(v, "first"); g.second = !strcasecmp(v, "second"); }
            else if (!strcasecmp(k, "boost")) g.rg_boost = !strcasecmp(v, "running-gear") || !strcasecmp(v, "running gear");
            else if (!strcasecmp(k, "trails"))
                g.trails = !strcasecmp(v, "none") ? -1 : sscanf(v, "%f %f %f", &g.trail[0], &g.trail[1], &g.trail[2]) == 3;
            else if (!strcasecmp(k, "kind")) g.kind = !strcasecmp(v, "board") ? 0 : !strcasecmp(v, "bike") ? 2 : -1;
            else if (!strcasecmp(k, "speed")) g.speed = fminf(1.25f, fmaxf(0.75f, (float)atof(v)));
            else if (!strcasecmp(k, "ability")) { if (sscanf(v, "%31[^,], %31[^\r\n]", g.ability_dir, g.ability_name) < 2) g.ability_name[0] = 0; else trim(g.ability_dir); }
            else if (!strcasecmp(k, "available")) off = !strcasecmp(v, "no") || !strcmp(v, "0");
            else if (!strcasecmp(k, "riders") && strcasecmp(v, "all")) {
                g.riders = 0;
                g.restricted = 1;
                snprintf(g.rider_names, sizeof g.rider_names, ",");
                for (char* t = strtok(v, ","); t; t = strtok(NULL, ",")) {
                    trim(t);
                    int id = base_id(t);
                    if (id >= 0) g.riders |= 1u << id;
                    else if (strlen(g.rider_names) + strlen(t) + 2 < sizeof g.rider_names) {  /* an added character */
                        strcat(g.rider_names, t);
                        strcat(g.rider_names, ",");
                    }
                }
            }
        }
        fclose(f);
        int dup = 0;
        for (int i = 0; i < g_ngears; i++) dup |= !strcasecmp(g_gears[i].name, g.name);
        if (off || dup) continue;
        if (g.kind < 0) { rt_log("[gears] %s: only kind = board and kind = bike are supported so far", g.name); continue; }
        g_gears[g_ngears++] = g;
    }
    closedir(d);
}

/* The game's racers have a model file only for the gears their own type may ride (Wave has no Access, Cover-S or
 * Advantage-S). An added character may be of another type than its base and is offered its own type's gears
 * (char_slots_gear_rider): the file was missing and Player Entry waited for it for good (a player, 2026-12-26). Such a file
 * is put together from this character's body and the gear of a racer who has it: one of the same type first. A gear only
 * one racer has a file for is that racer's own and is left out. Returns the files made. */
static int borrow_gears(Added* a, const uint8_t* chr, size_t chn, const uint8_t* fst, const char* dir,
                        void (*add)(const char* disc, const char* host, uint64_t size)) {
    const uint32_t n = (uint32_t)fst[8] << 24 | fst[9] << 16 | fst[10] << 8 | fst[11];
    const char* names = (const char*)fst + n * 12;
    static uint8_t have[17][100];
    int made = 0;
    memset(have, 0, sizeof have);
    for (uint32_t i = 1; i < n; i++) {
        const uint8_t* e = fst + i * 12;
        const char* nm = names + ((uint32_t)e[1] << 16 | e[2] << 8 | e[3]);
        if (e[0] || strlen(nm) != 4 || nm[0] != 'P' || !isdigit((unsigned char)nm[2]) || !isdigit((unsigned char)nm[3])) continue;
        for (int c = 0; c < 17; c++) if (k_letters[c] == nm[1]) have[c][(nm[2] - '0') * 10 + (nm[3] - '0')] = 1;
    }
    int type[17];  /* the disc says it: each type has a "Cover" bike of its own (45 speed, 46 fly, 47 power) */
    for (int c = 0; c < 17; c++) type[c] = have[c][45] ? 0 : have[c][46] ? 1 : have[c][47] ? 2 : -1;
    for (int mdl = 1; mdl < 80; mdl++) {
        if (a->has_model[mdl]) continue;
        int from = -1, owners = 0;
        for (int c = 0; c < 17; c++) {
            if (!have[c][mdl] || !have[c][0]) continue;
            owners++;
            if (from < 0 || (type[c] == a->type && type[from] != a->type)) from = c;
        }
        if (owners < 2) continue;
        char gname[8], rname[8], report[256] = "";
        size_t gr = 0, gn = 0, rr = 0, rn = 0, outn = 0;
        snprintf(gname, sizeof gname, "P%c%02d", k_letters[from], mdl);
        snprintf(rname, sizeof rname, "P%c00", k_letters[from]);
        uint8_t *graw = disc_file(gname, &gr), *rraw = disc_file(rname, &rr);
        uint8_t *gear = graw ? racer_pack_unpack(graw, gr, &gn) : NULL, *ref = rraw ? racer_pack_unpack(rraw, rr, &rn) : NULL;
        uint8_t* out = gear && ref ? racer_pack_compose(chr, chn, gear, gn, ref, rn, a->rebind, a->nrebind, &outn, report, sizeof report) : NULL;
        free(graw); free(rraw); free(gear); free(ref);
        if (!out) { rt_log("[chars] %s: gear model %02d not made from %s: %s", a->name, mdl, gname, report); continue; }
        char disc[8], host[800];
        snprintf(disc, sizeof disc, "P%c%02d", a->letter, mdl);
        snprintf(host, sizeof host, "%s/%s", dir, disc);
        FILE* f = fopen(host, "wb");
        int ok = f && fwrite(out, 1, outn, f) == outn;
        if (f) ok = fclose(f) == 0 && ok;
        free(out);
        if (!ok) { rt_log("[chars] %s: cannot write %s", a->name, host); continue; }
        add(disc, host, outn);
        snprintf(disc, sizeof disc, "P%c%02dM", a->letter, mdl);
        add(disc, host, outn);
        a->has_model[mdl] = 1;
        made += 2;
        rt_log("[chars] %s P%c%02d: the gear of %s (%s)", a->name, a->letter, mdl, gname, report);
    }
    return made;
}

/* mods.c, while the virtual disc is built: find the added characters and make their files */
#include "gear_icon.h"
enum { GEAR_PIC = 256, GEAR_LABEL_W = 188, GEAR_LABEL_H = 30 };  /* the game's gear names are 94 x 15 */
static const GearIconView k_gear_view = {.yaw = -33.0f, .pitch = 28.0f, .roll = 11.0f, .fill = 0.85f, .ink = 0.8f, .crease = -1.0f, .shadow = 0.55f};
static const GearIconView k_bike_view = {.yaw = -38.0f, .pitch = 16.0f, .roll = 4.0f, .fill = 0.70f, .ink = 0.8f, .crease = -1.0f, .shadow = 0.55f};
static const GearIconView k_pair_view = {.yaw = -72.0f, .pitch = 24.0f, .roll = 20.0f, .fill = 0.60f, .ink = 0.8f, .crease = 0.45f};
/* the added characters' voices and the figures they wear, read before anybody picks them (voice_bank_preload,
 * gx_custom_racer_preload); what is not ready when it is needed is read there and then, as before */
static int preload_thread(void* arg) {
    void voice_bank_preload(const char* name);
    void gx_custom_racer_preload(const char* kind, const char* name, const char* file);
    (void)arg;
    /* Switch: the render thread's core, which has little to do while the game starts. Not the game's (0), and not core 2:
     * its timer threads deliver the disc reads, a read came 32 ms late next to this work, and the game waited for good on
     * its first "Now Loading" (OLED, three starts of three, 2026-12-26) */
    rt_thread_pin(1);
    rt_thread_lower_priority();
    {   /* not beside the game's own first loading, which is where late disc reads stopped it: five seconds of pictures first.
         * Nobody is on Player Entry before that */
        unsigned long long gx_frames_presented(void);
        const uint64_t from = platform_now_ns();
        while (gx_frames_presented() < 300 && platform_now_ns() - from < 30000000000ull) platform_sleep_ns(20000000ull);
    }
    const uint64_t t0 = platform_now_ns();
    for (int i = 0; i < g_nadded; i++) voice_bank_preload(g_added[i].name);
    for (int i = 0; i < g_nadded; i++) {
        const Added* a = &g_added[i];
        char n[128];
        if (a->gltf) gx_custom_racer_preload("characters", a->name, "character.glb");
        if (a->shoes_model[0]) { snprintf(n, sizeof n, "%s/%s", a->name, a->shoes_model); gx_custom_racer_preload("characters", n, "character.glb"); }
        if (a->flight_model[0]) { snprintf(n, sizeof n, "%s/%s", a->name, a->flight_model); gx_custom_racer_preload("characters", n, "character.glb"); }
        int abilities_enabled(void);
        if (a->super_ok && abilities_enabled()) { snprintf(n, sizeof n, "%s/%s", a->name, a->super_model); gx_custom_racer_preload("characters", n, "character.glb"); }
    }
    if (g_nadded) rt_log("[chars] voices and figures of %d added character(s) ready after %.0f ms", g_nadded, (double)(platform_now_ns() - t0) / 1e6);
    /* Player Entry's pictures of the shoes and gears that come as models (gear_icon.c) */
    void shoes_pictures_ahead(void);
    shoes_pictures_ahead();
    for (int k = 0; k < g_ngears; k++) {
        const AddedGear* g = &g_gears[k];
        char p[700];
        if (!g->glb || g->card[0]) continue;
        snprintf(p, sizeof p, "%s/gear.glb", g->dir);
        gear_icon_ahead(0, p, g->kind == 2 ? &k_bike_view : &k_gear_view, GEAR_PIC, GEAR_PIC);
    }
    for (int k = 0; k < g_nadded; k++) {
        const Added* a = &g_added[k];
        char p[700];
        struct stat st;
        if (a->shoes_row < 0) continue;
        snprintf(p, sizeof p, "%s/shoes-card.png", a->dir);
        if (!stat(p, &st)) continue;
        snprintf(p, sizeof p, "%s/%s/shoes.glb", a->dir, a->shoes_model);
        if (!a->shoes_model[0] || stat(p, &st)) snprintf(p, sizeof p, "%s/shoes.glb", a->dir);
        gear_icon_ahead(0, p, &k_pair_view, GEAR_PIC, GEAR_PIC);
    }
    rt_log("[chars] Player Entry's pictures ready after %.0f ms", (double)(platform_now_ns() - t0) / 1e6);
    return 0;
}
void char_slots_files(void (*add)(const char* disc, const char* host, uint64_t size)) {
    int mods_count(void);
    int mods_enabled(int);
    const char* mods_base_dir(void);
    const char* mods_folder(int);
    for (int i = 0; i < 256; i++) g_base_of[i] = (uint8_t)i;
    char root[600];
    const char* test = getenv("SR_CUSTOM_ROOT");
    if (test) { snprintf(root, sizeof root, "%s/characters", test); scan_root(root); }
    for (int i = mods_count(); i-- > 0;)
        if (mods_enabled(i)) { snprintf(root, sizeof root, "%s/%s/characters", mods_base_dir(), mods_folder(i)); scan_root(root); }
    scan_root("characters");
    if (test) { snprintf(root, sizeof root, "%s/gear", test); scan_gears(root); }
    for (int i = mods_count(); i-- > 0;)
        if (mods_enabled(i)) { snprintf(root, sizeof root, "%s/%s/gear", mods_base_dir(), mods_folder(i)); scan_gears(root); }
    scan_gears("gear");
    for (int i = 1; i < g_ngears; i++)  /* stable order: by name */
        for (int j = i; j > 0 && strcasecmp(g_gears[j - 1].name, g_gears[j].name) > 0; j--) {
            AddedGear t = g_gears[j]; g_gears[j] = g_gears[j - 1]; g_gears[j - 1] = t;
        }
    int any_glb = 0;
    for (int i = 0; i < g_ngears; i++) any_glb |= g_gears[i].glb;
    if (!g_nadded && !any_glb) { rt_thread_start(preload_thread, NULL); return; }
    /* ids in a stable order: by name (the same on every machine with the same characters installed) */
    for (int i = 1; i < g_nadded; i++)
        for (int j = i; j > 0 && (g_added[j - 1].order > g_added[j].order ||
                                  (g_added[j - 1].order == g_added[j].order && strcasecmp(g_added[j - 1].name, g_added[j].name) > 0)); j--) {
            Added t = g_added[j]; g_added[j] = g_added[j - 1]; g_added[j - 1] = t;
        }
    /* composed packs: next to the mods folder, in a cache folder of their own (made again each start) */
    char cache[600];
    snprintf(cache, sizeof cache, "%s", mods_base_dir());
    char* slash = strrchr(cache, '/');
    if (slash) *slash = 0; else snprintf(cache, sizeof cache, ".");
    strncat(cache, "/cache", sizeof cache - strlen(cache) - 1);
    make_dir(cache);
    strncat(cache, "/characters", sizeof cache - strlen(cache) - 1);
    make_dir(cache);
    static const char k_free[] = "XYUVQNLIHGF3456789";
    int has_set[26];  /* files = <folder>: the animation sets / attack pack the character brings itself */
    for (int k = 0; k < g_nadded; k++) {
        Added* a = &g_added[k];
        a->id = FIRST_ADDED + k;
        a->shoes_row = -1;
        if (a->flight_model[0]) {
            char fp[800];
            struct stat fst;
            snprintf(fp, sizeof fp, "%s/%s/character.glb", a->dir, a->flight_model);
            a->flight_ok = stat(fp, &fst) == 0;
            rt_log("[chars] %s: flight figure %s%s", a->name, a->flight_model, a->flight_ok ? "" : " (no character.glb there: it flies as itself)");
        }
        if (a->smash_name[0]) {
            char sp[700];
            struct stat sst;
            snprintf(sp, sizeof sp, "%s/%s/smash.rrflight", a->dir, a->smash_dir);
            a->smash_ok = stat(sp, &sst) == 0;
            rt_log("[chars] %s: special ability %s (%s)%s", a->name, a->smash_name, a->smash_dir, a->smash_ok ? "" : ": files missing, not offered");
        }
        if (a->dash_name[0]) {
            char sp[700];
            struct stat sst;
            snprintf(sp, sizeof sp, "%s/%s/dash.rrflight", a->dir, a->smash_dir);
            a->dash_ok = stat(sp, &sst) == 0;
            rt_log("[chars] %s: special ability %s (%s)%s", a->name, a->dash_name, a->smash_dir, a->dash_ok ? "" : ": files missing, not offered");
        }
        if (a->tornado_name[0]) {
            char sp[700];
            struct stat sst;
            snprintf(sp, sizeof sp, "%s/%s/ability-card.png", a->dir, a->tornado_dir);
            a->tornado_ok = stat(sp, &sst) == 0;
            rt_log("[chars] %s: special ability %s (%s)%s", a->name, a->tornado_name, a->tornado_dir, a->tornado_ok ? "" : ": files missing, not offered");
        }
        if (a->super_model[0]) {
            static const char* const need[4] = {"character.glb", "motion-map.ini", "emeralds.rrgems", "ability-card.png"};
            char sp[800];
            struct stat sst;
            a->super_ok = 1;
            for (int q = 0; q < 4; q++) { snprintf(sp, sizeof sp, "%s/%s/%s", a->dir, a->super_model, need[q]); a->super_ok &= stat(sp, &sst) == 0; }
            rt_log("[chars] %s: special ability %s (%s)%s", a->name, a->super_name, a->super_model, a->super_ok ? "" : ": files missing, not offered");
        }
        if (a->shoes_model[0]) {
            char mp[800];
            struct stat mst;
            snprintf(mp, sizeof mp, "%s/%s/character.glb", a->dir, a->shoes_model);
            a->shoes_model_ok = stat(mp, &mst) == 0;
            rt_log("[chars] %s: Running Shoes model %s%s", a->name, a->shoes_model, a->shoes_model_ok ? "" : " (no character.glb there: its own body is used)");
        }
        if (a->shoes_name[0]) {  /* its own Running Shoes: a row of the Shoes' table, a gear only it may pick */
            int rs_add_row(int character, const char* folder, const char* gear_name, const char* description, int style, const char* clips);
            char text[160];
            snprintf(text, sizeof text, "%s's own shoes.\n%s only.", a->name, a->name);
            a->shoes_row = rs_add_row(a->id, a->name, a->shoes_name, text, 0, a->shoes_clips[0] ? a->shoes_clips : NULL);
            rt_log("[chars] %s: Running Shoes \"%s\" (row %d%s%s)", a->name, a->shoes_name, a->shoes_row,
                   a->shoes_clips[0] ? ", clips of " : "", a->shoes_clips);
        }
        g_base_of[a->id] = (uint8_t)a->base;
        if (a->voice_none) make_silent_voice(a, cache, add);
        if (a->letter) {  /* a given letter: that letter's files as they are (tests) */
            rt_log("[chars] %s: id %d, base %s, letter %c given (no files made)", a->name, a->id, k_names[a->base], a->letter);
            continue;
        }
        for (const char* l = k_free; *l && !a->letter; l++)
            if (letter_free(*l)) a->letter = *l;
        if (!a->letter) { rt_log("[chars] %s: no free file letter", a->name); continue; }
        if (a->files[0]) {  /* a whole native file family: each file under this character's letter, as it is */
            char fdir[700], cdir[700];
            snprintf(fdir, sizeof fdir, "%s/%s", a->dir, a->files);
            snprintf(cdir, sizeof cdir, "%s/%s", cache, a->name);
            make_dir(cdir);
            DIR* d = opendir(fdir);
            struct dirent* de;
            int own = 0, has_model[100] = {0}, has_m[100] = {0};
            const int models_from_pack = a->pack[0] != 0;  /* pack = <body file>: one file per gear is composed below */
            memset(has_set, 0, sizeof has_set);
            char model_host[100][24];
            while (d && (de = readdir(d)) != NULL) {
                const char* nm = de->d_name;
                const size_t len = strlen(nm);
                if (len < 3 || len > 5 || (nm[0] != 'P' && nm[0] != 'p')) continue;
                char sfx[8], disc[12], host[800];
                int ok = 1;
                for (size_t i = 2; i < len; i++) { sfx[i - 2] = (char)toupper((unsigned char)nm[i]); ok &= isalnum((unsigned char)nm[i]) != 0; }
                sfx[len - 2] = 0;
                if (!ok) continue;
                snprintf(host, sizeof host, "%s/%s", fdir, nm);
                struct stat st;
                if (stat(host, &st) || !S_ISREG(st.st_mode)) continue;
                if (models_from_pack && isdigit((unsigned char)sfx[0])) continue;
                snprintf(disc, sizeof disc, "P%c%s", a->letter, sfx);
                if (a->base_start && a->base >= 0 && !strcmp(sfx, "Z")) {   /* from the player's own disc; the player's file stays as it is */
                    char from[8], put[800];
                    size_t n0 = 0, n1 = 0, u0 = 0, u1 = 0, on = 0;
                    snprintf(from, sizeof from, "P%cS", k_letters[a->base]);
                    uint8_t *r0 = read_file(host, &n0), *r1 = disc_file(from, &n1), *s0 = r0 ? racer_pack_unpack(r0, n0, &u0) : NULL, *s1 = r1 ? racer_pack_unpack(r1, n1, &u1) : NULL;
                    uint8_t* made_set = s0 && s1 ? racer_pack_swap_start(s0, u0, s1, u1, &on) : NULL;
                    snprintf(put, sizeof put, "%s/P%cZ", cdir, a->letter);
                    FILE* f = made_set ? fopen(put, "wb") : NULL;
                    int ok = f && fwrite(made_set, 1, on, f) == on;
                    if (f) ok &= !fclose(f);
                    if (ok) { snprintf(host, sizeof host, "%s", put); st.st_size = (long long)on; }
                    rt_log("[chars] %s: the walk to the start line on its Running Gear is %s's%s", a->name, from, ok ? "" : ": NOT made, its own stays");
                    free(r0); free(r1); free(s0); free(s1); free(made_set);
                }
                add(disc, host, (uint64_t)st.st_size);
                own++;
                if (len == 3 && sfx[0] >= 'A' && sfx[0] <= 'Z') { has_set[sfx[0] - 'A'] = 1; a->own_set[sfx[0] - 'A'] = 1; }
                if (len >= 4 && isdigit((unsigned char)sfx[0]) && isdigit((unsigned char)sfx[1])) {
                    const int mdl = (sfx[0] - '0') * 10 + (sfx[1] - '0');
                    if (len == 4) { has_model[mdl] = 1; snprintf(model_host[mdl], sizeof model_host[mdl], "%s", nm); }
                    else if (sfx[2] == 'M') has_m[mdl] = 1;
                }
            }
            if (d) closedir(d);
            if (models_from_pack) {
                rt_log("[chars] %s: %d native set / attack files of its own (%s)", a->name, own, a->files);
                goto compose;
            }
            /* what the family lacks: the base's animation sets under this letter, and a model's "M" file = the model */
            const char bl = k_letters[a->base];
            uint32_t fsize;
            const uint8_t* fst = disc_fst(&fsize);
            uint32_t n = (uint32_t)fst[8] << 24 | fst[9] << 16 | fst[10] << 8 | fst[11];
            const char* names = (const char*)fst + n * 12;
            for (uint32_t i = 1; i < n; i++) {
                const uint8_t* e = fst + i * 12;
                if (e[0]) continue;
                const char* nm = names + ((uint32_t)e[1] << 16 | e[2] << 8 | e[3]);
                if (strlen(nm) == 3 && nm[0] == 'P' && nm[1] == bl && nm[2] >= 'A' && nm[2] <= 'Z' && !has_set[nm[2] - 'A']) {
                    char disc[8], alias[16];
                    snprintf(disc, sizeof disc, "P%c%c", a->letter, nm[2]);
                    snprintf(alias, sizeof alias, "disc:%s", nm);
                    add(disc, alias, 0);
                }
            }
            for (int mdl = 0; mdl < 100; mdl++) {
                if (!has_model[mdl]) continue;
                char host[800], disc[12];
                struct stat st;
                snprintf(host, sizeof host, "%s/%s", fdir, model_host[mdl]);
                if (!has_m[mdl] && !stat(host, &st)) {
                    snprintf(disc, sizeof disc, "P%c%02dM", a->letter, mdl);
                    add(disc, host, (uint64_t)st.st_size);
                }
            }
            if (has_model[0]) {  /* for gears with their own model: the board file without its board */
                char host[800], out[800], disc[12];
                size_t rn = 0, un = 0;
                snprintf(host, sizeof host, "%s/%s", fdir, model_host[0]);
                uint8_t* raw = read_file(host, &rn);
                uint8_t* un_p = raw ? racer_pack_unpack(raw, rn, &un) : NULL;
                free(raw);
                if (un_p && racer_pack_strip_gear(un_p, un) >= 0) {
                    snprintf(out, sizeof out, "%s/P%c" BOARDLESS, cdir, a->letter);
                    FILE* f = fopen(out, "wb");
                    int ok = f && fwrite(un_p, 1, un, f) == un;
                    if (f) fclose(f);
                    if (ok) {
                        snprintf(disc, sizeof disc, "P%c" BOARDLESS, a->letter);
                        add(disc, out, un);
                        snprintf(disc, sizeof disc, "P%c" BOARDLESS "M", a->letter);
                        add(disc, out, un);
                    }
                }
                free(un_p);
            }
            rt_log("[chars] %s: id %d, base %s, letter %c, %d native files of its own (%s)", a->name, a->id, k_names[a->base],
                   a->letter, own, a->files);
            continue;
        }
        memset(has_set, 0, sizeof has_set);
    compose:;
        char path[700];
        snprintf(path, sizeof path, "%s/%s", a->dir, a->pack);
        size_t rawn = 0, chn = 0;
        uint8_t* raw = read_file(path, &rawn);
        uint8_t* chr = raw ? racer_pack_unpack(raw, rawn, &chn) : NULL;
        free(raw);
        if (!chr) { rt_log("[chars] %s: cannot read its pack %s", a->name, path); continue; }
        char dir[700];
        snprintf(dir, sizeof dir, "%s/%s", cache, a->name);
        make_dir(dir);
        /* one file per pack the base has on the disc: P<base><gear> and P<base><gear>M */
        const char bl = k_letters[a->base];
        uint32_t fsize;
        const uint8_t* fst = disc_fst(&fsize);
        uint32_t n = (uint32_t)fst[8] << 24 | fst[9] << 16 | fst[10] << 8 | fst[11];
        const char* names = (const char*)fst + n * 12;
        int made = 0, board = 0;
        /* the base's first board pack: what the body alone looks like (tells worn gear, skates, from the body) */
        size_t refn = 0;
        uint8_t* ref = NULL;
        {
            char rname[8];
            snprintf(rname, sizeof rname, "P%c00", bl);
            size_t rr = 0;
            uint8_t* rraw = disc_file(rname, &rr);
            ref = rraw ? racer_pack_unpack(rraw, rr, &refn) : NULL;
            free(rraw);
        }
        for (uint32_t i = 1; i < n; i++) {
            const uint8_t* e = fst + i * 12;
            if (e[0]) continue;  /* a directory */
            const char* nm = names + ((uint32_t)e[1] << 16 | e[2] << 8 | e[3]);
            size_t len = strlen(nm);
            if (len == 3 && nm[0] == 'P' && nm[1] == bl && nm[2] >= 'A' && nm[2] <= 'Z' && has_set[nm[2] - 'A']) continue;
            if (len == 3 && nm[0] == 'P' && nm[1] == bl && (nm[2] < '0' || nm[2] > '9')) {
                /* the base's animation sets (P<l>O board, B, P, S): the game names them after the model file's letter */
                char disc[8], alias[16];
                snprintf(disc, sizeof disc, "P%c%c", a->letter, nm[2]);
                snprintf(alias, sizeof alias, "disc:%s", nm);
                add(disc, alias, 0);
                continue;
            }
            if ((len != 4 && len != 5) || nm[0] != 'P' || nm[1] != bl || nm[2] < '0' || nm[2] > '9' || nm[3] < '0' ||
                nm[3] > '9' || (len == 5 && nm[4] != 'M'))
                continue;
            size_t gn_raw = 0, gn = 0, outn = 0;
            uint8_t* graw = disc_file(nm, &gn_raw);
            uint8_t* gear = graw ? racer_pack_unpack(graw, gn_raw, &gn) : NULL;
            free(graw);
            char report[256] = "";
            uint8_t* out = racer_pack_compose(chr, chn, gear, gn, ref, refn, a->rebind, a->nrebind, &outn, report, sizeof report);
            free(gear);
            if (!out) { rt_log("[chars] %s: %s not made: %s", a->name, nm, report); continue; }
            char disc[8], host[800];
            snprintf(disc, sizeof disc, "P%c%c%c%s", a->letter, nm[2], nm[3], len == 5 ? "M" : "");
            snprintf(host, sizeof host, "%s/%s", dir, disc);
            FILE* f = fopen(host, "wb");
            int ok = f && fwrite(out, 1, outn, f) == outn;
            if (f) fclose(f);
            free(out);
            if (!ok) { rt_log("[chars] %s: cannot write %s", a->name, host); continue; }
            add(disc, host, outn);
            made++;
            if (len == 4) a->has_model[(nm[2] - '0') * 10 + (nm[3] - '0')] = 1;
            board += strstr(report, "gear: 0 meshes") == NULL;
            if (!strcmp(nm + 2, "00") || (strstr(report, "worn") && len == 4)) rt_log("[chars] %s %s from %s: %s", a->name, disc, nm, report);
        }
        free(ref);
        made += borrow_gears(a, chr, chn, fst, dir, add);
        if (!strcasecmp(a->shoes_pack, "native")) {
            /* no body of its own: Sonic's, from the player's disc, without his board. Nobody sees it: it carries the clips, and the
             * model worn on the Shoes (running_shoes_model) is drawn on its joints */
            char host[800], disc[8];
            size_t rn = 0, un = 0;
            uint8_t* sonic = disc_file("PS00", &rn);
            uint8_t* body = sonic ? racer_pack_unpack(sonic, rn, &un) : NULL;
            free(sonic);
            float* rest = malloc(71 * 12 * sizeof(float));
            const int joints = body && rest ? racer_pack_rest(body, un, rest, 71) : 0;
            if (joints == 71 && a->shoes_model_ok && racer_pack_strip_gear(body, un) >= 0) {
                snprintf(disc, sizeof disc, "P%c98", a->letter);
                snprintf(host, sizeof host, "%s/%s", dir, disc);
                FILE* f = fopen(host, "wb");
                if (f && fwrite(body, 1, un, f) == un) { add(disc, host, un); a->shoes_rest = rest; rest = NULL; }
                if (f) fclose(f);
            }
            rt_log("[chars] %s: its Running Shoes model goes on Sonic's skeleton (%d joints)%s", a->name, joints, a->shoes_rest ? "" : ": NOT made");
            free(rest);
            free(body);
        } else if (a->shoes_pack[0]) {  /* its body for the Running Shoes (on the skeleton the borrowed clips were made on): P<l>98 */
            char sp[700], host[800], disc[8];
            snprintf(sp, sizeof sp, "%s/%s", a->dir, a->shoes_pack);
            size_t srawn = 0, sn = 0, outn = 0;
            uint8_t* sraw = read_file(sp, &srawn);
            uint8_t* sbody = sraw ? racer_pack_unpack(sraw, srawn, &sn) : NULL;
            free(sraw);
            char report[256] = "";
            uint8_t* out = sbody ? racer_pack_compose(sbody, sn, NULL, 0, NULL, 0, a->rebind, a->nrebind, &outn, report, sizeof report) : NULL;
            free(sbody);
{   /* shoes-body.pack -> shoes-body.rest: big-endian floats, 12 a joint */
                char rp[720];
                snprintf(rp, sizeof rp, "%s", sp);
                char* dot = strrchr(rp, '.');
                if (dot && strlen(dot) >= 5) memcpy(dot, ".rest", 6);
                size_t rn = 0;
                uint8_t* rb = read_file(rp, &rn);
                if (rb && rn == 71u * 48u && (a->shoes_rest = malloc(71 * 12 * sizeof(float))) != NULL)
                    for (int i = 0; i < 71 * 12; i++) {
                        uint32_t w = (uint32_t)rb[4 * i] << 24 | rb[4 * i + 1] << 16 | rb[4 * i + 2] << 8 | rb[4 * i + 3];
                        memcpy(&a->shoes_rest[i], &w, 4);
                    }
                free(rb);
                rt_log("[chars] %s: joint data of its Running Shoes body %s (%s, %u bytes)", a->name, a->shoes_rest ? "read" : "NOT read", rp, (unsigned)rn);
            }
            snprintf(disc, sizeof disc, "P%c98", a->letter);
            snprintf(host, sizeof host, "%s/%s", dir, disc);
            FILE* f = out ? fopen(host, "wb") : NULL;
            if (f && fwrite(out, 1, outn, f) == outn) { add(disc, host, outn); rt_log("[chars] %s %s: its Running Shoes body (%s)", a->name, disc, a->shoes_pack); }
            else rt_log("[chars] %s: its Running Shoes body %s not made: %s", a->name, a->shoes_pack, report);
            if (f) fclose(f);
            free(out);
        }
        if (a->shoes_wear[0]) {  /* the same body without what a worn model replaces: P<l>97 */
            char sp[700], host[800], disc[8];
            snprintf(sp, sizeof sp, "%s/%s", a->dir, a->shoes_wear);
            size_t srawn = 0, sn = 0, outn = 0;
            uint8_t* sraw = read_file(sp, &srawn);
            uint8_t* sbody = sraw ? racer_pack_unpack(sraw, srawn, &sn) : NULL;
            free(sraw);
            char report[256] = "";
            uint8_t* out = sbody ? racer_pack_compose(sbody, sn, NULL, 0, NULL, 0, a->rebind, a->nrebind, &outn, report, sizeof report) : NULL;
            free(sbody);
            snprintf(disc, sizeof disc, "P%c97", a->letter);
            snprintf(host, sizeof host, "%s/%s", dir, disc);
            FILE* f = out ? fopen(host, "wb") : NULL;
            if (f && fwrite(out, 1, outn, f) == outn) { add(disc, host, outn); a->shoes_wear_ok = 1; rt_log("[chars] %s %s: its body under the model worn on the Shoes (%s)", a->name, disc, a->shoes_wear); }
            else rt_log("[chars] %s: its body %s not made: %s", a->name, a->shoes_wear, report);
            if (f) fclose(f);
            free(out);
        }
        if (any_glb) {  /* its boardless file (gears with their own model): the pack as it is, rebinds applied */
            size_t outn = 0;
            char report[256] = "";
            uint8_t* out = racer_pack_compose(chr, chn, NULL, 0, NULL, 0, a->rebind, a->nrebind, &outn, report, sizeof report);
            if (out) {
                char host[800], disc[8];
                snprintf(host, sizeof host, "%s/P%c" BOARDLESS, dir, a->letter);
                FILE* f = fopen(host, "wb");
                int ok = f && fwrite(out, 1, outn, f) == outn;
                if (f) fclose(f);
                free(out);
                if (ok) {
                    snprintf(disc, sizeof disc, "P%c" BOARDLESS, a->letter);
                    add(disc, host, outn);
                    snprintf(disc, sizeof disc, "P%c" BOARDLESS "M", a->letter);
                    add(disc, host, outn);
                }
            }
        }
        free(chr);
        rt_log("[chars] %s: id %d, base %s, letter %c, %d racer files (%d with the base's gear meshes)", a->name, a->id,
               k_names[a->base], a->letter, made, board);
    }
    if (any_glb) {  /* the game's own characters: their default-gear files with the board taken out */
        char dir[700];
        int made = 0;
        snprintf(dir, sizeof dir, "%s/boardless", cache);
        make_dir(dir);
        for (int id = 0; id < 17; id++) {
            if (id == 11) continue;  /* Super Sonic: Sonic's files */
            for (int m = 0; m < 2; m++) {
                char nm[8], disc[8], host[800];
                snprintf(nm, sizeof nm, "P%c00%s", k_letters[id], m ? "M" : "");
                size_t rn = 0, un = 0;
                uint8_t* raw = disc_file(nm, &rn);
                uint8_t* un_p = raw ? racer_pack_unpack(raw, rn, &un) : NULL;
                free(raw);
                if (!un_p) continue;
                if (racer_pack_strip_gear(un_p, un) >= 0) {
                    snprintf(disc, sizeof disc, "P%c" BOARDLESS "%s", k_letters[id], m ? "M" : "");
                    snprintf(host, sizeof host, "%s/%s", dir, disc);
                    FILE* f = fopen(host, "wb");
                    int ok = f && fwrite(un_p, 1, un, f) == un;
                    if (f) fclose(f);
                    if (ok) { add(disc, host, un); made++; }
                }
                free(un_p);
            }
        }
        rt_log("[gears] %d boardless racer files for gears with their own model", made);
        /* a bike: the riders' own files of the copied bike (its seat and hands), without it: P<letter>B<A + gear> */
        for (int k = 0; k < g_ngears; k++) {
            AddedGear* g = &g_gears[k];
            if (g->kind != 2 || !g->glb || g->stats_from < 25 || g->stats_from > 34) continue;
            for (int id = 0; id < 17; id++) {
                if (id == 11 || (g->restricted && !(g->riders >> id & 1u))) continue;
                for (int m = 0; m < 2; m++) {
                    char nm[8], disc[8], host[800];
                    size_t rn = 0, un = 0;
                    /* a rider with Running Gear of the air kind wears it here too (user, 2026-12-28): the body of his skates' file, whose
                     * stock shoes rr_anim.c replaces; the same joints, and hands for every gear */
                    const int row = rs_row_of_character(id), air = row >= 0 && rs_row(row)->style == RS_STYLE_AIR;
                    snprintf(nm, sizeof nm, "P%c%02d%s", k_letters[id], air ? 70 : g->stats_from + 15, m && !air ? "M" : "");  /* (the split-screen body has other parts) */
                    uint8_t* raw = disc_file(nm, &rn);
                    uint8_t* pack = raw ? racer_pack_unpack(raw, rn, &un) : NULL;
                    free(raw);
                    if (!pack) continue;
                    if (air) {
                        size_t bn = 0, bu = 0, on = 0;
                        char bike[8];
                        snprintf(bike, sizeof bike, "P%c%02d", k_letters[id], g->stats_from + 15);
                        uint8_t* braw = disc_file(bike, &bn);
                        uint8_t* bpack = braw ? racer_pack_unpack(braw, bn, &bu) : NULL;
                        uint8_t* both = bpack ? body_with_shadow(pack, un, bpack, bu, &on) : NULL;
                        free(braw);
                        free(pack);
                        if (both && !racer_pack_gear_rest(both, on, bpack, bu)) { free(both); both = NULL; }
                        if (both) { free(bpack); pack = both; un = on; }
                        else { pack = bpack; un = bu; }              /* his body of the copied bike's file then */
                        if (!pack) continue;
                    }
                    if (racer_pack_strip_gear(pack, un) >= 0) {
                        snprintf(disc, sizeof disc, "P%cB%c%s", k_letters[id], 'A' + k, m ? "M" : "");
                        snprintf(host, sizeof host, "%s/%s", dir, disc);
                        FILE* f = fopen(host, "wb");
                        int ok = f && fwrite(pack, 1, un, f) == un;
                        if (f) fclose(f);
                        if (ok) { add(disc, host, un); g->own_files |= 1u << id; }
                    }
                    free(pack);
                }
            }
            rt_log("[gears] %s: riders' files without the copied bike, riders %08X", g->name, g->own_files);
        }
    }
    rt_thread_start(preload_thread, NULL);
}

/* loader.c, after _Main.rel is linked: grown tables get the added characters' rows */
static const RecompMove* moved(uint32_t from) {
    for (unsigned i = 0; i < g_data_move_count; i++)
        if (g_data_moves[i].from == from) return &g_data_moves[i];
    return NULL;
}

/* gear.ini `trails = x y z`: a record's two trail-light blocks (+0xC8 cruising, +0x14C tricking; 0x84 bytes each: sizes
 * +0x00, places +0x40 as x y z per light, the body part and its pair at +0x70 / +0x74, count +0x81) get two lights at
 * x and -x. A copied gear with one light lends its size and body part to the second; one with none stays without. */
static void gear_trails(uint32_t rec, const float at[3]) {
    for (uint32_t b = rec + 0xC8; b <= rec + 0x14C; b += 0x84) {
        if (!ld8(b + 0x81)) continue;
        if (ld8(b + 0x81) == 1) {
            st32(b + 4, ld32(b));
            st8(b + 0x71, ld8(b + 0x70));
            st8(b + 0x75, ld8(b + 0x74));
            st8(b + 0x81, 2);
        }
        for (uint32_t i = 0; i < 2; i++)
            for (uint32_t k = 0; k < 3; k++) {
                float f = i && !k ? -at[k] : at[k];
                uint32_t w;
                memcpy(&w, &f, 4);
                st32(b + 0x40 + i * 12 + k * 4, w);
            }
    }
}

static void gears_linked(void) {
    if (!g_ngears) return;
    const RecompMove *t = moved(GEAR_TABLE), *sel = moved(GEAR_SELECTOR), *fl = moved(GEAR_FLAGS);
    if (!t || !sel || !fl) { rt_log("[gears] gear tables not moved: added gears left out"); return; }
    /* rows in use (the game's and the Running Shoes'), the highest flag, the selector's end */
    uint32_t used = 0, top = 0;
    for (uint32_t r = 0; r * GEAR_REC < t->cap; r++) {
        uint32_t rec = t->to + r * GEAR_REC;
        int any = 0;
        for (uint32_t i = 0; i < GEAR_REC && !any; i += 4) any = ld32(rec + i) != 0;
        if (!any) break;
        used = r + 1;
        if (ld8(rec + 5) > top) top = ld8(rec + 5);
    }
    uint32_t sel_end = sel->size;
    while (sel_end + 4 <= sel->cap && ld32(sel->to + sel_end)) sel_end += 4;
    for (int k = 0; k < g_ngears; k++) {
        AddedGear* g = &g_gears[k];
        uint32_t id = used + (uint32_t)k, flag = top + 1 + (uint32_t)k;
        if ((id + 1) * GEAR_REC > t->cap || id + 1 > fl->cap || sel_end + 4 > sel->cap || flag >= 88 ||
            g->stats_from < 0 || (uint32_t)g->stats_from >= used) {
            rt_log("[gears] %s: no room (gear %u, flag %u) or stats_from %d not a gear: left out", g->name, id, flag,
                   g->stats_from);
            continue;
        }
        uint32_t dst = t->to + id * GEAR_REC, src = t->to + (uint32_t)g->stats_from * GEAR_REC;
        memcpy(mem_phys(dst), mem_phys(src), GEAR_REC);
        if (g->trails > 0) gear_trails(dst, g->trail);
        else if (g->trails < 0) { st8(dst + 0xC8 + 0x81, 0); st8(dst + 0x14C + 0x81, 0); }
        g->from_model = (int)ld8(src + 5);
        st32(dst, 0xFFFFFFFFu);  /* a rider list is checked by char_slots_gear_rider (the game's mask knows 17 ids) */
        /* +5, the model number, stays the copied gear's: the game looks things up by it (where the jump-charge vortex
         * sits, among others), and a number past its own gears put the vortex beside the board (user, 2026-12-22).
         * The flag (ownership, gear list) is the new one, in the flag and selector tables. */
        st8(dst + 5, (uint8_t)g->from_model);
        st8(fl->to + id, (uint8_t)flag);
        st16(sel->to + sel_end, (uint16_t)flag);
        st16(sel->to + sel_end + 2, 0xFFFFu);
        sel_end += 4;
        g->id = (int)id;
        g->flag = (int)flag;
        if ((int)id > g_gear_last) g_gear_last = (int)id;
        rt_log("[gears] %s: gear %u (a copy of gear %d), flag %u, riders %08X", g->name, id, g->stats_from, flag, g->riders);
    }
}

/* patches.txt: the Player Entry gear cycler (f_81941560) wraps after the last gear id, added gears included */
int char_slots_gear_last(void) {
    int rs_gear_of_row(int row);
    int last = g_gear_last;
    for (int row = 0; row < 6; row++) if (rs_gear_of_row(row) > last) last = rs_gear_of_row(row);  /* added characters' Shoes */
    return last;
}
/* the added gear of a gear id (racer +0xBB), -1 = none; its name (folder gear/<Name>/ for the renderer) */
int registry_gear_index(int gear) {
    for (int k = 0; k < g_ngears; k++)
        if (g_gears[k].id == gear && g_gears[k].flag) return k;
    return -1;
}
int char_slots_gear_kind(int gear) { const int k = registry_gear_index(gear); return k >= 0 ? g_gears[k].kind : -1; }
/* patches.txt, the end of the game's stat constructor (818F2604), as rs_stats_built: gear.ini speed = <factor> */
void char_slots_stats_built(uint32_t racer) {
    const uint32_t d = racer - RACERS;
    if (d >= 8u * RACER_SIZE || d % RACER_SIZE) return;
    const int k = registry_gear_index((int)ld8(racer + 0xBB));
    if (k < 0 || (g_gears[k].speed == 1.0f && !g_gears[k].ability_name[0])) return;
    for (uint32_t lv = 0; lv < 3; lv++) {
        const uint32_t b = racer + 0x8DCu + lv * 0x38u;
        static const uint8_t at[4] = {0x00, 0x04, 0x08, 0x34};  /* the three speed steps, the boost */
        for (int i = 0; i < 4; i++) { union { float f; uint32_t u; } v; v.u = ld32(b + at[i]); v.f *= g_gears[k].speed; st32(b + at[i], v.u); }
        rt_log("[gears] %s Lv. %u: top %.1f, boost %.1f km/h", g_gears[k].name, lv + 1, (double)u32_as_f32(ld32(b + 8)) * 216.0, (double)u32_as_f32(ld32(b + 0x34)) * 216.0);
    }
    void chaos_stats_built(uint32_t r);
    if (g_gears[k].ability_name[0]) chaos_stats_built(racer);   /* what a special ability costs */
}
const char* registry_gear_name(int gear) { int k = registry_gear_index(gear); return k >= 0 ? g_gears[k].name : NULL; }

/* gear.ini `boost = running-gear`: a boost on this racer's gear is drawn and heard as a Running Gear boost (the
 * effect, the shock ring and its boom, the boost sound: rr_anim.c, shoes_gear.c shock_step, shoe_boost.h). Picture
 * and sound only: the gear's statistics and what a boost does stay its own. 0 = no, 1 = in the Running Gear's
 * standard colours, 2 = in the colours of this character's own Running Gear when that is the air kind (Shadow's). */
int char_slots_gear_boost(uint32_t racer) {
    if (!g_ngears || racer < RACERS || racer >= RACERS + 8 * RACER_SIZE) return 0;
    const int k = registry_gear_index((int)ld8(racer + 0xBB));
    if (k < 0 || !g_gears[k].rg_boost) return 0;
    const int row = rs_row_of_character((int)ld8(racer + 0xBA));
    return row >= 0 && rs_row(row)->style == RS_STYLE_AIR ? 2 : 1;
}

/* once a frame after linking (game_mods.c frame order): added gears are owned from the start (in memory) */
void char_slots_gears_frame(void) {
    for (int k = 0; k < g_ngears; k++) {
        if (!g_gears[k].flag) continue;
        uint32_t status = GEAR_STATUS + (uint32_t)g_gears[k].flag;
        if (!(ld8(status) & 1)) st8(status, (uint8_t)(ld8(status) | 1));
    }
}

static const Added* added_of(int id);
/* patches.txt, the SDK's path lookup: racer files of a racer on an added gear with its own model */
void char_slots_path(Cpu* cpu) {
    uint32_t name = cpu->r[3];
    if ((!g_ngears && !g_nadded) || (name & 0xC0000000u) != 0x80000000u) return;
    char s[32];
    int n = 0;
    while (n < 31 && (s[n] = (char)ld8(name + (uint32_t)n)) != 0) n++;
    s[n] = 0;
    const char* slash = strrchr(s, '/');
    int b = slash ? (int)(slash - s) + 1 : 0, len = n - b;
    {
        static int log = -1;
        if (log < 0) log = getenv("SR_PATHLOG") != NULL;
        if (log && len <= 6) rt_log("[path] %s (lr %08X)", s, cpu->lr);
    }
    if (len == 3 && (s[b] == 'P' || s[b] == 'p') && isalpha((unsigned char)s[b + 2])) {
        /* a set the game asks for by the base racer's letter (the attack file, P<letter>P): an added racer that brings
         * its own (files = <folder>) gets that one, unless the base character itself is racing too (one file per
         * name is loaded) */
        const char want = (char)toupper((unsigned char)s[b + 1]), set = (char)toupper((unsigned char)s[b + 2]);
        /* the game asks once per racer, in racer order: the n-th request of a burst belongs to the n-th racer whose
         * sets carry this letter (requests more than two seconds apart start a new burst) */
        static uint64_t last_at;
        static unsigned seq[26][26];
        const uint64_t now_t = rt_ticks();
        if (now_t - last_at > 2ull * 40500000ull) memset(seq, 0, sizeof seq);
        last_at = now_t;
        if (want < 'A' || want > 'Z') return;
        for (uint32_t r = 0; r < 8; r++) {
            /* a racer on its Running Shoes that brings a riding set for them (native/P_Z: its base's skate set without
             * the attack props, so no weapon shows while it runs): that file. The game asks for an added character's
             * sets by its own letter. */
            int rs_row_of_gear(uint32_t gear);
            const Added* a = added_of((int)ld8(RACERS + r * RACER_SIZE + 0xBA));
            if (!a || toupper((unsigned char)a->letter) != want || a->shoes_row < 0 || !a->own_set['Z' - 'A'] ||
                rs_row_of_gear(ld8(RACERS + r * RACER_SIZE + 0xBB)) != a->shoes_row)
                continue;
            st8(name + (uint32_t)b + 2, 'Z');
            rt_log("[chars] %s on its Running Shoes: P%c%c read as P%cZ (racer %u)", a->name, want, set, want, r);
            return;
        }
        /* The game asks once for each racer that needs the set, in racer order, and a riding set only for the racers
         * whose gear rides that way (O a board, B a bike, S skates and Running Gear; any other set, the attack file
         * P, is every racer's). Counting every racer of the letter gave Shadow on his Running Gear the skate set of
         * a Silver on a board in front of him: the race stopped while loading (found 2026-12-25, three-copy room).
         * And while the base character itself needs the set too, nobody's request is renamed: one file is loaded
         * under that name, and it has to be the base's own. */
        unsigned char needs[8];
        int base_too = 0;
        {
            const RecompMove* gt = moved(GEAR_TABLE);
            for (uint32_t r = 0; r < 8; r++) {
                const int id = (int)ld8(RACERS + r * RACER_SIZE + 0xBA);
                const Added* a = added_of(id);
                const char l = a ? (a->base >= 0 ? k_letters[a->base] : 0) : id >= 0 && id < 17 ? k_letters[id] : 0;
                needs[r] = l == want;
                if (needs[r] && (set == 'O' || set == 'S' || set == 'B')) {
                    const uint32_t gear = ld8(RACERS + r * RACER_SIZE + 0xBB);
                    int rs_row_of_gear(uint32_t gear);
                    char rides = 0;
                    if (rs_row_of_gear(gear) >= 0) rides = 'S';
                    else if (gt && (gear + 1) * GEAR_REC <= gt->cap) {
                        const uint32_t kind = ld8(gt->to + gear * GEAR_REC + 4);
                        rides = kind == 0 ? 'O' : kind == 1 ? 'S' : kind == 2 ? 'B' : 0;
                    }
                    if (rides && rides != set) needs[r] = 0;
                }
                if (needs[r] && !a) base_too = 1;
            }
        }
        if (base_too) return;
        unsigned nth = seq[want - 'A'][set - 'A']++, seen = 0;
        for (uint32_t r = 0; r < 8; r++) {
            const int id = (int)ld8(RACERS + r * RACER_SIZE + 0xBA);
            const Added* a = added_of(id);
            if (!needs[r] || seen++ != nth) continue;
            if (a && a->own_set[set - 'A']) {
                st8(name + (uint32_t)b + 1, (uint8_t)a->letter);
                rt_log("[chars] %s: P%c%c is its own file (racer %u)", a->name, want, set, r);
            }
            break;
        }
        return;
    }
    if ((len != 4 && !(len == 5 && (s[b + 4] == 'M' || s[b + 4] == 'm'))) || (s[b] != 'P' && s[b] != 'p')) return;
    if (s[b + 2] < '0' || s[b + 2] > '9' || s[b + 3] < '0' || s[b + 3] > '9') return;
    int model = (s[b + 2] - '0') * 10 + (s[b + 3] - '0');
    /* A gear with its own model keeps its copied gear's model number, so the name alone does not say it: a racer
     * whose files carry this letter and who rides such a gear reads the boardless file instead (its own board would
     * show under ours). Racers drawn by our renderer (render = gltf) need nothing: their game model is not shown. */
    const char letter = (char)toupper((unsigned char)s[b + 1]);
    for (uint32_t r = 0; r < 8; r++) {
        const uint32_t racer = RACERS + r * RACER_SIZE;
        const int id = (int)ld8(racer + 0xBA), k = registry_gear_index((int)ld8(racer + 0xBB));
        if (k < 0 || !g_gears[k].glb || g_gears[k].from_model != model) continue;
        const Added* a = added_of(id);
        if (a ? a->gltf : 0) continue;
        const char own = a ? (char)toupper((unsigned char)a->letter) : id >= 0 && id < 17 ? k_letters[id] : 0;
        if (own != letter) continue;
        const int bike = !a && id < 17 && (g_gears[k].own_files >> id & 1u);
        if (g_gears[k].kind == 2 && !bike) continue;
        st8(name + (uint32_t)b + 2, (uint8_t)(bike ? 'B' : BOARDLESS[0]));
        st8(name + (uint32_t)b + 3, (uint8_t)(bike ? 'A' + k : BOARDLESS[1]));
        rt_log("[gears] %s: %s reads the boardless file (racer %u)", g_gears[k].name, s + b, r);
        return;
    }
}

static void faces_setup(void);
static void map_icons_setup(void);
void char_slots_linked(void) {
    faces_setup();
    map_icons_setup();
    gears_linked();
    if (!g_nadded) return;
    const RecompMove* info = NULL;
    for (unsigned i = 0; i < g_data_move_count; i++)
        if (g_data_moves[i].from == INFO_TABLE) info = &g_data_moves[i];
    if (!info) { rt_log("[chars] the character info table is not moved: added characters left out"); return; }
    for (int k = 0; k < g_nadded; k++) {
        const Added* a = &g_added[k];
        if (!a->letter || (uint32_t)(a->id + 1) * INFO_ROW > info->cap) continue;
        uint32_t row = info->to + (uint32_t)a->id * INFO_ROW;
        memcpy(mem_phys(row), mem_phys(info->to + (uint32_t)a->base * INFO_ROW), INFO_ROW);
        st8(row + 3, (uint8_t)a->letter);
        if (a->type >= 0) { st8(row + 0, (uint8_t)a->type); st8(row + 1, (uint8_t)a->type); }
        if (a->has_camera) { float f = a->camera; uint32_t u; memcpy(&u, &f, 4); st32(row + 8, u); }
        if (a->has_speed) { float f = a->speed; uint32_t u; memcpy(&u, &f, 4); st32(row + 0xC, u); }
        for (int g = 0; g < 4; g++)
            if (a->has_stars[g])
                for (int l = 0; l < 3; l++) st8(row + 0x10 + 4 * (uint32_t)g + (uint32_t)l, (uint8_t)a->stars[g][l]);
    }
    for (int t = 0; t < 2; t++) {
        const RecompMove* v = NULL;
        for (unsigned i = 0; i < g_data_move_count; i++)
            if (g_data_moves[i].from == k_voice_tables[t]) v = &g_data_moves[i];
        if (!v) { rt_log("[chars] voice table %08X not moved: added characters use their base's voice", k_voice_tables[t]); continue; }
        for (int k = 0; k < g_nadded; k++) {
            const Added* a = &g_added[k];
            if ((uint32_t)(a->id + 1) * VOICE_ROW > v->cap) continue;
            uint32_t row = v->to + (uint32_t)a->id * VOICE_ROW;
            memcpy(mem_phys(row), mem_phys(v->to + (uint32_t)a->base * VOICE_ROW), VOICE_ROW);
            if (a->silent[t][0]) memcpy(mem_phys(row), a->silent[t], 16);  /* else the base's bank: its voice */
        }
    }
    rt_log("[chars] %d added characters in the character info and voice tables", g_nadded);
}

/* Player Entry cursor (f_819417DC(racer r3, direction r4: 0 right, 2 other row, else left), patches.txt): the second
 * row continues past id 16 with the added characters (RIGHT from 16 -> 17, ..., the last added -> 8; LEFT the other
 * way), and the row toggle from an added id goes to the first row's last tile. Returns 1 when it moved the cursor
 * itself; 0 runs the game's own code. Reads the racer's id as stored (real). */
/* The Player Entry cursor on the added characters' page (page 2: cell = id - 17, filled in order). Directions as the
 * game's (0 right, 1 left, 2 and up: the other row). Page 1 is the game's own. */
static int rows_cursor(Cpu* c);
int char_slots_cursor(Cpu* c) { return rows_cursor(c); }

/* test switch (frame end): SR_CHARSLOT=<racer>:<Name>[@frame] sets the racer's character id, at that game frame
 * (default: whenever it differs, from frame 1) */
/* An added character's own voice (voices/<Name>/, voice_bank.c, the same player as every added character): in a race
 * each racer holding an added id speaks with its bank. The game's own voice is never heard for it: voice = none gives
 * the racer a silent copy of the base's bank (Blaze never sounds like Amy); with no voices/<Name>/ folder, or an event
 * with no line, the racer stays silent. Who speaks: racers that started the race human-driven (the game's computer
 * racers are silent; SR_VOICE_CPU=1 lets them speak, for tests where the AI drives player 1). Render side only:
 * game memory is only read, so online state and checksums are not touched.
 * Events, from the racer's own state (notes/game-addresses.md):
 *   boost    +0xA28 bit 0x400 rising
 *   jump     state byte +0x1034 becomes 6
 *   trick    a trick lands with rank A or better (the game's rank display is made: char_slots_trick_landed)
 *   land     a trick lands with the lowest rank (a bad landing)
 *   (jump also covers a ramp that goes straight into a trick jump, states 8-13)
 *   damage   state enters 17 (spin) or 22 (knocked down), or the racer is hit by a boost attack
 *   attack   the racer's boost attack hits someone (81897034, shoes_attack_entry -> char_slots_attack)
 *   victory / place / defeat   at the finish (+0xBC 0 -> 1 with laps done +0x102B > 0, or for player 1 the race phase
 *            0xE -> 0xA): place +0x102C 0 = victory,
 *            1-3 = place, 4+ = defeat
 *   select   Player Entry: the player confirms the character (char_slots_grid)
 * One line at a time, 1.5 s quiet after a line; the finish line always speaks. */
#include "voice_bank.h"
#define STEP_COUNTER 0x8021BB64u
static uint8_t g_hit_pending[8];  /* bit 0 attacked someone, bit 1 was hit */
/* patches.txt, 81877538: a trick landed and the game makes its rank display (rank = racer +0x9FF, stored in the
 * display's work +0x0D). Kept until the voice pass: rank + 1, 0 = none. */
#define TRICK_RANK_A 2
static uint8_t g_trick_rank[8];
void char_slots_trick_landed(uint32_t racer, uint32_t rank) {
    uint32_t r = (racer - RACERS) / RACER_SIZE;
    if (racer < RACERS || r >= 8) return;
    g_trick_rank[r] = (uint8_t)(rank + 1);
    if (getenv("SR_TRICKRANK")) rt_log("[trickrank] racer %u rank %u step %u", r, rank & 0xFF, ld32(0x8021BB64u));
}
void char_slots_attack(uint32_t attacker, uint32_t victim) {
    uint32_t a = (attacker - RACERS) / RACER_SIZE, v = (victim - RACERS) / RACER_SIZE;
    if (attacker >= RACERS && a < 8) g_hit_pending[a] |= 1;
    if (victim >= RACERS && v < 8) g_hit_pending[v] |= 2;
}
static const Added* added_of(int id);
static const Added* added_of(int id) { return id >= FIRST_ADDED && id < FIRST_ADDED + g_nadded ? &g_added[id - FIRST_ADDED] : NULL; }
static void char_slots_voices(void) {
    static int bound[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    static uint32_t last_flags[8], last_line[8];
    static uint8_t last_state[8], was_done[8], speaks[8], finished[8], last_laps[8];
    static int cpu_too = -1;
    if (cpu_too < 0) cpu_too = getenv("SR_VOICE_CPU") != NULL;
    uint32_t mode = GAME_MODE();
    int racing = mode == GAME_TOP_MODE_RACE || mode == GAME_TOP_MODE_MULTIPLAYER;
    uint32_t phase = ld32(GAME_RACE_PHASE);
    static uint32_t last_phase;
    int before_start = phase == 0x10u, p1_finished = last_phase == 0xEu && phase == 0xAu;  /* player 1's line */
    last_phase = phase;
    uint32_t step = ld32(STEP_COUNTER);
    for (int r = 0; r < 8; r++) {
        uint32_t racer = RACERS + (uint32_t)r * RACER_SIZE;
        const Added* a = racing ? added_of((int)ld8(racer + 0xBA)) : NULL;
        int want = a ? a->id : -1;
        if (want != bound[r]) {
            if (a || bound[r] >= 0) voice_bank_set_racer(r, a ? a->name : NULL);
            bound[r] = want;
            last_flags[r] = last_line[r] = 0;
            last_state[r] = 0;
            was_done[r] = 1;
            speaks[r] = 0;
        }
        uint8_t pending = g_hit_pending[r];
        g_hit_pending[r] = 0;
        if (!a) g_trick_rank[r] = 0;
        if (!a) continue;
        uint8_t done = ld8(racer + 0xBC) != 0, state = ld8(racer + 0x1034);
        uint32_t flags = ld32(racer + 0xA28u);
        {   /* the walk to the start line begins (the game's animation 86): the intro line */
            static uint32_t last_clip[8];
            const uint32_t clip = ld32(racer + 0x764u);
            if (clip == 86u && last_clip[r] != 86u && state == 1 && (!done || cpu_too)) voice_bank_play(r, VOICE_INTRO);
            last_clip[r] = clip;
        }
        {   /* effect sounds over the game's own: while the boost lasts, and through an attack of a level */
            static uint8_t fx_boost[8], fx_attack[8];
            const int boosting = !before_start && speaks[r] && boost_fx_now(a, racer);
            int rs_row_of_gear(uint32_t gear);
            const int on_gear = a->gear_boost && a->shoes_row >= 0 && rs_row_of_gear(ld8(racer + 0xBBu)) == a->shoes_row, fire = on_gear ? a->gear_boost : a->boost_snd;
            if (fire && boosting != fx_boost[r]) voice_bank_sound(r, fire, boosting);
            if (on_gear && boosting && a->gear_loop) voice_bank_sound_keep(r, a->gear_loop);
            fx_boost[r] = (uint8_t)boosting;
            const unsigned lv = ld8(racer + 0x102Eu);
            const int attacking = !before_start && speaks[r] && state == 0x15 && lv < 3 && a->attack_snd[lv] ? (int)lv + 1 : 0;
            if (attacking != fx_attack[r]) {
                if (fx_attack[r]) voice_bank_sound(r, a->attack_snd[fx_attack[r] - 1], 0);
                if (attacking) voice_bank_sound(r, a->attack_snd[attacking - 1], 1);
            }
            fx_attack[r] = (uint8_t)attacking;
        }
        if (before_start) {  /* a new race: human-driven racers speak (the finish hands them to the computer later) */
            speaks[r] = !done || cpu_too;
            finished[r] = 0;
            last_laps[r] = 0;
            was_done[r] = done;
            last_flags[r] = flags;
            last_state[r] = state;
            continue;
        }
        int event = -1, force = 0;
        uint8_t laps = ld8(racer + 0x102Bu);
        int ai_line = cpu_too && laps >= 3 && last_laps[r] < 3;  /* tests only: an AI-driven racer's third lap */
        last_laps[r] = laps;
        if (!finished[r] && ((done && !was_done[r] && laps > 0) || (r == 0 && p1_finished) || ai_line)) {
            finished[r] = 1;  /* one finish line per race */
            /* the finish: the racer handed to the computer after a lap at least (not the test hand-over at the start),
             * or player 1's finish line (the race phase, which also works while the AI drives) */
            unsigned place = ld8(racer + 0x102Cu);
            event = place == 0 ? VOICE_VICTORY : place <= 3 ? VOICE_PLACE : VOICE_DEFEAT;
            force = 1;
            if (cpu_too) speaks[r] = 1;
        } else if (!done || cpu_too) {
            int trick = state >= 8 && state <= 13, was_trick = last_state[r] >= 8 && last_state[r] <= 13;
            /* state 17 is not a hit: a stage's automatic section put the racer in it and the hurt line was heard there
             * (user, Splash Canyon, 2026-12-24) */
            if (pending & 2 || (state == 22 && state != last_state[r])) event = VOICE_DAMAGE;
            else if (pending & 1) event = VOICE_ATTACK;
            else if (g_trick_rank[r]) {  /* a trick landed: the success line from rank A up (user, 2026-12-21) */
                if (g_trick_rank[r] - 1 >= TRICK_RANK_A) event = VOICE_TRICK;
                else if (g_trick_rank[r] - 1 == 0) event = VOICE_LAND;  /* the lowest rank: a bad landing (user, 2026-12-23) */
            }
            else if ((state == 6 && last_state[r] != 6) || (trick && !was_trick && last_state[r] != 6))
                event = VOICE_JUMP;  /* the take-off: a jump, or a ramp straight into a trick jump */
            else if ((flags & 0x400u) && !(last_flags[r] & 0x400u)) event = VOICE_BOOST;
        }
        was_done[r] = done;
        last_flags[r] = flags;
        last_state[r] = state;
        g_trick_rank[r] = 0;
        if (event < 0 || !speaks[r]) continue;
        if (!force && last_line[r] && step - last_line[r] < 90u) continue;
        last_line[r] = step ? step : 1;
        voice_bank_play(r, event);
    }
}

/* Player Entry, once a frame (char_slots_grid): when a player confirms an added character (work +0x38 + seat goes
 * 1 -> 2 / 3, the gear list opens) the gear list starts on the character's own gear (default_gear = <added gear>). */
static int g_gear_ring_start[8] = {-1, -1, -1, -1, -1, -1, -1, -1};  /* per racer: the game's own first gear (char_slots_gear_step) */
static void char_slots_default_gear(uint32_t work) {
    static uint8_t last[4];
    for (uint32_t seat = 0; seat < 4; seat++) {
        uint8_t st = ld8(work + 0x38 + seat);
        const Added* a = added_of((int)ld8(RACERS + seat * RACER_SIZE + 0xBA));
        if (a && a->default_gear[0] && last[seat] == 1 && (st == 2 || st == 3))
            for (int k = 0; k < g_ngears; k++)
                if (g_gears[k].id && !strcasecmp(g_gears[k].name, a->default_gear)) {
                    st8(RACERS + seat * RACER_SIZE + 0xBB, (uint8_t)g_gears[k].id);
                    g_gear_ring_start[seat] = g_gears[k].id;  /* the Running Gear comes right after it (gear_running) */
                    rt_log("[chars] %s: gear list starts on %s (gear %d)", a->name, g_gears[k].name, g_gears[k].id);
                }
        last[seat] = st;
    }
}

/* patches.txt, 8193FA1C (Player Entry's "selected" voice line of a character, from the menu's voice bank): for an
 * added character the game would say its base's line (Silver: Rouge's, Blaze: Amy's). Its own select line plays
 * instead (voices/<Name>/, event select; none = silent). 1 = the game's line is skipped. */
int char_slots_mute_select(void) {
    int r = g_select_racer;
    g_select_racer = -1;
    if (r < 0 || r >= 8) return 0;
    const Added* a = added_of((int)ld8(RACERS + (uint32_t)r * RACER_SIZE + 0xBA));
    if (!a) return 0;
    voice_bank_set_racer(r, a->name);
    voice_bank_play(r, VOICE_SELECT);
    return 1;
}

void char_slots_frame(void) {
    char_slots_gears_frame();
    {   /* SR_GEARLOG=1: every gear's rider mask and kind, once, ten seconds in (who the game lets ride what) */
        static unsigned n;
        const RecompMove* t = moved(GEAR_TABLE);
        if (++n == 600 && t && getenv("SR_GEARLOG"))
            for (uint32_t g = 0; (g + 1) * GEAR_REC <= t->cap && g < 64; g++)
                rt_log("[gearlog] gear %u: riders %08X kind %u", g, ld32(t->to + g * GEAR_REC), ld8(t->to + g * GEAR_REC + 4));
    }
    if (g_nadded) char_slots_voices();
    static int racer = -2, id = -1;  /* racer -1: no SR_CHARSLOT */
    static unsigned at, frame;
    if (racer == -2) {
        racer = -1;
        const char* e = getenv("SR_CHARSLOT");
        char name[32] = "";
        int r;
        if (e && sscanf(e, "%d:%31[^@]@%u", &r, name, &at) >= 2 && r >= 0 && r < 8) {
            for (int i = 0; i < g_nadded; i++)
                if (!strcasecmp(g_added[i].name, name)) id = g_added[i].id;
            if (id >= 0) racer = r;
            rt_log("[chars] test: racer %d %s %s%s", r, id >= 0 ? "becomes" : "cannot become (not installed)", name,
                   at ? " at a set frame" : "");
        }
    }
    frame++;
    {   /* SR_CHARCURSOR=<frame>:<direction>[,...] (tests): one Player Entry cursor step for racer 0, through the game's
         * own cursor function (scripted D-pad presses do not move player 1's cursor) */
        static const char* list = (const char*)1;
        if (list == (const char*)1) list = getenv("SR_CHARCURSOR");
        for (const char* q = list; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL) {
            unsigned f = 0, d = 0;
            if (sscanf(q, "%u:%u", &f, &d) != 2 || f != frame) continue;
            void f_819417DC(Cpu* c);
            Cpu g;
            memset(&g, 0, sizeof g);
            g.r[1] = 0x81B3E000u;
            g.r[3] = RACERS;
            g.r[4] = d;
            g.r[5] = 0x81B3D000u;  /* the "taken" bytes (read as free by patches.txt) */
            uint32_t was = ld8(RACERS + 0xBA);
            f_819417DC(&g);
            rt_log("[chars] cursor test frame %u: direction %u, id %u -> %u", frame, d, was, ld8(RACERS + 0xBA));
        }
    }
    if (racer < 0 || (at && frame != at)) return;
    uint32_t r = RACERS + (uint32_t)racer * RACER_SIZE;
    if (ld8(r + 0xBA) != (uint32_t)id) {
        st8(r + 0xBA, (uint8_t)id);
        rt_log("[chars] test: racer %d is now id %d (frame %u)", racer, id, frame);
    }
}

/* ---- Player Entry: the added character's card picture ----------------------------------------------------------
 *
 * The card's picture is a sprite of the menu file (object +0x88; per id the game reads 819D3758[id], Amy's 0xBD =
 * texture 62 of the menu's list, a 128 x 128 C8). shoes_gear.c copies the menu's texture and sprite lists into free
 * guest RAM once per load; each added character with a picture gets one texture entry and one whole-texture sprite
 * appended there. The texture is an 8 x 8 RGBA8 placeholder in guest RAM; the renderer draws the character's PNG in
 * its place at the PNG's own size (gx_texture.c, gx_host_image). Nothing the game reads depends on the pixels, so
 * online play is unaffected; each machine shows the picture it has. */
#include "third_party/stb_image.h"

#define CARD_MARKS 0x81AFC000u  /* 0x400 per character: three 8 x 8 placeholders (picture, name, tile), each after 0x20 bytes */
#define CARD_MARK_STRIDE 0x400u
void f_80031E2C(Cpu* c);  /* GXInitTexObj */
void gx_host_image(uint32_t addr, const uint8_t* rgba, uint32_t w, uint32_t h);
void shoes_menu_install(Cpu* c, uint32_t obj);

static int card_load(Added* a) {
    if (a->card_tried) return a->card_px != NULL;
    a->card_tried = 1;
    char path[600];
    snprintf(path, sizeof path, "%s/%s", a->dir, a->card);
    int w, h, n;
    uint8_t* px = stbi_load(path, &w, &h, &n, 4);
    if (!px) {
        rt_log("[chars] %s: no card picture (%s)", a->name, a->card);
        return 0;
    }
    if (w < 8 || h < 8 || w > 2048 || h > 2048) {
        rt_log("[chars] %s: card picture %dx%d left out (8 to 2048 pixels a side)", a->name, w, h);
        stbi_image_free(px);
        return 0;
    }
    a->card_px = px;
    a->card_w = w;
    a->card_h = h;
    rt_log("[chars] %s: card picture %s (%dx%d)", a->name, a->card, w, h);
    return 1;
}

/* one texture entry + one whole-texture sprite: an 8 x 8 RGBA8 placeholder at img (0x20 bytes of header room in
 * front), drawn as px (w x h) by the renderer; ew x eh: the size the menu lays the sprite out at. -1: lists full. */
static int menu_entry(Cpu* c, uint32_t td, uint32_t sp, uint32_t tmpl, uint32_t tex_cap, uint32_t sprite_cap, uint32_t img,
                      const uint8_t* px, int w, int h, int ew, int eh) {
    uint32_t t = ld32(td), te = ld32(td + 4), s = ld32(sp);
    if (t + 1 > tex_cap || s + 1 > sprite_cap) return -1;
    uint32_t e = te + t * 0x40u;
    for (uint32_t i = 0; i < 0x20; i += 4) st32(img - 0x20 + i, 0);
    for (int y = 0; y < 8; y++)  /* the placeholder: the picture point-sampled (what a renderer without the hook shows) */
        for (int x = 0; x < 8; x++) {
            const uint8_t* p = px + ((size_t)(y * h / 8) * (size_t)w + (size_t)(x * w / 8)) * 4;
            uint32_t blk = img + (uint32_t)((y / 4) * 2 + x / 4) * 64u, i = (uint32_t)((y % 4) * 4 + x % 4);
            st8(blk + 2 * i, p[3]);
            st8(blk + 2 * i + 1, p[0]);
            st8(blk + 32 + 2 * i, p[1]);
            st8(blk + 32 + 2 * i + 1, p[2]);
        }
    for (uint32_t i = 0; i < 0x40; i += 4) st32(e + i, ld32(tmpl + i));
    st32(e + 8, 0x2800u + t);
    st16(e + 0xC, (uint16_t)ew);
    st16(e + 0xE, (uint16_t)eh);
    Cpu g = *c;
    g.r[3] = e + 0x10;
    g.r[4] = img;
    g.r[5] = 8;
    g.r[6] = 8;
    g.r[7] = 6;  /* GX_TF_RGBA8 */
    g.r[8] = g.r[9] = 0;  /* clamp */
    g.r[10] = 0;  /* no mipmaps */
    f_80031E2C(&g);
    st32(e + 0x10, ld32(tmpl + 0x10));  /* filters as the template */
    st32(e + 0x30, img - 0x20);
    st32(td, t + 1);
    uint32_t r = sp + 8 + s * 0x14u;
    float one = 1.0f;
    uint32_t f1;
    memcpy(&f1, &one, 4);
    st32(r, t); st32(r + 4, 0); st32(r + 8, 0); st32(r + 12, f1); st32(r + 16, f1);
    st32(sp, s + 1);
    gx_host_image(img, px, (uint32_t)w, (uint32_t)h);
    return (int)s;
}

/* The name plate, in the look of the game's own (its plates are 162 x 32 strips of one sheet: slanted bold capitals in
 * the character's colour with a dark outline, long names on two lines, the second one set in). Letters come from the
 * menu font (menu_dynamic_word, one letter at a time); a capital the font lacks (Z) is its small letter drawn at
 * capital height. Colour: name_color = RRGGBB, else the card picture's strongest colour. Drawn at twice the size. */
int menu_dynamic_word(uint8_t* out, const char* text);  /* shoes_gear.c: 196 x 24 RGBA, white letters, dark edge */
int menu_font_has(char ch);
enum { WORD_W = 196, WORD_H = 24, PLATE_W = 162, PLATE_H = 32, NAME_W = PLATE_W * 2, NAME_H = PLATE_H * 2, LINE_W = 480 };

/* one line of letters as coverage (0..255), LINE_W x WORD_H; returns its width, the capital height in *cap */
static int name_line(const char* text, uint8_t* line, int* cap_top, int* cap_bottom) {
    static uint8_t word[WORD_W * WORD_H * 4];
    int top = WORD_H, bottom = -1;
    if (menu_dynamic_word(word, "H"))
        for (int y = 0; y < WORD_H; y++)
            for (int x = 0; x < WORD_W; x++)
                if (word[(y * WORD_W + x) * 4] == 255 && word[(y * WORD_W + x) * 4 + 3] > 128) {
                    if (y < top) top = y;
                    if (y > bottom) bottom = y;
                }
    if (bottom < 0) return 0;
    *cap_top = top;
    *cap_bottom = bottom;
    memset(line, 0, (size_t)LINE_W * WORD_H);
    int pen = 0;
    for (const char* t = text; *t; t++) {
        if (*t == ' ') { pen += 5; continue; }
        char ch = *t;
        int grow = 0;
        if (!menu_font_has(ch) && ch >= 'A' && ch <= 'Z' && menu_font_has((char)(ch + 32))) { ch = (char)(ch + 32); grow = 1; }
        if (!menu_dynamic_word(word, (char[]){ch, 0})) return 0;
        int x0 = WORD_W, x1 = -1, y0 = WORD_H, y1 = -1;
        for (int y = 0; y < WORD_H; y++)
            for (int x = 0; x < WORD_W; x++)
                if (word[(y * WORD_W + x) * 4] == 255 && word[(y * WORD_W + x) * 4 + 3] > 40) {
                    if (x < x0) x0 = x;
                    if (x > x1) x1 = x;
                    if (y < y0) y0 = y;
                    if (y > y1) y1 = y;
                }
        if (x1 < 0) { pen += 5; continue; }
        int gw = x1 - x0 + 1, gh = y1 - y0 + 1, dw = gw, dh = gh, dy = y0;
        if (grow) {  /* the small letter at capital height */
            dh = bottom - top + 1;
            dw = gw * dh / gh;
            dy = top;
        }
        for (int y = 0; y < dh; y++)
            for (int x = 0; x < dw && pen + x < LINE_W; x++) {
                int sx = x0 + x * gw / dw, sy = y0 + y * gh / dh;
                const uint8_t* q = word + (sy * WORD_W + sx) * 4;
                if (q[0] == 255 && dy + y < WORD_H) line[(dy + y) * LINE_W + pen + x] = q[3];
            }
        pen += dw + 1;
    }
    return pen;
}

static uint32_t name_colour(Added* a) {
    if (a->has_name_color) return a->name_color;
    if (!card_load(a)) return 0xE0E0E8u;
    double r = 0, g = 0, b = 0, wsum = 0;
    for (int i = 0; i < a->card_w * a->card_h; i++) {
        const uint8_t* p = a->card_px + (size_t)i * 4;
        if (p[3] < 200) continue;
        int mx = p[0] > p[1] ? (p[0] > p[2] ? p[0] : p[2]) : (p[1] > p[2] ? p[1] : p[2]);
        int mn = p[0] < p[1] ? (p[0] < p[2] ? p[0] : p[2]) : (p[1] < p[2] ? p[1] : p[2]);
        if (mx < 90 || mx - mn < 50) continue;  /* dark lines, whites and greys */
        double w = (double)(mx - mn);
        r += p[0] * w; g += p[1] * w; b += p[2] * w; wsum += w;
    }
    if (wsum <= 0) return 0xE0E0E8u;
    return (uint32_t)(r / wsum) << 16 | (uint32_t)(g / wsum) << 8 | (uint32_t)(b / wsum);
}

static int name_render(Added* a) {
    if (a->name_px) return 1;
    char up[48], l1[48] = "", l2[48] = "";
    size_t n = 0;
    for (const char* s = a->full_name[0] ? a->full_name : a->name; *s && n + 1 < sizeof up; s++)
        up[n++] = (char)(*s >= 'a' && *s <= 'z' ? *s - 32 : *s);
    up[n] = 0;
    char* sp = strchr(up, ' ');
    if (sp && n > 9) {  /* long names: the first word, then the rest set in (as the game's) */
        snprintf(l1, sizeof l1, "%.*s", (int)(sp - up), up);
        snprintf(l2, sizeof l2, "%s", sp + 1);
    } else snprintf(l1, sizeof l1, "%s", up);
    static uint8_t line[2][LINE_W * WORD_H];
    int top = 0, bottom = 0, lw[2] = {0, 0}, lines = l2[0] ? 2 : 1;
    lw[0] = name_line(l1, line[0], &top, &bottom);
    if (!lw[0]) return 0;
    if (lines == 2 && !(lw[1] = name_line(l2, line[1], &top, &bottom))) return 0;
    int cap = bottom - top + 1;
    float* cov = calloc((size_t)NAME_W * NAME_H, sizeof *cov);
    uint8_t* px = calloc((size_t)NAME_W * NAME_H, 4);
    if (!cov || !px) { free(cov); free(px); return 0; }
    const int edge = 3, lh = lines == 2 ? 23 : 34;       /* outline width, letter height in output pixels */
    const float slant = 0.32f;
    for (int k = 0; k < lines; k++) {
        float sc = (float)lh / (float)cap, indent = k ? 26.0f : 4.0f;
        float room = (float)NAME_W - indent - (float)lh * slant - 2.0f * edge - 2.0f;
        float sx = sc * 1.12f;                           /* a little wide, as the game's lettering */
        if ((float)lw[k] * sx > room) sx = room / (float)lw[k];
        int y_top = lines == 2 ? edge + 1 + k * (lh + 2 * edge + 1) : (NAME_H - lh) / 2;
        for (int y = 0; y < lh; y++)
            for (int x = 0; x < NAME_W; x++) {
                float fx = ((float)x - indent - edge - (float)(lh - y) * slant) / sx, fy = (float)top + (float)y / sc;
                float best = 0;
                for (int bold = 0; bold < 2; bold++) {   /* bold: the letter twice, a source pixel apart */
                    float gx = fx - (float)bold * 0.8f;
                    int ix = (int)floorf(gx), iy = (int)floorf(fy);
                    if (ix < 0 || ix + 1 >= LINE_W || iy < 0 || iy + 1 >= WORD_H) continue;
                    float ax = gx - (float)ix, ay = fy - (float)iy;
                    const uint8_t* L = line[k];
                    float v = (L[iy * LINE_W + ix] * (1 - ax) + L[iy * LINE_W + ix + 1] * ax) * (1 - ay) +
                              (L[(iy + 1) * LINE_W + ix] * (1 - ax) + L[(iy + 1) * LINE_W + ix + 1] * ax) * ay;
                    if (v > best) best = v;
                }
                float c = best / 255.0f * 1.6f;          /* firm edges from the soft font */
                if (y_top + y < NAME_H && c > cov[(y_top + y) * NAME_W + x]) cov[(y_top + y) * NAME_W + x] = c > 1 ? 1 : c;
            }
    }
    uint32_t rgb = name_colour(a);
    for (int y = 0; y < NAME_H; y++)
        for (int x = 0; x < NAME_W; x++) {
            float fill = cov[y * NAME_W + x], out = 0;
            for (int dy = -edge; dy <= edge; dy++)
                for (int dx = -edge; dx <= edge; dx++) {
                    int yy = y + dy, xx = x + dx;
                    if (yy < 0 || yy >= NAME_H || xx < 0 || xx >= NAME_W || dx * dx + dy * dy > edge * edge + 1) continue;
                    if (cov[yy * NAME_W + xx] > out) out = cov[yy * NAME_W + xx];
                }
            /* a lighter top, as the game's letters: fill colour brightened towards the top of each line */
            uint8_t* d = px + ((size_t)y * NAME_W + (size_t)x) * 4;
            float a_out = out > fill ? out : fill;
            if (a_out <= 0) continue;
            float cr = (float)(rgb >> 16 & 255), cg = (float)(rgb >> 8 & 255), cb = (float)(rgb & 255);
            float kf = a_out > 0 ? fill / a_out : 0;     /* fill over the dark edge (8, 12, 40) */
            d[0] = (uint8_t)(cr * kf + 8.0f * (1 - kf));
            d[1] = (uint8_t)(cg * kf + 12.0f * (1 - kf));
            d[2] = (uint8_t)(cb * kf + 40.0f * (1 - kf));
            d[3] = (uint8_t)(a_out * 255.0f);
        }
    free(cov);
    a->name_px = px;
    return 1;
}

/* The character's face from its card picture, fitted whole into W x H (see-through around it, `inset` pixels kept
 * free at the edges). The box: face = x y w h if given; else the top 45% of the figure, as wide as it is tall, centred
 * on the figure's pixels there (a guess: hair and head; `face` gives a proper close-up). */
static uint8_t* head_picture(Added* a, int W, int H, int inset) {
    if (!card_load(a)) return NULL;
    const uint8_t* src = a->card_px;
    int w = a->card_w, h = a->card_h, x0, y0, bw, bh;
    if (a->has_face) {
        x0 = (int)(a->face[0] * w / 100); y0 = (int)(a->face[1] * h / 100);
        bw = (int)(a->face[2] * w / 100); bh = (int)(a->face[3] * h / 100);
    } else {
        int bx0 = w, by0 = h, bx1 = -1, by1 = -1;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                if (src[((size_t)y * (size_t)w + (size_t)x) * 4 + 3] > 128) {
                    if (x < bx0) bx0 = x;
                    if (x > bx1) bx1 = x;
                    if (y < by0) by0 = y;
                    if (y > by1) by1 = y;
                }
        if (bx1 < 0) return NULL;
        bh = (by1 - by0 + 1) * 45 / 100;
        long sx = 0, cnt = 0;
        for (int y = by0; y < by0 + bh; y++)
            for (int x = bx0; x <= bx1; x++)
                if (src[((size_t)y * (size_t)w + (size_t)x) * 4 + 3] > 128) { sx += x; cnt++; }
        bw = bh;
        x0 = (cnt ? (int)(sx / cnt) : (bx0 + bx1) / 2) - bw / 2;
        y0 = by0;
    }
    if (bw < 2 || bh < 2) return NULL;
    uint8_t* px = calloc((size_t)W * H, 4);
    if (!px) return NULL;
    /* fit the box whole into the free area, centred */
    int aw = W - 2 * inset, ah = H - 2 * inset, dw = aw, dh = aw * bh / bw;
    if (dh > ah) { dh = ah; dw = ah * bw / bh; }
    if (dw < 1 || dh < 1) { free(px); return NULL; }
    int ox = (W - dw) / 2, oy = (H - dh) / 2;
    for (int y = 0; y < dh; y++)
        for (int x = 0; x < dw; x++) {
            int sx0 = x0 + x * bw / dw, sx1 = x0 + (x + 1) * bw / dw, sy0 = y0 + y * bh / dh, sy1 = y0 + (y + 1) * bh / dh;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sy1 <= sy0) sy1 = sy0 + 1;
            unsigned r = 0, g = 0, b = 0, al = 0, n = 0;
            for (int yy = sy0; yy < sy1; yy++)
                for (int xx = sx0; xx < sx1; xx++) {
                    n++;
                    if (yy < 0 || yy >= h || xx < 0 || xx >= w) continue;
                    const uint8_t* p = src + ((size_t)yy * (size_t)w + (size_t)xx) * 4;
                    r += p[0] * p[3]; g += p[1] * p[3]; b += p[2] * p[3]; al += p[3];
                }
            uint8_t* d = px + ((size_t)(oy + y) * (size_t)W + (size_t)(ox + x)) * 4;
            if (al) { d[0] = (uint8_t)(r / al); d[1] = (uint8_t)(g / al); d[2] = (uint8_t)(b / al); }
            d[3] = (uint8_t)(n ? al / n : 0);
        }
    return px;
}

/* The grid tile (the game's are 54 x 30 faces, see-through around them, on the tile's plate): tile = <png> if given
 * (resized), else the character's face (head_picture). Drawn at four times the size (sharper). */
enum { TILE_GX_W = 54, TILE_GX_H = 30, TILE_W = 216, TILE_H = 120 };
/* A picture that reaches the tile's edges would sit on the plate as a hard box: trim it to the plate's rounded shape
 * (soft edge), like the game's own faces, which leave the plate's rim free. */
static void tile_round(uint8_t* px) {
    const float in = 7.0f, rad = 22.0f, hw = TILE_W * 0.5f - in - rad, hh = TILE_H * 0.5f - in - rad;
    for (int y = TILE_H / 2; y < TILE_H; y++)  /* the lower half only: the game's own faces stand out over the plate's top */
        for (int x = 0; x < TILE_W; x++) {
            float dx = fabsf((float)x + 0.5f - TILE_W * 0.5f) - hw, dy = fabsf((float)y + 0.5f - TILE_H * 0.5f) - hh;
            float ox = dx > 0 ? dx : 0, oy = dy > 0 ? dy : 0;
            float d = sqrtf(ox * ox + oy * oy) + (dx > dy ? (dx < 0 ? dx : 0) : (dy < 0 ? dy : 0)) - rad;
            float k = 0.5f - d * 0.5f;  /* two pixels of soft edge */
            if (k >= 1.0f) continue;
            uint8_t* a = px + ((size_t)y * TILE_W + (size_t)x) * 4 + 3;
            *a = k <= 0 ? 0 : (uint8_t)((float)*a * k);
        }
}
static uint8_t* tile_pixels(Added* a);
static int tile_make(Added* a) {
    if (a->tile_px) return 1;
    a->tile_px = tile_pixels(a);
    if (a->tile_px) tile_round(a->tile_px);
    return a->tile_px != NULL;
}
static uint8_t* tile_pixels(Added* a) {
    if (a->tile[0]) {
        char path[600];
        int w, h, n;
        snprintf(path, sizeof path, "%s/%s", a->dir, a->tile);
        uint8_t* own = stbi_load(path, &w, &h, &n, 4);
        if (!own) rt_log("[chars] %s: tile picture %s not read", a->name, a->tile);
        else {
            uint8_t* px = malloc((size_t)TILE_W * TILE_H * 4);
            if (px)
                for (int y = 0; y < TILE_H; y++)
                    for (int x = 0; x < TILE_W; x++)
                        memcpy(px + ((size_t)y * TILE_W + (size_t)x) * 4,
                               own + ((size_t)(y * h / TILE_H) * (size_t)w + (size_t)(x * w / TILE_W)) * 4, 4);
            stbi_image_free(own);
            if (px) return px;
        }
    }
    return head_picture(a, TILE_W, TILE_H, 4);
}

/* Gear cards of added gears: the picture (card = <png>, else the gear's own model rendered by gear_icon.c as the
 * Running Shoes' pictures are) and the name (menu font), as two more menu entries each. The game's own tables for
 * picture and name stop at its gears, so the gear cards (browse 81940898, confirmed 81940274) are given these. */
#define GEAR_MARKS 0x81AF9000u  /* 0x300 per added gear: picture and name placeholders */
static void gear_cards_extend(Cpu* c, uint32_t td, uint32_t sp, uint32_t tmpl, uint32_t tex_cap, uint32_t sprite_cap) {
    for (int k = 0; k < g_ngears; k++) {
        AddedGear* g = &g_gears[k];
        g->card_sprite = g->label_sprite = -1;
        if (!g->card_tried) {
            g->card_tried = 1;
            char path[700];
            if (g->card[0]) {
                int n;
                snprintf(path, sizeof path, "%s/%s", g->dir, g->card);
                g->card_px = stbi_load(path, &g->card_w, &g->card_h, &n, 4);
            }
            if (!g->card_px && g->glb) {
                /* the board as the game's own board pictures show theirs: its front near, at the bottom left, its back up
                 * to the right. The angles are the ones that lay Blue Star II's own shape over the game's Blue Star II
                 * picture (outline fit, 2026-12-25; the earlier -58 / 38 / 19 showed a board more from its side, so a
                 * slim one looked thinner than the game's), `fill` its reach, and the soft shadow under it is the
                 * game's pictures' too. No crease lines: on a finely modelled board they scribbled over its texture. */
                uint8_t* px = calloc((size_t)GEAR_PIC * GEAR_PIC, 4);
                snprintf(path, sizeof path, "%s/gear.glb", g->dir);
                GearIconView v = g->kind == 2 ? k_bike_view : k_gear_view;
                const char* ve = getenv("SR_GEARCARD_VIEW");  /* test aid: yaw,pitch,roll,fill */
                if (ve) sscanf(ve, "%f,%f,%f,%f", &v.yaw, &v.pitch, &v.roll, &v.fill);
                if (px && gear_icon_render_glb(path, &v, px, GEAR_PIC, GEAR_PIC)) {
                    g->card_px = px;
                    g->card_w = g->card_h = GEAR_PIC;
                } else free(px);
            }
            static uint8_t word[WORD_W * WORD_H * 4];
            /* the name as the game's own gear names are drawn (letters from its name pictures, shoes_gear.c); a
             * name with a letter those lack keeps the menu font's plain letters */
            int shoes_name_lettering(const char* text, uint8_t* rgba);
            g->label_w = GEAR_LABEL_W;
            g->label_h = GEAR_LABEL_H;
            g->label_px = calloc((size_t)94 * 15, 4);
            if (g->label_px && shoes_name_lettering(g->name, g->label_px)) { g->label_w = 94; g->label_h = 15; }
            else { free(g->label_px); g->label_px = NULL; }
            if (!g->label_px && menu_dynamic_word(word, g->name)) {
                int x1 = 0;
                for (int y = 0; y < WORD_H; y++)
                    for (int x = 0; x < WORD_W; x++)
                        if (word[(y * WORD_W + x) * 4 + 3] && x > x1) x1 = x;
                g->label_px = calloc((size_t)GEAR_LABEL_W * GEAR_LABEL_H, 4);
                if (g->label_px) {
                    int ox = (GEAR_LABEL_W - (x1 + 1)) / 2, oy = (GEAR_LABEL_H - WORD_H) / 2;
                    if (ox < 0) ox = 0;
                    for (int y = 0; y < WORD_H; y++)
                        for (int x = 0; x <= x1 && ox + x < GEAR_LABEL_W; x++)
                            memcpy(g->label_px + ((size_t)(oy + y) * GEAR_LABEL_W + (size_t)(ox + x)) * 4, word + (y * WORD_W + x) * 4, 4);
                }
            }
        }
        uint32_t marks = GEAR_MARKS + (uint32_t)k * 0x300u;
        if (g->card_px)
            g->card_sprite = menu_entry(c, td, sp, tmpl, tex_cap, sprite_cap, marks + 0x20, g->card_px, g->card_w, g->card_h, 128, 128);
        if (g->label_px)
            g->label_sprite = menu_entry(c, td, sp, tmpl, tex_cap, sprite_cap, marks + 0x140, g->label_px, g->label_w, g->label_h, 94, 15);
        rt_log("[gears] %s: card picture sprite %d, name sprite %d", g->name, g->card_sprite, g->label_sprite);
    }
}

/* the name of a gear in the menu font, centred on a label of the game's size; NULL = the font is not there yet */
static uint8_t* gear_label(const char* name) {
    static uint8_t word[WORD_W * WORD_H * 4];
    if (!menu_dynamic_word(word, name)) return NULL;
    int x1 = 0;
    for (int y = 0; y < WORD_H; y++)
        for (int x = 0; x < WORD_W; x++)
            if (word[(y * WORD_W + x) * 4 + 3] && x > x1) x1 = x;
    uint8_t* px = calloc((size_t)GEAR_LABEL_W * GEAR_LABEL_H, 4);
    if (!px) return NULL;
    int ox = (GEAR_LABEL_W - (x1 + 1)) / 2, oy = (GEAR_LABEL_H - WORD_H) / 2;
    if (ox < 0) ox = 0;
    for (int y = 0; y < WORD_H; y++)
        for (int x = 0; x <= x1 && ox + x < GEAR_LABEL_W; x++)
            memcpy(px + ((size_t)(oy + y) * GEAR_LABEL_W + (size_t)(ox + x)) * 4, word + (y * WORD_W + x) * 4, 4);
    return px;
}

/* The Running Shoes of added characters have no card slot in shoes_gear.c: their picture and name are menu entries
 * here, in the placeholders the added gears leave free (from the last one down). */
static void shoes_cards_extend(Cpu* c, uint32_t td, uint32_t sp, uint32_t tmpl, uint32_t tex_cap, uint32_t sprite_cap) {
    int slot = MAX_GEARS - 1;
    for (int k = 0; k < g_nadded; k++) {
        Added* a = &g_added[k];
        a->shoes_pic_sprite = a->shoes_label_sprite = -1;
        if (a->shoes_row < 0 || slot < g_ngears) continue;
        if (!a->shoes_card_tried) {
            a->shoes_card_tried = 1;
            char path[700];
            int n;
            snprintf(path, sizeof path, "%s/shoes-card.png", a->dir);
            a->shoes_pic_px = stbi_load(path, &a->shoes_pic_w, &a->shoes_pic_h, &n, 4);
            if (!a->shoes_pic_px) {  /* its footwear as a model (the builder cuts it from the body): from the side, a little from above */
                /* the angle and drawing style of the other Running Shoes' pictures (shoes_gear.c k_view) */
                GearIconView v = k_pair_view;  /* (a pair with its cuffs: smaller than a bare pair, user 2026-12-23) */
                if (a->shoes_fill > 0.1f) v.fill *= a->shoes_fill;
                const char* ve = getenv("SR_GEARCARD_VIEW");
                if (ve) sscanf(ve, "%f,%f,%f,%f", &v.yaw, &v.pitch, &v.roll, &v.fill);
                uint8_t* px = calloc((size_t)GEAR_PIC * GEAR_PIC, 4);
                snprintf(path, sizeof path, "%s/%s/shoes.glb", a->dir, a->shoes_model);  /* the footwear of the model worn on the Shoes */
                struct stat sst;
                if (!a->shoes_model[0] || stat(path, &sst)) snprintf(path, sizeof path, "%s/shoes.glb", a->dir);
                if (px && gear_icon_render_glb(path, &v, px, GEAR_PIC, GEAR_PIC)) { a->shoes_pic_px = px; a->shoes_pic_w = a->shoes_pic_h = GEAR_PIC; }
                else free(px);
            }
            a->shoes_label_px = gear_label(a->shoes_name);
        }
        uint32_t marks = GEAR_MARKS + (uint32_t)slot-- * 0x300u;
        if (a->shoes_pic_px)
            a->shoes_pic_sprite = menu_entry(c, td, sp, tmpl, tex_cap, sprite_cap, marks + 0x20, a->shoes_pic_px, a->shoes_pic_w, a->shoes_pic_h, 128, 128);
        if (a->shoes_label_px)
            a->shoes_label_sprite = menu_entry(c, td, sp, tmpl, tex_cap, sprite_cap, marks + 0x140, a->shoes_label_px, GEAR_LABEL_W, GEAR_LABEL_H, 94, 15);
        rt_log("[chars] %s: %s card picture sprite %d, name sprite %d", a->name, a->shoes_name, a->shoes_pic_sprite, a->shoes_label_sprite);
    }
}

/* patches.txt, after shoes_card_browse (81940898: pic and name) and shoes_card_confirmed (81940274: name only) */
/* The pictures are put into the menu's lists again whenever one is shown (shoes_menu_install looks first whether they are there):
 * the menu that is loaded after a race has the game's own lists, and this used to ask once per run, so the added boards' cards
 * stayed empty after a race until a Running Gear was picked (a player's video, 2026-12-27). */
void char_slots_gear_card(Cpu* c, uint32_t obj, uint32_t gear, uint32_t* pic, uint32_t* name) {
    for (int k = 0; k < g_nadded; k++) {  /* an added character's Running Shoes */
        int rs_gear_of_row(int row);
        Added* a = &g_added[k];
        if (a->shoes_row < 0 || rs_gear_of_row(a->shoes_row) < 0 || (uint32_t)rs_gear_of_row(a->shoes_row) != (gear & 0xFF)) continue;
        shoes_menu_install(c, obj);
        if (pic && a->shoes_pic_sprite >= 0) *pic = (uint32_t)a->shoes_pic_sprite;
        if (name && a->shoes_label_sprite >= 0) *name = (uint32_t)a->shoes_label_sprite;
        return;
    }
    for (int k = 0; k < g_ngears; k++) {
        AddedGear* g = &g_gears[k];
        if (!g->id || (uint32_t)g->id != (gear & 0xFF)) continue;
        shoes_menu_install(c, obj);
        if (pic && g->card_sprite >= 0) *pic = (uint32_t)g->card_sprite;
        if (name && g->label_sprite >= 0) *name = (uint32_t)g->label_sprite;
        return;
    }
}

/* ---- Player Entry: two type words -------------------------------------------------------------------------------
 *
 * The cards show the character's type as one see-through word (sprites 0x72 SPEED, 0x73 FLY, 0x74 POWER). A racer on
 * Running Shoes that add a type shows both, the added one under his own (user, 2026-12-24): Sonic's Shoes Speed and
 * Power, Shadow's and Blaze's Speed and Fly. The pairs are put together from the game's own words, once per menu. */
#define WORD_MARKS 0x81AF6A00u  /* three placeholders of 0x120 bytes, up to FACE_RECTS */
#define TYPE_WORD 0x72u
void gx_texture_decode_rgba(uint8_t* out, uint32_t addr, int fmt, uint32_t w, uint32_t h, uint32_t tlut, int tfmt);
static const uint8_t k_word_pair[3][2] = {{0, 2}, {0, 1}, {1, 2}};
static int g_word_sprite[3] = {-1, -1, -1};
static uint8_t* g_word_px[3];
static float guest_f32(uint32_t a) { uint32_t u = ld32(a); float f; memcpy(&f, &u, 4); return f; }
/* the word of sprite <rec>, cut from its sheet; NULL: a format this does not know */
static uint8_t* type_word_pixels(uint32_t td, uint32_t sp, uint32_t rec, int* w, int* h) {
    const uint32_t r = sp + 8 + rec * 0x14u, e = ld32(td + 4) + ld32(r) * 0x40u;
    const uint32_t i0 = ld32(e + 0x18), img = (ld32(e + 0x1C) & 0xFFFFFFu) << 5, fmt = ld32(e + 0x24);
    const uint32_t tw = (i0 & 0x3FF) + 1, th = ((i0 >> 10) & 0x3FF) + 1;
    if (tw > 1024 || th > 1024 || (fmt > 6 && fmt != 8 && fmt != 9 && fmt != 14)) return NULL;
    const int x0 = (int)(guest_f32(r + 4) * (float)tw + 0.5f), y0 = (int)(guest_f32(r + 8) * (float)th + 0.5f);
    const int x1 = x0 + (int)(guest_f32(r + 12) * (float)tw + 0.5f), y1 = y0 + (int)(guest_f32(r + 16) * (float)th + 0.5f);  /* u, v, width, height */
    rt_log("[chars] type word %u: texture %u, %ux%u format %u, cell %d,%d-%d,%d, laid out %ux%u", rec, ld32(r), tw, th, fmt, x0, y0,
           x1, y1, ld16(e + 0xC), ld16(e + 0xE));
    if (x0 < 0 || y0 < 0 || x1 > (int)tw || y1 > (int)th || x1 <= x0 || y1 <= y0) return NULL;
    uint8_t* all = malloc((size_t)((tw + 7) & ~7u) * ((th + 7) & ~7u) * 4);
    uint8_t* px = malloc((size_t)(x1 - x0) * (size_t)(y1 - y0) * 4);
    if (all && px) {
        gx_texture_decode_rgba(all, img, (int)fmt, tw, th, fmt == 8 || fmt == 9 ? ld32(e + 0x30) : 0, 2);
        for (int y = y0; y < y1; y++)
            memcpy(px + (size_t)(y - y0) * (size_t)(x1 - x0) * 4, all + ((size_t)y * tw + (size_t)x0) * 4, (size_t)(x1 - x0) * 4);
        *w = x1 - x0; *h = y1 - y0;
    } else { free(px); px = NULL; }
    free(all);
    return px;
}
static void type_words_extend(Cpu* c, uint32_t td, uint32_t sp, uint32_t tmpl, uint32_t tex_cap, uint32_t sprite_cap) {
    uint8_t* word[3] = {NULL, NULL, NULL};
    int w[3] = {0}, h[3] = {0};
    for (int k = 0; k < 3; k++) {
        g_word_sprite[k] = -1;
        word[k] = type_word_pixels(td, sp, TYPE_WORD + (uint32_t)k, &w[k], &h[k]);
    }
    for (int k = 0; k < 3; k++) {
        const int a = k_word_pair[k][0], b = k_word_pair[k][1];
        if (!word[a] || !word[b]) continue;
        const int pw = w[a] > w[b] ? w[a] : w[b], ph = h[a] + h[b];
        uint8_t* px = g_word_px[k] ? g_word_px[k] : calloc((size_t)pw * (size_t)ph, 4);  /* the renderer keeps the pointer: made once */
        if (!px) continue;
        for (int y = 0; y < h[a]; y++) memcpy(px + (size_t)y * (size_t)pw * 4, word[a] + (size_t)y * (size_t)w[a] * 4, (size_t)w[a] * 4);
        for (int y = 0; y < h[b]; y++) memcpy(px + (size_t)(h[a] + y) * (size_t)pw * 4, word[b] + (size_t)y * (size_t)w[b] * 4, (size_t)w[b] * 4);
        g_word_sprite[k] = menu_entry(c, td, sp, tmpl, tex_cap, sprite_cap, WORD_MARKS + (uint32_t)k * 0x120u + 0x20u, px, pw, ph, pw, ph);
        g_word_px[k] = px;
    }
    for (int k = 0; k < 3; k++) free(word[k]);
}
/* patches.txt, after a card's type word was stored (81940BAC character, 819408A8 gear browsing, 81940248 confirmed) */
void char_slots_type_word(uint32_t obj, uint32_t slot, uint32_t gear) {
    int shoes_gear_value(uint32_t gear), rs_gear_of_row(int row);
    const uint32_t seat = ld8(obj + 0x37), id = seat < 8 ? ld8(RACERS + seat * RACER_SIZE + 0xBA) : 0;
    if (id >= FIRST_ADDED && id < FIRST_ADDED + (uint32_t)g_nadded && g_added[id - FIRST_ADDED].type >= 0)
        st16(obj + slot, (uint16_t)(TYPE_WORD + (uint32_t)g_added[id - FIRST_ADDED].type));  /* its own type, not its base's */
    gear &= 0xFF;
    if (!shoes_gear_value(gear)) return;
    int add = gear == 41 ? 2 : gear == 42 ? 1 : -1;
    for (int k = 0; k < g_nadded; k++)
        if (g_added[k].shoes_row >= 0 && rs_gear_of_row(g_added[k].shoes_row) == (int)gear)
            add = g_added[k].shoes_types & 2 ? 1 : g_added[k].shoes_types & 4 ? 2 : -1;
    const int own = (int)ld16(obj + slot) - (int)TYPE_WORD;
    for (int k = 0; k < 3; k++)
        if (k_word_pair[k][0] == own && k_word_pair[k][1] == add && g_word_sprite[k] >= 0) st16(obj + slot, (uint16_t)g_word_sprite[k]);
}

/* patches.txt 8193FD54: the info row the card's stars are read from: an added character's own instead of its base's */
uint32_t char_slots_star_row(uint32_t racer, uint32_t row) {
    const uint32_t id = ld8(racer + 0xBA);
    if (id < FIRST_ADDED || id >= FIRST_ADDED + (uint32_t)g_nadded) return row;
    return row + (id - (uint32_t)g_added[id - FIRST_ADDED].base) * INFO_ROW;
}

/* called by shoes_gear.c after it copied the menu lists (td: texture list header {count, entries}; sp: sprite list
 * {count, u32, records}; tmpl: a texture entry to start from) */
void char_slots_menu_extend(Cpu* c, uint32_t td, uint32_t sp, uint32_t tmpl, uint32_t tex_cap, uint32_t sprite_cap) {
    for (int k = 0; k < g_nadded; k++) {
        Added* a = &g_added[k];
        uint32_t marks = CARD_MARKS + (uint32_t)k * CARD_MARK_STRIDE;
        a->card_sprite = a->name_sprite = -1;
        if (card_load(a))
            a->card_sprite = menu_entry(c, td, sp, tmpl, tex_cap, sprite_cap, marks + 0x20, a->card_px, a->card_w, a->card_h, 128, 128);
        if (name_render(a))
            a->name_sprite = menu_entry(c, td, sp, tmpl, tex_cap, sprite_cap, marks + 0x140, a->name_px, NAME_W, NAME_H, PLATE_W, PLATE_H);
        if (tile_make(a))
            a->tile_sprite = menu_entry(c, td, sp, tmpl, tex_cap, sprite_cap, marks + 0x260, a->tile_px, TILE_W, TILE_H, TILE_GX_W, TILE_GX_H);
        rt_log("[chars] %s: Player Entry picture sprite %d, name sprite %d, tile sprite %d", a->name, a->card_sprite,
               a->name_sprite, a->tile_sprite);
    }
    gear_cards_extend(c, td, sp, tmpl, tex_cap, sprite_cap);
    shoes_cards_extend(c, td, sp, tmpl, tex_cap, sprite_cap);
    type_words_extend(c, td, sp, tmpl, tex_cap, sprite_cap);
}

/* patches.txt, 81940BA0: the card of seat <seat> was given its character's picture and name sprites */
void char_slots_card(Cpu* c, uint32_t obj, uint32_t seat) {
    if (seat >= 8) return;
    uint32_t id = ld8(RACERS + seat * RACER_SIZE + 0xBA);  /* the real id (not through char_id_seen) */
    if (id < FIRST_ADDED || id >= FIRST_ADDED + (uint32_t)g_nadded) return;
    Added* a = &g_added[id - FIRST_ADDED];
    shoes_menu_install(c, obj);  /* see char_slots_gear_card */
    if (a->card_sprite >= 0) st16(obj + 0x88, (uint16_t)a->card_sprite);
    if (a->name_sprite >= 0) st16(obj + 0x8A, (uint16_t)a->name_sprite);
}

/* ---- Player Entry: the added characters' page --------------------------------------------------------------------
 *
 * The grid is the menu file's own layout (graphicalData +8: scene list {u32 count, u32 size, scene pointers}; a scene:
 * {u32 part count, u32 size, part pointers, parts}; a part's word +8 is (kind << 24 | number): kind 3 a child scene,
 * 4 a sprite; its +0x18 holds s16 x, y). Scenes 0x0-0xF are the 16 tiles (part 1: the face sprite 0x37-0x47, part 2:
 * the frame); scene 0x15 places the top row's first seven tiles, scene 0x24 the eighth and the second row. The object
 * that plays scene 0x15 (update f_81938B8C) carries the whole grid: its matrix x (+0x0C) moves every tile and cursor.
 *
 * Page 2 is built from the same data once per menu load (free RAM at GRID_SCENES): a copy of the scene list whose
 * scene 0x15 gets 16 more parts, 640 units to the right, on the same cells: the added characters' tiles in order
 * (a copy of a tile scene with the character's tile sprite, char_slots_menu_extend), then "?" tiles (the game's own "?"
 * sprite) for the empty cells. R or L flips the page for everyone (any player still choosing a character) and the
 * grid slides 640 units in 12 frames with an ease-out; each such player's cursor keeps its cell (a "?" cell: the last
 * filled one). The page is read from the synced pads, so every machine online flips together. No added characters:
 * nothing changes. */
#define GRID_SCENES 0x81AF7000u
#define GRID_SCENES_END 0x81AF9000u  /* then the gear cards' placeholders (GEAR_MARKS) */
#define GRID_STRIP 0x15u
#define GRID_REST 0x24u
#define GRID_TILE 0xFu        /* the scene copied for new tiles */
#define GRID_QUESTION 0x44u   /* the game's "?" sprite (26 x 24) */
#define ROW_TIGHT 3  /* the rows of tiles sit this much closer than the game's 36 */
void si_camera_pad(int ch, GcPad* p);
extern unsigned long long g_game_frames_done;

static uint32_t g_grid_gd, g_grid_list;
static int g_grid_cells[16][2];
static uint32_t g_strip, g_strip_parts[27];  /* our scene 0x15: the game's 9 parts, then the third row's cells */
static int g_strip_shown = -1;
static uint32_t g_grid_obj;
static int g_row_way[4];
struct GcPad;
static int rows_way(const GcPad* p);
static void rows_layout(uint32_t obj);
static void rows_place(uint32_t a, uint32_t gd, const int* dy, int pitch);
static int g_rows_dy[4] = {26, 26, 20, 0};
static uint32_t g_band_low;  /* the band once more, under the third row */

/* only the page on screen is drawn once a slide ends (wide screens show beyond the 640 units of the grid): page 1:
 * the game's parts; sliding: both; page 2: the root, the game's last part, page 2's tiles */
static void strip_show(int mode) {
    if (!g_strip || mode == g_strip_shown) return;
    g_strip_shown = mode;
    uint32_t n = 0;
    st32(g_strip + 8 + 4 * n++, g_strip_parts[0]);
    for (int k = 1; k < 8; k++) st32(g_strip + 8 + 4 * n++, g_strip_parts[k]);
    for (int k = 9; k < 17; k++) st32(g_strip + 8 + 4 * n++, g_strip_parts[k]);  /* the third row */
    if (g_band_low) st32(g_strip + 8 + 4 * n++, g_band_low);
    st32(g_strip + 8 + 4 * n++, g_strip_parts[8]);  /* the band: last in the list = drawn behind the tiles */
    st32(g_strip, n);
}

static int native_at_cell(int cell) { return cell < 11 ? cell : cell + 1; }  /* the grid skips id 11 */
static int cell_of_native(int id) { return id == 11 ? 0 : id < 11 ? id : id - 1; }

static uint32_t grid_alloc(uint32_t* at, uint32_t n) {
    uint32_t a = *at;
    if (a + n > GRID_SCENES_END) return 0;
    *at = (a + n + 31) & ~31u;
    return a;
}

/* a copy of scene p; words pointing inside it are moved with it */
static uint32_t scene_clone(uint32_t* at, uint32_t p) {
    uint32_t size = ld32(p + 4);
    if (size < 8 || size > 0x2000) return 0;
    uint32_t q = grid_alloc(at, size);
    if (!q) return 0;
    for (uint32_t i = 0; i < size; i += 4) {
        uint32_t w = ld32(p + i);
        st32(q + i, w >= p && w < p + size ? w - p + q : w);
    }
    return q;
}

static int is_ptr(uint32_t p) { return p >> 24 == 0x80 || p >> 24 == 0x81; }

/* the Player Entry grid's layout: scene 0x15 with 9 parts (a root, 7 tiles, one more), 0x24 with 10 (a root, 9 tiles),
 * child-scene parts; tile scene 0xF {root, face sprite, frame}. The grid object's update is shared with other menus. */
static int grid_layout(uint32_t gd) {
    uint32_t sl = ld32(gd + 8);
    if (!is_ptr(sl)) return 0;
    uint32_t n = ld32(sl);
    if (n <= GRID_REST || n > 200) return 0;
    uint32_t strip = ld32(sl + 8 + 4 * GRID_STRIP), rest = ld32(sl + 8 + 4 * GRID_REST), tile = ld32(sl + 8 + 4 * GRID_TILE);
    if (!is_ptr(strip) || !is_ptr(rest) || !is_ptr(tile)) return 0;
    if (ld32(strip) != 9 || ld32(rest) != 10 || ld32(tile) != 3) return 0;
    uint32_t p1 = ld32(strip + 12), r1 = ld32(rest + 12), t1 = ld32(tile + 12);
    if (!is_ptr(p1) || !is_ptr(r1) || !is_ptr(t1)) return 0;
    if (ld8(p1 + 8) != 3 || ld8(r1 + 8) != 3 || ld8(t1 + 8) != 4) return 0;
    if ((ld32(r1 + 8) & 0xFFFF) != 8 || (ld32(t1 + 8) & 0xFFFF) != 0x37) return 0;  /* tile 8 first; face sprite 0x37 */
    return 1;
}

static int grid_build(uint32_t gd) {
    uint32_t sl = ld32(gd + 8), n = ld32(sl);
    uint32_t strip = ld32(sl + 8 + 4 * GRID_STRIP), rest = ld32(sl + 8 + 4 * GRID_REST), tile = ld32(sl + 8 + 4 * GRID_TILE);
    for (int k = 0; k < 7; k++) {
        uint32_t xy = ld32(ld32(strip + 12 + 4 * (uint32_t)k) + 0x18);
        g_grid_cells[k][0] = (int16_t)(xy >> 16);
        g_grid_cells[k][1] = (int16_t)xy;
    }
    for (int k = 0; k < 9; k++) {
        uint32_t xy = ld32(ld32(rest + 12 + 4 * (uint32_t)k) + 0x18);
        g_grid_cells[7 + k][0] = (int16_t)(xy >> 16);
        g_grid_cells[7 + k][1] = (int16_t)xy;
    }
    uint32_t at = GRID_SCENES;
    uint32_t list = grid_alloc(&at, 8 + 4 * (n + 3 + (uint32_t)g_nadded));
    if (!list) return 0;
    for (uint32_t i = 0; i < 8 + 4 * n; i += 4) st32(list + i, ld32(sl + i));
    uint32_t count = n;
    /* the "?" tile: the game's "?" sprite, centred where the faces sit */
    uint32_t q = scene_clone(&at, tile);
    if (!q) return 0;
    uint32_t face = ld32(q + 12);
    uint32_t fxy = ld32(face + 0x18);
    st32(face + 8, (ld32(face + 8) & 0xFFFF0000u) | GRID_QUESTION);
    st32(face + 0x18, (uint32_t)(uint16_t)((int16_t)(fxy >> 16) + 13) << 16 | (uint16_t)((int16_t)fxy + 5));
    uint32_t question = count;
    st32(list + 8 + 4 * count++, q);
    int scene_of[16], native_scene[16];
    for (int k = 0; k < 16; k++) scene_of[k] = (int)question;
    for (int k = 0; k < 7; k++) native_scene[k] = (int)(ld32(ld32(strip + 12 + 4 * (uint32_t)k) + 8) & 0xFFFF);
    for (int k = 0; k < 9; k++) native_scene[7 + k] = (int)(ld32(ld32(rest + 12 + 4 * (uint32_t)k) + 8) & 0xFFFF);
    for (int k = 0; k < g_nadded && k < 16; k++) {
        uint32_t sprite = (uint32_t)g_added[k].tile_sprite;
        if (g_added[k].tile_sprite < 0) {  /* no picture: its base's face (the second row's scenes open on "?") */
            uint32_t ns = ld32(sl + 8 + 4 * (uint32_t)native_scene[cell_of_native(g_added[k].base)]);
            sprite = ld32(ld32(ns + 12) + 8) & 0xFFFF;
        }
        uint32_t t = scene_clone(&at, tile);
        if (!t) return 0;
        uint32_t f = ld32(t + 12);
        st32(f + 8, (ld32(f + 8) & 0xFFFF0000u) | sprite);
        scene_of[k] = (int)count;
        st32(list + 8 + 4 * count++, t);
    }
    /* the strip: its 9 parts (the game's), then the third row's cells (copies of its first tile part) */
    uint32_t part = ld32(strip + 12), part_size = ld32(strip + 16) - part;
    if (part_size < 0x1C || part_size > 0x200) return 0;
    uint32_t s = grid_alloc(&at, 8 + 4 * 27 + 18 * part_size);
    if (!s) return 0;
    st32(s, 25);
    st32(s + 4, 8 + 4 * 27 + 18 * part_size);
    for (uint32_t k = 0; k < 9; k++) st32(s + 8 + 4 * k, ld32(strip + 8 + 4 * k));
    for (uint32_t k = 0; k < 16; k++) {
        uint32_t d = s + 8 + 4 * 27 + k * part_size;
        for (uint32_t i = 0; i < part_size; i += 4) st32(d + i, ld32(part + i));
        st32(d + 8, (ld32(part + 8) & 0xFFFF0000u) | (uint32_t)scene_of[k]);
        st32(d + 0x18, (uint32_t)(uint16_t)g_grid_cells[k & 7][0] << 16 | (uint16_t)(g_grid_cells[0][1] + 2 * (g_grid_cells[8][1] - g_grid_cells[0][1] - ROW_TIGHT)));
        st32(s + 8 + 4 * (9 + k), d);
        if (k == 0) rt_log("[chars] Player Entry: cell 0 at %d, %d, cell 7 at %d, %d, cell 8 at %d, %d", g_grid_cells[0][0], g_grid_cells[0][1], g_grid_cells[7][0], g_grid_cells[7][1], g_grid_cells[8][0], g_grid_cells[8][1]);
    }
    g_strip = s;
    for (uint32_t k = 0; k < 9; k++) g_strip_parts[k] = ld32(strip + 8 + 4 * k);
    {   /* the strip's last part (the band behind the tiles) stays on screen: our own copy, moved against the slide */
        uint32_t band = ld32(strip + 8 + 4 * 8), size = strip + ld32(strip + 4) - band;
        uint32_t copy = size >= 0x1C && size <= 0x400 ? grid_alloc(&at, size) : 0;
        if (copy) {
            for (uint32_t i = 0; i < size; i += 4) st32(copy + i, ld32(band + i));
            g_strip_parts[8] = copy;
            st32(s + 8 + 4 * 8, copy);
        }
        /* the same band once more, lower: the dark band reaches under the third row (user, 2026-12-21) */
        uint32_t low = size >= 0x1C && size <= 0x400 ? grid_alloc(&at, size) : 0;
        g_band_low = 0;
        if (low) {
            const int rows = g_grid_cells[8][1] - g_grid_cells[0][1];
            for (uint32_t i = 0; i < size; i += 4) st32(low + i, ld32(band + i));
            uint32_t xy = ld32(band + 0x18);
            st32(low + 0x18, (xy & 0xFFFF0000u) | (uint16_t)((int16_t)xy + 2 * (rows - ROW_TIGHT) - rows));
            g_band_low = low;
        }
    }
    for (uint32_t k = 0; k < 16; k++) g_strip_parts[9 + k] = ld32(s + 8 + 4 * (9 + k));
    st32(list + 8 + 4 * GRID_STRIP, s);
    st32(list, count);
    st32(gd + 8, list);
    g_grid_list = list;
    rt_log("[chars] Player Entry: second grid page built (%d added, scenes %u-%u, %u bytes)", g_nadded, question, count - 1,
           at - GRID_SCENES);
    return 1;
}

/* the menu's work for this screen (the cursor state per player: +0x38 + seat, 1 = choosing a character) */
static uint32_t grid_work(uint32_t obj) {
    uint32_t base = ld32(0x81A871F8u);
    if (base >> 24 != 0x80 && base >> 24 != 0x81) return 0;
    uint32_t w = ld32(base + ld8(obj + 0x4E) * 8u + 0x6000u);
    return w >> 24 == 0x80 || w >> 24 == 0x81 ? w : 0;
}

/* patches.txt, 81938B8C: the grid object's update (once per frame while Player Entry is up) */
void char_slots_grid(Cpu* c, uint32_t obj) {
    if (g_nadded && room_off()) {  /* a room without the added characters: no third row (a row built before is let go) */
        g_grid_list = g_strip = 0;
        g_grid_gd = 0;
        return;
    }
    if (!g_nadded || ld16(obj + 0x34) != GRID_STRIP) return;
    uint32_t gd = ld32(obj + 0x40);
    if (!is_ptr(gd)) return;
    static uint32_t rejected;
    if (gd == rejected) return;
    if (gd != g_grid_gd || ld32(gd + 8) != g_grid_list) {
        g_grid_list = g_strip = 0;
        g_strip_shown = -1;
        if (!grid_layout(gd)) {  /* another menu */
            rejected = gd;
            return;
        }
        g_grid_gd = gd;
        shoes_menu_install(c, obj);  /* the sprites (the tiles) first */
        if (!grid_build(gd)) {
            rt_log("[chars] Player Entry: no second grid page (no room)");
            rejected = gd;
            return;
        }
    }
    if (getenv("SR_PELOG")) {  /* research: every 2D object of this menu, once, two seconds in */
        static uint32_t seen, frames;
        if (seen != g_grid_list) { seen = g_grid_list; frames = 0; }
        if (++frames == 120)
            for (uint32_t a = obj - 0x80u * 0xC0u; a < obj + 0x80u * 0xC0u && a < 0x817FFF00u; a += 0xC0u) {
                uint32_t fn = ld32(a + 0x30);
                if (!is_ptr(ld32(a + 0x40)) || fn < 0x80003000u || fn >= 0x81A00000u) continue;
                if (ld32(a + 0x40) != gd) rt_log("[pelog] other menu data %08X:", ld32(a + 0x40));
                float tx, ty;
                uint32_t bx = ld32(a + 0x0C), by = ld32(a + 0x1C);
                memcpy(&tx, &bx, 4);
                memcpy(&ty, &by, 4);
                rt_log("[pelog] obj %08X fn %08X scene %02X seat %u at %.1f, %.1f", a, fn, ld16(a + 0x34), ld8(a + 0x37), tx, ty);
                if (ld32(a + 0x40) == gd && ld8(a + 0x37) != 1 && ld8(a + 0x37) != 2 && ld8(a + 0x37) != 3) {
                    char line[700];
                    int n = 0;
                    for (uint32_t o = 0x44; o < 0xC0; o += 4) n += snprintf(line + n, sizeof line - (size_t)n, "%08X ", ld32(a + o));
                    rt_log("[pelog]   +44: %s", line);
                }
            }
    }
    g_grid_obj = obj;
    for (int seat = 0; seat < 4; seat++) {
        static int level[4];
        GcPad pad;
        si_camera_pad(seat, &pad);
        int way = rows_way(&pad);
        if (way) { g_row_way[seat] = way; level[seat] = 0; }
        else if (++level[seat] > 30) g_row_way[seat] = 0;
    }
    {
        uint32_t work = grid_work(obj);
        if (work) char_slots_default_gear(work);
    }
    strip_show(1);
    /* Room for the third row with nothing shrunk: the header stays; the rows sit ROW_TIGHT closer to each other, the
     * cards and the message bar move down into the empty band at the bottom. Each 2D
     * object's own matrix carries the move (+0x1C = y). The bar and its text belong to the menus' shared frame
     * (other menu data: update functions 81917450, 81917160, text 81916BC8 at y 417). */
    rows_layout(obj);
}

/* patches.txt, 8194000C (the last object's update): the same pass again, after the cards' own updates */
void char_slots_layout(uint32_t last) {
    (void)last;
    if (g_grid_obj && g_grid_list && ld32(g_grid_obj + 0x40) == g_grid_gd && ld32(g_grid_gd + 8) == g_grid_list) rows_layout(g_grid_obj);
}

static void rows_layout(uint32_t obj) {
    const uint32_t gd = ld32(obj + 0x40);
    int* dy = g_rows_dy;  /* cards, (free), message bar, (free) */
    static int read;
    if (!read) {
        read = 1;
        const char* e = getenv("SR_PEDY");
        if (e) sscanf(e, "%d %d %d %d", &dy[0], &dy[1], &dy[2], &dy[3]);
    }
    const int pitch = g_grid_cells[8][1] - g_grid_cells[0][1] - ROW_TIGHT;
    {
        const char* e = getenv("SR_PEMOVE");  /* research: "fn:dy,fn:dy" moves the objects with that update function */
        while (e && *e) {
            unsigned fn = 0;
            int d = 0;
            if (sscanf(e, "%x:%d", &fn, &d) == 2)
                for (uint32_t a = obj - 0x80u * 0xC0u; a < obj + 0x80u * 0xC0u && a < 0x817FFF00u; a += 0xC0u)
                    if (ld32(a + 0x30) == fn) {
                        float f = (float)d;
                        uint32_t bits;
                        memcpy(&bits, &f, 4);
                        st32(a + 0x1C, bits);
                    }
            e = strchr(e, ',');
            if (e) e++;
        }
    }
    for (uint32_t a = obj - 0x80u * 0xC0u; a < obj + 0x80u * 0xC0u && a < 0x817FFF00u; a += 0xC0u) rows_place(a, gd, dy, pitch);
}

/* patches.txt, 8193FD74: how far the cards are moved down (the stat stars are drawn at fixed places) */
uint32_t char_slots_card_dy(void) { return g_nadded && g_grid_list && !room_off() ? (uint32_t)g_rows_dy[0] : 0; }

/* one object's place (its matrix y) */
static void rows_place(uint32_t a, uint32_t gd, const int* dy, int pitch) {
    {
        const uint32_t fn = ld32(a + 0x30), seat = ld8(a + 0x37);
        int y;
        if (ld32(a + 0x40) != gd) {  /* the shared frame's message bar */
            if (fn == 0x81917160u) y = dy[2];
            else if (fn == 0x81916BC8u) y = 417 + dy[2];
            else return;
        } else switch (fn) {
        case 0x8193FEA8u: y = ld16(a + 0x34) == 8 ? 0 : -ROW_TIGHT; break;  /* scene 8: the top row's last tile */
        case 0x81940D80u: {  /* a player's cursor: its row */
            int id = seat < 8 ? (int)ld8(RACERS + seat * RACER_SIZE + 0xBA) : 0;
            y = id >= FIRST_ADDED && id < FIRST_ADDED + g_nadded ? 2 * pitch : id < 17 && cell_of_native(id) >= 8 ? -ROW_TIGHT : 0;
            break;
        }
        case 0x81940E9Cu: case 0x81940958u: case 0x81940770u: case 0x81940660u: case 0x81940504u: case 0x81940308u:
        case 0x81940A9Cu: case 0x81940148u: case 0x8193FF84u: y = dy[0]; break;
        default: return;
        }
        float f = (float)y;
        uint32_t bits;
        memcpy(&bits, &f, 4);
        st32(a + 0x1C, bits);
    }
}

/* patches.txt, 818F84F8 (an object's place is worked out, at the end of its update): an object whose update sets its
 * matrix again gets its move here */
void char_slots_obj_place(uint32_t a) {
    if (!g_grid_obj || !g_grid_list || a < 0x80000000u || a >= 0x817FFF00u) return;
    if (ld32(g_grid_obj + 0x40) != g_grid_gd || ld32(g_grid_gd + 8) != g_grid_list) return;
    if (a + 0x80u * 0xC0u < g_grid_obj || a > g_grid_obj + 0x80u * 0xC0u) return;
    rows_place(a, g_grid_gd, g_rows_dy, g_grid_cells[8][1] - g_grid_cells[0][1] - ROW_TIGHT);
}

/* The cursor with three rows (f_819417DC(racer r3, direction r4: 0 right, 1 left, 2 the other row), patches.txt): the
 * third row holds the added characters, eight to a row. The game asks for "the other row" on up and on down alike,
 * so the player's own stick or pad says which: down from the second row and up from the first go to the third; from
 * the third, up goes to the second and down to the first, in the same column. Returns 1 when it moved the cursor. */
/* g_row_way, per seat: +1 up, -1 down, the last way the pad pointed (cleared after 30 frames level) */
static int rows_way(const GcPad* p) {
    const int dy = (int)p->stick_y - 0x80;
    return (p->buttons & 0x8) || dy > 12 ? 1 : (p->buttons & 0x4) || dy < -12 ? -1 : 0;
}

static int rows_cursor(Cpu* c) {
    if (!g_nadded || room_off()) return 0;
    const uint32_t racer = c->r[3], dir = c->r[4], seat = (racer - RACERS) / RACER_SIZE;
    const int cur = (int)ld8(racer + 0xBA), n = g_nadded < 8 ? g_nadded : 8;
    const int added = cur >= FIRST_ADDED && cur < FIRST_ADDED + g_nadded;
    if (!added && (dir < 2 || cur >= 17)) return 0;  /* the game's own (0xFF = no character yet, too) */
    GcPad pad = {0};
    pad.stick_y = 0x80;
    if (seat < 4) si_camera_pad((int)seat, &pad);
    /* which way: the pad now (any clear lean of the stick: the game takes a small one as a press already), else the
     * way it last pointed (g_row_way, kept by the per-frame pass) */
    int way = rows_way(&pad);
    if (!way && seat < 4) way = g_row_way[seat];
    const int up = way > 0, down = way < 0;
    if (dir >= 2 && getenv("SR_PELOG")) rt_log("[pelog] row move: pad %04X stick y %02X way %d", pad.buttons, pad.stick_y, way);
    int next;
    if (added) {
        int col = (cur - FIRST_ADDED) % 8;
        if (dir == 0) next = FIRST_ADDED + (col + 1) % n;
        else if (dir == 1) next = FIRST_ADDED + (col + n - 1) % n;
        else next = native_at_cell(up && !down ? 8 + col : col);
    } else {
        int cell = cell_of_native(cur), col = cell % 8;
        if (!((cell >= 8 && down && !up) || (cell < 8 && up && !down))) return 0;
        next = FIRST_ADDED + (col < n ? col : n - 1);
    }
    st8(racer + 0xBA, (uint8_t)next);
    uint32_t work = g_grid_obj ? grid_work(g_grid_obj) : 0;
    if (work && seat < 4 && next < FIRST_ADDED) st8(work + 0x3C + seat, (uint8_t)cell_of_native(next));
    c->r[4] = dir == 0 ? 0 : 1;
    return 1;
}

/* patches.txt, 81940DBC: the cursor's place on the grid (an animation frame = the cell, 0-15: the id, one less past
 * the skipped id 11); an added character's cursor takes its column's frame of the top row and is moved down to the
 * third row by rows_place */
uint32_t char_slots_highlight(uint32_t seat, uint32_t value) {
    if (seat >= 8 || !g_nadded || room_off()) return value;
    int id = (int)ld8(RACERS + seat * RACER_SIZE + 0xBA);
    return id >= FIRST_ADDED && id < FIRST_ADDED + g_nadded ? (uint32_t)((id - FIRST_ADDED) % 8) : value;  /* its column; the third row comes from the cursor object's y */
}

/* patches.txt, 81940224 (confirmed gear card) and 819408A0 (gear browsing card): those cards take the name plate
 * from the same per-id table as the character card (819D376C[id]); an added character's own plate instead. The
 * card's seat is its byte +0x37. */
void char_slots_name_plate(uint32_t obj, uint32_t slot) {
    uint32_t seat = ld8(obj + 0x37);
    if (seat >= 8 || !g_nadded) return;
    const Added* a = added_of((int)ld8(RACERS + seat * RACER_SIZE + 0xBA));
    if (a && a->name_sprite >= 0) st16(obj + slot, (uint16_t)a->name_sprite);
}

/* ---- Race and results faces --------------------------------------------------------------------------------------
 *
 * The results rows draw each racer's face from one 256 x 256 C8 sheet (the race HUD's: faces, "1P".."COM" tags), its
 * rectangle from 819F28B8 + id x 16 {x, y, w, h} (38 x 30 cells; read at 8192C854, pointer at 8192C874). An added
 * character gets a free cell of that sheet: the renderer paints its face there when it decodes the sheet
 * (gx_sheet_overlay; the sheet is known by its Dolphin name, so another sheet is left alone) and the patch points the
 * row at a rectangle for that cell (free RAM FACE_RECTS). The face: the head cut from the card picture (as the grid
 * tile), see-through around it, with the white rim the game's faces have. Cells free on the USA sheet: 3. */
#define FACE_SHEET "tex1_256x256_d8d7b29f19324bf2_843adf87433cfe86_9"
#define FACE_RECTS 0x81AF6F00u  /* 16 bytes per added character */
enum { FACE_W = 38, FACE_H = 30 };
static const int k_face_cells[][2] = {{196, 178}, {94, 202}, {196, 208}};
void gx_sheet_overlay(const char* name, int x, int y, int w, int h, const uint8_t* rgba);
static uint8_t* g_face_px[MAX_ADDED];

static uint8_t* face_make(Added* a) {
    uint8_t* px = head_picture(a, FACE_W, FACE_H, 2);  /* 2 pixels of room for the rim */
    if (!px) return NULL;
    uint8_t rim[FACE_W * FACE_H] = {0};  /* white rim: 2 pixels around the picture */
    for (int y = 0; y < FACE_H; y++)
        for (int x = 0; x < FACE_W; x++) {
            int m = 0;
            for (int dy = -2; dy <= 2; dy++)
                for (int dx = -2; dx <= 2; dx++) {
                    int yy = y + dy, xx = x + dx;
                    if (yy >= 0 && yy < FACE_H && xx >= 0 && xx < FACE_W && px[((size_t)yy * FACE_W + (size_t)xx) * 4 + 3] > m)
                        m = px[((size_t)yy * FACE_W + (size_t)xx) * 4 + 3];
                }
            rim[y * FACE_W + x] = (uint8_t)m;
        }
    for (int i = 0; i < FACE_W * FACE_H; i++) {
        uint8_t* d = px + (size_t)i * 4;
        unsigned fa = d[3], ra = rim[i];
        if (ra > fa) {  /* white under the picture */
            d[0] = (uint8_t)((d[0] * fa + 255 * (ra - fa)) / ra);
            d[1] = (uint8_t)((d[1] * fa + 255 * (ra - fa)) / ra);
            d[2] = (uint8_t)((d[2] * fa + 255 * (ra - fa)) / ra);
            d[3] = (uint8_t)ra;
        }
    }
    return px;
}

/* ---- The course map's marker of an added character (user, 2026-12-25: its own instead of its base's).
 * The map draws each racer with a small coloured head shape from the race HUD's 512 x 512 sheet: sprite-table entry
 * 0x58 + id, {x, y, w, h}, 18 x 18 (read at 81819380 and 81819BE4; the game's are at y 191, x 74 + 18 x id, and a
 * second row). An added character with a picture of its own (map_icon = <png>, default map-icon.png in its folder)
 * gets an empty cell of that sheet and a rectangle in free RAM; without one it keeps its base's. Render only.
 * Cells used on the USA sheet: 2 (many more are empty). */
#define MAP_SHEET "tex1_512x512_6e2a2924575e9af0_ecfcbd9527f0f358_9"
#define MAP_RECTS 0x81AF6E00u  /* 16 bytes per added character, between WORD_MARKS and FACE_RECTS */
enum { MAPI_W = 18, MAPI_H = 18 };
static const int k_map_cells[][2] = {{236, 41}, {260, 41}};
static uint8_t* g_map_px[MAX_ADDED];

static uint8_t* map_icon_make(Added* a) {
    char path[700];
    int w, h, n;
    snprintf(path, sizeof path, "%s/%s", a->dir, a->map_icon[0] ? a->map_icon : "map-icon.png");
    uint8_t* src = stbi_load(path, &w, &h, &n, 4);
    if (!src) return NULL;
    uint8_t* px = calloc((size_t)MAPI_W * MAPI_H, 4);
    if (px && w > 0 && h > 0) {  /* fitted whole into the cell, centred, each texel the average of what it covers */
        const float k = fminf((float)MAPI_W / (float)w, (float)MAPI_H / (float)h), s = k > 1.0f ? 1.0f : k;
        const int ow = (int)((float)w * s + 0.5f), oh = (int)((float)h * s + 0.5f), ox = (MAPI_W - ow) / 2, oy = (MAPI_H - oh) / 2;
        for (int y = 0; y < oh; y++)
            for (int x = 0; x < ow; x++) {
                const int x0 = (int)((float)x / s), x1 = (int)((float)(x + 1) / s), y0 = (int)((float)y / s), y1 = (int)((float)(y + 1) / s);
                unsigned acc[4] = {0, 0, 0, 0}, cnt = 0;
                for (int yy = y0; yy < (y1 > y0 ? y1 : y0 + 1) && yy < h; yy++)
                    for (int xx = x0; xx < (x1 > x0 ? x1 : x0 + 1) && xx < w; xx++) {
                        const uint8_t* q = src + 4 * ((size_t)yy * (size_t)w + (size_t)xx);
                        acc[0] += q[0] * q[3]; acc[1] += q[1] * q[3]; acc[2] += q[2] * q[3]; acc[3] += q[3]; cnt++;
                    }
                uint8_t* d = px + 4 * ((size_t)(oy + y) * MAPI_W + (size_t)(ox + x));
                if (cnt && acc[3]) { d[0] = (uint8_t)(acc[0] / acc[3]); d[1] = (uint8_t)(acc[1] / acc[3]); d[2] = (uint8_t)(acc[2] / acc[3]); d[3] = (uint8_t)(acc[3] / cnt); }
            }
    }
    stbi_image_free(src);
    return px;
}

static void map_icons_setup(void) {
    int cell = 0;
    for (int k = 0; k < g_nadded && cell < (int)(sizeof k_map_cells / sizeof k_map_cells[0]); k++) {
        if (!g_map_px[k]) g_map_px[k] = map_icon_make(&g_added[k]);
        if (!g_map_px[k]) continue;
        gx_sheet_overlay(MAP_SHEET, k_map_cells[cell][0], k_map_cells[cell][1], MAPI_W, MAPI_H, g_map_px[k]);
        const uint32_t r = MAP_RECTS + (uint32_t)k * 16u;
        st32(r, (uint32_t)k_map_cells[cell][0]);
        st32(r + 4, (uint32_t)k_map_cells[cell][1]);
        st32(r + 8, MAPI_W);
        st32(r + 12, MAPI_H);
        g_added[k].map_rect = 1;
        rt_log("[chars] %s: map marker in cell %d,%d", g_added[k].name, k_map_cells[cell][0], k_map_cells[cell][1]);
        cell++;
    }
}
/* patches.txt: the sprite-table entry of a racer's map marker */
uint32_t char_slots_map_cell(uint32_t racer, uint32_t cell) {
    if (racer < RACERS || racer >= RACERS + 8u * RACER_SIZE) return cell;
    const uint32_t id = ld8(racer + 0xBAu);
    if (id < FIRST_ADDED || id >= FIRST_ADDED + (uint32_t)g_nadded || !g_added[id - FIRST_ADDED].map_rect) return cell;
    return MAP_RECTS + (id - FIRST_ADDED) * 16u;
}

/* boot (char_slots_linked): one free cell per added character, in order; the rectangles in free RAM */
static void faces_setup(void) {
    int cell = 0;
    for (int k = 0; k < g_nadded && cell < (int)(sizeof k_face_cells / sizeof k_face_cells[0]); k++) {
        if (!g_face_px[k]) g_face_px[k] = face_make(&g_added[k]);
        if (!g_face_px[k]) continue;
        gx_sheet_overlay(FACE_SHEET, k_face_cells[cell][0], k_face_cells[cell][1], FACE_W, FACE_H, g_face_px[k]);
        uint32_t r = FACE_RECTS + (uint32_t)k * 16u;
        st32(r, (uint32_t)k_face_cells[cell][0]);
        st32(r + 4, (uint32_t)k_face_cells[cell][1]);
        st32(r + 8, FACE_W);
        st32(r + 12, FACE_H);
        rt_log("[chars] %s: race face in cell %d,%d", g_added[k].name, k_face_cells[cell][0], k_face_cells[cell][1]);
        cell++;
    }
}

/* ---- The results list's name of an added racer (user, 2026-12-23: "in the exact same style as the vanilla").
 * The game draws each name from a 256 x 256 sheet of 128 x 20 cells, one per character (rectangle table + base id
 * x 16, read at 8192AB50); the sheet is full. An added racer borrows the cell of a character that is not in the race,
 * and that cell is repainted with its name, set from the sheet's own letters (each letter is cut from one of the
 * game's names; B, P, F and Z, which no name has, are made from R, R, E and a turned N). A name with a letter that
 * cannot be made keeps its base's name. Render only. */
#define NAME_SHEET "tex1_256x256_b2fa4848370a5ee8_038e246c9b4efd90_8"
enum { RNAME_W = 128, RNAME_H = 20, GLYPH_MAX = 24 };
static uint32_t g_name_table;
static int g_name_cell[MAX_ADDED];  /* the native id whose cell an added character borrows, -1 = none */
typedef struct { int w, h, top; uint8_t px[GLYPH_MAX * GLYPH_MAX][4]; } Glyph;
static int name_core(const uint8_t* p) { return p[3] >= 128 && (p[0] * 3 + p[1] * 6 + p[2]) / 10 >= 96; }
/* the letters of one cell: connected groups of bright pixels, left to right; 0 unless there are exactly n */
static int cell_glyphs(const uint8_t* rgba, int sw, int cx, int cy, int n, Glyph* out) {
    static int label[RNAME_H][RNAME_W];
    int minx[40], maxx[40], miny[40], maxy[40], groups = 0;
    memset(label, 0, sizeof label);
    for (int y = 0; y < RNAME_H; y++)
        for (int x = 0; x < RNAME_W; x++) {
            if (label[y][x] || !name_core(rgba + ((size_t)(cy + y) * (size_t)sw + (size_t)(cx + x)) * 4)) continue;
            if (groups == 39) return 0;
            int id = ++groups, sp = 0;
            static int stack[RNAME_W * RNAME_H];
            minx[id] = maxx[id] = x; miny[id] = maxy[id] = y;
            stack[sp++] = y * RNAME_W + x;
            label[y][x] = id;
            while (sp) {
                const int at = stack[--sp], px = at % RNAME_W, py = at / RNAME_W;
                if (px < minx[id]) minx[id] = px;
                if (px > maxx[id]) maxx[id] = px;
                if (py < miny[id]) miny[id] = py;
                if (py > maxy[id]) maxy[id] = py;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        const int nx = px + dx, ny = py + dy;
                        if (nx < 0 || ny < 0 || nx >= RNAME_W || ny >= RNAME_H || label[ny][nx]) continue;
                        if (!name_core(rgba + ((size_t)(cy + ny) * (size_t)sw + (size_t)(cx + nx)) * 4)) continue;
                        label[ny][nx] = id;
                        stack[sp++] = ny * RNAME_W + nx;
                    }
            }
        }
    /* specks (anti-aliasing crumbs) do not count as letters */
    int order[40], k = 0;
    for (int id = 1; id <= groups; id++)
        if ((maxx[id] - minx[id] + 1) * (maxy[id] - miny[id] + 1) >= 12 && maxy[id] - miny[id] >= 5) order[k++] = id;
    if (k != n) return 0;
    for (int a = 0; a < k; a++)
        for (int b = a + 1; b < k; b++)
            if (minx[order[b]] < minx[order[a]]) { int t = order[a]; order[a] = order[b]; order[b] = t; }
    for (int a = 0; a < k; a++) {
        const int id = order[a];
        Glyph* g = &out[a];
        g->w = maxx[id] - minx[id] + 1;
        g->h = maxy[id] - miny[id] + 1;
        g->top = miny[id];
        if (g->w > GLYPH_MAX || g->h > GLYPH_MAX) return 0;
        memset(g->px, 0, sizeof g->px);
        for (int y = 0; y < g->h; y++)
            for (int x = 0; x < g->w; x++)
                if (label[miny[id] + y][minx[id] + x] == id)
                    memcpy(g->px[y * GLYPH_MAX + x], rgba + ((size_t)(cy + miny[id] + y) * (size_t)sw + (size_t)(cx + minx[id] + x)) * 4, 4);
    }
    return 1;
}
static void names_paint(uint8_t* rgba, int sw, int sh) {
    if (getenv("SR_NAMELOG")) rt_log("[names] painter called, table %08X", g_name_table);
    if (!g_name_table || sw != 256 || sh != 256) return;
    static const char* const text[17] = {"SONIC", "TAILS", "KNUCKLES", "AMY", "JET", "STORM", "WAVE", NULL, "CREAM",
                                         "ROUGE", "SHADOW", NULL, "NIGHTS", "AIAI", "ULALA", NULL, NULL};
    static Glyph letter[26];
    static Glyph row[12];
    int have[26] = {0};
    for (int id = 0; id < 17; id++) {
        if (!text[id]) continue;
        const int n = (int)strlen(text[id]), cx = (int)ld32(g_name_table + 16u * (uint32_t)id), cy = (int)ld32(g_name_table + 16u * (uint32_t)id + 4);
        if (n > 12 || cx < 0 || cy < 0 || cx + RNAME_W > sw || cy + RNAME_H > sh || !cell_glyphs(rgba, sw, cx, cy, n, row)) continue;
        for (int i = 0; i < n; i++) {
            const int c = text[id][i] - 'A';
            if (c >= 0 && c < 26 && !have[c]) { letter[c] = row[i]; have[c] = 1; }
        }
    }
    if (getenv("SR_NAMELOG")) {
        char got[32];
        int n = 0;
        for (int c = 0; c < 26; c++) if (have[c]) got[n++] = (char)('A' + c);
        got[n] = 0;
        rt_log("[names] sheet painted: letters found %s", got);
    }
    /* the letters no name of the game has */
    if (!have['B' - 'A'] && have['R' - 'A']) {  /* R's upper bowl, and the same again upside down below it */
        Glyph g = letter['R' - 'A'];
        for (int y = g.h / 2; y < g.h; y++)
            for (int x = 0; x < g.w; x++) memcpy(g.px[y * GLYPH_MAX + x], letter['R' - 'A'].px[(g.h - 1 - y) * GLYPH_MAX + x], 4);
        letter['B' - 'A'] = g; have['B' - 'A'] = 1;
    }
    if (!have['P' - 'A'] && have['R' - 'A']) {  /* R without its leg */
        Glyph g = letter['R' - 'A'];
        for (int y = g.h * 6 / 10; y < g.h; y++)
            for (int x = g.w * 4 / 10; x < g.w; x++) memset(g.px[y * GLYPH_MAX + x], 0, 4);
        letter['P' - 'A'] = g; have['P' - 'A'] = 1;
    }
    if (!have['F' - 'A'] && have['E' - 'A']) {  /* E without its foot */
        Glyph g = letter['E' - 'A'];
        for (int y = g.h * 7 / 10; y < g.h; y++)
            for (int x = g.w * 4 / 10; x < g.w; x++) memset(g.px[y * GLYPH_MAX + x], 0, 4);
        letter['F' - 'A'] = g; have['F' - 'A'] = 1;
    }
    if (!have['Z' - 'A'] && have['E' - 'A']) {
        /* E's top and bottom arms, and between them its stem laid as the diagonal: every row of the stem (its own
         * outline and shading) is moved from the right end of the top arm to the left end of the bottom one. (A turned
         * N stood crooked: the lettering leans, and turning it leaned it the other way.) */
        const Glyph* s = &letter['E' - 'A'];
        Glyph g = *s;
        int bar = 0, ref = s->h * 3 / 10, stem = 0, x0 = 0;
        while (bar < s->h / 2 && s->px[bar * GLYPH_MAX + s->w * 8 / 10][3]) bar++;   /* the top arm's thickness */
        while (x0 < s->w && !s->px[ref * GLYPH_MAX + x0][3]) x0++;
        while (x0 + stem < s->w && s->px[ref * GLYPH_MAX + x0 + stem][3]) stem++;       /* the stem's width, between arms */
        if (bar > 0 && stem > 0 && bar * 2 < s->h && stem < s->w) {
            const int y0 = bar, y1 = s->h - bar, span = y1 - y0 > 1 ? y1 - y0 - 1 : 1;
            for (int y = y0; y < y1; y++) {
                for (int x = 0; x < g.w; x++) memset(g.px[y * GLYPH_MAX + x], 0, 4);
                /* a level run of a slanted stroke looks thinner than the stem it was cut from: twice its width, the
                 * outline pixels at both ends kept, the inside repeated */
                const int wide = stem * 2 < g.w ? stem * 2 : stem;
                const int at = (g.w - wide) * (y1 - 1 - y) / span;
                for (int x = 0; x < wide && at + x < g.w; x++) {
                    const int from = x == 0 ? 0 : x == wide - 1 ? stem - 1 : stem > 2 ? 1 + (x - 1) * (stem - 2) / (wide - 2) : 0;
                    memcpy(g.px[y * GLYPH_MAX + at + x], s->px[ref * GLYPH_MAX + x0 + from], 4);
                }
            }
            letter['Z' - 'A'] = g; have['Z' - 'A'] = 1;
        }
    }
    for (int k = 0; k < g_nadded; k++) {
        const int cell = g_name_cell[k];
        if (cell < 0 || cell >= 17) continue;
        const char* nm = g_added[k].name;
        int width = 0, n = 0, ok = 1;
        for (const char* q = nm; *q && ok; q++, n++) {
            const int c = toupper((unsigned char)*q) - 'A';
            if (*q == ' ') { width += 5; continue; }
            if (c < 0 || c >= 26 || !have[c]) ok = 0;
            else width += letter[c].w + 1;
        }
        const int cx = (int)ld32(g_name_table + 16u * (uint32_t)cell), cy = (int)ld32(g_name_table + 16u * (uint32_t)cell + 4);
        if (!ok || !n || width > RNAME_W - 4 || cx < 0 || cy < 0 || cx + RNAME_W > sw || cy + RNAME_H > sh) { g_name_cell[k] = -1; continue; }
        /* the outline's colour: the darkest opaque pixel of the cell being replaced */
        uint8_t ink[4] = {8, 8, 8, 255};
        static uint8_t cellpx[RNAME_H][RNAME_W][4];
        memset(cellpx, 0, sizeof cellpx);
        int x = (RNAME_W - (width - 1)) / 2;
        for (const char* q = nm; *q; q++) {
            if (*q == ' ') { x += 5; continue; }
            const Glyph* g = &letter[toupper((unsigned char)*q) - 'A'];
            for (int gy = 0; gy < g->h; gy++)
                for (int gx = 0; gx < g->w; gx++) {
                    const uint8_t* s = g->px[gy * GLYPH_MAX + gx];
                    const int py = g->top + gy, px = x + gx;
                    if (s[3] && py >= 0 && py < RNAME_H && px >= 0 && px < RNAME_W) memcpy(cellpx[py][px], s, 4);
                }
            x += g->w + 1;
        }
        for (int y = 0; y < RNAME_H; y++)  /* the dark rim: every empty pixel next to a letter, two pixels deep, softer outside */
            for (int xx = 0; xx < RNAME_W; xx++) {
                if (cellpx[y][xx][3]) continue;
                int near = 9;
                for (int dy = -2; dy <= 2; dy++)
                    for (int dx = -2; dx <= 2; dx++) {
                        const int ny = y + dy, nx = xx + dx;
                        if (ny < 0 || nx < 0 || ny >= RNAME_H || nx >= RNAME_W || !cellpx[ny][nx][3] || !name_core(cellpx[ny][nx])) continue;
                        const int d = dx * dx + dy * dy;
                        if (d < near) near = d;
                    }
                if (near <= 2) { memcpy(cellpx[y][xx], ink, 4); }
                else if (near <= 5) { memcpy(cellpx[y][xx], ink, 4); cellpx[y][xx][3] = 150; }
            }
        for (int y = 0; y < RNAME_H; y++)
            memcpy(rgba + ((size_t)(cy + y) * (size_t)sw + (size_t)cx) * 4, cellpx[y], RNAME_W * 4);
    }
}
/* patches.txt 8192AB50 (the results list: a racer's name rectangle in the names sheet, table + base id x 16) */
uint32_t char_slots_name_rect(uint32_t racer, uint32_t table, uint32_t rect) {
    void gx_sheet_painter(const char* name, void (*paint)(uint8_t* rgba, int w, int h));
    void gx_sheet_changed(void);
    if (!g_nadded || racer < RACERS || racer >= RACERS + 8 * RACER_SIZE) return rect;
    static uint8_t seen[8];
    static int ready;
    uint8_t now[8];
    for (uint32_t r = 0; r < 8; r++) now[r] = ld8(RACERS + r * RACER_SIZE + 0xBA);
    if (!ready || g_name_table != table || memcmp(seen, now, 8)) {
        /* another set of racers: each added one takes the cell of a character that does not race */
        static const uint8_t pick[] = {13, 14, 12, 8, 9, 5, 6, 4, 3, 2, 1, 10, 0};
        int used[17] = {0};
        memcpy(seen, now, 8);
        g_name_table = table;
        for (int r = 0; r < 8; r++) if (now[r] < 17) used[now[r] == 11 ? 0 : now[r]] = 1;
        for (int k = 0; k < g_nadded; k++) g_name_cell[k] = -1;
        for (int r = 0; r < 8; r++) {
            const int k = (int)now[r] - FIRST_ADDED;
            if (k < 0 || k >= g_nadded || g_name_cell[k] >= 0) continue;
            for (unsigned i = 0; i < sizeof pick; i++)
                if (!used[pick[i]]) { used[pick[i]] = 1; g_name_cell[k] = pick[i]; break; }
        }
        if (!ready) gx_sheet_painter(NAME_SHEET, names_paint);
        ready = 1;
        gx_sheet_changed();
    }
    const int k = (int)ld8(racer + 0xBA) - FIRST_ADDED;
    if (k < 0 || k >= g_nadded || g_name_cell[k] < 0) return rect;
    return table + 16u * (uint32_t)g_name_cell[k];
}

/* patches.txt 8192C874: the results row's face rectangle (rect = 819F28B8 + base id x 16) */
uint32_t char_slots_face_rect(uint32_t racer, uint32_t rect) {
    if (!g_nadded || racer < RACERS || racer >= RACERS + 8 * RACER_SIZE) return rect;
    int id = (int)ld8(racer + 0xBA);
    if (id < FIRST_ADDED || id >= FIRST_ADDED + g_nadded || !g_face_px[id - FIRST_ADDED]) return rect;
    return ld32(FACE_RECTS + (uint32_t)(id - FIRST_ADDED) * 16u + 8) ? FACE_RECTS + (uint32_t)(id - FIRST_ADDED) * 16u : rect;
}

/* patches.txt, 8193FB08 (Player Entry's "set this racer's character": stores +0xBA and +0xBF): the cursor code calls
 * it after every move with the id it read back, which for an added character is its base (char_id_seen). Storing the
 * base over the added character it stands for would undo the move (PC, stick on page 2: Blaze became Rouge, 2026-12-21),
 * so that one case keeps the added id. */
uint32_t char_slots_set_id(uint32_t racer, uint32_t id) {
    if (!g_nadded || racer < RACERS || racer >= RACERS + 8 * RACER_SIZE) return id;
    uint32_t now = ld8(racer + 0xBA);
    return now >= FIRST_ADDED && now < FIRST_ADDED + (uint32_t)g_nadded && (id & 0xFF) == g_base_of[now] ? now : id;
}

/* For the gear renderer (custom_racer.c / rr_anim.c): the name of the racer's gear if it is an added gear with its own
 * model file (gear/<Name>/gear.glb), else NULL. */
/* the game gear an added gear's record was copied from (stats_from), -1 = not an added gear: for the game's lists
 * that hold only its own gears (the computer driver's, #59) */
int char_slots_gear_source(uint32_t gear) {
    for (int k = 0; k < g_ngears; k++)
        if (g_gears[k].id > 0 && (uint32_t)g_gears[k].id == gear) return g_gears[k].stats_from;
    return -1;
}
const char* registry_gear_model(int racer) {
    if (racer < 0 || racer >= 8 || !g_ngears) return NULL;
    int gear = (int)ld8(RACERS + (uint32_t)racer * RACER_SIZE + 0xBB);
    for (int k = 0; k < g_ngears; k++)
        if (g_gears[k].id == gear && g_gears[k].glb) return g_gears[k].name;
    return NULL;
}

/* patches.txt, Player Entry's four reads of the save's "is this character unlocked" byte for a racer: the game reads
 * the byte of the id it sees, an added character's base. A new save has Shadow locked, so Silver (base Shadow) showed
 * an empty card and could not be chosen (found 2026-12-25 on an empty memory card). An added character is always
 * available (character.ini `available = no` leaves it out of the game altogether). */
uint32_t char_slots_unlocked(uint32_t racer, uint32_t status) {
    const int id = (int)ld8(racer + 0xBA);
    return id >= FIRST_ADDED && added_of(id) ? 1u : status;
}

/* an added gear with a rider list (riders = <names>): may this racer's character ride it (the game's own characters by
 * id, added ones by name) */
static int gear_listed(const AddedGear* g, uint32_t racer) {
    const int id = (int)ld8(racer + 0xBA);
    if (id < FIRST_ADDED) return (int)((g->riders >> id) & 1u);
    const Added* a = added_of(id);
    if (!a) return 0;
    char key[40];
    snprintf(key, sizeof key, ",%s,", a->name);
    for (const char* q = g->rider_names; *q; q++)
        if (!strncasecmp(q, key, strlen(key))) return 1;
    return 0;
}

/* patches.txt, 81941728 (the gear cycler's "may this character ride this gear": bit = 1 << id, tested against the
 * gear's rider mask): an added gear with a rider list is decided here, by the racer's real character (added ones by
 * name). Returns the bit to test (the mask of such gears is all ones). */
uint32_t char_slots_gear_rider(uint32_t racer, uint32_t gear, uint32_t bit) {
    {   /* added characters have no Running Shoes of their own yet: their base's are not offered (user, 2026-12-22) */
        int rs_row_of_gear(uint32_t gear);
        const int id = (int)ld8(racer + 0xBA);
        if (id >= FIRST_ADDED && added_of(id) && rs_row_of_gear(gear) >= 0) {
            /* Running Shoes: only its own pair (the gear's mask is its own id's bit, which the game's check never asks for) */
            return rs_row_of_gear(gear) == added_of(id)->shoes_row ? 1u << (id & 31) : 0;
        }
        /* a gear only one character may ride (Type-W is Wave's) stays that character's: an added character counts as
         * its base in the game's rider check, so it would be offered it (user, 2026-12-23) */
        /* gear 0 is every character's own signature board (for the base: Wave's Type-W, say). An added character
         * that names a board of its own (default_gear) rides that one instead */
        if (id >= FIRST_ADDED && gear == 0 && added_of(id) && added_of(id)->default_gear[0]) return 0;
        /* a gear it has no racer file for is never offered: the game would wait for the file for good. The game's gears
         * use the models 0-24 (boards), 40-49 (bikes) and 70-75 (skates) */
        if (id >= FIRST_ADDED && gear <= 40 && added_of(id) && added_of(id)->has_model[0]) {
            const uint32_t mdl = gear < 25 ? gear : gear < 35 ? gear + 15 : gear + 35;
            if (!added_of(id)->has_model[mdl]) return 0;
        }
        const RecompMove* t = moved(GEAR_TABLE);
        if (id >= FIRST_ADDED && added_of(id) && t && (gear + 1) * GEAR_REC <= t->cap) {
            const uint32_t riders = ld32(t->to + gear * GEAR_REC);
            if (getenv("SR_GEARLOG")) { static uint64_t seen; if (gear < 64 && !(seen >> gear & 1)) { seen |= 1ull << gear; rt_log("[gearlog] gear %u riders %08X bit %08X", gear, riders, bit); } }
            /* a gear only one character may ride is that character's (Blue Star II is Sonic's): an added character
             * counts as its base in the game's check and would get its base's */
            const int own = riders && !(riders & (riders - 1));
            /* Not offered either, unless character.ini `no_gears` gives another list: the Chaos Emerald (the super
             * forms are Sonic's and Shadow's), and another racer's starting gear. Gear 0, every racer's own board,
             * is handled above; this is the starting bike of the racer that rides only bikes. The starting skates
             * stay: nearly every racer may ride them in the game itself (maintainer, 2026-12-25). */
            const uint64_t no = added_of(id)->no_gears_set ? added_of(id)->no_gears : 1ull << GAME_GEAR_CHAOS_EMERALD | 1ull << 25;
            const int listed = gear < 64 && (no >> gear & 1);
            if (own || listed) {
                static uint64_t told;
                if (gear < 64 && !(told >> gear & 1)) { told |= 1ull << gear; rt_log("[gears] gear %u is not offered to added characters (riders %08X%s)", gear, riders, own ? ", one character's own" : ", on the no_gears list"); }
                return 0;
            }
            /* The game's check asks with the base's id, so a character whose own type is not its base's was offered
             * its base's type's gears (Silver, a Fly character built on Shadow, had the Speed gears and Blaze, Speed
             * on Wave, the Fly ones; testers, 2026-12-25). Such a character is offered what the game's characters of
             * its own type are: a gear that at least half of them may ride (a type's gears list all of them; no
             * names or gear numbers here, the tables as they are say it). */
            const RecompMove* info = moved(INFO_TABLE);
            const Added* a = added_of(id);
            int added_gear = 0;
            for (int k = 0; k < g_ngears; k++) if (g_gears[k].id && (uint32_t)g_gears[k].id == gear && g_gears[k].restricted) added_gear = 1;
            if (!added_gear && a->type >= 0 && a->base >= 0 && a->base < 17) {
                const uint32_t rows = info ? info->to : INFO_TABLE;
                if ((int)ld8(rows + (uint32_t)a->base * INFO_ROW) != a->type) {
                    int of_type = 0, may = 0;
                    for (uint32_t c = 0; c < 17; c++) {
                        if ((int)ld8(rows + c * INFO_ROW) != a->type) continue;
                        of_type++;
                        may += riders >> c & 1;
                    }
                    const int ok = of_type && may * 2 >= of_type;
                    if (getenv("SR_GEARLOG")) rt_log("[gearlog] %s (type %d): gear %u riders %08X: %d of its type's %d may ride it: %s",
                                                     a->name, a->type, gear, riders, may, of_type, ok ? "offered" : "not offered");
                    return ok ? (riders & bit ? bit : riders & (0u - riders)) : 0;
                }
            }
        }
    }
    for (int k = 0; k < g_ngears; k++) {
        const AddedGear* g = &g_gears[k];
        if (!g->id || (uint32_t)g->id != gear) continue;
        if (netplay_gears_off() && gear_counts(g)) return 0;
        if (!g->restricted) continue;
        return (uint32_t)gear_listed(g, racer);
    }
    return bit;
}

/* patches.txt, the Player Entry gear cycler (f_81941560). The game's gear list is a ring of gear ids: the stick steps
 * to the next or the previous id (wrapping at the ends) until it finds a gear the character may ride and the player
 * owns; a list opens with the racer's gear byte at "none" and one step forward (from a start the game chooses per
 * character). Added gears sit after the game's ids, so they came last in every list.
 * gear.ini `list = first`: such a gear comes first in the lists of the characters that may ride it (several: in name
 * order), and the list opens on it; the game's own gears follow in the game's order, from the gear the list would
 * have opened on. Characters with no such gear, and computer racers, keep the game's ring unchanged. */
static int g_gear_fresh;            /* this call of the cycler opens a list (the gear byte was "none") */
static int g_gear_opening;          /* this call of the cycler still looks for the list's first gear */
void char_slots_gear_begin(uint32_t racer, uint32_t gear) {
    (void)racer;
    g_gear_opening = g_gear_fresh = (gear & 0xFF) == 0xFF;
}
static int gear_fronts(uint32_t racer, int* out) {
    int n = 0;
    if (ld8(racer + 0xBC) || netplay_gears_off()) return 0;  /* a computer racer; a room without the added gears */
    for (int k = 0; k < g_ngears; k++)
        if (g_gears[k].first && g_gears[k].id > 0 && g_gears[k].flag && (!g_gears[k].restricted || gear_listed(&g_gears[k], racer)))
            out[n++] = g_gears[k].id;
    return n;
}
/* The racer's own Running Gear stands second in its list, or right after the added gears that come first: Sonic's, Silver's and Blaze's 2,
 * Shadow's 4 (user, 2026-12-29). -1 = none, or the order it always had (computer racers; a room with a version before v0.16.8). */
static int gear_running(uint32_t racer) {
    int rs_gear_of_row(int row);
    int rs_row_of_character(int character);
    if (ld8(racer + 0xBC) || !netplay_gear_order()) return -1;
    int row = rs_row_of_character((int)ld8(racer + 0xBA));
    for (int i = 0; i < g_nadded; i++) if (g_added[i].id == (int)ld8(racer + 0xBA)) row = g_added[i].shoes_row;
    if (row >= 0) return rs_gear_of_row(row);
    if (!netplay_gears_off())   /* a character without a Running Gear: an added gear that asks for the place (gear.ini list = second) */
        for (int k = 0; k < g_ngears; k++)
            if (g_gears[k].second && g_gears[k].id > 0 && g_gears[k].flag && (!g_gears[k].restricted || gear_listed(&g_gears[k], racer))) return g_gears[k].id;
    return -1;
}
static int gear_front_at(const int* f, int nf, int gear) {
    for (int i = 0; i < nf; i++) if (f[i] == gear) return i;
    return -1;
}
/* the game's own step from gear `cur`, passing over the gears that come first */
static int gear_natural(const int* f, int nf, int cur, int dir, int last) {
    for (int tries = 0; tries <= last + 1; tries++) {
        cur += dir;
        if (cur > last) cur = 0;
        if (cur < 0) cur = last;
        if (gear_front_at(f, nf, cur) < 0) break;
    }
    return cur;
}
uint32_t char_slots_gear_step(uint32_t racer, int32_t cur, int dir) {
    const int last = char_slots_gear_last();
    int f[MAX_GEARS + 1];
    const int fresh = g_gear_fresh, known = racer >= RACERS && racer < RACERS + 8 * RACER_SIZE, own = known ? gear_running(racer) : -1;
    g_gear_fresh = 0;
    int nf = known ? gear_fronts(racer, f) : 0;
    if (!nf && own > 0) {       /* a character with a board of its own (default_gear): the list opens on that one, not on the game's first */
        const char* board = registry_default_gear((int)((racer - RACERS) / RACER_SIZE));
        for (int k = 0; board && *board && !netplay_gears_off() && k < g_ngears; k++) if (g_gears[k].id > 0 && !strcasecmp(g_gears[k].name, board)) { f[nf++] = g_gears[k].id; break; }
    }
    if (nf && own > 0) f[nf++] = own;
    if (!nf && own > 0) {  /* the game's first gear, the Running Gear, the game's others */
        int* first = &g_gear_ring_start[(racer - RACERS) / RACER_SIZE];
        if (g_gear_opening && dir > 0) return (uint32_t)(*first = gear_natural(&own, 1, cur, 1, last));  /* until one is allowed */
        if (*first < 0 || *first > last || *first == own) *first = gear_natural(&own, 1, -1, 1, last);
        if (cur == own) return (uint32_t)(dir > 0 ? gear_natural(&own, 1, *first, 1, last) : *first);
        if (dir > 0 && cur == *first) return (uint32_t)own;
        const int n = gear_natural(&own, 1, cur, dir, last);
        return (uint32_t)(dir < 0 && n == *first ? own : n);
    }
    if (!nf) {  /* the game's ring as it is */
        int n = cur + dir;
        return (uint32_t)(n > last ? 0 : n < 0 ? last : n);
    }
    int* start = &g_gear_ring_start[(racer - RACERS) / RACER_SIZE];
    if (fresh && dir > 0) {  /* the list opens: remember where the game would have, and open on the first added gear */
        *start = gear_natural(f, nf, cur, 1, last);
        return (uint32_t)f[0];
    }
    if (*start < 0 || *start > last || gear_front_at(f, nf, *start) >= 0) *start = gear_natural(f, nf, -1, 1, last);
    const int at = gear_front_at(f, nf, cur);
    if (dir > 0) {
        if (at >= 0) return (uint32_t)(at + 1 < nf ? f[at + 1] : *start);
        const int n = gear_natural(f, nf, cur, 1, last);
        return (uint32_t)(n == *start ? f[0] : n);
    }
    if (at >= 0) return (uint32_t)(at > 0 ? f[at - 1] : gear_natural(f, nf, *start, -1, last));
    return (uint32_t)(cur == *start ? f[nf - 1] : gear_natural(f, nf, cur, -1, last));
}
