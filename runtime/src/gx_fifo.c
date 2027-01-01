/* The GameCube graphics pipe, from the CPU side:
 *
 *  - PI FIFO (0xCC00300C base, 0x3010 end, 0x3014 write pointer): every byte the game writes to the
 *    write-gather pipe (0xCC008000) is stored in RAM at the write pointer, which advances and wraps.
 *    That is how GXBeginDisplayList/GXEndDisplayList record display lists.
 *  - When the GP is linked to the CPU FIFO (CP control: read enable + GP link, immediate mode), the
 *    same bytes go to the command parser below, which decodes CP/XF/BP register loads, indexed
 *    loads, display-list calls and draws. Draws go to the renderer (gx_draw hook).
 *  - PE: the "draw done" (BP 0x45) and token (BP 0x47/0x48) commands raise the PE finish/token
 *    interrupts, so GXDrawDone, GXSetDrawSync and draw-sync callbacks run through the game's own
 *    handlers, when the parser reaches them.
 *  - The parser runs on its own thread (the "GP thread", core 2 on the Switch), as the real GP works
 *    in parallel with the CPU: the game thread only stores the pipe's bytes and appends them to a
 *    ring. Everything after (decoding, draw processing, frame building) happens on the GP thread.
 *    SR_GX_SYNC=1 parses on the game thread instead, as before (comparisons, debugging).
 *
 * Command formats follow YAGCD / Dolphin's OpcodeDecoding and VertexLoader (vertex sizes). */
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>

#include "gx.h"
#include "gx_render.h"
#include "runtime.h"
#include "rr_anim.h"
uint32_t g_ep_mtx[4][32][12];  /* Player Entry model matrices, by seat (rr_anim.c entry_view_measure) */
_Atomic int g_ep_n[4];

#define OS_INTERRUPT_PI_PE_TOKEN  18
#define OS_INTERRUPT_PI_PE_FINISH 19

GxState g_gx;

/* ---- PI FIFO ---- */
static uint32_t g_pi_base, g_pi_end, g_pi_wptr;  /* physical; wptr bit 26 = wrapped */
static uint32_t g_pi_regs[0x40];

/* ---- CP / PE registers (16-bit) ---- */
static uint16_t g_cp_mmio[0x40];
static uint16_t g_pe_mmio[0x80];
#define CP_CR      (g_cp_mmio[0x02 >> 1])
#define PE_INTRSR  (g_pe_mmio[0x0A >> 1])
#define PE_TOKEN   (g_pe_mmio[0x0E >> 1])
static mtx_t g_pe_lock;  /* PE status and token: the GP thread sets them, the CPU reads and clears */

/* SR_GPTL=<VI field>: a timeline of game/GP synchronisation for a few frames from that field (debugging
 * the multiplayer frame rate): game thread idle begin/end, PE finish/token raised, queued bytes */
size_t gx_gp_backlog(void);
static struct { uint64_t t; uint32_t field; char type; uint32_t a, b; } g_tl[4096];
static atomic_int g_tl_n;
static uint32_t g_tl_from;
static int g_tl_on = -1;
void gx_tl(char type, uint32_t a) {
    if (g_tl_on < 0) {
        const char* e = getenv("SR_GPTL");
        g_tl_from = e ? (uint32_t)strtoul(e, NULL, 0) : 0;
        g_tl_on = e != NULL;
    }
    if (!g_tl_on) return;
    uint32_t f = vi_field_count();
    if (f < g_tl_from) return;
    int i = atomic_fetch_add(&g_tl_n, 1);
    if (i < 4096) {
        g_tl[i].t = rt_ticks(); g_tl[i].field = f; g_tl[i].type = type; g_tl[i].a = a; g_tl[i].b = (uint32_t)gx_gp_backlog();
    } else if (i == 4096) {
        uint64_t t0 = g_tl[0].t;
        rt_log("[gptl] timeline from field %u (us since first event; type: I idle begin, i idle end, F PE finish, T token, V retrace; a; queued bytes)", g_tl_from);
        for (int k = 0; k < 4096; k++)
            rt_log("[gptl] %8.1f f%u %c %u q%u", (g_tl[k].t - t0) / 40.5, g_tl[k].field, g_tl[k].type, g_tl[k].a, g_tl[k].b);
        g_tl_on = 0;
    }
}

/* ---- the GP thread's own variables, written for every batch it parses, kept on cache lines of their
 * own: next to the game thread's write-gather state (written on every pipe store), they moved a
 * cache line between the two cores on every 32-byte burst. ---- */
static struct {
    _Alignas(64) _Atomic size_t ring_tail;  /* ring bytes consumed, ever */
    _Atomic uint64_t gp_busy;               /* ticks spent parsing (draw processing included) */
    atomic_int gp_sleeping;
    uint8_t* pend;                          /* bytes of the command being parsed */
    size_t pend_len, pend_cap;
    size_t need, parse_need;                /* see gp_feed / parse */
    int parse_depth;
} g_gpside;
#define g_ring_tail g_gpside.ring_tail
#define g_gp_busy g_gpside.gp_busy
#define g_gp_sleeping g_gpside.gp_sleeping
#define g_pend g_gpside.pend
#define g_pend_len g_gpside.pend_len
#define g_pend_cap g_gpside.pend_cap
#define g_need g_gpside.need
#define g_parse_need g_gpside.parse_need
#define g_parse_depth g_gpside.parse_depth

/* ---- command parser ---- */

static void pend_push(const uint8_t* p, size_t n) {
    if (g_pend_len + n > g_pend_cap) {
        g_pend_cap = (g_pend_len + n) * 2 + 4096;
        g_pend = realloc(g_pend, g_pend_cap);
        if (!g_pend) rt_fatal("out of memory (GX FIFO)");
    }
    memcpy(g_pend + g_pend_len, p, n);
    g_pend_len += n;
}

static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }

/* size of one vertex for VAT `vat`, from the current VCD/VAT CP registers */
static const int k_comp_size[8] = {1, 1, 2, 2, 4, 0, 0, 0};
static const int k_color_size[8] = {2, 3, 4, 2, 3, 4, 0, 0};

int gx_vertex_size(int vat) {
    uint32_t lo = g_gx.cp[0x50], hi = g_gx.cp[0x60];
    uint32_t a = g_gx.cp[0x70 + vat], b = g_gx.cp[0x80 + vat], cc = g_gx.cp[0x90 + vat];
    int size = 0;
    for (int i = 0; i < 9; i++) size += (lo >> i) & 1;  /* PNMTXIDX, TEX0..7 MTXIDX: one byte each */
    static const int idx_size[4] = {0, 0, 1, 2};
    /* position */
    int t = (lo >> 9) & 3;
    if (t == 1) size += ((a & 1) ? 3 : 2) * k_comp_size[(a >> 1) & 7];
    else size += idx_size[t];
    /* normal */
    t = (lo >> 11) & 3;
    if (t == 1) size += ((a >> 9) & 1 ? 9 : 3) * k_comp_size[(a >> 10) & 7];
    else if (t >= 2) size += idx_size[t] * (((a >> 9) & 1) && ((a >> 31) & 1) ? 3 : 1);
    /* colors */
    for (int c = 0; c < 2; c++) {
        t = (lo >> (13 + 2 * c)) & 3;
        int fmt = c == 0 ? (a >> 14) & 7 : (a >> 18) & 7;
        if (t == 1) size += k_color_size[fmt];
        else size += idx_size[t];
    }
    /* texture coordinates */
    static const struct { int word, cnt, fmt; } tex[8] = {
        {0, 21, 22}, {1, 0, 1}, {1, 9, 10}, {1, 18, 19}, {1, 27, 28}, {2, 5, 6}, {2, 14, 15}, {2, 23, 24}};
    for (int i = 0; i < 8; i++) {
        t = (hi >> (2 * i)) & 3;
        uint32_t w = tex[i].word == 0 ? a : tex[i].word == 1 ? b : cc;
        if (t == 1) size += (((w >> tex[i].cnt) & 1) ? 2 : 1) * k_comp_size[(w >> tex[i].fmt) & 7];
        else size += idx_size[t];
    }
    return size;
}

