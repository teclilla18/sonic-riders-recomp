/* The content baked into the program (tools/embed_content.py, configure.py): the Running Gear models and
 * animations, the added characters' own files, the added gears and the voices. A setup zip carries them as loose
 * files next to the game, and the game reads them from the folder it runs in. A game started from another folder,
 * or a folder that lost some of them, raced without them and said nothing (players with the newest version and no
 * Running Gear model or animations, 2026-12-25).
 *
 * At start-up every baked file that is not there is written into the game's folder. A file that is there is replaced
 * only when it is exactly an older version of ours (size and CRC-32 in config/content_history.txt): whoever updates
 * just the program would otherwise race with new and old files mixed. Anything else is the player's own and stays.
 * Each item is still its own folder with its credit and
 * origin files. A build made from a tree without such files (the repository alone) holds none: nothing happens.
 * SR_NO_RESTORE=1: leave the folder as it is. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define SR_MKDIR(p) _mkdir(p)
#else
#define SR_MKDIR(p) mkdir(p, 0777)
#endif
#include "runtime.h"

#ifdef SR_EMBED_CONTENT
typedef struct { const char* path; const unsigned char *data, *end; } SrContent;
extern const SrContent g_sr_content[];
typedef struct { int file; unsigned size, crc; } SrContentOld;     /* an older version of g_sr_content[file] */
extern const SrContentOld g_sr_content_old[];

static unsigned crc32_file(const char* path) {
    static unsigned table[256];
    if (!table[1])
        for (unsigned i = 0; i < 256; i++) {
            unsigned c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    unsigned char buf[4096];
    unsigned c = 0xFFFFFFFFu;
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        for (size_t i = 0; i < n; i++) c = table[(c ^ buf[i]) & 255] ^ (c >> 8);
    fclose(f);
    return ~c;
}

/* the size decides first, so a folder that is up to date is hardly read at all */
static int older_version(int file, const char* path, unsigned long long size) {
    unsigned crc = 0;
    int read = 0;
    for (const SrContentOld* o = g_sr_content_old; o->file >= 0; o++) {
        if (o->file != file || o->size != size) continue;
        if (!read++) crc = crc32_file(path);
        if (o->crc == crc) return 1;
    }
    return 0;
}

static void make_folders(const char* path) {
    char dir[512];
    snprintf(dir, sizeof dir, "%s", path);
    for (char* p = dir + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        SR_MKDIR(dir);
        *p = '/';
    }
}
#endif

void content_restore(void) {
#ifdef SR_EMBED_CONTENT
    if (getenv("SR_NO_RESTORE")) return;
    int have = 0, put = 0, newer = 0, failed = 0;
    for (const SrContent* c = g_sr_content; c->path; c++) {
        struct stat st;
        const int there = stat(c->path, &st) == 0;
        if (there && !older_version((int)(c - g_sr_content), c->path, (unsigned long long)st.st_size)) { have++; continue; }
        const size_t n = (size_t)(c->end - c->data);
        char tmp[540];
        snprintf(tmp, sizeof tmp, "%s.part", c->path);
        make_folders(c->path);
        FILE* f = fopen(tmp, "wb");
        int ok = f != NULL;
        if (f) {
            ok = fwrite(c->data, 1, n, f) == n;
            ok = fclose(f) == 0 && ok;
            if (ok && there) remove(c->path);       /* rename does not replace a file on Windows and the Switch */
            ok = ok && rename(tmp, c->path) == 0;
            if (!ok) remove(tmp);
        }
        if (!ok) {
            if (!failed++) rt_log("[content] %s could not be written here", c->path);
            continue;
        }
        if (there) newer++; else put++;
    }
    if (newer) rt_log("[content] %d content files of an older version were replaced with this version's", newer);
    if (put || failed)
        rt_log("[content] %d of the game's own content files were missing here and were put back from the program (%d already there%s)",
               put, have, failed ? ", some could not be written" : "");
    else if (have && !newer)
        rt_log("[content] all %d content files are in place", have);
#endif
}
