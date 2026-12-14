/* Local game-thread mixer extension. Two overlapping tails at most per racer,
 * plus a quiet wind bed with its own source-sample loop. No guest writes. */
#include <math.h>
#include "gear_icon.h"

typedef struct {
    float pos, level, pan;
    int sample, active;
} JetVoice;
typedef struct {
    JetVoice hit[2], wind;
    uint32_t step, last_hit, rng;
    int skating, boost, next;
    float cue, gain;
} JetAudio;
static JetAudio jet_audio[8];

void jet_audio_step(int seat, uint32_t step, float phase, float stride_delta, float gain, int skate, int boost) {
    const JetProfile* p = gear_jet_profile();
    if (!p || (unsigned)seat >= 8) return;
    JetAudio* a = &jet_audio[seat];
    if (a->step == step) return; /* repeated views of the same pose */
    static int trace = -1, ai;
    if (trace < 0) {
        trace = getenv("SR_JET_TRACE") != NULL;
        ai = getenv("SR_JET_TEST_AI") != NULL;
    }
    if (!mine(seat) && !(ai && !seat && !netplay_in_session())) skate = boost = 0;
    uint32_t dt = step - a->step;
    if (dt > 6) memset(a, 0, sizeof *a);
    a->step = step;
    a->gain = gain;
    if (bank_ready == 1) boost = 0; /* shared wind replaces the legacy bed */
    a->boost = boost;
    if (boost && !a->wind.active) a->wind = (JetVoice){.sample=2, .active=1};
    /* Both attacks swell for ~0.3 s. Advance their onset in stride space,
     * not by a fixed number of display frames. A and B are variations. */
    float cue = phase + fminf(.32f, stride_delta*18);
    cue -= floorf(cue);
    float travel = cue - a->cue;
    if (travel < 0) travel += 1;
    if (skate && a->skating && travel > 0 && travel < .25f && step - a->last_hit >= 12) {
        for (int side = 0; side < 2; ++side) {
            float until = p->contact[side] - a->cue;
            if (until <= 0) until += 1;
            if (until > travel) continue;
            a->rng = a->rng * 1664525u + 1013904223u + (unsigned)seat;
            int pick = a->rng >> 31;
            a->hit[a->next] = (JetVoice){.pan=side ? .10f : -.10f, .sample=pick, .active=1};
            a->next ^= 1;
            a->last_hit = step;
            if (trace) rt_log("[jets] P%d step %u push %d variation %d phase %.3f", seat+1, step, side, pick, phase);
            break;
        }
    }
    a->cue = cue;
    a->skating = skate;
}

static void mix_jet_voice(JetVoice* v, const JetSample* s, float target, int16_t* lr, unsigned frames, float volume) {
    const float advance = (float)s->rate / RATE;
    for (unsigned i = 0; i < frames && v->active; ++i) {
        float inc = target > v->level ? .0010f : -.00042f;
        v->level = inc > 0 ? fminf(target, v->level+inc) : fmaxf(target, v->level+inc);
        if (v->level <= 0) { v->active = 0; break; }
        unsigned k = (unsigned)v->pos, next = k+1;
        if (s->end && next >= s->end) next = s->start;
        float wave = s->pcm[k] + (v->pos-k)*((next < s->count ? s->pcm[next] : 0) - s->pcm[k]);
        float sample = wave * v->level * volume;
        for (int c = 0; c < 2; ++c) {
            int j = 2*i+c;
            float sum = lr[j] + sample*(c ? 1+v->pan : 1-v->pan);
            lr[j] = (int16_t)fmaxf(-32768, fminf(32767, sum));
        }
        v->pos += advance;
        if (s->end && v->pos >= s->end) v->pos -= s->end - s->start;
        if (v->pos >= s->count) v->active = 0;
    }
}

int jet_audio_mix(int16_t* lr, unsigned frames, float volume) {
    const JetProfile* p = gear_jet_profile();
    if (!p) return 0;
    static uint32_t previous, still;
    uint32_t step = ld32(STEP_COUNTER);
    if (step != previous) { previous = step; still = 0; }
    else if (still < 100) ++still;
    int race = !ld32(GAME_MENU_FLAG) && shoes_race_started() && ld32(GAME_RACE_PHASE) != GAME_RACE_FINISHED;
    int active = 0;
    for (int i = 0; i < 8; ++i) {
        JetAudio* a = &jet_audio[i];
        int live = race && still < 15 && step - a->step <= 4;
        if (!live) a->skating = a->boost = 0;
        for (int k = 0; k < 3; ++k) {
            JetVoice* v = k == 2 ? &a->wind : &a->hit[k];
            if (!v->active) continue;
            float level = k == 2 ? (a->boost ? .085f : 0) : (a->skating ? .34f*a->gain : 0);
            mix_jet_voice(v, &p->sound[v->sample], level, lr, frames, volume);
            active = 1;
        }
    }
    return active;
}