/* [perf] "draw done": how long after the game issued it (BP 0x45 stored into the pipe) the GP thread
 * reached it. The game waits for it at the end of each frame (GXDrawDone), so this is the GP thread's
 * share of the frame's critical path. */
static _Atomic uint64_t g_dd_issued, g_dd_wait, g_dd_max, g_dd_n;
void gx_drawdone_stats(uint64_t* total, uint64_t* max, uint64_t* n) {
    *total = atomic_exchange(&g_dd_wait, 0); *max = atomic_exchange(&g_dd_max, 0); *n = atomic_exchange(&g_dd_n, 0);
}
void gx_decode_sync(void);  /* gx_render.c: queued vertex decodes finished */
static _Atomic int g_pe_det_pending;  /* SR_DETCLOCK: PE updates waiting (gx_det_deliver) */
static struct { int finish, token, tok_irq; uint16_t tok; } g_pe_det;  /* under g_pe_lock */
static void pe_finish(void) {
    gx_decode_sync();  /* the game may reuse vertex arrays once it sees draw done */
    {
        uint64_t t0 = atomic_exchange(&g_dd_issued, 0);
        if (t0) {
            uint64_t d = rt_ticks() - t0;
            atomic_fetch_add(&g_dd_wait, d);
            atomic_fetch_add(&g_dd_n, 1);
            if (d > atomic_load(&g_dd_max)) atomic_store(&g_dd_max, d);
        }
    }
    mtx_lock(&g_pe_lock);
    gx_tl('F', 0);
    int ppc_detclock(void);
    if (ppc_detclock()) {  /* SR_DETCLOCK: the status and the interrupt wait for gx_det_deliver */
        g_pe_det.finish = 1;
        mtx_unlock(&g_pe_lock);
        atomic_store(&g_pe_det_pending, 1);
        return;
    }
    PE_INTRSR |= 0x8;  /* finish status */
    int irq = (PE_INTRSR & 0x2) != 0;
    mtx_unlock(&g_pe_lock);
    if (irq) os_raise_interrupt(OS_INTERRUPT_PI_PE_FINISH);
}

static void pe_token(uint16_t token, int irq) {
    gx_decode_sync();
    mtx_lock(&g_pe_lock);
    gx_tl('T', token | (unsigned)irq << 16);
    int ppc_detclock(void);
    if (ppc_detclock()) {  /* SR_DETCLOCK: the register, status and interrupt wait for gx_det_deliver */
        g_pe_det.token = 1;
        g_pe_det.tok = token;
        g_pe_det.tok_irq |= irq;
        mtx_unlock(&g_pe_lock);
        atomic_store(&g_pe_det_pending, 1);
        return;
    }
    PE_TOKEN = token;
    int raise = 0;
    if (irq) {
        PE_INTRSR |= 0x4;  /* token status */
        raise = (PE_INTRSR & 0x1) != 0;
    }
    mtx_unlock(&g_pe_lock);
    if (raise) os_raise_interrupt(OS_INTERRUPT_PI_PE_TOKEN);
}

/* SR_DETCLOCK: the GP thread reaches draw-done and token commands at times set by the host. What they
 * change (the token register, the status bits) and their interrupts wait here and are applied at a point
 * where no game thread is running (the CPU idles, or only a thread parked in a known wait loop runs:
 * vi.c, sched.c), or when the game reads a PE register (after the GP has caught up), so the game sees
 * them at the same place in its work every run. */
static int g_wg_n;  /* (defined below with the write-gather pipe) */
/* GPU work that could still wake a game thread: held PE updates, or commands the game thread wrote but
 * has not pushed to the GP yet (flushed when it idles, gx_pipe_idle) */
int gx_det_pending(void) { return atomic_load(&g_pe_det_pending) != 0 || *(volatile int*)&g_wg_n != 0; }
int gx_det_wg(void) { return *(volatile int*)&g_wg_n != 0; }  /* commands in the gather buffer, not pushed yet */
int gx_det_parts(void) { return (atomic_load(&g_pe_det_pending) != 0) | (*(volatile int*)&g_wg_n != 0) << 1; }  /* diagnostics */
int gx_det_deliver(void) {
    if (!atomic_exchange(&g_pe_det_pending, 0)) return 0;
    mtx_lock(&g_pe_lock);
    int raise_f = 0, raise_t = 0;
    if (g_pe_det.finish) {
        PE_INTRSR |= 0x8;
        raise_f = (PE_INTRSR & 0x2) != 0;
    }
    if (g_pe_det.token) {
        PE_TOKEN = g_pe_det.tok;
        if (g_pe_det.tok_irq) {
            PE_INTRSR |= 0x4;
            raise_t = (PE_INTRSR & 0x1) != 0;
        }
    }
    memset(&g_pe_det, 0, sizeof g_pe_det);
    mtx_unlock(&g_pe_lock);
    if (raise_f) os_raise_interrupt(OS_INTERRUPT_PI_PE_FINISH);
    if (raise_t) os_raise_interrupt(OS_INTERRUPT_PI_PE_TOKEN);
    return 1;
}

/* BP registers whose write is an action (draw done, tokens, EFB copy, TLUT load), not only state */
static int bp_is_action(uint32_t reg) { return reg == 0x45 || reg == 0x47 || reg == 0x48 || reg == 0x52 || reg == 0x65; }

static void load_bp(uint32_t v) {
    uint32_t reg = v >> 24, val = v & 0xFFFFFF;
    if (reg >= 0xE0 && reg <= 0xE7 && (val >> 23)) {  /* konstant color: same address, type bit set */
        if (g_gx.konst[reg - 0xE0] == val) return;  /* games rewrite unchanged state: nothing to snapshot */
        g_gx.konst[reg - 0xE0] = val;
        g_gx.regs_dirty = 1;
        gx_bp_written(reg, val);
        return;
    }
    if (reg != 0xFE) {  /* BP mask register: the next write only changes the masked bits */
        uint32_t m = g_gx.bp_mask, nv = (g_gx.bp[reg] & ~m) | (val & m);
        g_gx.bp_mask = 0xFFFFFF;
        if (nv == g_gx.bp[reg] && !bp_is_action(reg)) return;
        g_gx.bp[reg] = nv;
        g_gx.regs_dirty = 1;
    } else {
        g_gx.bp_mask = val;
        return;
    }
    switch (reg) {
    case 0x45: pe_finish(); break;                          /* PE_DONE: draw done */
    case 0x47: pe_token((uint16_t)val, 0); break;           /* PE_TOKEN */
    case 0x48: pe_token((uint16_t)val, 1); break;           /* PE_TOKEN_INT */
    default: break;
    }
    gx_bp_written(reg, g_gx.bp[reg]);
}

void gx_state_dirty(void);

