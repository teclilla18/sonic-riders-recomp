/* File mods: a virtual disc built at startup from the disc image and the mods folder.
 *
 *   <mods dir>/mods.ini             load order, one mod folder per line, top to bottom: a later mod
 *                                   wins when two replace the same file; "#" in front turns one off.
 *                                   Mod folders not listed yet are added at the end (on).
 *   <mods dir>/<Mod>/mod.ini        [mod] name, author, version, description (shown in the log);
 *                                   game = <disc id> (optional: a mod for another game is left out)
 *   <mods dir>/<Mod>/files/<path>   replaces the disc file <path> (any size), or adds a new one
 *
 * The disc's file system table (FST) is rebuilt: replaced and added files get offsets past the end of
 * the image (from MODS_BASE) and disc_read serves those ranges from the mod files. The game's own
 * DVD code then reads them like any other file. Paths compare without regard to case, as the game's
 * DVDConvertPathToEntrynum does; new files may only go into folders the disc already has.
 * main.dol (outside the FST) and _Main.rel cannot be replaced: their code is translated ahead of time.
 * Docs: docs/MODDING.md. */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "runtime.h"
#include "mods_kind.h"

#define MODS_BASE 0x60000000ull  /* past the 1.46 GB image; FST offsets are 32-bit */
#define MAX_MODS 64

/* a mod file on the virtual disc; music slots (S1-S8.ADX with music packs, music.c) change their file per race */
typedef struct {
    uint64_t off, size;  /* place and FST size (a music slot: its largest song) */
    char path[512];
    int logged;
    int slot;            /* music slot 1-8, 0 none */
    uint64_t cur_size;   /* size of the file served now */
    int base_disc;       /* music slot serving the slot's own file: 1 from the disc image at base_off, 0 from base_path */
    uint64_t base_off, base_size, last_ns;
    char base_path[512];
    int using_base;
} VFile;
static VFile* g_vf;
static size_t g_nvf, g_capvf;
static uint64_t g_vend = MODS_BASE;
static FILE* g_open;
static size_t g_open_i = (size_t)-1;
static size_t g_music_last = (size_t)-1;

void music_scan(const char* music_dir, const char* mod_name);
int music_slot_for(const char* name);
int music_slot_used(int k);
void music_make_folders(const char* mods_dir);
void music_selftest(void);
uint64_t music_slot_max(int k);
const char* music_pick(int k, uint64_t* size);
size_t disc_read(uint64_t offset, void* dst, size_t n);

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void wbe32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

static int ieq(const char* a, const char* b) {
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
    }
    return *a == *b;
}

/* ---- the replacement list: disc path (lower case, '/'-separated) -> host file ---- */
typedef struct { char disc[256]; char host[512]; uint64_t size; int mod; } Repl;
static Repl* g_repl;
static size_t g_nrepl, g_caprepl;

static void add_repl(const char* disc, const char* host, uint64_t size, int mod) {
    for (size_t i = 0; i < g_nrepl; i++)
        if (ieq(g_repl[i].disc, disc)) {  /* a later mod wins */
            snprintf(g_repl[i].host, sizeof g_repl[i].host, "%s", host);
            g_repl[i].size = size;
            g_repl[i].mod = mod;
            return;
        }
    if (g_nrepl == g_caprepl) {
        g_caprepl = g_caprepl * 2 + 64;
        g_repl = realloc(g_repl, g_caprepl * sizeof *g_repl);
        if (!g_repl) rt_fatal("out of memory (mods)");
    }
    Repl* r = &g_repl[g_nrepl++];
    snprintf(r->disc, sizeof r->disc, "%s", disc);
    snprintf(r->host, sizeof r->host, "%s", host);
    r->size = size;
    r->mod = mod;
}

/* does track n's stage file come from a mod? Then the track is another place, and what the picture options do for the
 * original (its custom sky, its own colours) must not be done to it (gx_render.c). */
int mods_stage_replaced(int n) {
    char name[8];
    int mods_course_now(void);
    if (n == 1 && mods_course_now()) return 1;
    snprintf(name, sizeof name, "%d", n);
    for (size_t i = 0; i < g_nrepl; i++)
        if (ieq(g_repl[i].disc, name)) return 1;
    return 0;
}

