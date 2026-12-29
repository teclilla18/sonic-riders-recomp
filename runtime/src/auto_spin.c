/* Auto spin (#23, Gameplay tab, off by default): in the scenes where the game asks you to turn the stick round
 * and round (air refill + speed-up), the port turns the player's stick for them, at the fastest rate the game
 * counts.
 *
 * How the game counts (input fn 818A6E60, per racer; racer +0x0 -> its controller struct, 0x30 per port from
 * 801AF9F0): the stick becomes one of four directions (racer +0xA08: 0x1000 up, 0x2000 down, 0x4000 left,
 * 0x8000 right). A step to the next direction clockwise adds 1 to a counter (+0xA20), anticlockwise subtracts 1;
 * at +4 or -4 a whole turn is counted (+0xA04 bit 31) and the counter restarts. The counter moves at most one
 * step per game frame: one quarter turn per frame (15 turns a second) is the most the game allows, and every
 * turn adds speed with no cap, which leaves the scene at about twice a fast human's speed. The user chose a
 * fast human's rate instead (2026-11-20): 5 turns a second felt like a fast hand spin (one measured 4.8), and
 * the user asked for a bit more: 7 turns a second (6 was tested; 7 picked by the user without a further test).
 * The spin scene sets racer +0x624 (halfword) to 1 while it runs (+0x626 counts its progress).
 * The movement state distinguishes spinning from other automatic paths and from a stale spin flag.
 *
 * Only the controller input is changed (never game memory), so the game's own refill and speed-up run as usual,
 * recordings hold the turned stick, and in online play the other side receives it as our input. */
#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include "game_addrs.h"
#include "lan_lobby.h"
#include "runtime.h"
#include "settings.h"

#define PAD_STRUCTS   0x801AF9F0u  /* the game's controller structs, one per port */
#define PAD_STRUCT_SZ 0x30u
#define RACER_SPIN    0x624u       /* u16: spin flag */
#define SPIN_SECTION  0x628u       /* s16: section number */
#define RACER_STATE   0x1034u      /* u8: current movement state */
#define STATE_AUTO_PATH 0u         /* observed in the Metal City stick-spin section */
#define STATE_SPIN    17u
#define STATE_RAIL    18u          /* a grind rail; Babylon Garden runs one of its spin parts in it (see auto_spin_pad) */
#define RACE_CLOCK    0x81A16E40u  /* race clock (game-addresses.md): stands still while the game is paused */
#define QUARTERS 7                /* quarter turns per 15 frames: 7 turns a second at 60 frames */

/* clockwise: up, right, down, left */
static const int8_t k_dx[4] = {0, 100, 0, -100}, k_dy[4] = {100, 0, -100, 0};

uint32_t ppc_detclock_steps(void);

static int in_race(uint64_t frame, uint32_t racer) {
    static int s_was;
    uint32_t mode = GAME_MODE();
    int now = (mode == GAME_TOP_MODE_RACE || mode == GAME_TOP_MODE_MULTIPLAYER) &&
              (!race_phase_finished() || online_racer_unfinished(racer) || online_own_still_racing());
    if (now && !s_was) {  /* which controller drives which racer (0 = not a controller: a CPU) */
        char line[64]; int n = 0;
        for (int i = 0; i < 8; i++) {
            uint32_t pad = ld32(GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE);
            int port = pad >= PAD_STRUCTS && pad < PAD_STRUCTS + LAN_MAX_PLAYERS * PAD_STRUCT_SZ ? (int)((pad - PAD_STRUCTS) / PAD_STRUCT_SZ) + 1 : 0;
            n += snprintf(line + n, sizeof line - (size_t)n, " %d", port);
        }
        rt_log("[autospin] frame %" PRIu64 ": race, controller per racer%s", frame, line);
    }
    s_was = now;
    return now;
}

/* The racer driven by this controller, or 0. */
static uint32_t port_racer(int port) {
    uint32_t want = PAD_STRUCTS + (uint32_t)port * PAD_STRUCT_SZ;
    for (int i = 0; i < 8; i++) {
        uint32_t r = GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE;
        if (ld32(r) == want) return r;
    }
    return 0;
}

