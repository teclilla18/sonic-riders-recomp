/* The start charge's aura (gx_render.c gx_draw_boost_aura, flag 16): a slow, rising flame of energy around the spinball
 * while the player holds B in the countdown (shoes_gear.c), driven by the charge meter.
 *
 * Technique adapted from "Aura 3D" by DavidOC, a Godot shader released under CC0 1.0 (public domain):
 * https://godotshaders.com/shader/aura-3d/ (itself a translation of a Unity shader). No Godot code or asset is
 * used. What is taken from it, done here on the CPU per vertex because this renderer draws GameCube-style
 * fixed-function geometry on OpenGL, Vulkan and deko3d alike and has no per-effect shaders:
 *   - a shell larger than the object, of which only the faces turned AWAY from the camera are drawn, so the object
 *     in front stays fully visible and the energy shows as a halo round it;
 *   - an inverted rim term, pow(dot(view, normal), power): full behind the object, zero at the shell's outline;
 *   - three scales of one scrolling noise multiplied together (n * n2 * 2 * n3 * 2) and subtracted from the rim,
 *     which eats the outline into irregular, moving flame edges;
 *   - a hard body (rim * opacity) in one colour and the band just outside it in a second, brighter rim colour;
 *   - added light (no depth write).
 * Added here: the shell is a flame shape (drawn up and tapered above the ball) whose surface is itself pushed in
 * and out by the same rising noise, a small tiling noise texture for detail between vertices, and the charge states.
 *
 * Everything that sets the look is in ChargeAuraLook below (colours per character profile) and in ca_state()
 * (what each charge state does to size, strength, speed and unrest). SR_AURA=<12 numbers> overrides the first
 * profile's numbers for tuning: center_y,radius,height,opacity,brightness,speed,distort,rim_power,outline,erode,edge,detail,fill,tongues.
 * Time comes from the host clock, so the motion is the same at any frame rate. */

typedef struct {
    float aura[3], rim[3];   /* the body's colour; the brighter band at its edge */
    float center_y;          /* the spinball's centre above the racer's origin (racer model units) */
    float radius;            /* the shell's radius at full charge: the ball is about 0.6 of it */
    float height;            /* how far the flame is drawn up above the ball, in radii */
    float opacity;           /* hardness of the body (the shader's _Opacity) */
    float brightness;        /* of the edge band (_Brightness) */
    float speed;             /* how fast the energy rises, noise units a second */
    float distort;           /* how far the noise pushes the surface in and out */
    float rim_power;         /* falloff from behind the ball to the outline (_RimPower2) */
    float outline;           /* fixed part of the rim that the noise cannot eat (_OutlineFixed) */
    float erode;             /* how strongly the noise eats the outline */
    float edge;              /* width of the edge band (_Edge) */
    float detail;            /* share of the noise texture's detail in the final light, 0..1 */
    float fill;              /* how much of the body's light is kept inside the edge (1 = solid, low = a glowing outline) */
    float tongues;           /* how unevenly the flame's top rises round the ball (0 = one smooth tip) */
} ChargeAuraLook;

/* by effect profile: 0 Sonic's Shoes (blue), 1 Super Shadow (gold), 2 Shadow's Shoes (crimson), 3 Super Sonic (gold).
 * A new character with the start charge takes a profile here (rr_anim.c picks it). */
static ChargeAuraLook g_ca_look[9] = {
    {{0.06f, 0.30f, 1.00f}, {0.30f, 0.66f, 1.00f}, 0.55f, 0.50f, 0.55f, 2.4f, 1.8f, 2.60f, 0.38f, 1.3f, 0.25f, 1.10f, 0.32f, 0.60f, 0.20f, 0.80f},
    {{1.00f, 0.72f, 0.12f}, {1.00f, 0.95f, 0.60f}, 0.55f, 0.50f, 0.55f, 2.4f, 1.8f, 2.60f, 0.38f, 1.3f, 0.25f, 1.10f, 0.32f, 0.60f, 0.20f, 0.80f},
    {{1.00f, 0.06f, 0.05f}, {1.00f, 0.30f, 0.16f}, 0.55f, 0.50f, 0.55f, 2.4f, 1.8f, 2.60f, 0.38f, 1.3f, 0.25f, 1.10f, 0.32f, 0.60f, 0.20f, 0.80f},
    {{1.00f, 0.80f, 0.16f}, {1.00f, 0.97f, 0.70f}, 0.55f, 0.50f, 0.55f, 2.4f, 1.8f, 2.60f, 0.38f, 1.3f, 0.25f, 1.10f, 0.32f, 0.60f, 0.20f, 0.80f},
    /* 4 a psychic hold (an added character's attack, rr_anim.c psychic_hold): cyan, a little larger and lower */
    {{0.04f, 0.90f, 0.80f}, {0.60f, 1.00f, 0.95f}, 0.60f, 0.62f, 0.40f, 2.4f, 1.9f, 2.20f, 0.38f, 1.3f, 0.25f, 1.10f, 0.32f, 0.60f, 0.20f, 0.60f},
    /* 5 a fire attack (attack_effect = fire): deep orange with a yellow-white rim, quicker */
    {{1.00f, 0.20f, 0.02f}, {1.00f, 0.55f, 0.12f}, 0.60f, 0.62f, 0.40f, 2.4f, 1.5f, 3.20f, 0.38f, 1.3f, 0.25f, 1.10f, 0.32f, 0.60f, 0.20f, 0.60f},
    /* 6 a ball of blue fire (an attack's fire ball and the fire it leaves on the racer it hits) */
    {{0.05f, 0.30f, 1.00f}, {0.45f, 0.80f, 1.00f}, 0.60f, 0.62f, 0.40f, 5.6f, 1.5f, 3.20f, 0.38f, 1.3f, 0.25f, 1.10f, 0.32f, 0.60f, 0.20f, 0.60f},
    {{0}},                                                                                             /* 7: the staged one */
    /* 8 Zero Gravity's gravity moves (gravity.c): violet, a wide slow field round the racer */
    {{0.34f, 0.06f, 0.92f}, {0.66f, 0.40f, 1.00f}, 0.66f, 0.78f, 0.22f, 1.5f, 0.85f, 1.70f, 0.30f, 1.9f, 0.22f, 1.10f, 0.28f, 0.55f, 0.10f, 0.30f},
};

