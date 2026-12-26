/* Local RBS1 cue player. Included by boost_sfx.c on the AX mixer thread.
 * A cursor is measured in source frames times RATE, so loop rounding never
 * accumulates, even for 44.1 kHz material played at 32 kHz. */
#include <math.h>
int shoes_racer_on(uint32_t racer);
int shadow_shoes_racer(uint32_t racer);
int shoes_grind_boosting(uint32_t racer);
int char_slots_gear_boost(uint32_t racer);  /* char_slots.c: an added gear with boost = running-gear */

enum { BODY, RISE, WIND, SWEEP, IMPACT, AIR, LAYERS };
typedef struct {
    uint32_t hz, frames, start, end, channels;
    int16_t *pcm;
} BoostLayer;
static BoostLayer layers[LAYERS];
static int bank_ready = -1;

static int read_boost_bank(void) {
    FILE *f = fopen("shoes-boost.rrsnd", "rb");
    if (!f) return 0;
    char tag[4];
    int ok = fread(tag, 1, 4, f) == 4 && !memcmp(tag, "RBS1", 4);
    for (int j = 0; j < LAYERS && ok; ++j) {
        uint32_t h[5];
        if (fread(h, sizeof h, 1, f) != 1) { ok = 0; break; }
        BoostLayer *s = &layers[j];
        *s = (BoostLayer){h[0], h[1], h[2], h[3], h[4], NULL};
        ok = s->hz >= 16000 && s->hz <= 48000 && s->frames >= 256 && s->frames <= 480000 &&
             s->channels == (j == IMPACT ? 1u : 2u) &&
             ((j == BODY || j == WIND) ? s->end <= s->frames && s->start < s->end &&
               s->end - s->start >= 256 : !s->start && !s->end);
        if (ok) {
            size_t count = s->frames * s->channels;
            s->pcm = malloc(count * sizeof(int16_t));
            ok = s->pcm && fread(s->pcm, sizeof(int16_t), count, f) == count;
        }
    }
    ok = ok && fgetc(f) == EOF;
    fclose(f);
    if (!ok) for (int j = 0; j < LAYERS; ++j) {
        free(layers[j].pcm);
        layers[j].pcm = NULL;
    }
    rt_log("[shoe-boost] local bank %s", ok ? "ready" : "invalid, using previous audio");
    return ok;
}

typedef struct { float drive, wind, onset; } BoostMix;
static const BoostMix ground_mix = {1, 1, 1}, super_mix = {1.04f, 1.08f, .94f};

static const BoostMix *shoe_mix(uint32_t r) {
    if (shoes_racer_on(r) || shadow_shoes_racer(r) || char_slots_gear_boost(r)) return &ground_mix;
    if (super_shadow_racer(r) || (ld8(r + GAME_RACER_CHARACTER) == GAME_CHAR_SUPER_SONIC &&
        ld8(r + GAME_RACER_GEAR) == GAME_GEAR_CHAOS_EMERALD)) return &super_mix;
    return NULL;
}

typedef struct {
    const BoostMix *mix;
    uint64_t cursor[LAYERS];
    unsigned age;
    float level, air;
    int aerial;
} BoostPlay;
typedef struct { BoostPlay now, tail; int active, paused, can_resume, missing; uint32_t stopped; } BoostSeat;
static BoostSeat seat_mix[8];

static void play_boost(BoostPlay *v, int active, int air, float release, float *bus, unsigned frames) {
    if (!v->mix) return;
    for (unsigned n = 0; n < frames; ++n) {
        v->level = active ? fminf(1, v->level + FADE_IN) : v->level - release;
        if (v->level <= 0) { v->mix = NULL; break; }
        v->air += ((float)air - v->air) * .0006f;
        /* Fade up the delayed body underneath the initial non-looping sweep. */
        float body = fminf(1, v->age / (RATE * 1.15f));
        float drive = v->mix->drive * (1 - .34f*v->air);
        float gain[LAYERS] = {
            .48f * body * drive, .32f * drive, (.19f + .105f*v->air) * v->mix->wind,
            v->aerial ? 0 : .42f*v->mix->onset, v->aerial ? 0 : .39f*v->mix->onset,
            v->aerial ? .49f*v->mix->onset : 0
        };
        if (v->age < RATE*2) ++v->age;
        for (int j = 0; j < LAYERS; ++j) {
            BoostLayer *s = &layers[j];
            if (j == BODY && v->age < RATE/2) continue;
            if ((v->aerial && (j == IMPACT || j == SWEEP)) || (!v->aerial && j == AIR)) continue;
            uint64_t pos = v->cursor[j];
            unsigned k = (unsigned)(pos / RATE);
            if (k >= s->frames) continue;
            unsigned next = s->end && k+1 == s->end ? s->start : k+1;
            float u = (pos % RATE) * (1.f / RATE);
            for (unsigned c = 0; c < 2; ++c) {
                unsigned ch = s->channels == 1 ? 0 : c;
                float a = s->pcm[k*s->channels+ch];
                float b = next < s->frames ? s->pcm[next*s->channels+ch] : 0;
                bus[2*n+c] += (a + u*(b-a))*gain[j]*v->level;
            }
            pos += s->hz;
            if (s->end && pos >= (uint64_t)s->end * RATE) pos -= (uint64_t)(s->end-s->start)*RATE;
            v->cursor[j] = pos;
        }
    }
}

