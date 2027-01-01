/* Online play, phase 2 (docs/ONLINE.md): the controller state the game sees on each frame, and a check
 * that two runs computed the same game. Everything here needs SR_DETCLOCK (turned on by these modes).
 *
 * At each game frame end, si.c (si_det_latch) asks netplay_latch for the next frame's controllers:
 *  - live: this machine's controllers (and SR_INPUT);
 *  - SR_RECORD=<file>: live, and written to the file (one record per frame);
 *  - SR_REPLAY=<file>: read back from a recording: the run reproduces the recorded one exactly;
 *  - SR_NET=host:<port> or SR_NET=join:<address>:<port>: delay-based lockstep with another copy of the
 *    game. Each machine brings one player (its first controller): the host is player 1 (port 1), the
 *    one that joins player 2. A machine sends its player's buttons for frame N + D (SR_NET_DELAY, set
 *    by the host, default 4) and steps frame N only once it has every player's buttons for N.
 *    The host confirms each seat's inputs, including the sender's. A late guest cannot rewrite
 *    a frame that the host has already confirmed. Each recording uses only confirmed pads.
 *
 * Frames are counted in frame ends ("latches"), 1 = the first. (Game time, ppc_detclock_steps, also moves
 * on in idle ticks without a frame end; a recording keeps that step too, as a check.)
 *
 * State checksum: at each frame end, a checksum of one 1 MB block of guest RAM, block (frame mod 28), so
 * every 28 frames cover all of it at 1/28 of the cost. A recording carries it, so a replay checks
 * itself every frame; lockstep machines exchange it, and a mismatch ends the session with a "desync"
 * message on screen and in the log.
 *
 * Save data (docs/ONLINE.md): online, every machine uses the same generated save with everything unlocked.
 * The game boots on a fresh card made in memory (exi.c, fixed contents under SR_DETCLOCK; the player's card
 * is not touched), and at every frame end the unlock flags are set in the game's save data (online_unlock).
 * SR_ONLINE_SAVE=1 does the same without a session (with SR_RECORD; a replay of such a recording uses it). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "overlay.h"
#include "settings.h"
#include "runtime.h"
#include "lan_lobby.h"
#include "relay.h"
#include "net_budget.h"
#include "inet.h"
#include "net_compat.h"
#include "online_boot.h"
#include <stdatomic.h>
#include <math.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define SOCK_BAD INVALID_SOCKET
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define SOCK_BAD (-1)
#define closesocket close
#endif
#ifdef __SWITCH__
#include <switch.h>
#endif
#ifdef SR_PS5
/* ps5/src/net_ps5.c: on the console this file's socket calls must never wait (a read or send here that waited
 * froze the lobby on its first poll after Quick Race), so they pass MSG_DONTWAIT; the first of each kind and any
 * error or slow call are logged ("[ps5] net:") */
#include <sys/types.h>
ssize_t ps5_recvfrom(int s, void* b, size_t n, int f, struct sockaddr* a, socklen_t* l);
ssize_t ps5_recv(int s, void* b, size_t n, int f);
ssize_t ps5_sendto(int s, const void* b, size_t n, int f, const struct sockaddr* a, socklen_t l);
ssize_t ps5_send(int s, const void* b, size_t n, int f);
int ps5_socket_nonblocking(int s);
#define recvfrom(s, b, n, f, a, l) ps5_recvfrom(s, b, n, f, a, l)
#define recv(s, b, n, f) ps5_recv(s, b, n, f)
#define sendto(s, b, n, f, a, l) ps5_sendto(s, b, n, f, a, l)
#define send(s, b, n, f) ps5_send(s, b, n, f)
#endif

extern const char g_build_version[];
uint32_t ram_block_hash(uint32_t blk);
void vi_det_keepalive(void);
void ppc_detclock_force(void);
uint32_t ppc_detclock_steps(void);

#define NBLOCKS (GUEST_RAM_SIZE >> 20)
/* Seats of a session. 1-4 are the console's controller ports; 5-8 are logical seats (seats.c): their racers read
 * controller structs 4-7. The game has 8 racers, so 8 is the game's limit, not the protocol's: everything below
 * is sized by MAXP. Lobbies (lan_lobby.c, relay.c) still make rooms of up to LAN_MAX_PLAYERS. */
#define MAXP 8
#define SI_PORTS 4
/* acknowledgement slots in M_INPUT: 4 as in PROTO 7 for rooms of up to 4, MAXP for larger rooms */
#define ACK_SLOTS (g_players > SI_PORTS ? MAXP : SI_PORTS)
#define INPUT_HEADER (8 + 4 * ACK_SLOTS)
/* Keep the receive window and a separate half for late acknowledgements.
 * A guest can receive faster than it can simulate, notably during track loads. */
#define RING 1024
#define INPUT_WINDOW (RING / 2)

static const GcPad k_neutral = {0, 0x80, 0x80, 0x80, 0x80, 0, 0};
static int g_active;              /* any mode other than plain live input */
static int g_ports = 1;           /* controllers connected for the run (si.c) */
static uint32_t g_frame;          /* frame ends latched so far */
static int g_online_announcer_off = 1;  /* older recordings keep the original default */
static int g_online_save;         /* the generated online save: a fresh card in memory, everything unlocked */
static uint32_t g_sum_next;       /* netplay_frame_start: the checksum for frame g_frame + 1 */

static void pack(const GcPad* p, uint8_t* b) {
    b[0] = (uint8_t)p->buttons; b[1] = (uint8_t)(p->buttons >> 8);
    b[2] = p->stick_x; b[3] = p->stick_y; b[4] = p->c_x; b[5] = p->c_y; b[6] = p->trig_l; b[7] = p->trig_r;
}
static void unpack(const uint8_t* b, GcPad* p) {
    p->buttons = (uint16_t)(b[0] | b[1] << 8);
    p->stick_x = b[2]; p->stick_y = b[3]; p->c_x = b[4]; p->c_y = b[5]; p->trig_l = b[6]; p->trig_r = b[7];
}
static void put32(uint8_t* b, uint32_t v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)(v >> 16); b[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t* b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }

/* ------------------------------------------------------------------ recording and replay */
/* File: a 64-byte header ("SRINPUT1", u32 version 1, u32 ports (bits 8-15: the racers with One-tap grind), u32 flags (1: an online session,
 * 2: the generated online save, 4: the 999 ring cap; without it 100, as before the setting, 8: the online rules
 * (online_rules: menus by the host, no pause in races)), f32 the run's camera aspect as the EFB width factor k (settings.h
 * settings_fix_wide_k; 0 in older recordings), the build version, 40 bytes), then per frame: u32 game step, u32 state checksum,
 * ports x 8 bytes (buttons u16, stick x/y, C x/y, L/R). Little-endian. */
#define REC_HEADER 64
static int g_room_cpu;          /* every copy of this room (or of the room a recording is from) has the CPU Difficulty button on Mode Select */
static int g_gear_order = 1;    /* a room's or a recording's: 0 where a version before v0.16.8 takes part */
int netplay_gear_order(void); int netplay_cpu_menu(void);
#define REC_CPU_LEVEL_SHIFT 17  /* same word, two bits: the computer racers, 0 Original (older recordings) 1 Hard 2 Expert 3 Unfair */
#define REC_CPU_MENU (1u << 20)   /* same word: the room had the CPU Difficulty button on Mode Select (netplay_cpu_menu) */
#define REC_GEAR_ORDER (1u << 19)  /* same word: Running Gear near the start of its racers' gear lists (netplay_gear_order) */
#define REC_CPU_FINISH (1u << 16) /* in the word at 12 (ports, One-tap grind): netplay_cpu_racer's rule */
enum { REC_BALANCED_SUPER = 128, REC_SUPER_RING_BUFF = 256, REC_ROSTER_LEVEL_BUFF = 512, REC_RELEASE_THRESHOLDS = 1024, REC_SUPER_TOP_FIRST_TEST = 2048, REC_SUPER_TOP_CURRENT = 4096, REC_ONLINE_ANNOUNCER_OFF = 8192 };
enum { REC_EMERALD_START_50 = 16384, REC_ONLINE_CPUS = 32768, REC_NO_RING_CAPSULES = 65536, REC_INTRO_ZONES = 131072, REC_FINISH_RANKS = 262144, REC_FINISH_CLOCK = 524288, REC_FAIR_CAPSULES = 1048576 };
/* Chaos Emerald options (settings.h SUPER_OPT_*): an older recording has none of these bits = 40-ring boost, no 60-ring start, every
 * Limit Break part on, and online only Super Sonic on the Super tuning: exactly how it was made */
enum { REC_EMERALD_BOOST_25 = 1 << 21, REC_LB_NO_SPEED = 1 << 22, REC_LB_NO_HOLD = 1 << 23, REC_LB_NO_RINGS = 1 << 24,
       REC_LB_NO_COST = 1 << 25, REC_EMERALD_TUNING_ONLINE = 1 << 26, REC_EMERALD_START_60 = 1 << 27,
       REC_RUNNING_GEAR_STATS = 1 << 28 /* not in older recordings: the Shoes ride with the skate gear's own stats */,
       REC_TURB_BUTTON = 1 << 29 /* Turbulence with Y (turb_button.c); older recordings: the game's automatic entry */ };
static uint32_t rec_super_opts(void) {
    unsigned o = settings_super_opts();
    return (o & SUPER_OPT_BOOST_25 ? REC_EMERALD_BOOST_25 : 0u) | (o & SUPER_OPT_LB_SPEED ? 0u : REC_LB_NO_SPEED) |
           (o & SUPER_OPT_LB_HOLD ? 0u : REC_LB_NO_HOLD) | (o & SUPER_OPT_LB_RINGS ? 0u : REC_LB_NO_RINGS) |
           (o & SUPER_OPT_LB_COST ? 0u : REC_LB_NO_COST) | (o & SUPER_OPT_START_60 ? REC_EMERALD_START_60 : 0u) |
           (settings_emerald_tuning_online() ? REC_EMERALD_TUNING_ONLINE : 0u) |
           (settings_running_gear_stats() ? REC_RUNNING_GEAR_STATS : 0u);
}
static void rec_fix_super_opts(uint32_t f) {
    settings_fix_super_opts((f & REC_EMERALD_BOOST_25 ? SUPER_OPT_BOOST_25 : 0u) | (f & REC_LB_NO_SPEED ? 0u : SUPER_OPT_LB_SPEED) |
                            (f & REC_LB_NO_HOLD ? 0u : SUPER_OPT_LB_HOLD) | (f & REC_LB_NO_RINGS ? 0u : SUPER_OPT_LB_RINGS) |
                            (f & REC_LB_NO_COST ? 0u : SUPER_OPT_LB_COST) | (f & REC_EMERALD_START_60 ? SUPER_OPT_START_60 : 0u));
    settings_fix_emerald_tuning_online((f & REC_EMERALD_TUNING_ONLINE) != 0);
    settings_fix_running_gear_stats((f & REC_RUNNING_GEAR_STATS) != 0);
}
static int g_legacy_intro, g_legacy_ranks, g_legacy_clock, g_legacy_cpu_fin;
static int g_online_cpus;
static int g_online_fair_caps;      /* fair 100-ring capsules in this online race or recording (the host's room rule) */
static int g_online_ring_caps = 1;  /* the 100-ring capsules in this online race (the host's room rule) */   /* CPU racers in this online race (the host's room rule; recordings carry it) */
static int g_online_rules;  /* online_rules applies (a session, SR_ONLINE_RULES=1, or a recording made with them) */
static int g_recorded_emerald_start_50 = 1;
static FILE* g_rec;
static FILE* g_rep;
static int g_rep_ended;
static unsigned g_rep_checked, g_rep_bad;
static uint32_t g_rep_first_bad;

static void rec_open(const char* path, int flags) {
    g_rec = fopen(path, "wb");
    if (!g_rec) { rt_log("[replay] SR_RECORD: cannot create %s", path); return; }
    uint8_t h[REC_HEADER] = {0};
    memcpy(h, "SRINPUT1", 8);
    put32(h + 8, 1);
    put32(h + 12, (uint32_t)g_ports | settings_one_tap_grind() << 8 | (uint32_t)settings_cpu_level() << REC_CPU_LEVEL_SHIFT | (netplay_cpu_menu() ? REC_CPU_MENU : 0u) | (netplay_gear_order() ? REC_GEAR_ORDER : 0u) | (g_online_rules && !g_legacy_cpu_fin ? REC_CPU_FINISH : 0u));
    put32(h + 16, (uint32_t)flags | (settings_ring_cap() == 999 ? 4u : 0u) | (g_online_rules ? 8u : 0u) |
          (g_online_rules && !g_legacy_intro ? REC_INTRO_ZONES : 0u) |
          (g_online_rules && !g_legacy_ranks ? REC_FINISH_RANKS : 0u) |
          (g_online_rules && !g_legacy_clock ? REC_FINISH_CLOCK : 0u) |
          (settings_boost_hold() ? 16u : 0u) | (settings_turb_button() ? REC_TURB_BUTTON : 0u) |
          (settings_ring_replenish() ? 32u : 0u) | (settings_super_flight() ? 64u : 0u) |
          (settings_super_classic() ? 0u : REC_BALANCED_SUPER |
          (settings_legacy_super_balance() ? 0u : REC_SUPER_RING_BUFF)) |
          (settings_legacy_gear_levels() ? 0u : REC_ROSTER_LEVEL_BUFF) |
          (settings_test_ring_thresholds() ? 0u : REC_RELEASE_THRESHOLDS) |
          (settings_super_top_speed_revision() >= SUPER_TOP_FIRST_TEST ? REC_SUPER_TOP_FIRST_TEST : 0u) |
          (settings_super_top_speed_revision() >= SUPER_TOP_CURRENT ? REC_SUPER_TOP_CURRENT : 0u) |
          (g_online_announcer_off ? REC_ONLINE_ANNOUNCER_OFF : 0u) | (g_online_cpus ? REC_ONLINE_CPUS : 0u) | (g_online_ring_caps ? 0u : REC_NO_RING_CAPSULES) | (g_online_fair_caps ? REC_FAIR_CAPSULES : 0u) |
          (netplay_emerald_start_50() ? REC_EMERALD_START_50 : 0u) | rec_super_opts());
    float k = settings_game_k();  /* the game's camera aspect (an online session's: the room's) */
    uint32_t kb;
    memcpy(&kb, &k, 4);
    put32(h + 20, kb);
    snprintf((char*)h + 24, 40, "%s", g_build_version);
    fwrite(h, 1, sizeof h, g_rec);
    rt_log("[replay] recording the controllers (%d port%s) to %s", g_ports, g_ports > 1 ? "s" : "", path);
}

static void rec_close(void) {
    if (g_rec) { fclose(g_rec); g_rec = NULL; }
    if (g_rep && !g_rep_ended)
        rt_log("[replay] stopped at frame %u: %u checksums compared, %u differed", g_frame, g_rep_checked, g_rep_bad);
}

static int rep_open(const char* path) {
    g_rep = fopen(path, "rb");
    uint8_t h[REC_HEADER];
    if (!g_rep || fread(h, 1, sizeof h, g_rep) != sizeof h || memcmp(h, "SRINPUT1", 8) || get32(h + 8) != 1) {
        rt_log("[replay] SR_REPLAY: %s is not a recording", path);
        if (g_rep) fclose(g_rep);
        g_rep = NULL;
        return 0;
    }
    g_ports = (int)(get32(h + 12) & 0xFFu);
    settings_fix_cpu_level((int)(get32(h + 12) >> REC_CPU_LEVEL_SHIFT & 3u));
    g_gear_order = get32(h + 12) & REC_GEAR_ORDER ? 1 : 0;
    g_room_cpu = get32(h + 12) & REC_CPU_MENU ? 1 : 0;
    settings_fix_one_tap_grind(get32(h + 12) >> 8 & 0xFFu);  /* One-tap grind (older recordings: nobody) */
    if (g_ports < 1 || g_ports > MAXP) g_ports = 1;
    char build[41];
    memcpy(build, h + 24, 40);
    build[40] = 0;
    if (get32(h + 16) & 2) g_online_save = 1;  /* recorded on the generated online save: replayed on it too */
    if (get32(h + 16) & 8) g_online_rules = 1;  /* the online rules changed the controllers: replayed with them */
    settings_fix_ring_cap(get32(h + 16) & 4 ? 999 : 100);  /* the recorded ring cap: game state */
    settings_fix_boost_hold(get32(h + 16) & 16 ? 1 : 0);   /* and Hold to boost (older recordings: off) */
    settings_fix_turb_button(get32(h + 16) & REC_TURB_BUTTON ? 1 : 0);  /* and Turbulence with Y (older: off) */
    settings_fix_ring_replenish(get32(h + 16) & 32 ? 1 : 0);  /* and Ring Replenish (older: off) */
    settings_fix_super_flight(get32(h + 16) & 64 ? 1 : 0);    /* and Super Sonic flight (older: off) */
    uint32_t super_flags = get32(h + 16);
    g_legacy_intro = !(super_flags & REC_INTRO_ZONES);
    g_legacy_ranks = !(super_flags & REC_FINISH_RANKS);
    g_legacy_clock = !(super_flags & REC_FINISH_CLOCK);
    g_legacy_cpu_fin = !(get32(h + 12) & REC_CPU_FINISH);
    g_recorded_emerald_start_50 = (super_flags & REC_EMERALD_START_50) != 0;
    g_online_announcer_off = (super_flags & REC_ONLINE_ANNOUNCER_OFF) != 0;
    g_online_cpus = (super_flags & REC_ONLINE_CPUS) != 0;  /* older recordings: no CPU racers online */
    g_online_ring_caps = (super_flags & REC_NO_RING_CAPSULES) == 0;  /* older recordings: capsules on */
    g_online_fair_caps = (super_flags & REC_FAIR_CAPSULES) != 0;     /* older recordings: 25 s respawn */
    settings_fix_super_classic(!(super_flags & REC_BALANCED_SUPER));  /* oldest recordings used Limit Break */
    rec_fix_super_opts(super_flags);
    settings_fix_legacy_super_balance((super_flags & REC_BALANCED_SUPER) && !(super_flags & REC_SUPER_RING_BUFF));
    settings_fix_legacy_gear_levels(!(super_flags & REC_ROSTER_LEVEL_BUFF));
    settings_fix_test_ring_thresholds(!(super_flags & REC_RELEASE_THRESHOLDS));
    int top_revision = SUPER_TOP_RELEASE_012;
    if (super_flags & REC_SUPER_TOP_CURRENT) top_revision = SUPER_TOP_CURRENT;
    else if (super_flags & REC_SUPER_TOP_FIRST_TEST) top_revision = SUPER_TOP_FIRST_TEST;
    settings_fix_super_top_speed_revision(top_revision);
    uint32_t kb = get32(h + 20);
    if (kb) {  /* the recorded camera aspect: game state */
        float k;
        memcpy(&k, &kb, 4);
        settings_fix_wide_k(k);
    }
    rt_log("[replay] replaying %s (%d port%s%s%s, recorded with %s)", path, g_ports, g_ports > 1 ? "s" : "",
           get32(h + 16) & 1 ? ", an online session" : "", g_online_save ? ", the online save" : "", build);
    if (strncmp(build, g_build_version, 39)) rt_log("[replay] note: recorded with another build (%s); it may not match", build);
    return 1;
}

/* the recorded controllers for this frame; 0 after the end of the recording */
static int rep_read(GcPad* pads, uint32_t* sum) {
    if (g_rep_ended) return 0;
    uint8_t r[8 + MAXP * 8];
    size_t len = 8 + (size_t)g_ports * 8;
    if (fread(r, 1, len, g_rep) != len) {
        g_rep_ended = 1;
        if (g_rep_bad)
            rt_log("[replay] end of the recording at frame %u: %u checksums compared, %u DIFFERED (first at frame %u)",
                   g_frame, g_rep_checked, g_rep_bad, g_rep_first_bad);
        else
            rt_log("[replay] end of the recording at frame %u: all %u checksums matched", g_frame, g_rep_checked);
        overlay_set_banner(g_rep_bad ? "Replay finished: it did NOT match the recording (see the log)." : NULL);
        return 0;
    }
    uint32_t step = get32(r);
    if (step != ppc_detclock_steps()) {
        static int logged;
        if (logged++ < 5) rt_log("[replay] frame %u: recorded at game step %u, replayed at %u", g_frame + 1, step, ppc_detclock_steps());
    }
    *sum = get32(r + 4);
    for (int p = 0; p < g_ports; p++) unpack(r + 8 + p * 8, &pads[p]);
    return 1;
}

/* ------------------------------------------------------------------ lockstep */
/* the other player's name, from the launcher's lobby (SR_NET_PEER; display only, never part of the game) */
static const char* peer_name(void) {
    static char n[40];
    if (!n[0]) {
        const char* e = getenv("SR_NET_PEER");
        snprintf(n, sizeof n, "%s", e && *e ? e : "the other player");
    }
    return n;
}
enum { M_HELLO = 1, M_WELCOME = 2, M_REJECT = 3, M_INPUT = 4, M_BYE = 5,
       M_PING = 6, M_PONG = 7,   /* 6-7: connection indicator only (older builds ignore unknown types) */
       M_VOTE = 8, M_VOTES = 9,   /* 8-9: stage voting, presentation only (never in guest memory) */
       M_SAVE = 10,
       M_SEATS = 11,              /* the host, once a second: every seat's address and who has left (host hand-over) */
       M_RESYNC = 12,
       M_STATE = 13,             /* SR_SS (statesync.inc, research): a racer's record from the seat that owns it */
       M_HIT = 14, M_HITACK = 15,   /* SR_SS: a hit on a racer the receiver owns, and its confirmation */
       M_SSEND = 16, M_SSGO = 17,   /* SR_SS: back in the menus after a race; the frame lockstep goes on from */
       M_BUMP = 18,                 /* SR_SS: our racer pushed a racer the receiver owns */
       M_SSAT = 19,                 /* SR_SS: this machine has reached the race's first frame (seat, race id) */
       M_SSBOOK = 20 };             /* SR_SS: Survival's book (Emerald holder, counts, hit points), from the host */
/* The relay budget includes the save packet's own eight-byte header. */
enum { SAVE_HEADER = 8, SAVE_PIECE = RELAY_MAX_PAYLOAD - SAVE_HEADER };
#define PROTO 8  /* the host also returns the sender confirmed inputs */
static sock_t g_sock = SOCK_BAD;
typedef struct {
    struct sockaddr_in addr;
    uint32_t ack[MAXP];  /* per player slot: frames of that player this peer has told us it holds */
    uint32_t sums[RING], sum_frames[RING], compared[RING];
    uint64_t last_recv_ns;
    int hello;
    int rtt_us[5], rtt_n, rtt_i;  /* race-time round trips (M_PING / M_PONG), the last five */
    unsigned turn;                /* input packets sent to it (net_send_input_to: which old piece goes next) */
} NetPeer;
static NetPeer g_peers[MAXP];
static _Atomic int g_net;         /* 1: a session is on */
static _Atomic int g_net_ended;   /* the session ended (desync, left, lost): the game goes on alone */
static int g_me, g_players = 2, g_delay = 4;
static int g_is_host;
/* ---- The host leaves, the race goes on (user, 2026-12-18) ----
 * The host confirms every input, so until now its leaving ended the race for all. Now the lowest seat still there
 * takes over (g_host). The old host may have confirmed frames to one guest and not to another, so first every
 * remaining player tells the new host which confirmed inputs it holds (M_RESYNC: the M_INPUT layout, sections for
 * every seat) and the new host takes the furthest of each; only then does it confirm new frames, and the old host's
 * seat gets the neutral "left" input like any leaver. Guests reach each other at the addresses the host hands out
 * (M_SEATS; through the online server these are the seats' own server addresses). */
static uint8_t g_gone[8];
static int g_host;                    /* the host's seat: 0 until a hand-over */
static int g_mig;                     /* 0 no hand-over; 1 waiting for the new host g_host; 2 this machine is taking over */
static uint64_t g_mig_ns;
static unsigned g_mig_tx, g_mig_rx, g_mig_any;  /* hand-over packets sent / taken / seen at all (the log) */
static uint8_t g_mig_heard[8];
static uint32_t g_mig_have[8][8];
static unsigned g_seats_gone;         /* the host's last M_SEATS: seats that have left */
static uint16_t g_lead_btn;           /* a host that is not player 1: its Track Select presses, sent as player 1's */
static int g_me, g_players;
static int talks(int p) { return p != g_me && ((g_is_host || g_mig == 2) ? 1 : p == g_host); }
#define FOR_PEERS(p) for (int p = 0; p < g_players; p++) if (!talks(p)) continue; else
static int g_test_coordinator;  /* local test server confirms inputs, P1 owns menu choices */
static int g_native_session;
static uint32_t native_seed_addr;
/* Seamless online: every peer reached the session with its own offline save data in RAM (unlocks,
 * rules, records). The host's copy travels in WELCOME so all machines race on the same image; this
 * machine's own copy is kept here and put back when the session ends (the offline card is never
 * written meanwhile: exi_online_card). */
#define NATIVE_SAVE_ADDR 0x81AAD000u
#define NATIVE_SAVE_SIZE 0x6F0u
static uint8_t g_offline_save[NATIVE_SAVE_SIZE];
static int g_have_offline_save, g_native_restore, g_online_defaults_seeded;
static void native_save_keep(void) {
    memcpy(g_offline_save, mem_phys(NATIVE_SAVE_ADDR & 0x3FFFFFFFu), NATIVE_SAVE_SIZE);
    g_have_offline_save = 1;
}
static void native_save_restore(void) {
    if (!g_have_offline_save) return;
    memcpy(mem_phys(NATIVE_SAVE_ADDR & 0x3FFFFFFFu), g_offline_save, NATIVE_SAVE_SIZE);
    g_have_offline_save = 0;
    rt_log("[online] this machine's own save data is back in game memory");
}
/* The room's own part of the game's random numbers: drawn by the host for each session, sent in WELCOME bytes 82-83. Every
 * room began from one fixed number, so the first Random on Player Entry was the same racer and gear in nearly every room
 * (players, 2026-12-21). 0 (as before) when a joiner's build does not know it (HELLO byte 80 bit 2). */
static uint32_t g_room_seed;
static int g_room_full, full_stage_able(void);  /* the full track (netplay_full_stage) */
static int g_room_story;  /* everybody races in Story Mode (netplay_story_together) */
static uint32_t room_seed_mix(void) { return g_room_seed * 0x9E3779B1u; }
uint32_t online_race_seed(uint32_t ticks) {
    return g_native_session ? (0x13579BDFu + g_frame * 675000u) ^ room_seed_mix() : ticks;
}
static int g_inet;  /* internet session: the socket came from the lobby (inet.c owns closing it) */
static uint8_t g_in[MAXP][RING][8];  /* confirmed inputs only */
static uint8_t g_proposed[RING][8];  /* guest proposals awaiting confirmation */
static unsigned g_late[MAXP];
static uint64_t g_host_tick;
static uint32_t g_host_horizon;  /* host input clock, independent of local playback */
static _Atomic int g_catch_up;
static int g_ss_on, g_ss_pace;  /* statesync.inc */
static uint8_t g_ss_at[MAXP];
static _Atomic int g_backlog;  /* a guest: confirmed frames it has not played yet, beyond the usual input delay */
/* how far this machine is behind the room, in frames (0 for the host and outside a session) */
int netplay_backlog(void) { return g_net && !g_net_ended && !g_is_host ? g_backlog : 0; }
int netplay_catch_up(void) {
    if (g_ss_on && g_ss_pace) return 0;  /* a state-sync race catches up by leaving pictures out, at 60 retraces a second */
    /* SR_TEST_CATCHUP=1 (tests): a guest stays in catch-up, as a slower device behind a real connection does */
    static int force = -1;
    if (force < 0) force = getenv("SR_TEST_CATCHUP") != NULL;
    if (force && g_net && !g_net_ended && !g_is_host) return 1;
    return g_catch_up && g_net && !g_net_ended;
}
static uint32_t g_in_f[MAXP][RING];   /* which frame each slot holds (0: none) */
static uint32_t g_have[MAXP];         /* other players' inputs held without a gap up to this frame (own: g_local_upto) */
static int g_fwd_pending;             /* host: a guest's new inputs still have to be passed on to the others */
static uint32_t g_local_upto;         /* our own inputs are decided up to this frame */
static uint32_t g_sum_upto;           /* our checksums are known up to this frame */
static uint32_t g_sum_mine[RING], g_sum_mine_f[RING];
/* Desync detail: a hash of every 4 KiB page of the checked block, per frame (same frames as g_sum_mine). A desync
 * message carries the low 16 bits of the sender's pages for that frame (524 bytes: the relay passes up to 1024;
 * older builds read only the first 12 bytes), so the machine
 * told about it logs which pages differ, and both log their own pages. */
