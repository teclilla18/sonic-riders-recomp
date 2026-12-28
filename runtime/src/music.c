/* Custom music: your own songs for each stage and for the menus, picked when the game starts a song.
 *
 * A mod can carry a `music/` folder with one folder per category:
 *     mods/<pack>/music/01 Metal City/<songs>          (a stage: a number 1-16, a stage name, or both)
 *     mods/<pack>/music/Main menu/<songs>              (a menu: Title screen, Main menu, Results)
 *     mods/<pack>/music/01 Metal City/music.ini        (optional pack defaults: shuffle = on|off,
 *                                                        original = off|rare|normal|often, <song file> = ...)
 * `mods/My Music` is the player's own pack: the PC launcher's Custom Music page copies songs into it, and on
 * devices without the launcher the game makes its empty category folders so songs can be copied in by hand.
 * The game has 8 stage song files (S1.ADX-S8.ADX); stages 9-16 reuse those of stages 1-8. mods.c makes each of
 * them, and each menu song file, a "music slot" on the virtual disc (as large as its largest song) and asks
 * music_pick() which file to serve when the game starts reading it:
 *   - stages: player 1 holds a direction on the d-pad while the race loads: that song of the list (bits 0x80/0x40/
 *     0x20/0x10 of the game's controller struct: first to fourth song; 0x01 held: the original song);
 *   - otherwise, with shuffle on, a weighted random pick that never repeats the last song;
 *   - shuffle off: the one song chosen (`play = original` or `play = <pack>/<file>`; default the first song).
 * The stage is the race setup's stage number (REL bss +0x17928, 1-16). No songs are shipped: people add their own.
 * SR_MUSIC=0 turns it off; it is also off in online sessions (also when the online lobby opens at start, before SR_NET is set) and replays (every machine must read the same data).
 * Formats: ADX (the game's own) and MP3, OGG, FLAC, WAV (music_convert.c, converted once into
 * <category folder>/.converted/, by the launcher when added or by the game the first time a song is picked). */
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

#include "recomp_table.h"
#include "runtime.h"
#include "online_boot.h" /* the online app opens its lobby before the disc is set up: music slots would change the file table */

#define STAGES 16
#define MENUS 3
#define CATS (STAGES + MENUS)
/* race setup: stage number, 1-16 for the Grand Prix stages: REL bss +0x17928 (0x806129A8 in the original game, where
 * the module's bss follows its image) */
#define STAGE_BSS_OFF 0x17928u
#define RACE_CLOCK 0x81A16E40u   /* race clock: hundredths, seconds, minutes (game-addresses.md); 0 before the start */
#define PAD1_HELD 0x801AF9F8u    /* player 1's controller struct (0x801AF9F0) +0x8: held buttons */

static const char* const CAT_NAMES[CATS] = {
    "Metal City", "Splash Canyon", "Egg Factory", "Green Cave", "Sand Ruins", "Babylon Garden", "Digital Dimension",
    "Sega Carnival", "Night Chase", "Red Canyon", "Ice Factory", "White Cave", "Dark Desert", "Sky Road",
    "Babylon Guardian", "Sega Illusion", "Title screen", "Main menu", "Results"};
/* the disc file each menu category replaces (slot 9 + its index) */
static const char* const MENU_FILES[MENUS] = {"S24.ADX", "S20.ADX", "S30.ADX"};

/* weight 0 off, 1 rare, 2 normal, 3 often; key "<mod>/<file>" names it in the player's music.ini */
/* path: the ADX served (for MP3/OGG/FLAC/WAV, its converted copy in <category folder>/.converted/); src: the
 * song as added; conv 1 = not converted yet (done the first time it is picked), -1 = cannot be converted */
