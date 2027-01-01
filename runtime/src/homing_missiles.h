/* Homing Missiles (Tails' Cyclone, gear.ini ability; user, 2026-12-30), part of chaos_shadow.c: Z with a full bar = two missiles, one from each side of the machine,
 * for the two nearest rivals ahead (both for the same one if there is no second). Each flies along the course to where its rival was, then on the way that rival
 * really took (his places are written down every step), so it goes round every bend with him. Whoever is hit is charred (Wave's bomb, burn()). While its
 * Slots 2 and 3 are the items' (items.c): one missile each, homing or straight: over the road as he aims it, until it meets a racer, a wall or an edge.
 * rival is in the air or on a rail it stays behind him; after LATE steps it goes off by itself. */
enum { MIS_WAY = 860, MIS_LATE = 330, MIS_FAR = 330 /* places an item's sees ahead: 990 units */ };
static const struct { float fast, more, side, high; uint32_t second; } k_hm = {2.6f, 0.010f, 0.70f, 1.25f, 12u};   /* units a step, more each step; from where; the second one so many steps later */
typedef struct { int target, n, straight; float dir[3]; int lost; uint32_t start, hit; float at, from[3], p[3], go[3], way[MIS_WAY][3]; } Missile;
static struct { Missile m[MISSILES]; int seen[2], waits; uint32_t looked, used; } g_mis[8];
static MissileTrail g_mtrail[8][MISSILES];
const MissileTrail* missile_trail(int seat, int k) { return &g_mtrail[seat & 7][k & 3]; }
enum { MS_READY, MS_LOCK, MS_FIRE, MS_HIT, MSS };
static void mis_sound(int s, int k) {                      /* k + MSS: the items' own files */
    static const struct { const char* name; float db; } k_snd[MSS] = {{"lock.wav", -14.0f}, {"lock.wav", -10.0f}, {"fire.wav", -5.0f}, {"hit.wav", -4.0f}};
    static int h[2 * MSS], tried;
    const char* registry_gear_ability_file(const char* file, char* out, size_t n);
    if (!tried) {
        tried = 1;
        for (int i = 0; i < MSS; i++) { char path[80]; snprintf(path, sizeof path, "items/missile-%s", k_snd[i].name); h[MSS + i] = voice_bank_effect_load(path, k_snd[i].db, 0, 0); }
        for (int i = 0; i < MSS; i++) { char path[700]; h[i] = voice_bank_effect_load(registry_gear_ability_file(k_snd[i].name, path, sizeof path), k_snd[i].db, 0, 0); }
    }
    if (h[k] > 0) voice_bank_sound(s, h[k], 1);
}
/* the two nearest rivals ahead along the course (seat + 1, 0 = none) and how many places of `way` to each */
static void mis_sight(uint32_t racer, int s, const Place* way, int n, int to[2], int len[2]) {
    to[0] = to[1] = 0; len[0] = len[1] = n;
    for (uint32_t v = GAME_PLAYERS; v < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; v += GAME_PLAYER_SIZE) {
        const uint32_t state = ld8(v + R_STATE);
        const int o = seat_of(v);
        if (v == racer || (uint32_t)o >= ld32(0x8021B8C0u) || state < 5u || state == 22u || (ld32(0x81A16CA0u) == 300u && o / 2 == s / 2)) continue;   /* 300: Tag Mode, his partner */
        float p[3], near = k_cc.wide * k_cc.wide;
        int k = -1;
        get3(v + R_POS, p);
        for (int i = 2; i < n; i++) { const float d[3] = {p[0] - way[i].p[0], 0.5f * (p[1] - way[i].p[1]), p[2] - way[i].p[2]}, f = dot3(d, d); if (f < near) { near = f; k = i; } }
        if (k < 0) continue;
        if (k < len[0]) { to[1] = to[0]; len[1] = len[0]; to[0] = o + 1; len[0] = k; }
        else if (k < len[1]) { to[1] = o + 1; len[1] = k; }
    }
}
/* an item's: the nearest rival ahead on the course, however far and also over the start line; who is on another way is left alone: a missile that cut
 * across to him went through the walls (user, 2026-12-30) */
