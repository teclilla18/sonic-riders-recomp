/* The engine of an added bike (bike_gear.c; the maintainer's plan, 2026-12-29): a six-speed gearbox that listens to the race and never touches it.
 * Game side, once a step: speed, boost, air ... -> gear, the engine's turns a second, how hard it pulls. Sound side: the loops of engine.txt
 * (tools/bike_engine.py: one motorcycle recorded at rest and at five speeds) run on one crank, so two of them can be mixed stroke on stroke. */
#ifndef BIKE_ENGINE_H
#define BIKE_ENGINE_H
#include <math.h>
#include <stdint.h>
enum { ENGINE_LOOPS = 8, ENGINE_GEARS = 6 };
typedef struct { const float* s; int n, turn; float rate; } EngineLoop;     /* samples, samples a turn, turns a second as recorded */
typedef struct { float kmh, throttle; int boost, air, drift, grid, ride; } EngineInput;  /* throttle: held at the start line, 0..1; grid: waiting there; ride: 0 = nobody moves him (a crash, a finish) */
typedef struct { int gear, shift, rest, blip, was_boost; float turns, load, pace, flare, cut, idle; uint32_t seed; } EngineState;
typedef struct { double crank; float turns, load, cut, low, low2, waver, to, knock; uint32_t seed; int turned; } EngineVoice;

#define ENGINE_IDLE 10.5f   /* turns a second (one turn = all the strokes) */
#define ENGINE_SHIFT 108.0f  /* there the next gear comes in ... */
#define ENGINE_MOST 165.0f  /* ... and the last one's limit */
static const float k_engine_up[2][ENGINE_GEARS - 1] = {{60, 110, 160, 210, 260}, {65, 120, 170, 220, 275}}, k_engine_down[ENGINE_GEARS] = {0, 50, 100, 150, 200, 250};  /* km/h; the second row in a boost */

static inline float engine_turns(int gear, float kmh) { return kmh * (gear < ENGINE_GEARS - 1 ? ENGINE_SHIFT / k_engine_up[0][gear] : 150.0f / 350.0f); }
static inline float engine_chance(uint32_t* seed) { *seed = *seed * 1664525u + 1013904223u; return (float)(*seed >> 12 & 4095u) / 4095.0f; }
static inline int engine_gear(int gear, float kmh, int boost) {
    while (gear < ENGINE_GEARS - 1 && kmh > k_engine_up[boost != 0][gear]) gear++;
    while (gear > 0 && kmh < k_engine_down[gear]) gear--;
    return gear;
}
static void engine_start(EngineState* e, float kmh) {
    const uint32_t seed = e->seed + 77u;
    *e = (EngineState){.turns = ENGINE_IDLE, .pace = kmh, .cut = 1.0f, .idle = 150.0f, .seed = seed};
    e->gear = engine_gear(0, kmh, 0);
}
static void engine_step(EngineState* e, const EngineInput* in, float n) {  /* n = game steps, 60 a second */
    const float kmh = in->kmh < 0 ? 0 : in->kmh, more = kmh - e->pace;
    e->pace += more * (1.0f - powf(0.90f, n));
    if (e->shift > 0) e->shift -= (int)n;
    else if (e->rest > 0) e->rest -= (int)n;
    else if (!in->air) {  /* after a jump or a crash straight into the gear that fits, not one after the other */
        const int gear = engine_gear(e->gear, kmh, in->boost);
        if (gear != e->gear) {
            e->blip = gear < e->gear && kmh > 20.0f ? 8 : 0;
            e->shift = gear > e->gear ? (in->boost ? 5 : 7) : 6;
            e->rest = 12;
            e->gear = gear;
        }
    }
    if (in->boost && !e->was_boost) e->flare = 1.0f;  /* one surge, not again while the boost is only renewed */
    e->was_boost = in->boost;
    e->flare *= powf(0.92f, n);
    float want = engine_turns(e->gear, kmh), load;
    if (in->grid) {       /* idling, a small rev now and then, and what the player does with the throttle */
        e->idle -= n;
        if (e->idle < -14.0f) e->idle = 110.0f + 260.0f * engine_chance(&e->seed);
        const float t = in->throttle > (e->idle < 0 ? 0.32f : 0.0f) ? in->throttle : e->idle < 0 ? 0.32f : 0.0f;
        want = ENGINE_IDLE + 46.0f * t;
        load = 0.10f + 0.60f * t;
    } else if (in->air) { /* the rear wheel runs free */
        want *= 1.05f;
        load = in->boost ? 0.70f : 0.30f;
    } else if (in->boost) load = 1.0f;
    else if (!in->ride) load = 0.10f;
    else if (more > 0.8f) load = 0.85f;
    else if (more < -2.5f) load = 0.06f;  /* the engine brakes */
    else load = kmh < 6.0f ? 0.10f : 0.50f;
    if (in->drift && !in->boost && !in->air) load = 0.55f + 0.35f * engine_chance(&e->seed);
    if (e->blip > 0) { e->blip -= (int)n; load = load > 0.8f ? load : 0.8f; }
    if (e->gear == 0 && !in->grid) {      /* the clutch: it revs before the bike has caught up */
        const float slip = ENGINE_IDLE + (kmh > 4.0f || in->boost ? 26.0f * load : 0.0f);
        if (want < slip) want = slip;
    }
    /* wide open it screams at any speed: a slow level 1 boost has its high note too, a faster one climbs on from there (user, 2026-12-29) */
    if (in->boost && !in->grid) {         /* and it moves with him: up as he gains speed, down as he loses it (user, same day; 148 + was too high) */
        const float gain = more > 11.0f ? 11.0f : more < -14.0f ? -14.0f : more;
        want = 98.0f + 0.30f * (want - 70.0f) + 0.10f * kmh + gain;
    }
    want *= 1.0f + 0.07f * e->flare;
    if (want < ENGINE_IDLE) want = ENGINE_IDLE;
    if (want > ENGINE_MOST) want = ENGINE_MOST;
    e->turns += (want - e->turns) * (1.0f - powf(e->shift > 0 ? 0.62f : in->grid ? 0.88f : 0.80f, n));
    e->load += (load - e->load) * (1.0f - powf(load > e->load ? 0.72f : 0.88f, n));
    const float cut = e->shift > 0 && e->blip <= 0 ? 0.30f : 1.0f;
    e->cut += (cut - e->cut) * (1.0f - powf(0.45f, n));
}