#define NPAGES 256
static uint32_t g_page_next[NPAGES], g_pages[RING][NPAGES];
const uint8_t* ram_block_view(uint32_t blk);
void ram_hash_keep_clear(void);
static void page_hashes(uint32_t blk, uint32_t* out) {
    const uint64_t* q = (const uint64_t*)ram_block_view(blk);
    for (int pg = 0; pg < NPAGES; pg++, q += 4096 / 8) {
        uint64_t h = 0xCBF29CE484222325ull;
        for (int i = 0; i < 4096 / 8; i++) h = (h ^ q[i]) * 0x100000001B3ull;
        out[pg] = (uint32_t)(h ^ (h >> 32));
    }
}
/* In-game sessions compare the simulation checksum (seats.c), not memory blocks, so the page hashes above say
 * nothing there. For those, the compared state itself (the 8 racer records and the three words) is kept for the
 * last 64 frames, and a desync writes the frame in question to desync-<frame>-p<seat>.bin on each machine: two
 * such files, one per machine, show the exact bytes that differ (tools: compare them offset by offset). */
static int menu_screen(uint32_t* work);
enum { SIMRING = 600 /* 10 s (20 MB): a host that hears of a desync late, its guests running behind it, still holds that frame (64 did not: live test 2026-12-18) */, SIM_RACERS = 8 * GAME_PLAYER_SIZE, SIM_BYTES = 8 * GAME_PLAYER_SIZE + 16 };
static uint8_t* g_sim_ring;
static uint32_t g_sim_f[SIMRING];
enum { TRACERING = 1024 };
static uint32_t g_trace[TRACERING][8];
static uint32_t g_trace_jobs(void);
static void sim_keep(uint32_t f) {
    if (!g_sim_ring) g_sim_ring = calloc(SIMRING, SIM_BYTES);
    if (!g_sim_ring) return;
    uint8_t* d = g_sim_ring + (size_t)(f % SIMRING) * SIM_BYTES;
    memcpy(d, mem_phys(GAME_PLAYERS), SIM_RACERS);
    put32(d + SIM_RACERS, ld32(GAME_RACE_PHASE));
    put32(d + SIM_RACERS + 4, ld32(GAME_HUMAN_COUNT));
    put32(d + SIM_RACERS + 8, ld32(0x8021B8C0u));
    put32(d + SIM_RACERS + 12, (uint32_t)menu_screen(NULL));
    g_sim_f[f % SIMRING] = f;
    {   /* a small trace of every frame (1,024 kept): where the game's own sequence stands, to see on which frame
         * two machines part ways before the state differs */
        uint32_t vi_field_count(void);
        uint32_t* t = g_trace[f % TRACERING];
        uint32_t vi_det_source(int i); t[0] = f; t[1] = vi_det_source(0);  /* retraces handed to a frame wait */ t[2] = ld32(0x81A16CA0u); t[3] = ld32(0x81A16CA4u);
        t[4] = (uint32_t)ld8(0x81A9419Cu) | g_trace_jobs() << 8; t[5] = vi_field_count();
        t[6] = (vi_det_source(1) & 0xFFFFu) | vi_det_source(2) << 16;  /* by an idle tick | at a marked wait loop */ t[7] = ld32(GAME_RACE_PHASE);
    }
}
static void sim_dump(uint32_t f) {
    if (!g_sim_ring || g_sim_f[f % SIMRING] != f) {
        rt_log("[net] desync detail: the state of frame %u is no longer kept", f);
        return;
    }
    static int dumped;
    if (dumped++) return;  /* one per run: every later goodbye asked for another frame (500 files in a live test) */
    char name[64];
    snprintf(name, sizeof name, "desync-%u-p%d.bin", f, g_me + 1);
    FILE* out = fopen(name, "wb");
    if (!out) return;
    fwrite(g_sim_ring + (size_t)(f % SIMRING) * SIM_BYTES, 1, SIM_BYTES, out);
    for (uint32_t k = 0; k < TRACERING; k++) {  /* oldest first */
        const uint32_t* t = g_trace[(f + 1 + k) % TRACERING];
        uint8_t row[32];
        for (int w = 0; w < 8; w++) put32(row + 4 * w, t[w]);
        fwrite(row, 1, sizeof row, out);
    }
    fclose(out);
    rt_log("[net] desync detail: the compared state of frame %u saved as %s", f, name);
}
static void log_pages(uint32_t f, const uint32_t* pg, const char* whose) {
    rt_log("[net] desync detail: %s page hashes of block %u (%08X-%08X) at frame %u:", whose, f % NBLOCKS,
           0x80000000u + (f % NBLOCKS) * 0x100000u, 0x80000000u + (f % NBLOCKS) * 0x100000u + 0xFFFFFu, f);
    for (int row = 0; row < NPAGES; row += 16) {
        char line[200]; int n = 0;
        for (int i = row; i < row + 16; i++) n += snprintf(line + n, sizeof line - (size_t)n, " %08X", pg[i]);
        rt_log("[net]   %02X:%s", row, line);
    }
}
static void compare_pages(uint32_t f, const uint32_t* mine, const uint8_t* theirs, int who) {
    char line[400]; int n = 0, bad = 0;
    for (int i = 0; i < NPAGES; i++) {
        uint32_t t = (uint32_t)theirs[i * 2] | (uint32_t)theirs[i * 2 + 1] << 8;
        if (t == (mine[i] & 0xFFFFu)) continue;
        if (bad++ < 24 && n < (int)sizeof line - 12) n += snprintf(line + n, sizeof line - (size_t)n, " %08X", 0x80000000u + (f % NBLOCKS) * 0x100000u + (uint32_t)i * 4096u);
    }
    rt_log("[net] desync detail: %d of %d pages (4 KiB) differ from player %d at frame %u:%s%s", bad, NPAGES, who + 1, f,
           bad ? line : " none: this machine matches that player here, so the difference is on another player's machine", bad > 24 ? " ..." : "");
}
static unsigned g_sums_compared;
static uint64_t g_last_send_ns;

/* Connection indicator (menu.cpp draws it): written by the game thread, read by the overlay.
 * Level 3 green, 2 yellow, 1 red, 0 nothing to show. Lockstep needs each input to arrive within the input delay:
 * the colour comes from that margin and from how often frames really waited, not from ping alone. */
static _Atomic int g_conn_rtt = -1, g_conn_level, g_conn_bars, g_conn_delay;
static uint64_t g_ping_last_ns;
static uint8_t g_waited_ring[120];
static int g_waited_n, g_waited_i, g_level_shown, g_level_next, g_level_streak;
int netplay_connection(int* rtt_ms, int* delay, int* level, int* bars) {
    if (!g_net || g_net_ended) return 0;
    *rtt_ms = g_conn_rtt; *delay = g_conn_delay; *level = g_conn_level; *bars = g_conn_bars;
    return *level > 0;
}
static int median5(const NetPeer* q) {
    int s[5], n = q->rtt_n;
    memcpy(s, q->rtt_us, sizeof s);
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && s[j] < s[j - 1]; j--) { int t = s[j]; s[j] = s[j - 1]; s[j - 1] = t; }
    return n ? s[n / 2] : -1;
}
static void conn_update(uint64_t now) {
    int worst = -1;
    FOR_PEERS(p) {
        int m = median5(&g_peers[p]);
        if (m > worst) worst = m;
        if ((double)(now - g_peers[p].last_recv_ns) > 1.5e9) worst = 1 << 30;  /* silent for 1.5 s */
    }
    int waited = 0;
    for (int i = 0; i < g_waited_n; i++) waited += g_waited_ring[i];
    int wait_pct = g_waited_n ? waited * 100 / g_waited_n : 0;
    int level, bars;
    if (worst < 0) level = 0, bars = 0;
    else {
        int rtt = worst / 1000;
        /* time an input has before it is needed, minus the round trip through the host (input_ready: the host
         * answers only once every guest's input is in): under 0 the game must wait */
        int margin_ms = g_delay * 1000 / 60 - rtt;  /* PROTO 8 confirms even in a two-seat room */
        if (worst == 1 << 30 || margin_ms < 0 || wait_pct >= 20 || rtt > 250) level = 1;
        else if (margin_ms < 17 || wait_pct >= 5 || rtt > 150) level = 2;
        else level = 3;
        bars = level == 1 ? 1 : level == 2 ? 2 : rtt <= 80 ? 4 : 3;
        g_conn_rtt = worst == 1 << 30 ? -1 : rtt;
    }
    /* a colour changes only after holding for a second (four samples), so one late packet does not flash red */
    if (level == g_level_next) g_level_streak++; else { g_level_next = level; g_level_streak = 1; }
    if (g_level_shown == 0 || g_level_streak >= 4 || level == 0) g_level_shown = level;
    g_conn_level = g_level_shown;
    g_conn_bars = g_level_shown == level ? bars : g_level_shown == 3 ? 3 : g_level_shown;
    g_conn_delay = g_delay;
}
static void net_send_input(void);
static void send_peer(int p, const uint8_t* msg, int len);
static int ss_racing(void);  /* statesync.inc: a state-sync race (or its wait for the room) is running */
static uint8_t ss_race_id(void);
/* How a room's races run: 1 = state sync (statesync.inc; the way online works since 2026-12-24), 0 = lockstep as
 * in the menus ("classic"). The host decides and tells every joiner in its welcome (byte 7, bit 0x80); a host
 * runs classic only with SR_SS=0, a fallback no menu shows. */
static int g_ss_room = 1;
/* 1 = every machine of this session has the same added characters (char_slots_roster_sig); 0 = the session runs
 * without them (char_slots.c room_off). Decided by the host in the handshake, told in the welcome (byte 79). */
static int g_room_added = 1;
static int g_added_told;  /* this session's player was told (once, on Player Entry) that the room has no added characters */
int char_slots_count(void);
const char* char_slots_name(int id);
uint32_t char_slots_roster_sig(void);
int netplay_added_off(void) { return g_net && !g_net_ended && !g_room_added; }
/* The same for added gears (char_slots_gear_sig): 0 = no gear list of this session offers one. HELLO bytes 84-87 with
 * bit 1 of byte 80 (a build before v0.16.5 says nothing: the room keeps them, as before), WELCOME byte 81 bit 0. */
static int g_room_gears = 1;
uint32_t char_slots_gear_sig(void);
const char* char_slots_gear_shared(int i);
int netplay_gears_off(void) { return g_net && !g_net_ended && !g_room_gears; }
/* CPU Difficulty on a room's Mode Select (cpu_menu.c cpu_menu_room): 1 = the button is there; the host's choice there, on every copy in the same step */
int netplay_cpu_menu(void) { return g_room_cpu && ((g_net && !g_net_ended) || g_rep); }
void netplay_cpu_level(int level) {
    settings_fix_cpu_level(level);
    if (g_net && g_is_host) { g_settings.cpu_level = level; settings_apply(); }     /* the host's own setting too: their next room starts with it */
}
/* Player Entry: 1 = a racer's own Running Gear comes second in its gear list, after added boards that come first (char_slots.c gear_running) */
int netplay_gear_order(void) { return (g_net && g_net_ended) || g_gear_order; }
static int ss_env(void);
static void ss_session_reset(void);
static int ss_host_gone(const char* why);  /* a guest in a state-sync race: the next host takes over; 0: nobody else is left */
static void mig_send(int p);
static int mig_begin(const char* why);
static void mig_pump(void);
static void mig_handle(int p, const uint8_t* m, int len);
static void confirm_inputs(uint32_t f, int racing, uint64_t silence_ns);
static uint8_t g_drop_tell[];
static void drop_tell(int p);
static void ping_tick(void) {  /* four times a second, to every machine we talk to */
    uint64_t now = platform_now_ns();
    if (now - g_ping_last_ns < 250000000ull) return;
    g_ping_last_ns = now;
    uint8_t m[12] = {'S', 'R', M_PING, (uint8_t)g_me};
    for (int i = 0; i < 8; i++) m[4 + i] = (uint8_t)(now >> (8 * i));
    FOR_PEERS(p) send_peer(p, m, sizeof m);
    static unsigned tick;
    if (g_is_host && g_players > 2 && !(++tick & 3)) {  /* once a second */
        uint8_t t[8 + 6 * 8] = {'S', 'R', M_SEATS, (uint8_t)g_me, 0, (uint8_t)g_players};
        for (int q = 0; q < g_players; q++) {
            if (g_gone[q]) t[4] |= (uint8_t)(1u << q);
            memcpy(t + 8 + q * 6, &g_peers[q].addr.sin_addr.s_addr, 4);
            memcpy(t + 12 + q * 6, &g_peers[q].addr.sin_port, 2);
        }
        FOR_PEERS(p) if (!g_gone[p]) send_peer(p, t, 8 + 6 * g_players);
        for (int q = 0; q < g_players; q++) if (g_gone[q] && g_drop_tell[q]) { g_drop_tell[q]--; drop_tell(q); }
    }
    conn_update(now);
}

static int same_peer(const struct sockaddr_in* a, const struct sockaddr_in* b) {
    return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port;
}

/* Keepalive during a stall: while the game thread is held for over a second (a long first shader compile, seen as a
 * 3-6 s render-thread wait at race start on Linux under WSL, 2026-11-30), nothing is sent, and the other machines
 * give a silent player up after 4 s in a race. A helper thread then resends the last input packet sent to each
 * machine, exactly as it went out (a duplicate UDP packet, which every build already ignores: no NET_COMPAT change). */
enum { KA_SLOTS = 8 };
static struct { struct sockaddr_in key, to; uint16_t len; uint8_t data[1600]; } g_ka[KA_SLOTS];  /* key: the player */
static atomic_flag g_ka_lock = ATOMIC_FLAG_INIT;
static _Atomic uint64_t g_ka_game_ns;  /* the game thread's last network poll */
static void ka_remember(const void* raw, int len, const struct sockaddr_in* key, const struct sockaddr_in* to) {
    if (len <= 0 || len > (int)sizeof g_ka[0].data) return;
    while (atomic_flag_test_and_set(&g_ka_lock)) {}
    int slot = -1;
    for (int i = 0; i < KA_SLOTS && slot < 0; i++)
        if (!g_ka[i].len || (g_ka[i].key.sin_addr.s_addr == key->sin_addr.s_addr && g_ka[i].key.sin_port == key->sin_port))
            slot = i;
    if (slot >= 0) { g_ka[slot].key = *key; g_ka[slot].to = *to; memcpy(g_ka[slot].data, raw, (size_t)len); g_ka[slot].len = (uint16_t)len; }
    atomic_flag_clear(&g_ka_lock);
}
static int ka_thread(void* arg) {
    (void)arg;
    uint64_t logged = 0;
    for (;;) {
        platform_sleep_ns(250000000ull);
        if (!g_net || g_net_ended) continue;
        uint64_t now = platform_now_ns(), last = g_ka_game_ns;
        if (!last || now - last < 1000000000ull) continue;
        while (atomic_flag_test_and_set(&g_ka_lock)) {}
        for (int i = 0; i < KA_SLOTS; i++)
            if (g_net && !g_net_ended && g_ka[i].len)
                sendto(g_sock, (const char*)g_ka[i].data, g_ka[i].len, 0, (const struct sockaddr*)&g_ka[i].to, sizeof g_ka[i].to);
        atomic_flag_clear(&g_ka_lock);
        tl_mark('K', 0, (uint32_t)((now - last) / 1000000), 0);
        if (last != logged) { logged = last; rt_log("[net] the game is held over 1 s: keeping the connection alive"); }
    }
    return 0;
}

/* Relay mode (relay.c): a peer is a virtual seat address and everything goes through the online server. */
static void net_sendto(const void* msg, int len, const struct sockaddr_in* addr) {
    int input = len > 2 && ((const uint8_t*)msg)[2] == M_INPUT;
    struct sockaddr_in real;
    if (relay_direct_to(addr, &real)) { /* a direct link to that seat (relay.c): straight there, unwrapped */
        sendto(g_sock, (const char*)msg, len, 0, (const struct sockaddr*)&real, sizeof real);
        if (input) ka_remember(msg, len, addr, &real);
        return;
    }
    if (relay_seat_of(addr) >= 0) {
        uint8_t w[1600];
        int k = relay_wrap(msg, len, addr, w, sizeof w);
        if (k) sendto(g_sock, (const char*)w, k, 0, (const struct sockaddr*)relay_server(), sizeof(struct sockaddr_in));
        if (k && input) ka_remember(w, k, addr, relay_server());
        return;
    }
    sendto(g_sock, (const char*)msg, len, 0, (const struct sockaddr*)addr, sizeof *addr);
    if (input) ka_remember(msg, len, addr, addr);
}
/* recvfrom that hands the server's own messages to relay.c; -1 when nothing (more) is waiting */
static int net_recvfrom(uint8_t* m, int cap, struct sockaddr_in* from) {
    for (int budget = 0; budget < 64; budget++) {
        socklen_t fl = sizeof *from;
        int n = (int)recvfrom(g_sock, (char*)m, cap, 0, (struct sockaddr*)from, &fl);
        if (n < 0) return n;
        int r = relay_unwrap(m, n, from);
        if (relay_party_return_ready()) {
            g_net_ended = 1;
            overlay_chat_room(0);
            return -1;
        }
        if (r == 0) continue;
        return r > 0 ? r : n;
    }
    return -1;
}

static void send_peer(int p, const uint8_t* msg, int len) {
    net_sendto(msg, len, &g_peers[p].addr);
}

/* The same message to several seats (bit p of `seats`). Seats reached through the online server share one packet:
 * the server copies it (relay_wrap_seats). Seats with a direct link, and LAN seats, get their own. Returns the
 * number of packets that left this machine. */
static int send_seats(unsigned seats, const uint8_t* msg, int len) {
    unsigned via = 0; int sent = 0;
    for (int p = 0; p < MAXP; p++) {
        if (!(seats >> p & 1)) continue;
        struct sockaddr_in real;
        int seat = relay_seat_of(&g_peers[p].addr);
        if (seat >= 0 && seat < 8 && !relay_direct_to(&g_peers[p].addr, &real)) via |= 1u << seat;
        else { send_peer(p, msg, len); sent++; }
    }
    if (via) {
        uint8_t w[1600];
        int k = relay_wrap_seats(msg, len, via, w, sizeof w);
        if (k) { sendto(g_sock, (const char*)w, k, 0, (const struct sockaddr*)relay_server(), sizeof(struct sockaddr_in)); sent++; }
    }
    return sent;
}

/* A guest who leaves a room of 3-4 (or stops answering) no longer ends the race for everyone: the host fills that
 * seat from the next frame it has not sent yet with a neutral controller carrying PAD_SEAT_LEFT (never a real
 * button), so every machine sees the departure in the same frame and does the same thing (seat_left_frame). */
#define SCREEN_PLAYER_ENTRY 0x18
static int menu_screen(uint32_t* work);
static void native_race_return(GcPad* pad);
static int g_restore_given_up;  /* native_race_return found no way on: the player leaves the race by hand */
static uint32_t find_game_task(uint32_t function);
static int race_live(void);
static unsigned g_restore_ticks;
static void auto_online_tick(void);
static void auto_online_pad(GcPad* p);
static int auto_pre;
#define PAD_SEAT_LEFT 0x8000u
/* a fill-in test player (SR_AUTO_CPU=1): its racer is driven by the game's CPU in races, on every machine the same frame.
 * Bit 0x0080 is no GameCube button; real players never send it. */
#define PAD_SEAT_CPU 0x0080u
/* ---- The load gate (in-game sessions) ----
 * The game has one loader thread (81A93850, fn 8194E678): the main thread clears a flag (81A9419C), wakes it, and
 * polls the flag until the loader sets it again. How many frames a job takes depends on the machine (a stage load
 * finished a frame or more apart on a PC and a Switch: every racer set up on one and not yet on the other, user's
 * desync dump of frame 2651, 2026-12-17), so each machine would go on from a different frame.
 * Here every machine reports in its own input (two spare controller bits, the same bytes every machine sees for a
 * frame) that its loader is idle after job number J, and the game's polls (patches.txt: the four reads) see "done"
 * only from the first frame on which every player's input says so for the current job. Jobs start on the same
 * frame everywhere (the game's own code), so J is the same number on every machine. */
#define PAD_LOADED_MASK 0x6000u   /* 0 = busy; 1..3 = idle after job (J % 3) + 1 */
#define LOAD_FLAG 0x81A9419Cu
static uint32_t g_gate_jobs;      /* jobs started in this session */
static int g_gate_open;
static int gate_on(void);
void load_gate_job(void) {
    if (!gate_on()) return;
    g_gate_jobs++;
    g_gate_open = 0;
}
uint32_t load_gate(uint32_t done) {
    if (!gate_on()) return done;
    return done && g_gate_open ? done : 0;
}
/* A story movie with its own voice track (818BCD08, state 4) stands still until that track plays (818B76DC, r3 = 1), and only then
 * takes START. In every healthy run the track was ready after five frames (34 copies measured, 2026-12-30). On a machine whose streamed
 * music had stopped it never was: that machine sat before its movie, missed the host's START and the room ended with "the games no longer match"
 * (racers set up on one machine, a movie on the other). Sound must not decide where the game goes: in step the wait is five frames everywhere.
 * SR_TEST_DEADVOICE=1 (tests): the track never plays here; =2: the same with the old wait. */
#define VOICE_FRAMES 5u
uint32_t movie_voice_ready(uint32_t ready) {
    static uint32_t last, waited;
    static int test = -1;
    if (test < 0) { const char* e = getenv("SR_TEST_DEADVOICE"); test = e ? atoi(e) : 0; }
    if (test) ready = 0;
    if (!gate_on() || test == 2) return ready;
    if (g_frame != last + 1) waited = 0;  /* another movie */
    last = g_frame;
    const uint32_t due = waited++ >= VOICE_FRAMES;
    if (due != (ready != 0) && waited <= VOICE_FRAMES + 1u)
        rt_log("[net] frame %u: the movie's voice track is %s; the movie goes by frames", g_frame, ready ? "early" : "not playing here (no streamed sound)");
    return due;
}
/* The other three polls (8194D0DC, 8194D54C, 8194D990) sit in loops that give a load up as a scene ends: the main thread sleeps
 * a moment and looks again, inside one frame. No frame, so no player's report: the gate never opened and the whole room stood on a black
 * screen for good (four devices after a story race, 2026-12-29). There this machine's own loader counts. It may be done sooner than on another
 * machine, and game time goes on meanwhile (vi.c det_idle_tick), so everybody leaves the loop after the same half second of game time. */
#define GATE_BLOCK_STEPS 30u
uint32_t load_gate_block(uint32_t done) {
    uint32_t ppc_detclock_steps(void);
    static uint32_t since, until, job;
    static int waiting;
    if (!gate_on()) { waiting = 0; return done; }
    if (g_gate_open) { waiting = 0; return done; }
    {   static int old = -1;  /* SR_TEST_OLDGATE=1 (tests): the wait without an end */
        if (old < 0) old = getenv("SR_TEST_OLDGATE") != NULL;
        if (old) return 0; }
    const uint32_t now = ppc_detclock_steps();
    if (!waiting || job != g_gate_jobs) {
        waiting = 1;
        job = g_gate_jobs;
        since = now;
        until = now + GATE_BLOCK_STEPS;
        rt_log("[net] frame %u: a scene ends while job %u still loads (this machine %s)", g_frame, g_gate_jobs, done ? "is done" : "is not");
        return 0;
    }
    if ((int32_t)(now - until) < 0) return 0;
    {   static int slow = -1;  /* SR_TEST_SLOWLOAD=<steps> (tests): this machine's loader takes that much longer */
        if (slow < 0) { const char* e = getenv("SR_TEST_SLOWLOAD"); slow = e ? atoi(e) : 0; }
        if (now - since < (uint32_t)slow) done = 0; }
    if (!done) { until += GATE_BLOCK_STEPS; return 0; }
    rt_log("[net] frame %u: load given up after %u steps", g_frame, now - since);
    waiting = 0;
    g_gate_open = 1;  /* every machine is here in this same frame */
    return done;
}
static uint32_t g_gone_filled[MAXP];
static unsigned g_left_seen;          /* seats whose PAD_SEAT_LEFT this machine has acted on */
static uint32_t g_left_banner_until;  /* frame at which the "left" banner goes away */
static uint32_t g_sent_upto;
static int live_guests(void) {
    int n = 0;
    for (int p = 0; p < g_players; p++) n += p != g_host && !g_gone[p];
    return n;
}
/* A player the host goes on without (fell behind, stopped answering) is told so, a few times: its game may still be
 * running. Live test 2026-12-18: a phone dropped for falling behind kept going, found the host silent, started a
 * host hand-over, and every other player followed it away from a host that was fine: the room fell apart. */
static uint8_t g_drop_tell[MAXP];
static void drop_tell(int p) {
    uint8_t b[12] = {'S', 'R', M_BYE, (uint8_t)g_me, 2 /* BYE_LOST */, 2 /* dropped */};
    put32(b + 8, g_frame);
    if (g_sock != SOCK_BAD) send_peer(p, b, sizeof b);
}
static int drop_seat(int p, const char* why) {  /* host only; 0: the last guest, the caller ends the session */
    if (!g_is_host || p == g_me || p < 0 || p >= g_players || g_gone[p] || live_guests() < 2) return 0;
    g_gone[p] = 1;
    g_drop_tell[p] = 6;
    drop_tell(p);
    g_gone_filled[p] = g_have[p];  /* the host passes on every real input it holds; later frames are neutral */
    rt_log("[net] player %d %s at frame %u: the race goes on without them (neutral from frame %u)",
           p + 1, why, g_frame, g_have[p] + 1);
    return 1;
}
static void gone_fill(void) {
    for (int p = 0; p < g_players; p++) {
        if (!g_gone[p]) continue;
        while (g_gone_filled[p] < g_local_upto) {
            uint32_t f = ++g_gone_filled[p];
            GcPad n = k_neutral;
            /* A vacated seat must still get past Player Entry. Send ordinary
             * A taps there after announcing the departure. These go through
             * the same confirmed stream and recording as a real selection. */
            if (p == 0 && g_lead_btn) n.buttons = g_lead_btn;  /* Track Select listens to player 1 only */
            else if ((g_left_seen & (1u << p)) && f % 30 < 2 && menu_screen(NULL) == SCREEN_PLAYER_ENTRY)
                n.buttons = 0x0100u;
            /* after a race the way back to the vote (Back to Menu, then "Normal Race" and "Free Race", screens 0x02 /
             * 0x22 / 0x10) is confirmed by player 1 only: with that seat vacated the room sat on "Free Race"
             * (hand-over rehearsal, 2026-12-18). The cursor is already on the right entry on each of them. */
            else if (p == 0 && (g_left_seen & 1u) && f % 30 < 2 &&
                     (menu_screen(NULL) == 0x02 || menu_screen(NULL) == 0x22 || menu_screen(NULL) == 0x10))
                n.buttons = 0x0100u;
            /* player 1's seat also starts the race from Player Entry (START), which nobody else can */
            else if (p == 0 && (g_left_seen & 1u) && f % 30 >= 15 && f % 30 < 17 && menu_screen(NULL) == SCREEN_PLAYER_ENTRY)
                n.buttons = 0x1000u;
            else n.buttons = PAD_SEAT_LEFT;
            pack(&n, g_in[p][f % RING]);
            g_in_f[p][f % RING] = f;
            g_fwd_pending = 1;
        }
        g_have[p] = g_gone_filled[p];
    }
}
static uint32_t have_of(int slot) { return g_is_host && slot == g_me ? g_local_upto : g_have[slot]; }

static uint32_t input_ready(void) {
    if (g_is_host) gone_fill();
    uint32_t ready = g_local_upto;
    for (int p = 0; p < g_players; p++)
        if (have_of(p) < ready) ready = have_of(p);
    return ready;
}

enum { BYE_LEFT = 0, BYE_DESYNC = 1, BYE_LOST = 2 };
/* An in-game session has ended and the game is on its way back to the main menu by itself: the overlay covers the
 * walk back with a black screen (user, 2026-12-17: players should not watch it happen). */