static void load_xf(uint32_t addr, const uint8_t* data, uint32_t n) {
    if (addr == GX_XF_AIR_SHOE && (n == 13 || n == 25)) {
        uint32_t matrix[12], bend[12];
        for (int i = 0; i < 12; ++i) matrix[i] = rd32(data + 4 * i);
        for (int i = 0; n == 25 && i < 12; ++i) bend[i] = rd32(data + 52 + 4 * i);
        gx_draw_air_shoe(matrix, rd32(data + 48), n == 25 ? bend : NULL);
        return;
    }
    if (addr == GX_XF_CUSTOM_POSE && n == 4 && rd32(data + 4) == 0xFFFFFFFFu) {  /* the racer's state and its clock */
        void gx_custom_racer_state_set(unsigned racer, int state_id, uint32_t time_bits);
        gx_custom_racer_state_set(rd32(data), (int)rd32(data + 8), rd32(data + 12));
        return;
    }
    if (addr == GX_XF_CUSTOM_POSE && n >= 2 && n == 2 + rd32(data + 4) * 24u) {
        void gx_custom_racer_pose_set(unsigned racer, unsigned nodes, const uint8_t* words);
        gx_custom_racer_pose_set(rd32(data), rd32(data + 4), data + 8);
        return;
    }
    if (addr == GX_XF_CUSTOM_RACER && n == 31) {
        uint32_t matrix[24], w[5];
        float v[5];  /* time, then the game's blend: phase of the current clip, phase of the next, weight of the next */
        for (int i = 0; i < 24; i++) matrix[i] = rd32(data + 4 * i);
        w[0] = rd32(data + 104); w[1] = rd32(data + 112); w[2] = rd32(data + 116); w[3] = rd32(data + 120);
        memcpy(v, w, 4 * sizeof(float));
        void gx_draw_custom_racer(const uint32_t* board, const uint32_t* ground, unsigned racer, int anim_id, float time,
                                  int anim_from, float phase_from, float phase, float weight);
        gx_draw_custom_racer(matrix, matrix + 12, rd32(data + 96), (int)rd32(data + 100), v[0], (int)rd32(data + 108), v[1], v[2], v[3]);
        return;
    }
    if (addr == GX_XF_TK_POINT && n == 7) {
        const uint32_t at[6] = {rd32(data + 4), rd32(data + 8), rd32(data + 12), rd32(data + 16), rd32(data + 20), rd32(data + 24)};
        gx_draw_tk_point(rd32(data) & 255u, rd32(data) >> 8, at);
        return;
    }
    if (addr == GX_XF_BOOST_AURA && n == 14) {
        uint32_t matrix[12];
        for (int i = 0; i < 12; i++) matrix[i] = rd32(data + 4 * i);
        uint32_t style = rd32(data + 52);
        gx_draw_boost_aura(matrix, rd32(data + 48), (style >> 2) & 7u, style & 3u, style >> 8);
        return;
    }
    int changed = 0;
    uint32_t cw[12];
    int cam = (n == 12 && addr < 0x78) || (n == 9 && addr >= 0x400 && addr < 0x460);
    if (cam) {
        for (uint32_t i = 0; i < n; i++) cw[i] = rd32(data + 4 * i);
        unsigned seat = (g_gx.xf_reg[GX_XR_ENTRY_PREVIEW] & ~GX_ENTRY_PREVIEW_AIR_SHOES) >> GX_ENTRY_PREVIEW_SEAT_SHIFT;
        if (n == 12 && addr < 0x78 && seat >= 1 && seat <= 4) {
            unsigned player = seat - 1;
            int count = g_ep_n[player];
            if (count < 32) {
                memcpy(g_ep_mtx[player][count], cw, sizeof cw);
                g_ep_n[player] = count + 1;
            }
        }
    }
    for (uint32_t i = 0; i < n; i++, addr++) {
        uint32_t v = cam ? cw[i] : rd32(data + 4 * i);
        if (addr < 0x1000) {
            if (g_gx.xf_mem[addr] == v) continue;
            g_gx.xf_mem[addr] = v;
            g_gx.xfm_dirty |= 1u << ((addr >> 6) & 31);
            changed = 1;
        } else if (addr < 0x1100 && (addr < 0x1000 + GX_XR_ASPECT || addr > 0x1000 + GX_XR_WIDE_FLAGS)) {
            if (g_gx.xf_reg[addr - 0x1000] == v) continue;
            g_gx.xf_reg[addr - 0x1000] = v;
            if (addr - 0x1000 == GX_XR_RACER && !v) { void gx_racer_draw_ended(void); gx_racer_draw_ended(); }
            g_gx.regs_dirty = 1;
            changed = 1;
        }
    }
    /* a perspective projection the game built with an earlier screen setting: the current width
     * (settings.c settings_projection_fix) */
    uint32_t first = addr - n;
    if (first <= 0x1020 && addr > 0x1022 && g_gx.xf_reg[0x26] == 0) {
        float p0, p2;
        memcpy(&p0, &g_gx.xf_reg[0x20], 4);
        memcpy(&p2, &g_gx.xf_reg[0x22], 4);
        float settings_projection_fix(float built);
        float fx = p0 != 0.0f ? settings_projection_fix(fabsf(p2 / p0)) : 1.0f;
        if (fx != 1.0f) {
            p0 *= fx;
            memcpy(&g_gx.xf_reg[0x20], &p0, 4);
            g_gx.regs_dirty = 1;
            changed = 1;
        }
    }
    if (changed) gx_state_dirty();
}

/* LOAD_INDX_A..D: copy n words from an indexed array element into XF memory */
/* SR_DFF (gx_dff.c): memory the GP reads, recorded with the frame */
void gx_dff_memory(uint32_t addr, uint32_t size);
extern int g_dff_active;
/* stream positions (bytes ever written to the GP stream, as the game thread wrote them): rr_anim.c marks where a
 * racer's override starts and ends; an indexed matrix load parsed between the two marks takes its matrices (the
 * GP thread parses later than the game thread writes, so a flag set on the game thread would be wrong here) */
static uint64_t g_stream_w;     /* game thread: bytes submitted to the GP parser */
static uint64_t g_fed;          /* GP side: bytes fed to the parser */
static uint64_t g_cmd_pos;      /* GP side: stream position of the top-level command being run */
static uint64_t g_parse_base;   /* GP side: stream position of g_pend[0] */
static void load_indexed(int array, uint32_t v) {
    uint32_t index = v >> 16, n = ((v >> 12) & 0xF) + 1, addr = v & 0xFFF;
    uint32_t base = g_gx.cp[0xA0 + 12 + array] & 0x3FFFFFFF, stride = g_gx.cp[0xB0 + 12 + array] & 0xFF;
    uint32_t src = 0x80000000u | (base + index * stride);
    if (g_dff_active) gx_dff_memory(src, n * 4);
    for (uint32_t i = 0; i < n && addr + i < 0x1000; i++) {
        uint32_t w;
        if (!rr_anim_read(g_cmd_pos, src + 4 * i, &w)) w = ld32(src + 4 * i);  /* rr_anim.c */
        if (g_gx.xf_mem[addr + i] == w) continue;
        g_gx.xf_mem[addr + i] = w;
        g_gx.xfm_dirty |= 1u << (((addr + i) >> 6) & 31);
        gx_state_dirty();
    }
}

static size_t parse(const uint8_t* p, size_t len, int depth);

static void call_display_list(uint32_t addr, uint32_t size, int depth) {
    if (depth > 4 || size > 0x4000000) return;
    if (g_dff_active) gx_dff_memory(addr, size);
    const uint8_t* p = mem_phys(addr & 0x03FFFFFF);
    parse(p, size, depth + 1);
}

/* Parse complete commands from p[0..len); returns the bytes consumed (a partial command stays). */
/* at depth 0: the bytes the incomplete command at the end of the buffer needs in total (0: unknown),
 * so the write-gather pipe does not re-parse it on every store until it is complete */
/* g_parse_need; g_parse_depth: 0 = the immediate stream, more inside display lists (g_gpside) */

