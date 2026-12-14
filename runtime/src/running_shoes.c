/* Running Shoes: the table of characters, where their files are found, and the one on/off switch
 * (running_shoes.h explains the folder). */
#include "running_shoes.h"
#include "game_addrs.h"
#include "online_boot.h"
#include "runtime.h"
#include "settings.h"
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* One row per character. The order is the order of their gears after the game's own (gear ids 41, 42, ...): keep
 * existing rows in place so online rooms and saves see the same gear ids. */
static const RsChar k_rs[] = {
    {0, "Sonic", "Sonic's Shoes", "Sonic doesn't need\nExtreme Gear to prove\nhe's the fastest thing\nalive. Sonic only.",
     RS_STYLE_RUN},
    {GAME_CHAR_SHADOW, "Shadow", "Shadow's Shoes", "Shadow's Air Shoes.\nAir jets power\nhis skating stride.", RS_STYLE_AIR},
};
_Static_assert(sizeof k_rs / sizeof k_rs[0] <= RS_MAX, "every row needs a card slot (RS_MAX, shoes_gear.c)");

int rs_count(void) { return (int)(sizeof k_rs / sizeof k_rs[0]); }
const RsChar* rs_row(int row) { return row >= 0 && row < rs_count() ? &k_rs[row] : NULL; }
int rs_row_of_character(int character) {
    for (int i = 0; i < rs_count(); ++i)
        if (k_rs[i].character == character) return i;
    return -1;
}

/* the names these files had in the game folder before running-shoes/ (v0.13 - v0.14.4 installs) */
static const struct { const char *folder, *file, *old; } k_old[] = {
    {"Sonic", "shoes.glb", "sonic-shoes-card.glb"},
    {"Sonic", "skate.rrskate", "sonic-shoes.rrskate"},
    {"Sonic", "drift.rrdrift", "sonic-drift.rrdrift"},
    {"Sonic", "entry.rrmot", "sonic-shoes-preview.rrmot"},
    {"Sonic", "entry.rrprofile", "sonic-shoes-preview.rrprofile"},
    {"Sonic", "boost-aura.glb", "sonic-shoes-boost-aura.glb"},
    {"Shadow", "shoes.glb", "shadow-air-shoes.glb"},
    {"Shadow", "shoes.rrjets", "shadow-air-shoes.rrjets"},
    {"Shadow", "skate.rrskate", "shadow-shoes.rrskate"},
};

static int is_file(const char* p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

int mods_count(void);
int mods_enabled(int);
const char* mods_base_dir(void);
const char* mods_folder(int);

const char* rs_path(int row, const char* file, char* buf, size_t n) {
    const RsChar* r = rs_row(row);
    if (!r || !file || !buf || !n) return NULL;
    for (int i = mods_count(); i-- > 0;) {
        if (!mods_enabled(i)) continue;
        int len = snprintf(buf, n, "%s/%s/running-shoes/%s/%s", mods_base_dir(), mods_folder(i), r->folder, file);
        if (len > 0 && (size_t)len < n && is_file(buf)) return buf;
        /* before running-shoes/: a mod's gear/<gear name>.glb was the card model */
        len = snprintf(buf, n, "%s/%s/gear/%s.glb", mods_base_dir(), mods_folder(i), r->gear_name);
        if (!strcmp(file, "shoes.glb") && len > 0 && (size_t)len < n && is_file(buf)) return buf;
    }
    int len = snprintf(buf, n, "running-shoes/%s/%s", r->folder, file);
    if (len > 0 && (size_t)len < n && is_file(buf)) return buf;
    for (size_t i = 0; i < sizeof k_old / sizeof k_old[0]; ++i)
        if (!strcmp(k_old[i].folder, r->folder) && !strcmp(k_old[i].file, file)) {
            len = snprintf(buf, n, "%s", k_old[i].old);
            if (len > 0 && (size_t)len < n && is_file(buf)) return buf;
        }
    return NULL;
}

FILE* rs_fopen(int row, const char* file) {
    char path[512];
    const char* p = rs_path(row, file, path, sizeof path);
    if (!p) return NULL;
    FILE* f = fopen(p, "rb");
    if (f) rt_log("[rshoes] %s: %s", rs_row(row)->gear_name, p);
    return f;
}

/* Decided once. Online rooms always have every Running Shoes gear (each machine must hold the same gears; online
 * version 21+ expects them), whatever this device's switch says. */
int rs_enabled(void) {
    static int decided = -1;
    if (decided < 0) {
        const char* net = getenv("SR_NET");
        int online = online_boot_requested() || (net && *net);
        decided = online || g_settings.running_shoes;
        rt_log("[rshoes] Running Shoes %s%s", decided ? "on" : "off", online && !g_settings.running_shoes ? " (online room)" : "");
    }
    return decided;
}