static char g_return_why[96];
int netplay_returning(const char** why) {
    if (why) *why = g_return_why;
    return g_native_restore != 0 && g_restore_ticks < 1500;  /* 25 s at most: never a black screen for good */
}
static void net_end(int why, uint32_t frame, const char* log_text, const char* banner) {
    if (g_net_ended) return;
    g_net_ended = 1;
    if (g_native_session) g_native_restore = 1;  /* netplay_frame_start puts the offline save back */
    {   /* the black "Returning to main menu" screen (menu.cpp) says why, in one line */
        const char* why_text = why == BYE_DESYNC ? "Connection lost: the games no longer matched." :
                               why == BYE_LEFT ? "The session has ended." : "Connection lost.";
        snprintf(g_return_why, sizeof g_return_why, "%s", why_text);
    }
    overlay_chat_room(0);
    online_loading_set(0);
    rt_log("[net] %s", log_text);
    rt_log("[net] session ended at frame %u (%u checksums compared); %s",
           g_frame, g_sums_compared, g_native_session ? "returning to Mode Select" : "the game goes on offline");
    if (banner && why == BYE_DESYNC) {
        char report[256];
        snprintf(report,sizeof report,"%s\nPlease report it with sonicriders.log from each machine.",banner);
        overlay_set_banner(report);
    } else overlay_set_banner(banner);
    uint8_t b[12 + NPAGES * 2] = {'S', 'R', M_BYE, (uint8_t)g_me, (uint8_t)why};  /* tell the other machine why */
    put32(b + 8, frame);
    size_t len = 12;
    if (why == BYE_DESYNC && g_sum_mine_f[frame % RING] == frame) {  /* + our page hashes (b[5] = 1) */
        const uint32_t* pg = g_pages[frame % RING];
        log_pages(frame, pg, "this machine's");
        b[5] = 1;
        for (int i = 0; i < NPAGES; i++) { b[12 + i * 2] = (uint8_t)pg[i]; b[13 + i * 2] = (uint8_t)(pg[i] >> 8); }
        len = sizeof b;
    }
    for (int i = 0; i < 3 && g_sock != SOCK_BAD; i++)
        FOR_PEERS(p) if (!g_gone[p]) send_peer(p, b, (int)len);
}

static void sum_check(int p, uint32_t f) {
    NetPeer* peer = &g_peers[p];
    if (g_gone[p]) return;
    int s = (int)(f % RING);
    if (g_sum_mine_f[s] != f || peer->sum_frames[s] != f || peer->compared[s] == f) return;
    peer->compared[s] = f;
    g_sums_compared++;
    if (g_sum_mine[s] == peer->sums[s]) return;
    char t[200], b[200];
    snprintf(t, sizeof t, "DESYNC at frame %u: memory block %u differs from player %d (this machine %08X, peer %08X)",
             f, f % NBLOCKS, p + 1, g_sum_mine[s], peer->sums[s]);
    snprintf(b, sizeof b, "Desync with player %d at frame %u.\nThe online session has ended.", p + 1, f);
    if (g_native_session) sim_dump(f);
    net_end(BYE_DESYNC, f, t, b);
}

/* M_INPUT (PROTO 8): 'S' 'R' M_INPUT sender | sections u8 | checksums u8 | 0 0 | MAXP x u32: frames of each player
 * the sender holds (acknowledgements) | per section: player u8, first frame u32, count u8, count x 8 bytes |
 * checksums (frame u32, sum u32). A guest sends its own player; the host confirms all players. */
static uint32_t input_batch(int sections, int budget) {
    int sec = sections > 0 ? sections : 1;
    int n = (budget - INPUT_HEADER - NET_SUMS_ROOM - sec * NET_SECTION_HEAD) / (sec * 8);
    return n < 1 ? 1u : n > NET_MAX_BATCH ? (uint32_t)NET_MAX_BATCH : (uint32_t)n;
}
static void net_send_input_to(int p, uint32_t upto_unused) {
    (void)upto_unused;
    uint8_t m[8 + 4 * MAXP + 2 * MAXP * (NET_SECTION_HEAD + NET_MAX_BATCH * 8) + NET_SUMS_ROOM];
    NetPeer* peer = &g_peers[p];
    int slots[MAXP], nsec = 0;
    for (int s = 0; s < g_players; s++)
        if (g_is_host || s == g_me) slots[nsec++] = s;
    int budget = relay_seat_of(&peer->addr) >= 0 ? RELAY_MAX_PAYLOAD : NET_SAFE_UDP;
    uint32_t max_frames = input_batch(nsec, budget);
    /* More unacknowledged frames than fit: the packet carries a few of the oldest (resends of lost ones) and then
     * the newest in a second section. Oldest-only stalled long round trips: until an acknowledgement came back
     * every packet repeated the same oldest frames and the newest never left (Discord 2026-12-19: far players fell
     * behind and were dropped; 8-player rooms fit only ~13 frames). Receivers already take several sections of
     * one player (any order): no protocol change. */
    int split_frames = (budget - INPUT_HEADER - NET_SUMS_ROOM - 2 * nsec * NET_SECTION_HEAD) / (nsec * 8);
    m[0] = 'S'; m[1] = 'R'; m[2] = M_INPUT; m[3] = (uint8_t)g_me;
    m[6] = m[7] = 0;
    int nout = 0;
    for (int s = 0; s < ACK_SLOTS; s++) put32(m + 8 + s * 4, s < g_players ? have_of(s) : 0);
    size_t len = (size_t)INPUT_HEADER;
    for (int i = 0; i < nsec; i++) {
        int s = slots[i];
        uint32_t from = peer->ack[s] + 1;
        if (from < (uint32_t)g_delay + 1) from = (uint32_t)g_delay + 1;  /* the first D frames are neutral for all */
        uint32_t upto = g_is_host ? have_of(s) : g_local_upto;
        uint32_t n = upto >= from ? upto - from + 1 : 0;
        const uint8_t (*src)[8] = g_is_host ? g_in[s] : g_proposed;
        uint32_t first[2] = {from, 0}, count[2] = {n > max_frames ? max_frames : n, 0};
        if (n > max_frames && split_frames >= 4) {
            uint32_t old = (uint32_t)split_frames / 4, fresh = (uint32_t)split_frames - old;
            if (fresh > NET_MAX_BATCH) fresh = NET_MAX_BATCH;
            if (old > NET_MAX_BATCH) old = NET_MAX_BATCH;
            count[0] = old;
            first[1] = upto - fresh + 1; count[1] = fresh;
            /* The old part was always the oldest frames, so whatever lay between them and the fresh ones only
             * moved up three frames per round trip: a far seat that stalled for a moment (a screen loading) in a
             * big room never caught up and was dropped (8 seats after a hand-over to a host on a 150 ms line,
             * 2026-12-22: 344 frames in the time the host played 1,250). Every second packet now carries the next
             * piece of that stretch instead, in turns, so all of it arrives within a few packets; the others
             * still carry the oldest, which the receiver needs first. SR_TEST_NOROTATE=1: as before. */
            static int rotate = -1;
            if (rotate < 0) rotate = getenv("SR_TEST_NOROTATE") == NULL;
            uint32_t gap = n - fresh;  /* the frames before the fresh ones */
            if (rotate && gap > old && (peer->turn & 1u)) {
                uint32_t pieces = (gap + old - 1) / old, k = (peer->turn >> 1) % pieces;
                first[0] = from + k * old;
                if (first[0] + count[0] > from + gap) count[0] = from + gap - first[0];
            }
        }
        for (int r = 0; r < 2; r++) {
            if (r && !count[1]) break;
            m[len] = (uint8_t)s; put32(m + len + 1, first[r]); m[len + 5] = (uint8_t)count[r];
            len += NET_SECTION_HEAD;
            for (uint32_t k = 0; k < count[r]; k++, len += 8) memcpy(m + len, src[(first[r] + k) % RING], 8);
            nout++;
        }
    }
    m[4] = (uint8_t)nout;
    int ns = 0;
    for (uint32_t f = g_sum_upto >= 8 ? g_sum_upto - 7 : 1; f <= g_sum_upto; f++) {  /* our last 8 checksums */
        int s = (int)(f % RING);
        if (g_sum_mine_f[s] != f) continue;
        put32(m + len, f); put32(m + len + 4, g_sum_mine[s]);
        len += 8; ns++;
    }
    m[5] = (uint8_t)ns;
    peer->turn++;
    send_peer(p, m, (int)len);
}

static void net_send_input(void) {
    if (g_mig) {  /* hand-over: what this machine holds, instead of new inputs */
        FOR_PEERS(p) if (!g_gone[p]) mig_send(p);
        g_last_send_ns = platform_now_ns();
        return;
    }
    uint32_t upto = g_is_host ? input_ready() : g_local_upto;
    FOR_PEERS(p) if (!g_gone[p]) net_send_input_to(p, upto);
    g_sent_upto = upto;
    g_fwd_pending = 0;
    g_last_send_ns = platform_now_ns();
}

/* welcome: player number, input delay, players, the host's ring cap (byte 6 bit 0: 999, else 100) and
 * room camera (EFB width factor k, f32 at byte 8): shared visibility, each display uses its own shape */
static void net_send_welcome(int p) {
    uint8_t m[84] = {'S', 'R', M_WELCOME, (uint8_t)p, (uint8_t)g_delay, (uint8_t)g_players,
                     (uint8_t)((settings_ring_cap() == 999) | (settings_boost_hold() ? 2 : 0) |
                               (settings_ring_replenish() ? 4 : 0) | (settings_super_flight() ? 8 : 0) |
                               (settings_super_classic() ? 16 : 0) | (g_online_cpus ? 32 : 0) |
                               (g_online_ring_caps ? 0 : 64) | (g_online_fair_caps ? 128 : 0)),
                     /* byte 7: the Chaos Emerald options (settings.h SUPER_OPT_*, bits 0-5); bit 6: Turbulence with Y;
                      * bit 7: classic races (g_ss_room) */
                     (uint8_t)((settings_super_opts() & 0x3F) | (settings_turb_button() ? 64u : 0u) | (ss_env() ? 0 : 0x80u))};
    float k = settings_game_k();
    uint32_t kb;
    memcpy(&kb, &k, 4);
    put32(m + 8, kb);
    put32(m + 12, NET_COMPAT);
    snprintf((char*)m + 16,63,"%s",g_build_version);
    m[79] = (uint8_t)(g_room_added ? 1 : 0);  /* the room has its added characters */
    m[81] = (uint8_t)((g_room_gears ? 0 : 1) | (g_room_full ? 2 : 0) | (g_room_story ? 4 : 0) | settings_cpu_level() << 3 | (g_gear_order ? 32 : 0) | (g_room_cpu ? 64 : 0));  /* 64: the CPU Difficulty button on Mode Select */  /* 32: the gear lists' new order */  /* bits 3-4: the computer racers (settings_cpu_level); 1: the room races without the added gears; 2: on the full tracks; 4: everybody races in Story Mode */
    m[82] = (uint8_t)g_room_seed; m[83] = (uint8_t)(g_room_seed >> 8);
    m[80] = (uint8_t)settings_one_tap_grind();  /* the racers with One-tap grind: each player's own choice (HELLO) */
    send_peer(p, m, sizeof m);
    for (uint32_t off = 0; g_native_session && off < NATIVE_SAVE_SIZE; off += SAVE_PIECE) {
        uint32_t len = NATIVE_SAVE_SIZE - off < SAVE_PIECE ? NATIVE_SAVE_SIZE - off : SAVE_PIECE;
        uint8_t s[SAVE_HEADER + SAVE_PIECE] = {'S', 'R', M_SAVE, (uint8_t)p, (uint8_t)(off / SAVE_PIECE)};
        s[6] = (uint8_t)len; s[7] = (uint8_t)(len >> 8);
        memcpy(s + SAVE_HEADER, mem_phys((NATIVE_SAVE_ADDR + off) & 0x3FFFFFFFu), len);
        send_peer(p, s, SAVE_HEADER + len);
    }
}

/* ---- Stage voting at Track Select (Milestone 3). Presentation only: votes travel outside the lockstep and never
 * touch guest memory. The result reaches the game only as the host's own generated pad presses on Track Select,
 * which every machine receives like any input, so all load the same track.
 * Track Select (menu screen 0x16), from RAM dumps 2026-11-28 (notes/online-roadmap.md): a row of 8 tracks (the
 * cursor stops at both ends); A opens a second choice between the track (top) and its pair (bottom, stage + 8);
 * u32 81A16CA8 = the stage chosen now, 1-16; byte 803E0FFE != 0 while that second choice is open [likely]. */
#define SCREEN_TRACK_SELECT 0x16
#define TS_SELECTED 0x81A16CA8u
#define TS_PAIR_OPEN 0x803E0FFEu
#define VOTE_TRACKS 16
#define VOTE_FRAMES (15 * 60)
static uint32_t racer_for_port(int port);
static int g_reached_tracks;       /* the session's start has reached the main menu (the start-up presses stop) */
static int g_vote_on;              /* this machine shows the vote (Track Select in a session) */
static int g_vote_cursor = 1, g_vote_mine;
static int g_votes[MAXP];          /* host: the tally; guests: the host's last broadcast */
static int g_vote_left = VOTE_FRAMES, g_vote_result;  /* frames left; 1-8 once decided */
static int g_vote_gen;             /* host: frames since the last generated press */
static int g_vote_done;            /* host: A pressed on the winning track */
static uint16_t g_vote_prev;       /* this machine's controller last frame (press edges) */
static uint64_t g_vote_sent_ns;
static _Atomic int g_vote_key;     /* overlay: changes when anything shown changes */

static void vote_reset(void) {
    uint32_t cur = ld32(TS_SELECTED);
    g_vote_cursor = cur >= 1 && cur <= VOTE_TRACKS ? (int)cur : 1;  /* a stage; the panel steps 1, 9, 2, 10, ... */
    g_vote_mine = 0; g_vote_left = VOTE_FRAMES; g_vote_result = 0; g_vote_gen = 0; g_vote_done = 0;
    memset(g_votes, 0, sizeof g_votes);
}
static void vote_send(void) {  /* four times a second while voting */
    uint64_t now = platform_now_ns();
    if (now - g_vote_sent_ns < 250000000ull) return;
    g_vote_sent_ns = now;
    if (g_is_host) {
        uint8_t m[8 + MAXP] = {'S', 'R', M_VOTES, (uint8_t)g_me, (uint8_t)((g_vote_left + 59) / 60), (uint8_t)g_vote_result,
                         (uint8_t)g_players, 0};
        for (int p = 0; p < MAXP; p++) m[8 + p] = (uint8_t)g_votes[p];
        FOR_PEERS(p) if (!g_gone[p]) send_peer(p, m, sizeof m);
    } else if (g_vote_mine && g_votes[g_me] != g_vote_mine) {
        uint8_t m[5] = {'S', 'R', M_VOTE, (uint8_t)g_me, (uint8_t)g_vote_mine};
        send_peer(g_host, m, sizeof m);
    }
}
/* Host only. Each connected voter contributes one entry. Duplicate track
 * numbers intentionally stay in the draw. Only the result goes on the wire. */
static void vote_tally(void) {
    int tickets[MAXP], n = 0;
    for (int p = 0; p < g_players; p++) {
        if (g_gone[p] || g_votes[p] < 1 || g_votes[p] > VOTE_TRACKS) continue;
        tickets[n++] = g_votes[p];
    }
    g_vote_result = n ? tickets[net_random_index(n)] : (int)ld32(TS_SELECTED);
    if (g_vote_result < 1 || g_vote_result > VOTE_TRACKS) g_vote_result = 1;
    rt_log("[vote] result: track %d (random draw from %d votes)", g_vote_result, n);
    g_vote_sent_ns = 0;
}
/* ---- the native vote picture (gx_render.c vote_layout_frame; user design 2026-12-16): the 8 tracks as a 4 x 2 grid
 * of the game's own pictures with the course and its pair as two plates under each, each player's tag on the
 * course they picked, then a roulette hopping over the submitted picks (one stop per pick) onto the drawn one.
 * Presentation only: nothing here reaches guest memory; the host waits for the roulette before its presses. */
static OnlineVote g_vote_pub[8];
static atomic_flag g_vote_pub_lock = ATOMIC_FLAG_INIT;
static unsigned g_vote_pub_gen;
static int g_vote_tagged;
void online_read_vote(unsigned id, OnlineVote* out) {
    while (atomic_flag_test_and_set(&g_vote_pub_lock)) {}
    *out = g_vote_pub[id % 8];
    atomic_flag_clear(&g_vote_pub_lock);
}
static int g_roul_n, g_roul_tickets[MAXP], g_roul_final, g_roul_hops;
/* The vote's own sounds: the game's menu cursor and confirm sounds (ids as Player Entry asks for them, SR_SELOG),
 * requested at the frame end (frame_pacing.c, where a game function can be called). While a vote is on, what the
 * game's Track Select underneath asks for is dropped (patches.txt 80089120): it is driven by the host's presses. */
enum { VOTE_SE_MOVE = 0xA9000000u, VOTE_SE_OK = 0xA9000100u };
static uint32_t g_vote_ses[4];
static int g_vote_nses, g_vote_se_own;
static void vote_se(uint32_t id) { if (g_vote_nses < 4) g_vote_ses[g_vote_nses++] = id; }
void f_80089120(Cpu* c);
void vote_sounds(Cpu* c) {  /* game thread, frame end */
    for (int i = 0; i < g_vote_nses; i++) {
        Cpu t = *c;
        t.r[3] = g_vote_ses[i];
        g_vote_se_own = 1;
        f_80089120(&t);
        g_vote_se_own = 0;
        { static unsigned n; if (n++ < 40) rt_log("[vote] sound %08X asked, the game answered %08X", g_vote_ses[i], t.r[3]); }
    }
    g_vote_nses = 0;
}
int vote_sound_drop(void) { return g_vote_on && g_net && !g_vote_se_own; }
static uint32_t g_roul_start;
static int roul_gap(int j) {  /* frames before hop j + 1: quick at first, slowing down onto the winner */
    float t = g_roul_hops > 1 ? (float)j / (float)(g_roul_hops - 1) : 1.0f;
    return 3 + (int)(13.0f * t * t);
}
static void roul_begin(void) {  /* the picks in seat order; the hops end on the first pick equal to the result */
    g_roul_n = 0;
    for (int p = 0; p < g_players && p < MAXP; p++)
        if (g_votes[p] >= 1 && g_votes[p] <= VOTE_TRACKS && !(g_is_host && g_gone[p])) g_roul_tickets[g_roul_n++] = g_votes[p];
    g_roul_final = 0;
    for (int i = 0; i < g_roul_n; i++) if (g_roul_tickets[i] == g_vote_result) { g_roul_final = i; break; }
    g_roul_hops = g_roul_n > 1 ? (g_roul_n < 4 ? 3 : 2) * g_roul_n + g_roul_final : 0;
    if (g_roul_hops > 24) g_roul_hops = 24 - (24 - g_roul_final) % g_roul_n;
    g_roul_start = g_frame;
}
static int roul_frames(void) {
    int t = 0;
    for (int j = 0; j < g_roul_hops; j++) t += roul_gap(j);
    return t;
}
static int roul_highlight(int* landed) {
    if (!g_vote_result) { *landed = 0; return 0; }
    int t = (int)(g_frame - g_roul_start), j = 0;
    while (j < g_roul_hops && t >= roul_gap(j)) { t -= roul_gap(j); j++; }
    *landed = j >= g_roul_hops;
    if (*landed || !g_roul_n) return g_vote_result;
    return g_roul_tickets[j % g_roul_n];
}
static void vote_publish(int on) {
    void gx_vote_tag(unsigned tag);
    if (!on) {
        if (g_vote_tagged) { gx_vote_tag(0); g_vote_tagged = 0; }
        return;
    }
    OnlineVote v = {0};
    int landed = 0;
    v.cursor = (unsigned char)g_vote_cursor;
    v.result = (unsigned char)g_vote_result;
    v.highlight = (unsigned char)roul_highlight(&landed);
    v.landed = (unsigned char)landed;
    v.players = (unsigned char)g_players;
    v.me = (unsigned char)g_me;
    v.seconds = (unsigned char)((g_vote_left + 59) / 60);
    for (int p = 0; p < g_players && p < 8; p++) v.votes[p] = (unsigned char)g_votes[p];
    if (!g_is_host && g_vote_mine) v.votes[g_me] = (unsigned char)g_vote_mine;  /* this player's pick shows at once */
    while (atomic_flag_test_and_set(&g_vote_pub_lock)) {}
    if (memcmp(&v, &g_vote_pub[g_vote_pub_gen % 8], sizeof v)) g_vote_pub[++g_vote_pub_gen % 8] = v;
    unsigned id = g_vote_pub_gen % 8;
    atomic_flag_clear(&g_vote_pub_lock);
    gx_vote_tag(0x80000000u | id);
    g_vote_tagged = 1;
}

/* this machine's controller during the vote: it moves this player's own choice and the game hears nothing from it
 * (the host's presses are generated below), except the host's B (leaves Track Select; the vote starts again) */
static void vote_frame(GcPad* local) {
    g_lead_btn = 0;
    uint32_t work = 0;
    int screen = menu_screen(&work);
    static int off = -1;  /* SR_NOVOTE=1: no vote, the host's controller drives Track Select (scripted tests) */
    if (off < 0) off = getenv("SR_NOVOTE") && atoi(getenv("SR_NOVOTE"));
    /* only in Free Race (user, 2026-12-11): the menu work's +0x0E is the race kind picked on the way here (0 Free
     * Race, 1 Time Attack, 2 World Grand Prix, 3 Tag Mode, 4 Survival; PC menu routes 2026-12-11). Tag and Survival
     * have their own Track Select, where the host's controller picks as before. */
    int free_race = work >= 0x80000000u && work < 0x81C00000u && ld8(work + 0x0E) == 0;
    int on = !off && screen == SCREEN_TRACK_SELECT && free_race && g_reached_tracks && !g_net_ended;
    if (on && !g_vote_on) { vote_reset(); rt_log("[vote] Track Select: voting opens (%d s)", VOTE_FRAMES / 60); }
    g_vote_on = on;
    if (!on) { g_vote_prev = local->buttons; vote_publish(0); return; }
    uint16_t b = local->buttons, press = (uint16_t)(b & ~g_vote_prev);
    g_vote_prev = b;
    static int stick_prev;
    int sx = (int)local->stick_x - 128, sy = (int)local->stick_y - 128;
    int dir = sx > 50 ? 1 : sx < -50 ? -1 : sy > 50 ? 2 : sy < -50 ? -2 : 0, stick_edge = dir && dir != stick_prev;
    stick_prev = dir;
    if (!g_vote_result) {
        /* the grid: track k (0-7) in column k % 4, row k / 4; under it the course (stage k + 1) and its pair
         * (k + 9). Left / Right go along the row (round the grid); Up / Down through the four plate rows */
        int k = (g_vote_cursor - 1) % 8, lower = g_vote_cursor > 8, col = k % 4, row = k / 4, v = row * 2 + lower;
        if ((press & 0x0002u) || (stick_edge && dir == 1)) { if (++col == 4) { col = 0; v = (v + 2) % 4; } }
        if ((press & 0x0001u) || (stick_edge && dir == -1)) { if (--col < 0) { col = 3; v = (v + 2) % 4; } }
        if (((press & 0x0004u) || (stick_edge && dir == -2)) && v < 3) v++;
        if (((press & 0x0008u) || (stick_edge && dir == 2)) && v > 0) v--;
        int moved_to = (v / 2) * 4 + col + 1 + (v % 2) * 8;
        if (moved_to != g_vote_cursor) vote_se(VOTE_SE_MOVE);  /* the menus' own cursor sound, on this device only */
        g_vote_cursor = moved_to;
        if (press & 0x0100u) {
            vote_se(VOTE_SE_OK);
            g_vote_mine = g_vote_cursor;
            if (g_is_host) g_votes[g_me] = g_vote_mine;
            rt_log("[vote] this player votes for track %d", g_vote_mine);
        }
    }
    {   /* the roulette starts on every machine when the result is known */
        static int had_result;
        if (g_vote_result && !had_result) {
            roul_begin();
            if (g_me == 0 || (g_is_host && g_host)) g_vote_gen = -(roul_frames() + 45);  /* the host presses once it has landed */
        }
        had_result = g_vote_result != 0;
        /* the draw: the cursor sound on every hop, the confirm sound where it lands (user, 2026-12-17) */
        static int hop_shown, hop_landed;
        int landed = 0, shown = g_vote_result ? roul_highlight(&landed) : 0;
        if (!g_vote_result) hop_shown = hop_landed = 0;
        else {
            if (shown != hop_shown && !landed && g_roul_n > 1) vote_se(VOTE_SE_MOVE);
            if (landed && !hop_landed) vote_se(VOTE_SE_OK);
            hop_shown = shown; hop_landed = landed;
        }
    }
    uint16_t keep = g_me == 0 ? (uint16_t)(b & 0x0200u) : 0;  /* the host's B still goes back */
    *local = k_neutral;
    local->buttons = keep;
    if (g_is_host && !g_vote_result) {
        int all = 1;
        for (int p = 0; p < g_players; p++) if (!g_gone[p] && !g_votes[p]) all = 0;
        if (all && g_vote_left > 60) g_vote_left = 60;  /* everyone voted: one more second */
        if (--g_vote_left <= 0) vote_tally();
    } else if (!g_is_host && !g_vote_result && g_vote_left > 0) {
        g_vote_left--;  /* between the host's updates */
    }
    /* The room leader drives Track Select even when a separate loopback
     * coordinator confirms inputs for all seats, including player one. */
    if ((g_me == 0 || (g_is_host && g_host)) && g_vote_result && !keep) {
        /* one press every half second until the game leaves Track Select, each chosen from what the game shows now
         * (presses count g_delay frames later, so the next choice sees this one's effect; a press lost in a menu
         * animation is simply made again): on the row Left / Right to the pair, A; in the pair's choice Up / Down,
         * A. A wrong "open" flag could at worst pick the other half of the pair, never hang. */
        g_vote_gen++;
        if (g_vote_gen >= 30) {
            int cur = (int)ld32(TS_SELECTED), open = ld8(TS_PAIR_OPEN) != 0;
            int want = g_vote_result, pair_cur = (cur - 1) % 8 + 1, pair_want = (want - 1) % 8 + 1;
            uint16_t btn;
            if (open) btn = cur == want ? 0x0100u : want > 8 ? 0x0004u /* DOWN */ : 0x0008u /* UP */;
            else btn = pair_cur < pair_want ? 0x0002u : pair_cur > pair_want ? 0x0001u : 0x0100u;
            if (g_me == 0) local->buttons = btn;  /* held 4 frames */
            else g_lead_btn = btn;  /* gone_fill: goes out as the vacated player 1 seat's input */
            if (g_vote_gen >= 33) {
                g_vote_gen = 0;
                if (btn == 0x0100u && !g_vote_done) {
                    rt_log("[vote] host presses A on stage %d (%s)", cur, open ? "pair choice" : "track row");
                    if (open) g_vote_done = 1;
                }
            }
        }
    }
    vote_send();
    vote_publish(1);
    {   /* one number for everything the panel shows (it is drawn again only when this changes) */
        uint32_t k = (uint32_t)(g_vote_left + 59) / 60;
        k = ((k * 31u + g_vote_cursor) * 31u + g_vote_mine) * 31u + g_vote_result;
        for (int i = 0; i < g_players; i++) k = k * 31u + (uint32_t)g_votes[i];
        g_vote_key = (int)(k & 0x7FFFFFFFu);
    }
}

/* overlay (menu.cpp): what to show; 0 = no vote */
int netplay_vote(int* seconds, int* cursor, int* mine, int* result, int* votes, int capacity, int* players, int* me) {
    if (!g_vote_on || !g_net) return 0;
    return 0;  /* user (2026-12-16): no overlay panel; the vote is drawn natively (gx_render.c vote_layout_frame) */
    *seconds = (g_vote_left + 59) / 60; *cursor = g_vote_cursor; *mine = g_vote_mine; *result = g_vote_result;
    for (int p = 0; p < g_players && p < capacity; p++) votes[p] = g_votes[p];
    *players = g_players; *me = g_me;
    return 1;
}
int netplay_vote_key(void) { return g_vote_on ? g_vote_key : -1; }

