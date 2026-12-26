/* Serial Interface (0xCC006400): the controller ports, modelled at the register level so the game's
 * own SI and PAD libraries (type detection, origin, polling, rumble) run recompiled. Port 1 always
 * holds a standard controller; ports 2-4 hold one while the host has a controller for that player
 * (input_connected), so the game sees controllers plugged in and out. All are fed by input_get_pad.
 * Registers and the controller protocol: YAGCD "SI", Dolphin's SerialInterface / SI_DeviceGCController. */
#include <stdlib.h>
#include <string.h>

#include "runtime.h"

#define OS_INTERRUPT_PI_SI 20


/* SR_DETCLOCK (online play groundwork): the controllers are read once per game frame (si_det_latch, at
 * the frame end) and every poll in the next frame sees that state, so the game sees the same input
 * on the same frame in every run, whenever its own polls happen */
/* 0-3: the 4 SI ports; 4-7: logical seats 5-8 (seats.c), which have no SI port */
#define PAD_NEUTRAL {0, 0x80, 0x80, 0x80, 0x80, 0, 0}
static GcPad g_det_latch[8] = {PAD_NEUTRAL, PAD_NEUTRAL, PAD_NEUTRAL, PAD_NEUTRAL,
                               PAD_NEUTRAL, PAD_NEUTRAL, PAD_NEUTRAL, PAD_NEUTRAL};
void si_det_latch(void) {
    void netplay_latch(GcPad* pads);
    int seats_extra(void), netplay_extra_seats(void);
    void seats_frame(void);
    int seats_camera_frame(void);
    netplay_latch(g_det_latch);  /* live, recorded, replayed or exchanged with another machine (netplay.c) */
    if (!netplay_extra_seats())  /* SR_SEATS (tests): seats 5-8 from the input script */
        for (int i = 0; i < seats_extra(); i++) {
            GcPad p = PAD_NEUTRAL;
            input_script_apply(4 + i, &p);
            g_det_latch[4 + i] = p;
        }
    { void seats_draw_end(void); seats_draw_end(); }
    seats_frame();
    seats_camera_frame();
}
void si_extra_pad(int seat, GcPad* p) { *p = g_det_latch[4 + (seat & 3)]; }
/* the pad a viewport's right-stick look reads (cam_presets.c): the step's latched pad under the deterministic clock
 * (online, recordings: the same on every machine), else the live pad */
void si_camera_pad(int ch, GcPad* p) {
    int ppc_detclock(void);
    if (ppc_detclock()) *p = g_det_latch[ch & 3];
    else input_get_pad(ch, p);
}
static void get_pad(int ch, GcPad* p) {
    int ppc_detclock(void); int perftest_on(void); void perftest_pad(GcPad* p);
    if (perftest_on()) perftest_pad(p);  /* SR_PERFTEST: no controllers (perftest.c) */
    else if (ppc_detclock()) *p = g_det_latch[ch & 3];
    else {
        input_get_pad(ch, p);
        auto_spin_pad(ch, p, -1);  /* read live: timed by the video fields */
    }
}

static uint32_t g_out[4];        /* SICnOUTBUF: the poll command (0x40 0x03 motor) */
static uint32_t g_poll, g_comcsr, g_status, g_exilk;
static uint8_t g_buf[128];       /* SI I/O buffer for SITransfer */
static uint32_t g_inl_latched[4];

#define COMCSR_TCINT     0x80000000u
#define COMCSR_TCINTMSK  0x40000000u
#define COMCSR_RDSTINT   0x10000000u
#define COMCSR_RDSTINTMSK 0x08000000u

/* SR_DETCLOCK: which ports have a controller is fixed for the run (port 0, or ports 0..SR_PADS-1), not
 * live hot-plugging: a gamepad the host finds a moment later would change what the game's controller
 * detection sees from one run to the next (online, the session decides the ports) */