static size_t parse(const uint8_t* p, size_t len, int depth) {
    size_t i = 0;
    if (depth == 0) g_parse_need = 0;
    int saved_depth = g_parse_depth;
    g_parse_depth = depth;
    void gx_dff_cmd(const uint8_t* p, size_t n);
    size_t mark = 0;  /* SR_DFF: each whole command of the immediate stream is recorded after it ran */
    while (i < len) {
        if (g_dff_active && depth == 0 && i > mark) gx_dff_cmd(p + mark, i - mark);
        mark = i;
        if (depth == 0) g_cmd_pos = g_parse_base + i;
        uint8_t cmd = p[i];
        size_t left = len - i;
        if (cmd == 0x00) { i++; continue; }                             /* NOP */
        if (cmd == 0x08) {                                              /* LOAD_CP_REG */
            if (left < 6) break;
            g_gx.cp[p[i + 1]] = rd32(p + i + 2);
            i += 6;
            continue;
        }
        if (cmd == 0x10) {                                              /* LOAD_XF_REG */
            if (left < 5) break;
            uint32_t h = rd32(p + i + 1), n = (h >> 16) + 1;
            if (left < 5 + 4 * n) {
                if (depth == 0) g_parse_need = 5 + 4 * n;
                break;
            }
            load_xf(h & 0xFFFF, p + i + 5, n);
            i += 5 + 4 * n;
            continue;
        }
        if (cmd == 0x20 || cmd == 0x28 || cmd == 0x30 || cmd == 0x38) { /* LOAD_INDX_A..D */
            if (left < 5) break;
            load_indexed((cmd >> 3) & 3, rd32(p + i + 1));
            i += 5;
            continue;
        }
        if (cmd == 0x40) {                                              /* CALL_DL */
            if (left < 9) break;
            call_display_list(rd32(p + i + 1), rd32(p + i + 5), depth);
            i += 9;
            continue;
        }
        if (cmd == 0x44 || cmd == 0x48) { i++; continue; }              /* vertex cache invalidate */
        if (cmd == 0x61) {                                              /* LOAD_BP_REG */
            if (left < 5) break;
            load_bp(rd32(p + i + 1));
            i += 5;
            continue;
        }
        if ((cmd & 0xC0) == 0x80) {                                     /* draw primitive */
            if (left < 3) break;
            int vat = cmd & 7, prim = (cmd >> 3) & 7;
            uint32_t count = rd16(p + i + 1);
            size_t vsize = (size_t)gx_vertex_size(vat), total = 3 + vsize * count;
            if (left < total) {
                if (depth == 0) g_parse_need = total;
                break;
            }
            gx_draw(prim, vat, count, p + i + 3, (uint32_t)vsize);
            g_gx.draws++;
            i += total;
            continue;
        }
        if (!g_gx.bad_logged++)
            rt_log("[gx] unknown FIFO command %02X (depth %d); skipping a byte", cmd, depth);
        i++;
    }
    if (g_dff_active && depth == 0 && i > mark) gx_dff_cmd(p + mark, i - mark);
    g_parse_depth = saved_depth;
    return i;
}

/* g_need (g_gpside): pending bytes needed before parsing again (the incomplete command's size) */
unsigned long long g_pipe_stores, g_pipe_bytes;  /* for the [perf] line */

static void gp_feed(const uint8_t* p, size_t n) {
    pend_push(p, n);
    g_fed += n;
    if (g_pend_len < g_need) return;  /* the command being written is not complete yet */
    g_parse_base = g_fed - g_pend_len;
    size_t used = parse(g_pend, g_pend_len, 0);
    if (used) {
        memmove(g_pend, g_pend + used, g_pend_len - used);
        g_pend_len -= used;
    }
    g_need = g_parse_need;
}

/* ---- the GP thread: a single-producer (game thread), single-consumer ring of pipe bytes ---- */
#define RING_SIZE (16u << 20)
static uint8_t* g_ring;
static _Atomic size_t g_ring_head;  /* bytes written, ever (consumed: g_ring_tail, in g_gpside) */
static size_t g_tail_seen;          /* the game thread's last look at g_ring_tail */
static mtx_t g_gp_lock;
static cnd_t g_gp_cv, g_space_cv;
static int g_gx_async = 1;
uint64_t gx_render_wait_total(void);  /* gx_render.c: GP-thread ticks spent waiting for the render thread, ever */
static _Atomic uint64_t g_gp_wait;     /* those waits, since the last gx_gp_wait_ticks() */
uint64_t gx_gp_busy_ticks(void) { return atomic_exchange(&g_gp_busy, 0); }
uint64_t gx_gp_wait_ticks(void) { return atomic_exchange(&g_gp_wait, 0); }
static _Atomic uint64_t g_gp_busy_all;  /* never reset (frame_pacing.c measures it per frame) */
uint64_t gx_gp_busy_total(void) { return atomic_load_explicit(&g_gp_busy_all, memory_order_relaxed); }
/* FIFO bytes written but not yet processed by the GP thread (0 in synchronous mode) */
size_t gx_gp_backlog(void) {
    return atomic_load_explicit(&g_ring_head, memory_order_relaxed) - atomic_load_explicit(&g_ring_tail, memory_order_relaxed);
}

#define KICK_BYTES 32768u
static size_t g_kicked_at;  /* ring head at the last wake check (game thread only) */
static void ring_kick(void);
static void ring_push(const uint8_t* b, size_t n) {
    size_t head = atomic_load_explicit(&g_ring_head, memory_order_relaxed);
    /* the GP thread's position is read only when the ring looks full from the last look */
    if (head + n - g_tail_seen > RING_SIZE) g_tail_seen = atomic_load_explicit(&g_ring_tail, memory_order_acquire);
    while (head + n - g_tail_seen > RING_SIZE) {
        /* full: the GP is a whole ring behind; wait for it */
        mtx_lock(&g_gp_lock);
        cnd_signal(&g_gp_cv);
        if (head + n - atomic_load(&g_ring_tail) > RING_SIZE) {
            struct timespec ts;
            timespec_get(&ts, TIME_UTC);
            ts.tv_nsec += 1000000;
            if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
            cnd_timedwait(&g_space_cv, &g_gp_lock, &ts);
        }
        mtx_unlock(&g_gp_lock);
        g_tail_seen = atomic_load_explicit(&g_ring_tail, memory_order_acquire);
    }
    size_t off = head & (RING_SIZE - 1), first = n < RING_SIZE - off ? n : RING_SIZE - off;
    memcpy(g_ring + off, b, first);
    memcpy(g_ring, b + first, n - first);
    atomic_store_explicit(&g_ring_head, head + n, memory_order_release);
    /* wake a sleeping GP thread only once a batch has built up: waking it per 32-byte burst cost the
     * game thread thousands of futex calls per frame (~7 ms of a 3-4 player frame on the Switch).
     * Sync points (ring_kick) and the GP thread's own short timed wait cover the rest. */
    if (head + n - g_kicked_at >= KICK_BYTES) ring_kick();
}

/* wake the GP thread if it sleeps with work queued (sync points: the game is about to wait on it) */
static void ring_kick(void) {
    size_t head = atomic_load_explicit(&g_ring_head, memory_order_relaxed);
    g_kicked_at = head;
    if (atomic_load_explicit(&g_gp_sleeping, memory_order_acquire) &&
        head != atomic_load_explicit(&g_ring_tail, memory_order_acquire)) {
        mtx_lock(&g_gp_lock);
        cnd_signal(&g_gp_cv);
        mtx_unlock(&g_gp_lock);
    }
}

