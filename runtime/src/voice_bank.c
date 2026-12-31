/* voice_bank.c: voices for added characters, played on this device only.
 *
 * A character's voice is a folder `voices/<Name>/` beside the game (any enabled mod may supply one too): plain WAV
 * files (PCM 16-bit, mono or stereo, any rate) and `voice.ini`, one line per clip:
 *     <event> = <file.wav> [, <gain dB>]
 * Events: select boost trick jump attack damage victory place defeat start intro land (intro: the walk to the start
 * line; without one the select line is used. trick: a good landing, rank A or better; land: a bad one, the lowest
 * rank). An event with no lines is silent. When
 * an event has several clips one is picked at random from this device's own generator (never the game's), and the
 * same clip is not played twice in a row while others exist.
 *
 * Playback is host-side, mixed on top of the game's sound (audio_out.c), like the custom boost sound: the game's
 * memory, its sound engine (AX) and its random numbers are untouched, so online sessions stay in sync whatever
 * voice files a player has. Clips are resampled once at load to the mixer rate (32 kHz, linear); the files are not
 * changed. Who speaks: the racers this device voices (its own seat online, every human racer offline).
 *
 * SR_VOICE_TEST=<racer>:<Name> (tests only): racer <racer>'s voice events use voices/<Name>/ (the game's own voice
 * for that racer is muted). SR_VOICELOG=1: a line per voice played. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <sys/stat.h>
#include <dirent.h>

#include "game_addrs.h"
#include "runtime.h"
#include "settings.h"
#include "voice_bank.h"

#define RATE 32000
#define MAX_CLIPS 64
#define MAX_PLAYING 4

typedef struct { int16_t* pcm; uint32_t frames; float gain; int event; uint32_t loop0, loop1; int fx, sides; } Clip;  /* loop1 > 0: repeats; fx: 1 the Effects volume, 2 the Music volume; sides 2: left and right */
typedef struct { char name[32]; Clip clip[MAX_CLIPS]; int n; int last[VOICE_EVENTS]; int loaded; } Bank;
typedef struct { const Clip* c; uint32_t pos; int racer; } Playing;

static const char* const k_event_names[VOICE_EVENTS] = {"select", "boost", "trick", "jump", "attack",
                                                        "damage", "victory", "place", "defeat", "start", "intro", "land"};
static Bank g_test_bank;
static int g_test_racer = -1;
static Playing g_play[MAX_PLAYING];
static uint32_t g_rng;
static int g_log = -1;

int voice_event_from_name(const char* s) {
    for (int i = 0; i < VOICE_EVENTS; i++)
        if (!strcmp(s, k_event_names[i])) return i;
    return -1;
}
const char* voice_event_name(int e) { return e >= 0 && e < VOICE_EVENTS ? k_event_names[e] : "?"; }

static uint32_t rng(void) {  /* xorshift32, seeded from the clock: this device only */
    if (!g_rng) g_rng = (uint32_t)time(NULL) * 2654435761u | 1u;
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5;
    return g_rng;
}

static uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }

/* WAV (PCM 16-bit) -> mono at RATE */
static int load_wav_sides(const char* path, Clip* out, int sides) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* b = size > 44 && size < (64L << 20) ? malloc((size_t)size) : NULL;
    int ok = b && fread(b, 1, (size_t)size, f) == (size_t)size;
    fclose(f);
    if (!ok || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) { free(b); return 0; }
    unsigned ch = 0, rate = 0, bits = 0, tag = 0;
    const uint8_t* data = NULL;
    uint32_t data_len = 0;
    for (long o = 12; o + 8 <= size;) {
        uint32_t n = le32(b + o + 4);
        if (n > (uint32_t)(size - o - 8)) n = (uint32_t)(size - o - 8);
        if (!memcmp(b + o, "fmt ", 4) && n >= 16) { tag = le16(b + o + 8); ch = le16(b + o + 10); rate = le32(b + o + 12); bits = le16(b + o + 22); }
        if (!memcmp(b + o, "data", 4)) { data = b + o + 8; data_len = n; }
        o += 8 + n + (n & 1);
    }
    if (tag != 1 || bits != 16 || !ch || ch > 2 || rate < 8000 || rate > 96000 || !data) { free(b); return 0; }
    uint32_t in_frames = data_len / (2 * ch);
    uint32_t frames = (uint32_t)((uint64_t)in_frames * RATE / rate);
    if (ch != 2) sides = 1;
    int16_t* pcm = frames ? malloc(frames * sizeof *pcm * (size_t)sides) : NULL;
    if (!pcm) { free(b); return 0; }
    for (uint32_t i = 0; i < frames; i++) {  /* linear interpolation, channels averaged */
        double x = (double)i * rate / RATE;
        uint32_t i0 = (uint32_t)x, i1 = i0 + 1 < in_frames ? i0 + 1 : i0;
        double t = x - i0, s = 0;
        if (sides == 2) {
            for (unsigned c = 0; c < 2; c++) {
                const double a = (int16_t)le16(data + 2 * (i0 * 2 + c)), bb = (int16_t)le16(data + 2 * (i1 * 2 + c));
                pcm[2 * i + c] = (int16_t)(a + (bb - a) * t);
            }
            continue;
        }
        for (unsigned c = 0; c < ch; c++) {
            double a = (int16_t)le16(data + 2 * (i0 * ch + c)), bb = (int16_t)le16(data + 2 * (i1 * ch + c));
            s += a + (bb - a) * t;
        }
        s /= ch;
        pcm[i] = (int16_t)(s < -32768 ? -32768 : s > 32767 ? 32767 : s);
    }
    free(b);
    out->pcm = pcm;
    out->frames = frames;
    out->sides = sides;
    return 1;
}
static int load_wav(const char* path, Clip* out) { return load_wav_sides(path, out, 1); }