/* one sample at 32 kHz */
static float engine_loop(const EngineLoop* l, int turn, float part) {
    const double at = (double)(turn % (l->n / l->turn)) * l->turn + (double)part * l->turn;
    const int a = (int)at < l->n ? (int)at : 0, b = a + 1 < l->n ? a + 1 : 0;
    return l->s[a] + (l->s[b] - l->s[a]) * (float)(at - (int)at);
}
static float engine_sample(const EngineLoop* l, int loops, EngineVoice* v, float turns, float load, float cut) {
    v->turns += (turns - v->turns) * 0.0016f;
    v->load += (load - v->load) * 0.0012f;
    v->cut += (cut - v->cut) * 0.0025f;
    if (fabsf(v->to - v->waver) < 0.0006f) v->to = (engine_chance(&v->seed) - 0.5f) * 0.020f;  /* no engine turns quite evenly, nor twice the same way */
    v->waver += (v->to - v->waver) * 0.00015f;
    const float f = v->turns * (1.0f + v->waver);
    v->crank += f / 32000.0f;
    if (v->crank > 1e6) v->crank -= 1e6;
    const int turn = (int)v->crank;
    if (turn != v->turned) { v->turned = turn; v->knock = engine_chance(&v->seed); }
    int i = 0;
    while (i < loops - 1 && f >= l[i + 1].rate) i++;
    const int next = i + 1 < loops ? i + 1 : i;
    float u = next > i ? (f - l[i].rate) / (l[next].rate - l[i].rate) : 0.0f, y = 0.0f;
    u = u < 0 ? 0 : u > 1 ? 1 : u;
    u = u * u * (3 - 2 * u);
    for (int k = i; k <= next; k++) {
        const float w = next == i ? 1.0f : cosf((k == i ? u : 1.0f - u) * 1.5707963f);
        if (w < 0.001f) continue;
        y += w * engine_loop(&l[k], turn, (float)(v->crank - turn));
    }
    /* far above its recordings the engine would turn thin: the same loop at half the turns gives it its chest back */
    const float over = (f - 1.15f * l[loops - 1].rate) / (0.9f * l[loops - 1].rate);
    if (over > 0) y = y * 0.92f + (over < 1 ? over : 1.0f) * 0.55f * engine_loop(&l[loops - 1], turn / 2, (float)((v->crank - turn) + (turn & 1)) * 0.5f);
    /* under load open and rough; off the throttle dull, with a stroke missing here and there */
    const float d = v->load, open = 1.0f - expf(-6.2832f * (1000.0f + 9200.0f * d * sqrtf(d)) / 32000.0f);
    v->low += (y - v->low) * open;
    v->low2 += (v->low - v->low2) * (open + (1.0f - open) * d);
    y = v->low2;
    if (d < 0.25f && f > 30.0f) y *= 1.0f + (0.25f - d) * 3.2f * (v->knock - 0.5f);
    const float drive = 1.6f + 3.0f * d;
    return tanhf(y * drive) * (0.64f + 0.20f * d) * v->cut;
}
#endif