static int gp_thread(void* arg) {
    (void)arg;
    rt_thread_pin(2);
    rt_thread_lower_priority();
    profile_register_thread();
    const char* slow = getenv("SR_GPSLOW");
    double gp_slow = slow ? atof(slow) : 1.0;
    if (gp_slow > 1.0) rt_log("[gx] SR_GPSLOW: the GP thread takes %.1fx as long", gp_slow);
    for (;;) {
        size_t tail = atomic_load_explicit(&g_ring_tail, memory_order_relaxed);
        size_t head = atomic_load_explicit(&g_ring_head, memory_order_acquire);
        if (head == tail) {
            mtx_lock(&g_gp_lock);
            atomic_store(&g_gp_sleeping, 1);
            /* a short timed wait: the producer wakes this thread only per batch and at sync points */
            while (atomic_load(&g_ring_head) == tail) {
                struct timespec ts;
                timespec_get(&ts, TIME_UTC);
                ts.tv_nsec += 500000;
                if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
                cnd_timedwait(&g_gp_cv, &g_gp_lock, &ts);
            }
            atomic_store(&g_gp_sleeping, 0);
            mtx_unlock(&g_gp_lock);
            continue;
        }
        size_t off = tail & (RING_SIZE - 1), n = head - tail;
        if (n > RING_SIZE - off) n = RING_SIZE - off;  /* up to the end of the ring; the rest next time */
        if (n > 65536) n = 65536;
        uint64_t t0 = rt_ticks(), w0 = gx_render_wait_total();
        gp_feed(g_ring + off, n);
        if (gp_slow > 1.0) {  /* SR_GPSLOW: emulate a slower CPU (the Switch) on the PC */
            uint64_t until = t0 + (uint64_t)((rt_ticks() - t0) * gp_slow);
            while (rt_ticks() < until) {}
        }
        {
            /* work only: the time gx_render.c spent waiting for the render thread (a free frame, or the
             * previous frame still not taken) is back-pressure from the GPU, counted on its own */
            uint64_t w = gx_render_wait_total() - w0, d = rt_ticks() - t0;
            d = d > w ? d - w : 0;
            atomic_fetch_add_explicit(&g_gp_wait, w, memory_order_relaxed);
            atomic_fetch_add_explicit(&g_gp_busy, d, memory_order_relaxed);
            atomic_fetch_add_explicit(&g_gp_busy_all, d, memory_order_relaxed);
        }
        atomic_store_explicit(&g_ring_tail, tail + n, memory_order_release);
        if (head + 65536 - (tail + n) > RING_SIZE) {  /* the producer may be waiting for space */
            mtx_lock(&g_gp_lock);
            cnd_signal(&g_space_cv);
            mtx_unlock(&g_gp_lock);
        }
    }
    return 0;
}

/* ---- palette (TLUT) snapshots ----
 * A TLUT load (BP 0x64 source address, BP 0x65 TMEM address + size) copies the palette from RAM when
 * the GP processes it. The real GP does that within microseconds of the store; our GP thread can be
 * most of a frame behind, and by then the game may have rewritten that RAM (garbled UI colours,
 * worst on the Switch). So the game thread copies the palette at the moment it issues the load (the
 * SDK's GXLoadTlut writes BP registers as a 1-byte 0x61 store and a 4-byte store) and the GP thread
 * uses that copy for the matching immediate-mode load. Each copy carries the register values, so a
 * mismatch falls back to reading RAM. */
#define TLUT_SNAPS 4096
#define TLUT_DATA (4u << 20)
typedef struct { uint32_t v64, v65, off, len, end; } TlutSnap;  /* end: data-ring position after it */
static TlutSnap g_tsnap[TLUT_SNAPS];
static uint8_t* g_tdata;
static _Atomic uint32_t g_tsnap_head, g_tsnap_tail;  /* entries written / consumed, ever */
static uint32_t g_tdata_head;                         /* data bytes written, ever (game thread) */
static _Atomic uint32_t g_tdata_tail;                 /* data bytes released, ever (GP thread) */
static int g_prev_bp_prefix;                          /* the previous pipe store was the 1-byte 0x61 */
static uint32_t g_store_v64;                          /* the last BP 0x64 value stored by the game */
unsigned long long g_tsnap_used, g_tsnap_missed;      /* [perf] */

static void tlut_snapshot(uint32_t v65) {
    uint32_t src = ((g_store_v64 & 0xFFFFFF) << 5) & GX_PHYS_MASK, tmem = (v65 & 0x3FF) << 9, len = ((v65 >> 10) & 0x7FF) * 32;
    if (tmem + len > 0x100000) len = tmem < 0x100000 ? 0x100000 - tmem : 0;  /* gx_texture.c's TMEM */
    if (src + len > GUEST_RAM_SIZE || len > TLUT_DATA / 4) len = 0;
    uint32_t off = g_tdata_head % TLUT_DATA, skip = off + len > TLUT_DATA ? TLUT_DATA - off : 0;  /* no wrap inside one */
    /* wait for room: the GP thread is a whole ring behind (keeps the pairing in order) */
    while (atomic_load_explicit(&g_tsnap_head, memory_order_relaxed) - atomic_load_explicit(&g_tsnap_tail, memory_order_acquire) >= TLUT_SNAPS ||
           g_tdata_head + skip + len - atomic_load_explicit(&g_tdata_tail, memory_order_acquire) > TLUT_DATA)
        ring_kick();
    g_tdata_head += skip;
    off = g_tdata_head % TLUT_DATA;
    uint32_t h = atomic_load_explicit(&g_tsnap_head, memory_order_relaxed);
    TlutSnap* sn = &g_tsnap[h % TLUT_SNAPS];
    sn->v64 = g_store_v64; sn->v65 = v65; sn->off = off; sn->len = len;
    if (len) memcpy(g_tdata + off, mem_phys(src), len);
    g_tdata_head += len;
    sn->end = g_tdata_head;
    atomic_store_explicit(&g_tsnap_head, h + 1, memory_order_release);
}

/* the game thread's view of each pipe store (before it is gathered into bursts) */
static void tlut_watch(uint32_t v, int size) {
    if (size == 1) { g_prev_bp_prefix = (v & 0xFF) == 0x61; return; }
    if (size == 4 && g_prev_bp_prefix) {
        uint32_t reg = v >> 24;
        if (reg == 0x45 && (CP_CR & 0x11) == 0x11) atomic_store(&g_dd_issued, rt_ticks());  /* draw done, for [perf] */
        else if (reg == 0x64) g_store_v64 = v;
        else if (reg == 0x65 && (CP_CR & 0x11) == 0x11) tlut_snapshot(v);  /* immediate mode only: not recorded into a display list */
    }
    g_prev_bp_prefix = 0;
}

/* GP thread, BP 0x65 from the immediate stream: copy the palette the game had when it issued the
 * load into dst; returns 0 (read RAM instead) when there is no matching copy */
int gx_tlut_snapshot_copy(uint32_t v64, uint32_t v65, uint8_t* dst, uint32_t len) {
    if (!g_tdata || g_parse_depth) return 0;
    uint32_t t = atomic_load_explicit(&g_tsnap_tail, memory_order_relaxed);
    uint32_t h = atomic_load_explicit(&g_tsnap_head, memory_order_acquire);
    /* the next copy, or one of the next few (skipping stores that only looked like a TLUT load) */
    for (uint32_t k = 0; k < 4 && t + k != h; k++) {
        const TlutSnap* sn = &g_tsnap[(t + k) % TLUT_SNAPS];
        if (((sn->v65 ^ v65) & 0xFFFFFF) || ((sn->v64 ^ v64) & 0xFFFFFF)) continue;  /* bp[] keeps 24 bits */
        memcpy(dst, g_tdata + sn->off, len < sn->len ? len : sn->len);
        atomic_store_explicit(&g_tdata_tail, sn->end, memory_order_release);
        atomic_store_explicit(&g_tsnap_tail, t + k + 1, memory_order_release);
        g_tsnap_used++;
        return 1;
    }
    g_tsnap_missed++;
    return 0;
}