int mods_count(void);
int mods_enabled(int);
const char* mods_base_dir(void);
const char* mods_folder(int);

/* voices/<name>/ from the last enabled mod that has one, else beside the game */
static int find_dir(const char* name, char* dir, size_t n) {
    struct stat st;
    const char* root = getenv("SR_CUSTOM_ROOT");  /* tests: a content folder somewhere else */
    if (root) {
        snprintf(dir, n, "%s/voices/%s", root, name);
        if (stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) return 1;
    }
    for (int i = mods_count(); i-- > 0;) {
        if (!mods_enabled(i)) continue;
        snprintf(dir, n, "%s/%s/voices/%s", mods_base_dir(), mods_folder(i), name);
        if (stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) return 1;
    }
    snprintf(dir, n, "voices/%s", name);
    return stat(dir, &st) == 0 && S_ISDIR(st.st_mode);
}

/* One voice.ini: lines "event = file, gain dB", files relative to that ini's folder. */
static void load_ini(Bank* bank, const char* name, const char* dir) {
    char path[900], line[512];
    snprintf(path, sizeof path, "%s/voice.ini", dir);
    FILE* f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f) && bank->n < MAX_CLIPS) {
        char* p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == ';' || *p == '[' || *p < ' ') continue;
        char ev[32], file[400];
        float gain_db = 0;
        if (sscanf(p, " %31[a-z] = %399[^,\r\n] , %f", ev, file, &gain_db) < 2) continue;
        for (char* e = file + strlen(file); e > file && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
        int event = voice_event_from_name(ev);
        if (event < 0) { rt_log("[voice] %s: unknown event '%s'", name, ev); continue; }
        Clip* c = &bank->clip[bank->n];
        snprintf(path, sizeof path, "%s/%s", dir, file);
        if (!load_wav(path, c)) { rt_log("[voice] %s: could not read %s (WAV, 16-bit PCM)", name, file); continue; }
        c->gain = powf(10.0f, gain_db / 20.0f);
        c->event = event;
        bank->n++;
    }
    fclose(f);
}

static int cmp_names(const void* a, const void* b) { return strcmp((const char*)a, (const char*)b); }

/* voices/<Name>/voice.ini and every voices/<Name>/<contribution>/voice.ini (one folder per source, so removing a
 * contribution is deleting its folder), subfolders in name order. */
static int read_bank(Bank* bank, const char* name) {
    char dir[512], sub[64][96], path[700];
    struct stat st;
    if (!find_dir(name, dir, sizeof dir)) return 0;
    snprintf(bank->name, sizeof bank->name, "%s", name);
    load_ini(bank, name, dir);
    int ns = 0;
    DIR* d = opendir(dir);
    for (struct dirent* e; d && (e = readdir(d)) && ns < 64;) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof sub[0]) continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) snprintf(sub[ns++], sizeof sub[0], "%s", e->d_name);
    }
    if (d) closedir(d);
    qsort(sub, (size_t)ns, sizeof sub[0], cmp_names);
    for (int i = 0; i < ns; i++) {
        snprintf(path, sizeof path, "%s/%s", dir, sub[i]);
        load_ini(bank, name, path);
    }
    for (int e = 0; e < VOICE_EVENTS; e++) bank->last[e] = -1;
    bank->loaded = bank->n > 0;
    rt_log("[voice] %s: %d clips from %s", name, bank->n, dir);
    return bank->loaded;
}