/* a file made by the runtime (char_slots.c), served as a disc file from the mods' virtual disc; host "disc:<name>"
 * makes the new name an alias of that disc file (same data, nothing copied) */
static void mods_add_generated(const char* disc, const char* host, uint64_t size) { add_repl(disc, host, size, -1); }

static void scan_files(const char* host_dir, const char* disc_dir, int mod) {
    DIR* d = opendir(host_dir);
    if (!d) return;
    struct dirent* e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char host[512], disc[256];
        snprintf(host, sizeof host, "%s/%s", host_dir, e->d_name);
        snprintf(disc, sizeof disc, "%s%s%s", disc_dir, *disc_dir ? "/" : "", e->d_name);
        struct stat st;
        if (stat(host, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) scan_files(host, disc, mod);
        else add_repl(disc, host, (uint64_t)st.st_size, mod);
    }
    closedir(d);
}

/* ---- the mods folder: mods.ini order, each mod's mod.ini and files ---- */
static char g_names[MAX_MODS][128], g_titles[MAX_MODS][128];
static int g_on[MAX_MODS], g_nmods;
static char g_base[256];

static void write_order(void) {
    char path[512];
    snprintf(path, sizeof path, "%s/mods.ini", g_base);
    FILE* w = fopen(path, "w");
    if (!w) return;
    fprintf(w, "# Sonic Riders mods, applied top to bottom: when two mods replace the same file, the\n"
               "# lower one wins. Put a # in front of a mod to turn it off. Changes apply on the next start.\n");
    for (int i = 0; i < g_nmods; i++) fprintf(w, "%s%s\n", g_on[i] ? "" : "# ", g_names[i]);
    fclose(w);
}

/* the settings menu's Mods page (overlay.c): the list as mods.ini has it; changes apply on restart */
int mods_count(void) { return g_nmods; }
const char* mods_folder(int i) { return i >= 0 && i < g_nmods ? g_names[i] : ""; }  /* mods_data.c */
const char* mods_base_dir(void) { return g_base; }
const char* mods_title(int i) { return i >= 0 && i < g_nmods ? (g_titles[i][0] ? g_titles[i] : g_names[i]) : ""; }
int mods_enabled(int i) { return i >= 0 && i < g_nmods && g_on[i]; }
void mods_set_enabled(int i, int on) {
    if (i < 0 || i >= g_nmods || g_on[i] == !!on) return;
    g_on[i] = !!on;
    write_order();
    rt_log("[mods] %s turned %s in the settings menu (applies on the next start)", g_names[i], on ? "on" : "off");
}

static void ini_value(const char* path, const char* key, char* out, size_t n) {
    out[0] = 0;
    FILE* f = fopen(path, "r");
    if (!f) return;
    char line[512];
    size_t kl = strlen(key);
    while (fgets(line, sizeof line, f)) {
        char* p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, key, kl) != 0) continue;
        p += kl;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '=') continue;
        p++;
        while (*p == ' ' || *p == '\t') p++;
        p[strcspn(p, "\r\n")] = 0;
        snprintf(out, n, "%s", p);
        break;
    }
    fclose(f);
}

/* What kind of mod a folder is, for the menus (user, 2026-12-12: Textures, Gear, Stages and Music apart instead of one
 * long list). Decided by what the folder holds, never by its name, so any mod sorts itself:
 *   1. mod.ini "type = textures | characters | gear | stages | music | other", if the author set one;
 *   2. otherwise each thing in it counts as one vote: a disc file in files/ (P + letter: a character + gear pack, or
 *      a character's animation set; *.DAT: a voice bank -> characters and gear; a name starting with a digit: stage
 *      data -> stages; *.ADX: music), gear/ and [gear.*] stats (characters and gear), music/ (music), textures/
 *      (textures). Most votes wins; a tie goes to stages, then characters and gear, music, textures. Nothing at all
 *      (only [memory] / [gecko] codes, unknown files): other. */