/* ---- write-gather pipe ---- */
static void pipe_write(uint32_t v, int size);
/* the write-gather buffer (see pipe_flush below) */
static uint8_t g_wg[32 + 4];  /* room for a store that crosses the 32-byte boundary */
static int g_wg_n;
/* rr_anim.c replaces a racer's bone matrices on their way to the GP (render only). Guest RAM must keep the
 * game's bytes (the FIFO is in RAM, and RAM is checksummed for online play): these are the game's bytes at
 * buffer offsets whose GP copy was replaced; burst_out writes them to RAM instead. */
static struct { uint8_t off, byte; } g_wg_fix[48];
static int g_wg_nfix;
static void wg_fix(int at, uint32_t orig) {
    for (int k = 0; k < 4 && g_wg_nfix < 48; k++) {
        g_wg_fix[g_wg_nfix].off = (uint8_t)(at + k);
        g_wg_fix[g_wg_nfix++].byte = (uint8_t)(orig >> (24 - 8 * k));
    }
}
void gx_pipe_write(uint32_t v, int size) {
    if (g_rr_pipe) {
        uint32_t orig = v;
        rr_anim_pipe(&v, size);
        if (v != orig) wg_fix(g_wg_n, orig);
    }
    /* the common case first (most of the ~50,000 stores a busy frame makes): a word that neither
     * follows a BP prefix byte (tlut_watch has nothing to do) nor completes a burst */
    if (size == 4 && !g_prev_bp_prefix && g_wg_n <= 24) {
        uint32_t be = __builtin_bswap32(v);
        memcpy(g_wg + g_wg_n, &be, 4);
        g_wg_n += 4;
        g_pipe_stores++;
        g_pipe_bytes += 4;
        return;
    }
    uint32_t prev = g_ppc_cur_fn;
    g_ppc_cur_fn = PROF_PIPE;
    pipe_write(v, size);
    g_ppc_cur_fn = prev;
}
/* The write-gather pipe collects stores into 32-byte bursts, as the hardware's does (the SDK's GXFlush
 * pads with 32 zero bytes to push the last one out); a burst goes to RAM and the GP at once. Accesses
 * to the PI and CP registers flush a partial one first (the game may be reading the FIFO pointers). */
static void burst_out(const uint8_t* b, int size);

static void pipe_flush(void) {
    if (g_wg_n) {
        int n = g_wg_n;
        g_wg_n = 0;
        burst_out(g_wg, n);
    }
    if (g_gx_async) ring_kick();
}

static void pipe_write(uint32_t v, int size) {
    if (g_tdata) tlut_watch(v, size);
    g_pipe_stores++;
    g_pipe_bytes += (unsigned)size;
    if (size == 4) {  /* the common case: one big-endian word */
        uint32_t be = __builtin_bswap32(v);
        memcpy(g_wg + g_wg_n, &be, 4);
        g_wg_n += 4;
    } else {
        for (int k = 0; k < size; k++) g_wg[g_wg_n++] = (uint8_t)(v >> (8 * (size - 1 - k)));
    }
    if (g_wg_n >= 32) {  /* a full burst; a store crossing the boundary carries over */
        burst_out(g_wg, 32);
        g_wg_n -= 32;
        memmove(g_wg, g_wg + 32, (size_t)g_wg_n);
    }
}

uint64_t gx_cmd_pos(void) { return g_cmd_pos; }
uint64_t gx_stream_pos(void) {
    return g_stream_w + ((CP_CR & 0x11) == 0x11 ? (unsigned)g_wg_n : 0);
}
/* Keep the producer's draw boundaries in the same byte stream as gx_cmd_pos().
 * Host markers reach the parser. Bursts recorded into a display list only reach RAM. */
static void gp_submit(const uint8_t* data, size_t size) {
    g_stream_w += size;
    if (g_gx_async) ring_push(data, size);
    else gp_feed(data, size);
}
static void burst_out(const uint8_t* gp, int size) {
    const uint8_t* b = gp;  /* what RAM gets: the game's bytes */
    uint8_t ram[36];
    if (g_wg_nfix) {
        memcpy(ram, gp, (size_t)size);
        int keep = 0;
        for (int i = 0; i < g_wg_nfix; i++) {
            if (g_wg_fix[i].off < size) ram[g_wg_fix[i].off] = g_wg_fix[i].byte;
            else { g_wg_fix[keep] = g_wg_fix[i]; g_wg_fix[keep++].off = (uint8_t)(g_wg_fix[i].off - size); }
        }
        g_wg_nfix = keep;
        b = ram;
    }
    /* into RAM at the PI write pointer: in one piece unless the FIFO wraps inside this burst */
    uint32_t w = g_pi_wptr & 0x03FFFFFF;
    uint32_t end = g_pi_end ? (g_pi_end & 0x03FFFFFF) + 32 : 0;  /* end is inclusive of the last 32 bytes */
    if (g_pi_end && w + (uint32_t)size < end && w + (uint32_t)size <= GUEST_RAM_SIZE) {
        memcpy(mem_phys(w), b, (size_t)size);
        g_pi_wptr = (g_pi_wptr & 0x04000000) | (w + (uint32_t)size);
    } else {
        for (int k = 0; k < size; k++) {
            w = g_pi_wptr & 0x03FFFFFF;
            if (g_pi_end && w < GUEST_RAM_SIZE) *mem_phys(w) = b[k];
            w++;
            if (g_pi_end && w >= end) {
                w = g_pi_base & 0x03FFFFFF;
                g_pi_wptr = w | 0x04000000;
            } else {
                g_pi_wptr = (g_pi_wptr & 0x04000000) | w;
            }
        }
    }
    if ((CP_CR & 0x11) == 0x11) {  /* GP read enable + linked: immediate mode */
        gp_submit(gp, (size_t)size);
    }
}

/* ---- register blocks ---- */
unsigned g_cp_reads, g_pe_reads;  /* [perf]: polling of GP status by the game */
uint32_t gx_cp_read(uint32_t off, int size) {
    g_cp_reads++;
    pipe_flush();
    off &= 0x7F;
    if (off == 0x00) return 0x000C;  /* SR: GP read idle + command idle */
    if (size == 4) return (uint32_t)g_cp_mmio[off >> 1] << 16 | g_cp_mmio[(off >> 1) + 1];
    return g_cp_mmio[off >> 1];
}
void gx_cp_write(uint32_t off, uint32_t v, int size) {
    pipe_flush();
    off &= 0x7F;
    if (size == 4) { g_cp_mmio[off >> 1] = (uint16_t)(v >> 16); g_cp_mmio[(off >> 1) + 1] = (uint16_t)v; }
    else g_cp_mmio[off >> 1] = (uint16_t)v;
}

