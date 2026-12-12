/* Logical controllers 5-8 (eight human racers, docs/notes/eight-players.md 6.2).
 *
 * The game has 8 racers and 8 controller structs (801AF9F0 + i x 0x30) but fills only structs 0-3: its
 * per-frame controller update (fn 80006778) reads the 4 SI ports with PADRead and turns each PADStatus into a
 * struct (held, newly pressed, released, repeat, sticks). Racer i reads struct i, so a racer 5-8 whose CPU
 * flag (+0xBC) is clear is driven by struct 4-7.
 *
 * Seats 5-8 get the game's own format by construction: after the game's update, the same function runs a
 * second time with structs 4-7 standing in the place of 0-3 and with PADRead answering from the extra seats'
 * pads (GAME_SI_PORTS real ports, the rest logical). Everything else that pass touches (the menus' "any
 * port" words, the PAD buffers, structs 0-3) is put back, and rumble commands of that pass are dropped. The
 * game's menus therefore still see ports 1-4 only.
 *
 * Seats come from the session; until the online protocol carries more than 4 (PROTO 8), SR_SEATS=<5-8> turns
 * the extra seats on for tests: their pads come from SR_INPUT ports "5." - "8." and their racers' CPU flag is
 * cleared during races. */
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "ppc.h"
#include "runtime.h"

enum {
    GAME_SI_PORTS = 4,             /* the console's controller ports: the game's own input path */
    GAME_RACERS = 8,               /* racer records and controller structs in the game */
    PAD_STRUCT = 0x30,
    PAD_WORDS = 0x8021BB40u,       /* current / previous PADStatus buffer pointers, then the "any port" words */
    PAD_WORDS_LEN = 0x20,
    PAD_STATUS = 12,               /* sizeof(PADStatus) */
    RACER_CPU = 0xBCu,             /* 1 = CPU racer */
};

void f_80006778_orig(Cpu* c);  /* the game's controller update */
void f_80019170_orig(Cpu* c);  /* PADRead(PADStatus[4]) */
void f_80019470_orig(Cpu* c);  /* PADControlMotor(port, command) */
void si_extra_pad(int seat, GcPad* p);

static int g_pass2;

/* seats in play beyond the console's 4 ports: 0-4 (the session's, else SR_SEATS) */
int seats_extra(void) {
    int netplay_extra_seats(void);
    int net = netplay_extra_seats();
    if (net) return net;
    static int n = -1;
    if (n < 0) {
        const char* e = getenv("SR_SEATS");
        n = e ? atoi(e) - GAME_SI_PORTS : 0;
        if (n < 0) n = 0;
        if (n > GAME_RACERS - GAME_SI_PORTS) n = GAME_RACERS - GAME_SI_PORTS;
        if (n) rt_log("[seats] %d logical controllers after the %d ports (SR_SEATS)", n, GAME_SI_PORTS);
    }
    return n;
}

void hle_pad_read(Cpu* c) {
    if (!g_pass2) { f_80019170_orig(c); return; }
    uint32_t buf = c->r[3];
    for (int i = 0; i < GAME_SI_PORTS; i++) {
        GcPad p = {0, 0x80, 0x80, 0x80, 0x80, 0, 0};
        if (i < seats_extra()) si_extra_pad(i, &p);
        uint32_t s = buf + (uint32_t)i * PAD_STATUS;
        st8(s + 0, (uint8_t)(p.buttons >> 8));
        st8(s + 1, (uint8_t)p.buttons);
        st8(s + 2, (uint8_t)(p.stick_x - 0x80)); st8(s + 3, (uint8_t)(p.stick_y - 0x80));
        st8(s + 4, (uint8_t)(p.c_x - 0x80)); st8(s + 5, (uint8_t)(p.c_y - 0x80));
        st8(s + 6, p.trig_l > 0x1F ? (uint8_t)(p.trig_l - 0x1F) : 0);  /* minus the origin, as PADRead does */
        st8(s + 7, p.trig_r > 0x1F ? (uint8_t)(p.trig_r - 0x1F) : 0);
        st8(s + 8, 0); st8(s + 9, 0);
        st8(s + 10, 0);  /* PAD_ERR_NONE */
        st8(s + 11, 0);
    }
    c->r[3] = 0;
}

void hle_pad_motor(Cpu* c) {
    if (!g_pass2) f_80019470_orig(c);  /* a logical seat has no motor on ports 1-4 */
}

void hle_pad_update(Cpu* c) {
    f_80006778_orig(c);
    if (!seats_extra()) return;
    enum { STRUCTS = GAME_SI_PORTS * PAD_STRUCT, BUF = GAME_SI_PORTS * PAD_STATUS };
    uint8_t lo[STRUCTS], words[PAD_WORDS_LEN], buf_a[BUF], buf_b[BUF];
    uint8_t* s0 = mem_phys(GAME_PAD_BASE);
    uint8_t* s4 = s0 + STRUCTS;
    uint32_t pa = ld32(PAD_WORDS), pb = ld32(PAD_WORDS + 4);
    Cpu saved = *c;
    memcpy(lo, s0, STRUCTS);
    memcpy(words, mem_phys(PAD_WORDS), PAD_WORDS_LEN);
    memcpy(buf_a, mem_phys(pa), BUF);
    memcpy(buf_b, mem_phys(pb), BUF);
    memcpy(s0, s4, STRUCTS);
    g_pass2 = 1;
    f_80006778_orig(c);
    g_pass2 = 0;
    memcpy(s4, s0, STRUCTS);
    memcpy(s0, lo, STRUCTS);
    memcpy(mem_phys(PAD_WORDS), words, PAD_WORDS_LEN);
    memcpy(mem_phys(pa), buf_a, BUF);
    memcpy(mem_phys(pb), buf_b, BUF);
    *c = saved;
}

/* frame end (si_det_latch), the same on every machine: when each race begins, the racers bound to the extra
 * seats' controller structs become human (CPU flag off). Only then: at its own finish the game hands a human's
 * racer to the CPU, and a seat that left is handed over too (netplay.c). Until the game's Player Entry holds 8
 * seats their characters are the ones the game gave those CPU racers. */
void seats_frame(void) {
    int n = seats_extra();
    static uint32_t last_phase;
    uint32_t phase = ld32(GAME_RACE_PHASE), was = last_phase;
    last_phase = phase;
    if (!n || phase != 0xEu || was == 0xEu) return;  /* once, when a race's racing phase begins (before the countdown) */
    for (int r = 0; r < GAME_RACERS; r++) {
        uint32_t racer = GAME_PLAYERS + (uint32_t)r * GAME_PLAYER_SIZE, pad = ld32(racer);
        if (pad < GAME_PAD_BASE + GAME_SI_PORTS * PAD_STRUCT || pad >= GAME_PAD_BASE + (uint32_t)(GAME_SI_PORTS + n) * PAD_STRUCT ||
            (pad - GAME_PAD_BASE) % PAD_STRUCT)
            continue;
        if (ld8(racer + RACER_CPU) == 1) {
            st8(racer + RACER_CPU, 0);
            rt_log("[seats] racer %d is driven by seat %u", r + 1, (pad - GAME_PAD_BASE) / PAD_STRUCT + 1);
        }
    }
}