static int kind_vote_file(const char* n) {
    size_t l = strlen(n);
    if (l > 4 && ieq(n + l - 4, ".adx")) return MOD_KIND_MUSIC;
    if (l > 4 && ieq(n + l - 4, ".dat")) return MOD_KIND_GEAR;
    if ((n[0] == 'P' || n[0] == 'p') && n[1]) return MOD_KIND_GEAR;
    if (n[0] >= '0' && n[0] <= '9') return MOD_KIND_STAGES;
    return MOD_KIND_OTHER;
}
static int dir_exists(const char* p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}
static int kind_of(const char* base, const char* name) {
    char p[512], v[64];
    snprintf(p, sizeof p, "%s/%s/mod.ini", base, name);
    ini_value(p, "type", v, sizeof v);
    static const char* const kNames[MOD_KIND_COUNT] = {"textures", "gear", "stages", "music", "other"};
    for (int k = 0; k < MOD_KIND_COUNT; k++)
        if (v[0] && ieq(v, kNames[k])) return k;
    if (v[0] && (ieq(v, "characters") || ieq(v, "character"))) return MOD_KIND_GEAR;
    int votes[MOD_KIND_COUNT] = {0};
    snprintf(p, sizeof p, "%s/%s/files", base, name);
    DIR* d = opendir(p);
    if (d) {
        struct dirent* e;
        while ((e = readdir(d)))
            if (e->d_name[0] != '.') votes[kind_vote_file(e->d_name)]++;
        closedir(d);
    }
    snprintf(p, sizeof p, "%s/%s/gear", base, name);
    if (dir_exists(p)) votes[MOD_KIND_GEAR]++;
    snprintf(p, sizeof p, "%s/%s/music", base, name);
    if (dir_exists(p)) votes[MOD_KIND_MUSIC]++;
    snprintf(p, sizeof p, "%s/%s/textures", base, name);
    if (dir_exists(p)) votes[MOD_KIND_TEXTURES]++;
    snprintf(p, sizeof p, "%s/%s/mod.ini", base, name);
    FILE* f = fopen(p, "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            const char* s = line;
            while (*s == ' ' || *s == '\t') s++;
            if (*s == '[' && (s[1] == 'g' || s[1] == 'G') && !strncmp(s + 2, "ear.", 4)) {
                votes[MOD_KIND_GEAR]++;
                break;
            }
        }
        fclose(f);
    }
    static const int kTie[] = {MOD_KIND_STAGES, MOD_KIND_GEAR, MOD_KIND_MUSIC, MOD_KIND_TEXTURES};
    int best = MOD_KIND_OTHER, most = 0;
    for (int i = 0; i < 4; i++)
        if (votes[kTie[i]] > most) most = votes[best = kTie[i]];
    return best;
}
int mods_kind(int i) {
    static int cached[MAX_MODS], have[MAX_MODS];
    if (i < 0 || i >= g_nmods) return MOD_KIND_OTHER;
    if (!have[i]) {
        cached[i] = kind_of(g_base, g_names[i]);
        have[i] = 1;
    }
    return cached[i];
}

static int is_mod_dir(const char* base, const char* name) {
    char p[512];
    struct stat st;
    snprintf(p, sizeof p, "%s/%s/files", base, name);
    if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) return 1;
    snprintf(p, sizeof p, "%s/%s/gear/Sonic's Shoes.glb", base, name);
    if (stat(p, &st) == 0 && S_ISREG(st.st_mode)) return 1;
    snprintf(p, sizeof p, "%s/%s/running-shoes", base, name);  /* Running Shoes files (running_shoes.c) */
    if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) return 1;
    snprintf(p, sizeof p, "%s/%s/music", base, name);  /* a music pack (music.c) */
    if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) return 1;
    snprintf(p, sizeof p, "%s/%s/characters", base, name);  /* added characters (char_slots.c) */
    if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) return 1;
    snprintf(p, sizeof p, "%s/%s/mod.ini", base, name);
    return stat(p, &st) == 0;
}