static int connected(int ch) {
    int netplay_ports(void);
    if (netplay_in_session()) return ch < netplay_ports();
    int ppc_detclock(void);
    /* fixed ports only for online play, recordings, replays and tests (SR_PADS). Time Attack uploads also turn the
     * fixed clock on for the whole session; there a controller switched on later was never seen, so player 2 could
     * not join at Player Entry (user, 2026-12-14): plugging in stays live offline */
    static int fixed_env = -1;
    if (fixed_env < 0)
        fixed_env = getenv("SR_PADS") || getenv("SR_RECORD") || getenv("SR_REPLAY") || getenv("SR_NET");
    if (ppc_detclock() && (fixed_env || netplay_in_session())) {
        static int ports = -1;
        int netplay_ports(void);
        if (ports < 0) {
            const char* n = getenv("SR_PADS");
            ports = n && atoi(n) > 1 ? atoi(n) : 1;
            if (getenv("SR_RECORD") || getenv("SR_REPLAY") || getenv("SR_NET")) ports = netplay_ports();  /* the recording / session decides */
        }
        return ch < ports;
    }
    return ch == 0 || input_connected(ch);
}

/* the controller's analog origin: neutral sticks, triggers released */
static void origin(uint8_t* r) {
    static const uint8_t o[10] = {0x00, 0x80, 0x80, 0x80, 0x80, 0x80, 0x1F, 0x1F, 0x00, 0x00};
    memcpy(r, o, 10);
}

static void transfer(void) {
    int ch = (int)((g_comcsr >> 1) & 3);
    uint32_t out_len = (g_comcsr >> 16) & 0x7F, in_len = (g_comcsr >> 8) & 0x7F;
    if (!out_len) out_len = 128;
    if (!in_len) in_len = 128;
    uint8_t resp[128];
    memset(resp, 0, sizeof resp);
    int ok = connected(ch);
    if (ok) {
        switch (g_buf[0]) {
        case 0x00: case 0xFF:              /* type: standard controller */
            resp[0] = 0x09; resp[1] = 0x00; resp[2] = 0x00;
            break;
        case 0x41: case 0x42:              /* origin / recalibrate */
            origin(resp);
            break;
        case 0x40: {                       /* direct poll */
            GcPad p;
            get_pad(ch, &p);
            uint16_t b = p.buttons | 0x0080;
            resp[0] = (uint8_t)(b >> 8); resp[1] = (uint8_t)b;
            resp[2] = p.stick_x; resp[3] = p.stick_y; resp[4] = p.c_x; resp[5] = p.c_y;
            resp[6] = p.trig_l; resp[7] = p.trig_r;
            break;
        }
        default:
            rt_log("[si] unhandled controller command %02X", g_buf[0]);
            break;
        }
        memcpy(g_buf, resp, in_len);
        g_status &= ~(0x08000000u >> (8 * ch));          /* NOREP clear */
    } else {
        g_status |= 0x08000000u >> (8 * ch);             /* no response */
    }
    (void)out_len;
    g_comcsr &= ~1u;
    g_comcsr |= COMCSR_TCINT;
    if (!ok) g_comcsr |= 0x20000000u;                    /* COMERR */
    else g_comcsr &= ~0x20000000u;
    if (g_comcsr & COMCSR_TCINTMSK) os_raise_interrupt(OS_INTERRUPT_PI_SI);
}