/* The added characters' banks are read once, at start-up, on a helper thread (char_slots.c preload): reading and
 * converting Blaze's 27 clips held the game for 0.3 s on a PC when she was picked, longer than the sound buffer, so the
 * music stuttered (a player, 2026-12-26). The clips are shared by every racer who speaks with them and never freed. */
static Bank g_pre[8];
static _Atomic int g_npre;
void voice_bank_preload(const char* name) {
    const int n = g_npre;
    if (n < 8 && read_bank(&g_pre[n], name)) g_npre = n + 1;
}

static int load_bank(Bank* bank, const char* name) {
    if (bank->loaded && !strcmp(bank->name, name)) return 1;  /* already read (clips may be playing) */
    for (int i = 0, n = g_npre; i < n; i++)
        if (!strcmp(g_pre[i].name, name)) { *bank = g_pre[i]; return 1; }
    memset(bank, 0, sizeof *bank);  /* the clips stay allocated: one may still be playing */
    return read_bank(bank, name);
}

static Bank g_char_bank[8];  /* added characters (custom_racer.c): by racer */
/* An added character never speaks with another character's voice: once a racer is named here the game's own voice
 * lines stay muted for it even when its voice folder is missing or a removed contribution left an event without
 * clips (that event is then silent). NULL / "" gives the racer back to the game. */
static unsigned char g_char_named[8];

void voice_bank_set_racer(int racer, const char* name) {
    if (racer < 0 || racer >= 8) return;
    g_char_named[racer] = name && name[0];
    if (!g_char_named[racer]) { g_char_bank[racer].loaded = 0; return; }
    if (!load_bank(&g_char_bank[racer], name)) rt_log("[voice] %s: no voices/%s/voice.ini (silent)", name, name);
}

static Bank* bank_for_racer(int racer) {
    if (racer >= 0 && racer < 8 && g_char_bank[racer].loaded) return &g_char_bank[racer];
    if (g_test_racer < -1) return NULL;
    if (g_test_racer == -1) {
        const char* e = getenv("SR_VOICE_TEST");
        char name[32];
        g_test_racer = -2;
        if (e && sscanf(e, "%d:%31s", &g_test_racer, name) == 2 && load_bank(&g_test_bank, name)) {
            rt_log("[voice] test: racer %d speaks with voices/%s", g_test_racer, name);
        } else {
            g_test_racer = -2;
            return NULL;
        }
    }
    return racer == g_test_racer ? &g_test_bank : NULL;
}

int voice_bank_owns(int racer) { return racer >= 0 && racer < 8 && (g_char_named[racer] || bank_for_racer(racer) != NULL); }

void voice_bank_play(int racer, int event) {
    if (g_log < 0) g_log = getenv("SR_VOICELOG") != NULL;
    int other_players_racer(uint32_t racer);
    if (racer >= 0 && other_players_racer(GAME_PLAYERS + (uint32_t)racer * GAME_PLAYER_SIZE)) return;  /* other_sounds.c */
    Bank* bank = bank_for_racer(racer);
    if (!bank || event < 0 || event >= VOICE_EVENTS) return;
    if (event == VOICE_INTRO) {  /* no line of its own for the walk to the start line: the character-select line */
        int has = 0;
        for (int i = 0; i < bank->n; i++) has |= bank->clip[i].event == VOICE_INTRO;
        if (!has) event = VOICE_SELECT;
    }
    int pick[MAX_CLIPS], n = 0;
    for (int i = 0; i < bank->n; i++)
        if (bank->clip[i].event == event && (i != bank->last[event] || bank->n == 1)) pick[n++] = i;
    if (!n)
        for (int i = 0; i < bank->n; i++) if (bank->clip[i].event == event) pick[n++] = i;
    if (!n) { if (g_log > 0) rt_log("[voice] racer %d %s: silent (no clip)", racer, voice_event_name(event)); return; }
    int k = pick[rng() % (uint32_t)n];
    bank->last[event] = k;
    Playing* slot = NULL;
    for (int i = 0; i < MAX_PLAYING; i++)  /* a racer's new line replaces its old one, as a voice does */
        if (g_play[i].c && g_play[i].racer == racer) slot = &g_play[i];
    for (int i = 0; !slot && i < MAX_PLAYING; i++) if (!g_play[i].c) slot = &g_play[i];
    if (!slot) slot = &g_play[0];
    slot->c = &bank->clip[k];
    slot->pos = 0;
    slot->racer = racer;
    if (g_log > 0) rt_log("[voice] racer %d %s: clip %d of %s", racer, voice_event_name(event), k, bank->name);
}