uint32_t gx_pe_read(uint32_t off, int size) {
    g_pe_reads++;
    pipe_flush();  /* a game polling draw sync tokens waits for commands still in the gather buffer */
    {   /* SR_DETCLOCK: the GP finishes what was sent, then its held updates apply: the game reads the
         * same value every run */
        int ppc_detclock(void);
        if (ppc_detclock()) {
            while (gx_gp_backlog()) platform_sleep_ns(50000);
            gx_det_deliver();
        }
    }
    off &= 0xFF;
    mtx_lock(&g_pe_lock);
    uint32_t v = size == 4 ? (uint32_t)g_pe_mmio[off >> 1] << 16 | g_pe_mmio[(off >> 1) + 1] : g_pe_mmio[off >> 1];
    mtx_unlock(&g_pe_lock);
    return v;
}
void gx_pe_write(uint32_t off, uint32_t v, int size) {
    pipe_flush();
    off &= 0xFF;
    if (off == 0x0A) {  /* writing a 1 to a status bit clears it; the enable bits are stored */
        mtx_lock(&g_pe_lock);
        PE_INTRSR = (uint16_t)((PE_INTRSR & 0xC & ~v) | (v & 0x3));
        mtx_unlock(&g_pe_lock);
        return;
    }
    if (size == 4) { g_pe_mmio[off >> 1] = (uint16_t)(v >> 16); g_pe_mmio[(off >> 1) + 1] = (uint16_t)v; }
    else g_pe_mmio[off >> 1] = (uint16_t)v;
}

/* PI: interrupt cause/mask (0x00/0x04), FIFO base/end/write pointer (0x0C/0x10/0x14) */
uint32_t gx_pi_read(uint32_t off, int size) {
    (void)size;
    pipe_flush();
    off &= 0xFF;
    switch (off) {
    case 0x0C: return g_pi_base;
    case 0x10: return g_pi_end;
    case 0x14: return g_pi_wptr;
    case 0x2C: return 0x20000000u | 0x2;  /* console type: retail, Flipper rev */
    default: return g_pi_regs[off >> 2];
    }
}
void gx_pi_write(uint32_t off, uint32_t v, int size) {
    (void)size;
    pipe_flush();
    off &= 0xFF;
    switch (off) {
    case 0x0C: g_pi_base = v & 0x03FFFFE0; break;
    case 0x10: g_pi_end = v & 0x03FFFFE0; break;
    case 0x14: g_pi_wptr = v & 0x07FFFFE0; break;
    default: g_pi_regs[off >> 2] = v; break;
    }
}

int gx_async(void) { return g_gx_async; }
/* the game thread has nothing to run (sched.c): what it wrote reaches the GP now */
void gx_pipe_idle(void) { pipe_flush(); }

/* Queue a host presentation register in order with the guest's GX commands.
 * The guest FIFO RAM and write pointer receive only the original command bytes. */
static void gx_presentation_tag(uint8_t reg, unsigned tag) {
    const uint8_t marker[] = {0x10, 0, 0, 0x10, reg, (uint8_t)(tag >> 24), (uint8_t)(tag >> 16),
                              (uint8_t)(tag >> 8), (uint8_t)tag};
    pipe_flush();
    gp_submit(marker, sizeof marker);
}

void gx_mode_row(unsigned tag) { gx_presentation_tag(GX_XR_MODE_ROW, tag); }
void gx_vote_tag(unsigned tag) { gx_presentation_tag(GX_XR_VOTE, tag); }
void gx_entry_card(unsigned tag) { gx_presentation_tag(GX_XR_ENTRY_CARD, tag); }
void gx_solo_hud_tag(unsigned tag) { gx_presentation_tag(GX_XR_HUD_SEAT, tag); }
void gx_shared_standings(unsigned active) { gx_presentation_tag(GX_XR_STANDINGS, active); }
void gx_shadow_colors(uint32_t object) {
    static uint32_t previous;
    if (object == previous) return;
    previous = object;
    gx_presentation_tag(GX_XR_SHADOW_COLORS, object);
}

void gx_racer_tag(unsigned on) {
    static unsigned previous;
    if (on == previous) return;
    previous = on;
    gx_presentation_tag(GX_XR_RACER, on);
}

/* silver_tk.c: slot of total places where held objects are drawn, as the view sees them, each with how far it is
 * raised (three numbers each, in the view's space); total 0 = none */
void gx_tk_point(unsigned slot, unsigned total, const float* at) {
    uint8_t cmd[5 + 4 * 7] = {0x10, 0, 6, GX_XF_TK_POINT >> 8, GX_XF_TK_POINT & 255};
    uint32_t words[7] = {slot | total << 8, 0, 0, 0, 0, 0, 0};
    if (at) memcpy(words + 1, at, 6 * sizeof(uint32_t));
    for (int i = 0; i < 7; i++)
        for (int byte = 0; byte < 4; byte++)
            cmd[5 + 4 * i + byte] = (uint8_t)(words[i] >> (24 - 8 * byte));
    pipe_flush();
    gp_submit(cmd, sizeof cmd);
}

void gx_tk_tag(unsigned on) {
    static unsigned previous;
    if (on == previous) return;
    previous = on;
    gx_presentation_tag(GX_XR_TK, on);
}

void gx_entry_preview(unsigned active) {
    if (!active) gx_shadow_colors(0);
    gx_presentation_tag(GX_XR_ENTRY_PREVIEW, active);
}

/* bend (optional, 3x4): where the shin puts the shoe's own space, relative to the foot (the cuff follows it) */
void gx_air_shoe(const float* transform, unsigned side, const float* bend) {
    const int n = bend ? 25 : 13;
    uint8_t cmd[5 + 25 * 4] = {0x10, 0, (uint8_t)(n - 1), GX_XF_AIR_SHOE >> 8, GX_XF_AIR_SHOE & 255};
    uint32_t words[25];
    memcpy(words, transform, 12 * sizeof(uint32_t));
    words[12] = side;
    if (bend) memcpy(words + 13, bend, 12 * sizeof(uint32_t));
    for (int i = 0; i < n; ++i)
        for (int b = 0; b < 4; ++b)
            cmd[5 + 4 * i + b] = (uint8_t)(words[i] >> (24 - 8 * b));
    pipe_flush();
    gp_submit(cmd, (size_t)(5 + 4 * n));
}

void gx_custom_racer_state(unsigned racer, int state_id, float state_time) {
    uint8_t cmd[5 + 16] = {0x10, 0, 3, GX_XF_CUSTOM_POSE >> 8, GX_XF_CUSTOM_POSE & 255};
    uint32_t w[4] = {racer, 0xFFFFFFFFu, (uint32_t)state_id, 0};
    memcpy(&w[3], &state_time, 4);
    for (int i = 0; i < 4; i++)
        for (int b = 0; b < 4; b++) cmd[5 + 4 * i + b] = (uint8_t)(w[i] >> (24 - 8 * b));
    pipe_flush();
    gp_submit(cmd, sizeof cmd);
}

/* the base racer's skeleton as the game poses it this frame, for an added character that follows it (motion-map.ini
 * "follow"): per node its matrix relative to node 0 and its inverse bind matrix (3x4 rows each). Sent right before
 * that racer's gx_custom_racer_blend. */
void gx_custom_racer_pose(unsigned racer, unsigned nodes, const float* rel, const float* inv_bind) {
    static uint8_t cmd[5 + (2 + 160 * 24) * 4];
    if (!nodes || nodes > 160) return;
    const uint32_t count = 2 + nodes * 24;
    cmd[0] = 0x10; cmd[1] = (uint8_t)((count - 1) >> 8); cmd[2] = (uint8_t)(count - 1);
    cmd[3] = GX_XF_CUSTOM_POSE >> 8; cmd[4] = GX_XF_CUSTOM_POSE & 255;
    uint8_t* o = cmd + 5;
    const uint32_t head[2] = {racer, nodes};
    for (int i = 0; i < 2; i++) { o[0] = (uint8_t)(head[i] >> 24); o[1] = (uint8_t)(head[i] >> 16); o[2] = (uint8_t)(head[i] >> 8); o[3] = (uint8_t)head[i]; o += 4; }
    for (unsigned k = 0; k < nodes; k++)
        for (int part = 0; part < 2; part++) {
            const float* src = (part ? inv_bind : rel) + 12 * k;
            for (int i = 0; i < 12; i++) {
                uint32_t w;
                memcpy(&w, &src[i], 4);
                o[0] = (uint8_t)(w >> 24); o[1] = (uint8_t)(w >> 16); o[2] = (uint8_t)(w >> 8); o[3] = (uint8_t)w; o += 4;
            }
        }
    pipe_flush();
    gp_submit(cmd, 5 + count * 4);
}

