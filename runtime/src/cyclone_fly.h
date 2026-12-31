/* Tails' Cyclone in the air (part of chaos_shadow.c; user, 2026-12-30: "let him boost while airborne in any situation, even off a ramp and doing tricks;
 * it should fly like a plane"). As in Sonic Frontiers the boost button in the air makes the machine fly for as long as it is held and there is air left:
 * the stick turns it (it banks), back is up, forward down; let go and it falls. A new press, not the boost he came off the road with, so tricks stay what
 * they are until he asks for it. He stays in the game's own jump (state 6), so walls, landing and falling off the course are the game's.
 * Offline, people only. SR_CYCFLY=<stick x>,<stick y> (tests): held whenever he has been in the air for a while, -100 to 100. */
static const struct { float top, dive, climb, up, pitch, turn, high, start, step; } k_fly = {
    210.0f, 236.0f, 176.0f,                                  /* km/h: level, straight down, straight up */
    0.62f, 0.050f, 0.023f,                                   /* radians at most, of the way there a step; radians a step */
    26.0f, 0.06f, 1.0f / 400.0f};                            /* units over the road at most; of the tank to begin, a step */
static struct { int on, was, wait, flew, hop, was_a; float pitch, bank, yaw, roof, kmh; uint32_t since; } g_fly[8];
int cyclone_flying(uint32_t racer, float* pitch, float* bank) {
    const int s = seat_of(racer);
    if (s < 0) return 0;
    if (pitch) *pitch = g_fly[s].pitch;
    if (bank) *bank = g_fly[s].bank;
    return g_fly[s].on;
}
/* Flying brings him to places nobody lands on: a steep net with a wall before him, too steep to set off on (user, 2026-12-30: "stuck, I can't move").
 * Two seconds of trying without getting anywhere, on the ground after a flight, and he goes back to the course as whoever falls off it (state 3).
 * SR_CYCSTUCK=1 (tests): he is held where he lands. */