/* effect sounds: their own clips and their own slots, so a voice line and an effect never cut each other off */
enum { FX_CLIPS = 64, FX_PLAYS = 16 };  /* every ability of every racer picked since the start: with 16 Sonic's lines were missing after a race with Shadow (user, 2026-12-29) */
static Clip g_fx_clip[FX_CLIPS];
static int g_nfx_clip;
static struct { const Clip* c; uint32_t pos; int racer, handle; float level; int off, keep; float loud, pitch, part /* of the way to the next sample */; } g_fx_play[FX_PLAYS];

int voice_bank_sound_load(const char* path, float gain_db) {
    if (g_nfx_clip == FX_CLIPS || !load_wav(path, &g_fx_clip[g_nfx_clip])) return 0;
    g_fx_clip[g_nfx_clip].gain = powf(10.0f, gain_db / 20.0f);
    return ++g_nfx_clip;
}

int voice_bank_effect_load(const char* path, float gain_db, float loop_from, float loop_to) {
    const int h = voice_bank_sound_load(path, gain_db);
    if (!h) return 0;
    Clip* c = &g_fx_clip[h - 1];
    c->fx = 1;
    c->loop0 = (uint32_t)(loop_from * RATE);
    c->loop1 = (uint32_t)(loop_to * RATE);
    if (c->loop1 > c->frames) c->loop1 = c->frames;
    if (c->loop1 <= c->loop0) c->loop0 = c->loop1 = 0;
    return h;
}
int voice_bank_song_load(const char* path, float gain_db) {
    if (g_nfx_clip == FX_CLIPS || !load_wav_sides(path, &g_fx_clip[g_nfx_clip], 2)) return 0;
    Clip* c = &g_fx_clip[g_nfx_clip];
    c->gain = powf(10.0f, gain_db / 20.0f);
    c->fx = 2;
    c->loop1 = c->frames;
    return ++g_nfx_clip;
}
/* a repeating effect sounds only while this is called every game step: it falls silent in a pause and after a race */
void voice_bank_sound_keep(int racer, int handle) {
    for (int i = 0; i < FX_PLAYS; i++)
        if (g_fx_play[i].c && g_fx_play[i].racer == racer && g_fx_play[i].handle == handle) { g_fx_play[i].keep = RATE / 6; return; }
    voice_bank_sound(racer, handle, 1);
}

/* how loud (0..1) and how high (1 = as it is) a one-sided effect that sounds now goes on */
void voice_bank_sound_tune(int racer, int handle, float loud, float pitch) {
    for (int i = 0; i < FX_PLAYS; i++)
        if (g_fx_play[i].c && g_fx_play[i].racer == racer && g_fx_play[i].handle == handle) { g_fx_play[i].loud = loud; g_fx_play[i].pitch = pitch < 0.25f ? 0.25f : pitch > 4.0f ? 4.0f : pitch; }
}
void voice_bank_sound(int racer, int handle, int on) {
    if (handle <= 0 || handle > g_nfx_clip) return;
    int other_players_racer(uint32_t racer);
    if (racer >= 0 && other_players_racer(GAME_PLAYERS + (uint32_t)racer * GAME_PLAYER_SIZE)) on = 0;
    int slot = -1;
    for (int i = 0; i < FX_PLAYS; i++) if (g_fx_play[i].c && g_fx_play[i].racer == racer && g_fx_play[i].handle == handle) slot = i;
    if (!on) { if (slot >= 0) g_fx_play[slot].off = 1; return; }
    for (int i = 0; slot < 0 && i < FX_PLAYS; i++) if (!g_fx_play[i].c) slot = i;
    if (slot < 0) slot = 0;
    g_fx_play[slot].pos = 0;
    g_fx_play[slot].racer = racer;
    g_fx_play[slot].handle = handle;
    g_fx_play[slot].level = 0.0f;
    g_fx_play[slot].loud = g_fx_play[slot].pitch = 1.0f;
    g_fx_play[slot].part = 0.0f;
    g_fx_play[slot].off = 0;
    g_fx_play[slot].keep = RATE / 6;
    g_fx_play[slot].c = &g_fx_clip[handle - 1];
    if (g_log < 0) g_log = getenv("SR_VOICELOG") != NULL;
    if (g_log > 0) rt_log("[voice] racer %d effect sound %d", racer, handle);
}