/* ---- host hand-over (see g_host) ---- */
static void mig_send(int p) {
    uint8_t m[8 + 4 * MAXP + MAXP * (NET_SECTION_HEAD + NET_MAX_BATCH * 8)];
    NetPeer* peer = &g_peers[p];
    int slots[MAXP], nsec = 0;
    if (g_mig == 1)
        for (int s = 0; s < g_players; s++) if (g_have[s] > peer->ack[s]) slots[nsec++] = s;
    int budget = relay_seat_of(&peer->addr) >= 0 ? RELAY_MAX_PAYLOAD : NET_SAFE_UDP;
    uint32_t max_frames = input_batch(nsec, budget);
    m[0] = 'S'; m[1] = 'R'; m[2] = M_RESYNC; m[3] = (uint8_t)g_me;
    m[4] = (uint8_t)nsec; m[5] = 0; m[6] = (uint8_t)g_host; m[7] = 0;
    for (int q = 0; q < g_players; q++) if (g_gone[q]) m[7] |= (uint8_t)(1u << q);
    for (int s = 0; s < ACK_SLOTS; s++) put32(m + 8 + s * 4, s < g_players ? g_have[s] : 0);
    size_t len = (size_t)INPUT_HEADER;
    for (int i = 0; i < nsec; i++) {
        int s = slots[i];
        uint32_t from = peer->ack[s] + 1, n = g_have[s] - peer->ack[s];
        if (n > max_frames) n = max_frames;
        m[len] = (uint8_t)s; put32(m + len + 1, from); m[len + 5] = (uint8_t)n;
        len += NET_SECTION_HEAD;
        for (uint32_t k = 0; k < n; k++, len += 8) memcpy(m + len, g_in[s][(from + k) % RING], 8);
    }
    send_peer(p, m, (int)len);
    g_mig_tx++;
}
/* the next host: the lowest seat still there. 0: nobody else is left (the caller ends the session) */
static int mig_next(const char* why) {
    int alive = 0, c = -1;
    for (int p = g_players - 1; p >= 0; p--) if (!g_gone[p]) { alive++; c = p; }
    if (alive < 2) return 0;
    uint64_t now = platform_now_ns();
    g_host = c;
    g_mig_ns = now;
    g_fwd_pending = 0;
    for (int p = 0; p < g_players; p++) {
        if (p == g_me || g_gone[p] || (c != g_me && p != c)) continue;
        struct sockaddr_in a = g_peers[p].addr;
        memset(&g_peers[p], 0, sizeof g_peers[p]);
        g_peers[p].addr = a;
        g_peers[p].last_recv_ns = now;
        for (int s = 0; s < MAXP; s++) g_peers[p].ack[s] = g_have[s];  /* nothing to send until it says what it holds */
        if (!a.sin_port) { rt_log("[net] no address for player %d: no hand-over", p + 1); return 0; }
    }
    memset(g_mig_heard, 0, sizeof g_mig_heard);
    g_mig = c == g_me ? 2 : 1;
    rt_log("[net] frame %u: the host %s; %s", g_frame, why,
           c == g_me ? "this machine takes over as host" : "waiting for the new host");
    if (c != g_me) rt_log("[net] the new host is player %d", c + 1);
    return 1;
}
static int mig_begin(const char* why) {  /* a guest: the host said goodbye or went silent */
    if (g_is_host || g_test_coordinator) return 0;
    if (g_mig == 1) {  /* the player meant to take over went silent too */
        rt_log("[net] host hand-over: the new host did not answer (%u sent, %u seen)", g_mig_tx, g_mig_any);
        g_gone[g_host] = 1;
        return mig_next("candidate stopped answering");
    }
    if (g_mig) return 1;
    g_gone[g_host] = 1;
    for (int p = 0; p < g_players; p++)
        if (p != g_me && ((g_seats_gone | g_left_seen) >> p & 1)) g_gone[p] = 1;
    return mig_next(why);
}
static void mig_finish(void) {
    uint64_t now = platform_now_ns();
    int others = 0;
    for (int p = 0; p < g_players; p++) others += p != g_me && !g_gone[p];
    if (!others) {
        g_mig = 0;
        net_end(BYE_LOST, g_frame, "host hand-over: nobody else is left", "Connection lost.");
        return;
    }
    if (g_local_upto < g_have[g_me]) g_local_upto = g_have[g_me];
    for (uint32_t f = g_have[g_me] + 1; f <= g_local_upto; f++) {  /* our own inputs nobody had confirmed yet */
        memcpy(g_in[g_me][f % RING], g_proposed[f % RING], 8);
        g_in_f[g_me][f % RING] = f;
    }
    for (int p = 0; p < g_players; p++) {
        if (p == g_me) continue;
        if (g_gone[p]) { g_gone_filled[p] = g_have[p]; continue; }
        for (int s = 0; s < g_players; s++) g_peers[p].ack[s] = g_mig_have[p][s];
        g_peers[p].last_recv_ns = now;
    }
    memset(g_late, 0, sizeof g_late);
    g_is_host = 1;
    g_mig = 0;
    g_host_tick = now;
    g_fwd_pending = 1;
    rt_log("[net] frame %u: this machine is the host now (%d other player%s); the race goes on", g_frame, others,
           others == 1 ? "" : "s");
}
static void mig_pump(void) {  /* the new host: has every remaining player said what it holds, and do we hold it too? */
    if (g_mig != 2) return;
    uint64_t now = platform_now_ns();
    for (int p = 0; p < g_players; p++) {
        if (p == g_me || g_gone[p]) continue;
        int behind = !g_mig_heard[p];
        for (int s = 0; s < g_players && !behind; s++) behind = g_have[s] < g_mig_have[p][s];
        if (!behind) continue;
        if (now - (g_mig_heard[p] ? g_peers[p].last_recv_ns : g_mig_ns) < 3000000000ull) return;
        g_gone[p] = 1;
        rt_log("[net] host hand-over: player %d did not answer; the race goes on without them (%u sent, %u taken, %u seen)",
               p + 1, g_mig_tx, g_mig_rx, g_mig_any);
    }
    mig_finish();
}
static void mig_handle(int p, const uint8_t* m, int len) {
    g_mig_any++;
    if (len < INPUT_HEADER || m[3] != p || g_is_host) return;
    uint32_t nsec = m[4];
    size_t pos = (size_t)INPUT_HEADER;
    for (uint32_t i = 0; i < nsec; i++) {
        if (pos + NET_SECTION_HEAD > (size_t)len) return;
        pos += NET_SECTION_HEAD + (size_t)m[pos + 5] * 8;
    }
    if (pos != (size_t)len) return;
    /* another player noticed first that the host is gone (each machine times a silent host by itself): it counts on
     * this machine as the new host, or it is taking over itself and waits for what we hold */
    if (!g_mig && platform_now_ns() - g_peers[g_host].last_recv_ns < 2000000000ull) return;  /* our host is fine */
    if (!g_test_coordinator && ((g_mig != 2 && m[6] == g_me) || (!g_mig && m[6] == p && p != g_host))) {
        if (!g_mig) g_gone[g_host] = 1;
        for (int q = 0; q < g_players; q++) if (q != g_me && q != p && (m[7] >> q & 1)) g_gone[q] = 1;
        if (!mig_next("is gone for the others")) return;
    }
    NetPeer* peer = &g_peers[p];
    if (g_mig == 1 && p == g_host) {  /* the new host says what it holds: send it what it lacks */
        peer->last_recv_ns = platform_now_ns();
        for (int s = 0; s < g_players; s++) {
            uint32_t hv = get32(m + 8 + s * 4);
            peer->ack[s] = hv < g_have[s] ? hv : g_have[s];
        }
        return;
    }
    if (g_mig != 2) return;
    g_mig_rx++;
    peer->last_recv_ns = platform_now_ns();
    pos = (size_t)INPUT_HEADER;
    for (uint32_t i = 0; i < nsec; i++) {
        int s = m[pos];
        uint32_t f0 = get32(m + pos + 1), n = m[pos + 5];
        const uint8_t* data = m + pos + NET_SECTION_HEAD;
        pos += NET_SECTION_HEAD + n * 8;
        if (s >= g_players) continue;
        for (uint32_t k = 0; k < n; k++, data += 8) {
            uint32_t f = f0 + k;
            if (f <= g_have[s] || f - g_have[s] > INPUT_WINDOW) continue;
            memcpy(g_in[s][f % RING], data, 8);
            g_in_f[s][f % RING] = f;
        }
        while (g_in_f[s][(g_have[s] + 1) % RING] == g_have[s] + 1) g_have[s]++;
    }
    for (int s = 0; s < g_players; s++) g_mig_have[p][s] = get32(m + 8 + s * 4);
    g_mig_heard[p] = 1;
}

static void ss_handle(int p, const uint8_t* m, int len);
static void ss_hit_handle(int p, const uint8_t* m, int len);
static void ss_end_handle(int p, const uint8_t* m, int len);
static void ss_surv_handle(int p, const uint8_t* m, int len);
static void ss_bump_handle(int p, const uint8_t* m, int len);
static void net_handle(const uint8_t* m, int len, const struct sockaddr_in* from) {
    if (len < 4 || m[0] != 'S' || m[1] != 'R') return;
    int p = 0;
    while (p < g_players && (p == g_me || !g_peers[p].addr.sin_port || !same_peer(from, &g_peers[p].addr))) p++;
    if (p == g_players || g_gone[p]) return;
    if (m[2] == M_STATE) { g_peers[p].last_recv_ns = platform_now_ns(); ss_handle(p, m, len); return; }  /* from any seat, not only the host */
    if (m[2] == M_HIT || m[2] == M_HITACK) { ss_hit_handle(p, m, len); return; }
    if (m[2] == M_SSEND || m[2] == M_SSGO) { ss_end_handle(p, m, len); return; }
    if (m[2] == M_BUMP) { ss_bump_handle(p, m, len); return; }
    if (m[2] == M_SSBOOK) { ss_surv_handle(p, m, len); return; }
    if (m[2] == M_SSAT) {
        if (len >= 12 && m[3] == p) { g_ss_at[p] = (uint8_t)(m[4] + 1); g_peers[p].last_recv_ns = platform_now_ns(); }
        return;
    }
    if (!talks(p) && m[2] != M_RESYNC) return;
    NetPeer* peer = &g_peers[p];
    switch (m[2]) {
    case M_SEATS:  /* guest: where the other seats are, and who has left */
        if (!g_is_host && !g_mig && p == g_host && len >= 8 + 6 * g_players && m[3] == p) {
            g_seats_gone = m[4];
            for (int q = 0; q < g_players; q++) if (q != g_me && q != g_host && (m[4] >> q & 1)) g_gone[q] = 1;
            for (int q = 0; q < g_players; q++) {
                if (q == g_me || q == g_host) continue;
                struct sockaddr_in a;
                memset(&a, 0, sizeof a);
                a.sin_family = AF_INET;
                memcpy(&a.sin_addr.s_addr, m + 8 + q * 6, 4);
                memcpy(&a.sin_port, m + 12 + q * 6, 2);
                g_peers[q].addr = a;
            }
        }
        break;
    case M_RESYNC:
        mig_handle(p, m, len);
        break;
    case M_PING: {
        if (len != 12 || m[3] != p) return;
        uint8_t r[12];
        memcpy(r, m, 12); r[2] = M_PONG; r[3] = (uint8_t)g_me;
        send_peer(p, r, 12);
        break;
    }
    case M_VOTE:  /* host: a guest's choice */
        if (g_is_host && len >= 5 && m[3] == p && g_vote_on && !g_vote_result && m[4] <= VOTE_TRACKS) {
            if (g_votes[p] != m[4]) rt_log("[vote] player %d votes for track %d", p + 1, m[4]);
            g_votes[p] = m[4];
        }
        break;
    case M_VOTES:  /* guest: the host's tally, seconds left and the result */
        if (!g_is_host && len >= 12 && m[3] == g_host) {
            g_vote_left = m[4] * 60;
            if (m[5] && !g_vote_result) rt_log("[vote] the room chose track %d", m[5]);
            g_vote_result = m[5] <= VOTE_TRACKS ? m[5] : 0;
            for (int q = 0; q < MAXP; q++) g_votes[q] = 8 + q < len && m[8 + q] <= VOTE_TRACKS ? m[8 + q] : 0;
        }
        break;
    case M_PONG: {
        if (len != 12 || m[3] != p) return;
        uint64_t sent = 0, now = platform_now_ns();
        for (int i = 0; i < 8; i++) sent |= (uint64_t)m[4 + i] << (8 * i);
        if (sent > now || now - sent > 5000000000ull) return;
        peer->rtt_us[peer->rtt_i] = (int)((now - sent) / 1000);
        peer->rtt_i = (peer->rtt_i + 1) % 5;
        if (peer->rtt_n < 5) peer->rtt_n++;
        break;
    }
    case M_HELLO:  /* the joiner did not get our welcome yet */
        if (g_is_host && len >= 76 && m[3] == PROTO && get32(m + 72) == NET_COMPAT)
            net_send_welcome(p);
        break;
    case M_BYE:
        if (len < 12 || m[3] != p) return;
        if (m[4] == BYE_DESYNC) {
            char t[160], b[200];
            snprintf(t, sizeof t, "DESYNC at frame %u (found by the other machine): memory block %u", get32(m + 8), get32(m + 8) % NBLOCKS);
            {   uint32_t f = get32(m + 8);
                if (len >= 12 + NPAGES * 2 && m[5] == 1 && g_sum_mine_f[f % RING] == f && !g_net_ended)
                    compare_pages(f, g_pages[f % RING], m + 12, p);
            }
            snprintf(b, sizeof b, "Desync: the two games no longer match (frame %u).\nThe online session has ended.", get32(m + 8));
            if (g_native_session && !g_net_ended) sim_dump(get32(m + 8));
            net_end(BYE_DESYNC, get32(m + 8), t, b);
        } else if (m[5] == 2) {  /* the host went on without this machine */
            if (!g_is_host && p == g_host)
                net_end(BYE_LOST, g_frame, "the host went on without this machine (it fell behind or stopped answering)", "Connection lost.");
        } else if (!g_is_host && ss_racing()) {
            /* a state-sync race has its own, simpler hand-over (statesync.inc ss_host_gone): there is no shared
             * input stream to piece together, the next host only takes the old one's racers over */
            if (p == g_host && !ss_host_gone("said goodbye"))
                net_end(BYE_LEFT, g_frame, "the other player left", "The other player left the online session.");
        } else if (g_is_host ? !drop_seat(p, "left") : !mig_begin("left")) {  /* host in a state-sync race: ss_watch takes the racer over */
            net_end(BYE_LEFT, g_frame, "the other player left", "The other player left the online session.");
        }
        break;
    case M_INPUT: {
        if (len < INPUT_HEADER || m[3] != p) return;
        uint32_t nsec = m[4], ns = m[5];
        size_t pos = (size_t)INPUT_HEADER;  /* check the whole layout before using any of it */
        for (uint32_t i = 0; i < nsec; i++) {
            if (pos + NET_SECTION_HEAD > (size_t)len) return;
            pos += NET_SECTION_HEAD + (size_t)m[pos + 5] * 8;
        }
        if (pos + ns * 8 != (size_t)len) return;
        peer->last_recv_ns = platform_now_ns();
        if (g_mig == 1 && p == g_host) {  /* the new host is confirming inputs: the hand-over is done */
            g_mig = 0;
            rt_log("[net] frame %u: player %d is the host now; the race goes on", g_frame, p + 1);
        }
        for (int s = 0; s < g_players && s < MAXP; s++) {
            uint32_t ack = get32(m + 8 + s * 4);
            /* The host advertises its current input frame even when we are
             * playing back an older part of the receive window. Bound the
             * clock by the largest lag the host can still serve. */
            if (!g_is_host && s == g_host && ack > g_host_horizon &&
                ack > g_frame && ack - g_frame <= RING)
                g_host_horizon = ack;
            if (!g_is_host && s == g_me) {
                /* The host may have committed neutral beyond our last proposal.
                 * Retire the expired prefix even if its ack is ahead of us.
                 * Otherwise every resend can consist entirely of old inputs. */
                if (ack > peer->ack[s] && (ack <= g_local_upto || ack <= g_host_horizon))
                    peer->ack[s] = ack;
            } else if (ack > peer->ack[s] && ack <= have_of(s)) peer->ack[s] = ack;
        }
        pos = (size_t)INPUT_HEADER;
        for (uint32_t i = 0; i < nsec; i++) {
            int s = m[pos];
            uint32_t f0 = get32(m + pos + 1), n = m[pos + 5];
            const uint8_t* data = m + pos + NET_SECTION_HEAD;
            pos += NET_SECTION_HEAD + n * 8;
            /* a guest brings only its own player; only the host passes on the others */
            if (s >= g_players || (g_is_host ? s != p : p != g_host)) continue;
            for (uint32_t k = 0; k < n; k++, data += 8) {
                uint32_t f = f0 + k;
                /* g_have is the receive cursor, not the simulation cursor.
                 * Never overwrite a frame we still have to play. Leave later
                 * inputs unacknowledged so the host resends them in order. */
                if (f <= g_have[s] || f - g_have[s] > INPUT_WINDOW ||
                    f <= g_frame || f - g_frame > INPUT_WINDOW) continue;
                memcpy(g_in[s][f % RING], data, 8);
                g_in_f[s][f % RING] = f;
            }
            uint32_t was = g_have[s];
            while (g_in_f[s][(g_have[s] + 1) % RING] == g_have[s] + 1) g_have[s]++;
            if (g_is_host && g_have[s] > was) g_fwd_pending = 1;
        }
        const uint8_t* q = m + pos;
        for (uint32_t i = 0; i < ns; i++, q += 8) {
            uint32_t f = get32(q);
            /* A checksum is kept while this machine still has (or will have) its own for that frame: a guest that
             * draws slowly plays hundreds of frames behind the host, and with a window of half the ring its
             * checksums came too late to be compared at all (OLED guest, 2026-12-25: no checks after frame 11,000
             * of a session, the guest 900 frames behind). */
            if (!f || f + (RING - 64) < g_frame || f > g_frame + (RING - 64)) continue;
            peer->sums[f % RING] = get32(q + 4);
            peer->sum_frames[f % RING] = f;
            sum_check(p, f);
        }
        break;
    }
    default: break;
    }
}

/* receives what is there, waiting up to `ms` for the first packet */
static void net_poll(int ms) {
    g_ka_game_ns = platform_now_ns();
    for (int budget = 0; budget < 128; budget++) {
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(g_sock, &rs);
        struct timeval tv = {0, ms * 1000};
        if (select((int)g_sock + 1, &rs, NULL, NULL, &tv) <= 0) return;
        uint8_t m[1500];
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        (void)fl;
        int n = net_recvfrom(m, sizeof m, &from);
        if (n <= 0) return;
        net_handle(m, n, &from);
        ms = 0;
    }
}

/* The host commits one shared sample per seat even during loading and menus.
 * A missing racer can coast on the previous input briefly. Never carry a
 * stale menu press forward when its release might have been lost. */
/* The host runs no faster than its slowest player. Each player reports how many of the host's frames it holds; a
 * device that draws fewer than 60 pictures a second in a full race (an OLED Switch with eight racers) slips a few
 * frames further behind every second, its inputs arrive too late to be used, and after 8 s it was dropped for
 * "falling behind" (live test 2026-12-18, the OLED 100 s into the race). So when a player is further behind than
 * its own usual distance (network delay), the host sleeps a little each frame, 0.6 ms at most (58 frames a second):
 * enough for a device that is a frame or two a second short; one that needs more has to draw fewer pictures. The sleep is host time only; nothing in the game depends on it. */
static void pace_to_slowest(uint32_t f, int racing) {
    static uint32_t base[MAXP], base_f[MAXP];
    static unsigned said;
    if (!g_is_host || !racing) return;
    uint32_t worst = 0; int who = -1;
    for (int p = 0; p < g_players; p++) {
        if (p == g_me || g_gone[p]) continue;
        uint32_t ack = g_peers[p].ack[g_me], lag = f > ack ? f - ack : 0;
        if (!base_f[p] || lag < base[p] || f < base_f[p] || f - base_f[p] > 600) { base[p] = lag; base_f[p] = f; }  /* its usual distance: the least seen lately */
        uint32_t extra = lag > base[p] + 2 ? lag - base[p] - 2 : 0;
        if (extra > worst) { worst = extra; who = p; }
    }
    static uint64_t last_ns;
    uint64_t now = platform_now_ns();
    if (!worst) { last_ns = now; return; }
    /* 0.6 ms at most: 58 frames a second. The first version went to 6 ms (44 fps) and the whole room played in slow
     * motion for one OLED (user, live test: not acceptable). A device that needs more must draw fewer pictures. */
    uint64_t ns = (uint64_t)worst * 150000ull;
    if (ns > 600000ull) ns = 600000ull;
    if (worst >= 6 && said++ < 6) rt_log("[net] frame %u: pacing the room for player %d (%u frames behind its usual distance)", f, who + 1, worst);
    /* this frame ends no sooner than a 60 Hz frame plus the extra after the last one: a sleep inside the frame alone
     * is swallowed by the frame limiter (first try: the host stayed at 60 and the slow player was still dropped) */
    uint64_t due = last_ns + 16666667ull + ns;
    if (last_ns && now < due && due - now < 40000000ull) platform_sleep_ns(due - now);
    last_ns = platform_now_ns();
}
static uint32_t g_filled[MAXP];  /* host: frames whose late input was filled in, per player (since the last report) */
/* Outside a race (menus, loading screens) the host WAITS for a late guest that is still answering instead of filling
 * its inputs in. A phone building its graphics for the first race, far away, ran behind the host during the stage
 * load, was filled in, and was dropped as "fell behind" once the 512-frame window ran out (~7 s with an 800 ms ping
 * and 60 frames of delay): "Connection lost" for everyone right after everyone was Ready (Discord 2026-12-19, Odin 2;
 * reproduced with two PC copies, 400 ms each way and a 9 s stall at the load). Waiting there costs nobody a race; a
 * guest that goes silent is still given up after the usual time. Set once per frame by the first confirm_inputs. */
static int g_hold_late;
static void confirm_inputs(uint32_t f, int racing, uint64_t silence_ns) {
    pace_to_slowest(f, racing);
    uint64_t now = platform_now_ns();
    for (int p = 0; p < g_players; ++p) {
        if (p == g_me || g_gone[p]) continue;
        /* Check silence outside the guest wait loop too. A peer sending only
         * keepalives eventually falls outside the recoverable resend window. */
        int silent = now > g_peers[p].last_recv_ns && now - g_peers[p].last_recv_ns > silence_ns;
        if (silent || f > g_peers[p].ack[g_me] + INPUT_WINDOW - (uint32_t)g_delay) {
            if (drop_seat(p, silent ? "stopped answering" : "fell behind")) continue;
            net_end(BYE_LOST, f, silent ? "last guest stopped answering" : "last guest fell behind", "Connection lost.");
            return;
        }
        if (g_have[p] >= f) { g_late[p] = 0; continue; }
        if (g_hold_late && now - g_peers[p].last_recv_ns < 2000000000ull) {  /* answering: wait (above) */
            static unsigned said;
            if (!g_late[p]++ && said++ < 8) rt_log("[net] frame %u: waiting for player %d (not in a race)", f, p + 1);
            continue;
        }
        uint8_t* dst = g_in[p][f % RING];
        if (++g_late[p] == 1) rt_log("[net] frame %u: late input from player %d", f, p + 1);
        g_filled[p]++;
        /* A late frame repeats the player's previous input, in the menus too: filled with a neutral controller
         * there, a held A or B came out as a burst of presses on Player Entry whenever the guest's inputs ran late
         * (user, OLED guest, 2026-12-17: "rapid fire", online only). Still neutral after a longer gap. */
        (void)racing;
        if (g_late[p] <= 12 && f > (uint32_t)g_delay + 1)
            memcpy(dst, g_in[p][(f - 1) % RING], 8);
        else pack(&k_neutral, dst);
        g_in_f[p][f % RING] = f;
        g_have[p] = f;
        while (g_in_f[p][(g_have[p] + 1) % RING] == g_have[p] + 1) g_have[p]++;
        g_fwd_pending = 1;
    }
}

