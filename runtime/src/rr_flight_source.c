/* Load the flight source from the player's disc and sample it with Ninja Next.
 * This is a render-only cache. The game animation queue, motion banks, and
 * character model stay owned by the game. */
#include <stdio.h>
#include <stdlib.h>

#include "runtime.h"
#include "rr_anim.h"

enum {
    FLIGHT_NODES = 71,
    FLIGHT_SAMPLES = 128,
    SCRATCH_STATE = 0x81B04000u,
    SCRATCH_IN = 0x81B04100u,
    SCRATCH_OUT = 0x81B52000u,
    SCRATCH_MODEL = 0x81BF8000u,
    SCRATCH_TRS = 0x81BFB000u,
    SCRATCH_STACK = 0x81BFFF00u,
};

static int flight_loaded, flight_frames;
static float flight_first, flight_last, flight_rate;
static RrPose flight_pose[FLIGHT_SAMPLES];
static int flight_parent[FLIGHT_NODES];
static RrMtx flight_bind[FLIGHT_NODES], flight_local_bind[FLIGHT_NODES];

void f_81959DB8(Cpu* c);
void f_819594F4(Cpu* c);
void f_80074164(Cpu* c);
void f_80074D58(Cpu* c);

static float flight_float(uint32_t addr) {
    uint32_t word = ld32(addr);
    float value;
    memcpy(&value, &word, sizeof value);
    return value;
}

static uint32_t flight_le32(uint32_t addr) {
    return (uint32_t)ld8(addr) | (uint32_t)ld8(addr + 1) << 8 |
           (uint32_t)ld8(addr + 2) << 16 | (uint32_t)ld8(addr + 3) << 24;
}

static uint32_t native_unpack(const Cpu* cpu, const char* name) {
    uint32_t offset, size;
    if (!disc_find(name, &offset, &size) || size <= 32 || size > SCRATCH_OUT - SCRATCH_IN ||
        disc_read(offset, mem_phys(SCRATCH_IN), size) != size) return 0;
    uint32_t flags = ld32(SCRATCH_IN), length = ld32(SCRATCH_IN + 4);
    if ((flags & ~3u) != 0x80000000u || length < 32 || length > SCRATCH_MODEL - SCRATCH_OUT) return 0;

    memset(mem_phys(SCRATCH_STATE), 0, 0x50);
    st32(SCRATCH_STATE + 0x40, size);
    Cpu c = *cpu;
    c.r[1] = SCRATCH_STACK;
    c.r[3] = SCRATCH_STATE;
    c.r[4] = SCRATCH_OUT;
    c.r[5] = flags & 3u;
    c.r[6] = length;
    c.r[7] = c.r[8] = 0;
    f_81959DB8(&c);
    c = *cpu;
    c.r[1] = SCRATCH_STACK;
    c.r[3] = SCRATCH_STATE;
    c.r[4] = SCRATCH_IN + 32;
    c.r[5] = size - 32;
    c.r[6] = SCRATCH_STATE + 0x40;
    c.r[7] = SCRATCH_STATE + 0x44;
    f_819594F4(&c);
    return ld32(SCRATCH_STATE + 4) - ld32(SCRATCH_STATE) == length ? length : 0;
}

static uint32_t native_chunk_base(uint32_t file, uint32_t end) {
    if (file >= end || end - file < 32 || ld32(file) != 0x4E474946u) return 0;  /* NGIF */
    uint32_t size = flight_le32(file + 4);
    return size <= end - file - 20 ? file + 8 + size : 0;
}

static uint32_t native_chunk(uint32_t base, uint32_t end, uint32_t kind) {
    for (uint32_t pos = base; pos && pos <= end - 12;) {
        uint32_t size = flight_le32(pos + 4);
        if (size > end - pos - 8) break;
        if (ld32(pos) == kind) return pos;
        pos += size + 8;
    }
    return 0;
}