typedef struct { char path[512]; char src[512]; char name[160]; char title[160]; char pack[64]; char key[224]; uint64_t size; int weight, conv; } Song;
#define PENDING_SIZE (48u << 20)  /* room kept on the virtual disc for a song not converted yet (~8 min) */
int music_convert(const char* src, const char* dst);
typedef struct {
    Song* songs;
    int n, cap, init;
    int shuffle, orig_weight;  /* orig_weight: the game's own song in the shuffle */
    int fixed;                 /* shuffle off: the song played, -1 the original */
    int last;                  /* index of the last song played, -1 none, -2 the original */
} Cat;
static Cat g_cat[CATS];
static int g_off = -1;
static const char* g_off_why;
static uint32_t g_rng = 0x9E3779B9u;

static void cat_init(Cat* c, int idx) {
    if (c->init) return;
    c->init = 1;
    c->shuffle = idx < STAGES;
    c->orig_weight = idx < STAGES ? 1 : 2;
    c->fixed = 0;
    c->last = -1;
}

static int disabled(void) {
    if (g_off < 0) {
        const char* e = getenv("SR_MUSIC");
        g_off = 0;
        if (e && *e == '0') { g_off = 1; g_off_why = "Custom music is turned off (SR_MUSIC=0)."; }
        else if (getenv("SR_NET") || online_lobby_visible()) { g_off = 1; g_off_why = "Custom music is off in online races: every player hears the game's own songs."; }
        else if (getenv("SR_REPLAY")) { g_off = 1; g_off_why = "Custom music is off while a recording plays."; }
        for (int i = 0; i < CATS; i++) cat_init(&g_cat[i], i);
    }
    return g_off;
}
/* NULL while custom music works, else the reason it is off (the Music page shows it) */
const char* music_off_reason(void) { disabled(); return g_off_why; }

/* "01 Metal City", "1", "metal-city", "Stage 09 Night Chase", "Main menu" -> category 0-18, or -1 */
static int cat_of(const char* dir) {
    const char* p = dir;
    while (*p && !isdigit((unsigned char)*p)) p++;
    if (*p) {
        int v = atoi(p);
        if (v >= 1 && v <= STAGES) return v - 1;
    }
    char want[64], have[64];
    size_t k = 0;
    for (const char* q = dir; *q && k + 1 < sizeof have; q++)
        if (isalpha((unsigned char)*q)) have[k++] = (char)tolower((unsigned char)*q);
    have[k] = 0;
    for (int s = 0; s < CATS; s++) {
        k = 0;
        for (const char* q = CAT_NAMES[s]; *q && k + 1 < sizeof want; q++)
            if (isalpha((unsigned char)*q)) want[k++] = (char)tolower((unsigned char)*q);
        want[k] = 0;
        if (k && strstr(have, want)) return s;
    }
    return -1;
}

static int ieq_name(const char* a, const char* b) {
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    return !*a && !*b;
}

static int has_ext(const char* name, const char* ext) {
    size_t n = strlen(name), e = strlen(ext);
    if (n <= e) return 0;
    for (size_t i = 0; i < e; i++)
        if (tolower((unsigned char)name[n - e + i]) != ext[i]) return 0;
    return 1;
}

static int weight_word(const char* v) {
    if (!strncmp(v, "normal", 6) || !strncmp(v, "on", 2) || !strncmp(v, "yes", 3)) return 2;
    if (!strncmp(v, "off", 3) || !strncmp(v, "no", 2) || *v == '0') return 0;
    if (!strncmp(v, "rare", 4) || *v == '1') return 1;
    if (!strncmp(v, "often", 5) || *v == '3') return 3;
    return 2;
}