/* How loud the racer's voice clip is where it plays now, 0-1 against the clip's own loudest part (an added figure's
 * mouth: gx_custom_racer.h). Read on the drawing thread; a clip that ends meanwhile only gives an old value. */
float voice_bank_loudness(int racer) {
    for (int i = 0; i < MAX_PLAYING; i++) {
        const Clip* c = g_play[i].c;
        if (!c || g_play[i].racer != racer || !c->frames) continue;
        const uint32_t pos = g_play[i].pos, win = RATE / 25;
        static const Clip* seen; static float top;
        if (seen != c) {
            top = 1;
            for (uint32_t a = 0; a < c->frames; a += win) {
                float e = 0; uint32_t n = 0;
                for (uint32_t k = a; k < c->frames && k < a + win; k += 4, n++) e += (float)c->pcm[k] * (float)c->pcm[k];
                if (n && sqrtf(e / (float)n) > top) top = sqrtf(e / (float)n);
            }
            seen = c;
        }
        float e = 0; uint32_t n = 0;
        for (uint32_t k = pos > win / 2 ? pos - win / 2 : 0; k < c->frames && k < pos + win / 2; k += 2, n++) e += (float)c->pcm[k] * (float)c->pcm[k];
        const float v = n ? sqrtf(e / (float)n) / top : 0;
        return v < 0.08f ? 0 : v > 1 ? 1 : v;
    }
    return 0;
}

int voice_bank_mix(int16_t* lr, unsigned frames, float volume) {
    int any = 0;
    for (int i = 0; i < FX_PLAYS; i++) {
        const Clip* c = g_fx_play[i].c;
        if (!c) continue;
        any = 1;
        uint32_t pos = g_fx_play[i].pos;
        float level = g_fx_play[i].level;
        const int off = g_fx_play[i].off;
        float g = c->gain * volume;
        if (c->fx) g = c->gain * (float)g_settings.vol_master * (float)(c->fx == 2 ? g_settings.vol_music : g_settings.vol_effects) / 10000.0f;
        const int loops = c->loop1 > 0;
        int keep = g_fx_play[i].keep;
        const float loud = g_fx_play[i].loud, pitch = c->sides == 2 ? 1.0f : g_fx_play[i].pitch;
        float part = g_fx_play[i].part;
        for (unsigned n = 0; n < frames && pos < c->frames; n++) {
            if (loops && pos >= c->loop1) pos = c->loop0;
            if (loops && keep > 0) keep--;
            /* a quick rise at the start, a fifth of a second to fade when it is let go or runs out */
            const float want = off || (loops ? !keep : c->frames - pos < RATE / 5) ? 0.0f : loud;
            level += (want - level) * (want > level ? 0.004f : 0.0004f);
            const uint32_t next = loops && pos + 1u >= c->loop1 ? c->loop0 : pos + 1u < c->frames ? pos + 1u : pos;
            const float one = c->sides == 2 ? 0.0f : (float)c->pcm[pos] + part * (float)(c->pcm[next] - c->pcm[pos]);
            for (int ch = 0; ch < 2; ch++) {
                const int32_t s = (int32_t)((c->sides == 2 ? (float)c->pcm[2 * pos + (uint32_t)ch] : one) * g * level);
                int32_t o = lr[2 * n + ch] + s;
                lr[2 * n + ch] = (int16_t)(o < -32768 ? -32768 : o > 32767 ? 32767 : o);
            }
            part += pitch;
            pos += (uint32_t)part;
            part -= (float)(uint32_t)part;
        }
        g_fx_play[i].part = part;
        g_fx_play[i].pos = pos;
        g_fx_play[i].level = level;
        g_fx_play[i].keep = keep;
        if (pos >= c->frames || (off && level < 0.003f)) g_fx_play[i].c = NULL;
    }
    for (int i = 0; i < MAX_PLAYING; i++) {
        Playing* p = &g_play[i];
        if (!p->c) continue;
        any = 1;
        float g = p->c->gain * volume;
        for (unsigned n = 0; n < frames && p->pos < p->c->frames; n++, p->pos++) {
            int32_t s = (int32_t)(p->c->pcm[p->pos] * g);
            for (int c = 0; c < 2; c++) {
                int32_t o = lr[2 * n + c] + s;
                lr[2 * n + c] = (int16_t)(o < -32768 ? -32768 : o > 32767 ? 32767 : o);
            }
        }
        if (p->pos >= p->c->frames) p->c = NULL;
    }
    return any;
}

