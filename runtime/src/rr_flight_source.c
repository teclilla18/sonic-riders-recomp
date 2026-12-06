/* Load the flight source from the player's disc and sample it with Ninja Next.
 * This is a render-only cache. The game animation queue, motion banks, and
 * character model stay owned by the game. */
#include <stdlib.h>

#include "runtime.h"
#include "rr_anim.h"

enum {
    FLIGHT_NODES = 71,
    FLIGHT_SAMPLES = 128,
    SCRATCH_STATE = 0x81B3F000u,
    SCRATCH_IN = 0x81B40000u,
    SCRATCH_OUT = 0x81B86000u,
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

static uint32_t flight_unpack(const Cpu* cpu, const char* name) {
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

static uint32_t flight_chunk_base(uint32_t file, uint32_t end) {
    if (file >= end || end - file < 32 || ld32(file) != 0x4E474946u) return 0;  /* NGIF */
    uint32_t size = flight_le32(file + 4);
    return size <= end - file - 20 ? file + 8 + size : 0;
}

static uint32_t flight_chunk(uint32_t base, uint32_t end, uint32_t kind) {
    for (uint32_t pos = base; pos && pos <= end - 12;) {
        uint32_t size = flight_le32(pos + 4);
        if (size > end - pos - 8) break;
        if (ld32(pos) == kind) return pos;
        pos += size + 8;
    }
    return 0;
}

static int flight_source_model(const Cpu* cpu) {
    uint32_t bytes = flight_unpack(cpu, "PP18");
    if (!bytes) return 0;
    uint32_t end = SCRATCH_OUT + bytes, file = SCRATCH_OUT;
    while (file <= end - 32 && ld32(file) != 0x4E474946u) file += 16;
    uint32_t base = flight_chunk_base(file, end);
    uint32_t chunk = flight_chunk(base, end, 0x4E474F42u);  /* NGOB */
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

static uint32_t flight_source_motion(const Cpu* cpu) {
    uint32_t bytes = flight_unpack(cpu, "PPO");
    if (!bytes) return 0;
    uint32_t end = SCRATCH_OUT + bytes;
    unsigned groups = ld32(SCRATCH_OUT);
    /* The board bank binds logic ID 34 (runtime motion table slot 114) to
     * skeletal entry 27. Check the archive and Ninja metadata before use. */
    unsigned entry = 27;
    if (groups != 1 || ld8(SCRATCH_OUT + 4) <= entry + 1 || ld16(SCRATCH_OUT + 10) != 10) return 0;
    uint32_t start = ld32(SCRATCH_OUT + 12 + 4 * entry);
    uint32_t stop = ld32(SCRATCH_OUT + 12 + 4 * (entry + 1));
    if (start >= stop || stop > bytes) return 0;
    end = SCRATCH_OUT + stop;
    uint32_t base = flight_chunk_base(SCRATCH_OUT + start, end);
    uint32_t chunk = flight_chunk(base, end, 0x4E474D4Fu);  /* NGMO */
    uint32_t nof = flight_chunk(base, end, 0x4E4F4630u);  /* NOF0 */
    if (!chunk || !nof || nof - base < 24 || ld32(chunk + 8) > nof - base - 24) return 0;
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
    if (nof_bytes < 8 || fixups > (nof_bytes - 8) / 4) return 0;
    for (unsigned i = 0; i < fixups; i++) {
        uint32_t field = ld32(nof + 16 + i * 4);
        if (field > nof - base - 4 || (field & 3)) return 0;
        uint32_t relative = ld32(base + field);
        if (relative > nof - base - 4) return 0;
        st32(base + field, base + relative);
    }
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
    } else {
        rt_log("[flight] native Super Sonic clip or source skeleton unavailable");
    }
    memcpy(mem_phys(globals), saved_globals, sizeof saved_globals);
    memcpy(mem_phys(SCRATCH_STATE), backup, bytes);
    g_ppc_cur_fn = saved_fn;
    g_ppc_cur_lr = saved_lr;
    free(backup);
}

static void flight_mix(float* dest, const float* source, int n, float weight) {
    for (int i = 0; i < n; i++) dest[i] += (source[i] - dest[i]) * weight;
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
    return 1;
}
