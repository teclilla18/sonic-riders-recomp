/* The music of a stage converted from Zero Gravity, as that game plays it for one player: not one song but versions of it
 * (mod.ini song_set = B01: files mods/Zero Gravity Music/stages/B01<letter>.adx; tools/zg_build_track.py --menu-music).
 *
 *   x  the beginning, once; then b.   b, c, ...  the race, each over and over.   a  while a gravity move is held.
 * Holding one (the turn, or a dive gathering itself) stops the race's version at once and a goes on from where it was the last
 * time; letting go starts the race's NEXT version from its beginning (c after b, b after the last). [read from Zero Gravity's
 * music task, 2026-12-27: it compares its player's gravity phase, 1 = held, 3 = let go]
 *
 * Decoded here (CRI ADX, 4 bits a sample) and mixed over the game's sound, whose own song is silent meanwhile (gravity.c
 * gravity_music). With more players the game plays the whole song (mod.ini song), as Zero Gravity does. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime.h"

int mods_stage_text(int n, const char* key, char* out, size_t size);
const char* mods_base_dir(void);

enum { PARTS = 8, BLOCK = 32 };
typedef struct {
    uint8_t* d;
    uint32_t size, data, frames, from, to;           /* frames of 32 samples; the loop in samples (to = 0: none) */
    int ch, c1, c2;
    float step;                                      /* its samples for one of ours */
    uint32_t frame, at;                              /* the frame in buf, the sample in it */
    int hist[2][2], back[2][2], kept;                /* back: the decoder's memory at the loop's first frame */
    int16_t buf[2][BLOCK], last[2];
    float part;
    int over;
} Part;
typedef struct { Part p[PARTS]; char letter[PARTS + 1]; int n; } Song;
static Song* volatile g_song_now;                    /* what the mixer plays from */
static Song* g_old;                                  /* the one before: the mixer may still be in it */
static volatile int g_hold, g_next, g_keep, g_begin;
static int g_race;                                   /* the race's version, mixer side: a number in p */
static float g_up, g_up_a;

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static int part_open(Part* s, const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    s->d = size > 64 && size < (32L << 20) ? malloc((size_t)size) : NULL;
    const int ok = s->d && fread(s->d, 1, (size_t)size, f) == (size_t)size && s->d[0] == 0x80 && s->d[4] == 3 && s->d[5] == 18 &&
                   (s->d[7] == 1 || s->d[7] == 2) && !s->d[0x13];
    fclose(f);
    if (!ok) { free(s->d); s->d = NULL; return 0; }
    s->size = (uint32_t)size;
    s->data = ((uint32_t)s->d[2] << 8 | s->d[3]) + 4u;
    s->ch = s->d[7];
    const uint32_t rate = be32(s->d + 8), total = be32(s->d + 12), cut = (uint32_t)s->d[16] << 8 | s->d[17];
    if (rate < 8000u || rate > 96000u || s->data >= s->size) { free(s->d); s->d = NULL; return 0; }
    s->frames = total / BLOCK;
    if (s->frames > (s->size - s->data) / (18u * (uint32_t)s->ch)) s->frames = (s->size - s->data) / (18u * (uint32_t)s->ch);
    if (s->data > 0x30u && be32(s->d + 0x18) == 1u) { s->from = be32(s->d + 0x1C); s->to = be32(s->d + 0x24); }
    if (s->to > s->frames * BLOCK) s->to = s->frames * BLOCK;
    if (s->from >= s->to) s->to = 0;
    const double a = sqrt(2.0) - cos(6.283185307179586 * cut / rate), b = sqrt(2.0) - 1.0, c = (a - sqrt((a + b) * (a - b))) / b;
    s->c1 = (int)(c * 2.0 * 4096.0);
    s->c2 = (int)(-(c * c) * 4096.0);
    s->step = (float)rate / 32000.0f;
    return s->frames > 0;
}
static void part_frame(Part* s) {                    /* decodes s->frame into buf */
    if (s->to && s->frame == s->from / BLOCK && !s->kept) { memcpy(s->back, s->hist, sizeof s->back); s->kept = 1; }
    const uint8_t* p = s->d + s->data + (size_t)s->frame * 18u * (uint32_t)s->ch;
    for (int k = 0; k < s->ch; k++, p += 18) {
        const int scale = (((int)p[0] << 8 | p[1]) & 0x1FFF) + 1;
        int h1 = s->hist[k][0], h2 = s->hist[k][1];
        for (int i = 0; i < BLOCK; i++) {
            int n = i & 1 ? p[2 + i / 2] & 15 : p[2 + i / 2] >> 4;
            if (n >= 8) n -= 16;
            int v = n * scale + ((s->c1 * h1 + s->c2 * h2) >> 12);
            v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
            s->buf[k][i] = (int16_t)v;
            h2 = h1; h1 = v;
        }
        s->hist[k][0] = h1; s->hist[k][1] = h2;
    }
}
static void part_start(Part* s) {
    s->frame = s->at = 0; s->part = 0; s->over = 0;
    memset(s->hist, 0, sizeof s->hist);
    memset(s->last, 0, sizeof s->last);
    if (s->d) part_frame(s);
}
static void part_sample(Part* s, float* o) {         /* one of our samples, both sides */
    if (!s->d || s->over) { o[0] = o[1] = 0; return; }
    for (int k = 0; k < 2; k++) {
        const int c = k < s->ch ? k : 0;
        o[k] = (float)s->last[c] + ((float)s->buf[c][s->at] - (float)s->last[c]) * s->part;
    }
    s->part += s->step;
    while (s->part >= 1.0f && !s->over) {
        s->part -= 1.0f;
        for (int k = 0; k < s->ch; k++) s->last[k] = s->buf[k][s->at];
        s->at++;
        if (s->to && s->frame * BLOCK + s->at >= s->to) {
            s->frame = s->from / BLOCK;
            memcpy(s->hist, s->back, sizeof s->hist);
            part_frame(s);
            s->at = s->from % BLOCK;
        } else if (s->at == BLOCK) {
            s->at = 0;
            if (++s->frame >= s->frames) s->over = 1;
            else part_frame(s);
        }
    }
}
static int find(const Song* s, char letter) { const char* at = strchr(s->letter, letter); return at && letter ? (int)(at - s->letter) : -1; }

