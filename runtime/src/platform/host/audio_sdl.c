/* Desktop and Android audio output at the game's 32 kHz stereo.
 *
 * The game makes its sound on its own clock (the AI clock in dsp.c, ~5 ms blocks) and the sound card plays on
 * another, so the two drift apart and the game's blocks arrive in bursts after a hitch. This file keeps a small,
 * steady buffer between them (idea from studying another GameCube recomp, implemented here from scratch):
 *  - the device pulls from our own ring buffer (SDL callback) and plays it slightly faster or slower (at most
 *    0.5 %, inaudible) so the buffer stays near its target (40 ms on PC, 60 ms on Android);
 *  - if the buffer runs dry, the last bit fades out and the output waits until the buffer is back at the target:
 *    one short gap instead of a long run of crackles;
 *  - if the buffer grows past target + 120 ms (a burst after a hitch), the oldest part is dropped with a short
 *    fade-in, instead of throwing away the whole queue (the old behaviour, an audible jump).
 * SR_AUDIO_MS=<ms> changes the target (10-200). SR_AUDIO_LOG=1 writes one line per second (buffer level, speed,
 * gaps, drops). SR_AUDIO_OLD=1 plays the ring the way the old SDL queue did (no speed nudge, no refill, the whole
 * buffer cleared above 120 ms; for comparisons, with the same counters). SR_NOAUDIO=1 disables the device. */
#include <SDL.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>

#include "runtime.h"
#include "online_boot.h"

#define RATE       32000
#define RING       16384u           /* frames (~0.5 s), a power of two */
#define RING_MASK  (RING - 1u)
#define FADE       64               /* frames (2 ms) of fade-in after a gap or a drop */
#define MAX_SPEED  0.005            /* +-0.5 % playback speed */
#ifdef __ANDROID__
#define TARGET_MS  60
#else
#define TARGET_MS  40
#endif

static SDL_AudioDeviceID g_dev;
static int g_tried;
static int g_closed;
static int g_old;                   /* SR_AUDIO_OLD=1: behave like the old SDL queue */
static int g_log;                   /* SR_AUDIO_LOG=1 */
static once_flag g_lock_once = ONCE_FLAG_INIT;
static mtx_t g_audio_lock;
static void audio_lock_init(void) { mtx_init(&g_audio_lock, mtx_plain); }

/* ring buffer: written by platform_audio_push, read by the device callback, both under SDL_LockAudioDevice */
static int16_t g_ring[RING * 2];
static uint64_t g_wr, g_rd;         /* frames written / read (g_rd = whole part of the read position) */
static double g_frac;               /* fractional part of the read position */
static double g_ema;                /* smoothed buffer error, -1..1 */
static unsigned g_target, g_max;    /* frames */
static int g_refill = 1;            /* waiting for the buffer to reach the target (start, after a gap) */
static int g_fade;                  /* frames of fade-in left */
static double g_speed;              /* the last playback speed (log) */
static struct { unsigned starves, drops, minf, maxf, silent; } g_st = {0, 0, ~0u, 0, 0};

static void SDLCALL audio_cb(void* ud, Uint8* stream, int len) {
    (void)ud;
    int16_t* out = (int16_t*)stream;
    int n = len / 4;
    uint64_t avail = g_wr - g_rd;
    if (avail < g_st.minf) g_st.minf = (unsigned)avail;
    if (avail > g_st.maxf) g_st.maxf = (unsigned)avail;
    if (g_old) {  /* the old SDL queue: whatever is there, at speed 1, silence for the rest */
        unsigned k = avail < (uint64_t)n ? (unsigned)avail : (unsigned)n;
        for (unsigned i = 0; i < k; i++) {
            out[i * 2] = g_ring[((g_rd + i) & RING_MASK) * 2];
            out[i * 2 + 1] = g_ring[((g_rd + i) & RING_MASK) * 2 + 1];
        }
        if (k < (unsigned)n) {
            memset(out + k * 2, 0, (size_t)(n - k) * 4);
            if (k) g_st.starves++; else g_st.silent++;
        }
        g_rd += k;
        g_speed = 1.0;
        return;
    }
    if (g_refill) {
        if (avail < g_target) { memset(stream, 0, (size_t)len); g_st.silent++; return; }
        g_refill = 0;
        g_fade = FADE;
    }
    double err = ((double)avail - g_target) / g_target;
    if (err > 1) err = 1;
    if (err < -1) err = -1;
    g_ema += (err - g_ema) * 0.05;  /* ~20 callbacks (~0.3 s) */
    double speed = 1.0 + MAX_SPEED * g_ema;
    g_speed = speed;
    /* not enough for this callback (+2 frames for the interpolation): fade out what is there, then refill */
    int starve = (double)avail < n * speed + 2;
    int ramp = starve ? (int)(((double)avail - 2) / speed) : 0;
    if (ramp < 1) ramp = 1;
    for (int i = 0; i < n; i++) {
        if (g_rd + 1 >= g_wr || (starve && i >= ramp)) {
            memset(out + i * 2, 0, (size_t)(n - i) * 4);
            break;
        }
        const int16_t* a = &g_ring[(g_rd & RING_MASK) * 2];
        const int16_t* b = &g_ring[((g_rd + 1) & RING_MASK) * 2];
        double g = 1.0;
        if (starve) g = (double)(ramp - i) / ramp;
        else if (g_fade > 0) g = 1.0 - (double)g_fade-- / FADE;
        for (int c = 0; c < 2; c++) {
            double s = (a[c] + (b[c] - a[c]) * g_frac) * g;
            out[i * 2 + c] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
        }
        g_frac += speed;
        while (g_frac >= 1.0) { g_frac -= 1.0; g_rd++; }
    }
    if (starve) { g_refill = 1; g_st.starves++; }
}