/* music.ini of one category folder (a pack's defaults) */
static void read_ini(const char* dir, Cat* c, int first_new) {
    char p[600], line[600];
    snprintf(p, sizeof p, "%s/music.ini", dir);
    FILE* f = fopen(p, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char* s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (*s == '#' || *s == ';' || *s == '[') continue;
        char* eq = strchr(s, '=');
        if (!eq) continue;
        char* ke = eq;
        while (ke > s && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
        *ke = 0;
        char* v = eq + 1;
        while (*v == ' ' || *v == '\t') v++;
        v[strcspn(v, "\r\n")] = 0;
        if (!strcmp(s, "play")) {
            if (ieq_name(v, "original")) c->fixed = -1;
            for (int i = first_new; i < c->n; i++)
                if (ieq_name(c->songs[i].name, v)) c->fixed = i;
            continue;
        }
        for (char* q = v; *q; q++) *q = (char)tolower((unsigned char)*q);
        if (!strcmp(s, "shuffle")) c->shuffle = weight_word(v) != 0;
        else if (!strcmp(s, "original")) c->orig_weight = weight_word(v);
        else
            for (int i = first_new; i < c->n; i++)
                if (!strcmp(c->songs[i].name, s)) c->songs[i].weight = weight_word(v);
    }
    fclose(f);
}

static int cmp_song(const void* a, const void* b) { return strcmp(((const Song*)a)->name, ((const Song*)b)->name); }

/* what the pages show: "my_cool_song.mp3" -> "my cool song", "Last-Lap-Lights.wav" -> "Last Lap Lights"; a name
 * that already has spaces keeps its hyphens */
static void title_of(const char* file, char* out, size_t n) {
    snprintf(out, n, "%s", file);
    char* dot = strrchr(out, '.');
    if (dot && dot != out) *dot = 0;
    const int spaced = strchr(out, ' ') != NULL;
    for (char* q = out; *q; q++)
        if (*q == '_' || (*q == '-' && !spaced)) *q = ' ';
}

static void make_dir(const char* p) {
#ifdef _WIN32
    _mkdir(p);
#else
    mkdir(p, 0777);
#endif
}

/* mods.c, before the mods are listed: on devices without the PC launcher (or with SR_MUSIC_FOLDERS=1) make the
 * player's own pack with one empty folder per category, so adding a song is "copy it into the stage's folder" */
void music_make_folders(const char* mods_dir) {
#ifdef _WIN32
    const char* e = getenv("SR_MUSIC_FOLDERS");
    if (!e || *e != '1') return;
#endif
    if (disabled()) return;
    char p[600];
    struct stat st;
    snprintf(p, sizeof p, "%s/My Music/music/Results", mods_dir);
    if (stat(p, &st) == 0) return;  /* made before */
    make_dir(mods_dir);
    snprintf(p, sizeof p, "%s/My Music", mods_dir);
    make_dir(p);
    snprintf(p, sizeof p, "%s/My Music/music", mods_dir);
    make_dir(p);
    for (int i = 0; i < CATS; i++) {
        if (i < STAGES) snprintf(p, sizeof p, "%s/My Music/music/%02d %s", mods_dir, i + 1, CAT_NAMES[i]);
        else snprintf(p, sizeof p, "%s/My Music/music/%s", mods_dir, CAT_NAMES[i]);
        make_dir(p);
    }
    snprintf(p, sizeof p, "%s/My Music/How to add songs.txt", mods_dir);
    FILE* f = fopen(p, "w");
    if (f) {
        fputs("Your own music for Sonic Riders\n"
              "===============================\n\n"
              "1. Open the folder \"music\" next to this file.\n"
              "2. Open the folder of a stage (for example \"01 Metal City\") or a menu (for example \"Main menu\").\n"
              "3. Copy your songs into it. MP3, OGG, FLAC, WAV and ADX files work.\n"
              "4. Start the game. Your songs now play there.\n\n"
              "To choose how often each song plays, open the game's menu and pick \"Music\".\n"
              "No songs come with the game: add music you own or downloaded yourself.\n", f);
        fclose(f);
    }
    rt_log("[music] made the folders for your own songs in %s/My Music/music", mods_dir);
}

/* mods.c, for each mod that is on: <mods dir>/<mod>/music */
void music_scan(const char* music_dir, const char* mod_name) {
    if (disabled()) return;
    DIR* d = opendir(music_dir);
    if (!d) return;
    struct dirent* e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char sub[512];
        snprintf(sub, sizeof sub, "%s/%s", music_dir, e->d_name);
        struct stat st;
        if (stat(sub, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        int ci = cat_of(e->d_name);
        if (ci < 0) {
            rt_log("[music] %s: folder \"%s\" is not a stage (name or number 1-16) or a menu; skipped", mod_name, e->d_name);
            continue;
        }
        Cat* c = &g_cat[ci];
        int first = c->n;
        DIR* sd = opendir(sub);
        if (!sd) continue;
        struct dirent* f;
        while ((f = readdir(sd))) {
            if (f->d_name[0] == '.') continue;
            int adx = has_ext(f->d_name, ".adx");
            if (!adx && !has_ext(f->d_name, ".mp3") && !has_ext(f->d_name, ".ogg") && !has_ext(f->d_name, ".flac") &&
                !has_ext(f->d_name, ".wav"))
                continue;
            char p[600];
            snprintf(p, sizeof p, "%s/%s", sub, f->d_name);
            if (stat(p, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0x40) continue;
            uint64_t src_size = (uint64_t)st.st_size;
            if (c->n == c->cap) {
                c->cap = c->cap * 2 + 8;
                c->songs = realloc(c->songs, (size_t)c->cap * sizeof *c->songs);
                if (!c->songs) rt_fatal("out of memory (music)");
            }
            Song* s = &c->songs[c->n++];
            memset(s, 0, sizeof *s);
            snprintf(s->name, sizeof s->name, "%s", f->d_name);
            title_of(f->d_name, s->title, sizeof s->title);
            snprintf(s->pack, sizeof s->pack, "%s", mod_name);
            snprintf(s->key, sizeof s->key, "%s/%s", mod_name, f->d_name);
            s->weight = 2;
            if (adx) {
                snprintf(s->path, sizeof s->path, "%s", p);
                s->size = src_size;
            } else {  /* converted once; the copy's name holds the source's size, so a changed song is redone */
                snprintf(s->src, sizeof s->src, "%s", p);
                /* "v2": copies made before the loop fix (music_convert.c) stop after one pass; they are removed */
                snprintf(s->path, sizeof s->path, "%s/.converted/%s.%llu.adx", sub, f->d_name, (unsigned long long)src_size);
                remove(s->path);
                snprintf(s->path, sizeof s->path, "%s/.converted/%s.%llu.v2.adx", sub, f->d_name, (unsigned long long)src_size);
                if (stat(s->path, &st) == 0 && st.st_size > 0x400) s->size = (uint64_t)st.st_size;
                else { s->conv = 1; s->size = PENDING_SIZE; }
            }
        }
        closedir(sd);
        qsort(c->songs + first, (size_t)(c->n - first), sizeof *c->songs, cmp_song);
        read_ini(sub, c, first);
        if (c->n > first)
            rt_log("[music] %s: %s, %d song%s%s", mod_name, CAT_NAMES[ci], c->n - first, c->n - first == 1 ? "" : "s",
                   c->shuffle ? " (shuffle)" : "");
    }
    closedir(d);
}

/* a disc file that can be a music slot: S<k>.ADX -> k (1-8, used by stages k and k+8), a menu song -> 9.., else 0 */
int music_slot_for(const char* name) {
    if ((name[0] == 'S' || name[0] == 's') && name[1] >= '1' && name[1] <= '8' && ieq_name(name + 2, ".adx")) return name[1] - '0';
    for (int m = 0; m < MENUS; m++)
        if (ieq_name(name, MENU_FILES[m])) return 9 + m;
    return 0;
}
/* A stage of a mod can bring its own song (mod.ini song = <file beside it>): it belongs to that stage alone, not to the other
 * one that shares the disc's file, and comes before the player's list for the stage it stands in for. */
int mods_stage_file(int n, const char* key, char* out, size_t size);
int mods_course_now(void);                /* mods.c: a course of the Zero Gravity menu lies over track 1 */
uint64_t mods_course_song(int n, char* out, size_t size);
static const char* own_song(int stage, uint64_t* size) {
    if (stage == 1 && mods_course_now()) {
        static char path[600];
        const uint64_t n = mods_course_song(mods_course_now(), path, sizeof path);
        if (size) *size = n;
        return n ? path : NULL;
    }
    static struct { int known; char path[600]; uint64_t size; } own[STAGES];
    if (stage < 1 || stage > STAGES) return NULL;
    int i = stage - 1;
    if (!own[i].known) {
        struct stat st;
        own[i].known = 1;
        if (mods_stage_file(stage, "song", own[i].path, sizeof own[i].path) && stat(own[i].path, &st) == 0) own[i].size = (uint64_t)st.st_size;
    }
    if (size) *size = own[i].size;
    return own[i].size ? own[i].path : NULL;
}
/* the longest song of the courses that may come over track 1 later */
static uint64_t course_songs(void) {
    static uint64_t most;
    static int known;
    char path[600];
    for (int n = 1; !known && n <= 16; n++) {
        const uint64_t s = mods_course_song(n, path, sizeof path);
        if (s > most) most = s;
    }
    known = 1;
    return most;
}
int music_slot_used(int k) {
    if (disabled()) return 0;
    if (k == 1 && course_songs()) return 1;
    if (k >= 1 && k <= 8) return g_cat[k - 1].n || g_cat[k + 7].n || own_song(k, NULL) || own_song(k + 8, NULL);
    return k >= 9 && k < 9 + MENUS && g_cat[STAGES + k - 9].n;
}
uint64_t music_slot_max(int k) {
    uint64_t m = k == 1 ? course_songs() : 0;
    for (int h = 0; h < (k <= 8 ? 2 : 1); h++) {
        const Cat* c = k <= 8 ? &g_cat[k - 1 + 8 * h] : &g_cat[STAGES + k - 9];
        for (int i = 0; i < c->n; i++)
            if (c->songs[i].size > m) m = c->songs[i].size;
        uint64_t own = 0;
        if (k <= 8 && own_song(k + 8 * h, &own) && own > m) m = own;
    }
    return m;
}

static uint32_t rnd(void) {
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}

/* ---- the player's own choices (the Music pages): music.ini next to settings.ini ----
 *   [Metal City]
 *   shuffle = on
 *   original = rare           (the game's own song: off | rare | normal | often)
 *   play = original           (shuffle off: the one song played: original, or <pack>/<file>)
 *   My Music/song 1.ogg = often
 * They are read after the packs (so they win over a pack's music.ini) and written on every change. */
const char* platform_settings_path(void);
static int g_user_loaded;
static void user_path(char* out, size_t n) {
    const char* sp = platform_settings_path();
    const char* slash = strrchr(sp, '/');
    const char* bs = strrchr(sp, '\\');
    if (bs && (!slash || bs > slash)) slash = bs;
    snprintf(out, n, "%.*smusic.ini", slash ? (int)(slash - sp + 1) : 0, sp);
}
static void user_load(void) {
    if (g_user_loaded) return;
    g_user_loaded = 1;
    disabled();
    char p[512], line[700];
    user_path(p, sizeof p);
    FILE* f = fopen(p, "r");
    if (!f) return;
    Cat* c = NULL;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '[') {
            char* e = strchr(line, ']');
            if (e) *e = 0;
            int ci = cat_of(line + 1);
            c = ci >= 0 ? &g_cat[ci] : NULL;
            continue;
        }
        char* eq = strstr(line, " = ");
        if (!c || !eq) continue;
        *eq = 0;
        const char* v = eq + 3;
        if (!strcmp(line, "shuffle")) c->shuffle = weight_word(v) != 0;
        else if (!strcmp(line, "original")) c->orig_weight = weight_word(v);
        else if (!strcmp(line, "play")) {
            if (!strcmp(v, "original")) c->fixed = -1;
            for (int i = 0; i < c->n; i++)
                if (!strcmp(c->songs[i].key, v)) c->fixed = i;
        } else
            for (int i = 0; i < c->n; i++)
                if (!strcmp(c->songs[i].key, line)) c->songs[i].weight = weight_word(v);
    }
    fclose(f);
}
static const char* const WORDS[4] = {"off", "rare", "normal", "often"};
static void user_save(void) {
    char p[512];
    user_path(p, sizeof p);
    FILE* f = fopen(p, "w");
    if (!f) { rt_log("[music] cannot write %s", p); return; }
    fprintf(f, "# Your music choices (the Music page). Songs live in mods/<pack>/music/<stage or menu>/.\n");
    for (int s = 0; s < CATS; s++) {
        const Cat* c = &g_cat[s];
        const int stage = s < STAGES;
        if (!c->n && c->shuffle == stage && c->orig_weight == (stage ? 1 : 2)) continue;  /* nothing to remember */
        fprintf(f, "\n[%s]\nshuffle = %s\noriginal = %s\nplay = %s\n", CAT_NAMES[s], c->shuffle ? "on" : "off", WORDS[c->orig_weight & 3],
                c->fixed >= 0 && c->fixed < c->n ? c->songs[c->fixed].key : "original");
        for (int i = 0; i < c->n; i++) fprintf(f, "%s = %s\n", c->songs[i].key, WORDS[c->songs[i].weight & 3]);
    }
    fclose(f);
}

/* ---- for the Music page (menu.cpp); category 0-18 (0-15 the stages, then the menus), song 0..n-1 ---- */
int music_cat_count(void) { return CATS; }
int music_cat_is_menu(int c) { return c >= STAGES; }
const char* music_cat_name(int c) { return c >= 0 && c < CATS ? CAT_NAMES[c] : "?"; }
int music_songs(int c) { user_load(); return c >= 0 && c < CATS ? g_cat[c].n : 0; }
const char* music_song_title(int c, int i) { return g_cat[c].songs[i].title; }
const char* music_song_file(int c, int i) { return g_cat[c].songs[i].name; }
const char* music_song_pack(int c, int i) { return g_cat[c].songs[i].pack; }
int music_song_weight(int c, int i) { return g_cat[c].songs[i].weight; }
void music_set_song_weight(int c, int i, int w) { g_cat[c].songs[i].weight = w & 3; user_save(); }
int music_shuffle(int c) { return g_cat[c].shuffle; }
void music_set_shuffle(int c, int on) { g_cat[c].shuffle = !!on; user_save(); }
int music_original(int c) { return g_cat[c].orig_weight; }
void music_set_original(int c, int w) { g_cat[c].orig_weight = w & 3; user_save(); }
int music_fixed(int c) { return g_cat[c].fixed >= g_cat[c].n ? 0 : g_cat[c].fixed; }  /* shuffle off: the song played, -1 the original */
void music_set_fixed(int c, int i) { g_cat[c].fixed = i; user_save(); }
/* the chance, in percent, that song i (-1: the original) plays in a race. With shuffle on a song never plays twice
 * in a row, so over many races song i's share is w_i * (T - w_i) / sum_j w_j * (T - w_j) (T: all weights added). */
int music_chance(int c, int i) {
    const Cat* k = &g_cat[c];
    if (!k->shuffle) return music_fixed(c) == i ? 100 : 0;
    int tot = k->orig_weight, alive = k->orig_weight > 0;
    for (int j = 0; j < k->n; j++) { tot += k->songs[j].weight; alive += k->songs[j].weight > 0; }
    if (!tot) return i == -1 ? 100 : 0;  /* everything off: the original */
    int w = i < 0 ? k->orig_weight : k->songs[i].weight;
    if (alive < 2) return w ? 100 : 0;
    int sum = k->orig_weight * (tot - k->orig_weight);
    for (int j = 0; j < k->n; j++) sum += k->songs[j].weight * (tot - k->songs[j].weight);
    return (w * (tot - w) * 100 + sum / 2) / sum;
}

/* one pick for category `ci`: a song index, or -2 for the game's own song. `held`: player 1's d-pad bits (stages). */
static int pick_for(Cat* c, uint32_t held, const char** how) {
    int pick = -3;
    /* the highest of 0x80/0x40/0x20/0x10 picks the first to fourth song, 0x01 the original */
    uint32_t b = held & 0xF1u;
    if (b) {
        int bit = 31 - __builtin_clz(b);  /* 7..4 or 0 */
        if (bit >= 4) {
            int want = 7 - bit;
            if (want < c->n) { pick = want; *how = "chosen with the d-pad"; }
        } else { pick = -2; *how = "chosen (original)"; }
    }
    if (pick == -3 && !c->shuffle) {
        pick = c->fixed < 0 ? -2 : (c->fixed < c->n ? c->fixed : 0);
        *how = "shuffle off";
    }
    if (pick == -3) {
        uint32_t tot = 0;
        int alive = c->orig_weight ? 1 : 0;
        for (int i = 0; i < c->n; i++) alive += c->songs[i].weight > 0;
        for (int pass = 0; pass < 2 && pick == -3; pass++) {  /* pass 0 skips the last song, pass 1 allows it */
            tot = 0;
            for (int i = -1; i < c->n; i++) {
                int w = i < 0 ? c->orig_weight : c->songs[i].weight;
                int id = i < 0 ? -2 : i;
                if (pass == 0 && alive > 1 && id == c->last) w = 0;
                tot += (uint32_t)w;
            }
            if (!tot) continue;
            uint32_t r = rnd() % tot;
            for (int i = -1; i < c->n; i++) {
                int w = i < 0 ? c->orig_weight : c->songs[i].weight;
                int id = i < 0 ? -2 : i;
                if (pass == 0 && alive > 1 && id == c->last) w = 0;
                if (r < (uint32_t)w) { pick = id; break; }
                r -= (uint32_t)w;
            }
        }
        if (pick == -3) pick = -2;  /* everything set to Off: the game's own song */
        *how = "shuffle";
    }
    return pick;
}

/* which file to serve for slot k now: a song's path and size, or NULL for the slot's own file */
const char* music_pick(int k, uint64_t* size) {
    /* Online (in-game Online since v0.15.0, started after this game was): every player hears the game's own songs,
     * as the Music page says. The slots stay (the file table cannot change while the game runs) and serve the
     * original song. */
    int netplay_in_session(void);
    if (netplay_in_session()) {
        static int told;
        if (!told++) rt_log("[music] online session: the game's own songs play (custom music is off online)");
        return NULL;
    }
    static int seeded;
    if (!seeded) {
        seeded = 1;
        const char* seed = getenv("SR_MUSIC_SEED");  /* tests: the same picks every run */
        g_rng ^= seed ? (uint32_t)strtoul(seed, NULL, 0) : (uint32_t)platform_now_ns();
        if (!g_rng) g_rng = 1;
    }
    user_load();
    void zg_song_stage(int stage);               /* zg_song.c: another song begins; a converted stage's own is played there, in versions */
    zg_song_stage(0);
    uint32_t st = 0, held = 0;
    int ci;
    if (k <= 8) {
        st = mem_r32(g_rel_bss + STAGE_BSS_OFF);
        ci = (st == (uint32_t)k || st == (uint32_t)k + 8) ? (int)st - 1 : k - 1;  /* another mode using S<k>: stage k's list */
        held = mem_r32(PAD1_HELD);
        const char* own = own_song(ci + 1, size);
        if (own) {
            rt_log("[music] track %d: the stage's own song", ci + 1);
            zg_song_stage(ci + 1);
            return own;
        }
    } else
        ci = STAGES + k - 9;  /* a menu: the d-pad moves the cursor there, so it picks nothing */
    Cat* c = &g_cat[ci];
    if (!c->n) {
        rt_log("[music] %s: no songs added, original music", CAT_NAMES[ci]);
        return NULL;
    }
    const char* how = "";
    int pick;
    /* #60: inside one race the stage song starts again after the invincibility song or the final-lap jingle. Keep the
     * stage's pick then: picking again would make the no-repeat rule play the original. A new race (clock back to
     * 0, or a clock lower than at the pick) picks again. */
    static int race_ci = -1;
    static uint32_t race_clock;
    uint32_t clk = 0;
    if (k <= 8) {
        clk = (uint32_t)ld8(RACE_CLOCK + 2) << 16 | (uint32_t)ld8(RACE_CLOCK + 1) << 8 | ld8(RACE_CLOCK);
    }
    if (k <= 8 && ci == race_ci && clk != 0 && clk >= race_clock && c->last != -3) {
        pick = c->last;
        how = "same race, the stage's song again";
    } else
        pick = pick_for(c, held, &how);
    if (k <= 8) { race_ci = ci; race_clock = clk; }
    if (pick >= 0 && c->songs[pick].conv == 1) {  /* first time: convert it now (during the loading) */
        Song* s = &c->songs[pick];
        char dir[600];
        snprintf(dir, sizeof dir, "%s", s->path);
        char* sl = strrchr(dir, '/');
        if (sl) *sl = 0;
        make_dir(dir);
        struct stat sb;
        if (music_convert(s->src, s->path) && stat(s->path, &sb) == 0) {
            s->conv = 0;
            s->size = (uint64_t)sb.st_size;
            if (s->size > PENDING_SIZE) {
                rt_log("[music] %s is too long (over ~8 minutes); skipped", s->name);
                s->conv = -1;
            }
        } else
            s->conv = -1;
        if (s->conv < 0) {
            s->weight = 0;
            pick = -2;
            how = "the song could not be converted";
        }
    }
    c->last = pick;
    if (pick == -2) {
        rt_log("[music] %s: original song (%s; buttons %04x)", CAT_NAMES[ci], how, held & 0xFFFFu);
        return NULL;
    }
    rt_log("[music] %s: song %d of %d, %s (%s; buttons %04x)", CAT_NAMES[ci], pick + 1, c->n, c->songs[pick].name, how,
           held & 0xFFFFu);
    *size = c->songs[pick].size;
    return c->songs[pick].path;
}

/* SR_MUSIC_SIM=<category number 1-19>:<picks> (tests): log that many shuffle picks of a category and each song's
 * share, to compare with the chances the Music pages show. Called once the mods are scanned. */
void music_selftest(void) {
    const char* e = getenv("SR_MUSIC_SIM");
    if (!e || disabled()) return;
    int ci = atoi(e) - 1;
    const char* colon = strchr(e, ':');
    int n = colon ? atoi(colon + 1) : 10000;
    if (ci < 0 || ci >= CATS) return;
    user_load();
    Cat* c = &g_cat[ci];
    int* count = calloc((size_t)c->n + 1, sizeof *count);
    int repeats = 0, last = -3;
    for (int r = 0; r < n; r++) {
        const char* how;
        int pick = pick_for(c, 0, &how);
        c->last = pick;
        if (pick == last) repeats++;
        last = pick;
        count[pick == -2 ? 0 : pick + 1]++;
    }
    c->last = -1;
    rt_log("[music-sim] %s: %d picks, %d repeats of the same song", CAT_NAMES[ci], n, repeats);
    for (int i = -1; i < c->n; i++)
        rt_log("[music-sim]   %s: shown %d%%, picked %.1f%%", i < 0 ? "original" : c->songs[i].name, music_chance(ci, i),
               100.0 * count[i + 1] / (n ? n : 1));
    free(count);
}
