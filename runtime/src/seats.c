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
    CAM_WORK = 0x81A06028u,        /* camera work, 0x25C per viewport (_Main.rel bss + 0x6CA8) */
    CAM_WORK_SIZE = 0x25C,
    CAM_TARGET = 0x249,            /* index of the racer the viewport's camera follows (camera fn 81802434) */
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

/* Standard race Player Entry. Mode 7 has a separate join-order table. */
unsigned seats_entry_count(uint32_t work) {
    int netplay_extra_seats(void);
    int n = netplay_extra_seats();
    return n && ld8(work + 0x48) == 0 ? GAME_SI_PORTS + n : 0;
}

int seats_entry_ready(uint32_t work) {
    unsigned count = seats_entry_count(work);
    if (!count) return 1;
    uint32_t bank = ld32(work + 0x34) + 0x100;
    for (unsigned i = GAME_SI_PORTS; i < count; ++i)
        if (ld8(bank + i - GAME_SI_PORTS) != 4) return 0;
    return 1;
}

/* Standard race Player Entry draws a card as a group of menu objects.
 * Run the same draw callbacks for the second row, with the extra port's
 * selection exposed in place of its corresponding first-row slot. */
void gx_entry_card(unsigned tag);
static int card_active;
static uint32_t portrait_obj[GAME_SI_PORTS], confirmed_work;
static unsigned confirmed_slot;

/* The confirmation layer normally goes behind the 3D model. Draw its
 * compact portrait last, above that layer, using the existing menu object. */
static void confirmed_portrait(Cpu* cpu, uint32_t work, unsigned seat) {
    unsigned slot = seat % GAME_SI_PORTS;
    uint32_t obj = portrait_obj[slot];
    if (!obj || ld8(work + 0x38 + slot) < 4 || ld32(obj + 0x30) != 0x81940A9C) return;
    uint8_t saved[0xC0];
    memcpy(saved, mem_phys(obj), sizeof saved);
    Cpu copy = *cpu;
    copy.r[3] = obj;
    void f_81940A9C(Cpu*);
    gx_entry_card(33 + seat);
    f_81940A9C(&copy);
    memcpy(mem_phys(obj), saved, sizeof saved);
}
int seats_compact_entry(void) {
    int netplay_extra_seats(void), game_menu_screen(void);
    uint32_t netplay_menu_work(void);
    return netplay_extra_seats() && game_menu_screen() == 0x18 && seats_entry_count(netplay_menu_work() + 0x80);
}
void seats_card_end(Cpu* c) {
    if (confirmed_work) {
        confirmed_portrait(c, confirmed_work, confirmed_slot);
        portrait_obj[confirmed_slot] = confirmed_work = 0;
    }
    if (card_active) gx_entry_card(0);
    card_active = 0;
}