/* SR_AUDIO_LOG: one line per second of pushed audio (called with g_audio_lock held) */
static void audio_log_second(unsigned frames) {
    static unsigned acc;
    if (!g_log) return;
    acc += frames;
    if (acc < RATE) return;
    acc -= RATE;
    SDL_LockAudioDevice(g_dev);
    unsigned mn = g_st.minf == ~0u ? 0 : g_st.minf, mx = g_st.maxf;
    rt_log("[audio] %sbuffer %u-%u ms (target %u), speed %+.2f%%, gaps %u, drops %u, silent calls %u",
           g_old ? "old " : "", mn * 1000 / RATE, mx * 1000 / RATE, g_target * 1000 / RATE, (g_speed - 1.0) * 100.0,
           g_st.starves, g_st.drops, g_st.silent);
    g_st.minf = ~0u; g_st.maxf = 0; g_st.starves = g_st.drops = g_st.silent = 0;
    SDL_UnlockAudioDevice(g_dev);
}

/* The AX producer can still be finishing a mix when the render thread quits. Never let it
 * queue/open/pause a device while SDL closes it or after SDL_Quit has released audio state. */
void platform_audio_shutdown(void) {
    call_once(&g_lock_once, audio_lock_init);
    mtx_lock(&g_audio_lock);
    g_closed = 1;
    SDL_AudioDeviceID dev = g_dev;
    g_dev = 0;
    mtx_unlock(&g_audio_lock);
    if (dev) SDL_CloseAudioDevice(dev);
}

static void audio_open(void) {
    if (getenv("SR_NOAUDIO") || getenv("SR_HEADLESS") || !SDL_WasInit(SDL_INIT_AUDIO)) return;
    g_old = getenv("SR_AUDIO_OLD") != NULL;
    g_log = getenv("SR_AUDIO_LOG") != NULL;
    int ms = TARGET_MS;
    const char* e = getenv("SR_AUDIO_MS");
    if (e && atoi(e) >= 10 && atoi(e) <= 200) ms = atoi(e);
    g_target = (unsigned)(RATE * ms / 1000);
    g_max = g_target + RATE * 120 / 1000;
    SDL_AudioSpec want = {0}, have;
    want.freq = RATE;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 512;
    want.callback = audio_cb;
    g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (!g_dev) {
        rt_log("[audio] no audio device: %s", SDL_GetError());
        return;
    }
    SDL_PauseAudioDevice(g_dev, 0);
    rt_log("[audio] SDL output at %d Hz, %d-frame device buffer, %s %d ms", have.freq,
           have.samples, g_old ? "old queue (clear above 120 ms), log target" : "steady buffer", ms);
}

void platform_audio_push(const int16_t* lr, unsigned frames) {
    if (online_loading()) return; /* startup steps behind the loading screen stay quiet */
    call_once(&g_lock_once, audio_lock_init);
    mtx_lock(&g_audio_lock);
    if (g_closed) { mtx_unlock(&g_audio_lock); return; }
    if (!g_tried) { g_tried = 1; audio_open(); }
    if (!g_dev) { mtx_unlock(&g_audio_lock); return; }
    {
        if (frames > RING / 2) { lr += (frames - RING / 2) * 2; frames = RING / 2; }
        SDL_LockAudioDevice(g_dev);
        for (unsigned i = 0; i < frames; i++) {
            g_ring[((g_wr + i) & RING_MASK) * 2] = lr[i * 2];
            g_ring[((g_wr + i) & RING_MASK) * 2 + 1] = lr[i * 2 + 1];
        }
        if (g_old && g_wr - g_rd > (uint64_t)RATE * 120 / 1000) {  /* the old queue was cleared before the push */
            g_rd = g_wr;
            g_st.drops++;
        }
        g_wr += frames;
        if (!g_old && g_wr - g_rd > g_max) {  /* a burst: keep the newest `target`, fade back in */
            g_rd = g_wr - g_target;
            g_frac = 0;
            g_fade = FADE;
            g_st.drops++;
        }
        SDL_UnlockAudioDevice(g_dev);
    }
    audio_log_second(frames);
    mtx_unlock(&g_audio_lock);
}

void platform_audio_pause(int on) {
    call_once(&g_lock_once, audio_lock_init);
    mtx_lock(&g_audio_lock);
    if (!g_dev) { mtx_unlock(&g_audio_lock); return; }
    if (on) {
        SDL_LockAudioDevice(g_dev);
        g_rd = g_wr;
        g_frac = 0;
        g_ema = 0;
        g_refill = 1;
        SDL_UnlockAudioDevice(g_dev);
    }
    SDL_PauseAudioDevice(g_dev, on);
    mtx_unlock(&g_audio_lock);
}