void gx_custom_racer(const float* board, const float* ground, unsigned racer, int anim_id, float time) {
    gx_custom_racer_blend(board, ground, racer, anim_id, time, anim_id, -1.0f, -1.0f, 1.0f);
}

/* the game's own two-clip state: anim_from at phase_from (seconds on its own clock) blending to anim_id at phase by weight
 * (1 = all anim_id); a phase below 0 = not known, the clip runs on `time` */
void gx_custom_racer_blend(const float* board, const float* ground, unsigned racer, int anim_id, float time, int anim_from,
                           float phase_from, float phase, float weight) {
    uint8_t cmd[5 + 31 * 4] = {0x10, 0, 30, GX_XF_CUSTOM_RACER >> 8, GX_XF_CUSTOM_RACER & 255};
    uint32_t words[31];
    memcpy(words, board, 12 * sizeof(uint32_t));
    memcpy(words + 12, ground, 12 * sizeof(uint32_t));
    words[24] = racer;
    words[25] = (uint32_t)anim_id;
    memcpy(&words[26], &time, sizeof time);
    words[27] = (uint32_t)anim_from;
    memcpy(&words[28], &phase_from, sizeof phase_from);
    memcpy(&words[29], &phase, sizeof phase);
    memcpy(&words[30], &weight, sizeof weight);
    for (int i = 0; i < 31; i++)
        for (int byte = 0; byte < 4; byte++)
            cmd[5 + 4 * i + byte] = (uint8_t)(words[i] >> (24 - 8 * byte));
    pipe_flush();
    gp_submit(cmd, sizeof cmd);
}

void gx_boost_aura(const float* transform, uint32_t step, unsigned racer, int gold, unsigned flags) {
    uint8_t cmd[5 + 14 * 4] = {0x10, 0, 13, GX_XF_BOOST_AURA >> 8, GX_XF_BOOST_AURA & 255};
    uint32_t words[14];
    memcpy(words, transform, 12 * sizeof(uint32_t));
    words[12] = step;
    words[13] = (flags << 8) | ((racer & 7u) << 2) | (unsigned)gold;
    for (int i = 0; i < 14; i++)
        for (int byte = 0; byte < 4; byte++)
            cmd[5 + 4 * i + byte] = (uint8_t)(words[i] >> (24 - 8 * byte));
    pipe_flush();
    gp_submit(cmd, sizeof cmd);
}

/* SR_HUDTASK=1 (debug, presentation only): when the guest's current task (8021C314) changes, cpu.c's dispatch puts
 * a marker between the game's calls (XF 0x1078 = the first function the new task calls: its callback or first
 * helper; task slots are reused), so the one-picture view can name what drew an untagged HUD piece
 * (gx_render.c hudtask_debug). */
int g_hudtask_debug;  /* 1: SR_HUDTASK (every task named); 2: a Tag Mode room (its split-screen HUD task marked 1); 3: another
                       * room of two. In 2 and 3 the course map's task is marked GX_HUDTASK_MAP (own view, ownview_frame) */
/* Tag Mode in a room (netplay.c, every frame). The game's task 8191D498 draws Tag Mode's split-screen dressing over
 * the whole screen: each pair's shared air capsule on the seam between its two views, the dividing lines, the frames
 * round each view and their captions. In the one-picture view of a room those stood in the middle of the picture
 * (testers and a video, 2026-12-25: "texture mess"). Its draws are marked 1 in XF 0x1078 (the vote's tags have bit
 * 31 set) and left out there (gx_render.c); the player's own air meter at the right edge shows the pair's air. */
#define TAG_HUD_TASK 0x8191D498u
#define TAG_HUD_FILL 0x81828758u  /* the capsules' fill bars */
#define TAG_HUD_TEXT 0x8191F344u  /* their captions (HURRY, CAUTION!, DANGER!) */
#define MAP_HUD_TASK 0x81818A58u  /* the course map and the racers' heads on it */
static uint32_t g_hudtask_sent;  /* the mark the draws carry now */
void gx_hudtask_room(int mode) {  /* 0 no marks, 2 a Tag Mode room, 3 a room of two */
    if (g_hudtask_debug == 1 || g_hudtask_debug == mode) return;
    g_hudtask_debug = mode;
    if (!mode) {
        g_hudtask_sent = 0;
        const uint8_t marker[] = {0x10, 0, 0, 0x10, 0x78, 0, 0, 0, 0};
        pipe_flush();
        gp_submit(marker, sizeof marker);
    }
}
void gx_hudtask_check(uint32_t target) {
    static uint32_t last;
    uint32_t t = ld32(0x8021C314u);
    if (t == last) return;
    last = t;
    if (g_hudtask_debug >= 2) {
        const uint32_t v = target == MAP_HUD_TASK ? GX_HUDTASK_MAP
                         : g_hudtask_debug == 2 && (target == TAG_HUD_TASK || target == TAG_HUD_FILL || target == TAG_HUD_TEXT) ? 1u : 0u;
        if (v == g_hudtask_sent) return;
        g_hudtask_sent = v;
        target = v;
    }
    const uint8_t marker[] = {0x10, 0, 0, 0x10, 0x78, (uint8_t)(target >> 24), (uint8_t)(target >> 16),
                              (uint8_t)(target >> 8), (uint8_t)target};
    pipe_flush();
    gp_submit(marker, sizeof marker);
}

/* the CPU FIFO's bounds (PI FIFO base / end, physical): gx_dff.c */
void gx_pi_fifo_range(uint32_t* base, uint32_t* end) { *base = g_pi_base & 0x03FFFFFF; *end = g_pi_end & 0x03FFFFFF; }
void gx_dff_init(void);
void gx_init(void) {
    gx_dff_init();
    g_gx.bp_mask = 0xFFFFFF;
    mtx_init(&g_pe_lock, mtx_plain);
    g_hudtask_debug = getenv("SR_HUDTASK") && atoi(getenv("SR_HUDTASK")) > 0;
    if (getenv("SR_GX_SYNC")) {
        g_gx_async = 0;
        rt_log("[gx] SR_GX_SYNC: the FIFO is parsed on the game thread");
        return;
    }
    if (!getenv("SR_NOTLUTSNAP")) g_tdata = malloc(TLUT_DATA);  /* SR_NOTLUTSNAP=1: read palettes late, as before */
    g_ring = malloc(RING_SIZE);
    if (!g_ring) rt_fatal("cannot allocate the GP ring");
    mtx_init(&g_gp_lock, mtx_plain);
    cnd_init(&g_gp_cv);
    cnd_init(&g_space_cv);
    rt_thread_start(gp_thread, NULL);
}

/* SR_RBTEST (rbtest.c): this device's host-side state, saved and put back */
#include "rb_io.h"
size_t gx_fifo_rb_io(uint8_t* p, int put) { RB_BEGIN; RB_IO(g_pi_base); RB_IO(g_pi_end); RB_IO(g_pi_wptr); RB_IO(g_pi_regs); RB_IO(g_cp_mmio); RB_IO(g_pe_mmio); RB_IO(g_wg); RB_IO(g_wg_n); RB_IO(g_wg_fix); RB_IO(g_wg_nfix); RB_IO(g_prev_bp_prefix); RB_END; }