void seats_card_begin(Cpu* c, uint32_t obj) {
    int netplay_extra_seats(void), game_menu_screen(void);
    uint32_t netplay_menu_work(void);
    if (!netplay_extra_seats()) return;
    void (*draw)(Cpu*);
#define CARD_FN(addr) case 0x##addr: { extern void f_##addr(Cpu*); draw = f_##addr; break; }
    switch (ld32(obj + 0x30)) {
        CARD_FN(81940D80)
        CARD_FN(81940E9C)
        CARD_FN(81940958)
        CARD_FN(81940770)
        CARD_FN(81940660)
        CARD_FN(81940504)
        CARD_FN(81940308)
        CARD_FN(81940A9C)
        CARD_FN(81940148)
        default: return;
    }
#undef CARD_FN
    unsigned slot = ld8(obj + 0x37);
    if (slot >= GAME_SI_PORTS || game_menu_screen() != 0x18) return;
    uint32_t w = netplay_menu_work() + 0x80;
    if (!seats_entry_count(w)) return;
    uint32_t records = ld32(w + 0x34);
    if (records < 0x80000000u || records >= 0x81C00000u) return;
    uint32_t racer = GAME_PLAYERS + slot * GAME_PLAYER_SIZE;
    uint8_t saved[0xC0], slots[16];
    uint32_t pick = ld32(racer + 0xB8);
    memcpy(saved, mem_phys(obj), sizeof saved);
    memcpy(slots, mem_phys(w + 0x38), sizeof slots);
    memcpy(mem_phys(w + 0x38), mem_phys(records + 0x100), sizeof slots);
    st32(racer + 0xB8, ld32(racer + GAME_SI_PORTS * GAME_PLAYER_SIZE + 0xB8));
    Cpu copy = *c;
    copy.r[3] = obj;
    unsigned base = ld32(obj + 0x30) == 0x81940D80 ? 17 : 1;
    card_active = 1;
    gx_entry_card(base + slot + GAME_SI_PORTS);
    draw(&copy);
    if (ld32(obj + 0x30) == 0x81940A9C) portrait_obj[slot] = obj;
    if (ld32(obj + 0x30) == 0x81940148) {
        confirmed_work = w;
        confirmed_slot = slot;
        confirmed_portrait(c, w, slot + GAME_SI_PORTS);
    }
    st32(racer + 0xB8, pick);
    memcpy(mem_phys(w + 0x38), slots, sizeof slots);
    memcpy(mem_phys(obj), saved, sizeof saved);
    gx_entry_card(base + slot);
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

/* What a viewport may draw (other racers, turbulence, track objects: about 145 places in the game) is decided from the
 * track section of "the viewport's racer": entry [viewport] of the per-racer section table at 81A16ED8 (4 bytes each,
 * written by each racer's own update). A seat 5-8 device shows its racer through viewport 1, so everything popped in
 * and out by player 1's position (user, 2026-12-18). While the frame is drawn, entry 0 holds our racer's sections; it
 * is put back at the frame's end, before the next update reads it. Device-local, like the camera. */
enum { SECTION_TABLE = 0x81A16ED8u };
static uint32_t section_saved, section_shown;
static int section_on;
void seats_draw_begin(void) {
    int netplay_seat(void), netplay_extra_seats(void);
    if (section_on || !netplay_extra_seats() || netplay_seat() < GAME_SI_PORTS || GAME_MODE() != GAME_TOP_MODE_RACE) return;
    static int off = -1;
    if (off < 0) off = getenv("SR_NOSECTION") != NULL;  /* test: the old behaviour */
    if (off) return;
    unsigned target = ld8(CAM_WORK + CAM_TARGET);
    if (!target || target >= GAME_RACERS) return;
    {   static unsigned n;
        if (getenv("SR_SECTIONLOG") && n++ % 120 == 0)
            rt_log("[seats] st %02X cam %02X phase %X", ld8(GAME_PLAYERS + target * GAME_PLAYER_SIZE + 0x1034), ld8(CAM_WORK + 0x3D), ld32(GAME_RACE_PHASE)), rt_log("[seats] sections target %u: %08X %08X %08X %08X %08X %08X %08X %08X | %08X %08X", target, ld32(SECTION_TABLE), ld32(SECTION_TABLE + 4), ld32(SECTION_TABLE + 8), ld32(SECTION_TABLE + 12), ld32(SECTION_TABLE + 16), ld32(SECTION_TABLE + 20), ld32(SECTION_TABLE + 24), ld32(SECTION_TABLE + 28), ld32(SECTION_TABLE + 32), ld32(SECTION_TABLE + 36));
    }
    /* before GO (racer state 1) entry 0 holds the fly-by camera's sections: ours would hide half the start line */
    if (ld8(GAME_PLAYERS + target * GAME_PLAYER_SIZE + 0x1034) == 1) return;
    section_saved = ld32(SECTION_TABLE);
    section_shown = ld32(SECTION_TABLE + 4u * target);
    st32(SECTION_TABLE, section_shown);
    section_on = 1;
}
void seats_draw_end(void) {
    if (!section_on) return;
    section_on = 0;
    if (ld32(SECTION_TABLE) == section_shown) st32(SECTION_TABLE, section_saved);
    else {  /* the game wrote player 1's entry while we held it: keep the game's value */
        static int said;
        if (!said++) rt_log("[seats] player 1's track section was written during drawing; kept the game's value");
    }
}

int seats_camera_owns(unsigned view, unsigned racer) {
    int netplay_seat(void);
    if (view == 0 && netplay_seat() >= GAME_SI_PORTS) {
        unsigned target = ld8(CAM_WORK + CAM_TARGET);
        if (target < GAME_RACERS) return racer == target;
    }
    return view == racer;
}

/* The picture of a seat without a view of its own (seats 5-8): this device points viewport 1's camera, the game's
 * own chase camera, at its player's racer (camera work +0x249 = racer index; the game sets it to 0 when a race
 * is set up). Device-local presentation: the other machines keep player 1's camera there, so rooms with such
 * seats compare a simulation checksum, not all of memory (netplay.c). SR_CAMTARGET=<racer 1-8> does it for
 * tests. Returns the racer index followed, or -1. */
int seats_camera_frame(void) {
    int netplay_seat(void), netplay_extra_seats(void);
    static int forced = -2;
    if (forced == -2) forced = getenv("SR_CAMTARGET") ? atoi(getenv("SR_CAMTARGET")) - 1 : -1;
    int idx = forced;
    if (idx < 0 && netplay_extra_seats() && netplay_seat() >= GAME_SI_PORTS) {
        uint32_t pad = GAME_PAD_BASE + (uint32_t)netplay_seat() * PAD_STRUCT;
        for (int r = 0; r < GAME_RACERS; r++)
            if (ld32(GAME_PLAYERS + (uint32_t)r * GAME_PLAYER_SIZE) == pad) idx = r;
    }
    if (idx < 0 || idx >= GAME_RACERS || GAME_MODE() != GAME_TOP_MODE_RACE) return -1;
    if (ld8(CAM_WORK + CAM_TARGET) != (uint8_t)idx) st8(CAM_WORK + CAM_TARGET, (uint8_t)idx);
    return idx;
}

/* patches.txt 8180161C (camera fn 81801438): the camera's mode byte. Mode 1 follows a path object of the racer it
 * looks at (racer +0x61C). On a device that points player 1's camera at its own racer, the mode still comes from
 * player 1's racer: once that racer is driven by the CPU (its player left or finished) and takes such a path, the
 * camera read the path of a racer that has none, a stale object, and the game crashed (eight-player test, seats 5-8,
 * about 20 s after player 1 left, 2026-12-18). Then the plain chase mode is used instead. Device-local picture only. */
uint32_t seats_camera_mode(uint32_t mode, uint32_t racer) {
    int netplay_seat(void);
    if (mode != 1 || netplay_seat() < GAME_SI_PORTS) return mode;
    uint32_t p = ld32(racer + 0x61Cu);
    if (p >= 0x80000000u && p < 0x82000000u && !(p & 3u)) {
        uint32_t q = ld32(p + 4u);
        if (q >= 0x80000000u && q < 0x82000000u && !(q & 3u)) return mode;
    }
    return 0;
}

/* The state checksum of rooms with seats 5-8 (netplay.c). Their devices point a camera at their own racer, so
 * presentation memory (cameras, draw buffers, lighting and animation state) differs between machines by design;
 * the race itself must not. Compared: the 8 racer records without the fields the drawing code keeps in them
 * (lighting +0xDC4..+0xE73, +0xFD8, +0x1036; model animation +0x37C..+0x393, +0x105E..+0x105F; effects +0x8B4,
 * +0x8D4; the per-view "drawn" bytes +0x1000..+0x1003: docs/notes/eight-players.md E3), the race phase and the racer and human counts. */
uint32_t seats_sim_hash(void) {
    /* +0x0C..+0xB9: the racer's animation slot table (87 halfwords), written by the game's loader thread (store at
     * 81845D4C) whenever a model's motion bank finishes loading: on a slower machine a frame or two later than on a
     * fast one, the same values in the end. It differed for a few frames at Player Entry (seeded there since
     * 2026-12-17) and again at the stage load, where the race setup clears it first (user's PC host + OLED guest:
     * "desync" 15 frames after leaving Player Entry, twice). Which slot a clip plays from is drawing state.
     * +0xBE: the racer's live animation bank, switched by the same loader when the model is in: the one byte that
     * differed in the state both machines saved at the desync frame (PC 0, OLED 1; desync-2557, 2026-12-17). */
    static const struct { uint16_t from, to; } skip[] = {
        {0x00C, 0x0BA}, {0x0BE, 0x0BF}, {0x370, 0x394} /* +0x370: a unit vector between two racers close to each other, 1 unit in the last place apart on the machines of seats 5-8 (six CPU-driven fill-ins, 2026-12-18) */, {0x760, 0x76C} /* three animation counters: one step ahead on a seat 5-8 machine for its own racer (live 8P race, the phone in seat 7 against seven equal machines, 2026-12-18) */, {0x898, 0x89C} /* a pointer to an effect object: allocated at another address on a seat 5-8 machine (live 8P race, PC host vs the phone in seat 8, the only difference in both saved states, 2026-12-18) */, {0x8B4, 0x8B8}, {0x8D4, 0x8D5}, {0xB7C, 0xB80} /* an animation clock: on player 1's racer it was one tick apart on the seat 5-8 machines, whose viewport 1 follows their own racer (live 8P race, 2026-12-18) */, {0xBAD, 0xBAE}, {0xBB9, 0xBBA} /* flag word +0xBAC bit 0x10000 and its last-frame copy at +0xBB8: set at the finish line for the racer the local camera follows, which on a seat 5-8 machine is its own racer and not racer 1-4 (2026-12-18) */, {0xDC4, 0xE74}, {0xF30, 0xF74} /* handle numbers from a counter the game never resets: a machine on its second race gets other numbers (2026-12-17) */, {0xFD8, 0xFDC}, {0x1000, 0x1004}, {0x1036, 0x1037}, {0x105E, 0x1060}};
    /* Since NET_COMPAT 49 the check covers what the race consists of, not the whole racer record minus exceptions.
     * On 2026-12-18 six live eight-player sessions ended with "the games no longer match" over fields that are only
     * for show on a seat 5-8 machine (a contact vector, a finish flag, two animation clocks, an effect pointer, three
     * animation counters): each time the only difference in the saved states, never the race itself (user: online
     * must work despite such differences). A race that really goes out of step has other positions within a moment
     * and is still caught. The skip table above is kept for tools (../plans/desync_diff.py lists the same ranges). */
    (void)skip;
    static const struct { uint16_t from, to; } keep[] = {
        {0x0BC, 0x0BD},    /* driven by the CPU (finished, or the player left) */
        {0x1E4, 0x210},    /* position and facing */
        {0x984, 0x988},    /* air */
        {0xA28, 0xA2C},    /* action flags (boost, drift) */
        {0xAA8, 0xAB8},    /* acceleration and speed */
        {0xFF8, 0xFFC},    /* lap */
        {0x1028, 0x1030},  /* laps done, current lap, level */
        {0x1034, 0x1035},  /* movement state */
    };
    uint64_t h = 0xCBF29CE484222325ull;
    for (int r = 0; r < GAME_RACERS; r++) {
        const uint8_t* q = mem_phys(GAME_PLAYERS + (uint32_t)r * GAME_PLAYER_SIZE);
        for (unsigned k = 0; k < sizeof keep / sizeof keep[0]; k++)
            for (uint32_t o = keep[k].from; o < keep[k].to; o++) h = (h ^ q[o]) * 0x100000001B3ull;
    }
    const uint32_t words[] = {ld32(GAME_RACE_PHASE), ld32(GAME_HUMAN_COUNT), ld32(0x8021B8C0u)};
    for (unsigned k = 0; k < 3; k++) h = (h ^ words[k]) * 0x100000001B3ull;
    return (uint32_t)(h ^ (h >> 32));
}