/* SR_VOICELOG=2 (research): every distinct call of the game's voice player f_80088D7C (patches.txt) with its
 * arguments and caller, to map the game's voice requests to events. */
void voice_probe(Cpu* c) {
    static int on = -1;
    if (on < 0) { const char* e = getenv("SR_VOICELOG"); on = e && e[0] == '2'; }
    if (!on) return;
    static struct { uint32_t lr, r4; } seen[256];
    static int n;
    for (int i = 0; i < n; i++) if (seen[i].lr == c->lr && seen[i].r4 == c->r[4]) return;
    if (n < 256) { seen[n].lr = c->lr; seen[n].r4 = c->r[4]; n++; }
    rt_log("[voice2] step %u r3 %08X r4 %08X r5 %08X r6 %08X lr %08X", ld32(0x8021BB64u), c->r[3], c->r[4], c->r[5],
           c->r[6], c->lr);
}

/* patches.txt, at the game's sound request (80089120): racer voices are ids A901nn00 (nn = the line in the
 * character's voice bank) asked by the race code. SR_VOICELOG=3: one line per request with the caller and the
 * registers that usually hold the racer. Returns 1 when the request must be dropped (an added voice speaks). */
/* SR_SOUNDTEST=<first line>:<last line>:<from step>[:<gap steps>] (research): from that game step on, each racer sound
 * line A901nn00 is asked for once, <gap> steps apart (default 150), riding on the game's own requests (which give a
 * CPU context). With SR_WAVOUT each line's place in the recording is logged ([soundtest] ... wav frame N), so the
 * recording can be cut into one file per line. */
void f_80089120(Cpu* c);
uint32_t audio_wav_frames(void);
static void sound_test(Cpu* c) {
    static int first = -1, last, gap = 150, busy;
    static uint32_t from, next;
    if (first == -1) {
        const char* e = getenv("SR_SOUNDTEST");
        unsigned f = 0;
        first = -2;
        if (e && sscanf(e, "%d:%d:%u:%d", &first, &last, &f, &gap) >= 3) { from = f; next = 0; }
        else first = -2;
    }
    if (first < 0 || busy) return;
    uint32_t step = ld32(0x8021BB64u);
    if (step < from || first > last || (next && step < next)) return;
    Cpu s = *c;
    s.r[3] = 0xA9010000u | (uint32_t)first << 8;
    rt_log("[soundtest] line %02X at step %u wav frame %u", first, step, audio_wav_frames());
    busy = 1;
    f_80089120(&s);
    busy = 0;
    first++;
    next = step + (uint32_t)gap;
}

int voice_request(Cpu* c) {
    uint32_t id = c->r[3];
    sound_test(c);  /* any request carries the test (the gear loop updates come every step) */
    {   /* SR_VOICELOG=4: every sound id the game asks for, once per run of the same id (research) */
        static int all = -1;
        static uint32_t seen[32];
        static unsigned at;
        if (all < 0) { const char* e = getenv("SR_VOICELOG"); all = e && (e[0] == '4' || e[0] == '9'); }
        if (all) {
            int known = 0;
            for (int i = 0; i < 32; i++) known |= seen[i] == id;
            if (!known) {
                seen[at++ & 31] = id;
                rt_log("[sound4] step %u id %08X lr %08X r28 %08X r29 %08X r30 %08X r31 %08X", ld32(0x8021BB64u), id, c->lr,
                       c->r[28], c->r[29], c->r[30], c->r[31]);
            }
        }
    }
    if ((id & 0xFFFF00FFu) != 0xA9010000u) return 0;
    int excalibur_intro_line(uint32_t racer);
    static int log = -1;
    if (log < 0) { const char* e = getenv("SR_VOICELOG"); log = e && (e[0] == '3' || e[0] == '9'); }
    if (log) rt_log("[voice3] step %u line %02X lr %08X r28 %08X r29 %08X r30 %08X r31 %08X", ld32(0x8021BB64u),
                    (id >> 8) & 0xFF, c->lr, c->r[28], c->r[29], c->r[30], c->r[31]);
    /* The character's own voice lines: of the 64 racer sound lines only 0E, 0F, 11 and 12 sound different for Sonic
     * and Shadow (sound test, 2026-12-19, PC) [likely voices]. For a racer that speaks with an added voice they are
     * dropped; the racer is found in the callee-saved registers the race code keeps it in. */
    unsigned line = (id >> 8) & 0xFF;
    /* 13: the line on the walk to the start line (game site 8186F434, the racer in r28) [confirmed by log, 2026-12-22] */
    if (line != 0x0E && line != 0x0F && line != 0x11 && line != 0x12 && line != 0x13) return 0;
    for (int r = 28; r <= 31; r++) {
        uint32_t d = c->r[r] - GAME_PLAYERS;
        if (d < 8u * GAME_PLAYER_SIZE && d % GAME_PLAYER_SIZE == 0 && (voice_bank_owns((int)(d / GAME_PLAYER_SIZE)) || (line == 0x13 && excalibur_intro_line(c->r[r])))) {
            if (log) rt_log("[voice3] line %02X of racer %u muted (added voice)", line, d / GAME_PLAYER_SIZE);
            return 1;
        }
    }
    return 0;
}