static int native_model(const Cpu* cpu, const char* name) {
    uint32_t bytes = native_unpack(cpu, name);
    if (!bytes) return 0;
    uint32_t end = SCRATCH_OUT + bytes, file = SCRATCH_OUT;
    while (file <= end - 32 && ld32(file) != 0x4E474946u) file += 16;
    uint32_t base = native_chunk_base(file, end);
    uint32_t chunk = native_chunk(base, end, 0x4E474F42u);  /* NGOB */
    if (!chunk || end - base < 0x34 || ld32(chunk + 8) > end - base - 0x34) return 0;
    uint32_t object = base + ld32(chunk + 8);
    uint32_t offset = ld32(object + 0x30), node_bytes = 0x80 * FLIGHT_NODES;
    if (ld32(object + 0x28) != FLIGHT_NODES || node_bytes > end - base || offset > end - base - node_bytes)
        return 0;
    uint32_t nodes = base + offset;
    uint32_t copy = SCRATCH_MODEL + 0x80;
    memset(mem_phys(SCRATCH_MODEL), 0, 0x80);
    st32(SCRATCH_MODEL + 0x28, FLIGHT_NODES);
    st32(SCRATCH_MODEL + 0x30, copy);
    memcpy(mem_phys(copy), mem_phys(nodes), node_bytes);
    return 1;
}

static int flight_source_model(const Cpu* cpu) {
    if (!native_model(cpu, "PP18")) return 0;
    uint32_t copy = ld32(SCRATCH_MODEL + 0x30);
    for (int i = 0; i < FLIGHT_NODES; i++) {
        uint32_t node = copy + 0x80 * (uint32_t)i;
        int parent = (int16_t)ld16(node + 6);
        if (parent >= i || parent < -1) return 0;
        flight_parent[i] = parent;
        RrMtx inverse;
        for (int r = 0; r < 3; r++) {
            for (int j = 0; j < 4; j++) {
                inverse[r][j] = flight_float(node + 0x30 + 4 * (r * 4 + j));
                if (!isfinite(inverse[r][j])) return 0;
            }
        }
        if (!rr_m_inv(flight_bind[i], inverse)) return 0;
        if (parent < 0) memcpy(flight_local_bind[i], flight_bind[i], sizeof(RrMtx));
        else {
            if (!rr_m_inv(inverse, flight_bind[parent])) return 0;
            rr_m_mul(flight_local_bind[i], inverse, flight_bind[i]);
        }
    }
    return 1;
}

/* Motion packs contain a group header followed by archive offsets. MS has a
 * second group-info word, so its offset table begins one word later. */
static uint32_t native_motion(uint32_t bytes, unsigned entry, unsigned offsets) {
    if (bytes < offsets || ld32(SCRATCH_OUT) != 1 ||
        ld16(SCRATCH_OUT + 10) != (offsets == 16 ? 20 : 10)) return 0;
    unsigned count = ld8(SCRATCH_OUT + 4);
    if (entry >= count || offsets + 4 * count > bytes) return 0;
    uint32_t start = ld32(SCRATCH_OUT + offsets + 4 * entry);
    if (start < offsets + 4 * count || start >= bytes) return 0;
    uint32_t stop = bytes;
    for (unsigned next = entry + 1; next < count; next++) {
        uint32_t offset = ld32(SCRATCH_OUT + offsets + 4 * next);
        if (!offset) continue;  /* unused slot */
        if (offset <= start || offset > bytes) return 0;
        stop = offset;
        break;
    }
    uint32_t end = SCRATCH_OUT + stop;
    uint32_t base = native_chunk_base(SCRATCH_OUT + start, end);
    uint32_t chunk = native_chunk(base, end, 0x4E474D4Fu);  /* NGMO */
    uint32_t nof = native_chunk(base, end, 0x4E4F4630u);  /* NOF0 */
    if (!chunk || !nof || nof <= base || nof - base < 24 || ld32(chunk + 8) > nof - base - 24) return 0;
    uint32_t motion = base + ld32(chunk + 8);
    if (ld32(motion) != 0x10020001u) return 0;  /* looping node motion with a stored frame rate */
    unsigned tracks = ld32(motion + 12);
    uint32_t list = ld32(motion + 16);
    if (!tracks || tracks > 256 || tracks * 40 > nof - base || list > nof - base - tracks * 40) return 0;
    for (unsigned i = 0; i < tracks; i++) {
        uint32_t track = base + list + i * 40;
        unsigned count = ld32(track + 28), stride = ld32(track + 32);
        uint32_t keys = ld32(track + 36);
        if (ld32(track + 8) >= FLIGHT_NODES || !stride || stride > 32 || count > (nof - base) / stride ||
            keys > nof - base - count * stride) return 0;
    }
    uint32_t nof_bytes = flight_le32(nof + 4);
    uint32_t fixups = ld32(nof + 8);
    if (nof_bytes < 8 || nof_bytes > end - nof - 8 || fixups > (nof_bytes - 8) / 4) return 0;
    for (unsigned i = 0; i < fixups; i++) {
        uint32_t field = ld32(nof + 16 + i * 4);
        if (field > nof - base - 4 || (field & 3)) return 0;
        uint32_t relative = ld32(base + field);
        if (relative > nof - base - 4) return 0;
        st32(base + field, base + relative);
    }
    return motion;
}

