/* Shared local Running Shoe bank first. The older experimental RSND
 * stays opt-in only when no compatible shared profile is installed.
 * Guest AX requests are preserved for ordinary gear and online parity. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "runtime.h"
#include "settings.h"

#define STEP_COUNTER 0x8021BB64u
#define R_FLAGS      0xA28u
#define F_BOOST      0x400u
#define R_CPU        0xBCu
#define RATE         32000
/* The file is normalized to full scale. With the slider's default (75) the steady part plays at about the loudest
 * 0.1 s of the game's own boost sound (measured from two recordings of the same race, 2026-12-10: the game's sound
 * about 1900 RMS, this one 4480 at 0.5); the slider at 100 is about 5 dB above that. */
#define BASE_GAIN    0.46f
#define FADE_IN      (1.0f / (0.012f * RATE))
#define FADE_OUT     (1.0f / (0.18f * RATE))
#define FADE_TAIL    (1.0f / (0.06f * RATE))
#define RESUME_IN    (1.0f / (0.10f * RATE))

int shoes_race_started(void);
int netplay_seat(void);

static int16_t* g_pcm;
static uint32_t g_loop0, g_loop1;
static int g_state = -1;  /* -1 not tried, 0 unavailable, 1 ready */
static int g_log;

static int load(void) {
    const char* e = getenv("SR_BOOSTSFX");
    g_log = getenv("SR_BOOSTSFX_LOG") != NULL;
    if (e && !strcmp(e, "off")) return 0;
    FILE* f = fopen("boost-sound.rrsnd", "rb");
    if (!f) return 0;
    uint32_t h[6];
    int ok = fread(h, 4, 6, f) == 6 && !memcmp(h, "RSND", 4) && h[1] == 1 && h[2] == RATE && h[3] > 1000 && h[3] < 30u * RATE &&
             h[4] < h[5] && h[5] <= h[3] && h[5] - h[4] > 2000;
    if (ok) {
        g_pcm = (int16_t*)malloc(h[3] * 2u);
        ok = g_pcm && fread(g_pcm, 2, h[3], f) == h[3];
    }
    fclose(f);
    if (ok) { g_loop0 = h[4]; g_loop1 = h[5]; }
    rt_log("[boostsfx] boost-sound.rrsnd %s", ok ? "loaded" : "not usable (the game's own boost sound stays)");
    return ok;
}
/* Shelved (user, 2026-12-10: the sound did not come out as wanted; another file in a later release). The player
 * stays in the code, switched off: no menu option, the setup ships no sound file. SR_BOOSTSFX=on plays a local
 * boost-sound.rrsnd again for tests. */
static int ready(void) {
    static int test = -1;
    if (test < 0) { const char* e = getenv("SR_BOOSTSFX"); test = e && !strcmp(e, "on"); }
    if (!test) return 0;
    if (g_state < 0) g_state = load();
    return g_state;
}

/* the racers whose boosts this device voices: its own seat online; offline every human racer (split screen) */
static int mine(int i) {
    if (i < 0 || i >= 8) return 0;
    if (netplay_in_session()) return i == netplay_seat();
    return ld8(GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE + R_CPU) == 0;
}

#include "shoe_boost.h"

/* patches.txt: around the game's own request (see there) */
void boost_sfx_request(int phase, uint32_t racer, uint32_t id) {
    uint32_t d = racer - GAME_PLAYERS;
    int i = d < 8 * GAME_PLAYER_SIZE && d % GAME_PLAYER_SIZE == 0 ? (int)(d / GAME_PLAYER_SIZE) : -1;
    if (!phase && getenv("SR_SELOG")) rt_log("[se] boost sound request: racer %d id %08X step %u", i, id, ld32(STEP_COUNTER));
    /* the game's own boost sound keeps playing under the custom one (user, 2026-12-10: both together); the
     * watch only names the voice in the log */
    ax_voice_watch(phase, 0);
}

typedef struct { uint32_t pos; float gain; int on; } Voice;
static struct { Voice now, tail; int boosting, paused; uint32_t paused_pos; } g_v[8];

