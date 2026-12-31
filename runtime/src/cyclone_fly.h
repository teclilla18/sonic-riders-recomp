/* Tails' Cyclone in the air (part of chaos_shadow.c; user, 2026-12-30: "let him boost while airborne in any situation, even off a ramp and doing tricks;
 * it should fly like a plane"). As in Sonic Frontiers the boost button in the air makes the machine fly for as long as it is held and there is air left:
 * the stick turns it (it banks), back is up, forward down; let go and it falls. A new press, not the boost he came off the road with, so tricks stay what
 * they are until he asks for it. He stays in the game's own jump (state 6), so walls, landing and falling off the course are the game's.
 * Offline, people only. SR_CYCFLY=<stick x>,<stick y> (tests): held whenever he has been in the air for a while, -100 to 100. */
static const struct { float top, dive, climb, up, pitch, turn, high, start, step; } k_fly = {
    210.0f, 236.0f, 176.0f,                                  /* km/h: level, straight down, straight up */
    0.62f, 0.050f, 0.023f,                                   /* radians at most, of the way there a step; radians a step */
    26.0f, 0.06f, 1.0f / 400.0f};                            /* units over the road at most; of the tank to begin, a step */
static struct { int on, was, wait, flew; float pitch, bank, yaw, roof, kmh; uint32_t since; } g_fly[8];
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
static void cyclone_fly_step(Cpu* c, uint32_t racer, int s) {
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
    wf(racer + 0xAA4u, v * sinf(g_fly[s].pitch));
    static const uint16_t ups[] = {0x1B4, 0x440, 0x2C4, 0x500, 0x520}, yaws[] = {0x540, 0x560, 0x480, 0x490, 0x4A0}, headings[] = {0x1F4, 0x1FC, 0x434, 0x4F4};   /* as stand() */
    const float look[4] = {0, sinf(0.5f * g_fly[s].yaw), 0, cosf(0.5f * g_fly[s].yaw)};
    for (int k = 0; k < 5; k++) for (uint32_t i = 0; i < 4; i++) {                       /* level, whatever tilt the road or a trick left him with */
        const float was = rf(racer + ups[k] + 4 * i), to = i == 3 ? (was < 0 ? -1.0f : 1.0f) : 0.0f;
        wf(racer + ups[k] + 4 * i, was + (to - was) * 0.2f);
        wf(racer + yaws[k] + 4 * i, look[i]);
    }
    for (int k = 0; k < 4; k++) wf(racer + headings[k], g_fly[s].yaw);
    put3(racer + 0x358u, (const float[3]){sinf(g_fly[s].yaw), 0, cosf(g_fly[s].yaw)});   /* the way he goes: the camera swings in behind it */
    st32(racer + 0xBD8u, 0);                                 /* no rise of a jump left over */
}