/* patches.txt 8199EA78 (entry): the game's other routine for a racer's spoken line, the one most sites use (the
 * walk to the start line, the start, boost, jump, attack ...): r3 = the channel, r4 = the racer's number, r6 = the line (0-50 of its
 * character's 51). 1 = that racer is an added character: its base's line is not played (its own come from
 * voices/<Name>/). SR_VOICELOG=5: a line per call (research). */
/* patches.txt 8199E984: a spoken line picked for a racer from the voice archive (the countdown's lines come this way,
 * each with its own chance); an added character has none there */
int voice_archive_skip(uint32_t racer, uint32_t line) {
    int char_slots_added_racer(uint32_t racer);
    static int log = -1;
    if (log < 0) { const char* e = getenv("SR_VOICELOG"); log = e && (e[0] == '5' || e[0] == '9'); }
    int netplay_sounds_free(void), other_players_racer(uint32_t racer);
    if (other_players_racer(racer) && netplay_sounds_free()) return 1;  /* other_sounds.c */
    const int added = char_slots_added_racer(racer);
    if (log) rt_log("[voice5] step %u archive line %u for racer %u (character %u)%s", ld32(0x8021BB64u), line,
                    (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE, ld8(racer + 0xBAu), added ? " (added: not played)" : "");
    return added;
}
int voice_walk_line_skip(uint32_t character) {
    int char_slots_added_racer(uint32_t racer);
    int char_slots_base(int id);
    static int log = -1;
    if (log < 0) { const char* e = getenv("SR_VOICELOG"); log = e && (e[0] == '5' || e[0] == '9'); }
    int added = char_slots_base((int)character) != (int)character;
    /* the scene may name the base: then it is the line of an added racer that stands in for it */
    for (uint32_t i = 0; i < 8u && !added; i++) {
        const uint32_t racer = GAME_PLAYERS + i * GAME_PLAYER_SIZE;
        added = char_slots_added_racer(racer) && char_slots_base(ld8(racer + 0xBAu)) == (int)character && ld8(racer + 0xBCu) == 0;
    }
    int excalibur_intro_line(uint32_t racer);  /* Sonic with Excalibur has his own there */
    for (uint32_t i = 0; i < 8u && !added; i++) added = ld8(GAME_PLAYERS + i * GAME_PLAYER_SIZE + 0xBAu) == character && excalibur_intro_line(GAME_PLAYERS + i * GAME_PLAYER_SIZE);
    if (log) rt_log("[voice5] step %u walk-up line of character %u%s", ld32(0x8021BB64u), character, added ? " (added: not played)" : "");
    return added;
}
/* ... and the shout of a racer that strikes another down: the attack scenes (818C0000-818EFFFF, a routine for each kind of attack) ask the
 * archive's player for a file straight from their character's row. A rival struck by an added character on its Running Gear shouted with Sonic's
 * voice, as the hit is of his kind; and Sonic himself, boosting through a whole field, said it once for each (user, 2026-12-29).
 * 1 = the attacker is an added character or on Running Gear: nothing is played. */
int chaos_speaks(uint32_t racer);       /* chaos_shadow.c: a line of his ability is heard */
void chaos_own_line(uint32_t racer);
int chaos_mutes_line(uint32_t racer, uint32_t line);
static int quiet_attacker(uint32_t racer) {
    int char_slots_added_racer(uint32_t racer);
    int rs_racer_row(uint32_t racer);
    return char_slots_added_racer(racer) || rs_racer_row(racer) >= 0;
}
int voice_attack_skip(const Cpu* c) {
    if (c->lr < 0x818C0000u || c->lr >= 0x818F0000u) return 0;
    for (int r = 26; r <= 31; r++) {
        const uint32_t v = c->r[r];
        if (v < GAME_PLAYERS || v >= GAME_PLAYERS + 8u * GAME_PLAYER_SIZE || (v - GAME_PLAYERS) % GAME_PLAYER_SIZE || ld8(v + 0x1034u) != 0x16u) continue;
        const uint32_t by = ld32(v + 0xF38u);
        if (by < GAME_PLAYERS || by >= GAME_PLAYERS + 8u * GAME_PLAYER_SIZE) continue;
        if (getenv("SR_ATKLOG")) rt_log("[atklog] shout of racer %u who struck racer %u: file %u, lr %08X%s", (by - GAME_PLAYERS) / GAME_PLAYER_SIZE, (v - GAME_PLAYERS) / GAME_PLAYER_SIZE, c->r[5], c->lr, quiet_attacker(by) ? " (not played)" : "");
        return quiet_attacker(by) || chaos_speaks(by);
    }
    return 0;
}
/* The same shout once more, as a sound of his own class: the scene of Sonic's kind of hit (818C8868, r27 the one who is struck) asks for A9020600
 * at 818C8A18, whoever strikes. Silver, Blaze and Super Shadow boost through rivals with that kind (user, 2026-12-29: Sonic's voice at Silver's
 * hits). 1 = not played: only Sonic himself, on a board, says it. */
int voice_attack_sound_skip(const Cpu* c) {
    if (c->r[3] != 0xA9020600u || c->lr != 0x818C8A1Cu) return 0;
    const uint32_t v = c->r[27];
    if (v < GAME_PLAYERS || v >= GAME_PLAYERS + 8u * GAME_PLAYER_SIZE || (v - GAME_PLAYERS) % GAME_PLAYER_SIZE) return 0;
    const uint32_t by = ld32(v + 0xF38u);
    if (by < GAME_PLAYERS || by >= GAME_PLAYERS + 8u * GAME_PLAYER_SIZE || (by - GAME_PLAYERS) % GAME_PLAYER_SIZE) return 0;
    const int skip = quiet_attacker(by) || (ld8(by + 0xBAu) != 0u && ld8(by + 0xBAu) != GAME_CHAR_SUPER_SONIC);
    if (getenv("SR_ATKLOG")) rt_log("[atklog] Sonic's shout for racer %u (character %u): %s", (by - GAME_PLAYERS) / GAME_PLAYER_SIZE, ld8(by + 0xBAu), skip ? "not played" : "played");
    return skip;
}
void voice_stream_probe(Cpu* c) {
    static int log = -1;
    if (log < 0) { const char* e = getenv("SR_VOICELOG"); log = e && (e[0] == '5' || e[0] == '9'); }
    if (log) rt_log("[voice5] step %u archive file %u (r3 %08X r4 %u) lr %08X", ld32(0x8021BB64u), c->r[5], c->r[3], c->r[4], c->lr);
}
int voice_line_request(Cpu* c) {
    int char_slots_added_racer(uint32_t racer);
    int char_slots_base(int id);
    static int log = -1;
    if (log < 0) { const char* e = getenv("SR_VOICELOG"); log = e && (e[0] == '5' || e[0] == '9'); }
    /* r4 is the racer; r3 only the channel it speaks on (its own number, or 4: everybody hears it). The line at the
     * start of a race comes on channel 4: read as the racer, Blaze's base spoke there (user, 2026-12-24) */
    const uint32_t racer = c->r[4] < 8u ? GAME_PLAYERS + c->r[4] * GAME_PLAYER_SIZE : 0;
    int excalibur_intro_line(uint32_t racer);
    /* the attack scenes' own line of the attacker (its state 5 while it goes on through) */
    const int hit = racer && c->lr >= 0x818C0000u && c->lr < 0x818F0000u && quiet_attacker(racer) && ld8(racer + 0x1034u) != 0x16u;
    const int added = racer && (hit || char_slots_added_racer(racer) || excalibur_intro_line(racer) || chaos_speaks(racer) || chaos_mutes_line(racer, c->r[6]));
    if (racer && !added) chaos_own_line(racer);
    if (log) rt_log("[voice5] step %u lr %08X channel %u racer %u (character %u, base %u) line %02X state %08X anim %u%s", ld32(0x8021BB64u), c->lr, c->r[3], c->r[4],
                    racer ? ld8(racer + 0xBAu) : 255u, racer ? (unsigned)char_slots_base(ld8(racer + 0xBAu)) : 255u, c->r[6],
                    racer ? ld32(racer + 0x1034u) : 0u, racer ? ld32(racer + 0x764u) : 0u, added ? " (added: not played)" : "");
    return added;
}
