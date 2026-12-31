/* Tails' Cyclone in the air (gear.ini kind = bike with a machine.rrmech; user, 2026-12-30: "let him boost while airborne in any situation, even off a ramp and doing tricks;
 * it should fly like a plane"). As in Sonic Frontiers the boost button in the air makes the machine fly for as long as it is held and there is air left:
 * the stick turns it (it banks), back is up, forward down; let go and it falls. A new press, not the boost he came off the road with, so tricks stay what
 * they are until he asks for it. He stays in the game's own jump (state 6), so walls, landing and falling off the course are the game's.
 * It belongs to the gear, it is no special ability: no bar, nothing to choose. People only, also in online rooms. SR_CYCFLY=<stick x>,<stick y> (tests): held whenever he has been in the air for a while, -100 to 100. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "game_addrs.h"
#include "runtime.h"
#include "same_math.h"

enum { R_POS = 0x1E4, R_YAW = 0x1F4, R_SPEED = 0xAAC, R_STATE = 0x1034, STEP = 0x8021BB64 };
int shoes_race_started(void);
int netplay_ss_copy(uint32_t racer);  /* statesync.inc: 1 = another machine decides about this racer, ours only shows it */
void f_818D1AAC(Cpu* c);              /* a racer's state: r3 racer, r4 state */
static float rf(uint32_t a) { return u32_as_f32(ld32(a)); }
static void wf(uint32_t a, float v) { uint32_t w; memcpy(&w, &v, 4); st32(a, w); }
static void get3(uint32_t a, float o[3]) { for (uint32_t k = 0; k < 3; k++) o[k] = rf(a + 4 * k); }
static void put3(uint32_t a, const float v[3]) { for (uint32_t k = 0; k < 3; k++) wf(a + 4 * k, v[k]); }
static float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static int guest(uint32_t a) { return a >= 0x80000000u && a < 0x81800000u; }
static int env_int(const char* name) { const char* e = getenv(name); return e ? atoi(e) : 0; }
static int seat_of(uint32_t racer) {
    const uint32_t d = racer - GAME_PLAYERS;
    return d < 8u * GAME_PLAYER_SIZE && d % GAME_PLAYER_SIZE == 0 ? (int)(d / GAME_PLAYER_SIZE) : -1;
}
#include "road_under.h"

static const struct { float top, dive, climb, up, pitch, turn, high, start, step; } k_fly = {
    210.0f, 236.0f, 176.0f,                                  /* km/h: level, straight down, straight up */
    0.62f, 0.050f, 0.023f,                                   /* radians at most, of the way there a step; radians a step */
    26.0f, 0.06f, 1.0f / 400.0f};                            /* units over the road at most; of the tank to begin, a step */
/* What the flight has to remember lies in the racer's own record, in seven words no code of the game touches: so every machine of a room has it, a
 * race on state sync sends it with the racer (statesync.inc), and the checksum of a room in step covers it (user, 2026-12-30: "I want cyclone to fly
 * online too"). A racer's machine decides, the others show: netplay_ss_copy. Cleared with the record at the start of a race. */
enum { F_BITS = 0xC38 /* and the steps in the air << 16 */, F_PITCH = 0xC3C, F_BANK = 0xC40, F_YAW = 0xC44, F_ROOF = 0xC48, F_KMH = 0xC4C, F_SINCE = 0xC50 };
enum { ON = 1, B_WAS = 2, FLEW = 4, HOP = 8, A_WAS = 16 };
typedef struct { uint32_t bits, wait, since; float pitch, bank, yaw, roof, kmh; } Fly;
static void fly_get(uint32_t r, Fly* f) {
    const uint32_t w = ld32(r + F_BITS);
    f->bits = w & 0xFFFFu; f->wait = w >> 16; f->since = ld32(r + F_SINCE);
    f->pitch = rf(r + F_PITCH); f->bank = rf(r + F_BANK); f->yaw = rf(r + F_YAW); f->roof = rf(r + F_ROOF); f->kmh = rf(r + F_KMH);
}
static void fly_put(uint32_t r, const Fly* f) {
    st32(r + F_BITS, (f->bits & 0xFFFFu) | (f->wait > 0xFFFFu ? 0xFFFFu : f->wait) << 16); st32(r + F_SINCE, f->since);
    wf(r + F_PITCH, f->pitch); wf(r + F_BANK, f->bank); wf(r + F_YAW, f->yaw); wf(r + F_ROOF, f->roof); wf(r + F_KMH, f->kmh);
}
int cyclone_flying(uint32_t racer, float* pitch, float* bank) {
    int mech_racer(uint32_t racer);
    if (pitch) *pitch = 0;
    if (bank) *bank = 0;
    if (seat_of(racer) < 0 || !mech_racer(racer)) return 0;
    const float a = rf(racer + F_PITCH), b = rf(racer + F_BANK);
    if (pitch && a > -1.0f && a < 1.0f) *pitch = a;
    if (bank && b > -1.5f && b < 1.5f) *bank = b;
    return (ld32(racer + F_BITS) & ON) != 0;
}
/* Flying brings him to places nobody lands on: a steep net with a wall before him, too steep to set off on (user, 2026-12-30: "stuck, I can't move").
 * Two seconds of trying without getting anywhere, on the ground after a flight, and he goes back to the course as whoever falls off it (state 3).
 * SR_CYCSTUCK=1 (tests): he is held where he lands. */