static void render(Voice* v, float target, float up, float down, int16_t* lr, unsigned frames, float volume) {
    for (unsigned n = 0; n < frames && v->on; n++) {
        if (v->gain < target) { v->gain += up; if (v->gain > target) v->gain = target; }
        else if (v->gain > target) { v->gain -= down; if (v->gain <= 0.0f) { v->gain = 0.0f; v->on = 0; break; } }
        int32_t s = (int32_t)((float)g_pcm[v->pos] * v->gain * volume * BASE_GAIN);
        if (++v->pos >= g_loop1) v->pos = g_loop0;
        for (int c = 0; c < 2; c++) {
            int32_t o = lr[2 * n + c] + s;
            lr[2 * n + c] = (int16_t)(o < -32768 ? -32768 : o > 32767 ? 32767 : o);
        }
    }
}

/* The boom of a Running Gear boost (user, 2026-12-24, after Sonic Frontiers): made here, no file. A thump that starts at
 * full strength and drops from about 100 to 28 Hz, bent a little so small speakers carry it too, the crack of the air
 * and a rumble that rolls off within a second and a half. */
#define BOOM_LEN (RATE * 17 / 10)
static int16_t* g_boom;
static void boom_make(void) {
    int16_t* pcm = malloc(BOOM_LEN * sizeof *pcm);
    if (!pcm) return;
    float ph = 0, low = 0, low2 = 0, mid = 0, mid2 = 0;
    uint32_t seed = 0x1234567u;
    for (int n = 0; n < BOOM_LEN; n++) {
        const float t = (float)n / RATE;
        ph += 6.2831853f * (28.0f + 72.0f * expf(-t / 0.075f)) / RATE;
        seed = seed * 1664525u + 1013904223u;
        const float w = (float)(int32_t)seed / 2147483648.0f;
        low += (w - low) * 0.022f; low2 += (low - low2) * 0.022f;    /* below ~110 Hz */
        mid += (w - mid) * 0.13f; mid2 += (mid - mid2) * 0.13f;      /* below ~700 Hz */
        const float thump = tanhf(2.4f * sinf(ph) * expf(-t / 0.42f));
        const float x = 0.78f * thump + 0.85f * mid2 * expf(-t / 0.11f) + 4.2f * low2 * expf(-t / 0.55f);
        const float in = t < 0.002f ? t / 0.002f : 1.0f, out = n > BOOM_LEN - 4800 ? (float)(BOOM_LEN - n) / 4800.0f : 1.0f;
        pcm[n] = (int16_t)(26000.0f * tanhf(x) * in * out);
    }
    g_boom = pcm;
}
static int boom_mix(int16_t* lr, unsigned frames, float volume) {
    uint32_t shoes_shock_count(uint32_t racer);
    static struct { uint32_t seen; int at; } v[8];
    static int tried;
    if (!tried) { tried = 1; boom_make(); for (int i = 0; i < 8; i++) v[i].at = BOOM_LEN; }
    if (!g_boom) return 0;
    int any = 0;
    static int all = -1;  /* SR_GRINDTEST: a racer the AI drives is heard too */
    if (all < 0) all = getenv("SR_GRINDTEST") != NULL;
    for (int i = 0; i < 8; i++) {
        const uint32_t n = shoes_shock_count(GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE);
        if (n != v[i].seen) { v[i].seen = n; if (n && (all || mine(i))) v[i].at = 0; }
        if (v[i].at >= BOOM_LEN || ld32(GAME_MENU_FLAG)) continue;
        any = 1;
        for (unsigned k = 0; k < frames && v[i].at < BOOM_LEN; k++, v[i].at++)
            for (int c = 0; c < 2; c++) {
                float x = (float)lr[2 * k + c] + (float)g_boom[v[i].at] * volume;
                const float over = fabsf(x) - 28000.0f;
                if (over > 0) x = copysignf(28000.0f + 4767.0f * over / (4767.0f + over), x);
                lr[2 * k + c] = (int16_t)x;
            }
    }
    return any;
}