static void log_section(uint64_t frame, int port, uint32_t racer, int section, const char* event) {
    rt_log("[autospin] frame %" PRIu64 ": port %d racer %u %s section %d (state %u, spin flag %u)",
           frame, port + 1, (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE, event, section,
           ld8(racer + RACER_STATE), ld16(racer + RACER_SPIN));
}

int racer_on_auto_trail(uint32_t racer) {
    uint8_t state = ld8(racer + RACER_STATE);
    return ld16(racer + RACER_SPIN) == 1 && (state == STATE_AUTO_PATH || state == STATE_SPIN);
}

/* `frame` >= 0: the game frame this input is for (latched input); frame < 0: input read live by the game's own
 * polls, timed by the 60 Hz video field count */
/* Safety: the game counts each accepted quarter step in racer +0xA20. If that has not moved for STUCK_TICKS
 * while the stick is being turned, the game is not running a spin there (seen once, 2026-11-20: the stick stayed
 * taken until the race ended), so the player gets the stick back until the racer leaves that section. */
/* SR_SPINLOG=1: every racer's spin flag, movement state, section and turn counter whenever one of the first three
 * changes during a race (finding the stick-spin scenes of every stage; CPU racers drive through them too) */
static void spin_log(uint64_t frame) {
    static int on = -1;
    static uint32_t s_key[8];
    if (on < 0) on = getenv("SR_SPINLOG") && atoi(getenv("SR_SPINLOG"));
    if (!on) return;
    uint32_t mode = GAME_MODE();
    if (mode != GAME_TOP_MODE_RACE && mode != GAME_TOP_MODE_MULTIPLAYER) return;
    for (int i = 0; i < 8; i++) {
        uint32_t r = GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE;
        uint32_t key = (uint32_t)ld16(r + RACER_SPIN) << 24 ^ (uint32_t)ld8(r + RACER_STATE) << 16 ^ ld16(r + SPIN_SECTION);
        if (key == s_key[i]) continue;
        s_key[i] = key;
        rt_log("[spinlog] frame %" PRIu64 " racer %d: spin flag %u state %u section %d progress %u turns %d cpu %u",
               frame, i, ld16(r + RACER_SPIN), ld8(r + RACER_STATE), (int)(int16_t)ld16(r + SPIN_SECTION),
               ld16(r + 0x626u), (int)(int16_t)ld16(r + 0xA20u), ld8(r + 0xBCu));
    }
}
#define STUCK_TICKS 120  /* frames (or 60 Hz fields): 2 s */
void shoes_lock_pad(int port, GcPad* p);  /* shoes_gear.c: B rests after a Running character's start */
void auto_spin_pad(int port, GcPad* p, int64_t frame) {
    shoes_lock_pad(port, p);
    { void ability_pad(int port, GcPad* p); ability_pad(port, p); }  /* the ability list on a Running Gear's card (gear_ability.c) */
    { void auto_online_pad_port(int port, GcPad* p); auto_online_pad_port(port, p); }  /* SR_AUTO_ONLINE (tests) */
    { void ach_menu_pad(int port, GcPad* p); ach_menu_pad(port, p); }  /* the achievement list on Mode Select and beside the pause menu (achievements.c) */
    /* The local online seat can be above the four physical SI ports. */
    static uint64_t s_moved[LAN_MAX_PLAYERS];     /* tick when +0xA20 last changed */
    static uint16_t s_count[LAN_MAX_PLAYERS];
    static uint8_t s_given_back[LAN_MAX_PLAYERS];
    static uint32_t s_racer[LAN_MAX_PLAYERS];
    static int s_section[LAN_MAX_PLAYERS];
    static uint32_t s_clock[LAN_MAX_PLAYERS];
    static uint64_t s_clock_t[LAN_MAX_PLAYERS];
    static uint8_t s_clock_run[LAN_MAX_PLAYERS];
    static uint64_t s_start_t[LAN_MAX_PLAYERS];   /* tick of the last Start press: the pause opens on it */
    if (port < 0 || port >= LAN_MAX_PLAYERS) return;
    uint64_t frame_no = frame >= 0 ? (uint64_t)frame : (uint64_t)ppc_detclock_steps() + 1;
    if (port == 0) spin_log(frame_no);  /* also when the game reads the controller live (an offline race) */
    uint32_t r = settings_auto_spin() ? port_racer(port) : 0;
    {   /* SR_SPIN_TEST_HANDBACK=<state> (tests): a racer the game's CPU drives for the test (the offline routes) is
         * the player's again from the moment it is in that movement state with the spin flag at 1, so a spin part
         * deep in a lap can be tried without driving there */
        static int hb = -2;
        if (hb == -2) { const char* e = getenv("SR_SPIN_TEST_HANDBACK"); hb = e ? atoi(e) : -1; }
        if (hb >= 0 && r && ld8(r + 0xBCu) && ld8(r + RACER_STATE) == (uint8_t)hb && ld16(r + RACER_SPIN) == 1) {
            st8(r + 0xBCu, 0);
            rt_log("[autospin] test: racer %u handed to the player in state %d with the spin flag set", (r - GAME_PLAYERS) / GAME_PLAYER_SIZE, hb);
        }
    }
    {   /* a Gravity Dive on a Zero Gravity stage runs as one of the game's rides, but there the stick steers (user, 2026-12-28:
         * "dive cant move still": it was turned round and round for him, which also shook him and the view) */
        int gravity_busy(uint32_t racer);
        if (r && gravity_busy(r)) r = 0;
    }
    if (r && ld8(r + 0xBCu)) r = 0;  /* finished (the CPU drives it): the stick belongs to the results menu (user, 2026-12-18) */
    /* Some stages (Green Cave: seen with SR_SPINLOG) set the spin flag for one frame only and then run the whole
     * spin part with the flag at 0, the racer staying in the automatic-path state. So once a part was entered with
     * the flag, it lasts until the racer leaves that state or the flag reads 3 (part over). */
    static uint32_t s_latch[LAN_MAX_PLAYERS];
    if (r && in_race(frame_no, r)) {
        uint8_t state = ld8(r + RACER_STATE);
        uint16_t flag = ld16(r + RACER_SPIN);
        int path = state == STATE_AUTO_PATH || state == STATE_SPIN;
        if (path && flag == 1) s_latch[port] = r;
        else if (!path || flag != 0 || s_latch[port] != r) s_latch[port] = 0;
        /* Babylon Garden's second spin part runs on a rail: state 18 with the flag at 1 for the whole part (244
         * frames, its progress +0x626 counting up as in the other parts; SR_SPINLOG, 2026-12-25; testers: "Babylon
         * QTE still no spinning automatically"). Only while both hold: a rail with the flag at 0 or 3 is a rail. */
        if (state == STATE_RAIL && flag == 1) s_latch[port] = r;
        /* Sand Ruins' arrow shot runs in the automatic-path state with the flag still 3 from the part before
         * (SR_SPINLOG and a user recording, 2026-12-11; grind rails are state 18). The same state with the flag at 0
         * is the race start and other automatic paths (Green Cave, track 6), so it counts only with the flag at 3. */
        if (!s_latch[port] && !(state == STATE_AUTO_PATH && flag == 3)) r = 0;
    } else { r = 0; s_latch[port] = 0; }
    int section = r ? (int)(int16_t)ld16(r + SPIN_SECTION) : 0;
    uint64_t t = frame >= 0 ? (uint64_t)frame : vi_field_count();
    int changed = r != s_racer[port] || section != s_section[port];
    if (changed) {
        if (s_racer[port]) log_section(frame_no, port, s_racer[port], s_section[port], "leave");
        if (r) log_section(frame_no, port, r, section, "enter");
        s_racer[port] = r;
        s_section[port] = section;
        s_given_back[port] = 0;
        s_clock_t[port] = 0;
        s_clock_run[port] = 0;
    }
    if (!r || s_given_back[port]) { s_clock_run[port] = 0; return; }
    /* Paused: the race clock stands still while the spin flag stays set. Turning the stick then ran the pause
     * menu's cursor through the options until the watchdog below gave up (#54, ~2 s). The clock counts only once
     * it has been seen running in this section (a mode without a running clock keeps Auto spin). */
    uint32_t clock = ld32(RACE_CLOCK);
    if (clock != s_clock[port]) { s_clock_run[port] = s_clock_t[port] != 0 || s_clock_run[port]; s_clock[port] = clock; s_clock_t[port] = t; }
    /* Start opens the pause menu at once, before the clock is seen standing still: let go of the stick from that
     * press on, or the first turn after it already moved the menu cursor one option (Cancel -> Quit). */
    if (p->buttons & 0x1000u) s_start_t[port] = t;
    if (s_start_t[port] && t <= s_start_t[port] + 4) { s_moved[port] = t; return; }
    if (s_clock_run[port] && t > s_clock_t[port] + 2) {
        s_moved[port] = t;  /* no "no turns counted" while paused */
        return;             /* the player's own stick drives the pause menu */
    }
    uint16_t count = (uint16_t)(ld16(r + 0xA20u) ^ (ld16(r + 0x626u) << 4));  /* turns counted or the part moving on */
    if (changed || count != s_count[port]) { s_moved[port] = t; s_count[port] = count; }
    if (t > s_moved[port] + STUCK_TICKS) {
        s_given_back[port] = 1;
        log_section(frame_no, port, r, section, "no turns counted, released stick in");
        return;
    }
    int next = (int)((t * QUARTERS / 15) & 3);  /* clockwise: at most a quarter per frame */
    p->stick_x = (uint8_t)(0x80 + k_dx[next]);
    p->stick_y = (uint8_t)(0x80 + k_dy[next]);
    /* the player's own D-pad stays out of it: turning along on top of Auto spin must not count more turns (players' request) */
    p->buttons &= (uint16_t)~0x000Fu;
}