static uint32_t flight_source_motion(const Cpu* cpu) {
    /* The native Super Sonic flight uses skeletal entry 27 of PPO. */
    uint32_t motion = native_motion(native_unpack(cpu, "PPO"), 27, 12);
    if (!motion) return 0;
    flight_first = flight_float(motion + 4);
    flight_last = flight_float(motion + 8);
    flight_rate = flight_float(motion + 20);
    if (!isfinite(flight_first) || !isfinite(flight_last) || !isfinite(flight_rate) ||
        flight_last <= flight_first || flight_rate != 30.0f ||
        (flight_last - flight_first) * 2 + 1 > FLIGHT_SAMPLES) return 0;
    flight_frames = (int)lroundf((flight_last - flight_first) * 2) + 1;
    return flight_frames > 1 ? motion : 0;
}

void rr_flight_prepare(const Cpu* cpu) {
    if (flight_loaded) return;
    flight_loaded = -1;
    size_t bytes = 0x81C00000u - SCRATCH_STATE;
    uint8_t* backup = malloc(bytes);
    if (!backup) return;
    memcpy(backup, mem_phys(SCRATCH_STATE), bytes);
    const uint32_t globals = cpu->r[13] - 0x7660u;
    uint8_t saved_globals[16];
    memcpy(saved_globals, mem_phys(globals), sizeof saved_globals);
    uint32_t saved_fn = g_ppc_cur_fn, saved_lr = g_ppc_cur_lr;

    uint32_t motion = flight_source_model(cpu) ? flight_source_motion(cpu) : 0;
    int valid = motion != 0;
    if (motion) {
        for (int frame = 0; frame < flight_frames; frame++) {
            Cpu c = *cpu;
            c.r[1] = SCRATCH_STACK;
            c.r[3] = SCRATCH_TRS;
            c.r[4] = SCRATCH_MODEL;
            c.r[5] = motion;
            /* The racer clock advances 0.5 native frames per step and
             * samples just below the end before wrapping on the next step. */
            c.f[1].ps0 = fminf(flight_first + 0.5f * frame, flight_last - 0.001f);
            f_80074164(&c);
            for (int i = 0; i < FLIGHT_NODES; i++) {
                uint32_t addr = SCRATCH_TRS + 40 * i;
                for (int j = 0; j < 3; j++) {
                    flight_pose[frame].t[i][j] = flight_float(addr + 4 * j);
                    flight_pose[frame].s[i][j] = flight_float(addr + 28 + 4 * j);
                    valid &= isfinite(flight_pose[frame].t[i][j]) && isfinite(flight_pose[frame].s[i][j]);
                }
                float norm = 0;
                for (int j = 0; j < 4; j++) {
                    float q = flight_float(addr + 12 + 4 * j);
                    flight_pose[frame].q[i][j] = q;
                    norm += q * q;
                }
                valid &= isfinite(norm) && norm > 0.9f && norm < 1.1f;
            }
        }
    }
    if (valid) {
        flight_loaded = 1;
        rt_log("[flight] shared native clip: %.1f to %.1f at %.1f fps", flight_first, flight_last, flight_rate);
        if (getenv("SR_FLYLOG"))  /* which joints the clip moves: largest turn / shift / scale change over its frames */
            for (int i = 0; i < FLIGHT_NODES; i++) {
                float turn = 0, shift = 0, scale = 0;
                for (int f = 1; f < flight_frames; f++) {
                    const RrPose* a = &flight_pose[0]; const RrPose* b = &flight_pose[f];
                    float d = fabsf(a->q[i][0] * b->q[i][0] + a->q[i][1] * b->q[i][1] + a->q[i][2] * b->q[i][2] + a->q[i][3] * b->q[i][3]);
                    float ang = 2.0f * acosf(d > 1 ? 1 : d) * 57.2958f;
                    if (ang > turn) turn = ang;
                    for (int j = 0; j < 3; j++) {
                        float t = fabsf(a->t[i][j] - b->t[i][j]), k = fabsf(a->s[i][j] - b->s[i][j]);
                        if (t > shift) shift = t;
                        if (k > scale) scale = k;
                    }
                }
                rt_log("[flight] joint %d parent %d: turn %.1f deg, shift %.3f, scale %.3f (frame 0 scale %.2f %.2f %.2f)", i, flight_parent[i], turn, shift,
                       scale, flight_pose[0].s[i][0], flight_pose[0].s[i][1], flight_pose[0].s[i][2]);
            }
    } else {
        rt_log("[flight] native Super Sonic clip or source skeleton unavailable");
    }
    memcpy(mem_phys(globals), saved_globals, sizeof saved_globals);
    memcpy(mem_phys(SCRATCH_STATE), backup, bytes);
    g_ppc_cur_fn = saved_fn;
    g_ppc_cur_lr = saved_lr;
    free(backup);
}