/* polled input: the response of channel `ch` to its poll command, as INBUFH / INBUFL */
static void poll_response(int ch, uint32_t* hi, uint32_t* lo) {
    GcPad p;
    get_pad(ch, &p);
#ifdef __SWITCH2__
    if (ch == 0) {
        static unsigned last;
        static uint64_t reported;
        uint64_t now = platform_now_ns();
        if (last != p.buttons || now - reported > 2000000000ULL) {
            rt_log("[si2] INBUF guest delivery buttons=%04X stick=%u,%u", p.buttons, p.stick_x, p.stick_y);
            last = p.buttons; reported = now;
        }
    }
#endif
#ifdef __SWITCH2__
    if (ch == 0) {
        static unsigned last_buttons;
        static uint64_t last_log;
        uint64_t now = platform_now_ns();
        if (p.buttons != last_buttons || now - last_log > 2000000000ULL) {
            rt_log("[si2] guest poll buttons=%04X stick=%u,%u triggers=%u,%u", p.buttons, p.stick_x, p.stick_y, p.trig_l, p.trig_r);
            last_buttons = p.buttons; last_log = now;
        }
    }
#endif
    uint16_t b = p.buttons | 0x0080;
    *hi = (uint32_t)b << 16 | (uint32_t)p.stick_x << 8 | p.stick_y;
    *lo = (uint32_t)p.c_x << 24 | (uint32_t)p.c_y << 16 | (uint32_t)p.trig_l << 8 | p.trig_r;
    /* rumble: the poll command's low bits (0x400300 | motor) */
    input_set_rumble(ch, (int)(g_out[ch] & 3));
}

uint32_t si_read(uint32_t ea, int size) {
    (void)size;
    uint32_t off = ea & 0xFF;
    if (off >= 0x80) {
        uint32_t i = off - 0x80;
        return (uint32_t)g_buf[i] << 24 | g_buf[i + 1] << 16 | g_buf[i + 2] << 8 | g_buf[i + 3];
    }
    if (off < 0x30) {
        int ch = (int)(off / 0xC), r = (int)(off % 0xC);
        if (r == 0) return g_out[ch];
        if (!connected(ch)) return r == 4 ? 0x80000000u : 0;  /* ERRSTAT: no controller */
        if (r == 4) {
            uint32_t hi, lo;
            poll_response(ch, &hi, &lo);
            g_inl_latched[ch] = lo;
            g_status &= ~(0x20000000u >> (8 * ch));            /* RDST cleared by reading INBUFH */
            return hi;
        }
        return g_inl_latched[ch];
    }
    switch (off) {
    case 0x30: return g_poll;
    case 0x34: return g_comcsr;
    case 0x38: {
        /* polled channels always have fresh data; empty ports report no response */
        uint32_t s = g_status;
        for (int ch = 0; ch < 4; ch++) {
            if (connected(ch) && (g_poll >> (7 - ch)) & 1) s |= 0x20000000u >> (8 * ch);
            if (!connected(ch)) s |= 0x08000000u >> (8 * ch);
        }
        return s;
    }
    case 0x3C: return g_exilk;
    default: return 0;
    }
}

void si_write(uint32_t ea, uint32_t v, int size) {
    (void)size;
    uint32_t off = ea & 0xFF;
    if (off >= 0x80) {
        uint32_t i = off - 0x80;
        g_buf[i] = (uint8_t)(v >> 24); g_buf[i + 1] = (uint8_t)(v >> 16);
        g_buf[i + 2] = (uint8_t)(v >> 8); g_buf[i + 3] = (uint8_t)v;
        return;
    }
    if (off < 0x30) {
        if (off % 0xC == 0) g_out[off / 0xC] = v;
        return;
    }
    switch (off) {
    case 0x30: g_poll = v; break;
    case 0x34: {
        /* interrupt status bits are cleared by writing 1; the rest is stored */
        uint32_t ints = COMCSR_TCINT | COMCSR_RDSTINT;
        g_comcsr = (g_comcsr & ints & ~v) | (v & ~ints);
        if (v & 1) transfer();
        break;
    }
    case 0x38:
        g_status &= ~(v & 0x0F0F0F0Fu);  /* error bits clear on write; bit 31 (WR) copies OUTBUFs: nothing to do */
        break;
    case 0x3C: g_exilk = v; break;
    default: break;
    }
}

/* SR_RBTEST (rbtest.c): this device's host-side state, saved and put back */
#include "rb_io.h"
size_t si_rb_io(uint8_t* p, int put) { RB_BEGIN; RB_IO(g_out); RB_IO(g_poll); RB_IO(g_comcsr); RB_IO(g_status); RB_IO(g_exilk); RB_IO(g_buf); RB_IO(g_inl_latched); RB_END; }