static void net_frame(GcPad* pads) {
    if (g_net_ended) {  /* alone: our controller as player g_me, the other one neutral */
        if (g_native_restore) {
            /* Use the same Back action as a local player on these native menus.
             * The game owns the transitions and ignores input while loading. */
            int screen = menu_screen(NULL);
            if (screen == 0x10 || screen == SCREEN_TRACK_SELECT || screen == SCREEN_PLAYER_ENTRY) {
                if (g_frame % 24 < 2) pads[0].buttons = 0x0200u;
            }
            /* The local controller is port 0 after disconnect, even on a
             * guest. Keep it human until the game finishes its own Quit. */
            /* the automatic way back gave up (native_race_return): the player's own controller again, on port 0 */
            if (g_restore_given_up && screen < 0) input_get_pad(0, &pads[0]);
            return;
        }
        input_get_pad(0, &pads[g_me]);
        auto_spin_pad(g_me, &pads[g_me], g_frame + 1);
        /* the others' racers go on as CPU racers (2026-11-29: after the S23 closed mid-race the OLED's copy of its
         * racer only drove straight ahead with a neutral controller); local only, the session is over */
        if (menu_screen(NULL) < 0)
            for (int p = 0; p < g_ports && p < MAXP; p++) {
                uint32_t racer = p == g_me ? 0 : racer_for_port(p);
                if (racer && !ld8(racer + 0xBCu)) {
                    st8(racer + 0xBCu, 1);
                    rt_log("[net] frame %u: player %d's racer is driven by the CPU (session over)", g_frame + 1, p + 1);
                }
            }
        return;
    }
    if (g_inet) {
        relay_chat_pump();
        relay_party_return_pump();
    }
    uint32_t f = g_frame + 1;
    GcPad local;
    input_get_pad(0, &local);
    /* Drain packets accumulated during rendering before choosing a proposal
     * frame. A slow guest may have missed several host ticks since its last poll. */
    if (!g_is_host) net_poll(0);
    auto_pre = 1; auto_online_pad(&local); auto_pre = 0;  /* SR_AUTO_ONLINE (tests): its vote presses, seen by the vote only */
    vote_frame(&local);
    uint32_t target = f + (uint32_t)g_delay;
    /* A delayed guest can send for the host's current input horizon while
     * catching up. Never change a sample already sent for an earlier frame. */
    if (!g_is_host) {
        /* The test server advertises the last immutable decision, whereas
         * a player host advertises a future sample. Leave a full delay
         * after the decision even when this simulation is catching up. */
        uint32_t horizon = g_host_horizon + (g_test_coordinator ? (uint32_t)g_delay : 0);
        if (horizon > target) target = horizon;
    }
    if (target > g_local_upto) {
        auto_spin_pad(g_me, &local, target);
        local.buttons &= (uint16_t)~PAD_LOADED_MASK;
        if (gate_on() && ld8(LOAD_FLAG)) local.buttons |= (uint16_t)(((g_gate_jobs % 3u) + 1u) << 13);
        while (g_local_upto < target) {
            unsigned i = ++g_local_upto % RING;
            pack(&local, g_is_host ? g_in[g_me][i] : g_proposed[i]);
        }
    }
    net_send_input();
    static double timeout_s = -1;
    if (timeout_s < 0) timeout_s = getenv("SR_NET_TIMEOUT") ? atof(getenv("SR_NET_TIMEOUT")) : 10.0;
    uint64_t t0 = platform_now_ns();
    int waited = 0;
    if (g_is_host) {
        int racing = menu_screen(NULL) < 0 &&
                     (GAME_MODE() == GAME_TOP_MODE_RACE || GAME_MODE() == GAME_TOP_MODE_MULTIPLAYER);
        net_poll(0);
        /* Wait only within this tick's remaining budget. */
        uint64_t due = g_host_tick + 1000000000ull / 60;
        while (input_ready() < f && !g_net_ended && platform_now_ns() + 1000000ull < due)
            net_poll(1);
        /* a guest that goes quiet costs the others nothing (the host fills its inputs and it catches up inside the
         * 512-frame window when it is back), so it gets 8 seconds before it is given up (user, 2026-12-17: be more
         * forgiving with momentary connection problems; it was 4) */
        g_hold_late = !(racing && race_live() && ld32(GAME_RACE_PHASE) != GAME_RACE_FINISHED) && !getenv("SR_TEST_NOHOLD");  /* the stage load has no menu either: hold until the race itself runs */
        if (!g_net_ended) confirm_inputs(f, racing, (uint64_t)((timeout_s > 0 && timeout_s < 8.0 ? timeout_s : 8.0) * 1e9));
    }
    static uint64_t wait_total_ns, waits;
    while (f > (uint32_t)g_delay && input_ready() < f && !g_net_ended) {
        net_poll(2);
        if (g_inet) relay_direct_pump();  /* a direct link that went quiet must fall back to the server here too */
        vi_det_keepalive();  /* the game is held on purpose: no backstops */
        if (g_mig == 2) mig_pump();
        uint64_t now = platform_now_ns();  /* after the hand-over step: it stamps the players with the time */
        /* the frame a hand-over ends on: the new host did not run its confirm step above */
        if (g_is_host && now - t0 > 50000000ull && !g_net_ended) confirm_inputs(f, 0, 8000000000ull);
        if (now - g_last_send_ns > 15000000ull || (g_fwd_pending && live_guests() >= 2))
            net_send_input();  /* resend (UDP loses packets); host: pass a guest's inputs on at once */
        if (!waited && now - t0 > 1000000000ull) {
            waited = 1;
            rt_log("[net] frame %u: waiting for the other player", f);
            char wb[96];
            snprintf(wb, sizeof wb, "Waiting for %s...", peer_name());
            if (!g_native_session) overlay_set_banner(wb);
        }
        FOR_PEERS(p)
            /* a silent player is given up after 4 s, not 10, when a room goes on without them (OLED 2026-11-28: the
             * whole race froze 9.9 s when a player's game was closed without a goodbye) and in any race: a 2-player
             * room froze 10 s when the S23 was closed mid-race (2026-11-29); the other player then races on offline */
            /* (a hand-over begun in this pass stamps its players with a later time than `now`: not silence) */
            if (g_mig != 2 && !g_gone[p] && now > g_peers[p].last_recv_ns && (double)(now - g_peers[p].last_recv_ns) >
                                  (g_mig == 1 ? 3.0 :
                                   (((g_is_host && live_guests() >= 2) || menu_screen(NULL) < 0) && timeout_s > 4.0)
                                       ? (g_is_host ? 8.0 : 6.0) : timeout_s) * 1e9 &&  /* were 4 s; a silent host freezes its guests, so less there */
                (g_is_host ? !drop_seat(p, "stopped answering") : !mig_begin("stopped answering")))
                net_end(BYE_LOST, f, "connection lost: a player stopped answering",
                        "Connection lost: a player stopped answering.\nThe online session has ended.");
    }
    net_poll(0);
    if (g_is_host && !g_net_ended && g_fwd_pending) net_send_input();
    {   /* connection indicator: did this frame wait (over 3 ms) for another machine? */
        g_waited_ring[g_waited_i] = platform_now_ns() - t0 > 8000000ull;  /* over half a frame: a shorter wait costs no frame */
        g_waited_i = (g_waited_i + 1) % 120;
        if (g_waited_n < 120) g_waited_n++;
        if (!g_net_ended) ping_tick();
    }
    if (!g_is_host && !g_net_ended) {
        /* Host sends its input g_delay ticks in advance. Only accelerate
         * when we have a real backlog of already confirmed complete frames. */
        uint32_t ready = g_have[0];
        for (int p = 1; p < g_players; ++p)
            if (g_have[p] < ready) ready = g_have[p];
        unsigned ahead = ready > f ? ready - f : 0;
        unsigned buffered = g_test_coordinator ? 0u : (unsigned)g_delay;
        int catch_up = ahead > buffered + (g_catch_up ? 1u : 5u);
        g_backlog = ahead > buffered ? (int)(ahead - buffered) : 0;
        {   /* how far behind, in the log every ten seconds while it is (hardware logs: does a slow device recover?) */
            static uint32_t worst, since;
            if ((uint32_t)g_backlog > worst) worst = (uint32_t)g_backlog;
            if (f >= since + 600) {
                if (worst > 12) rt_log("[net] frame %u: up to %u frames behind the room in the last 600 (now %d)", f, worst, (int)g_backlog);
                worst = 0;
                since = f;
            }
        }
        if (catch_up != g_catch_up) {
            rt_log("[net] frame %u: catch-up %s (%u buffered)", f, catch_up ? "on" : "off", ahead);
            g_catch_up = catch_up;
        }
    }
    g_host_tick = platform_now_ns();
    if (waited && !g_net_ended) overlay_set_banner(NULL);
    if (g_left_banner_until && f >= g_left_banner_until && !g_net_ended) { overlay_set_banner(NULL); g_left_banner_until = 0; }
    if (!g_added_told && !g_net_ended && menu_screen(NULL) == SCREEN_PLAYER_ENTRY &&
        ((!g_room_added && char_slots_roster_sig()) || (!g_room_gears && char_slots_gear_sig()))) {
        /* a player who has added characters or gears, in a room that races without them: say why they are missing */
        char b[260] = "Not in this room: ";
        int said = 0;
        for (int i = 0, n = g_room_added ? 0 : char_slots_count(); i < n && i < 4; i++) {
            const char* nm = char_slots_name(17 + i);
            size_t l = strlen(b);
            snprintf(b + l, sizeof b - l, "%s%.24s", said++ ? ", " : "", nm ? nm : "");
        }
        for (int i = 0; !g_room_gears && i < 4; i++) {
            const char* nm = char_slots_gear_shared(i);
            size_t l = strlen(b);
            if (!nm) break;
            snprintf(b + l, sizeof b - l, "%s%.24s", said++ ? ", " : "", nm);
        }
        size_t l = strlen(b);
        snprintf(b + l, sizeof b - l, ".\nNot every player in it has them.");
        g_added_told = 1;
        overlay_set_banner(b);
        g_left_banner_until = f + 480;
    }
    { uint64_t w = platform_now_ns() - t0; wait_total_ns += w; tl_mark('N', f, (uint32_t)(w / 1000), 0); }
    if (++waits % 600 == 0 && !g_net_ended) {
        rt_log("[net] frame %u: waited %.2f ms per frame for remote inputs (last 600 frames); %u checksums compared, all equal",
               f, (double)wait_total_ns / 600 / 1e6, g_sums_compared);
        wait_total_ns = 0;
        if (g_is_host) {  /* a filled frame repeats that player's last input: their own presses arrived too late */
            char t[160]; int n = 0, any = 0;
            for (int p = 0; p < g_players && n < (int)sizeof t - 24; p++) {
                if (p == g_me) continue;
                n += snprintf(t + n, sizeof t - n, " p%d %u", p + 1, g_filled[p]);
                any |= g_filled[p] != 0; g_filled[p] = 0;
            }
            if (any) rt_log("[net] frame %u: late inputs filled in (last 600 frames):%s", f, t);
        }
    }
    for (int p = 0; p < g_players; p++) {
        if (g_net_ended && p != g_me) continue;
        if (f <= (uint32_t)g_delay) pads[p] = k_neutral;
        else unpack(g_in[p][f % RING], &pads[p]);
    }
}

static int net_resolve(const char* host, int port, struct sockaddr_in* out) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, NULL, &hints, &res) || !res) return 0;
    memcpy(out, res->ai_addr, sizeof *out);
    out->sin_port = htons((uint16_t)port);
    freeaddrinfo(res);
    return 1;
}

static int net_fail(const char* why) {
    overlay_chat_room(0);
    rt_log("[net] %s", why);
    char report[256];
    snprintf(report,sizeof report,"Online could not start: %.120s\nPlease report it with sonicriders.log from both machines.",why);
    if (!g_native_session) overlay_set_banner(report);
    online_loading_set(0);
    if (g_inet) inet_close();  /* exactly once, by inet.c */
    else if (g_sock != SOCK_BAD) closesocket(g_sock);
    g_sock=SOCK_BAD;
    return 0;
}

static void net_bye_at_exit(void) {  /* the game closed: the other machine need not wait for the timeout */
    if (g_net && !g_net_ended) net_end(BYE_LEFT, g_frame, "this player left (the game closed)", NULL);
    if (g_inet) { inet_close(); g_sock = SOCK_BAD; }  /* also removes the UPnP mapping */
    else if (g_sock != SOCK_BAD) closesocket(g_sock);
}

/* connects to the other machine before the game starts (main thread) */
static int net_connect(const char* spec) {
    rt_log("[net] starting networking (%s)", spec);
    if (!lan_network_init()) return net_fail("could not start networking");
    rt_log("[net] networking up");
    if (!g_native_session) online_loading_set(1);
    char host[128] = "";
    int port = 0;
    uint32_t bind_ip = INADDR_ANY;
    g_inet = !strncmp(spec, "inet:", 5);
    int from_lobby = g_inet || !strncmp(spec, "lan:", 4);
    int lobby_delay = 4;
    g_test_coordinator = 0;
    if (from_lobby) {
        long long s;
        struct sockaddr_in peers[MAXP];
        int count = lan_lobby_take_game(&s, peers, &lobby_delay);
        if (count < 2 || count > MAXP) return net_fail("the connection was not handed over by the lobby");
        g_sock = (sock_t)s;
        g_is_host = !strcmp(spec + (g_inet ? 5 : 4), "host");
        if (g_is_host) {
            g_players = count;
            for (int p = 1; p < g_players; p++) g_peers[p].addr = peers[p];
        } else {
            g_peers[0].addr = peers[0];
            port = ntohs(peers[0].sin_port);
            inet_mask(ntohl(peers[0].sin_addr.s_addr), host, sizeof host);
        }
    } else if (!strncmp(spec, "host:", 5)) {  /* host:<port>, or host:<address>:<port> to listen on one address only */
        g_is_host = 1;
        const char* c = strrchr(spec + 5, ':');
        port = atoi(c ? c + 1 : spec + 5);
        if (c) {
            char a[64];
            snprintf(a, sizeof a, "%.*s", (int)(c - spec - 5), spec + 5);
            struct in_addr ia;
            if (inet_pton(AF_INET, a, &ia) == 1) bind_ip = ntohl(ia.s_addr);
        }
    } else if (!strncmp(spec, "join:", 5)) {
        const char* c = strrchr(spec + 5, ':');
        if (c) { snprintf(host, sizeof host, "%.*s", (int)(c - spec - 5), spec + 5); port = atoi(c + 1); }
    }
    if (!from_lobby && (port <= 0 || port > 65535 || (!g_is_host && !host[0])))
        return net_fail("SR_NET must be host:<port> or join:<address>:<port>");
    if (!from_lobby) {
    if (!g_is_host) {
        if (!net_resolve(host, port, &g_peers[0].addr)) return net_fail("cannot find the host's address");
        if ((ntohl(g_peers[0].addr.sin_addr.s_addr) >> 24) == 127) {
            bind_ip = INADDR_LOOPBACK;
            const char* test = getenv("SR_TEST_COORDINATOR");
            g_test_coordinator = test && !strcmp(test, "1");
        }
    }
    g_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_sock == SOCK_BAD) return net_fail("cannot open a network socket");
#ifdef SR_PS5
    ps5_socket_nonblocking(g_sock);  /* its reads loop until nothing is waiting */
#endif
    struct sockaddr_in me;
    memset(&me, 0, sizeof me);
    me.sin_family = AF_INET;
    me.sin_addr.s_addr = htonl(bind_ip);
    me.sin_port = htons(g_is_host ? (uint16_t)port : 0);
#ifdef _WIN32
    {   /* a packet to a port nobody listens on yet (the host not started) must not make recvfrom fail */
        BOOL off = FALSE;
        DWORD got;
        WSAIoctl(g_sock, (DWORD)_WSAIOW(IOC_VENDOR, 12) /* SIO_UDP_CONNRESET */, &off, sizeof off, NULL, 0, &got, NULL, NULL);
    }
#endif
    if (bind(g_sock, (struct sockaddr*)&me, sizeof me)) return net_fail("cannot use that network port (another program has it?)");
    rt_log("[net] socket ready on port %d", g_is_host ? port : 0);
    }
    if (g_is_host) {
        g_me = 0;
        if (!from_lobby && getenv("SR_NET_PLAYERS")) {
            g_players = atoi(getenv("SR_NET_PLAYERS"));
            if (g_players < 2 || g_players > MAXP) return net_fail("SR_NET_PLAYERS must be 2 to 8");
        }
        g_delay = getenv("SR_NET_DELAY") ? atoi(getenv("SR_NET_DELAY")) : lobby_delay;
        if (g_delay < 1) g_delay = 1;
        if (g_delay > 60) g_delay = 60;
        rt_log("[net] hosting for %d players (input delay %d frames)", g_players, g_delay);
        {
            char wb[96];
            snprintf(wb, sizeof wb, "Online: waiting for %s to join...",
                     getenv("SR_NET_PEER") ? peer_name() : "a player");
            if (!g_native_session) overlay_set_banner(wb);
        }
        uint64_t wait0 = platform_now_ns();
        int joined = 1;
        g_room_added = g_room_gears = 1;  /* until a joiner's added characters / gears differ from ours */
        g_room_full = full_stage_able(); g_room_story = 1; g_gear_order = g_room_cpu = 1;
        g_room_seed = (uint32_t)(((platform_now_ns() >> 10) * 0x9E3779B97F4A7C15ull) >> 48) | 1u;
        settings_fix_cpu_level(-1);  /* ours again, not an earlier room's */
        int cpu_level = settings_cpu_level();
        unsigned one_tap = g_settings.one_tap_grind ? 1u : 0u;  /* who plays with One-tap grind: ours, then the joiners' */
        g_added_told = 0;
        while (joined < g_players) {
            if (!g_native_session) online_present_blank();
            if (g_native_session && platform_now_ns() - wait0 > 5000000000ull)
                return net_fail("native room handshake timed out");
            if (from_lobby && platform_now_ns() - wait0 > 60000000000ull)
                return net_fail("a player's game did not answer within 60 s");
            fd_set rs; FD_ZERO(&rs); FD_SET(g_sock,&rs);
            struct timeval tv={0,50000};
            if (select((int)g_sock+1,&rs,NULL,NULL,&tv)<=0) continue;
            uint8_t m[1500];
            struct sockaddr_in from;
            socklen_t fl = sizeof from;
            (void)fl;
            int n = net_recvfrom(m, sizeof m, &from);
            if (n < 72 || m[0] != 'S' || m[1] != 'R' || m[2] != M_HELLO) continue;
            int p = 1;
            while (p < g_players && !same_peer(&from, &g_peers[p].addr)) p++;
            if (p == g_players && !from_lobby) p = joined;
            if (p == g_players || g_peers[p].hello) continue;
            char why[160] = "";
            char build[65];
            memcpy(build, m + 8, 64);
            build[64] = 0;
            if (m[3] != PROTO) snprintf(why, sizeof why, "a different online protocol version");
            else if (n < 76 || get32(m+72) != NET_COMPAT) snprintf(why,sizeof why,"a different online version (compat %u, host %u). Install the same Online Beta.",n>=76?get32(m+72):0,NET_COMPAT);
            if (why[0]) {
                char ip[64];
                inet_ntop(AF_INET, &from.sin_addr, ip, sizeof ip);
                rt_log("[net] refused a player from %s: %s", ip, why);
                uint8_t r[4 + 160] = {'S', 'R', M_REJECT, 0};
                memcpy(r + 4, why, sizeof why);
                net_sendto(r, sizeof r, &from);
                continue;
            }
            g_peers[p].addr = from;
            g_peers[p].hello = 1;
            joined++;
            if (n >= 84 && (m[80] & 1)) one_tap |= 1u << p;
            if ((n >= 80 ? get32(m + 76) : 0) != char_slots_roster_sig()) {
                if (g_room_added) rt_log("[net] this room races without the added characters: not every player has the same ones");
                g_room_added = 0;
            }
            if (n < 84 || !(m[80] & 4)) g_room_seed = 0;
            if (n < 84 || !(m[80] & 8)) g_room_full = 0;
            if (n < 84 || !(m[80] & 16)) g_room_story = 0;
            if (n < 84 || !(m[80] & 128)) g_room_cpu = 0;
            if (g_gear_order && (n < 84 || !(m[80] & 64))) {
                rt_log("[net] this room keeps the old order of the gear lists: a player's version has no other");
                g_gear_order = 0;
            }
            if (cpu_level && (n < 84 || !(m[80] & 32))) {  /* a copy without Hard and Expert */
                rt_log("[net] this room races with the original computer racers: a player's version has no others");
                cpu_level = 0;
            }
            if (n >= 88 && (m[80] & 2) && get32(m + 84) != char_slots_gear_sig()) {
                if (g_room_gears) rt_log("[net] this room races without the added gears: not every player has the same ones");
                g_room_gears = 0;
            }
            rt_log("[net] compatible builds: host %s, joiner %s (NET_COMPAT %u)",g_build_version,build,NET_COMPAT);
            {   /* The local picture shape is diagnostic only. */
                uint32_t jb = get32(m + 4);
                float jk;
                memcpy(&jk, &jb, 4);
                rt_log("[net] player %d uses screen shape %.4f at startup", p + 1, 4.0f / 3.0f * jk);
            }
        }
        /* The widest supported aspect keeps game-side visibility deterministic, including after a resize. */
        settings_fix_wide_k(8.0f / 3.0f);
        settings_fix_one_tap_grind(one_tap);
        settings_fix_cpu_level(cpu_level);
        for (int p = 1; p < g_players; p++) net_send_welcome(p);
    } else {
        rt_log("[net] joining %s:%d", host, port);
        {
            char wb[96];
            snprintf(wb, sizeof wb, "Online: joining %s...", peer_name());
            if (!g_native_session) overlay_set_banner(wb);
        }
        uint8_t hello[88] = {'S', 'R', M_HELLO, PROTO};  /* 76-79: this machine's added characters (char_slots_roster_sig);
                                                          * 84-87: its added gears (char_slots_gear_sig) */
        {   /* this machine's own screen shape (protocol 4) */
            float ok = settings_wide_k();
            uint32_t ob;
            memcpy(&ob, &ok, 4);
            put32(hello + 4, ob);
        }
        snprintf((char*)hello + 8, 64, "%s", g_build_version);
        put32(hello+72,NET_COMPAT);
        put32(hello+76,char_slots_roster_sig());
        hello[80] = (uint8_t)((g_settings.one_tap_grind ? 1 : 0) | 2 | 4 | (full_stage_able() ? 8 : 0) | 16 | 32 | 64 | 128);  /* 128: has the CPU Difficulty button on Mode Select */  /* 64: knows the gear lists' new order */  /* 32: knows Hard and Expert computer racers */  /* this player's own choice; 2: bytes 84-87 are there; 4: takes the room's seed; 8: can race on the full tracks; 16: knows a story everybody races in */
        put32(hello + 84, char_slots_gear_sig());
        uint64_t t0 = platform_now_ns(), last = 0;
        static uint8_t host_save[NATIVE_SAVE_SIZE];
        const unsigned save_pieces = (NATIVE_SAVE_SIZE + SAVE_PIECE - 1) / SAVE_PIECE;
        unsigned save_got = 0;
        int welcomed = 0;
        for (;;) {
            if (!g_native_session) online_present_blank();
            uint64_t now = platform_now_ns();
            if (now - last > 250000000ull) {
                send_peer(0, hello, sizeof hello);
                last = now;
            }
            if (g_native_session && now - t0 > 5000000000ull)
                return net_fail("native room handshake timed out");
            if (now - t0 > 60000000000ull) return net_fail("the host did not answer within 60 s");
            fd_set rs;
            FD_ZERO(&rs);
            FD_SET(g_sock, &rs);
            struct timeval tv = {0, 50000};
            if (select((int)g_sock + 1, &rs, NULL, NULL, &tv) <= 0) continue;
            uint8_t m[1500];
            struct sockaddr_in from;
            socklen_t fl = sizeof from;
            (void)fl;
            int n = net_recvfrom(m, sizeof m, &from);
            if (!same_peer(&from, &g_peers[0].addr)) continue;
            if (n < 4 || m[0] != 'S' || m[1] != 'R') continue;
            if (m[2] == M_REJECT) {
                char why[200];
                snprintf(why, sizeof why, "the host refused: %.*s",n>4 && n-4<160?n-4:160,n>4?(const char*)m+4:"");
                return net_fail(why);
            }
            if (m[2] == M_SAVE && g_native_session && n >= SAVE_HEADER && m[4] < save_pieces) {
                uint32_t off = m[4] * SAVE_PIECE, len = (uint32_t)(m[6] | m[7] << 8);
                uint32_t expected = NATIVE_SAVE_SIZE - off;
                if (expected > SAVE_PIECE) expected = SAVE_PIECE;
                if (len == expected && n == (int)(SAVE_HEADER + len)) {
                    memcpy(host_save + off, m + SAVE_HEADER, len);
                    save_got |= 1u << m[4];
                }
                if (welcomed && save_got == (1u << save_pieces) - 1) break;
                continue;
            }
            if (m[2] == M_WELCOME && n >= 80 && !welcomed) {  /* 80: an older host is told apart by its NET_COMPAT */
                if (get32(m+12)!=NET_COMPAT) return net_fail("a different online version. Install the same Online Beta on both devices.");
                char build[65]; memcpy(build,m+16,64); build[63]=0;
                g_room_added = m[79] & 1;
                g_room_gears = n < 84 || !(m[81] & 1);
                g_room_full = n >= 84 && (m[81] & 2) != 0;
                g_room_story = n >= 84 && (m[81] & 4) != 0;
                g_room_seed = n < 84 ? 0 : (uint32_t)m[82] | (uint32_t)m[83] << 8;
                if (!g_room_gears && char_slots_gear_sig())
                    rt_log("[net] this room races without the added gears: not every player has the same ones");
                g_added_told = 0;
                if (!g_room_added && char_slots_roster_sig())
                    rt_log("[net] this room races without the added characters: not every player has the same ones");
                rt_log("[net] compatible builds: host %s, joiner %s (NET_COMPAT %u)",build,g_build_version,NET_COMPAT);
                g_me = m[3];
                g_delay = m[4];
                g_players = m[5];
                if (g_players < 2 || g_players > MAXP || g_me >= g_players ||
                    (g_me == 0 && !g_test_coordinator) || g_delay < 1 || g_delay > 60)
                    return net_fail("the room sent invalid player or delay settings");
                uint32_t kb = get32(m + 8);
                float k;
                memcpy(&k, &kb, 4);
                if (!(k >= 1.0f && k <= 8.0f)) return net_fail("the room sent an invalid screen shape");
                settings_fix_wide_k(k);
                settings_fix_ring_cap(m[6] & 1 ? 999 : 100);  /* and ring cap */
                settings_fix_boost_hold(m[6] & 2 ? 1 : 0);    /* and Hold to boost */
                settings_fix_ring_replenish(m[6] & 4 ? 1 : 0);  /* and Ring Replenish */
                settings_fix_super_flight(m[6] & 8 ? 1 : 0);    /* and Super Sonic flight */
                settings_fix_super_classic(m[6] & 16 ? 1 : 0);  /* and Classic Super Sonic */
                settings_fix_super_opts(m[7] & 0x3F);           /* and the Chaos Emerald options */
                settings_fix_turb_button(m[7] & 64 ? 1 : 0);    /* and Turbulence with Y */
                g_gear_order = n >= 84 && (m[81] & 32) ? 1 : 0;
                g_room_cpu = n >= 84 && (m[81] & 64) ? 1 : 0;
                settings_fix_cpu_level(n >= 84 ? m[81] >> 3 & 3 : 0);  /* and how well the computer racers drive */
                settings_fix_one_tap_grind(n >= 84 ? m[80] : 0u);  /* and who has One-tap grind */
                g_ss_room = !(m[7] & 0x80);                     /* and how the races run */
                g_online_cpus = m[6] & 32 ? 1 : 0;              /* and CPU racers */
                g_online_ring_caps = m[6] & 64 ? 0 : 1;         /* and the 100-ring capsules */
                g_online_fair_caps = m[6] & 128 ? 1 : 0;        /* and their fair respawn */
                welcomed = 1;
                if (!g_native_session || save_got == (1u << save_pieces) - 1) break;
                continue;  /* seamless session: the save pieces follow (M_SAVE) */
            }
        }
        if (g_native_session) {  /* the host's save data, for this session only (native_save_keep holds ours) */
            memcpy(mem_phys(NATIVE_SAVE_ADDR & 0x3FFFFFFFu), host_save, NATIVE_SAVE_SIZE);
            rt_log("[online] racing on the host's save data; this machine's own is kept for later");
        }
        rt_log("[net] joined as player %d of %d (input delay %d frames)", g_me + 1, g_players, g_delay);
    }
    if (getenv("SR_NET_NAME") || getenv("SR_NET_PEER")) {
        const char* me = getenv("SR_NET_NAME");
        rt_log("[net] lobby names: this player \"%s\", the other \"%s\"", me ? me : "", peer_name());
    }
    g_ports = g_players;
    g_net = 1;
    if (g_is_host) g_ss_room = ss_env();  /* the room's races: state sync unless this host says classic (SR_SS=0); joiners: from the welcome */
    ss_session_reset();  /* a session that ended in the middle of a state-sync race left it switched on */
    uint64_t now = platform_now_ns();
    FOR_PEERS(p) {
        for (int s = 0; s < MAXP; s++) g_peers[p].ack[s] = (uint32_t)g_delay;
        g_peers[p].last_recv_ns = now;
    }
    g_host = 0; g_mig = 0; g_seats_gone = 0; g_lead_btn = 0;
    { void shoes_charge_reset(void); shoes_charge_reset(); }
    g_local_upto = (uint32_t)g_delay;
    g_host_tick = now;
    g_host_horizon = g_local_upto;
    g_catch_up = 0;
    memset(g_late, 0, sizeof g_late);
    memset(g_in_f, 0, sizeof g_in_f);
    for (int s = 0; s < MAXP; s++) g_have[s] = (uint32_t)g_delay;
    g_fwd_pending = 0;
    g_ka_game_ns = now;
    static int ka_started;
    if (!ka_started) {
        ka_started = 1;
        rt_atexit(net_bye_at_exit);
        rt_thread_start(ka_thread, NULL);
    }
    overlay_set_banner(NULL);
    return 1;
}

/* ------------------------------------------------------------------ the frame */
void netplay_init(void) {  /* main(), before the devices: the modes decide SR_DETCLOCK and the ports */
    const char* rec = getenv("SR_RECORD");
    const char* rep = getenv("SR_REPLAY");
    const char* net = getenv("SR_NET");
    const char* os = getenv("SR_ONLINE_SAVE");
    if (net || (os && atoi(os))) g_online_save = 1;
    const char* orl = getenv("SR_ONLINE_RULES");
    if (net || (orl && atoi(orl))) g_online_rules = 1;
    {   /* CPU racers: this machine's choice (a joiner takes the host's from WELCOME, a replay its recording's).
         * SR_ONLINE_CPUS=0|1 overrides the setting (tests). */
        const char* oc = getenv("SR_ONLINE_CPUS");
        g_online_cpus = oc ? atoi(oc) != 0 : g_settings.online_cpus != 0;
        const char* rc = getenv("SR_ONLINE_RING_CAPSULES");  /* 0|1, tests */
        g_online_ring_caps = rc ? atoi(rc) != 0 : g_settings.online_ring_capsules != 0;
        g_online_fair_caps = g_settings.fair_capsules != 0;
    }
    if (!rec && !rep && !net && !g_online_save) return;
    if (rep && net) rt_fatal("SR_REPLAY and SR_NET cannot be used together");
    ppc_detclock_force();
    g_active = 1;
    const char* n = getenv("SR_PADS");
    g_ports = n && atoi(n) > 1 ? (atoi(n) > SI_PORTS ? SI_PORTS : atoi(n)) : 1;
    if (rep && !rep_open(rep)) rt_fatal("SR_REPLAY: cannot replay %s", rep);
    rt_atexit(rec_close);
}

/* the rules this machine races a room with (tools/test_emerald_boost.py --online compares the peers' lines) */
static void log_room_rules(void) {
    rt_log("[room-rules] P%d cap=%d hold=%d replenish=%d flight=%d super-classic=%d local-auto-spin=%d emerald-opts=%02X",
           g_me+1, settings_ring_cap(), settings_boost_hold(), settings_ring_replenish(),
           settings_super_flight(), settings_super_classic(), settings_auto_spin(), settings_super_opts());
    rt_log("[room-rules] CPU racers %s, 100-ring capsules %s, turbulence with Y %s, one-tap grind racers %02X, computer racers %d, gear lists %s", g_online_cpus ? "on" : "off",
           g_online_ring_caps ? "on" : "off", settings_turb_button() ? "on" : "off", settings_one_tap_grind(), settings_cpu_level(), g_gear_order ? "new" : "old");
}

void netplay_connect(void) {  /* main(), after the memory card is loaded, before the game runs */
    const char* net = getenv("SR_NET");
    if (g_active) settings_fix_ring_cap(settings_ring_cap());  /* the ring cap too (a replay's is kept) */
    if (net) {
        settings_fix_boost_hold(settings_boost_hold());  /* the host's (joiners: replaced by WELCOME); Super Sonic only with Limit Break */
        settings_fix_turb_button(settings_turb_button());
        settings_fix_ring_replenish(settings_ring_replenish());
    } else if (g_active) {
        settings_fix_boost_hold(settings_boost_hold());
        settings_fix_turb_button(settings_turb_button());  /* a recording keeps what it is made with (a replay: its own, fixed already) */
        settings_fix_cpu_level(settings_cpu_level());
        settings_fix_one_tap_grind(settings_one_tap_grind());
    }
    if (net && (!strncmp(net, "host:", 5) || !strcmp(net, "inet:host") || !strcmp(net, "lan:host")))
    {
        settings_fix_super_flight(settings_super_flight_setting());  /* a host offers its own choice (sent in WELCOME) */
        settings_fix_super_classic(settings_super_classic_setting());
        settings_fix_super_opts(settings_super_opts_setting());
    }
    if (net && !net_connect(net)) { g_online_rules=0; g_ports=1; }
    /* A connected room or a replay already fixed the camera. For a local run use this machine's shape. */
    if (g_active && !settings_wide_k_fixed()) settings_fix_wide_k(settings_wide_k());
    if (g_net) log_room_rules();
    const char* rec = getenv("SR_RECORD");
    if (rec) rec_open(rec, g_net | g_online_save << 1);
}