/* time_trial.c: 1 when an enabled mod replaces or adds disc files (a files/ folder). */
int mods_replace_files(void) {
    struct stat st;
    char p[512];
    for (int i = 0; i < g_nmods; i++) {
        if (!g_on[i]) continue;
        snprintf(p, sizeof p, "%s/%s/files", g_base, g_names[i]);
        if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) return 1;
    }
    return 0;
}

static void read_order(const char* base) {
    char path[512];
    snprintf(path, sizeof path, "%s/mods.ini", base);
    FILE* f = fopen(path, "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f) && g_nmods < MAX_MODS) {
            line[strcspn(line, "\r\n")] = 0;
            char* p = line;
            while (*p == ' ' || *p == '\t') p++;
            int on = 1;
            if (*p == '#') {  /* "# Name": off, if Name is a mod folder (otherwise a comment) */
                on = 0;
                p++;
                while (*p == ' ' || *p == '\t') p++;
            }
            size_t l = strlen(p);
            while (l && (p[l - 1] == ' ' || p[l - 1] == '\t')) p[--l] = 0;
            if (!*p || !is_mod_dir(base, p)) continue;
            int dup = 0;
            for (int i = 0; i < g_nmods; i++) dup |= ieq(g_names[i], p);
            if (dup) continue;
            snprintf(g_names[g_nmods], sizeof g_names[0], "%s", p);
            g_on[g_nmods++] = on;
        }
        fclose(f);
    }
    /* folders not listed yet: appended, on, and written back so the list shows them. A Zero Gravity course is off: R in Track Select opens it, on it would take Metal City's place */
    int added = 0;
    DIR* d = opendir(base);
    if (d) {
        struct dirent* e;
        while ((e = readdir(d)) && g_nmods < MAX_MODS) {
            if (e->d_name[0] == '.' || !is_mod_dir(base, e->d_name)) continue;
            int known = 0;
            for (int i = 0; i < g_nmods; i++) known |= ieq(g_names[i], e->d_name);
            if (known) continue;
            snprintf(g_names[g_nmods], sizeof g_names[0], "%s", e->d_name);
            char ini[512], course[16];
            snprintf(ini, sizeof ini, "%s/%s/mod.ini", base, e->d_name);
            ini_value(ini, "zg_course", course, sizeof course);
            g_on[g_nmods++] = !course[0];
            added++;
        }
        closedir(d);
    }
    if (added || !f) write_order();
}

/* ---- the rebuilt FST ---- */
typedef struct { const char* name; int is_dir; uint32_t parent, next, off, size; } Node;

static Node* g_nodes;
static size_t g_nnodes, g_capnodes;
static size_t push_node(Node n) {
    if (g_nnodes == g_capnodes) {
        g_capnodes = g_capnodes * 2 + 2048;
        g_nodes = realloc(g_nodes, g_capnodes * sizeof *g_nodes);
        if (!g_nodes) rt_fatal("out of memory (mods)");
    }
    g_nodes[g_nnodes] = n;
    return g_nnodes++;
}

static uint64_t vfile(const Repl* r) {
    if (g_nvf == g_capvf) {
        g_capvf = g_capvf * 2 + 64;
        g_vf = realloc(g_vf, g_capvf * sizeof *g_vf);
        if (!g_vf) rt_fatal("out of memory (mods)");
    }
    VFile* v = &g_vf[g_nvf++];
    memset(v, 0, sizeof *v);
    v->off = g_vend;
    v->size = v->cur_size = r->size;
    snprintf(v->path, sizeof v->path, "%s", r->host);
    g_vend = (g_vend + r->size + 0x7FFF) & ~0x7FFFull;  /* 32 KB aligned, as disc files are */
    return v->off;
}

/* a song file with music packs (music_slot_for): a slot as large as its largest song; it serves the file music_pick() chooses, or its
 * own file (`rep` a mod's replacement, else the disc's at disc_off) */