int cyclone_hops(uint32_t racer) { const int s = seat_of(racer); return s >= 0 && g_fly[s].hop; }  /* bike_gear.c: it stays on its feet */
static void cyclone_unstick(Cpu* c, uint32_t racer, int s, uint32_t state, int tries) {
    static struct { float at[3]; uint32_t n, last; } o[8];
    static int hold = -1;
    if (hold < 0) hold = env_int("SR_CYCSTUCK") > 0;
    const uint32_t step = ld32(STEP);
    float p[3];
    get3(racer + R_POS, p);
    const float d[3] = {p[0] - o[s].at[0], p[1] - o[s].at[1], p[2] - o[s].at[2]};
    const int ground = state == 5u || state == 25u;
    if (step - o[s].last > 30u || !g_fly[s].flew || !ground || (dot3(d, d) > 2.25f && !hold)) { memcpy(o[s].at, p, sizeof p); o[s].n = 0; o[s].last = step; return; }
    o[s].last = step;
    if (hold) { put3(racer + R_POS, o[s].at); wf(racer + R_SPEED, 0.0f); tries = 1; }
    if (!tries || ++o[s].n < 120u) return;
    o[s].n = 0;
    g_fly[s].flew = 0;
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
        const float x = q[0] - p[0], y = q[1] - (p[1] + 0.7f), z = q[2] - p[2], on = x * sinf(yaw) + z * cosf(yaw), side = x * cosf(yaw) - z * sinf(yaw);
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
    int mech_racer(uint32_t racer), netplay_in_session(void);
    const uint32_t step = ld32(STEP), state = ld8(racer + R_STATE), pad = ld32(racer);
    static int test = -1, tx, ty;
    if (test < 0) { const char* e = getenv("SR_CYCFLY"); test = e && sscanf(e, "%d,%d", &tx, &ty) == 2; }
    if (!mech_racer(racer) || netplay_in_session() || pad < GAME_PAD_BASE || pad >= GAME_PAD_BASE + 4u * GAME_PAD_SIZE || (ld8(racer + 0xBCu) && !test)) { g_fly[s].on = 0; return; }
    int b = (ld32(pad + 8u) & 2u) != 0, x = (int8_t)ld8(pad + 0x18u), y = (int8_t)ld8(pad + 0x19u);
    const int air = (state >= 6u && state <= 13u) || state == 19u;
    g_fly[s].wait = air ? g_fly[s].wait + 1 : 0;
    if (test && !s) { b = g_fly[s].wait > 25; x = tx; y = ty; }
    if (step < 5u) g_fly[s].flew = 0;
    cyclone_unstick(c, racer, s, state, (ld32(pad + 8u) & 3u) || x > 30 || x < -30 || y > 30 || y < -30);
    const int press = b && !g_fly[s].was;
    g_fly[s].was = b;
    if (g_fly[s].hop && !air) g_fly[s].hop = 0;
    const int a = (ld32(pad + 8u) & 1u) != 0 || (test && !s && state == 25u && step % 90u == 0u), a_press = a && !g_fly[s].was_a;
    g_fly[s].was_a = a;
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
        g_fly[s].hop = 1;
        rt_log("[cyclone] step %u: player %d jumps on foot", step, s + 1);
        return;
    }
    const uint32_t tank = ld32(racer + 0x8DCu + ld8(racer + 0x102Eu) % 3u * 0x38u + 0x1Cu), left = ld32(racer + 0x984u);
    uint32_t pay = (uint32_t)((float)tank * k_fly.step);
    if (!g_fly[s].on) {
        g_fly[s].pitch *= 0.9f; g_fly[s].bank *= 0.9f;
        if (!air || !press || g_fly[s].wait < 4 || (int32_t)left <= 0 || left < (pay = (uint32_t)((float)tank * k_fly.start))) return;
        const float fall = rf(racer + 0xAA4u), v = rf(racer + R_SPEED), yaw = rf(racer + R_YAW);
        if (state != 6u) {                                   /* out of a trick or off a flight ramp's way */
            Cpu t = *c;
            t.r[1] -= 0x200u;
            t.r[3] = racer; t.r[4] = 6u;
            f_818D1AAC(&t);
            wf(racer + R_YAW, yaw);
        }
        g_fly[s].on = g_fly[s].flew = 1; g_fly[s].since = step; g_fly[s].yaw = yaw; g_fly[s].kmh = fmaxf(v * 216.0f, 60.0f);
        g_fly[s].pitch = fmaxf(-0.35f, fminf(0.35f, atan2f(isfinite(fall) ? fall : 0.0f, fmaxf(v, 0.3f))));
        g_fly[s].roof = rf(racer + R_POS + 4u) + k_fly.high;
        rt_log("[cyclone] step %u: player %d flies from state %u at %.0f km/h", step, s + 1, state, v * 216.0f);
    } else if (!b || !air || left <= pay) {
        rt_log("[cyclone] step %u: player %d has flown %u steps, state %u, %s", step, s + 1, step - g_fly[s].since, state, !air ? "down" : !b ? "let go" : "out of air");
        g_fly[s].on = 0;
        return;
    }
    st32(racer + 0x984u, left - pay);
    float p[3], hit[3], n[3];
    get3(racer + R_POS, p);
    if (road(p, 3.0f, 70.0f, hit, n)) g_fly[s].roof += (hit[1] + k_fly.high - g_fly[s].roof) * 0.10f;
    const float sx = x > 8 || x < -8 ? fmaxf(-1.0f, fminf(1.0f, (float)x / 72.0f)) : 0.0f, sy = y > 12 || y < -12 ? fmaxf(-1.0f, fminf(1.0f, (float)-y / 72.0f)) : 0.0f;
    float want = sy * k_fly.up;
    const float room = g_fly[s].roof - p[1];
    if (want > 0.0f) want *= fmaxf(0.0f, fminf(1.0f, room / 7.0f));   /* flattens out under its ceiling */
    if (room < -2.0f) want = fminf(want, -0.12f);
    g_fly[s].pitch += (want - g_fly[s].pitch) * k_fly.pitch * 1.6f;
    g_fly[s].bank += (sx - g_fly[s].bank) * 0.085f;
    g_fly[s].yaw = remainderf(g_fly[s].yaw - g_fly[s].bank * k_fly.turn, 6.2831853f);   /* to the right his heading falls, as on the road */
    const float q = g_fly[s].pitch / k_fly.up, to = q < 0.0f ? k_fly.top - q * (k_fly.dive - k_fly.top) : k_fly.top - q * (k_fly.top - k_fly.climb);
    g_fly[s].kmh += fmaxf(-1.6f, fminf(3.2f, to - g_fly[s].kmh));
    const float v = g_fly[s].kmh / 216.0f;
    wf(racer + R_SPEED, v * cosf(g_fly[s].pitch));
    float across;
    const float lift = cyclone_reach(p, g_fly[s].yaw, v, &across);
    /* drawn to something: its height counts, not the climb or dive of the moment */
    wf(racer + 0xAA4u, lift != 0.0f || across != 0.0f ? lift : v * sinf(g_fly[s].pitch));
    if (across != 0.0f) { const float to[3] = {p[0] + across * cosf(g_fly[s].yaw), p[1], p[2] - across * sinf(g_fly[s].yaw)}; put3(racer + R_POS, to); }
    static const uint16_t ups[] = {0x1B4, 0x440, 0x2C4, 0x500, 0x520}, yaws[] = {0x540, 0x560, 0x480, 0x490, 0x4A0}, headings[] = {0x1F4, 0x1FC, 0x434, 0x4F4};   /* as stand() */
    const float look[4] = {0, sinf(0.5f * g_fly[s].yaw), 0, cosf(0.5f * g_fly[s].yaw)};
    for (int k = 0; k < 5; k++) for (uint32_t i = 0; i < 4; i++) {                       /* level, whatever tilt the road or a trick left him with */
        const float was = rf(racer + ups[k] + 4 * i), to = i == 3 ? (was < 0 ? -1.0f : 1.0f) : 0.0f;
        wf(racer + ups[k] + 4 * i, was + (to - was) * 0.2f);
        wf(racer + yaws[k] + 4 * i, look[i]);
    }
    for (int k = 0; k < 4; k++) wf(racer + headings[k], g_fly[s].yaw);
    put3(racer + 0x358u, (const float[3]){sinf(g_fly[s].yaw), 0, cosf(g_fly[s].yaw)});   /* the way he goes: the camera swings in behind it */
    static int caps = -1;                                    /* SR_CYCCAP=<item type> (tests): in the air he is put 18 units before the nearest capsule of that kind, level with it */
    static float cup, cside; if (caps < 0) { caps = env_int("SR_CYCCAP"); const char* e = getenv("SR_CYCOFF"); if (e) sscanf(e, "%f,%f", &cup, &cside); }
    if (caps > 0 && step - g_fly[s].since == 12u) {
        uint32_t head = ld32(0x8021C30Cu), t = guest(head) ? ld32(head + 8u) : 0, best = 0;
        float near_ = 1e12f, at[3];
        for (int k = 0; k < 4096 && guest(t) && t != head; k++, t = ld32(t + 8u)) {
            if (ld32(t) != 0x8188043Cu || ld8(t + 0x14u) != 3u || !guest(ld32(t + 0x10u)) || !guest(ld32(ld32(t + 0x10u) + 0x24u))) continue;
            float q[3]; get3(ld32(t + 0x10u), q);
            const float e = (q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2]);
            if (ld16(t + 0x1Au) == (unsigned)caps && e < near_ && (q[0] != 0 || q[2] != 0)) { near_ = e; best = t; memcpy(at, q, sizeof at); }
        }
        rt_log("[captest] capsule %08X type %d at %.1f %.1f %.1f, %.0f away, flags %08X", best, caps, best ? at[0] : 0, best ? at[1] : 0, best ? at[2] : 0, sqrtf(near_), ld32(racer + 0xBA8u));
        g_captest = best; g_captest_at = step;
        if (best) { const float to[3] = {at[0] - 18.0f * sinf(g_fly[s].yaw) + cside * cosf(g_fly[s].yaw), at[1] - 0.8f + cup, at[2] - 18.0f * cosf(g_fly[s].yaw) - cside * sinf(g_fly[s].yaw)}; static const uint16_t places[] = {0x1E4, 0x2D4, 0x310, 0x31C, 0x6AC, 0x6D8, 0x704, 0x730}; for (int k = 0; k < 8; k++) put3(racer + places[k], to); g_fly[s].roof = at[1] + 20.0f; }
    }
    if (caps > 0 && step - g_fly[s].since > 12u && step - g_fly[s].since < 60u && step % 4u == 0) rt_log("[captest] step %u at %.1f %.1f %.1f state %u rings %u flags %08X", step, p[0], p[1], p[2], state, ld32(racer + 0xB98u), ld32(racer + 0xBA8u));
    st32(racer + 0xBD8u, 0);                                 /* no rise of a jump left over */
}