int netplay_ports(void) { return g_ports; }
/* Older online recordings depend on the original zone updates during the intro.
 * The race can diverge several seconds later even after the camera switches back. */
int netplay_intro_zones(void) {
    return g_online_rules && g_ports >= 3 && !(g_rep && g_legacy_intro);
}
/* patches.txt 818109D8: the place task (fn 818105A0) stops updating places once as many racers have
 * finished as there are camera views (8021B8C8, at most 4). A 5-8 player room then froze the places of
 * everyone still racing, and a later finisher kept a stale place (8P Metal City, 2026-12-15: seat 2
 * crossed before seat 3 but ranked 8th). Wait for every player in the room instead. */
int netplay_finish_ranks(void) {
    return g_online_rules && g_ports > 4 && !(g_rep && g_legacy_ranks);
}
/* Race task state 7 compares the finish count with the number of views.
 * Entering state 8 ends timing on the following tick, even for racers still
 * driving. Only change that comparison, never the actual camera count. */
int netplay_finish_clock(void) {
    return g_online_rules && g_ports > 4 && !(g_rep && g_legacy_clock);
}
/* patches.txt 8183BF70: with four camera views the race setup marks every racer past the fourth "not a CPU"
 * (+0xBD = 0; the original never races CPUs with four players). The game keeps two finish counts: 81A16CB4 the
 * players', 81A16CB5 everybody's. With that mark CPU finishers went into the players' count, so in a room of four
 * or more with CPU racers (1) the clock stopped at the fourth finisher, players or not, and (2) the race task's
 * state 7 waits for the count to EQUAL the number of players: two finishes on one frame took it from 3 to 5 and the
 * host's race never ended (it stood on the end-of-race menu for good; device room and PC copies, 2026-12-26).
 * SR_TEST_OLDFINCOUNT=1 (comparison runs): as before. */
int netplay_cpu_racer(uint32_t racer) {
    static int old = -1;
    if (old < 0) old = getenv("SR_TEST_OLDFINCOUNT") != NULL;
    return g_online_rules && !old && (int)racer >= g_ports && !(g_rep && g_legacy_cpu_fin);
}
int netplay_online_save(void) { return g_online_save; }  /* main(): a fresh card in memory */
/* patches.txt (Player Entry's racer count): online races have only the players, no CPU racers (user, 2026-11-22).
 * The same on every machine of a session, and in a recording made with the online rules */
int netplay_no_cpus(void) { return g_online_rules; }
/* The black sheet over a racer's view while it is put back on the track (patches.txt 81871DB4): the view it covers, -1 = no sheet
 * here. In a room every machine shows one player's view, so only that racer gets one. The others' came and never went on a
 * state-sync machine (the step that takes the sheet away is the owner's), and view 4, a fifth player's number, is the game's
 * "whole screen": players 1-4 had a black picture for the rest of the race (players' pictures 2026-12-27, five copies 12-28). */
int netplay_fade_view(uint32_t racer, int view) {
    if (!netplay_in_session() || !g_native_session) return view;
    if (racer != racer_for_port(g_me)) return -1;
    return view > 3 ? 4 : view;
}
/* the online rules apply and the room races with CPU racers in the empty places */
/* a room of 5-8 seats: in a session, and in its replay (the recording keeps the seat count) */
static int big_room(void) { return g_ports > SI_PORTS && (g_net || g_rep); }
int netplay_online_cpus(void) { return g_online_rules && (g_online_cpus || big_room()); }
/* seats beyond the console's 4 ports in this session (seats.c drives their racers): a room of 5-8 always races
 * with all 8 racers, the players' and CPU racers in the empty places */
int netplay_extra_seats(void) { return big_room() ? g_ports - SI_PORTS : 0; }
/* patches.txt (capsule update): the online rules apply and the room races without the 100-ring capsules */
int netplay_no_ring_capsules(void) { return g_online_rules && !g_online_ring_caps; }
/* game_levels.c: fair 100-ring capsules for this race (a session or recording: the host's rule; else the setting) */
int netplay_fair_capsules(void) { return g_online_rules || g_rep ? g_online_fair_caps : g_settings.fair_capsules != 0; }
/* The full track in a room (patches.txt 8183E2A8). The game loads one with less scenery for three and four players, made for
 * quarter screens: a player saw half the scenery missing (2026-12-28). It costs what the same track costs alone, so a room has it
 * when every device in it can: the whole room or nobody, as the file decides what is loaded when. HELLO byte 80 bit 3, WELCOME
 * byte 81 bit 1. SR_FULL_STAGE=0 (tests): this machine says it can't. */
static int full_stage_able(void) {
    int settings_gpu_is_weak(void);
    const char* e = getenv("SR_FULL_STAGE");
    if (e && *e == '0') return 0;
#if defined(__SWITCH__)
    return 0;
#else
    return !settings_gpu_is_weak();
#endif
}
/* Story Mode in a room (story_pick.c): everybody picks a character before each story race and races, as in split screen. The game's own story has
 * one player, so before 2026-12-29 the guests watched the host's race (players asked why). Rooms of up to four, as split screen; HELLO byte 80
 * value 16 and WELCOME byte 81 value 4: a room with an older build in it keeps the old way. */
int netplay_story_together(void) { return g_native_session && g_net && !g_net_ended && g_room_story && g_players <= SI_PORTS; }
int netplay_full_stage(void) { return g_native_session && g_net && !g_net_ended && g_room_full; }
int netplay_emerald_start_50(void) { return !g_online_rules && g_recorded_emerald_start_50; }
/* three or four humans online: every peer runs the solo HUD per seat and shows only its own racer full screen */
int netplay_solo_count(uint32_t n) { return g_online_rules && (n == 3 || n == 4); }

/* Keep the three native HUD task families and their work blocks for every seat.
 * Each peer executes them in the same order, including their guest FIFO writes. */
enum { HUD_PERSONAL, HUD_LAP, HUD_GAUGE, HUD_GROUPS };
static uint32_t hud_tasks[HUD_GROUPS][MAXP];
static uint32_t hud_racer;
static uint32_t racer_for_port(int port) {
    for (unsigned i = 0; i < 8; i++) {
        uint32_t racer = GAME_PLAYERS + i * GAME_PLAYER_SIZE;
        if (ld32(racer) == GAME_PAD_BASE + GAME_PAD_SIZE * (unsigned)port) return racer;
    }
    return 0;
}
void f_800E2724(Cpu* c);
void gx_solo_hud_tag(unsigned tag);
static unsigned hud_tag_now;  /* the HUD tag in force (0 = none), so a piece's own flag can be set and taken back */
static void hud_tag(unsigned tag) { hud_tag_now = tag; gx_solo_hud_tag(tag); }

void online_hud_gauge_task(uint32_t first) {
    hud_tasks[HUD_GAUGE][0] = first;
    rt_log("[hud] frame %u: gauge task %08X (solo HUD set up)", g_frame, first);
}

static void register_hud_group(Cpu* task, int group, uint32_t callback, uint32_t priority, int work_class) {
    /* The personal HUD calls the level-up routine at 81833208. Every peer
     * must run the same tasks in the same order, even for hidden racers. */
    int seats = big_room() ? g_ports : (int)ld32(GAME_HUMAN_COUNT);
    for (int i = 1; i < MAXP; i++) hud_tasks[group][i] = 0;
    for (int i = 1; i < seats && i < MAXP; i++) {
        task->r[3] = callback;
        task->r[4] = priority;
        task->r[5] = work_class;
        f_800E2724(task);
        hud_tasks[group][i] = task->r[3];
    }
}

void online_hud_register(Cpu* c) {
    Cpu task = *c;
    hud_tasks[HUD_PERSONAL][0] = ld32(0x81A16BC4u);
    hud_tasks[HUD_LAP][0] = ld32(0x81A16BC8u);
    rt_log("[hud] frame %u: solo HUD registered, personal %08X lap %08X, %u seats", g_frame,
           hud_tasks[HUD_PERSONAL][0], hud_tasks[HUD_LAP][0], ld32(GAME_HUMAN_COUNT));
    register_hud_group(&task, HUD_PERSONAL, 0x8183172Cu, 0xEAC4, 1);
    register_hud_group(&task, HUD_LAP, 0x81826000u, 0xEAC5, 1);
    register_hud_group(&task, HUD_GAUGE, 0x818293C0u, 0xEAC6, 2);
    task.r[3] = 0x8184D524u;
    task.r[4] = 0xD73C;
    task.r[5] = 0;
    f_800E2724(&task);
}

uint32_t online_hud_begin(uint32_t base, int group) {
    if (!netplay_solo_count(ld32(GAME_HUMAN_COUNT))) return base;
    uint32_t task = ld32(0x8021C314u);
    {   /* once per task: a HUD task this machine did not register (Retry, 2026-11-29: no HUD) */
        static uint32_t unknown[8];
        int known = 0;
        for (int i = 0; i < MAXP; i++) known |= task == hud_tasks[group][i];
        if (!known && unknown[group * 2] != task) {
            unknown[group * 2] = task;
            rt_log("[hud] frame %u: group %d task %08X is not one of ours (%08X %08X %08X %08X)", g_frame, group, task,
                   hud_tasks[group][0], hud_tasks[group][1], hud_tasks[group][2], hud_tasks[group][3]);
        }
    }
    for (int port = 0; port < MAXP; port++) {
        if (!task || task != hud_tasks[group][port]) continue;
        hud_tag(port + 1);
        hud_racer = racer_for_port(port);
        if (!hud_racer) hud_racer = base;
        if (group == HUD_PERSONAL && (g_frame == 5299 || g_frame == 11999) && getenv("SR_HUDTRACE"))
            rt_log("[hudvalue] frame=%u seat=%d racer=%08X kmh=%.1f rings=%u level=%u rank=%u lapByte=%u air=%u",
                   g_frame, port + 1, hud_racer, 216.0 * ldf32(hud_racer + 0xAAC), ld32(hud_racer + 0xB98),
                   ld8(hud_racer + 0x102E) + 1, ld8(hud_racer + 0x102C) + 1, ld8(hud_racer + 0x102A),
                   ld32(hud_racer + 0x984));
        return hud_racer;
    }
    return base;
}

uint32_t online_hud_racer(uint32_t base) { return hud_racer ? hud_racer : base; }
/* The personal HUD's racer tags ("2P", "COM" over the heads) are placed with view 0's projection matrix (81A05A80)
 * and camera position (81A05D08): in the one-picture view only the machine on view 0 had them over the heads (PC
 * test 2026-12-20). The seat's own view is used instead: base + view * stride. Every machine runs
 * every seat's HUD the same way. */