static uint32_t g_music_slots;
static uint64_t music_vfile(int k, const char* name, const Repl* rep, uint32_t disc_off, uint32_t disc_size) {
    Repl tmp = {{0}, {0}, 0, 0};
    uint64_t own = rep ? rep->size : disc_size, big = music_slot_max(k);
    tmp.size = big > own ? big : own;
    uint64_t off = vfile(&tmp);
    VFile* v = &g_vf[g_nvf - 1];
    v->slot = k;
    v->using_base = 1;
    v->base_size = v->cur_size = own;
    v->base_disc = !rep;
    v->base_off = disc_off;
    if (rep) {
        snprintf(v->base_path, sizeof v->base_path, "%s", rep->host);
        snprintf(v->path, sizeof v->path, "%s", rep->host);
    } else
        snprintf(v->path, sizeof v->path, "%s on the disc", name);
    g_music_slots++;
    return off;
}

/* copy the directory `dir` (FST index) of the original table into g_nodes, applying replacements; new
 * files whose folder is `prefix` go in at its end */
static uint32_t g_replaced, g_added;
static void copy_dir(const uint8_t* fst, const char* names, uint32_t first, uint32_t stop, const char* prefix,
                     size_t parent, int* used) {
    uint32_t i = first;
    while (i < stop) {
        const uint8_t* e = fst + i * 12;
        const char* nm = names + (be32(e) & 0xFFFFFF);
        char path[256];
        snprintf(path, sizeof path, "%s%s%s", prefix, *prefix ? "/" : "", nm);
        if (e[0]) {
            size_t me = push_node((Node){nm, 1, (uint32_t)parent, 0, 0, 0});
            copy_dir(fst, names, i + 1, be32(e + 8), path, me, used);
            g_nodes[me].next = (uint32_t)g_nnodes;
            i = be32(e + 8);
            continue;
        }
        Node n = {nm, 0, 0, 0, be32(e + 4), be32(e + 8)};
        int slot = music_slot_for(nm);
        if (slot && !music_slot_used(slot)) slot = 0;
        const Repl* slot_rep = NULL;
        for (size_t r = 0; r < g_nrepl; r++) {
            if (used[r] || !ieq(g_repl[r].disc, path)) continue;
            used[r] = 1;
            if (ieq(nm, "_Main.rel")) {
                rt_log("[mods] %s: _Main.rel cannot be replaced (its code is translated ahead of time); skipped",
                       (g_repl[r].mod >= 0 ? g_names[g_repl[r].mod] : "characters"));
                break;
            }
            if (slot) {
                slot_rep = &g_repl[r];
                g_replaced++;
                break;
            }
            n.off = (uint32_t)vfile(&g_repl[r]);
            n.size = (uint32_t)g_repl[r].size;
            g_replaced++;
            break;
        }
        if (slot) {
            uint64_t vo = music_vfile(slot, nm, slot_rep, be32(e + 4), be32(e + 8));
            n.off = (uint32_t)vo;
            n.size = (uint32_t)g_vf[g_nvf - 1].size;
        }
        push_node(n);
        i++;
    }
    /* files the mods add to this folder */
    size_t pl = strlen(prefix);
    for (size_t r = 0; r < g_nrepl; r++) {
        if (used[r]) continue;
        const char* d = g_repl[r].disc;
        const char* slash = strrchr(d, '/');
        size_t dl = slash ? (size_t)(slash - d) : 0;
        if (dl != pl) continue;
        char dir[256];
        snprintf(dir, sizeof dir, "%.*s", (int)dl, d);
        if (!ieq(dir, prefix)) continue;
        used[r] = 1;
        Node n = {slash ? slash + 1 : d, 0, 0, 0, 0, (uint32_t)g_repl[r].size};
        uint32_t aoff, asize;
        if (!strncmp(g_repl[r].host, "disc:", 5)) {  /* an alias: another name for a file of the disc */
            if (!disc_find(g_repl[r].host + 5, &aoff, &asize)) continue;
            n.off = aoff;
            n.size = asize;
            push_node(n);
            g_added++;
            continue;
        }
        n.off = (uint32_t)vfile(&g_repl[r]);
        push_node(n);
        g_added++;
    }
}

/* ---- Converted courses of Zero Gravity (mod.ini zg_course = 1-16, enabled or not): zg_menu.c lays one over Metal City's
 * files while the game runs, by changing where the disc's file table says those files are. */
