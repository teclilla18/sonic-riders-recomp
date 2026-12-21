/* Added characters, game-thread side (route B, docs/notes/custom-characters.md). For a racer that is an added
 * character, rr_anim.c hides the game's model (its pose collapses to a point) and sends this racer's transform,
 * the game's current animation id and the time in it to the render thread (gx_custom_racer.h), which draws the
 * character's own model with the clip that motion-map.ini assigns. Render only: game memory is never written.
 *
 * Until the roster entries exist, a test switch picks the racer: SR_CUSTOM_RACER=<racer>:<Character>[:<Gear>]
 * (e.g. 0:Silver:Psychic Wave) uses characters/<Character>/ and gear/<Gear>/ beside the game or in a mod. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "game_addrs.h"
#include "gx.h"
#include "runtime.h"
#include "voice_bank.h"

#define STEP_COUNTER 0x8021BB64u

int mods_count(void);
int mods_enabled(int);
const char* mods_base_dir(void);
const char* mods_folder(int);
void gx_custom_racer_set(unsigned racer, const char* character, const char* gear);

/* kind/<name>/ from the last enabled mod that has it, else beside the game */
int custom_racer_dir(const char* kind, const char* name, char* out, size_t n) {
    struct stat st;
    const char* root = getenv("SR_CUSTOM_ROOT");  /* tests: a content folder somewhere else */
    if (root) {
        snprintf(out, n, "%s/%s/%s", root, kind, name);
        if (stat(out, &st) == 0 && (st.st_mode & S_IFDIR)) return 1;
    }
    for (int i = mods_count(); i-- > 0;) {
        if (!mods_enabled(i)) continue;
        snprintf(out, n, "%s/%s/%s/%s", mods_base_dir(), mods_folder(i), kind, name);
        if (stat(out, &st) == 0 && (st.st_mode & S_IFDIR)) return 1;
    }
    snprintf(out, n, "%s/%s", kind, name);
    return stat(out, &st) == 0 && (st.st_mode & S_IFDIR);
}

static int g_test = -2;  /* -2 not read yet, -1 none, else the racer */

int custom_racer_on(int racer) {
    if (g_test == -2) {
        g_test = -1;
        const char* e = getenv("SR_CUSTOM_RACER");
        char ch[32] = "", gear[32] = "";
        int r;
        if (e && sscanf(e, "%d:%31[^:]:%31[^\n]", &r, ch, gear) >= 2 && r >= 0 && r < 8) {
            g_test = r;
            gx_custom_racer_set((unsigned)r, ch, gear);
            voice_bank_set_racer(r, ch);
            rt_log("[custom] test: racer %d is drawn as %s%s%s", r, ch, gear[0] ? " on " : "", gear);
        }
    }
    return racer >= 0 && racer == g_test;
}

/* rr_anim.c, once per draw of an added character: board = the game's board base (node 1), ground = the racer's base,
 * both model-to-view (3x4 rows) */
void custom_racer_send(int ri, uint32_t racer, const float* board, const float* ground) {
    static uint32_t last_anim[8], start[8];
    uint32_t anim = ld32(racer + 0x764u), step = ld32(STEP_COUNTER);
    if (ri < 0 || ri >= 8) return;
    if (anim != last_anim[ri] || step < start[ri]) { last_anim[ri] = anim; start[ri] = step; }
    gx_custom_racer(board, ground, (unsigned)ri, (int)anim, (float)(step - start[ri]) / 60.0f);
}