/* the tag loop's "is this racer 0 (me)" tests: racer 0 and this HUD seat's own racer swapped (its own inverse) */
uint32_t online_tag_index(uint32_t index) {
    if (!hud_racer) return index;
    uint32_t me = (hud_racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    return index == 0 ? me : index == me ? 0 : index;
}
uint32_t online_hud_view(uint32_t base, uint32_t stride) {
    if (!hud_racer) return base;
    /* views follow the racer slots (the split-screen tag code 8182DAC8 steps racer + 0x1080, matrix + 0x40 and camera
     * position + 12 together); racer +0x1029 is not the view (first try: 2P's tags landed wrong) */
    unsigned view = (hud_racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
    return view < 4 ? base + view * stride : base;
}

void online_hud_init_record(uint32_t work) {
    if (hud_racer) memset(mem_phys(work + 3), 0, 3);
}

void online_result_begin(unsigned index) {
    if (index >= (big_room() ? MAXP : SI_PORTS) || !netplay_solo_count(ld32(GAME_HUMAN_COUNT))) return;
    uint32_t racer = GAME_PLAYERS + index * GAME_PLAYER_SIZE;
    uint32_t pad = ld32(racer);
    if (pad < GAME_PAD_BASE || pad >= GAME_PAD_BASE + (big_room() ? g_ports : SI_PORTS) * GAME_PAD_SIZE) return;
    hud_racer = racer;
    hud_tag(1 + (pad - GAME_PAD_BASE) / GAME_PAD_SIZE);
}

/* The speed trail samples the preceding full-frame EFB copy. Each racer keeps
 * its native opacity and gets the original solo quad with full texture coordinates. */
uint32_t online_trail_quad(uint32_t quad, uint32_t racer, unsigned views) {
    static unsigned logged;  /* the view count the game passes, once per value (3-player races: 3 or 4?) */
    if (g_online_rules && views < 8 && !(logged & (1u << views))) { logged |= 1u << views; rt_log("[gx] speed trail: %u views", views); }
    if (!netplay_solo_count(views)) return quad;  /* 3 or 4: a 3-player race passes 3 (OLED 2026-11-28: the trail kept its quarter-screen rectangle) */
    for (int port = 0; port < (big_room() ? g_ports : SI_PORTS); port++) {
        if (ld32(racer) != GAME_PAD_BASE + GAME_PAD_SIZE * (unsigned)port) continue;
        hud_racer = racer;
        hud_tag(port + 1);
        return ld32(0x819E8898u);
    }
    return quad;
}

/* scene renderer racer loops (patches.txt 818203A0 / 81820720): this pass's draws belong to the racer's seat
 * (a CPU racer's to none). Presentation only: every machine runs the same code. */
static void racer_tag(uint32_t racer, unsigned flags) {
    if (!netplay_solo_count(ld32(GAME_HUMAN_COUNT))) return;
    if (racer < GAME_PLAYERS || racer >= GAME_PLAYERS + 8 * GAME_PLAYER_SIZE) return;
    uint32_t pad = ld32(racer);
    hud_racer = racer;
    unsigned ports = big_room() ? g_ports : SI_PORTS;
    /* Low four bits are one-based ports. Reserve 15 for non-player draws. */
    hud_tag(flags | (pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + ports * GAME_PAD_SIZE
                     ? 1 + (pad - GAME_PAD_BASE) / GAME_PAD_SIZE : 15));
}
/* the scene renderer places these icons from the racer's split view: gx_render.c moves this machine's own ones
 * with its view (GX_HUD_SEAT_QUARTER) */
void online_racer_tag(uint32_t racer) { racer_tag(racer, 0x10); }
void online_overlay_begin(uint32_t racer) { racer_tag(racer, 0); }

/* The empty-air warning (task 818185F4, one per player: work +0x0B = the player's index): the red blinking tank
 * drawn over the air gauge. In the one-picture view every player's instance draws at the same spot, so each machine
 * showed the red tank whenever any player ran out of air (user, 4-player online, 2026-12-10; PC test with one seat's
 * air kept at 0: red tank on all four screens). Its draws carry that player's seat, like the trick rank's. */
void online_air_warning_begin(uint32_t work) {
    unsigned idx = ld8(work + 0x0B);
    if (idx < 8) racer_tag(GAME_PLAYERS + idx * GAME_PLAYER_SIZE, 0);
}

/* trick rank task 8181F020 (patches.txt 8181F050): tag its draws with the racer's seat (a CPU racer's: none).
 * SR_TRICKLOG=1 logs its work block on each new state (layout study). */
void online_trick_begin(uint32_t work) {
    static int trick_log = -1;
    static uint32_t last;
    if (trick_log < 0) trick_log = getenv("SR_TRICKLOG") != NULL;
    if (trick_log && ld32(work + 0x10) != last) {
        last = ld32(work + 0x10);
        rt_log("[trick] frame %u: humans %u work %08X %08X %08X %08X %08X %08X", g_frame, ld32(GAME_HUMAN_COUNT),
               ld32(work), ld32(work + 4), ld32(work + 8), ld32(work + 12), ld32(work + 16), ld32(work + 20));
    }
    if (!netplay_solo_count(ld32(GAME_HUMAN_COUNT))) return;
    unsigned idx = ld8(work + 0x0C);
    if (idx >= 8) return;
    /* its two screen spots, scale and split flags come from the human count (3P racer 2: 74,378 / 64,319, scale 50,
     * +12 = 1, +15 = 2); use a 1-player race's (PC offline 2026-11-30: 419,364 / 114,130, scale 100, flags 0) so
     * the rank sits and looks as in a solo race. Every machine writes the same values for every racer. */
    st16(work + 0x00, 0x01A3);
    st16(work + 0x02, 0x016C);
    st16(work + 0x04, 0x0072);
    st16(work + 0x06, 0x0082);
    st8(work + 0x0E, 100);
    st8(work + 0x12, 0);
    st8(work + 0x15, 0);
    racer_tag(GAME_PLAYERS + idx * GAME_PLAYER_SIZE, 0);
}

void online_hud_end(void) {
    if (hud_racer) {
        hud_tag(0);
        hud_racer = 0;
    }
}

/* The rear-view icons: the faces of the racers close behind, on the black ruler at the bottom middle of a view. The
 * racer tag code draws them in its racer loop, three sprite calls per HUD kind (solo HUD 8183377C: 81834718,
 * 818347DC, 81834938; split-screen HUDs 8182DAC8: 8182EC78, 8182ED3C, 8182EEA4; patches.txt). They come from the
 * racer tag sheet and, in a split view, are drawn inside the view's own viewport, so the one-picture online views
 * took them for head tags: in a 2-player room they floated around the middle of the screen (user, 2026-12-24), with
 * more players they were not drawn. And in a wide screen mode, online or not, one that slid past the ruler's end
 * went to the screen's edge. Their draws carry GX_HUD_REAR_ICON, and gx_render.c keeps them on the ruler
 * (ownview_frame, solo_camera_frame, wide_anchor). Presentation only: a host marker, the same on every machine,
 * in every race (offline too). SR_TEST_NOREARFIX=1 (comparison runs): no flag, as before. */
void hud_rear_icon(int on) {
    static int off = -1;
    if (off < 0) off = getenv("SR_TEST_NOREARFIX") != NULL;
    if (off) return;
    gx_solo_hud_tag(on ? hud_tag_now | 0x20u : hud_tag_now);  /* 0x20 = GX_HUD_REAR_ICON */
}
/* The racer's trick / goal animation routine (81874DE8, its only reader) looks its step up by three bytes of the racer:
 * list = ld32(819E6564 + 4 * +0x9F9), entry = ld32(list + 4 * +0x9FA) + 32 * +0x9FE. A racer driven elsewhere can hold a mix of its
 * owner's bytes and ours for a moment (packets lost on a bad line): the second byte then points past its list into the entries, and
 * a number is followed as an address (a player's crash on v0.16.5, 2026-12-28: "address" C2480000 = -50.0). Such a racer keeps
 * the last step that was one. SR_TEST_BADTRICK=<n>[,<byte>] (tests): the n-th look-up gets a byte past the list (60); -<n>: and nothing is repaired. */
void racer_trick_check(uint32_t racer) {
    static uint8_t good[8][3];
    static int test = -1, at, calls, bad = 60;
    int i = (int)((racer - GAME_PLAYERS) / GAME_PLAYER_SIZE);
    if (racer < GAME_PLAYERS || i >= 8) return;
    if (test < 0) { const char* e = getenv("SR_TEST_BADTRICK"); at = e ? atoi(e) : 0; test = at != 0; if (e && strchr(e, ',')) bad = atoi(strchr(e, ',') + 1); }
    if (test && ++calls == abs(at)) { st8(racer + 0x9FAu, (uint8_t)bad); rt_log("[trick] test: racer %d gets trick %d, past its list", i + 1, bad); }
    if (test && at < 0) return;
#define TRICK_ADDR(a) ((a) >= 0x81800000u && (a) < 0x81B00000u && !((a) & 3))
    uint32_t list = ld8(racer + 0x9F9u) < 32 ? ld32(0x819E6564u + 4u * ld8(racer + 0x9F9u)) : 0;
    uint32_t entry = TRICK_ADDR(list) ? ld32(list + 4u * ld8(racer + 0x9FAu)) : 0;
    if (TRICK_ADDR(entry)) {
        good[i][0] = ld8(racer + 0x9F9u); good[i][1] = ld8(racer + 0x9FAu); good[i][2] = ld8(racer + 0x9FEu);
        return;
    }
    static unsigned said;
    if (said++ < 20) rt_log("[trick] racer %d: step %u/%u/%u is not in the game's list; keeps %u/%u/%u", i + 1, ld8(racer + 0x9F9u), ld8(racer + 0x9FAu),
                            ld8(racer + 0x9FEu), good[i][0], good[i][1], good[i][2]);
    st8(racer + 0x9F9u, good[i][0]); st8(racer + 0x9FAu, good[i][1]); st8(racer + 0x9FEu, good[i][2]);
#undef TRICK_ADDR
}
/* The tag over a racer's head ("1P".."4P", else "COM"): the sheet has no label for players 5-8 and the game takes their racers
 * for computer ones (+0xBD). A marker tells the renderer whose it is (gx_render.c head_label); index < 0 = the draw is over.
 * Presentation only. */
void online_head_tag(int index) {
    static int on, all = -1;
    if (all < 0) all = getenv("SR_TEST_HEADLABELS") != NULL;  /* pictures of all four labels in a smaller room */
    int seat = index >= 4 && index < 8 && (all || index < netplay_extra_seats() + 4) ? index + 1 : 0;
    if (!seat && !on) return;
    on = seat;
    gx_solo_hud_tag(hud_tag_now | (unsigned)seat << 8);
}
/* an online session is under way (not ended): the host-clock backstops (sched.c alarm, vi.c retrace)
 * must not decide anything then, since the other machine's clock differs; a stall only slows the game */
int netplay_in_session(void) { return g_net && !g_net_ended; }
/* may a cheat work now? Not in a room, a recording or a replay. The fixed timing alone is no reason: with Time Attack uploads
 * on it is there for the whole session, and every cheat was off on every track (user, 2026-12-26) */
int netplay_cheats_ok(void) { return !netplay_in_session() && !g_rec && !g_rep; }
/* the player chose to leave (menu: back to the lobby): say goodbye so the others go on at once */
void netplay_leave(void) {
    if (g_net && !g_net_ended) net_end(BYE_LEFT, g_frame, "this player left the session", NULL);
}

/* gx_render.c: whose view to show full screen in a split-screen race (0-based), or -1 for the whole
 * picture. Online: this machine's player. SR_VIEW=<1-4> forces a view, 5-8 selects an extra replay seat. Presentation
 * only: the game still draws every view, so all machines keep computing the same game. */
static int forced_view(void) {
    static int forced = -2;
    if (forced == -2) forced = getenv("SR_VIEW") ? atoi(getenv("SR_VIEW")) - 1 : -1;
    return forced;
}
int netplay_view_player(void) {
    int forced = forced_view();
    if (forced >= 0 && forced < SI_PORTS) return forced;
    if (g_rep && forced >= SI_PORTS && forced < g_ports) return 0;
    if (!g_net) return -1;
    if (big_room() && g_me >= SI_PORTS) return 0;  /* seats_camera_frame targets our racer here */
    /* the game lays the split views out by racer, and racers by controller only while every seat is still there: after
     * a player left, the next race gave the S23 (seat 3) racer 2 of a 2-view split, and asking for view 3 showed both
     * views (2026-11-29). So: the view of the racer this machine's controller drives. */
    uint32_t racer = racer_for_port(g_me);
    if (racer) {
        unsigned i = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE;
        if (i < 4) return (int)i;
    }
    return g_me < SI_PORTS ? g_me : 0;
}
uint32_t netplay_local_racer(void) { return g_net ? racer_for_port(g_me) : GAME_PLAYERS; }  /* own_ach.c */
int netplay_seat(void) {
    if (g_net) return g_me;
    int forced = forced_view();
    if (g_rep && forced >= SI_PORTS && forced < g_ports) return forced;
    return netplay_view_player();
}

/* The unlock flags in the game's save data (one struct at 81AAD000, saved in SONICRIDERS_GAMEDATA_01 from
 * file offset 0x1460; NOTES.md 2026-10-30 "unlock flags"). A flag is read as "== 1" (characters, tracks)
 * or by its bit 0 (gear), so setting them again each frame is harmless, and it also covers the game
 * re-initialising its save data (the NEW GAME / create-save path on a fresh card). */
#define SAVE_DATA 0x81AAD000u
/* The extra stop shares Normal Race's underlying index. No simulated
 * cursor, save, or action-table indices change in an online run or replay. */
void menu_online_help(int selected);
static int mode_online_selected;
static unsigned press_frame, press_button, press_to_main;
static uint32_t press_work;
static unsigned press_tag(void) {
    /* Timing measured on the game's Normal Race press (PC captures, 2026-12-16): with A the rows
     * collapse (frames 1-9), the pressed plate slides left into the title tab (16-19) and the new
     * page fades in where its rows sit (34-43). With B the page's rows fade out (5-9), the tab stays,
     * and slides back right (26-29) when Mode Select comes back. */
    unsigned p = press_frame;
    if (!p) return 0;
    if (p > 33) return (43 - p) << 28 | ONLINE_OPENING;
    if (press_button & 2) {
        unsigned step = p <= 11 ? (p < 3 ? 1 : p - 2) : !press_to_main || p < 26 ? 14 : p <= 28 ? 14 - (p - 25) : 10;
        return step << 28 | ONLINE_CLOSING;
    }
    unsigned step = p < 10 ? p : p < 16 ? 10 : p <= 18 ? 11 + (p - 16) : 14;
    return step << 28;
}
static int online_choices, online_choice, online_capacity;
static int online_options, online_option;
static int* const online_rule_values[ONLINE_RULE_COUNT] = {
    &g_settings.online_cpus, &g_settings.online_ring_capsules, &g_settings.ring_cap_999,
    &g_settings.ring_replenish, &g_settings.super_classic, &g_settings.super_flight,
    &g_settings.auto_spin
};
static unsigned online_rule_tag(void) {
    unsigned tag = ONLINE_RULES | ((unsigned)lan_room_limit() << ONLINE_SEATS_SHIFT);
    for (unsigned i = 0; i < ONLINE_RULE_COUNT; ++i)
        if (*online_rule_values[i]) tag |= 1u << (ONLINE_RULE_SHIFT + i);
    return tag;
}
static void online_hint(void) {
    if (online_options && !online_capacity) {
        menu_online_help(online_option ? 10 + online_option : 10 + ONLINE_RULE_COUNT + 1);
        return;
    }
    menu_online_help(online_capacity ? 10 : online_choices ? 2 + online_choice : 1);
}
/* the title tab's word (gx_render.c choice_rows): 0 Online, 1 + a service, 15 Player Name */
static unsigned online_title(void);
static void mode_select_online(int selected) {
    if (mode_online_selected != selected) menu_online_help(selected);
    mode_online_selected = selected;
}
#include "native_lobby.inc"
/* the save data in memory is this machine's own (not a room's host's, nor about to be): own_ach.c */
int netplay_own_save(void) { return !g_net && !g_rep && !g_native_session && !live.active; }
int mode_online_row(void) { return mode_online_selected; }   /* party.c */
static unsigned online_title(void) {
    if (live.active) return online_options ? 15 : (unsigned)online_choice + 1;
    if (online_capacity && online_options) return ONLINE_OPTIONS + 1;  /* the limit, from Race Settings */
    if (online_capacity) return (unsigned)online_choice + 1;              /* the limit, from a host service */
    return 0;                                                            /* the Online page */
}
static int mode_online_enabled(uint32_t work) {
#if defined(__SWITCH2__)
    /* Switch 2: no Online row (user decision, 2026-12-18): online was never tested on its hardware. The original
     * Switch has the row again since v0.16.0 (user, 2026-12-25): with state sync a machine that cannot draw 60
     * pictures a second no longer slows the room (docs/notes/state-sync.md "On the Switch"); it still races in
     * rooms of up to four (small_console). */
    (void)work;
    return 0;
#else
    return !g_net && !g_rep && work && !ld8(work + 0x39) && menu_screen(NULL) == 0x0F;
#endif
}
void mode_online_move(uint32_t work, int down) {
    if (!mode_online_enabled(work)) { mode_select_online(0); return; }
    if (press_frame) { st8(work + 0x0D, 0); return; }
    if (online_choices) {
        /* The native handlers already performed their direction and sound.
         * Keep the underlying normal-race instruction on row zero. */
        st8(work + 0x0D, 0);
        if (live.active) {
            live.cursor = (live.cursor + (down ? 1 : live.count - 1)) % live.count;
            return;
        }
        if (online_capacity)
            online_capacity = 2 + (online_capacity - 2 + (down ? 1 : 6)) % 7;
        else if (online_options)
            online_option = (online_option + (down ? 1 : ONLINE_RULE_COUNT)) % (ONLINE_RULE_COUNT + 1);  /* Player Name, then the rules */
        else
            online_choice = (online_choice + (down ? 1 : ONLINE_CHOICES - 1)) % ONLINE_CHOICES;
        online_hint();
        return;
    }
    /* Called after the game wraps/increments, before the locked-row skip. */
    unsigned row = ld8(work + 0x0D);
    if (mode_online_selected) {
        mode_select_online(0);
        st8(work + 0x0D, down ? 1 : 0);
    } else if (row == (unsigned)down) {
        st8(work + 0x0D, 0);
        mode_select_online(1);
    }
}
static uint32_t mode_online_action(uint32_t work, uint32_t buttons) {
    if (!mode_online_selected || !mode_online_enabled(work)) return buttons;
    if (live.active) {
        if (buttons & 3) live_accept(buttons & 2);
        return 0;
    }
    if (online_choices && (buttons & 2)) {
        if (online_capacity) online_capacity = 0;
        else if (online_options) online_options = 0;
        else online_choices = 0;
        online_hint();
        rt_log("[online] back to %s", online_choices ? "Online" : "Mode Select");
        return 0;
    }
    if (buttons & 1) {
        if (!online_choices) {
            online_choices = 1;
            online_choice = ONLINE_QUICK;
            online_hint();
            rt_log("[online] opened native Online menu");
        } else if (online_choice == ONLINE_OPTIONS) {
            if (!online_options) {
                online_options = 1;
                online_option = 0;
            } else if (!online_option) {  /* Player Name, right under the Race Settings title */
                live_open();
                return 0;
            } else if (online_option <= 3 || g_settings.ring_cap_999) {
                int* value = online_rule_values[online_option - 1];
                *value = !*value;
                settings_apply();
            }
            online_hint();
            rt_log("[online] native settings row %d limit %d", online_option, lan_room_limit());
        } else {
            /* user (2026-12-17): the host does not pick a room size; a room takes players as they come, up to the
             * most a race holds, and races with whoever is in it. SR_ROOM_SEATS (tests) still sets a size. */
            int seats = getenv("SR_ROOM_SEATS") ? lan_room_limit() : small_console() ? 4 : LAN_MAX_PLAYERS;
            rt_log("[online] requesting service %d, limit %d", online_choice, seats);
            lan_set_room_limit(seats);
            online_capacity = 0;
            live_open();
        }
        return 0;
    }
    if (buttons & 2) mode_select_online(0);
    return buttons;
}
void f_80089120(Cpu* c);
uint32_t mode_online_accept(Cpu* c, uint32_t work, uint32_t buttons) {
    native_seed_addr = c->r[13] - 0x7E48u;  /* known from the first Mode Select frame on, whatever is pressed */
    { unsigned ach_menu_sound(void), id = ach_menu_sound();
      if (id) { Cpu s = *c; s.r[3] = id; f_80089120(&s); } }  /* the achievement list beside the rows (achievements.c) */
    if (!mode_online_selected || !mode_online_enabled(work)) return buttons;
    if (press_frame) return 0;
    if (!(buttons & 3) || ((buttons & 2) && !online_choices))
        return mode_online_action(work, buttons);
    /* Same confirm and return sound IDs as 8191638C and 81913D80. */
    Cpu sound = *c;
    sound.r[3] = buttons & 2 ? 0xA9000200u : 0xA9000100u;
    f_80089120(&sound);
    native_seed_addr = c->r[13] - 0x7E48u;
    /* Editing individual characters, toggles and changing ready status
     * keep the page on screen. Never defer a changing public room ID. */
    if (live.active || (online_options && online_option && online_option <= ONLINE_RULE_COUNT && (buttons & 1)))
        return mode_online_action(work, buttons);
    press_work = work;
    press_button = buttons;
    press_to_main = online_choices && !online_options && !online_capacity;
    press_frame = 1;
    return 0;
}
static void online_transition(void) {
    if (!press_frame) return;
    uint32_t work = 0;
    if (menu_screen(&work) != 0x0F || work != press_work || !mode_online_enabled(work)) {
        press_frame = 0;
        return;
    }
    if (++press_frame == 33) mode_online_action(work, press_button);
    if (press_frame >= 43) press_frame = 0;
}
/* Mode Select's rows: the game gives each its place once, as the menu opens, and closes the gap of a locked Mission
 * Mode then (81917A58). A room swaps the host's save data in under the open menu: a player with Mission Mode unlocked
 * kept its empty place between Story and Tag Mode (user picture, 2026-12-23), one with it locked got two rows on one
 * place, and the cursor, placed every frame, stood a row off. The same rule every frame; no change when nothing was
 * swapped. item +0x37: the row's number, +0x61: its place. */
void mode_row_place(uint32_t item) {
    unsigned row = ld8(item + 0x37u);
    if (row <= 7) st8(item + 0x61u, (uint8_t)(row - (row > 2 && !(ld8(0x81AAD347u) & 1))));
}
void mode_online_draw(uint32_t work, unsigned part) {
    void gx_mode_row(unsigned row);
    static int tagged;
    if (!part) {
        if (tagged) gx_mode_row(0);
        tagged = 0;
    } else if (mode_online_enabled(work)) {
        unsigned kind=part & 7;
        if (live.active) {
            gx_mode_row(press_tag() | live_publish() | online_title() << ONLINE_SEATS_SHIFT | kind);
            tagged = 1;
            return;
        }
        if (online_choices) {
            unsigned selected = online_capacity ? online_capacity - 2 : online_options ? online_option : online_choice;
            unsigned page = online_capacity ? ONLINE_LIMIT : online_options ? online_rule_tag() : 0;
            static unsigned first, last_page;
            unsigned menu = page & (ONLINE_LIMIT | ONLINE_RULES);
            if (menu != last_page) first = 0;
            last_page = menu;
            if (selected < first) first = selected;
            if (selected >= first + 5) first = selected - 4;  /* five rows under the title tab */
            if (!(page & ONLINE_RULES)) page |= online_title() << ONLINE_SEATS_SHIFT;
            gx_mode_row(press_tag() | ONLINE_PAGE | page | (first << 8) | (selected << 4) | kind);
            tagged = 1;
            return;
        }
        if (kind==4 && !mode_online_selected && !ld8(work+0x0D)) return;
        if (kind==1 && mode_online_selected) kind=2;
        gx_mode_row(press_tag() | kind | ((ld8(0x81AAD347u)&1) ? 8 : 0) | (part & ~15u));
        tagged = 1;
    }
}

#define SCREEN_MAIN_MENU 0x0F  /* Normal Race, Story, Tag, Survival, ... (0x0E is the step between it and the title) */
static void online_unlock(void) {
    uint8_t* s = mem_phys(SAVE_DATA & 0x3FFFFFFF);
    s[0x002] = 1;                       /* a course gated separately in the mode menus */
    memset(s + 0x004, 1, 16);           /* the 16 tracks (8 track slots x 2 courses) */
    memset(s + 0x3A0, 1, 17);           /* the characters 0-16 */
    static const uint8_t gear[][2] = {{1, 24}, {40, 49}, {70, 75}};  /* the gear table's flag indices */
    for (unsigned r = 0; r < sizeof gear / sizeof gear[0]; r++)
        for (unsigned i = gear[r][0]; i <= gear[r][1]; i++) s[0x348 + i] |= 1;
}

/* Mode Select has finished the game's own scene transition. It is now safe
 * to return the real card and stop exposing the old room's logical seats. */
static void native_finish_return(void) {
    void di_set_immediate(int on);
    if (relay_active()) relay_end();
    while (atomic_flag_test_and_set(&g_ka_lock)) {}
    g_net = 0;
    if (g_inet) inet_close();
    else if (g_sock != SOCK_BAD) closesocket(g_sock);
    g_sock = SOCK_BAD;
    memset(g_ka, 0, sizeof g_ka);
    atomic_flag_clear(&g_ka_lock);

    native_save_restore();
    settings_release_online_rules();
    di_set_immediate(0);
    /* Audio stays on the game thread: game time (ppc_detclock_force at the session start) stays on after the session,
     * and the mixing worker next to frame-locked game time made only ~2/3 of the sound (gaps every second, nearly
     * silent: Discord 2026-12-19 "my game becomes silent" after a room broke up; reproduced with two PC copies, the
     * host gone at frame 1700). A game started with game time on mixes on the game thread too (dsp.c dsp_init). */
    { int ppc_detclock(void); void dsp_ax_sync(int on); if (!ppc_detclock()) dsp_ax_sync(0); }
    g_native_session = g_native_restore = g_inet = 0;
    g_online_rules = g_online_save = g_online_defaults_seeded = g_active = 0;
    g_ports = 1;
    g_me = g_reached_tracks = g_vote_on = g_vote_prev = 0;
    g_left_seen = g_left_banner_until = g_sent_upto = 0;
    g_frame = g_sum_upto = g_sums_compared = 0;
    g_last_send_ns = g_ping_last_ns = g_vote_sent_ns = 0;
    g_waited_n = g_waited_i = g_level_shown = g_level_next = g_level_streak = 0;
    g_conn_rtt = -1;
    g_conn_level = g_conn_bars = g_conn_delay = 0;
    memset(g_gone, 0, sizeof g_gone);
    memset(g_gone_filled, 0, sizeof g_gone_filled);
    memset(g_sum_mine_f, 0, sizeof g_sum_mine_f);
    vote_reset();
    vote_publish(0);
    g_net_ended = 0;
    live_connection_lost();
}

/* The preview loader initializes an identity table in each racer record
 * (81845D4C). Music streaming can delay a preview by a few frames on one
 * peer. Seed the same tables once on entry so subsequent asynchronous
 * initialization is idempotent. All table bytes remain in seats_sim_hash. */
static void native_preview_tables(void) {
    static int in_entry;
    int entering = g_native_session && menu_screen(NULL) == SCREEN_PLAYER_ENTRY;
    if (entering && !in_entry) {
        for (unsigned slot = 0; slot < MAXP; ++slot) {
            uint32_t table = GAME_PLAYERS + slot * GAME_PLAYER_SIZE + 0x0Cu;
            for (unsigned index = 0; index < 87; ++index)
                st16(table + index * 2, index);
        }
    }
    in_entry = entering;
}

/* hle_frame_end, at its start (where SR_RAMHASH looks): the next frame's state checksum */
void netplay_frame_start(void) {
    online_transition();
    live_poll();
    auto_online_tick();
    if (g_native_restore) {
        uint32_t work = 0;
        int exi_offline_card(void);
        if (menu_screen(&work) == SCREEN_MAIN_MENU && work && !ld8(work + 0x39) && exi_offline_card())
            native_finish_return();
    }
    native_preview_tables();
    if (!g_active) return;
    if (g_online_save) {
        online_unlock();  /* before the checksum: the same on every machine */
        if (g_online_announcer_off && !g_online_defaults_seeded && menu_screen(NULL) == SCREEN_MAIN_MENU) {
            /* Rule Settings stores Announce in bit 0. Wait for the fresh save to be
             * initialized, then set the default once so the host can still change it. */
            uint8_t* rules = mem_phys((SAVE_DATA + 0x6CEu) & 0x3FFFFFFFu);
            *rules &= (uint8_t)~1u;
            g_online_defaults_seeded = 1;
        }
    }
    {   /* SR_NET_TEST_DESYNC=<frame> (testing the desync check): change one byte of this machine's game
         * memory then, in the DOL's code (only the recompiled copy runs, so the game is unaffected) */
        static int at = -1;
        if (at < 0) at = getenv("SR_NET_TEST_DESYNC") ? atoi(getenv("SR_NET_TEST_DESYNC")) : 0;
        if (at && g_frame + 1 == (uint32_t)at) {
            mem_phys(0x10000)[0] ^= 0x5A;
            rt_log("[net] SR_NET_TEST_DESYNC: changed a byte of game memory at frame %u", g_frame + 1);
        }
    }
    {   /* rooms with seats 5-8: the simulation checksum (seats.c), since their devices' pictures differ by design */
        uint32_t seats_sim_hash(void);
        /* Native peers have different offline menu histories. Include the
         * current screen as well as the racers in the simulation hash. */
        g_sum_next = g_native_session ? (seats_sim_hash() ^ (uint32_t)menu_screen(NULL)) :
                     big_room() ? seats_sim_hash() : ram_block_hash((g_frame + 1) % NBLOCKS);
    }
    if (g_net) page_hashes((g_frame + 1) % NBLOCKS, g_page_next);
    if (g_net && g_native_session) sim_keep(g_frame + 1);
    {   /* SR_TEST_DUMPAT=<frame> (tests): write the recorder's file at that session frame without a desync */
        static int at = -1;
        if (at < 0) { const char* e = getenv("SR_TEST_DUMPAT"); at = e ? atoi(e) : 0; }
        if (at && g_net && g_native_session && (int)g_frame == at) sim_dump(g_frame - 2);
    }
    ram_hash_keep_clear();
}

/* Online rules (user, 2026-11-14: "similar rules to Mario Kart"), applied to the controllers of the next frame on
 * every machine alike: they read only game memory, which is the same everywhere at this point, so the games stay
 * identical (and a recording made with them replays with them, header flag 8).
 *  - In the menus only player 1 (the host) is heard, except at Player Entry (character select), where every player
 *    picks their own character and board; there a player who has not joined (state 0) cannot press B, which would
 *    take everyone back to Track Select (un-picking a character or board with B still works), and only player 1's
 *    START starts the race.
 *  - No pause in a race: START is ignored from the race start until the race is finished.
 * The menu screen: the menu task (update function 819130B8) in the game's task list (head pointer at 8021C30C,
 * linked through +0x08); its state byte +0x14 is the screen (0x0D save/title, 0x10 Normal Race, 0x16 Track Select,
 * 0x18 Player Entry), its work (+0x10) holds each player's Player Entry state at +0xB8 + player (0 not joined,
 * 1 character, 2 board, 4 done, 5 everyone ready). Found 2026-11-14 from RAM dumps of the 2P route
 * (docs/notes/game-addresses.md). */
#define MENU_TASK_FN 0x819130B8u
#define TASK_LIST_HEAD 0x8021C30Cu
static uint32_t find_game_task(uint32_t function) {
    uint32_t head = ld32(TASK_LIST_HEAD);
    if (head < 0x80000000u || head >= 0x81C00000u) return 0;
    uint32_t n = ld32(head + 8);
    for (int i = 0; i < 2048 && n != head && n >= 0x80000000u && n < 0x81C00000u; i++, n = ld32(n + 8)) {
        if (ld32(n) == function) return n;
    }
    return 0;
}
static int menu_screen(uint32_t* work) {
    uint32_t task = find_game_task(MENU_TASK_FN);
    if (!task) return -1;
    if (work) *work = ld32(task + 0x10);
    return ld8(task + 0x14);
}
/* 1 = a race of this session is on: its stage is loaded and the racers have been put on the start line (the intro,
 * the countdown, the race, the results), until a menu is back. Read from game memory, the same on every machine for
 * a lockstep frame. The sign: no menu, a racing mode, and the first racer's state (+0x1034) is 1, "on the start
 * line", three frames running; every racer gets it in the same step once the stage is loaded, and the menus and the
 * load before it never show it (0 while loading).
 * Before 2026-12-25 the sign was GAME_RACE_PHASE == 0xE, three frames later on the tracks that set it. Half the
 * tracks do not (a room through all of them: tracks 3 and 11 show 0xD, 5 and 13 0x16, 8 and 16 3, and 7 and 15
 * keep 0x10), so races there never switched to state sync and ran as lockstep with every seat held (testers). */
#define GAME_KIND_ADDR 0x81A16CA0u  /* what is being played: 100 Story Mode, 700 a free race, ... (own_ach.c GAME_KIND) */
/* 1 = the room is in Story Mode. Its races stay lockstep (a story goes from a race into scenes and the next race with
 * no menu in between for state sync to hand back to: a two-copy room on state sync started its first race again
 * after the finish, 2026-12-25; on lockstep the same room went through two story races, 8,399 checksums equal). */
int story_step_is_race(void);  /* story_pick.c */
static int story_room(void) { return ld32(GAME_KIND_ADDR) == 100u || (g_room_story && find_game_task(0x8193B84Cu) != 0); }  /* the story manager: a movie is kind 2000 */
/* 1 = what the room plays is a plain race (Free Race, 700), the one kind state sync was built and tested for. The
 * Since 2026-12-25 (maintainer: "old way needs to be obsolete wherever possible") also the World Grand Prix (800),
 * Story Mode (100) and Tag Mode (300), each with what it needed (statesync.inc: the next race with no menu between,
 * lockstep between a story's races, one owner for a pair's air), and Survival (400 the Race Stage, 500 the Battle
 * Stage: the mode's book of Emerald holder, counts and hit points is the host's, ss_surv). Story Mode (100) races
 * in lockstep again (2026-12-26): on state sync a WON story race carried on (five tracks), but after a LOST one each
 * machine went through the way back to the story's menu at its own pace and they met in different places (menu screen
 * 02 on one, none yet on the other; REL data pages differing): "the games no longer matched". SR_SS_KINDS=all still
 * switches it, for the work on that. */
static int ss_kind(void) {
    static int all = -1;  /* SR_SS_KINDS=all (tests): every kind, also the ones not yet made to work */
    if (all < 0) { const char* e = getenv("SR_SS_KINDS"); all = e && !strcmp(e, "all"); }
    const uint32_t k = ld32(GAME_KIND_ADDR);
    return all || k == 700u || k == 800u || k == 300u || k == 400u || k == 500u;
}
/* 1 = a kind whose races follow each other with no menu between (the Grand Prix, a story): statesync.inc begins
 * again at each start line instead of meeting in the menus */
static int ss_chain_kind(void) { const uint32_t k = ld32(GAME_KIND_ADDR); return k == 800u || k == 100u; }
/* 1 = between two of its races the room goes back to lockstep (a story: its scenes are skipped by the host for
 * everybody at the same frame, which only shared inputs give; nobody steers there, so the delay costs nothing) */
static int ss_story_kind(void) { return ld32(GAME_KIND_ADDR) == 100u; }
static int g_race_live_reset;  /* statesync.inc: a race handed back to lockstep with no menu (a story): not live until the next start line */
static int race_live(void) {
    static uint32_t at = ~0u;
    static int run, live;
    if (g_race_live_reset) { g_race_live_reset = 0; run = live = 0; at = g_frame; return 0; }
    if (at == g_frame) return live;
    at = g_frame;
    const uint32_t mode = GAME_MODE();
    if (menu_screen(NULL) >= 0 || (mode != GAME_TOP_MODE_RACE && mode != GAME_TOP_MODE_MULTIPLAYER)) { run = 0; live = 0; }
    else if (!live) {
        run = ld8(GAME_PLAYERS + 0x1034u) == 1 ? run + 1 : 0;
        if (run >= 3) live = 1;
    }
    return live;
}

/* After lockstep ends, each client reaches the countdown and pause menu
 * independently. Drive the native flow on port 0, leaving task ownership,
 * save handling and scene teardown to the game. */
static unsigned g_restore_ticks;  /* frames this machine has been on the way back to the menu */
static void native_race_return(GcPad* pad) {
    static int previous;
    static unsigned ticks;
    enum { WAIT_FOR_PAUSE = -1, INACTIVE = -2, RESULTS = -3, END_MENU = -4, NOTICE = -5, PAUSE_MENU = 4, CONFIRM = 5 };
    if (!g_native_restore || menu_screen(NULL) >= 0) {
        previous = INACTIVE;
        if (!g_native_restore) g_restore_ticks = 0;
        g_restore_given_up = 0;
        return;
    }
    g_restore_ticks++;
    /* Any point of a race, not only racing with phase 0xE: a player's own race runs in phase 0x16, and the session
     * can end on the results or the end-of-race menu (live test 2026-12-18: the host's session ended in phase 0x16
     * and the black "Returning to main menu" screen stayed for good, the race running behind it). */
    uint32_t pause = find_game_task(0x8193637Cu), race = find_game_task(0x81838714u), menu = find_game_task(0x8192CF9Cu);
    /* "Game Data saved successfully. Press the A Button to continue" (the card task in state 0x15) is none of the three:
     * a player who left during a Grand Prix's results stood there for good, on both machines (maintainer, 2026-12-28) */
    const uint32_t card = find_game_task(0x8196C8D4u);
    int state = card && ld8(card + 0x14) == 0x15 ? NOTICE : menu ? END_MENU : pause ? ld8(pause + 0x14) : race && ld8(race + 0x14) == 9 ? RESULTS : WAIT_FOR_PAUSE;
    int phase_e = ld32(GAME_RACE_PHASE) == 0xEu;  /* the case the walk was written and tested for */
    if (state != previous) {
        previous = state;
        ticks = 0;
    }
    ++ticks;
    if (state == END_MENU) {  /* opens on Restart: down, down, A = Back to Menu (as native_end_menu) */
        static unsigned open_ticks;
        if (ld8(menu + 0x14) != 4) open_ticks = 0;
        else {
            unsigned k = open_ticks++ % 120;
            pad->buttons = ((k >= 12 && k < 15) || (k >= 36 && k < 39)) ? 0x0004u : (k >= 62 && k < 65) ? 0x0100u : 0;
        }
    } else if (state == RESULTS || state == NOTICE) {
        if (ticks % 30 == 4) pad->buttons = 0x0100u;
    } else if (state == WAIT_FOR_PAUSE) {
        /* The game ignores Start during the countdown. Two tries only: in an eight-seat race the pause that opens
         * is not the task this walk knows, and Start every half second paused and unpaused the game for good behind
         * the black screen (user, live test 2026-12-18). Then the player is left in control: the screen clears and
         * the banner says how to leave. */
        if (phase_e ? ticks % 30 == 4 : (ticks == 20 || ticks == 140)) pad->buttons = 0x1000u;
        if (!phase_e && ticks == 260 && g_restore_ticks < 1500) {
            g_restore_ticks = 1500;
            g_restore_given_up = 1;
            overlay_set_banner("The online session has ended. Press START and choose Quit to leave this race.");
            rt_log("[net] the automatic way back to the menu did not find the pause menu; the player is in control");
        }
    } else if (state == PAUSE_MENU || state == CONFIRM) {
        /* Pause starts on Cancel. Up selects Quit, then Yes in the dialog.
         * The dialog animates in more slowly than the pause list. */
        unsigned move = state == PAUSE_MENU ? 35 : 90;
        if (ticks >= move && ticks < move + 7) pad->buttons = 0x0008u;
        if (ticks == move + 40) pad->buttons = 0x0100u;
    }
}
/* A session races on an empty temporary memory card (the same on every machine). After a race the game's save step
 * finds no save file there and stops on "The game cannot find the Memory Card ... Continue without saving / Retry",
 * cursor on Retry (found 2026-12-18 with the first online races that ran to the end by themselves). Every machine
 * answers it the same frame for player 1: up (Continue without saving), then A. Task 8196C8D4 in state 0x10 with no
 * menu task is that prompt (task list read on the stuck screen). */
static void native_card_prompt(GcPad* pad) {
    static unsigned ticks;
    uint32_t t = g_net && g_native_session && menu_screen(NULL) < 0 ? find_game_task(0x8196C8D4u) : 0;
    if (!t || ld8(t + 0x14) != 0x10) { ticks = 0; return; }
    ticks++;  /* no answer is injected: the session card now holds a save file, so this should not come up (log only) */
    (void)pad;
    if (ticks == 1) rt_log("[net] frame %u: the save prompt of the session's empty memory card; still shown", g_frame);
}
/* SR_TEST_NOLEADFIX=1 (comparison runs): the behaviour before 2026-12-22, when the seat that answers for a player 1
 * who left was silenced like every other finished player and the save notice was not covered. */
static int end_lead_fix(void) {
    static int on = -1;
    if (on < 0) on = getenv("SR_TEST_NOLEADFIX") == NULL;
    return on;
}
/* the seat that answers the end-of-race screens: player 1, or the lowest seat still here once player 1 has left */
static int end_lead(void) {
    if (!(g_left_seen & 1u)) return 0;
    for (int p = 1; p < g_players; p++) if (!(g_left_seen & (1u << p))) return p;
    return -1;
}
/* The end of a race in a session. The results list is the race task (81838714) in state 9; the menu after it
 * (Restart / Replay / Back to Menu) is task 8192CF9C, open in state 4, cursor at task + 0x37 (0 / 1 / 2; found
 * 2026-12-18 by logging the tasks that appear after the results while the cursor moved).
 * - Only Back to Menu exists online (user, 2026-12-18: Replay was broken, Restart makes no sense in a room): the
 *   game chooses it by itself as soon as the menu is open.
 * - Both screens listen to player 1. When that player has left, the lowest seat still here answers them (A goes to
 *   every controller). g_left_seen comes from the input stream, so every machine picks the same seat.
 * All of it is game state written the same frame on every machine. */
static void native_match_end(GcPad* pads);
/* this race has shown its results: what follows until the menus, or until the next race of a Grand Prix stands on its
 * start line (statesync.inc ss_begin clears it), is the way out. Until 2026-12-28 only the menus ended it: from a Grand
 * Prix's second race on, player 1's controller stayed cut down to A for the whole race (maintainer: "I can only jump"). */
static int g_past_results;
static int save_notice_up(void) {  /* "Game Data saved successfully. Press the A Button to continue" */
    const uint32_t card = find_game_task(0x8196C8D4u);
    return card && ld8(card + 0x14) == 0x15;
}
static void native_end_menu(GcPad* pads) {
    uint32_t mode = GAME_MODE();
    if (!g_net || !g_native_session || menu_screen(NULL) >= 0 ||
        (mode != GAME_TOP_MODE_RACE && mode != GAME_TOP_MODE_MULTIPLAYER)) { g_past_results = 0; return; }
    uint32_t race = find_game_task(0x81838714u), menu = find_game_task(0x8192CF9Cu);
    int results = race && ld8(race + 0x14) == 9;
    static unsigned open_ticks;
    if (!menu || ld8(menu + 0x14) != 4) open_ticks = 0;
    if (results || menu) g_past_results = 1;
    /* After the menu's choice the game saves and shows "Game Data saved successfully. Press the A Button to
     * continue" (the card task 8196C8D4 in state 0x15), which also listens to player 1 only and is neither of the
     * two tasks above. With player 1 gone the room sat there for good (found 2026-12-22: a room of three whose
     * player 1 left in the middle of the race; picture of the screen, then a pair of runs with and without
     * SR_TEST_NOLEADFIX). The answering seat's A goes to the vacated seats until the menus are back. */
    if (!results && !menu && !(g_past_results && end_lead_fix())) return;
    int lead = end_lead();
    /* A state-sync race: every machine goes through these screens by itself and meets the others in the menus
     * (statesync.inc ss_hold), so its own player answers them. Waiting for another machine's A did not hold up:
     * that machine can be through its own screens already and say nothing more (8 seats, 2026-12-22: the others
     * sat on the results and the save notice until they took the quiet host for gone). */
    int own = ss_racing() && end_lead_fix();
    if (own) lead = g_me;
    if (lead < 0) return;
    uint16_t a = pads[lead].buttons & 0x0100u;
    if (menu) {
        /* The menu opens on Restart. From the frame it is open (state 4): down, down, A, on every controller (with
         * player 1 gone it takes its cursor from another one). Nothing a player presses reaches it. Presses timed
         * from anything else (blind, or from GAME_MENU_FLAG, which is the save step after the choice) chose Restart
         * or Replay about 2 times in 5; task + 0x37 is not the cursor (it counts by itself). */
        uint16_t b = 0;
        if (ld8(menu + 0x14) == 4) {
            /* The cursor is menu + 0x16 (0 Restart, 1 Replay, 2 Back to Menu) and menu + 0x17 counts up once A is
             * taken (logged frame by frame, 2026-12-26). The presses follow the cursor: down until it stands on the
             * row, then A. Presses timed from the menu's opening (4 / 10 / 16 frames) mostly landed, but a host in a
             * room of four had one dropped: A fell on Replay, the menu came back, and so on for good while the
             * other machines raced on (PC + phone + Switch + Mac, then twice in four PC copies; 15 runs clean). */
            /* a Grand Prix goes on: the first row is its next race. A story too: Continue stands above Restart / Replay / Back to Menu
             * there, so "down, down, A" chose Replay for the whole room after every won race (user, 2026-12-29: "s23 is showing a replay") */
            const int go_on = ld32(GAME_KIND_ADDR) == 800u || ld32(GAME_KIND_ADDR) == 100u;
            const unsigned row = go_on ? 0u : 2u, cur = ld8(menu + 0x16), taken = ld8(menu + 0x17);
            unsigned k = open_ticks++;
            {   /* The menu has come back twice: the choice was taken and the race still did not end (the host of a
                 * room of four, about 3 runs in 30, cause not found, 2026-12-26). One record of what stands there. */
                static unsigned opens; static uint32_t last;
                if (k == 0) {
                    opens = g_frame - last > 600u ? 1 : opens + 1; last = g_frame;
                    if (opens == 3) {
                        rt_log("[endmenu] frame %u: the menu is open for the third time; race task %08X state %u, match word %u, phase %08X, humans %u, racers %u",
                               g_frame, race, race ? ld8(race + 0x14) : 0, ld32(0x81A16CC0u), ld32(GAME_RACE_PHASE), ld32(GAME_HUMAN_COUNT), ld32(0x8021B8C0u));
                        for (uint32_t r = 0; r < 8; r++) {
                            const uint32_t q = GAME_PLAYERS + r * GAME_PLAYER_SIZE;
                            rt_log("[endmenu]  racer %u: cpu %u state %u place %u laps %u/%u, +0x1028 %02X %02X, flags %08X", r + 1, ld8(q + 0xBC), ld8(q + 0x1034),
                                   ld8(q + 0x102C), ld8(q + 0x102A), ld8(q + 0x102B), ld8(q + 0x1028), ld8(q + 0x1029), ld32(q + 0xA28));
                        }
                    }
                }
            }
            if (k >= 4 && !taken && k % 6u < 3u) b = cur < row ? 0x0004u : cur > row ? 0x0008u : 0x0100u;
            if (open_ticks == 1) rt_log("[net] frame %u: the end-of-race menu is open; choosing %s for the room", g_frame, go_on ? "the first row (it goes on)" : "Back to Menu");
        }
        for (int p = 0; p < MAXP; p++) { pads[p] = k_neutral; pads[p].buttons = b; }
        (void)a;
    } else if (own) {
        /* the save notice ("Press the A Button to continue") must not hold the room up for a player who has put
         * the controller down: after a second it is answered for them (five until 2026-12-28) */
        static unsigned notice_ticks, list_ticks;
        notice_ticks = save_notice_up() ? notice_ticks + 1 : 0;
        if (notice_ticks > 60 && notice_ticks % 30 < 3) a = 0x0100u;
        /* a Grand Prix: the results lists go on by themselves too, six seconds after the last player finished. The room
         * waits on the next start line for whoever has not pressed A yet (maintainer with a PS5, 2026-12-28) */
        int all_in = results && ld32(GAME_KIND_ADDR) == 800u;
        for (int p = 0; p < g_players && all_in; p++) {
            const uint32_t q = g_gone[p] ? 0 : racer_for_port(p);
            if (q && !ld8(q + 0xBCu)) all_in = 0;
        }
        list_ticks = all_in ? list_ticks + 1 : 0;
        if (list_ticks > 360 && list_ticks % 60 < 3) a = 0x0100u;
        pads[0] = k_neutral; pads[0].buttons = a;  /* both screens listen to player 1's controller */
    } else if (lead) {
        for (int p = 0; p < MAXP; p++) if (g_left_seen & (1u << p)) { pads[p] = k_neutral; pads[p].buttons = a; }
    }
}
/* Tag Mode and Survival: once a match is decided, what follows belongs to the host on every machine. There is no
 * menu: the save notice comes up and its A starts the next match (pictures, 2026-12-25). In a state-sync race every
 * machine runs that by itself, so one player's A restarted their game while another's stood still or left: the
 * testers' rooms broke "on Restart" and "on Return to Main Menu". Now the host's controller alone answers it, on the
 * host's machine; the others take no presses there and answer the notice by themselves the moment the host says
 * it stands on the next match's start line (its M_SSAT with the next race number), so the room restarts together
 * there (statesync.inc ss_step). */
static void native_match_end(GcPad* pads) {
    static unsigned ticks;
    const uint32_t kind = ld32(GAME_KIND_ADDR);
    if (!g_net || !g_native_session || !ss_racing() || menu_screen(NULL) >= 0 || (kind != 300u && kind != 400u && kind != 500u) ||
        !ld32(0x81A16CC0u)) { ticks = 0; return; }
    if (!ticks++) rt_log("[net] frame %u: the match is decided; what follows is the host's to answer", g_frame);
    GcPad own = g_me >= 0 && g_me < MAXP ? pads[g_me] : k_neutral;
    own.buttons &= (uint16_t)~0x1000u;
    for (int p = 0; p < MAXP; p++) pads[p] = k_neutral;
    if (g_is_host) pads[0] = own;
    else if (g_host >= 0 && g_host < MAXP && g_ss_at[g_host] == (uint8_t)(ss_race_id() + 2)) {
        static unsigned told;
        if (!told++ || ticks == 1) rt_log("[net] frame %u: the host stands on the next match's start line: following", g_frame);
        if (ticks % 30u < 3u) pads[0].buttons = 0x0100u;
    }
}
/* online, this machine's own player is still on the course. The game's race phase turns to "finished" when the first
 * player crosses the line; for the others the race goes on (display, auto spin, camera, their own machine only).
 * game_levels.c online_racer_unfinished answers this for rooms without CPU racers only (game state there). */
int online_own_still_racing(void) {
    if (!netplay_in_session() || menu_screen(NULL) >= 0) return 0;
    const uint32_t mode = GAME_MODE(), racer = racer_for_port(g_me);
    return (mode == GAME_TOP_MODE_RACE || mode == GAME_TOP_MODE_MULTIPLAYER) && racer && !ld8(racer + 0xBCu) && ld8(racer + 0x1034u) != 0;
}
/* sounds may be left out on this machine alone: no session, or a state-sync race (patches.txt, Running Gear's skate sounds) */
int netplay_sounds_free(void) { return !netplay_in_session() || ss_racing(); }
/* the session's frame number: the same on every machine (presentation clocks are not) */
uint32_t netplay_game_frame(void) { return g_frame; }
uint32_t netplay_menu_work(void) { uint32_t w = 0; return menu_screen(&w) >= 0 ? w : 0; }
/* Mode Select with its own rows showing: no Online page, no room, nothing chosen yet (achievements.c) */
/* the race's pause menu is open and its rows take presses (achievements.c) */
int netplay_pause_rows(void) {
    uint32_t pause = find_game_task(0x8193637Cu);
    return pause && ld8(pause + 0x14) == 4;
}
int mode_select_plain(void) {
    uint32_t work = 0;
    return !g_net && !g_rep && menu_screen(&work) == 0x0F && work && !ld8(work + 0x39) && !online_choices &&
           !live.active && !press_frame;
}
int game_menu_screen(void) { return menu_screen(NULL); }  /* gx_render.c: Player Entry's models (#35) */
/* the racer driven by controller port p has crossed the finish line (the game hands it to the CPU: +0xBC = 1) */
static unsigned finish_mask;
static int racer_finished(int p) {
    uint32_t racer = racer_for_port(p);
    if (!racer) return 0;
    int done = ld8(racer + 0xBCu) != 0;
    unsigned bit = 1u << p;
    if (done && !(finish_mask & bit)) {
        finish_mask |= bit;
        if (!(g_left_seen & bit)) rt_log("[net] frame %u: player %d crossed the finish line", g_frame, p + 1);
        if (finish_mask == (1u << g_ports) - 1) {
            for (int seat = 0; seat < g_ports; seat++) {
                uint32_t finisher = racer_for_port(seat);
                if (finisher) rt_log("[standings] frame=%u seat=%d rank=%u", g_frame, seat+1,
                                     1u + ld8(finisher + 0x102C));
            }
        }
    }
    return done;
}

static void online_rules(GcPad* pads) {
    static const GcPad neutral = {0, 0x80, 0x80, 0x80, 0x80, 0, 0};
    uint32_t work = 0;
    int screen = menu_screen(&work);
    {   /* SR_MENULOG=1: each menu screen change, with the menu work address (mapping menus for stage voting) */
        static int last = -2, on = -1;
        if (on < 0) on = getenv("SR_MENULOG") != NULL;
        /* online: always, with the time since the session began, to see which screens make race start-up slow
         * (user, 2026-11-29); also each race phase change (0x10 before a race, 0xE racing, 0xA finished) */
        static uint64_t t0;
        if (!t0) t0 = platform_now_ns();
        double t = (double)(platform_now_ns() - t0) / 1e9;
        if ((on || g_net) && screen != last)
            rt_log("[menu] frame %u t=%.1f s: screen %02X work %08X", g_frame + 1, t, screen & 0xFF, work);
        last = screen;
        static uint32_t last_phase = ~0u;
        uint32_t phase = ld32(GAME_RACE_PHASE);
        if (g_net && phase != last_phase) rt_log("[timing] frame %u t=%.1f s: race phase %X", g_frame + 1, t, phase);
        last_phase = phase;
    }
    if (screen == SCREEN_PLAYER_ENTRY && work >= 0x80000000u && work < 0x81C00000u) {
        /* the same character for several players (user, 2026-11-14): Player Entry's own task (update fn 8193D3AC,
         * work = the menu work + 0x80) marks a picked character in a byte table at its work + 0x20 + character
         * (8193DF8C), and its cursor skips marked characters (8193DE9C); cleared every frame, nothing is ever taken */
        uint32_t taken = work + 0x80u + 0x20u;
        for (uint32_t i = 0; i < 0x10u; i += 4) st32(taken + i, 0);
    }
    if (g_rep) return;  /* Replay the menu work above. The stored pads already include input filtering. */
    /* the session opens at the game's main menu (every mode: races, Tag, Survival...; user, 2026-11-14): until it
     * is first reached the game itself presses for player 1 (START every 20 frames while there are no menus: logos,
     * the intro movie; then A: the online save's NEW GAME screens and the title), every machine the same presses,
     * nobody else heard */
    if (!g_reached_tracks && screen == SCREEN_MAIN_MENU) {
        g_reached_tracks = 1;
        if (!g_native_session) online_loading_set(0);
        rt_log("[net] frame %u: main menu reached, the host has the menus", g_frame + 1);
    }
    /* a room started in the game: the loading screen (live_poll) covers the connecting and the wait for the first
     * real inputs, not the menu itself: the host picks the kind of race there */
    if (g_native_session && online_loading() && g_frame >= (uint32_t)g_delay + 2u) online_loading_set(0);
    if (!g_reached_tracks && GAME_MODE() != GAME_TOP_MODE_RACE) {
        for (int p = 0; p < g_ports && p < MAXP; p++) pads[p] = neutral;
        if ((g_frame + 1) % 20 < 2) pads[0].buttons = screen >= 0 ? 0x0100u /* A */ : 0x1000u /* START */;
        return;
    }
    if (screen >= 0 && g_net && !g_net_ended) {
        /* Back on Mode Select's own rows, in a room (user, 2026-12-24): this player leaves the room, exactly as the
         * F1 menu's "Return to Main Menu" does. Any player's own Back, host or not; the game itself never gets it
         * (it would walk the whole room to the title screen). A fresh press only, and only once the rows have stood
         * for a third of a second: Back held or mashed on the way out of a submenu does not leave by accident. */
        static uint16_t was;
        static unsigned stood;
        int rows = screen == SCREEN_MAIN_MENU && work >= 0x80000000u && work < 0x81C00000u && !ld8(work + 0x39);
        uint16_t b = g_me < MAXP ? (uint16_t)(pads[g_me].buttons & 0x0200u) : 0;
        stood = rows ? stood + 1 : 0;
        if (rows) for (int p = 0; p < g_ports && p < MAXP; p++) pads[p].buttons &= (uint16_t)~0x0200u;
        if (rows && stood > 20 && b && !was) {
            was = b;
            rt_log("[online] frame %u: Back on Mode Select: this player leaves the room", g_frame + 1);
            netplay_leave();
            return;
        }
        was = b;
    }
    if (screen >= 0) {
        for (int p = 1; p < g_ports && p < MAXP; p++) {
            if (screen != SCREEN_PLAYER_ENTRY) { pads[p] = neutral; continue; }
            uint8_t st = 0;
            if (work >= 0x80000000u && work < 0x81C00000u) {
                if (p < SI_PORTS) st = ld8(work + 0xB8 + p);
                else {
                    uint32_t records = ld32(work + 0xB4);
                    if (ld8(work + 0xC8) || records < 0x80000000u || records >= 0x81C00000u ||
                        ld8(work + 0x8F)) { pads[p] = neutral; continue; }
                    st = ld8(records + 0x100 + p - SI_PORTS);
                }
            }
            if (st == 0) pads[p].buttons &= (uint16_t)~0x0200u;  /* B */
            pads[p].buttons &= (uint16_t)~0x1000u;  /* START ("Are you ready?"): player 1 starts the race */
        }
        return;
    }
    uint32_t mode = GAME_MODE();
    if (story_room()) {
        /* Story Mode in a room is the host's (maintainer, 2026-12-25: "only host should be able to skip cutscenes"):
         * START, which skips a scene, is taken from player 1 alone, wherever the story is: a movie, a scene staged
         * in the stage before GO, the results. Testers could not skip the staged scenes at all: they run in a racing
         * mode, where the rule below takes START from everybody. Once the racers are off (state 2 and up) until the
         * finish it is a race like any other: no START, so nobody pauses the room. */
        const int lead = end_lead_fix() ? end_lead() : 0;
        /* On the start line (state 1) of a race, not of a staged scene, START opened the pause menu for the whole room (2026-12-29).
         * Both rules only where every copy knows them (g_room_story): with a v0.16.6 copy in the room they were a desync. */
        const int racing = (mode == GAME_TOP_MODE_RACE || mode == GAME_TOP_MODE_MULTIPLAYER) &&
                           ld32(GAME_RACE_PHASE) != GAME_RACE_FINISHED &&
                           ld8(GAME_PLAYERS + 0x1034u) >= (g_room_story && story_step_is_race() ? 1u : 2u);
        for (int p = 0; p < g_ports && p < MAXP; p++)
            if (p != lead || racing) pads[p].buttons &= (uint16_t)~0x1000u;
        if (g_room_story && ld8(0x81A16CCEu) == 3u)  /* FAILED and "Retry?" (story_pick_dialog): the host answers for the room */
            for (int p = 0; p < g_ports && p < MAXP; p++) if (p != lead) pads[p] = neutral;
        if (ld8(GAME_PLAYERS + 0x1034u) == 1) finish_mask = 0;
        if ((mode == GAME_TOP_MODE_RACE || mode == GAME_TOP_MODE_MULTIPLAYER) && ld32(GAME_RACE_PHASE) == GAME_RACE_FINISHED)
            for (int p = 0; p < g_ports && p < MAXP; p++) if (p != lead && racer_finished(p)) pads[p] = neutral;
        return;
    }
    {   /* the pause menu opening in a race of the session (log only; it pauses the whole room) */
        static int was_paused;
        int paused = (mode == GAME_TOP_MODE_RACE || mode == GAME_TOP_MODE_MULTIPLAYER) && find_game_task(0x8193637Cu) != 0;
        if (paused && !was_paused) rt_log("[net] frame %u: the pause menu opened (race phase %X)", g_frame, ld32(GAME_RACE_PHASE));
        was_paused = paused;
    }
    if ((mode == GAME_TOP_MODE_RACE || mode == GAME_TOP_MODE_MULTIPLAYER) && ld32(GAME_RACE_PHASE) != GAME_RACE_FINISHED) {
        /* Phase 9 interrupts the finish sequence for ten seconds. Keep each
         * crossing until the next race's start line, including Retry. */
        if (ld8(GAME_PLAYERS + 0x1034u) == 1) finish_mask = 0;
        for (int p = 0; p < g_ports && p < MAXP; p++) pads[p].buttons &= (uint16_t)~0x1000u;  /* START */
    } else if (mode == GAME_TOP_MODE_RACE || mode == GAME_TOP_MODE_MULTIPLAYER)
        /* The phase turns "finished" when the FIRST player crosses the line, while the others still race (2026-11-21:
         * the OLED finished first and the S23's player 2 lost control). Each player's racer is handed to the CPU at
         * its own finish (racer +0xBC = 1, found by a per-racer probe of a two-copy race): a player is silenced for
         * the results and the end-of-race menu (player 1's) only once its own racer has finished. */
        for (int p = 0; p < g_ports && p < MAXP; p++) {
            int done = racer_finished(p);  /* also logs each player's finish */
            /* With player 1 gone the lowest seat still here answers those screens (native_end_menu), so it is not
             * silenced either. It was: its A never arrived, the results list only went by its own time-out and the
             * save notice after the menu ("Press the A Button to continue") stood for good. */
            if (p == 0 || (end_lead_fix() && (p == end_lead() || (ss_racing() && p == g_me)))) {  /* state sync: each machine's own player */
                /* player 1 keeps the results and the end-of-race menu, but not START before they are up: a host who
                 * finished first and pressed START to move on opened the pause menu for the whole room while the
                 * others still raced (user, 2026-12-19: "the pause menu appears for a second when the first online
                 * person finishes"). Read from game memory: every machine strips it the same frame. */
                uint32_t race = find_game_task(0x81838714u);
                int results = (race && ld8(race + 0x14) == 9) || find_game_task(0x8192CF9Cu);
                static int off = -1;  /* SR_TEST_NOPAUSEFIX=1: the old behaviour, for comparison runs */
                if (off < 0) off = getenv("SR_TEST_NOPAUSEFIX") != NULL;
                if (!results && !off) pads[p].buttons &= (uint16_t)~0x1000u;
                continue;
            }
            if (done) pads[p] = neutral;
            else pads[p].buttons &= (uint16_t)~0x1000u;  /* still racing: everything but START */
        }
}

/* si.c, at each frame end under SR_DETCLOCK: the controllers for the next frame */
/* every machine (and a replay), the same frame: seat p's player left. Their racer is handed to the CPU at once, the way
 * the game does at the finish line (+0xBC = 1), and races on; it places wherever it ends up (user, 2026-11-29). Until
 * then it stood still until every remaining human had finished, and since online races have no CPU racers the results
 * waited for it to drive its remaining laps (~162 s on hardware, 2026-11-29). */
static void seat_left_frame(int p, uint32_t f) {
    if (!(g_left_seen & (1u << p))) {
        g_left_seen |= 1u << p;
        if (!g_is_host && p != g_me && p != g_host) g_gone[p] = 1;  /* whatever it still sends is ignored */
        rt_log("[net] frame %u: player %d left the session; the race goes on", f, p + 1);
        char b[96];
        snprintf(b, sizeof b, "Player %d left. The race goes on.", p + 1);
        overlay_set_banner(b);
        g_left_banner_until = f + 300;
    }
    uint32_t racer = racer_for_port(p);
    if (!racer || ld8(racer + 0xBCu) || menu_screen(NULL) >= 0) return;  /* races only */
    st8(racer + 0xBCu, 1);
    rt_log("[net] frame %u: player %d's racer is driven by the CPU from here", f, p + 1);
}

#include "statesync.inc"
void netplay_latch(GcPad* pads) {
#if defined(__SWITCH__) && !defined(__SWITCH2__)
    if (g_net && (g_frame+1)%6000==0) { void platform_log_clocks(void); platform_log_clocks(); }
#endif
    for (int ch = 0; ch < MAXP; ch++) pads[ch] = k_neutral;
    if (!g_active) {
        for (int ch = 0; ch < SI_PORTS; ch++) { input_get_pad(ch, &pads[ch]); auto_spin_pad(ch, &pads[ch], ppc_detclock_steps()); }
        {   /* SR_MENULOG=1 offline too (online_rules logs it online): each menu screen change */
            static int last = -2, on = -1;
            if (on < 0) on = getenv("SR_MENULOG") != NULL;
            if (on) {
                uint32_t w = 0;
                int sc = menu_screen(&w);
                if (sc != last) rt_log("[menu] step %u: screen %02X work %08X", ppc_detclock_steps(), sc & 0xFF, w);
                last = sc;
            }
        }
        return;
    }
    uint32_t f = g_frame + 1, sum = g_sum_next;
    if (g_rep) {
        uint32_t rsum;
        if (rep_read(pads, &rsum)) {
            g_rep_checked++;
            if (rsum != sum) {
                if (!g_rep_bad++) {
                    g_rep_first_bad = f;
                    rt_log("[replay] frame %u DIFFERS from the recording: memory block %u (recorded %08X, now %08X)",
                           f, f % NBLOCKS, rsum, sum);
                    overlay_set_banner("The replay no longer matches the recording (see the log).");
                }
            } else if (f % 600 == 0) {
                rt_log("[replay] frame %u: %u checksums compared, %u differed", f, g_rep_checked, g_rep_bad);
            }
        }
    } else if (g_net && ss_step(pads, &f)) {
        /* SR_SS (research): each machine plays on, the racers are sent as state (statesync.inc) */
    } else if (g_net) {
        g_sum_mine[f % RING] = sum;
        g_sum_mine_f[f % RING] = f;
        memcpy(g_pages[f % RING], g_page_next, sizeof g_page_next);
        g_sum_upto = f;  /* net_frame sends it */
        FOR_PEERS(p) sum_check(p, f);
        net_frame(pads);
        if (gate_on()) {  /* the load gate: every player still here idle after the current job */
            const unsigned want = (g_gate_jobs % 3u) + 1u;
            int all = 1;
            for (int p = 0; p < g_players; p++) {
                if (g_gone[p] || (pads[p].buttons & PAD_SEAT_LEFT)) continue;
                if (((pads[p].buttons & PAD_LOADED_MASK) >> 13) != want) all = 0;
            }
            {   /* SR_TEST_GATEHOLD=<frames> (tests, the same in every copy): the gate opens that much later, so scenes end while it is shut */
                static int hold = -1; static uint32_t job, from;
                if (hold < 0) { const char* e = getenv("SR_TEST_GATEHOLD"); hold = e ? atoi(e) : 0; }
                if (hold && all && !g_gate_open) {
                    if (job != g_gate_jobs) { job = g_gate_jobs; from = g_frame; }
                    if (g_frame - from < (uint32_t)hold) all = 0;
                }
            }
            if (all) g_gate_open = 1;
        }
        for (int p = 0; p < MAXP; p++) pads[p].buttons &= (uint16_t)~PAD_LOADED_MASK;  /* never reaches the game */
    } else {
        for (int ch = 0; ch < g_ports; ch++) { input_get_pad(ch, &pads[ch]); auto_spin_pad(ch, &pads[ch], f); }
    }
    for (int p = 0; p < MAXP; p++) {
        if (!(pads[p].buttons & PAD_SEAT_CPU)) continue;
        pads[p].buttons &= (uint16_t)~PAD_SEAT_CPU;
        uint32_t racer = g_net ? racer_for_port(p) : 0;
        if (racer && !ld8(racer + 0xBCu) && menu_screen(NULL) < 0) st8(racer + 0xBCu, 1);
    }
    {   /* SR_AUTO_LASTLAP=1 (self-driving tests only, every machine of the room): 5 s after each race's start all
         * racers are on their last lap, so a test race ends in about a minute (user's idea, 2026-12-18) */
        static int on = -1; static unsigned since;
        if (on < 0) { const char* e = getenv("SR_AUTO_LASTLAP"); on = e ? (atoi(e) > 1 ? 2 : 1) : 0; }
        if (on && g_net) {
            since = race_live() ? since + 1 : 0;
            {   /* each race of a Grand Prix, a story or a rematch: counted from the moment its start line is reached */
                static int was_line;
                const int line = ld8(GAME_PLAYERS + 0x1034u) == 1;
                if (line && !was_line) since = 0;
                was_line = line;
            }
            /* =2: on the lap count itself (0x819D9378, low 7 bits), so the first crossing of the line, a few seconds
             * after GO, is the finish. The self-driving players (SR_AUTO_DRIVE) do not get round a lap, so with =1
             * their races never end; with =2 every racer finishes within seconds (tests of what follows a race). */
            uint8_t lap = on == 2 ? (uint8_t)(ld32(GAME_LAP_TOTAL) & 0x7Fu) : 2;
            if (since == 300)
                for (uint32_t r = 0; r < 8; r++) { st8(GAME_PLAYERS + r * GAME_PLAYER_SIZE + 0x102Au, lap); st8(GAME_PLAYERS + r * GAME_PLAYER_SIZE + 0x102Bu, lap); }
        }
    }
    unsigned left = 0;
    for (int p = 0; p < MAXP; p++)
        if (pads[p].buttons & PAD_SEAT_LEFT) { left |= 1u << p; seat_left_frame(p, f); pads[p] = k_neutral; }
    if (g_online_rules) online_rules(pads);
    {   /* SR_TAGLOG=1: every half second of a Tag Mode race, each racer's air and each pair's shared air (statesync.inc ss_tag_air) */
        static int on = -1;
        if (on < 0) on = getenv("SR_TAGLOG") != NULL;
        if (on && ld32(GAME_KIND_ADDR) == 300u && race_live() && g_frame % 30u == 0)
            rt_log("[tag] f=%u air %d %d | %d %d, pairs %d %d", g_frame, (int32_t)ld32(GAME_PLAYERS + 0x984u), (int32_t)ld32(GAME_PLAYERS + GAME_PLAYER_SIZE + 0x984u),
                   (int32_t)ld32(GAME_PLAYERS + 2u * GAME_PLAYER_SIZE + 0x984u), (int32_t)ld32(GAME_PLAYERS + 3u * GAME_PLAYER_SIZE + 0x984u), (int32_t)ld32(0x81A8BFFCu), (int32_t)ld32(0x81A8C058u));
    }
    { void gx_hudtask_room(int mode); gx_hudtask_room(!g_net || g_net_ended || menu_screen(NULL) >= 0 ? 0 : ld32(GAME_KIND_ADDR) == 300u ? 2 : ld32(GAME_HUMAN_COUNT) == 2u ? 3 : 0); }
    native_race_return(&pads[0]);
    native_card_prompt(pads);
    native_end_menu(pads);
    native_match_end(pads);
    for (int p = 0; p < MAXP; p++) if (left & (1u << p)) pads[p].buttons |= PAD_SEAT_LEFT;  /* kept in a recording */
    if (g_rec) {
        uint8_t r[8 + MAXP * 8];
        put32(r, ppc_detclock_steps());
        put32(r + 4, sum);
        for (int p = 0; p < g_ports; p++) pack(&pads[p], r + 8 + p * 8);
        fwrite(r, 1, 8 + (size_t)g_ports * 8, g_rec);
        if (f % 60 == 0) fflush(g_rec);
    }
    for (int p = 0; p < MAXP; p++) pads[p].buttons &= (uint16_t)~PAD_SEAT_LEFT;  /* never reaches the game */
    g_frame = f;
}

/* the load gate applies in a live in-game session only */
static int gate_on(void) { return g_net && g_native_session && !g_net_ended && !g_ss_on; }  /* state sync: every machine loads by itself */

static uint32_t g_trace_jobs(void) { return g_gate_jobs | (uint32_t)g_gate_open << 23; }

/* auto_spin.c calls this for every controller sample (all input paths): the self-driving test taps */
void auto_online_pad_port(int port, GcPad* p) { if (port == (g_net && !g_net_ended ? g_me : 0)) auto_online_pad(p); }

uint32_t netplay_frame_no(void) { return g_frame; }  /* logs */

/* patches.txt 80045B48 (SITransfer): no delay in an online session, so every machine starts the transfer at once */
void si_session_delay(Cpu* c) {
    static int old = -1;
    if (old < 0) old = getenv("SR_TEST_STALE") != NULL;  /* tests: the old behaviour */
    if (g_net && g_native_session && !old) { c->r[9] = 0; c->r[10] = 0; }
}

/* The F1 menu's "Return to Main Menu" (user, 2026-12-18): 1 = in an online room that has not started, 2 = in a running
 * session, 0 = offline. netplay_online_exit leaves either: the room's screen closes, or this player says goodbye
 * (the others race on, this seat handed to the game) and the game goes back to Mode Select behind the black
 * "Returning to main menu" screen. */
int netplay_online_place(void) {
    if (g_net && !g_net_ended) return 2;
    return live.active && live.opened ? 1 : 0;
}
void netplay_online_exit(void) {
    if (g_net && !g_net_ended) { netplay_leave(); return; }
    if (live.active) { rt_log("[online] left the room from the menu"); live_exit(); }
}