enum { COURSES = 16, COURSE_FILES = 5 };
static const char* const k_course_file[COURSE_FILES] = {"1", "1M", "1V", "1TE", "1TJ"};
static int g_course[COURSES], g_course_now;          /* the mod + 1 of each course; the one in use, 0 = none */
static void courses_find(void) {
    for (int m = 0; m < g_nmods; m++) {
        char p[512], v[16];
        snprintf(p, sizeof p, "%s/%s/mod.ini", g_base, g_names[m]);
        ini_value(p, "zg_course", v, sizeof v);
        const int n = atoi(v);
        if (n >= 1 && n <= COURSES) g_course[n - 1] = m + 1;
    }
}
int mods_course(int n) { return n >= 1 && n <= COURSES ? g_course[n - 1] - 1 : -1; }
int mods_course_now(void) { return g_course_now; }
/* course n's own song: its size (0 = none) and path */
uint64_t mods_course_song(int n, char* out, size_t size) {
    char p[512], file[200];
    struct stat st;
    if (mods_course(n) < 0) return 0;
    snprintf(p, sizeof p, "%s/%s/mod.ini", g_base, g_names[mods_course(n)]);
    ini_value(p, "song", file, sizeof file);
    if (!*file || strstr(file, "..") || strpbrk(file, ":/\\")) return 0;
    snprintf(out, size, "%s/%s/%s", g_base, g_names[mods_course(n)], file);
    return stat(out, &st) == 0 ? (uint64_t)st.st_size : 0;
}
int mods_find(const char* folder) {
    for (int m = 0; m < g_nmods; m++) if (ieq(g_names[m], folder)) return m;
    return -1;
}
void mods_course_use(int n) {
    static uint32_t own[COURSE_FILES][2], place[COURSES][COURSE_FILES][2];
    static uint32_t entry[COURSE_FILES];
    if (n == g_course_now || (n && mods_course(n) < 0)) return;
    const uint32_t fst = ld32(0x80000038u);
    if (fst < 0x80000000u || fst >= 0x81800000u) return;
    const uint32_t count = ld32(fst + 8u), names = fst + 12u * count;
    if (count > 20000u) return;
    if (!entry[0])
        for (uint32_t i = 1; i < count; i++) {
            const uint32_t e = fst + 12u * i, w = ld32(e);
            if (w >> 24) continue;                   /* a folder */
            char name[8];
            for (uint32_t k = 0; k < 8; k++) name[k] = (char)ld8(names + (w & 0xFFFFFFu) + k);
            name[7] = 0;
            for (int f = 0; f < COURSE_FILES; f++)
                if (ieq(name, k_course_file[f])) { entry[f] = e; own[f][0] = ld32(e + 4u); own[f][1] = ld32(e + 8u); }
        }
    for (int f = 0; f < COURSE_FILES; f++) {
        if (!entry[f]) continue;
        const uint32_t* to = own[f];
        if (n) {
            uint32_t* q = place[n - 1][f];
            if (!q[1]) {
                Repl r = {{0}, {0}, 0, mods_course(n)};
                struct stat st;
                snprintf(r.host, sizeof r.host, "%s/%s/files/%s", g_base, g_names[r.mod], k_course_file[f]);
                if (stat(r.host, &st) == 0) { r.size = (uint64_t)st.st_size; q[0] = (uint32_t)vfile(&r); q[1] = (uint32_t)r.size; }
            }
            if (q[1]) to = q;
        }
        st32(entry[f] + 4u, to[0]);
        st32(entry[f] + 8u, to[1]);
    }
    g_course_now = n;
    rt_log("[mods] track 1 is now %s", n ? g_names[mods_course(n)] : "its own again");
}

/* a value from the mod.ini of the mod that brings track n's stage file (0 = no such mod, or not in it) */
int mods_stage_text(int n, const char* key, char* out, size_t size) {
    char name[8], p[600];
    *out = 0;
    if (n == 1 && g_course_now) {
        snprintf(p, sizeof p, "%s/%s/mod.ini", g_base, g_names[mods_course(g_course_now)]);
        ini_value(p, key, out, size);
        return *out != 0;
    }
    snprintf(name, sizeof name, "%d", n);
    for (size_t i = 0; i < g_nrepl; i++)
        if (ieq(g_repl[i].disc, name) && g_repl[i].mod >= 0) {
            snprintf(p, sizeof p, "%s/%s/mod.ini", g_base, g_names[g_repl[i].mod]);
            ini_value(p, key, out, size);
            return *out != 0;
        }
    return 0;
}