/* The skate bank is kept separate from the live board bank used for gameplay.
 * Sample the player's original clips through the native evaluator. */
static int sample_skate_clip(const Cpu* cpu, uint32_t motion, float** data, unsigned* samples) {
    float first = flight_float(motion + 4), last = flight_float(motion + 8);
    if (!isfinite(first) || !isfinite(last) || last <= first ||
        last - first > 300 || flight_float(motion + 20) != 30.0f) return 0;
    unsigned count = (unsigned)ceilf((last - first) * 2.0f) + 1;
    enum { WORDS = RR_SKATE_NODES * 10 };
    float* clip = malloc((size_t)count * WORDS * sizeof *clip);
    if (!clip) return 0;
    for (unsigned step = 0; step < count; step++) {
        Cpu c = *cpu;
        c.r[1] = SCRATCH_STACK;
        c.r[3] = SCRATCH_TRS;
        c.r[4] = RR_SKATE_NODES;
        c.r[5] = 0;
        f_80074D58(&c);
        c = *cpu;
        c.r[1] = SCRATCH_STACK;
        c.r[3] = SCRATCH_TRS;
        c.r[4] = SCRATCH_MODEL;
        c.r[5] = motion;
        c.f[1].ps0 = fminf(first + step * 0.5f, last - 0.001f);
        f_80074164(&c);
        for (unsigned i = 0; i < WORDS; i++)
            clip[step * WORDS + i] = flight_float(SCRATCH_TRS + i * 4);
    }
    *data = clip;
    *samples = count;
    return 1;
}

static int skate_bank(const Cpu* cpu, const char* file, unsigned first, unsigned last,
                      unsigned offsets, const uint16_t slots[RR_SKATE_CLIPS],
                      float* clips[RR_SKATE_CLIPS], unsigned samples[RR_SKATE_CLIPS]) {
    uint32_t bytes = native_unpack(cpu, file);
    if (!bytes) {
        rt_log("[skates] Could not unpack %s", file);
        return 0;
    }
    uint32_t motions[RR_SKATE_CLIPS] = {0};
    for (unsigned i = 0; i < RR_SKATE_CLIPS; i++) {
        unsigned slot = slots[i];
        if (slot < first || slot > last) continue;
        unsigned entry = slot - first;
        if (entry >= RR_SKATE_CLIPS) return 0;
        if (!motions[entry]) motions[entry] = native_motion(bytes, entry, offsets);
        if (!motions[entry] || !sample_skate_clip(cpu, motions[entry], &clips[i], &samples[i])) {
            rt_log("[skates] Could not sample %s entry %u for clip %u", file, entry, i);
            return 0;
        }
    }
    return 1;
}

static int skate_slots(uint16_t slots[RR_SKATE_CLIPS]) {
    /* The stock skate action table and Shadow's complete PDS override list.
     * Game code applies the four action aliases after loading the banks. */
    const uint32_t skate_actions = 0x80118B70u;
    const uint32_t shadow_actions = 0x819CEDDCu;
    const unsigned first_shadow_slot = 87;
    const unsigned shadow_actions_count = 31;
    for (unsigned i = 0; i < RR_SKATE_CLIPS; i++) {
        unsigned slot = ld16(skate_actions + i * 2);
        if (slot >= first_shadow_slot) return 0;
        slots[i] = (uint16_t)slot;
    }
    if (ld8(shadow_actions + shadow_actions_count) != UINT8_MAX) return 0;
    for (unsigned entry = 0; entry < shadow_actions_count; entry++) {
        unsigned logical = ld8(shadow_actions + entry);
        if (logical >= RR_SKATE_CLIPS) return 0;
        slots[logical] = (uint16_t)(first_shadow_slot + entry);
    }
    slots[0] = slots[66];
    slots[23] = slots[22];
    slots[70] = slots[71] = slots[1];
    return 1;
}