enum { CA_RINGS = 28, CA_SIDES = 48, CA_TEX = 64 };

static float ca_hash(int x, int y, int z) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)z * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFu) / 65535.0f;
}
static float ca_noise(float x, float y, float z) {  /* smooth value noise, 0..1 */
    float fx = floorf(x), fy = floorf(y), fz = floorf(z);
    int ix = (int)fx, iy = (int)fy, iz = (int)fz;
    float tx = x - fx, ty = y - fy, tz = z - fz;
    tx = tx * tx * (3 - 2 * tx); ty = ty * ty * (3 - 2 * ty); tz = tz * tz * (3 - 2 * tz);
    float c[2][2];
    for (int j = 0; j < 2; j++)
        for (int k = 0; k < 2; k++) {
            float a = ca_hash(ix, iy + j, iz + k), b = ca_hash(ix + 1, iy + j, iz + k);
            c[j][k] = a + (b - a) * tx;
        }
    float d0 = c[0][0] + (c[1][0] - c[0][0]) * ty, d1 = c[0][1] + (c[1][1] - c[0][1]) * ty;
    return d0 + (d1 - d0) * tz;
}
/* the shader's three scales of one noise, multiplied: mostly low with soft bright islands (0..~1) */
static float ca_flame(float x, float y, float z) {
    float n = ca_noise(x, y, z), n2 = ca_noise(x * 0.5f + 11.3f, y * 0.5f, z * 0.5f + 4.1f);
    float n3 = ca_noise(x * 2.0f + 2.7f, y * 2.0f, z * 2.0f + 9.2f);
    float v = (n * n2 * 2.0f) * n3 * 2.0f;
    return v > 1.0f ? 1.0f : v;
}
static float ca_sat(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float ca_smooth(float a, float b, float v) { float t = ca_sat((v - a) / (b - a)); return t * t * (3 - 2 * t); }

static int ca_texture(void) {  /* a small tiling noise: detail between the vertices, rising with the flame */
    static int id = -2;
    if (id != -2) return id;
    uint8_t* rgba = malloc(CA_TEX * CA_TEX * 4);
    if (!rgba) return id = -1;
    for (int y = 0; y < CA_TEX; y++)
        for (int x = 0; x < CA_TEX; x++) {
            float v = 0, w = 0.5f;
            for (int o = 0, per = 4; o < 3; o++, per *= 2, w *= 0.5f) {  /* value noise on a lattice that repeats every `per` */
                float fx = (float)x * per / CA_TEX, fy = (float)y * per / CA_TEX;
                int ix = (int)fx, iy = (int)fy;
                float tx = fx - ix, ty = fy - iy;
                tx = tx * tx * (3 - 2 * tx); ty = ty * ty * (3 - 2 * ty);
                float a = ca_hash(ix % per, iy % per, 40 + o), b = ca_hash((ix + 1) % per, iy % per, 40 + o);
                float c = ca_hash(ix % per, (iy + 1) % per, 40 + o), d = ca_hash((ix + 1) % per, (iy + 1) % per, 40 + o);
                v += w * ((a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty);
            }
            v = ca_smooth(0.22f, 0.68f, v / 0.875f);
            uint8_t* p = rgba + (size_t)(y * CA_TEX + x) * 4;
            p[0] = p[1] = p[2] = 255;
            p[3] = (uint8_t)(v * 255.0f);
        }
    id = gx_texture_from_rgba(CA_TEX, CA_TEX, rgba);
    return id;
}

/* What a charge state asks of the aura (targets; the drawn values glide to them): how big, how strong, how fast it
 * rises, how restless, and how much the edge colour takes over. level: the needle, 0..1; zone: 0 under the green,
 * 1 in it, 2 over it; phase: 1 charging, 2 launched from the green, 3 the charge failed or was let go. */
typedef struct { float size, power, speed, unrest, white, jitter; } CaState;
static CaState ca_state(float level, int zone, int phase) {
    CaState s;
    if (phase != 1) { s.size = 1.0f; s.power = 0; s.speed = 1.6f; s.unrest = 1.3f; s.white = 0.2f; s.jitter = 0; return s; }
    if (zone == 1) {         /* the green: strong and steady */
        s.size = 1.00f; s.power = 1.00f; s.speed = 1.00f; s.unrest = 0.85f; s.white = 0.08f; s.jitter = 0;
    } else if (zone == 2) {  /* over it: too much, and it shows */
        float o = ca_sat((level - 0.82f) / 0.18f);
        s.size = 1.03f + 0.07f * o; s.power = 0.95f; s.speed = 1.8f + 1.4f * o; s.unrest = 1.15f + 0.45f * o;
        s.white = 0.18f + 0.22f * o; s.jitter = 0.45f + 0.55f * o;
    } else {                 /* building: small and faint at first */
        float b = ca_sat(level / 0.70f);
        s.size = 0.52f + 0.42f * b; s.power = 0.18f + 0.62f * b * b; s.speed = 0.55f + 0.40f * b; s.unrest = 0.7f + 0.3f * b;
        s.white = 0.05f * b; s.jitter = 0;
    }
    return s;
}

/* The same flame somewhere else than upright round a racer's spinball: round a point `c`, drawn out along `axis`
 * (both in the transform's own space), with its own radius, height and taper. Set for one charge_aura_draw call
 * (a boosting racer's flame cone, a burning attack prop). */
static struct { int on; float c[3], axis[3], radius, height, cone, gain; } g_ca_place = {.gain = 1.0f};

/* packed (shoes_gear.c shoes_charge_aura): bits 0-7 the needle, 8-9 the zone, 10-11 the phase, 12-17 steps into the phase */
static void charge_aura_draw(const uint32_t* transform, uint32_t packed, unsigned racer, unsigned profile) {
    /* 7: the start charge of a character of fire (user, 2026-12-24): orange under the green area, blue in it, and over
     * it all colours at once, mixed and racing, like Hyper Sonic's */
    const int staged = profile == 7;
    if (staged) profile = 5;
    if (racer >= 12 || profile >= sizeof g_ca_look / sizeof g_ca_look[0]) return;  /* 8-11: flames that are no racer's (attack props) */
    static int tuned;
    if (!tuned) {
        tuned = 1;
        const char* e = getenv("SR_AURA");
        ChargeAuraLook* L = &g_ca_look[0];
        float v[14];
        if (e && sscanf(e, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", v, v+1, v+2, v+3, v+4, v+5, v+6, v+7, v+8, v+9, v+10, v+11, v+12, v+13) == 14)
            for (int p = 0; p < 4; p++) {
                L = &g_ca_look[p];
                L->center_y = v[0]; L->radius = v[1]; L->height = v[2]; L->opacity = v[3]; L->brightness = v[4]; L->speed = v[5];
                L->distort = v[6]; L->rim_power = v[7]; L->outline = v[8]; L->erode = v[9]; L->edge = v[10]; L->detail = v[11]; L->fill = v[12]; L->tongues = v[13];
            }
    }
    ChargeAuraLook look = g_ca_look[profile];
    float pe1[3] = {1, 0, 0}, pe2[3] = {0, 0, 1};
    const float* pa = g_ca_place.axis;
    if (g_ca_place.on) {
        look.radius = g_ca_place.radius; look.height = g_ca_place.height; look.center_y = 0;
        const float ref[3] = {fabsf(pa[1]) > 0.9f ? 1.0f : 0.0f, fabsf(pa[1]) > 0.9f ? 0.0f : 1.0f, 0.0f};
        pe1[0] = pa[1] * ref[2] - pa[2] * ref[1]; pe1[1] = pa[2] * ref[0] - pa[0] * ref[2]; pe1[2] = pa[0] * ref[1] - pa[1] * ref[0];
        float l = sqrtf(pe1[0] * pe1[0] + pe1[1] * pe1[1] + pe1[2] * pe1[2]);
        if (l > 0) { pe1[0] /= l; pe1[1] /= l; pe1[2] /= l; }
        pe2[0] = pe1[1] * pa[2] - pe1[2] * pa[1]; pe2[1] = pe1[2] * pa[0] - pe1[0] * pa[2]; pe2[2] = pe1[0] * pa[1] - pe1[1] * pa[0];
    }
    const ChargeAuraLook* L = &look;
    const float level = (float)(packed & 255u) / 255.0f;
    const int zone = (int)(packed >> 8) & 3, phase = (int)(packed >> 10) & 3;
    const float age = (float)((packed >> 12) & 63u) / 60.0f;  /* seconds into a launch or a fade (game steps) */

    /* this racer's aura between frames: its own clocks, and the values the states glide to */
    static struct { uint64_t last; float flow, t, size, power, speed, unrest, white, jitter; int phase; } S[12];
    uint64_t now_ns = platform_now_ns();
    float dt = S[racer].last ? (float)((double)(now_ns - S[racer].last) / 1e9) : 0.0f;
    if (dt > 0.25f) {  /* not drawn for a while: a new charge starts from nothing */
        dt = 0;
        memset(&S[racer], 0, sizeof S[racer]);
        S[racer].size = 0.45f; S[racer].speed = 0.6f; S[racer].unrest = 0.7f;
    }
    S[racer].last = now_ns;
    CaState want = ca_state(level, zone, phase);
    float k = 1.0f - expf(-dt * (phase == 1 ? 5.0f : 9.0f));   /* about a fifth of a second to follow the meter */
    S[racer].size += (want.size - S[racer].size) * k;
    S[racer].speed += (want.speed - S[racer].speed) * k;
    S[racer].unrest += (want.unrest - S[racer].unrest) * k;
    S[racer].white += (want.white - S[racer].white) * k;
    S[racer].jitter += (want.jitter - S[racer].jitter) * k;
    if (phase == 1) S[racer].power += (want.power - S[racer].power) * k;
    S[racer].flow += dt * L->speed * S[racer].speed;
    S[racer].t += dt;
    const float flow = S[racer].flow, t = S[racer].t;
    static float in_blue[12], in_rainbow[12];
    if (staged) {
        const float kz = 1.0f - expf(-dt * 12.0f);
        if (dt <= 0) in_blue[racer] = in_rainbow[racer] = 0;
        in_blue[racer] += ((zone == 1 ? 1.0f : 0.0f) - in_blue[racer]) * kz;
        in_rainbow[racer] += ((zone == 2 ? 1.0f : 0.0f) - in_rainbow[racer]) * kz;
        for (int a = 0; a < 3; a++) {
            look.aura[a] += (g_ca_look[6].aura[a] - look.aura[a]) * in_blue[racer];
            look.rim[a] += (g_ca_look[6].rim[a] - look.rim[a]) * in_blue[racer];
        }
    }
    const float rainbow = staged ? in_rainbow[racer] : 0.0f;

    /* after GO. Launched: the energy is left behind the ball, widening and thinning. Failed / let go: it sinks in
     * and goes out; from over the green it flares once first. */
    float gone = 0, trail = 0, sink = 0, power = S[racer].power;
    if (phase == 2) { gone = ca_sat(age / 0.55f); trail = gone; power *= (1 - gone) * (1 - gone) * (1.0f + 0.5f * (1 - gone)); }
    if (phase == 3) {
        gone = ca_sat(age / (zone == 2 ? 0.50f : 0.35f));
        sink = gone;
        power *= (1 - gone) * (1 - gone) * (zone == 2 ? 1.0f + 0.9f * ca_sat(1 - gone * 4) : 1.0f);
    }
    if (power < 0.004f) return;
    /* a slow breath in the green; a nervous flicker over it */
    const float breath = 1.0f + 0.045f * sinf(t * 2.4f) * (zone == 1 && phase == 1 ? 1.0f : 0.4f);
    const float flicker = 1.0f - S[racer].jitter * 0.38f * ca_noise(t * 17.0f, (float)racer * 3.1f, 0.5f);

    float M[3][4];
    memcpy(M, transform, sizeof M);
    int texture = ca_texture();
    GxFrame* f = frame();
    const uint32_t per = (CA_RINGS + 1) * (CA_SIDES + 1);
    const uint32_t need_v = 2 * per, need_i = 2 * CA_RINGS * CA_SIDES * 6;
    if (f->nverts + need_v > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + need_v, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + need_i, sizeof *f->idx);
    const uint32_t first = f->nidx;
    static float facing[(CA_RINGS + 1) * (CA_SIDES + 1)];

    for (int shell = 0; shell < 2; shell++) {  /* the body, then a wider, fainter veil in the edge colour */
        const float wide = shell ? 1.16f : 1.0f, share = shell ? 0.42f : 1.0f, seed = shell ? 23.7f : 0.0f;
        const float R = L->radius * S[racer].size * wide * breath * (1.0f + 0.55f * trail - 0.35f * sink);
        const float distort = L->distort * S[racer].unrest * (shell ? 1.25f : 1.0f);
        const uint32_t base = f->nverts;
        for (int i = 0; i <= CA_RINGS; i++) {
            const float u = (float)i / CA_RINGS, phi = 3.14159265f * u;   /* 0 under the ball .. 1 at the flame's tip */
            const float sp = sinf(phi), cp = -cosf(phi);
            const float up = u > 0.5f ? 2 * u - 1 : 0;
            const float stretch = 1.0f + L->height * powf(up, 1.6f) * (1.0f - 0.5f * sink);
            const float taper = 1.0f - (g_ca_place.on ? g_ca_place.cone : 0.50f) * up * up;
            for (int j = 0; j <= CA_SIDES; j++) {
                const float th = 6.2831853f * (float)(j % CA_SIDES) / CA_SIDES;
                const float dx = sp * cosf(th), dz = sp * sinf(th), dy = cp;
                /* the rising noise: it moves the surface, most near the top where the tongues are */
                /* flame noise: fine round the ball, long upwards, so what it shapes are rising streaks, not clouds */
                const float n = ca_flame(dx * 2.9f + seed, dy * 0.75f * stretch - flow, dz * 2.9f + seed * 0.37f);
                /* tongues: round the ball the top rises unevenly, and the pattern drifts as the energy flows */
                const float lick = 1.0f + L->tongues * (ca_noise(cosf(th) * 2.2f + seed, sinf(th) * 2.2f, flow * 0.55f) - 0.5f) * 1.6f * up;
                float r = R * (1.0f + distort * (0.12f + 0.88f * u) * (n - 0.30f) * 1.6f);
                if (S[racer].jitter > 0.001f)  /* over the green: quick, uneven spikes */
                    r *= 1.0f + S[racer].jitter * 0.30f * (ca_noise(th * 2.3f + seed, u * 5.0f, t * 9.0f) - 0.45f) * (0.3f + u);
                float px = dx * r * taper, pz = dz * r * taper;
                float py = L->center_y + dy * r * (dy > 0 ? stretch * lick : stretch) + R * L->height * 0.30f * up * up * (n - 0.2f) * distort * 2.0f;
                if (trail > 0) {  /* left behind: the racer's front is +z */
                    float lag = trail * (0.5f + 0.9f * u + 0.9f * n);
                    pz -= R * 4.5f * lag;
                    py += R * 0.5f * trail * u;
                }
                /* the surface's own direction (the stretch flattens it), then both into view space */
                float nx = dx, ny = dy / stretch, nz = dz, nl = sqrtf(nx * nx + ny * ny + nz * nz);
                if (nl > 0) { nx /= nl; ny /= nl; nz /= nl; }
                if (g_ca_place.on) {  /* laid along its own axis round its own point */
                    const float qx = px, qy = py, qz = pz, mx = nx, my = ny, mz = nz;
                    px = g_ca_place.c[0] + qx * pe1[0] + qy * pa[0] + qz * pe2[0];
                    py = g_ca_place.c[1] + qx * pe1[1] + qy * pa[1] + qz * pe2[1];
                    pz = g_ca_place.c[2] + qx * pe1[2] + qy * pa[2] + qz * pe2[2];
                    nx = mx * pe1[0] + my * pa[0] + mz * pe2[0];
                    ny = mx * pe1[1] + my * pa[1] + mz * pe2[1];
                    nz = mx * pe1[2] + my * pa[2] + mz * pe2[2];
                }
                float vx = M[0][0] * px + M[0][1] * py + M[0][2] * pz + M[0][3];
                float vy = M[1][0] * px + M[1][1] * py + M[1][2] * pz + M[1][3];
                float vz = M[2][0] * px + M[2][1] * py + M[2][2] * pz + M[2][3];
                float wx = M[0][0] * nx + M[0][1] * ny + M[0][2] * nz;
                float wy = M[1][0] * nx + M[1][1] * ny + M[1][2] * nz;
                float wz = M[2][0] * nx + M[2][1] * ny + M[2][2] * nz;
                float vl = sqrtf(vx * vx + vy * vy + vz * vz), wl = sqrtf(wx * wx + wy * wy + wz * wz);
                float face = vl > 0 && wl > 0 ? -(vx * wx + vy * wy + vz * wz) / (vl * wl) : 0;  /* > 0: turned to the camera */
                facing[i * (CA_SIDES + 1) + j] = face;
                /* the shader's fragment(), per vertex: rim minus noise, a hard body, the band outside it */
                float rims = powf(ca_sat(-face), L->rim_power);
                float n2 = ca_flame(dx * 4.2f + 5.0f + seed, dy * 1.0f * stretch - flow * 1.35f, dz * 4.2f + 1.0f);
                float rim = rims - n2 * L->erode * (0.55f + 0.45f * S[racer].unrest) + rims * L->outline;
                float body = ca_sat(rim * L->opacity);
                float band = (ca_sat((L->edge + rim) * L->opacity) - body) * L->brightness;
                float fade = ca_sat((u - 0.03f) * 7.0f) * (1.0f - 0.80f * ca_smooth(0.72f, 1.0f, u));
                float light = (body * L->fill + band) * fade * power * share * flicker * (g_ca_place.on ? g_ca_place.gain : 1.0f);
                if (trail > 0) light *= 1.0f - 0.5f * trail * u;
                GxVertex* o = &f->verts[f->nverts++];
                memset(o, 0, sizeof *o);
                o->pos[0] = px; o->pos[1] = py; o->pos[2] = pz;
                o->nrm[1] = 1.0f;
                float total = body * L->fill + band + 0.0001f, hot = shell ? 1.0f : band / total;  /* the veil is all edge colour */
                hot = ca_sat(hot + S[racer].white);
                for (int a = 0; a < 3; a++) o->col[0][a] = L->aura[a] + (L->rim[a] - L->aura[a]) * hot;
                if (rainbow > 0.01f) {  /* bands of every colour that wander over the flame and flash on */
                    const float hue = t * 1.9f + 0.9f * u + 0.16f * sinf(th * 2.0f + t * 5.0f) + 0.75f * n + (shell ? 0.35f : 0.0f);
                    const float flash = 0.82f + 0.18f * sinf(t * 31.0f + u * 6.0f);
                    for (int a = 0; a < 3; a++) {
                        const float c = ca_sat(fabsf((hue + (float)(3 - a) / 3.0f - floorf(hue + (float)(3 - a) / 3.0f)) * 6.0f - 3.0f) - 1.0f);
                        const float pastel = (0.12f + 0.88f * c) * (1.0f - 0.25f * hot) + 0.25f * hot;
                        o->col[0][a] += (pastel * flash - o->col[0][a]) * rainbow;
                    }
                }
                o->col[0][3] = light > 1.0f ? 1.0f : light;
                o->tex[0][0] = 5.0f * (float)j / CA_SIDES + seed;
                o->tex[0][1] = 0.9f * u * stretch - flow * 0.45f + seed * 0.3f;
            }
        }
        for (int i = 0; i < CA_RINGS; i++)
            for (int j = 0; j < CA_SIDES; j++) {
                const uint32_t a = (uint32_t)(i * (CA_SIDES + 1) + j), b = a + 1, c = a + CA_SIDES + 1, d = c + 1;
                const uint32_t tri[2][3] = {{a, c, b}, {b, c, d}};
                for (int q = 0; q < 2; q++) {
                    /* only what is turned away from the camera: the ball in front of it stays clear */
                    if (facing[tri[q][0]] > 0 || facing[tri[q][1]] > 0 || facing[tri[q][2]] > 0) continue;
                    for (int e = 0; e < 3; e++) f->idx[f->nidx++] = base + tri[q][e];
                }
            }
    }
    if (f->nidx > first) {
        if (texture >= 0 && L->detail > 0) {
            /* the texture multiplies the light; (1 - detail) of it is given back so the body stays whole */
            aura_submit(f, transform, first, texture, 0);
            if (L->detail < 1.0f) {
                /* second pass without the texture for the remaining share */
                const uint32_t n = f->nidx - first, v0 = f->nverts;
                if (f->nverts + need_v > f->cap_verts) gx_decode_sync();
                f->verts = grow(f->verts, &f->cap_verts, f->nverts + need_v, sizeof *f->verts);
                f->idx = grow(f->idx, &f->cap_idx, f->nidx + n, sizeof *f->idx);
                const uint32_t src = v0 - need_v, first2 = f->nidx;
                memcpy(f->verts + v0, f->verts + src, (size_t)need_v * sizeof *f->verts);
                for (uint32_t q = 0; q < need_v; q++) f->verts[v0 + q].col[0][3] *= 1.0f - L->detail;
                for (uint32_t q = 0; q < n; q++) f->idx[f->nidx++] = f->idx[first + q] + need_v;
                f->nverts += need_v;
                aura_submit(f, transform, first2, -1, 0);
            }
        } else aura_submit(f, transform, first, -1, 0);
    }
}

/* A flame laid out by the caller: see g_ca_place. slot 0-3 keeps its own clocks. */
static void flame_place_draw(const uint32_t* transform, const float c[3], const float axis[3], float radius, float height,
                             float cone, unsigned slot, unsigned profile) {
    float l = sqrtf(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    if (!(l > 0) || !(radius > 0)) return;
    g_ca_place.on = 1;
    for (int a = 0; a < 3; a++) { g_ca_place.c[a] = c[a]; g_ca_place.axis[a] = axis[a] / l; }
    g_ca_place.radius = radius; g_ca_place.height = height; g_ca_place.cone = cone;
    charge_aura_draw(transform, 191u | (1u << 8) | (1u << 10) | (40u << 12), slot, profile);
    g_ca_place.on = 0;
}

/* The bright heart of a ball of fire: a disc turned to the camera just in front of the ball, eaten at its edge by
 * rising noise into moving flames (a radial mask times four minus scrolling noise, cut with a hard edge: the way of
 * Binbun3D's "Stylized Flame FX" core shader, CC0 1.0, https://bun3d.com; no code or asset of the pack is used). */
static void flame_core_draw(const uint32_t* transform, const float c[3], float radius, int blue) {
    enum { RINGS = 12, SIDES = 36 };
    float M[3][4];
    memcpy(M, transform, sizeof M);
    float ax[3][3];
    for (int r = 0; r < 3; r++) {
        float l = sqrtf(M[r][0] * M[r][0] + M[r][1] * M[r][1] + M[r][2] * M[r][2]);
        if (!(l > 0)) return;
        for (int a = 0; a < 3; a++) ax[r][a] = M[r][a] / l;
    }
    const float flow = (float)((double)(platform_now_ns() % 3600000000000ull) / 1e9) * (blue ? 6.0f : 2.6f);
    GxFrame* f = frame();
    const uint32_t need_v = (RINGS + 1) * SIDES, need_i = RINGS * SIDES * 6;
    if (f->nverts + need_v > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + need_v, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + need_i, sizeof *f->idx);
    const uint32_t first = f->nidx, base = f->nverts;
    static const float hots[2][3] = {{1.0f, 0.96f, 0.62f}, {0.80f, 0.95f, 1.0f}}, warms[2][3] = {{1.0f, 0.42f, 0.05f}, {0.05f, 0.35f, 1.0f}};
    const float *hot = hots[blue != 0], *warm = warms[blue != 0];
    for (int i = 0; i <= RINGS; i++) {
        const float rr = (float)i / RINGS;
        for (int j = 0; j < SIDES; j++) {
            const float th = 6.2831853f * (float)j / SIDES, cs = cosf(th), sn = sinf(th);
            const float reach = radius * (blue ? 1.35f : 1.75f) * (1.0f + (blue ? 0.20f : 0.45f) * (sn > 0 ? sn : 0));  /* the flames stand higher above */
            const float x = cs * rr * reach, y = sn * rr * reach;
            const float noise = ca_flame(cs * rr * 3.1f, sn * rr * 3.1f - flow, 7.3f);
            float value = ((1.0f - rr) * 4.0f - (1.0f - noise)) / 4.0f;
            const float alpha = ca_smooth(0.16f, 0.34f, value);
            const float white = ca_smooth(0.30f, 0.75f, value);
            GxVertex* o = &f->verts[f->nverts++];
            memset(o, 0, sizeof *o);
            for (int a = 0; a < 3; a++) {
                o->pos[a] = c[a] + ax[0][a] * x + ax[1][a] * y + ax[2][a] * radius * 1.08f;
                o->col[0][a] = warm[a] + (hot[a] - warm[a]) * white;
            }
            o->nrm[1] = 1.0f;
            o->col[0][3] = alpha * 0.92f;
        }
    }
    for (int i = 0; i < RINGS; i++)
        for (int j = 0; j < SIDES; j++) {
            const uint32_t a = base + (uint32_t)(i * SIDES + j), b = base + (uint32_t)(i * SIDES + (j + 1) % SIDES);
            const uint32_t cc = a + SIDES, d = b + SIDES;
            const uint32_t tri[6] = {a, cc, b, b, cc, d};
            for (int e = 0; e < 6; e++) f->idx[f->nidx++] = tri[e];
        }
    aura_submit(f, transform, first, -1, 0);
}

/* Burning props. The draws of a living-fire texture (gx_texture.c: the ball and the blade of a re-fitted character's
 * attacks) are gathered while they follow one another; after the last one the prop gets its flames: a long prop (a
 * blade) a flame that runs from its widest place to its tip, a round one a bright heart and flames that rise. */
static struct { int n, live, kind; float pts[192][3]; uint32_t transform[12]; } g_fire_prop;
static int g_fire_draw_v0 = -1;

float g_fx_dbg_nodes[80][3];
int g_fx_dbg_n;

static void fire_prop_flush(void) {
    const int n = g_fire_prop.n;
    g_fire_prop.n = 0;
    g_fire_prop.live = 0;
    g_fire_pending = 0;
    if (n < 6) return;
    float (*P)[3] = g_fire_prop.pts;
    float lo[3], hi[3], c[3];
    for (int a = 0; a < 3; a++) { lo[a] = hi[a] = P[0][a]; }
    for (int i = 1; i < n; i++)
        for (int a = 0; a < 3; a++) { if (P[i][a] < lo[a]) lo[a] = P[i][a]; if (P[i][a] > hi[a]) hi[a] = P[i][a]; }
    for (int a = 0; a < 3; a++) c[a] = (lo[a] + hi[a]) * 0.5f;
    float cov[3][3] = {{0}}, axis[3] = {hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]};
    for (int i = 0; i < n; i++)
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++) cov[a][b] += (P[i][a] - c[a]) * (P[i][b] - c[b]);
    for (int it = 0; it < 12; it++) {  /* the direction of the longest spread */
        float v[3], l = 0;
        for (int a = 0; a < 3; a++) v[a] = cov[a][0] * axis[0] + cov[a][1] * axis[1] + cov[a][2] * axis[2];
        for (int a = 0; a < 3; a++) l += v[a] * v[a];
        l = sqrtf(l);
        if (!(l > 0)) break;
        for (int a = 0; a < 3; a++) axis[a] = v[a] / l;
    }
    float tlo = 0, thi = 0, wide = 0, wide_at = 0, mean = 0;
    for (int i = 0; i < n; i++) {
        float d[3] = {P[i][0] - c[0], P[i][1] - c[1], P[i][2] - c[2]};
        float t = d[0] * axis[0] + d[1] * axis[1] + d[2] * axis[2];
        float r2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] - t * t, r = r2 > 0 ? sqrtf(r2) : 0;
        if (t < tlo) tlo = t;
        if (t > thi) thi = t;
        if (r > wide) { wide = r; wide_at = t; }
        mean += sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    }
    mean /= (float)n;
    static int off = -1;
    if (off < 0) off = getenv("SR_NO_PROP_FLAMES") != NULL;
    if (off || !(mean > 0)) return;
    {   static int log = -1, left = 60;
        if (log < 0) log = getenv("SR_FXLOG") != NULL;
        if (log && left > 0 && g_fx_dbg_n) {  /* which of racer 0's joints are at the prop's two ends and at its own origin */
            float M[3][4], e[3][3];
            memcpy(M, g_fire_prop.transform, sizeof M);
            for (int k = 0; k < 3; k++) {
                const float t = k == 0 ? tlo : k == 1 ? thi : 0.0f;
                float m[3];
                for (int a = 0; a < 3; a++) m[a] = k == 2 ? 0.0f : c[a] + axis[a] * t;
                for (int a = 0; a < 3; a++) e[k][a] = M[a][0] * m[0] + M[a][1] * m[1] + M[a][2] * m[2] + M[a][3];
            }
            char line[200];
            int at = 0;
            for (int k = 0; k < 3; k++) {
                int best = -1; float bd = 1e30f;
                for (int i = 0; i < g_fx_dbg_n; i++) {
                    float d = 0;
                    for (int a = 0; a < 3; a++) d += (g_fx_dbg_nodes[i][a] - e[k][a]) * (g_fx_dbg_nodes[i][a] - e[k][a]);
                    if (d < bd) { bd = d; best = i; }
                }
                at += snprintf(line + at, sizeof line - (size_t)at, " %s: joint %d at %.2f;", k == 0 ? "low end" : k == 1 ? "high end" : "origin", best, sqrtf(bd));
            }
            rt_log("[fx] fire prop ends%s", line);
        }
        if (log && left > 0) { left--; float M[3][4]; memcpy(M, g_fire_prop.transform, sizeof M);
            rt_log("[fx] fire prop: kind %d, %d points, long %.2f wide %.2f (widest at %.2f of %.2f..%.2f), mean radius %.2f; scale %.2f, centre in view %.1f %.1f %.1f", g_fire_prop.kind, n, thi - tlo, wide, wide_at, tlo, thi, mean,
                   sqrtf(M[0][0] * M[0][0] + M[1][0] * M[1][0] + M[2][0] * M[2][0]), M[0][0] * c[0] + M[0][1] * c[1] + M[0][2] * c[2] + M[0][3],
                   M[1][0] * c[0] + M[1][1] * c[1] + M[1][2] * c[2] + M[1][3], M[2][0] * c[0] + M[2][1] * c[1] + M[2][2] * c[2] + M[2][3]); }
    }
    if (g_fire_prop.kind != 2 && wide > 0 && (thi - tlo) > 3.2f * wide) {  /* a blade: from the guard (its widest place) to the tip */
        const float sign = (thi - wide_at) > (wide_at - tlo) ? 1.0f : -1.0f;
        const float reach = (sign > 0 ? thi - wide_at : wide_at - tlo) * 1.12f;
        const float R = fmaxf(wide * 1.0f, (thi - tlo) * 0.13f);
        float at[3], dir[3];
        for (int a = 0; a < 3; a++) { at[a] = c[a] + axis[a] * (wide_at + sign * R * 0.6f); dir[a] = axis[a] * sign; }
        g_ca_place.gain = 1.6f;
        flame_place_draw(g_fire_prop.transform, at, dir, R, reach / R - 1.0f, 0.72f, 9, 5);
        g_ca_place.gain = 1.0f;
    } else {  /* a ball */
        float M[3][4], up[3];
        memcpy(M, g_fire_prop.transform, sizeof M);
        for (int a = 0; a < 3; a++) up[a] = M[1][a];  /* the screen's up, in the prop's own space */
        /* kind 2: the ball itself, in blue (so it is not taken for the boost's flame); kind 3: the hit effect's place,
         * a smaller ball of the same fire on the racer that was hit */
        const int kind = g_fire_prop.kind;
        /* (blue: smaller and denser than the solid ball it stands for, user 2026-12-23) */
        const float size = kind == 3 ? fminf(mean, 0.30f) * 0.80f : kind == 2 ? mean * 0.62f : mean;
        const unsigned look = kind >= 2 ? 6u : 5u;
        g_ca_place.gain = 1.6f;
        flame_place_draw(g_fire_prop.transform, c, up, size * (kind >= 2 ? 1.20f : 1.45f), 0.30f, 0.35f, kind == 3 ? 10 : 8, look);
        g_ca_place.gain = 1.0f;
        flame_core_draw(g_fire_prop.transform, c, size * 1.15f, kind >= 2);
    }
}

/* gx_draw, after each draw: was it a living-fire draw? */
static void fire_prop_after_draw(void) {
    if (g_fire_draw_v0 < 0) {
        if (g_fire_prop.live) fire_prop_flush();
        return;
    }
    gx_decode_sync();
    GxFrame* f = frame();
    const GxVertex* v = f->verts + g_fire_draw_v0;
    const uint32_t count = g_fire_draw_n;
    g_fire_draw_v0 = -1;
    /* (a flames-only draw was dropped before its vertices were counted in: they are still in the buffer) */
    if (!count || (uint32_t)(v - f->verts) + count > f->cap_verts) return;
    const uint32_t pm = ((uint32_t)v->pos[3] * 4) & 0xFFC;
    if (g_fire_prop.live && memcmp(g_fire_prop.transform, &g_gx.xf_mem[pm], sizeof g_fire_prop.transform)) fire_prop_flush();
    memcpy(g_fire_prop.transform, &g_gx.xf_mem[pm], sizeof g_fire_prop.transform);
    g_fire_prop.live = 1;
    g_fire_prop.kind = g_fire_draw_kind;
    g_fire_pending = 1;
    for (uint32_t i = 0; i < count && g_fire_prop.n < 192; i++, g_fire_prop.n++)
        for (int a = 0; a < 3; a++) g_fire_prop.pts[g_fire_prop.n][a] = v[i].pos[a];
}