static int boost_sfx_bank(int16_t* lr, unsigned frames, float volume);
int boost_sfx_mix(int16_t* lr, unsigned frames, float volume) {
    const float effects = (float)g_settings.vol_effects * .01f;
    const int own = boost_sfx_bank(lr, frames, volume);  /* first: the boom's soft limit then covers both */
    return boom_mix(lr, frames, 1.15f * volume * effects * effects) || own;
}

static int boost_sfx_bank(int16_t* lr, unsigned frames, float volume) {
    if (bank_ready < 0) {
        const char *e = getenv("SR_BOOSTSFX");
        g_log = getenv("SR_BOOSTSFX_LOG") != NULL;
        bank_ready = (!e || strcmp(e, "off")) && read_boost_bank();
    }
    if (bank_ready) {
        float effects = g_settings.vol_effects * .01f;
        return shared_boost(lr, frames, volume * effects * effects);
    }
    static uint32_t last_step;
    static unsigned still;  /* audio frames since the game step last moved */
    if (!ready()) {
        if (g_state == 1) memset(g_v, 0, sizeof g_v);
        return 0;
    }
    uint32_t step = ld32(STEP_COUNTER);
    if (step != last_step) { last_step = step; still = 0; } else if (still < 1000) still++;
    /* 15 frames of 5 ms: more than two game steps at 30 fps without a step = paused (or loading) */
    const int running = still < 15 && ld32(GAME_MENU_FLAG) == 0 && shoes_race_started();
    int any = 0;
    for (int i = 0; i < 8; i++) {
        uint32_t racer = GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE;
        int boost = running && mine(i) && (ld32(racer + R_FLAGS) & F_BOOST) != 0;
        {   /* SR_BOOSTSFX_TEST=<from step>:<to step> (tests): player 1's sound plays as if boosting for those steps */
            static int t0 = -1, t1;
            if (t0 < 0) { const char* e = getenv("SR_BOOSTSFX_TEST"); t0 = 0; if (e) sscanf(e, "%d:%d", &t0, &t1); }
            if (t0 && i == 0 && running && step >= (uint32_t)t0 && step < (uint32_t)t1) boost = 1;
        }
        Voice* v = &g_v[i].now;
        const int flag = (ld32(racer + R_FLAGS) & F_BOOST) != 0;
        if (boost && !g_v[i].boosting) {
            if (g_v[i].paused) {
                /* back from a pause with the same boost still on: it carries on from where it was */
                v->pos = g_v[i].paused_pos; v->gain = 0.0f; v->on = 1;
            } else {
                /* a new boost; if the last one still fades it becomes the tail (gone in 60 ms) under the new rise */
                if (v->on && v->gain > 0.0f) g_v[i].tail = *v;
                v->pos = 0; v->gain = 0.0f; v->on = 1;
            }
            if (g_log) rt_log("[boostsfx] racer %d: boost sound %s (step %u)", i, g_v[i].paused ? "resumes" : "starts", step);
            g_v[i].paused = 0;
        } else if (!boost && g_v[i].boosting) {
            /* the game stands still with the boost flag set = a pause: remember where the sound was */
            g_v[i].paused = still >= 15 && flag && mine(i) && ld32(GAME_MENU_FLAG) == 0;
            g_v[i].paused_pos = v->pos;
            if (g_log) rt_log("[boostsfx] racer %d: boost sound ends (%s, step %u)", i, g_v[i].paused ? "pause" : "boost over", step);
        }
        if (g_v[i].paused && (!flag || ld32(GAME_MENU_FLAG) != 0)) g_v[i].paused = 0;  /* quit or restarted from the pause */
        g_v[i].boosting = boost;
        if (v->on || g_v[i].tail.on) any = 1;
        render(&g_v[i].tail, 0.0f, 0.0f, FADE_TAIL, lr, frames, volume);
        render(v, boost ? 1.0f : 0.0f, v->pos > 2000 ? RESUME_IN : FADE_IN, FADE_OUT, lr, frames, volume);
    }
    return any;
}

#include "air_shoe_audio.h"