static int mis_far(uint32_t racer, int s, Place* way, int to[2], int len[2]) {
    g_way_on = 1;
    const int n = way_ahead(racer, 3.0f * (float)MIS_FAR, way, MIS_FAR);
    mis_sight(racer, s, way, n, to, len);
    g_way_on = 0;
    return n;
}
static int mis_fire(uint32_t racer, int s) {
    static Place way[WAY_POINTS];
    int to[2], len[2];
    const int n = way_ahead(racer, k_cc.sight, way, WAY_POINTS);
    mis_sight(racer, s, way, n, to, len);
    if (!to[0]) return 0;
    if (!to[1]) { to[1] = to[0]; len[1] = len[0]; }
    for (int k = 0; k < 2; k++) {
        Missile* m = &g_mis[s].m[k];
        memset(m, 0, offsetof(Missile, way));
        m->target = to[k];
        m->start = ld32(STEP) + 1u + (k ? k_hm.second : 0u);
        for (int i = 1; i <= len[k] && m->n < MIS_WAY; i++) { memcpy(m->way[m->n], way[i].p, 12); m->way[m->n++][1] += 0.9f; }
        memset(&g_mtrail[s][k], 0, sizeof g_mtrail[s][k]);
    }
    rt_log("[missiles] step %u: player %d fires at racer %d (%d ahead) and racer %d (%d ahead)", ld32(STEP), s + 1, to[0], 3 * len[0], to[1], 3 * len[1]);
    return 1;
}
/* a straight one, a step: 1 = it meets something. The road under it leads it up and down; where that ends or rises like a wall it goes off */
static int mis_straight(Cpu* c, uint32_t racer, int s, Missile* m, uint32_t age) {
    float hit[3], up[3], to[3];
    for (int k = 0; k < 3; k++) to[k] = m->p[k] + m->at * m->dir[k];
    const float from[3] = {to[0], to[1], to[2]};
    if (road(from, 2.6f, 25.0f, hit, up)) {
        m->lost = 0;
        if (hit[1] + 0.9f - m->p[1] > 1.9f) return 1;       /* a wall, or a step too high */
        to[1] += fmaxf(-0.55f, fminf(0.9f, hit[1] + 0.9f - to[1]));
    } else { to[1] -= 0.10f; if (++m->lost > 14) { memcpy(m->p, to, 12); return 1; } }
    memcpy(m->p, to, 12);
    for (uint32_t v = GAME_PLAYERS; v < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; v += GAME_PLAYER_SIZE) {
        const int o = seat_of(v);
        if (v == racer || (uint32_t)o >= ld32(0x8021B8C0u) || ld8(v + R_STATE) < 5u || ld8(v + R_STATE) == 22u || (ld32(0x81A16CA0u) == 300u && o / 2 == s / 2)) continue;
        float h[3];
        rival_heart(o + 1, h);
        float d[3] = {h[0] - to[0], 0.7f * (h[1] - to[1]), h[2] - to[2]};
        const float along = fmaxf(-m->at, fminf(0.0f, dot3(d, m->dir)));   /* the nearest point of this step's way */
        for (int k = 0; k < 3; k++) d[k] -= along * m->dir[k];
        if (dot3(d, d) > 1.75f * 1.75f) continue;
        if (ld8(v + R_STATE) == 5u) { burn(c, v, racer); items_hit(s, v); }
        rt_log("[missiles] step %u: player %d's straight missile hits racer %d after %u steps", ld32(STEP), s + 1, o + 1, age);
        return 1;
    }
    return age > 170u;
}
static void mis_step(Cpu* c, uint32_t racer, int s) {
    void mech_kick(int seat);
    int mech_racer(uint32_t racer);
    const uint32_t step = ld32(STEP);
    for (int k = 0; k < MISSILES; k++) {
        Missile* m = &g_mis[s].m[k];
        MissileTrail* t = &g_mtrail[s][k];
        if (!m->target || (int32_t)(step + 1u - m->start) < 0) continue;
        const uint32_t v = GAME_PLAYERS + (uint32_t)(m->target - 1) * GAME_PLAYER_SIZE, age = step + 1u - m->start;
        if (m->straight) {
            if (!age) { memcpy(m->go, m->dir, 12); mis_sound(s, MSS + MS_FIRE); }
            const int off = mis_straight(c, racer, s, m, age);
            MissilePoint* o = &t->at[t->head % MISSILE_POINTS];
            memcpy(o->p, m->p, 12);
            memcpy(o->go, m->dir, 12);
            o->step = step;
            t->head++;
            t->flies = !off;
            if (off) { t->hit = step + 1u; m->target = 0; mis_sound(s, MSS + MS_HIT); if (getenv("SR_ITEM_GIVE")) rt_log("[missiles] step %u: a straight one goes off after %u steps", step, age); }
            continue;
        }
        float heart[3], was[3];
        rival_heart(m->target, heart);
        if (m->n < MIS_WAY) { memcpy(m->way[m->n], heart, 12); m->n++; }        /* his way, step by step */
        if (!age) {                                         /* off its side of the machine */
            const float yaw = rf(racer + R_YAW), d = k > 1 ? 0.0f : k ? -k_hm.side : k_hm.side;
            get3(racer + R_POS, m->from);
            m->from[0] += d * cosf(yaw); m->from[1] += k_hm.high; m->from[2] -= d * sinf(yaw);
            if (k > 1) { const float f = mech_racer(racer) ? 2.4f : 1.3f; m->from[0] += f * sinf(yaw); m->from[2] += f * cosf(yaw); m->from[1] += mech_racer(racer) ? 1.0f : 0.3f; }   /* an item's: shot out ahead, over his head */
            memcpy(m->p, m->from, 12);
            m->go[0] = sinf(yaw); m->go[2] = cosf(yaw);
            for (int i = 0; i < 3; i++) m->from[i] -= m->way[0][i];
            if (k < 2) mech_kick(s);
            mis_sound(s, k < 2 ? MS_FIRE : MSS + MS_FIRE);
        }
        memcpy(was, m->p, 12);
        const float rise = fminf(1.0f, (float)age / (k > 1 ? 30.0f : 46.0f)), own = fmaxf(0.35f, rf(racer + R_SPEED) + (k > 1 ? 0.55f : 0.30f)), top = fminf(k_hm.fast + k_hm.more * (float)age, 5.0f);
        float left = own + (fmaxf(top, own) - own) * rise * rise;           /* it swings out beside him first, where he sees it, then it is off */
        int i = (int)m->at;
        while (left > 0.0f && i < m->n - 1) {               /* so many units on along the places */
            const float *a = m->way[i], *b = m->way[i + 1], d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, l = sqrtf(dot3(d, d)), rest = (1.0f - (m->at - (float)i)) * l;
            if (rest > left && l > 1e-4f) { m->at += left / l; left = 0; } else { left -= rest; m->at = (float)++i; }
        }
        const int there = i >= m->n - 1, j = i < m->n - 1 ? i + 1 : i;
        const float u = m->at - (float)i, off = (1.0f - fminf(1.0f, (float)age / 34.0f)), end = fminf(1.0f, (float)(m->n - 1 - i) / 14.0f), an = 0.21f * (float)age + (k ? 3.1416f : 0.0f), r = 0.75f * (1.0f - off) * end, wide = (k > 1 ? 0.0f : k ? -2.3f : 2.3f) * sinf(3.1416f * fminf(1.0f, (float)age / 52.0f)) * end;
        for (int q = 0; q < 3; q++) m->p[q] = m->way[i][q] + u * (m->way[j][q] - m->way[i][q]) + off * off * m->from[q] + (q == 1 ? 1.1f * rise * end : 0.0f);
        const float side[2] = {m->go[2], -m->go[0]};
        m->p[0] += (r * cosf(an) + wide) * side[0]; m->p[2] += (r * cosf(an) + wide) * side[1]; m->p[1] += r * sinf(an);
        if (k > 1 && age < 40u) m->p[1] += 1.1f * sinf(0.0785398f * (float)age);      /* the two wind round each other */
        const float d[3] = {m->p[0] - was[0], m->p[1] - was[1], m->p[2] - was[2]}, l = sqrtf(dot3(d, d));
        if (l > 0.02f) for (int q = 0; q < 3; q++) m->go[q] += (d[q] / l - m->go[q]) * 0.5f;
        MissilePoint* o = &t->at[t->head % MISSILE_POINTS];
        memcpy(o->p, m->p, 12);
        memcpy(o->go, m->go, 12);
        o->step = step;
        t->head++;
        t->flies = 1;
        const uint32_t state = ld8(v + R_STATE);
        const int late = age > (k > 1 ? 460u : (uint32_t)MIS_LATE) || m->n >= MIS_WAY;
        if ((!there && !late) || (there && state > 5u && state != 22u && state != 23u && !late)) continue;
        if (there && state == 5u) { burn(c, v, racer); if (k > 1) items_hit(s, v); }
        rt_log("[missiles] step %u: missile %d %s racer %d after %u steps", step, k + 1, there && state == 5u ? "hits" : there ? "goes off beside" : "loses", m->target, age);
        m->hit = t->hit = step + 1u;
        t->flies = 0;
        m->target = 0;
        mis_sound(s, k < 2 ? MS_HIT : MSS + MS_HIT);
    }
}
static void mis_move(Cpu* c, uint32_t racer, int s, int go) {   /* with the ability, once a step: what he aims at, and Z */
    const uint32_t step = ld32(STEP);
    const int can = riding(racer) && !g_mis[s].m[0].target && !g_mis[s].m[1].target && g_cc[s].bar >= k_mis.cost;
    (void)c;
    if (!can) { g_mis[s].seen[0] = g_mis[s].seen[1] = 0; return; }
    if (step - g_mis[s].looked >= 6u) {
        static Place way[WAY_POINTS];
        int len[2], had = g_mis[s].seen[0];
        g_mis[s].looked = step;
        mis_sight(racer, s, way, way_ahead(racer, k_cc.sight, way, WAY_POINTS), g_mis[s].seen, len);
        if (!had && g_mis[s].seen[0]) mis_sound(s, MS_LOCK);
    }
    if (!go || !mis_fire(racer, s)) return;
    g_cc[s].tests = step;
    g_cc[s].bar = fmaxf(0.0f, g_cc[s].bar - k_mis.cost);
    g_mis[s].waits = 0;
    g_mis[s].seen[0] = g_mis[s].seen[1] = 0;
}
/* items.c: one out of a capsule. A homing one without a rival in sight flies straight; back: straight behind him, whichever it is */
int missile_item_fire(uint32_t racer, int homing, int back) {
    const int s = seat_of(racer), k = s < 0 ? 0 : !g_mis[s].m[2].target ? 2 : !g_mis[s].m[3].target ? 3 : 0;
    if (!k || ld8(racer + R_STATE) < 5u) return 0;
    int mech_racer(uint32_t racer);
    static Place way[MIS_FAR];
    Missile* m = &g_mis[s].m[k];
    int to[2] = {0, 0}, len[2] = {0, 0};
    memset(m, 0, offsetof(Missile, way));
    if (homing && !back) mis_far(racer, s, way, to, len);
    m->start = ld32(STEP) + 1u;
    m->target = to[0] ? to[0] : 9;
    for (int i = 1; to[0] && i <= len[0] && m->n < MIS_WAY; i++) { memcpy(m->way[m->n], way[i].p, 12); m->way[m->n++][1] += 0.9f; }
    if (!to[0]) {
        const float yaw = rf(racer + R_YAW), side = back ? -1.0f : 1.0f;
        m->straight = 1;
        m->dir[0] = side * sinf(yaw); m->dir[2] = side * cosf(yaw);
        m->at = back ? 1.6f : fmaxf(2.4f, rf(racer + R_SPEED) + 1.4f);                /* units a step: always faster than he is */
        get3(racer + R_POS, m->p);
        for (int i = 0; i < 3; i++) m->p[i] += (mech_racer(racer) ? 2.8f : 1.2f) * m->dir[i];
        m->p[1] += 0.9f;
    }
    memset(&g_mtrail[s][k], 0, sizeof g_mtrail[s][k]);
    rt_log("[missiles] step %u: player %d fires a %s one%s, target %d", ld32(STEP), s + 1, homing ? "homing" : "straight", back ? " back" : "", to[0]);
    return 1;
}
/* a homing one is in his slot: who it would go for */
static int mis_item_aim(uint32_t racer, int s) {
    static struct { uint32_t looked; int seen; } a[8];
    static Place way[MIS_FAR];
    uint32_t since;
    const uint32_t step = ld32(STEP);
    if (item_held((unsigned)s, &since) != ITEM_HOMING) return a[s].seen = 0;
    if (step - a[s].looked >= 6u) {
        int to[2], len[2], had = a[s].seen;
        a[s].looked = step;
        mis_far(racer, s, way, to, len);
        if ((a[s].seen = to[0]) && !had) mis_sound(s, MSS + MS_LOCK);
    }
    return a[s].seen;
}
static int g_shell[8];                                      /* seat + 1 of the rival a homing one in his slot would go for */
void missile_item_step(Cpu* c, uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0) return;
    g_shell[s] = mis_item_aim(racer, s);
    if ((g_mis[s].m[2].target || g_mis[s].m[3].target) && !(g_cc[s].started && g_move[s] == MOVE_MISSILES)) mis_step(c, racer, s);   /* with the ability its own step moves them all */
}
/* items.h: a homing missile of anybody's is on its way to him */
int missile_after(unsigned seat) {
    if (getenv("SR_ITEM_WARN")) return seat == 0;          /* tests: the warning is always there */
    for (int s = 0; s < 8; s++) for (int k = 0; k < MISSILES; k++) { const Missile* m = &g_mis[s].m[k]; if (m->target == (int)seat + 1 && !m->straight && s != (int)seat) return 1; }
    return 0;
}
static int mis_shown(void) {
    for (int s = 0; s < 8; s++) if (g_shell[s]) return 1;
    const uint32_t step = ld32(STEP);
    for (int s = 0; s < 8; s++) for (int k = 0; k < MISSILES; k++) { const MissileTrail* t = &g_mtrail[s][k]; if (t->head && step - t->at[(t->head - 1u) % MISSILE_POINTS].step < MISSILE_SMOKE) return 1; }
    return 0;
}
