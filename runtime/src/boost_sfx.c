/* The custom boost sound (user, 2026-12-10): a rise in pitch when a boost starts, a steady loop for as long as the
 * boost lasts (a held boost goes on until the button is released or the air runs out), and a quick fade when it ends
 * for any reason. It plays on top of the game's own boost sound, for the players of this device only.
 *
 * Everything here is host sound only. The game still asks for its own sound and plays it in its own mix (so online
 * peers stay equal, with or without this file and at any volume); ax.c leaves that one voice out of the host's copy
 * (ax_voice_watch) and this file adds the custom sound on top (audio_frame, audio_out.c).
 *
 * The sound is the local file boost-sound.rrsnd next to the game (tools/make_boost_sound.py makes it from a WAV:
 * "RSND", version 1, rate, frames, loop_start, loop_end, mono PCM16). Without the file, or with the option off, the
 * game's own sound plays as always.
 *
 * It follows the racer's state, not the sound request: boost flag (+0xA28 bit 0x400) set = playing. Per racer there
 * is one voice and one "tail" (the previous instance fading out), so a new boost right after another never stacks
 * two full sounds: the old one is gone within 60 ms while the new rise starts. A pause (the game step stands still)
 * and the end of the race fade it out as well; after a pause a boost that is still on comes back in its loop.
 * SR_BOOSTSFX=off disables it, SR_BOOSTSFX_LOG=1 logs starts and ends, SR_BOOSTSFX_TEST=<from>:<to> holds player 1's
 * sound on for those game steps (tests of the loop). */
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
static uint32_t g_frames, g_loop0, g_loop1;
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
    if (ok) { g_frames = h[3]; g_loop0 = h[4]; g_loop1 = h[5]; }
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

int boost_sfx_mix(int16_t* lr, unsigned frames, float volume) {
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