/* the same for a file beside that mod.ini: its path */
int mods_stage_file(int n, const char* key, char* out, size_t size) {
    char name[8], file[200];
    *out = 0;
    snprintf(name, sizeof name, "%d", n);
    if (!mods_stage_text(n, key, file, sizeof file) || strstr(file, "..") || strpbrk(file, ":/\\")) return 0;
    if (n == 1 && g_course_now) { snprintf(out, size, "%s/%s/%s", g_base, g_names[mods_course(g_course_now)], file); return 1; }
    for (size_t i = 0; i < g_nrepl; i++)
        if (ieq(g_repl[i].disc, name) && g_repl[i].mod >= 0) {
            snprintf(out, size, "%s/%s/%s", g_base, g_names[g_repl[i].mod], file);
            return 1;
        }
    return 0;
}

/* called by disc_open with the disc's FST: replaces it with the modded one when mods are active */
void mods_build_fst(uint8_t** fst_io, uint32_t* size_io) {
    const char* base = platform_mods_dir();
    struct stat st;
    if (base) music_make_folders(base);
    if (!base) return;
    snprintf(g_base, sizeof g_base, "%s", base);
    /* no mods folder: no mods, but added characters beside the game still get their files (char_slots.c) */
    if (stat(base, &st) == 0 && S_ISDIR(st.st_mode)) read_order(base);
    for (int m = 0; m < g_nmods; m++) {
        char p[512], name[128], author[128], version[64], game[16];
        snprintf(p, sizeof p, "%s/%s/mod.ini", base, g_names[m]);
        ini_value(p, "name", name, sizeof name);
        ini_value(p, "author", author, sizeof author);
        ini_value(p, "version", version, sizeof version);
        ini_value(p, "game", game, sizeof game);
        snprintf(g_titles[m], sizeof g_titles[m], "%s", name);
        /* game = <6-character disc id>: a mod made for another game (e.g. one sharing this runtime) is left out */
        if (g_on[m] && *game && strncmp(game, (const char*)disc_header(), 6) != 0) {
            rt_log("[mods] %s is made for %s, not %.6s: left out", g_names[m], game, (const char*)disc_header());
            g_on[m] = 0;
        }
        size_t before = g_nrepl;
        if (g_on[m]) {
            snprintf(p, sizeof p, "%s/%s/files", base, g_names[m]);
            scan_files(p, "", m);
            snprintf(p, sizeof p, "%s/%s/music", base, g_names[m]);
            music_scan(p, g_names[m]);
        }
        rt_log("[mods] %s %s: \"%s\"%s%s%s%s, %zu files", g_on[m] ? "on " : "off", g_names[m], *name ? name : g_names[m],
               *version ? " v" : "", version, *author ? " by " : "", author, g_nrepl - before);
    }
    courses_find();
    {   /* added characters (char_slots.c): their composed racer packs become added disc files */
        void char_slots_files(void (*add)(const char* disc, const char* host, uint64_t size));
        char_slots_files(mods_add_generated);
    }
    int music = 0;
    for (int k = 1; k <= 12; k++) music |= music_slot_used(k);
    music_selftest();
    if (!g_nrepl && !music) return;
    const uint8_t* fst = *fst_io;
    uint32_t n = be32(fst + 8);
    const char* names = (const char*)fst + n * 12;
    int* used = calloc(g_nrepl, sizeof *used);
    push_node((Node){"", 1, 0, 0, 0, 0});
    copy_dir(fst, names, 1, n, "", 0, used);
    g_nodes[0].next = (uint32_t)g_nnodes;
    for (size_t r = 0; r < g_nrepl; r++)
        if (!used[r]) rt_log("[mods] %s: %s not added (its folder is not on the disc)", (g_repl[r].mod >= 0 ? g_names[g_repl[r].mod] : "characters"), g_repl[r].disc);
    free(used);
    /* encode: entries, then the name table */
    size_t names_len = 0;
    for (size_t i = 1; i < g_nnodes; i++) names_len += strlen(g_nodes[i].name) + 1;
    uint32_t size = (uint32_t)(g_nnodes * 12 + names_len);
    uint8_t* out = calloc(1, size + 32);
    size_t np = 0;
    char* nt = (char*)out + g_nnodes * 12;
    for (size_t i = 0; i < g_nnodes; i++) {
        uint8_t* e = out + i * 12;
        const Node* nd = &g_nodes[i];
        uint32_t name_off = 0;
        if (i) {
            name_off = (uint32_t)np;
            size_t l = strlen(nd->name) + 1;
            memcpy(nt + np, nd->name, l);
            np += l;
        }
        wbe32(e, (nd->is_dir ? 0x01000000u : 0) | name_off);
        wbe32(e + 4, nd->is_dir ? nd->parent : nd->off);
        wbe32(e + 8, nd->is_dir ? nd->next : nd->size);
    }
    *fst_io = out;
    *size_io = size;
    rt_log("[mods] virtual disc: %u files replaced, %u added, %u music slots (%llu MB from mods)", g_replaced, g_added,
           g_music_slots, (unsigned long long)((g_vend - MODS_BASE) >> 20));
}