int rr_skate_source(const Cpu* cpu, float* clips[RR_SKATE_CLIPS], unsigned samples[RR_SKATE_CLIPS]) {
    size_t bytes = 0x81C00000u - SCRATCH_STATE;
    uint8_t* backup = malloc(bytes);
    if (!backup) return 0;
    memcpy(backup, mem_phys(SCRATCH_STATE), bytes);
    uint32_t globals = cpu->r[13] - 0x7660u;
    uint8_t saved_globals[16];
    memcpy(saved_globals, mem_phys(globals), sizeof saved_globals);
    uint32_t saved_fn = g_ppc_cur_fn, saved_lr = g_ppc_cur_lr;

    uint16_t slots[RR_SKATE_CLIPS];
    int ready = skate_slots(slots);
    if (!ready) rt_log("[skates] Unknown skate action table");
    if (ready && !(ready = native_model(cpu, "PD70"))) rt_log("[skates] Could not load PD70 skeleton");
    ready = ready && skate_bank(cpu, "MS", 1, 86, 16, slots, clips, samples) &&
                skate_bank(cpu, "PDS", 87, 133, 12, slots, clips, samples);
    for (int i = 0; i < RR_SKATE_CLIPS; i++) ready &= clips[i] != NULL;
    memcpy(mem_phys(globals), saved_globals, sizeof saved_globals);
    memcpy(mem_phys(SCRATCH_STATE), backup, bytes);
    g_ppc_cur_fn = saved_fn;
    g_ppc_cur_lr = saved_lr;
    free(backup);
    return ready;
}

static void flight_mix(float* dest, const float* source, int n, float weight) {
    for (int i = 0; i < n; i++) dest[i] += (source[i] - dest[i]) * weight;
}

/* Quills in flight. Super Sonic's flight clip does not move his quills (SR_FLYLOG: joints 10-29 and 50-59 turn
 * under 0.4 degrees over the clip); the flutter seen on him is the game's own, on his model. Shadow's quills stayed
 * rigid (user, 2026-12-10). Here they get the same kind of motion, shaped for him: his quills curve up and back, so
 * the air lays them a little further back along the body and a wave runs from each root to its tip, larger toward
 * the tip, each quill out of step with its neighbours, with a smaller side-to-side part. More at speed.
 * Chains: three head quills (11-13, 14-16, 17-19), the side pair (20; 21-23, 24-26), the back spines (50; 51-53,
 * 54-56, 57-59). Turned about the body's side and up axes, written in each joint's own bind frame.
 * Picture only (the pose we draw). SR_QUILL=<lay>,<wave>,<speed> (degrees per joint, degrees per joint, x): tuning. */