int cyclone_hops(uint32_t racer) { int mech_racer(uint32_t r); return seat_of(racer) >= 0 && mech_racer(racer) && (ld32(racer + F_BITS) & HOP); }  /* bike_gear.c: it stays on its feet */
static void cyclone_unstick(Cpu* c, uint32_t racer, int s, Fly* f, uint32_t state, int tries) {
    static struct { float at[3]; uint32_t n, last; } o[8];
    static int hold = -1;
    if (hold < 0) hold = env_int("SR_CYCSTUCK") > 0;
    const uint32_t step = ld32(STEP);
    float p[3];
    get3(racer + R_POS, p);
    const float d[3] = {p[0] - o[s].at[0], p[1] - o[s].at[1], p[2] - o[s].at[2]};
    const int ground = state == 5u || state == 25u;
    if (step - o[s].last > 30u || !(f->bits & FLEW) || !ground || (dot3(d, d) > 2.25f && !hold)) { memcpy(o[s].at, p, sizeof p); o[s].n = 0; o[s].last = step; return; }
    o[s].last = step;
    if (hold) { put3(racer + R_POS, o[s].at); wf(racer + R_SPEED, 0.0f); tries = 1; }
    if (!tries || ++o[s].n < 120u) return;
    o[s].n = 0;
    f->bits &= ~(uint32_t)FLEW;
    rt_log("[cyclone] step %u: player %d got nowhere at %.0f %.0f %.0f (state %u): back to the course", step, s + 1, p[0], p[1], p[2], state);
    Cpu t = *c;
    t.r[1] -= 0x200u;
    t.r[3] = racer; t.r[4] = 3u;
    f_818D1AAC(&t);
}
/* The game feels for capsules and rings at the wheels; who flies aims with the body, two units higher, and went right through them (user, 2026-12-30). A ring
 * just ahead at the body's height lifts him onto it. A capsule draws him in from any side, as wide as its glass and the machine together: up, down and
 * across, over the last steps before it (only upwards was not enough: user, 2026-12-30). Returns how fast he has to rise, *across = how far to the side. */