uint64_t mods_base(void) { return g_nvf ? MODS_BASE : ~0ull; }

/* disc reads at or past MODS_BASE: from the mod files (zeros between and past them) */
size_t mods_read(uint64_t off, void* dst, size_t n) {
    uint8_t* out = dst;
    memset(out, 0, n);
    for (size_t i = 0; i < g_nvf; i++) {
        VFile* v = &g_vf[i];
        if (off + n <= v->off || off >= v->off + v->size) continue;
        uint64_t from = off > v->off ? off - v->off : 0;
        uint64_t to = off + n < v->off + v->size ? off + n - v->off : v->size;
        if (v->slot) {
            /* the game starts a stage song (its first sector, after another song or a pause): pick the file. A loop
             * back to the start while it streams (reads less than 2 s apart) keeps the song. */
            uint64_t now = platform_now_ns();
            if (from == 0 && (g_music_last != i || now - v->last_ns > 2000000000ull)) {
                uint64_t sz = 0;
                const char* p = music_pick(v->slot, &sz);
                if (p) {
                    snprintf(v->path, sizeof v->path, "%s", p);
                    v->cur_size = sz;
                    v->using_base = 0;
                } else {
                    v->using_base = 1;
                    v->cur_size = v->base_size;
                    if (!v->base_disc) snprintf(v->path, sizeof v->path, "%s", v->base_path);
                }
                if (g_open_i == i) {
                    if (g_open) fclose(g_open);
                    g_open = NULL;
                    g_open_i = (size_t)-1;
                }
            }
            g_music_last = i;
            v->last_ns = now;
            if (from >= v->cur_size) continue;  /* past the song: zeros */
            if (to > v->cur_size) to = v->cur_size;
            if (v->using_base && v->base_disc) {
                disc_read(v->base_off + from, out + (v->off + from - off), (size_t)(to - from));
                continue;
            }
        }
        if (!g_vf[i].logged) {  /* the first read of each mod file goes to the log (a mod's files really used?) */
            g_vf[i].logged = 1;
            rt_log("[mods] the game reads %s", v->path);
        }
        if (g_open_i != i) {
            if (g_open) fclose(g_open);
            g_open = fopen(v->path, "rb");
            g_open_i = i;
            if (!g_open) rt_log("[mods] cannot open %s", v->path);
        }
        if (!g_open) continue;
#ifdef _WIN32
        _fseeki64(g_open, (long long)from, SEEK_SET);
#else
        fseeko(g_open, (off_t)from, SEEK_SET);
#endif
        size_t got = fread(out + (v->off + from - off), 1, (size_t)(to - from), g_open);
        (void)got;
    }
    return n;
}