static void flight_quills(const RrSkel* sk, RrPose* pose, float weight) {
    static float lay = 2.0f, wave = 6.0f, rate = 1.0f;
    static int read;
    if (!read) {
        read = 1;
        const char* e = getenv("SR_QUILL");
        if (e) sscanf(e, "%f,%f,%f", &lay, &wave, &rate);
    }
    float kmh = fabsf((float)ldf32(sk->racer + 0xAACu)) * 216.0f;
    float wind = 0.35f + 0.65f * (kmh > 220.0f ? 1.0f : kmh / 220.0f);
    float t = (float)(ld32(0x8021BB64u) % 36000u) * (1.0f / 60.0f) * rate;
    for (int i = 10; i < FLIGHT_NODES; i++) {
        if (!((i >= 11 && i <= 26) || (i >= 50 && i <= 59))) continue;
        int depth = 0, root = i;
        for (int j = i; j >= 0 && j != 9 && j != 6; j = flight_parent[j]) { depth++; root = j; }
        if (i == 20 || i == 50) depth = 0;          /* the shared roots only carry their quills */
        else if (root == 20 || root == 50) depth--;
        if (depth <= 0) continue;
        int quill = i >= 50 ? 5 + (i - 51) / 3 : i >= 21 ? 3 + (i - 21) / 3 : (i - 11) / 3;
        float phase = t * 6.2832f * 3.1f - (float)depth * 0.9f + (float)quill * 1.7f;
        float slow = sinf(t * 6.2832f * 0.7f + (float)quill * 2.3f);
        float up = (-lay + wave * (0.75f * sinf(phase) + 0.25f * slow)) * wind * weight * 0.0174533f;
        float side = wave * 0.35f * sinf(phase * 1.31f + 1.0f) * wind * weight * 0.0174533f;
        /* the body's side (x) and up (y) axes in this joint's bind frame: rows of its bind rotation */
        float ax[3] = {sk->rest[i][0][0], sk->rest[i][0][1], sk->rest[i][0][2]};
        float ay[3] = {sk->rest[i][1][0], sk->rest[i][1][1], sk->rest[i][1][2]};
        float qa[4], qb[4], q[4];
        rr_q_axis(qa, ax, up);
        rr_q_axis(qb, ay, side);
        rr_q_mul(q, pose->q[i], qa);
        rr_q_mul(pose->q[i], q, qb);
        rr_q_norm(pose->q[i]);
    }
}

int rr_flight_retarget(const RrSkel* sk, RrPose* pose, unsigned tick, float weight) {
    if (flight_loaded != 1 || sk->n != FLIGHT_NODES) return 0;
    for (int i = 0; i < FLIGHT_NODES; i++)
        if (!sk->has_rest[i] || sk->parent[i] != flight_parent[i]) return 0;
    static int logged;
    if (!logged) {
        logged = 1;
        rt_log("[flight] native clip bound to Super Shadow's 71-node skeleton");
    }
    const RrPose* source = &flight_pose[tick % (unsigned)flight_frames];
    float source_world[FLIGHT_NODES][4], target_world[FLIGHT_NODES][4];
    for (int i = 0; i < FLIGHT_NODES; i++) {
        int parent = flight_parent[i];
        float from[4], to[4], inv_from[4], delta[4], local[4];
        rr_q_from_m(from, flight_bind[i]);
        rr_q_from_m(to, sk->rest[i]);
        memcpy(inv_from, (float[4]){-from[0], -from[1], -from[2], from[3]}, sizeof inv_from);
        if (parent < 0) memcpy(source_world[i], source->q[i], sizeof source_world[i]);
        else rr_q_mul(source_world[i], source_world[parent], source->q[i]);
        rr_q_mul(delta, source_world[i], inv_from);
        rr_q_mul(target_world[i], delta, to);
        rr_q_norm(target_world[i]);
        if (parent < 0) memcpy(local, target_world[i], sizeof local);
        else {
            const float* q = target_world[parent];
            const float inv[4] = {-q[0], -q[1], -q[2], q[3]};
            rr_q_mul(local, inv, target_world[i]);
        }

        /* Retain each Shadow bind length. Rotate the source's animated
         * translation from its parent's bind axes into Shadow's parent axes. */
        RrMtx target_bind;
        if (parent < 0) memcpy(target_bind, sk->rest[i], sizeof target_bind);
        else {
            RrMtx inverse;
            if (!rr_m_inv(inverse, sk->rest[parent])) return 0;
            rr_m_mul(target_bind, inverse, sk->rest[i]);
        }
        float t[3], movement[3];
        for (int j = 0; j < 3; j++) movement[j] = source->t[i][j] - flight_local_bind[i][j][3];
        if (parent >= 0) {
            float qsrc[4], qdst[4], inv[4];
            rr_q_from_m(qsrc, flight_bind[parent]);
            rr_q_from_m(qdst, sk->rest[parent]);
            memcpy(inv, (float[4]){-qdst[0], -qdst[1], -qdst[2], qdst[3]}, sizeof inv);
            rr_q_mul(delta, inv, qsrc);
            rr_q_rotate(movement, delta, movement);
        }
        for (int j = 0; j < 3; j++) t[j] = target_bind[j][3] + movement[j];
        if (i != 2) {
            flight_mix(pose->t[i], t, 3, weight);
            rr_q_slerp(pose->q[i], pose->q[i], local, weight);
            flight_mix(pose->s[i], source->s[i], 3, weight);
        }
    }
    flight_quills(sk, pose, weight);
    return 1;
}