static float cyclone_reach(const float p[3], float yaw, float speed, float* across) {
    const uint32_t head = ld32(0x8021C30Cu);
    uint32_t t = guest(head) ? ld32(head + 8u) : 0;
    float best = 1e9f, up = 0.0f;
    *across = 0.0f;
    speed = fmaxf(speed, 0.3f);
    for (int k = 0; k < 4096 && guest(t) && t != head; k++, t = ld32(t + 8u)) {
        const uint32_t fn = ld32(t), work = ld32(t + 0x10u);
        const int cap = fn == 0x8188043Cu;
        if ((!cap && fn != 0x81848604u) || ld8(t + 0x14u) != 3u || !guest(work)) continue;
        float q[3];
        get3(work, q);
        const float x = q[0] - p[0], y = q[1] - (p[1] + 0.7f), z = q[2] - p[2], on = x * sm_sin(yaw) + z * sm_cos(yaw), side = x * sm_cos(yaw) - z * sm_sin(yaw);
        const float off = on + 6.0f * fabsf(side) + 2.0f * fabsf(y);   /* of a row side by side: the one he aims at */
        if (!(on > 0.0f && on < 24.0f) || off > best) continue;
        if (cap ? fabsf(side) > 5.0f || y < -6.0f || y > 5.0f : on > 14.0f || fabsf(side) > 2.6f || y < 0.3f || y > 3.4f) continue;
        const float steps = fmaxf(2.0f, on / speed - 2.0f);
        best = off;
        up = y / steps;
        *across = cap ? side / steps : 0.0f;
    }
    *across = fmaxf(-0.6f, fminf(0.6f, *across));
    return fmaxf(-0.7f, fminf(up, 0.7f));
}
static uint32_t g_captest, g_captest_at;   /* SR_CYCCAP: the capsule of the test */
static void cyclone_fly_step(Cpu* c, uint32_t racer, int s) {
    if (g_captest && !s) {
        const uint32_t state0 = ld8(racer + R_STATE);
        const uint32_t past = ld32(STEP) - g_captest_at;
        const int got = (ld32(racer + 0xBA8u) & 0x200000u) != 0, own = ld8(g_captest + 0x14u) != 3u;
        if (got || own || past > 90u) { rt_log("[captest] %s after %u steps, height %.1f, state %u", got && !own ? "took one beside it" : got || own ? "took it" : "MISSED", past, rf(racer + R_POS + 4u) - rf(ld32(g_captest + 0x10u) + 4u), state0); g_captest = 0; }
    }
    int mech_racer(uint32_t racer);
    const uint32_t step = ld32(STEP), state = ld8(racer + R_STATE), pad = ld32(racer);
    static int test = -1, tx, ty;
    if (test < 0) { const char* e = getenv("SR_CYCFLY"); test = e && sscanf(e, "%d,%d", &tx, &ty) == 2; }
    if (!mech_racer(racer)) {
        static int look = -1;                                /* SR_CYCWORDS=1 (tests): the seven words of racers on other gears; the game never writes them */
        if (look < 0) look = env_int("SR_CYCWORDS");
        if (look > 0) for (uint32_t k = 0; k < 7u; k++) if (ld32(racer + F_BITS + 4u * k)) { rt_log("[cycwords] step %u: racer %d +0x%X = %08X", step, s + 1, F_BITS + 4u * k, ld32(racer + F_BITS + 4u * k)); look = 0; }
        return;
    }
    const int air = (state >= 6u && state <= 13u) || state == 19u, people = pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + 8u * GAME_PAD_SIZE && (!ld8(racer + 0xBCu) || test);
    Fly was, now, *f = &now;
    fly_get(racer, &now);
    was = now;
    /* nothing of an earlier flight goes on: at the start of a race (a restart too), before the start line, on the way back to the course, and
     * when the game drives him, as after his player has left the room or finished */
    if (step < 5u || state <= 1u || state == 3u || !people) {
        memset(&now, 0, sizeof now);
        if (memcmp(&was, &now, sizeof now)) {
            fly_put(racer, &now);
            if (getenv("SR_CYCWORDS")) rt_log("[cycwords] step %u: racer %d state %u%s: bits %X pitch %.2f cleared", step, s + 1, state, people ? "" : ", driven by the game", was.bits, was.pitch);
        }
        return;
    }
    int b = (ld32(pad + 8u) & 2u) != 0, x = (int8_t)ld8(pad + 0x18u), y = (int8_t)ld8(pad + 0x19u);
    if (netplay_ss_copy(racer)) {   /* another player's: he flies on between two of his packets, and nothing is decided here */
        if (!(f->bits & ON) || !air) return;
    } else {
        f->wait = air ? f->wait + 1u : 0u;
        if (test && !s) { b = f->wait > 25u; x = tx; y = ty; }
        cyclone_unstick(c, racer, s, f, state, (ld32(pad + 8u) & 3u) || x > 30 || x < -30 || y > 30 || y < -30);
        const int press = b && !(f->bits & B_WAS), a = (ld32(pad + 8u) & 1u) != 0 || (test && !s && state == 25u && step % 90u == 0u), a_press = a && !(f->bits & A_WAS);
        f->bits = (f->bits & ~(uint32_t)(B_WAS | A_WAS)) | (b ? B_WAS : 0u) | (a ? A_WAS : 0u);
        if (!air) f->bits &= ~(uint32_t)HOP;
        if (state == 25u && a_press && shoes_race_started()) {   /* out of air it walks, and a machine with legs can jump (user, 2026-12-30): the game's own jump, about as high as a tapped one */
            const float v = rf(racer + R_SPEED), yaw = rf(racer + R_YAW);
            Cpu t = *c;
            t.r[1] -= 0x200u;
            t.r[3] = racer; t.r[4] = 6u;
            f_818D1AAC(&t);
            wf(racer + R_YAW, yaw);
            wf(racer + R_SPEED, v);
            st32(racer + 0xBD8u, 0);
            wf(racer + 0xAA4u, 0.30f);
            f->bits |= HOP;
            fly_put(racer, f);
            rt_log("[cyclone] step %u: player %d jumps on foot", step, s + 1);
            return;
        }
        const uint32_t tank = ld32(racer + 0x8DCu + ld8(racer + 0x102Eu) % 3u * 0x38u + 0x1Cu), left = ld32(racer + 0x984u);
        uint32_t pay = (uint32_t)((float)tank * k_fly.step);
        if (!(f->bits & ON)) {
            f->pitch *= 0.9f; f->bank *= 0.9f;
            if (fabsf(f->pitch) < 0.002f) f->pitch = 0;
            if (fabsf(f->bank) < 0.002f) f->bank = 0;
            if (!air || !press || !shoes_race_started() /* not over the start line before GO */ || f->wait < 4u || (int32_t)left <= 0 || left < (pay = (uint32_t)((float)tank * k_fly.start))) {
                if (memcmp(&was, &now, sizeof now)) fly_put(racer, f);
                return;
            }
            const float fall = rf(racer + 0xAA4u), v = rf(racer + R_SPEED), yaw = rf(racer + R_YAW);
            if (state != 6u) {                                   /* out of a trick or off a flight ramp's way */
                Cpu t = *c;
                t.r[1] -= 0x200u;
                t.r[3] = racer; t.r[4] = 6u;
                f_818D1AAC(&t);
                wf(racer + R_YAW, yaw);
            }
            f->bits |= ON | FLEW; f->since = step; f->yaw = yaw; f->kmh = fmaxf(v * 216.0f, 60.0f);
            f->pitch = fmaxf(-0.35f, fminf(0.35f, sm_atan2(isfinite(fall) ? fall : 0.0f, fmaxf(v, 0.3f))));
            f->roof = rf(racer + R_POS + 4u) + k_fly.high;
            rt_log("[cyclone] step %u: player %d flies from state %u at %.0f km/h", step, s + 1, state, v * 216.0f);
        } else if (!b || !air || left <= pay) {
            rt_log("[cyclone] step %u: player %d has flown %u steps, state %u, %s", step, s + 1, step - f->since, state, !air ? "down" : !b ? "let go" : "out of air");
            f->bits &= ~(uint32_t)ON;
            fly_put(racer, f);
            return;
        }
        st32(racer + 0x984u, left - pay);
    }
    float p[3], hit[3], n[3];
    get3(racer + R_POS, p);
    if (road(p, 3.0f, 70.0f, hit, n)) f->roof += (hit[1] + k_fly.high - f->roof) * 0.10f;
    const float sx = x > 8 || x < -8 ? fmaxf(-1.0f, fminf(1.0f, (float)x / 72.0f)) : 0.0f, sy = y > 12 || y < -12 ? fmaxf(-1.0f, fminf(1.0f, (float)-y / 72.0f)) : 0.0f;
    float want = sy * k_fly.up;
    const float room = f->roof - p[1];
    if (want > 0.0f) want *= fmaxf(0.0f, fminf(1.0f, room / 7.0f));   /* flattens out under its ceiling */
    if (room < -2.0f) want = fminf(want, -0.12f);
    f->pitch += (want - f->pitch) * k_fly.pitch * 1.6f;
    f->bank += (sx - f->bank) * 0.085f;
    f->yaw = remainderf(f->yaw - f->bank * k_fly.turn, 6.2831853f);   /* to the right his heading falls, as on the road */
    const float q = f->pitch / k_fly.up, to = q < 0.0f ? k_fly.top - q * (k_fly.dive - k_fly.top) : k_fly.top - q * (k_fly.top - k_fly.climb);
    f->kmh += fmaxf(-1.6f, fminf(3.2f, to - f->kmh));
    const float v = f->kmh / 216.0f;
    wf(racer + R_SPEED, v * sm_cos(f->pitch));
    float across;
    const float lift = cyclone_reach(p, f->yaw, v, &across);
    /* drawn to something: its height counts, not the climb or dive of the moment */
    wf(racer + 0xAA4u, lift != 0.0f || across != 0.0f ? lift : v * sm_sin(f->pitch));
    if (across != 0.0f) { const float to[3] = {p[0] + across * sm_cos(f->yaw), p[1], p[2] - across * sm_sin(f->yaw)}; put3(racer + R_POS, to); }
    static const uint16_t ups[] = {0x1B4, 0x440, 0x2C4, 0x500, 0x520}, yaws[] = {0x540, 0x560, 0x480, 0x490, 0x4A0}, headings[] = {0x1F4, 0x1FC, 0x434, 0x4F4};   /* as stand() */
    const float look[4] = {0, sm_sin(0.5f * f->yaw), 0, sm_cos(0.5f * f->yaw)};
    for (int k = 0; k < 5; k++) for (uint32_t i = 0; i < 4; i++) {                       /* level, whatever tilt the road or a trick left him with */
        const float was = rf(racer + ups[k] + 4 * i), to = i == 3 ? (was < 0 ? -1.0f : 1.0f) : 0.0f;
        wf(racer + ups[k] + 4 * i, was + (to - was) * 0.2f);
        wf(racer + yaws[k] + 4 * i, look[i]);
    }
    for (int k = 0; k < 4; k++) wf(racer + headings[k], f->yaw);
    put3(racer + 0x358u, (const float[3]){sm_sin(f->yaw), 0, sm_cos(f->yaw)});   /* the way he goes: the camera swings in behind it */
    static int caps = -1;                                    /* SR_CYCCAP=<item type> (tests): in the air he is put 18 units before the nearest capsule of that kind, level with it */
    static float cup, cside; if (caps < 0) { caps = env_int("SR_CYCCAP"); const char* e = getenv("SR_CYCOFF"); if (e) sscanf(e, "%f,%f", &cup, &cside); }
    if (caps > 0 && step - f->since == 12u && !netplay_ss_copy(racer)) {
        uint32_t head = ld32(0x8021C30Cu), t = guest(head) ? ld32(head + 8u) : 0, best = 0;
        float near_ = 1e12f, at[3];
        for (int k = 0; k < 4096 && guest(t) && t != head; k++, t = ld32(t + 8u)) {
            if (ld32(t) != 0x8188043Cu || ld8(t + 0x14u) != 3u || !guest(ld32(t + 0x10u)) || !guest(ld32(ld32(t + 0x10u) + 0x24u))) continue;
            float q[3]; get3(ld32(t + 0x10u), q);
            const float e = (q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2]);
            if ((caps == 99 ? ld16(t + 0x1Au) <= 5u : ld16(t + 0x1Au) == (unsigned)caps) && e < near_ && (q[0] != 0 || q[2] != 0)) { near_ = e; best = t; memcpy(at, q, sizeof at); }
        }
        rt_log("[captest] capsule %08X type %d at %.1f %.1f %.1f, %.0f away, flags %08X", best, caps, best ? at[0] : 0, best ? at[1] : 0, best ? at[2] : 0, sqrtf(near_), ld32(racer + 0xBA8u));
        g_captest = best; g_captest_at = step;
        if (best) { const float to[3] = {at[0] - 18.0f * sm_sin(f->yaw) + cside * sm_cos(f->yaw), at[1] - 0.8f + cup, at[2] - 18.0f * sm_cos(f->yaw) - cside * sm_sin(f->yaw)}; static const uint16_t places[] = {0x1E4, 0x2D4, 0x310, 0x31C, 0x6AC, 0x6D8, 0x704, 0x730}; for (int k = 0; k < 8; k++) put3(racer + places[k], to); f->roof = at[1] + 20.0f; }
    }
    if (caps > 0 && step - f->since > 12u && step - f->since < 60u && step % 4u == 0) rt_log("[captest] step %u at %.1f %.1f %.1f state %u rings %u flags %08X", step, p[0], p[1], p[2], state, ld32(racer + 0xB98u), ld32(racer + 0xBA8u));
    st32(racer + 0xBD8u, 0);                                 /* no rise of a jump left over */
    fly_put(racer, f);
}
void bike_on_foot(uint32_t racer);  /* bike_gear.c */
void cyclone_step(Cpu* c, uint32_t racer) {  /* patches.txt 818160CC, every racer once a step */
    const int s = seat_of(racer);
    if (s < 0) return;
    cyclone_fly_step(c, racer, s);
    bike_on_foot(racer);
}
