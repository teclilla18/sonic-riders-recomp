/* The content baked into the program (tools/embed_content.py, configure.py): the Running Gear models and
 * animations, the added characters' own files, the added gears and the voices. A setup zip carries them as loose
 * files next to the game, and the game reads them from the folder it runs in. A game started from another folder,
 * or a folder that lost some of them, raced without them and said nothing (players with the newest version and no
 * Running Gear model or animations, 2026-12-25).
 *
 * At start-up every baked file that is not there is written into the game's folder; a file that is there is never
 * touched, so a player's own changed file stays theirs. Each item is still its own folder with its credit and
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
    int have = 0, put = 0, failed = 0;
    for (const SrContent* c = g_sr_content; c->path; c++) {
        struct stat st;
        if (stat(c->path, &st) == 0) { have++; continue; }
        const size_t n = (size_t)(c->end - c->data);
        char tmp[540];
        snprintf(tmp, sizeof tmp, "%s.part", c->path);
        make_folders(c->path);
        FILE* f = fopen(tmp, "wb");
        int ok = f != NULL;
        if (f) {
            ok = fwrite(c->data, 1, n, f) == n;
            ok = fclose(f) == 0 && ok;
            ok = ok && rename(tmp, c->path) == 0;
            if (!ok) remove(tmp);
        }
        if (!ok) {
            if (!failed++) rt_log("[content] %s could not be written here", c->path);
            continue;
        }
        put++;
    }
    if (put || failed)
        rt_log("[content] %d of the game's own content files were missing here and were put back from the program (%d already there%s)",
               put, have, failed ? ", some could not be written" : "");
    else if (have)
        rt_log("[content] all %d content files are in place", have);
#endif
}