static int shared_boost(int16_t *lr, unsigned frames, float volume) {
    static uint32_t prev, still;
    uint32_t step = ld32(STEP_COUNTER);
    if (step != prev) { prev = step; still = 0; } else if (still < 100) ++still;
    int race = !ld32(GAME_MENU_FLAG) && shoes_race_started() && ld32(GAME_RACE_PHASE) != GAME_RACE_FINISHED;
    int any = 0;
    static float bus[4096];
    if (frames > 2048) return 0;
    memset(bus, 0, frames*2*sizeof(float));
    for (int i = 0; i < 8; ++i) {
        BoostSeat *seat = &seat_mix[i];
        uint32_t r = GAME_PLAYERS + GAME_PLAYER_SIZE*(unsigned)i;
        int state = ld8(r + 0x1034u), air = state >= 6 && state <= 13;
        const BoostMix *mix = race && mine(i) && (((ld32(r+R_FLAGS) & F_BOOST) && (state == 5 || air)) ||
                                                   shoes_grind_boosting(r)) ? shoe_mix(r) : NULL;
        /* AX sometimes reads a partially updated racer during the same
         * game step. Confirm loss for three 5 ms blocks before release. */
        if (mix) seat->missing = 0;
        else if (seat->active && ++seat->missing < 3) mix = seat->now.mix;
        int active = mix && still < 15;
        /* A short interruption during a camera/ownership or flight handoff
         * can leave the same boost fading for a few AX blocks. Reuse its
         * cursor instead of playing another attack. Long gaps discard the cursor. */
        if (step - seat->stopped > 3 || !seat->now.mix)
            seat->can_resume = 0;
        if (!mix || mix != seat->now.mix) seat->paused = 0;
        if (seat->active && (!active || seat->now.mix != mix)) {
            seat->paused = mix == seat->now.mix && still >= 15;
            if (seat->paused) {
                seat->tail = seat->now;
                seat->now.level = 0;
            }
            seat->stopped = step;
            seat->can_resume = !seat->paused;
            seat->active = 0;
            if (g_log) rt_log("[shoe-boost] P%d stop %u pause %d state %d race %d", i+1, step, seat->paused, state, race);
        }
        if (active && !seat->active) {
            int resume = seat->paused || (seat->can_resume && mix == seat->now.mix);
            if (!resume) {
                if (seat->now.level > 0) seat->tail = seat->now;
                seat->now = (BoostPlay){.mix=mix, .aerial=air, .air=(float)air};
            }
            if (g_log) rt_log("[shoe-boost] P%d %s %u super %d air %d", i+1,
                              resume ? "resume" : "start", step, mix == &super_mix, air);
            seat->can_resume = 0;
            seat->active = 1;
            seat->paused = 0;
        }
        if (!seat->now.mix && !seat->tail.mix) continue;
        any = 1;
        play_boost(&seat->tail, 0, air, FADE_TAIL, bus, frames);
        if (!seat->paused) play_boost(&seat->now, active, air, FADE_OUT, bus, frames);
    }
    if (any) for (unsigned j = 0; j < frames*2; ++j) {
        if (bus[j] == 0 || volume <= 0) continue;
        float x = lr[j] + volume*bus[j];
        float over = fabsf(x)-28000;
        if (over > 0) x = copysignf(28000 + 4767*over/(4767+over), x);
        lr[j] = (int16_t)x;
    }
    return any;
}