/* extra_stages.c, when another stage is there: its versions, or none */
void zg_song_stage(int stage) {
    static const char k_letter[] = "xabcdef";
    char set[16], path[1024];
    Song* s = NULL;
    if (stage > 0 && mods_stage_text(stage, "song_set", set, sizeof set) && !strpbrk(set, "./\\:") && (s = calloc(1, sizeof *s)) != NULL) {
        for (int i = 0; k_letter[i] && s->n < PARTS; i++) {
            snprintf(path, sizeof path, "%s/Zero Gravity Music/stages/%s%c.adx", mods_base_dir(), set, k_letter[i]);
            if (part_open(&s->p[s->n], path)) { part_start(&s->p[s->n]); s->letter[s->n++] = k_letter[i]; }
        }
        if (find(s, 'a') < 0 || find(s, 'b') < 0) {
            for (int i = 0; i < s->n; i++) free(s->p[i].d);
            free(s);
            s = NULL;
        } else rt_log("[zgsong] the stage's music in versions %s", s->letter);
    }
    if (g_old) { for (int i = 0; i < g_old->n; i++) free(g_old->p[i].d); free(g_old); }
    g_old = g_song_now;
    g_keep = 0;
    g_begin = 1;
    g_song_now = s;
}
/* gravity.c, once a race step: hold = a gravity move is held; let_go = it was let go just now. 0 = nothing to play here */
int zg_song_step(int hold, int let_go) {
    if (!g_song_now) return 0;
    if (let_go) g_next++;
    g_hold = hold;
    g_keep = 32000 / 3;                              /* it falls silent in a pause and after the race */
    return 1;
}
int zg_song_on(void) { return g_song_now && g_keep > 0; }

static void next_version(const Song* s) {
    const char now = g_race >= 0 && g_race < s->n ? s->letter[g_race] : 'x';
    const int k = now == 'x' ? -1 : find(s, (char)(now + 1));
    g_race = k > 0 ? k : find(s, 'b');
}
int zg_song_mix(int16_t* lr, unsigned frames, float volume) {
    Song* s = g_song_now;
    if (!s) return 0;
    if (g_begin) {
        g_begin = g_next = 0;
        for (int i = 0; i < s->n; i++) part_start(&s->p[i]);
        g_race = find(s, 'x') >= 0 ? find(s, 'x') : find(s, 'b');
        g_up = g_up_a = 0;
    }
    if (g_keep <= 0 && g_up < 0.001f && g_up_a < 0.001f) return 0;
    if (g_next) { g_next = 0; next_version(s); part_start(&s->p[g_race]); g_up = 1.0f; }
    Part* a = &s->p[find(s, 'a')];
    for (unsigned n = 0; n < frames; n++) {
        const int on = g_keep > 0, held = g_hold;
        if (on) g_keep--;
        g_up += ((on && !held ? 1.0f : 0.0f) - g_up) * 0.0022f;                    /* about 15 ms */
        g_up_a += ((on && held ? 1.0f : 0.0f) - g_up_a) * 0.0022f;
        float o[2] = {0, 0}, q[2];
        if (g_up > 0.001f) {
            Part* r = &s->p[g_race];
            part_sample(r, q);
            if (r->over) { next_version(s); part_start(&s->p[g_race]); }
            o[0] += q[0] * g_up; o[1] += q[1] * g_up;
        }
        if (g_up_a > 0.001f) { part_sample(a, q); o[0] += q[0] * g_up_a; o[1] += q[1] * g_up_a; }
        for (int k = 0; k < 2; k++) {
            const float v = (float)lr[2 * n + (unsigned)k] + o[k] * volume;
            lr[2 * n + (unsigned)k] = (int16_t)(v < -32768.0f ? -32768.0f : v > 32767.0f ? 32767.0f : v);
        }
    }
    return 1;
}
