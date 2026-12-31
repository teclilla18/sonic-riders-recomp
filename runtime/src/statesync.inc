/* State sync, a prototype (SR_SS=1; research, off by default; docs/notes/state-sync.md). Part of netplay.c.
 *
 * Lockstep (the rest of netplay.c) runs the same frames from the same controllers on every machine, so a press is
 * felt only after the delay the slowest link needs. Here, from the moment a race runs, every machine plays on its
 * own: its player's controller reaches the game in the same frame (no delay, no waiting for anyone), and what the
 * others see of that racer is its racer record, sent every frame. A machine owns its seat's racer; the host also
 * owns the racers no seat drives (CPU racers). The games are no longer identical: each shows the others a little
 * in the past.
 *
 * The switch from lockstep happens at the same session frame on every machine (the first frames of a running race,
 * read from game memory that lockstep kept equal). The racer records at that frame are the same everywhere: the
 * baseline. Nothing below knows what the fields of a racer record are:
 *  - sender: the 4-byte words of an owned racer that changed in the last few sends, plus a part of everything that
 *    ever differed from the baseline in turns (ss_send_racer), as runs in packets of at most SS_PKT bytes, each
 *    usable by itself (UDP may lose any of them);
 *  - receiver: the runs land in a copy of the racer; at each frame end that copy is written over the live racer,
 *    word by word, except the ranges the drawing code keeps per device (seats.c) and addresses that only one
 *    machine has (ss_addr_kind below: addresses of things loaded before the race are the same everywhere and are
 *    taken; while the owner's racer holds on to something made since, only its place is taken).
 * Between two packets the receiving game steps the racer itself with the sender's last controller, so the game's
 * own physics fill the gaps.
 *
 * Race clocks: the machines reach the switch frame at different moments (a guest runs behind its host by about the
 * network delay), so one would see the others far in the past and be seen almost live. Each machine estimates where
 * the others' race clocks are now (newest race frame received + the time since + half the measured round trip) and,
 * when it is behind, catches up until it is level; nobody slows down. SR_SS_CLOCK=0 turns that off.
 *
 * Pace (2026-12-24, the user's first play test: "laggy and slow motion"; SR_SS_PACE=0: as before). A race here is
 * tied to real time, as in any online racing game: 60 steps a second on every machine, whatever it manages to draw.
 *  - Before, a machine that could not finish its picture in time simply ran slower (the online frame end waits for
 *    the next retrace, frame_pacing.c), so its racers were seen in slow motion by everyone, and its own player
 *    played in slow motion. And catching up was the lockstep catch-up pace, 80 retraces a second: with vsync on, or
 *    a busy GPU, a machine cannot draw 80 pictures a second, each frame then took two or three retraces and the
 *    game ran at 27-55 fps: catching up made it slower. The clock estimate also read 2-4 frames too far ahead
 *    (packets wait up to a frame before they are read), so one of two machines was catching up nearly all the time.
 *  - Now a machine that is behind leaves pictures out instead (the game's own undrawn iteration, as offline in the
 *    "keep game speed" mode): the step runs, nothing is drawn, the frame end does not wait. Behind its own clock
 *    (retraces that passed since the race began against race frames run, ss_step): up to 4 undrawn steps in a row.
 *    Behind another machine (the best of the last 32 packets, so the time packets wait is not counted): one undrawn
 *    step after each drawn one until level. The retraces stay at 60 a second.
 *
 * Hits (boost attacks, game function 81896E54(attacker, victim, kind); SR_SS_HITS=0 turns this off): the attacker's
 * machine decides. When its own racer hits a racer owned elsewhere, the game's routine runs there as usual (the
 * attacker's side of the hit, and the victim's copy reacts at once on that screen), and a small message (M_HIT) goes
 * to the victim's owner until it is acknowledged (M_HITACK). That machine then runs the same game routine on its own
 * racer (ss_hit_tick, from the racer's step), so the victim really is hit, one network delay later. A hit that a
 * machine sees from a racer it does not own is not run there: the attacker's owner decides, so both never disagree.
 * After a hit the attacker's machine leaves the victim's copy alone until the owner's packets are from after the hit
 * (or 90 frames), and ignores repeats of the same pair for 2 s.
 * SR_SS_TEST_ATTACK=<race frame>[,<attacker seat>[,<attacked seat>]] (tests): the players coast, the attacker's racer is
 * put right behind the other player's (the first other seat's, or the attacked seat's) and boosts, and 8 frames later the game's attack routine is called for the pair, as if the
 * collision code had found the hit (when the game itself finds one depends on more than nearness).
 *
 * The finish, the results and the way back to lockstep for the next race: "The finish, and back to lockstep" below.
 * SR_SS_FINISH=0: the owner-decides finish rule off. SR_SS_TEST_FINISH=<race frame>[,<seat>] (tests): our player's
 * racer finishes at that race frame. SR_SS_TEST_DIE=1 (tests): this game exits the moment its player finishes.
 *
 * Rooms of 3-8: every seat sends its racer to every other seat (guests know the seats' addresses from the host's
 * M_SEATS). Through the online server that is one packet, which the server copies to the room (ss_flush ->
 * send_seats in netplay.c; SR_SS_FAN=0: one packet per seat). A seat that leaves or goes silent in a race:
 * ss_watch / ss_seat_gone below (SR_SS_QUIET=<seconds>, 8).
 *
 * Data size: SR_SS_DELTA=0 (everything that ever changed, every send), SR_SS_WINDOW=<sends> (3), SR_SS_REFRESH=<sends>
 * (60), SR_SS_RATE=<n> (our own racer every n frames, 1), SR_SS_CPU_RATE=<n> (each racer nobody drives every n
 * frames, in turns, 3), SR_SS_HIST=1 (log which words change in most sends),
 * SR_SS_TEST_LOSS=<percent> (tests: that share of received racer packets is thrown away).
 * SR_SS_EXTRAP=1: the received position is moved on by the racer's last movement times the packet's age.
 * SR_SS_SKIP=<from>-<to>[,...] (hex offsets): more ranges of the racer record that stay local.
 * SR_SS_ONLY=<from>-<to>[,...]: only these ranges are taken from packets.
 * SR_SS_SHOT=<race frame>[,...]: a picture at those frames of the race (the same race frame on every machine).
 * SR_SS_LOG=<n>: a summary line every n frames (default 300) and a position line for every racer every 30. */
enum { SS_PKT = 1000 /* the online server passes 1024 bytes on */, SS_HDR = 20, SS_RACERS = 8, SS_POS = 0x1E4 };

static int g_ss_env = -1, g_ss_on, g_ss_extrap, g_ss_clock = 1, g_ss_log = 300;
static uint32_t g_ss_peer_r[MAXP]; static uint64_t g_ss_peer_ns[MAXP];  /* each seat's newest race frame, and when it came */
static unsigned g_ss_fast;                                 /* frames run at the catch-up pace (since the last summary) */
static int g_ss_pace = 1;                                  /* SR_SS_PACE=0: the pace as before 2026-12-24 */
static int g_ss_oldbuf;
static int g_ss_buf;                                       /* the playout buffer (below) */
enum { SS_LEADW = 32 };
static float g_ss_lead_s[MAXP][SS_LEADW];                  /* a seat's race frame against ours, as each of its packets came */
static unsigned g_ss_lead_n[MAXP];
static int g_ss_rtt_lo[MAXP];                              /* the shortest round trip measured to a seat in this race (us) */
static uint64_t g_ss_step_ns;                              /* when our newest race frame began */
static uint32_t g_ss_tick0;                                /* the retrace count as the race began here */
static int g_ss_own_base, g_ss_own, g_ss_pull, g_ss_skip_row;  /* frames behind our own clock / another machine's */
static unsigned g_ss_skipped, g_ss_pulled, g_ss_own_max;   /* pictures left out since the last summary, for each reason */
static uint32_t g_ss_f0;                                   /* the session frame the switch happened at */
static unsigned g_ss_run;                                  /* frames of a running race seen in a row */
static int g_ss_owner[SS_RACERS];                          /* the seat that owns racer i */
static uint8_t g_ss_base[SS_RACERS][GAME_PLAYER_SIZE];     /* the racers at the switch: equal on every machine */
static uint8_t g_ss_mask[SS_RACERS][GAME_PLAYER_SIZE];     /* sender: 1 = this byte has differed from the baseline */
static uint8_t g_ss_remote[SS_RACERS][GAME_PLAYER_SIZE];   /* receiver: the newest bytes of a racer owned elsewhere */
static uint8_t g_ss_got[SS_RACERS][GAME_PLAYER_SIZE];      /* receiver: 1 = received at least once */
static uint8_t g_ss_prev[SS_RACERS][GAME_PLAYER_SIZE];     /* sender: the racer as it was last sent */
static uint8_t g_ss_since[SS_RACERS][GAME_PLAYER_SIZE];    /* sender: sends since this byte last changed (255: long ago or never) */
static uint16_t g_ss_cursor[SS_RACERS];                    /* sender: where the slow refresh is in the record */
static int g_ss_delta = 1, g_ss_window = 3, g_ss_refresh = 60, g_ss_rate = 1, g_ss_cpu_rate = 3;
static int g_ss_rate_set;  /* SR_SS_RATE or SR_SS_CPU_RATE given: as given, in every room */
/* How often the racers go out, by the size of the room (2026-12-25). Over direct links a machine sends its racer
 * to every other player itself: at 60 a second a six-player room cost its host about 360 KB/s up (6 KB a frame in
 * 8.5 packets, a tester's log) and every player about 250 KB/s down, and twice such a room lost every player at
 * once in the middle of a race. Rooms of five and six send 30 times a second, seven and eight 20 times; the racers
 * nobody drives 10 times a second. Between two packets the game itself moves the racer on, as it always did. */
static int ss_rate(int mine) {
    if (g_ss_rate_set) return mine ? g_ss_rate : g_ss_cpu_rate;
    if (mine) return g_players >= 7 ? 3 : g_players >= 5 ? 2 : 1;
    return g_players >= 5 ? 6 : 3;
}
static uint8_t g_ss_hist[GAME_PLAYER_SIZE / 4];            /* sender, our own racer: sends in which this word changed (SR_SS_HIST) */
static struct { unsigned sent, local, skipped, got, applied; } g_ss_bump_n;  /* bumps since the last summary (below) */
static int g_ss_test_loss;                                 /* SR_SS_TEST_LOSS=<percent> (tests): that share of the racer packets is not taken */
static uint32_t g_ss_rframe[SS_RACERS];                    /* receiver: the newest race frame of that racer */
static float g_ss_vel[SS_RACERS][3];                       /* receiver: movement per frame between its last two frames */
static float g_ss_lastpos[SS_RACERS][3]; static uint32_t g_ss_lastpos_r[SS_RACERS];
static int g_ss_fresh[SS_RACERS];                          /* receiver: a newer frame arrived since the last apply */
static GcPad g_ss_pad[MAXP];                               /* the newest controller of each seat */
static uint8_t g_ss_ptr_seen[SS_RACERS][GAME_PLAYER_SIZE / 4];
static uint32_t g_ss_r;                                    /* the race frame being stepped */
static uint32_t g_ss_hold_until[SS_RACERS], g_ss_hold_need[SS_RACERS];  /* a copy we hit: left alone meanwhile */
static struct {
    unsigned frames, pkts, bytes, mask, changed, sel, runs, sends, recv, stale, applied, ptr_skips, age_n, age_max, late, elsewhere, back;
    double age_sum, err_sum, err_max; unsigned err_n;
} g_ss_st;

/* A racer whose record is not whole here. Its owner sends a change three times (g_ss_window) and once more within the slow refresh
 * (g_ss_refresh sends). A line that is dead for longer than three sends loses changes: the record then mixes the owner's new and old
 * values until the refresh has been round, and the game's routines, which take a racer's bytes to fit together, followed numbers as
 * addresses (crashes of whole rooms, a player's report, 2026-12-28; repeated with tools/test_state_sync.py --dark). Until then only the
 * racer's place is taken, as for one that holds on to something only its owner has (ss_apply). SR_TEST_NOGAPFIX=1: as before. */
static int ss_racer_index(uint32_t racer);
static uint32_t g_ss_heal[SS_RACERS];                      /* whole again from this race frame of its owner on; 0 = whole */
static uint8_t g_ss_new_owner[SS_RACERS];                  /* the next packet comes from a new owner, who sends everything first */

static uint8_t* ss_racer(int i) { return mem_phys((GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE) & 0x3FFFFFFFu); }
static uint32_t ss_be32(const uint8_t* b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }
static float ss_bef(const uint8_t* b) { uint32_t v = ss_be32(b); float f; memcpy(&f, &v, 4); return f; }
static void ss_putf(uint8_t* b, float f) { uint32_t v; memcpy(&v, &f, 4); b[0] = (uint8_t)(v >> 24); b[1] = (uint8_t)(v >> 16); b[2] = (uint8_t)(v >> 8); b[3] = (uint8_t)v; }
/* Addresses in a racer record. 0 = the word is no address. 1 = an address that means the same on every machine by
 * itself: another racer, or the REL's code and data (tables, routines). 2 = any other address in game memory. As a
 * float a word of kind 2 would be a negative number below 1e-37: not a real value.
 * A kind 2 address is taken only when it refers to the same unchanging thing on both machines. Game memory was
 * identical on every machine at the switch (lockstep), and each keeps a copy of it from that frame (g_ss_ram0). If
 * the memory at the address, with the 16 bytes before it (an allocation's header), is unchanged since then on the
 * owner's machine AND on ours, it holds the same bytes on both: something loaded before the race (the stage's
 * sections and rails, animation data), not something one machine made since (an effect, a task). The owner says
 * which of its address words fail that test (the list in every packet); we test our side when we apply. */
extern const uint32_t g_rel_base, g_rel_bss;  /* recomp_table.h: the REL's fixed image, and where its bss begins */
static uint8_t* g_ss_ram0;
static uint8_t g_ss_dyn[SS_RACERS][GAME_PLAYER_SIZE / 4];   /* receiver: address words the owner cannot vouch for */
static uint8_t g_ss_elsewhere[SS_RACERS];
static int ss_addr_kind(uint32_t v) {
    if (v >= GAME_PLAYERS && v < GAME_PLAYERS + SS_RACERS * GAME_PLAYER_SIZE) return 1;
    if (g_rel_bss > g_rel_base && v >= g_rel_base && v < g_rel_bss) return 1;
    return v >= 0x80003000u && v < 0x80000000u + GUEST_RAM_SIZE ? 2 : 0;
}
static int ss_same_since_switch(uint32_t v) {
    uint32_t off = v - 0x80000000u;
    if (!g_ss_ram0 || off < 16 || off + 32 > GUEST_RAM_SIZE) return 0;
    return !memcmp(mem_phys(off - 16), g_ss_ram0 + off - 16, 48);
}
/* kept per device by the drawing code and the loader thread (seats.c seats_sim_hash): never taken from a packet */
static struct { unsigned from, to; } g_ss_skip[16], g_ss_only[16];
static int g_ss_nskip, g_ss_nonly;
static int ss_ranges(const char* e, void* out_) {
    struct { unsigned from, to; }* out = out_;
    int n = 0;
    while (e && *e && n < 16) {
        char* end;
        out[n].from = (unsigned)strtoul(e, &end, 16);
        if (*end != '-') break;
        out[n].to = (unsigned)strtoul(end + 1, &end, 16);
        n++;
        e = *end == ',' ? end + 1 : NULL;
    }
    return n;
}
/* one byte of the racer record (a word that holds local and taken bytes is copied byte by byte: the movement state
 * +0x1034 sits next to the lighting byte +0x1036, the CPU flag +0xBC next to the animation bank +0xBE) */
static int ss_local_only(unsigned off) {
    for (int i = 0; i < g_ss_nskip; i++) if (off >= g_ss_skip[i].from && off < g_ss_skip[i].to) return 1;
    if (g_ss_nonly) {
        int in = 0;
        for (int i = 0; i < g_ss_nonly; i++) if (off >= g_ss_only[i].from && off < g_ss_only[i].to) in = 1;
        if (!in) return 1;
    }
    static const struct { uint16_t from, to; } k[] = {
        {0x000, 0x004}, {0x00C, 0x0BA}, {0x0BE, 0x0BF}, {0xDC4, 0xE74}, {0xFD8, 0xFDC}, {0x1000, 0x1004}, {0x1036, 0x1037} };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) if (off >= k[i].from && off < k[i].to) return 1;
    return 0;
}

static int ss_env(void) {
    if (g_ss_env < 0) {
        g_ss_env = !getenv("SR_SS") || atoi(getenv("SR_SS"));  /* on unless SR_SS=0 (a host's fallback to classic races) */
        g_ss_extrap = getenv("SR_SS_EXTRAP") && atoi(getenv("SR_SS_EXTRAP"));
        g_ss_nskip = ss_ranges(getenv("SR_SS_SKIP"), g_ss_skip);
        g_ss_nonly = ss_ranges(getenv("SR_SS_ONLY"), g_ss_only);
        if (getenv("SR_SS_CLOCK")) g_ss_clock = atoi(getenv("SR_SS_CLOCK"));
        if (getenv("SR_SS_PACE")) g_ss_pace = atoi(getenv("SR_SS_PACE"));
        if (getenv("SR_SS_BUF")) g_ss_buf = atoi(getenv("SR_SS_BUF"));
        if (getenv("SR_SS_OLDBUF")) g_ss_oldbuf = atoi(getenv("SR_SS_OLDBUF"));
        if (getenv("SR_SS_LOG")) g_ss_log = atoi(getenv("SR_SS_LOG"));
        if (getenv("SR_SS_DELTA")) g_ss_delta = atoi(getenv("SR_SS_DELTA"));
        if (getenv("SR_SS_WINDOW")) g_ss_window = atoi(getenv("SR_SS_WINDOW"));
        if (getenv("SR_SS_REFRESH")) g_ss_refresh = atoi(getenv("SR_SS_REFRESH"));
        if (getenv("SR_SS_RATE")) { g_ss_rate = atoi(getenv("SR_SS_RATE")); g_ss_rate_set = 1; }
        if (g_ss_window < 1) g_ss_window = 1;
        if (g_ss_window > 200) g_ss_window = 200;
        if (g_ss_rate < 1) g_ss_rate = 1;
        if (getenv("SR_SS_CPU_RATE")) { g_ss_cpu_rate = atoi(getenv("SR_SS_CPU_RATE")); g_ss_rate_set = 1; }
        if (g_ss_cpu_rate < 1) g_ss_cpu_rate = 1;
        if (getenv("SR_SS_TEST_LOSS")) g_ss_test_loss = atoi(getenv("SR_SS_TEST_LOSS"));
        if (g_ss_log < 1) g_ss_log = 300;
    }
    return g_ss_env;
}

static int ss_racer_count(void) {
    uint32_t n = ld32(GAME_TOP_MODE);
    return n >= 1 && n <= SS_RACERS ? (int)n : SS_RACERS;
}

static void ss_race_reset(void);
/* the same number on every machine for one race (the switch frame is), so a late packet of the race before is not taken */
/* Which race of the session a packet belongs to: the count of state-sync races so far, the same on every machine
 * (each one switches at the same session frame). It was the switch frame's bytes folded into one, and two races
 * in a row could get the same number (frames 1399 and 5222 both gave 72 in a test run). */
static unsigned g_ss_races;
static uint8_t ss_race_id(void) { return (uint8_t)g_ss_races; }
static uint8_t g_ss_at[MAXP];  /* the race (id + 1) each seat last said it has reached; 0 none */

/* The playout buffer (2026-12-24; SR_SS_BUF=0: off). Packets do not arrive as evenly as they were sent: on a shaky
 * line one frame brings none and the next brings two, and a copy that takes each packet as it comes stands for a
 * frame (it runs on by itself) and then jumps. So a racer's packets wait here until their turn: the packet of the
 * owner's race frame n is used at our race frame n + D. The race clocks are level (see "Pace"), so D is simply how
 * late that seat's packets usually come, in frames: nearly all of the last 120 arrived within D (at most 6 more than
 * the usual one). It goes up at once and comes down one frame after three quiet seconds. A packet that comes later
 * than that is used at once, as before. Clock samples, the start line and the seat bookkeeping do not wait. */
static int g_ss_buf = 1, g_ss_playing;
static int g_ss_oldbuf;                                    /* SR_SS_OLDBUF=1 (tests): the buffer as v0.16.2 had it */
enum { SS_Q = 32, SS_OFFW = 120 };
static struct { uint32_t r; uint16_t len; uint8_t p, on; uint8_t m[SS_PKT]; } g_ss_q[SS_RACERS][SS_Q];
static int8_t g_ss_off[MAXP][SS_OFFW];   /* how many frames after its race frame each of a seat's packets came */
static unsigned g_ss_off_n[MAXP], g_ss_d_calm[MAXP];
static int g_ss_d[MAXP];                 /* D for each seat */
static uint32_t g_ss_seen_r[SS_RACERS];  /* the newest owner frame used for a racer, as of our previous frame */
static uint32_t g_ss_here[SS_RACERS][GAME_PLAYER_SIZE / 4];  /* our race frame at which a never-sent word first differed here */
static struct { unsigned one, none, jump, jump_max, late, full, age_n, age_sum; int age_lo, age_hi; } g_ss_bufst;
static uint8_t g_ss_took[SS_RACERS];  /* defined with the sender, below */
static void ss_begin(uint32_t f) {
    g_past_results = 0;  /* the controllers are the players' again (netplay.c native_end_menu) */
    g_ss_on = 1; g_ss_f0 = f; g_catch_up = 0; g_ss_races++;
    g_ss_tick0 = vi_field_count(); g_ss_own_base = 0x7FFFFFFF; g_ss_own = g_ss_pull = g_ss_skip_row = 0; g_ss_step_ns = 0;
    g_ss_skipped = g_ss_pulled = g_ss_own_max = 0;
    memset(g_ss_lead_n, 0, sizeof g_ss_lead_n);
    for (int p = 0; p < MAXP; p++) g_ss_rtt_lo[p] = 0x7FFFFFFF;
    for (int i = 0; i < SS_RACERS; i++) for (int k = 0; k < SS_Q; k++) g_ss_q[i][k].on = 0;
    memset(g_ss_off_n, 0, sizeof g_ss_off_n); memset(g_ss_d_calm, 0, sizeof g_ss_d_calm);
    for (int p = 0; p < MAXP; p++) g_ss_d[p] = 2;
    memset(g_ss_seen_r, 0, sizeof g_ss_seen_r); memset(&g_ss_bufst, 0, sizeof g_ss_bufst);
    memset(g_ss_here, 0, sizeof g_ss_here);
    memset(&g_ss_st, 0, sizeof g_ss_st);
    ss_race_reset();
    char who[96]; int n = 0;
    for (int i = 0; i < SS_RACERS; i++) {
        memcpy(g_ss_base[i], ss_racer(i), GAME_PLAYER_SIZE);
        memcpy(g_ss_remote[i], g_ss_base[i], GAME_PLAYER_SIZE);
        memcpy(g_ss_prev[i], g_ss_base[i], GAME_PLAYER_SIZE);
        g_ss_owner[i] = g_host;
        for (int p = 0; p < g_players; p++) {
            if (racer_for_port(p) != GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE) continue;
            if (!g_gone[p]) g_ss_owner[i] = p;
            /* a seat that left just before this frame: a machine that has not heard of it yet takes that seat for
             * the owner and would ignore the host's packets for the whole race. The host says so in them (0x40). */
            else if (g_is_host && p != g_me) g_ss_took[i] = 1;
        }
        n += snprintf(who + n, sizeof who - (size_t)n, " %d", g_ss_owner[i] + 1);
    }
    for (int p = 0; p < MAXP; p++) g_ss_pad[p] = k_neutral;
    if (!g_ss_ram0) g_ss_ram0 = malloc(GUEST_RAM_SIZE);
    if (g_ss_ram0) memcpy(g_ss_ram0, mem_phys(0), GUEST_RAM_SIZE);  /* the same on every machine: what addresses are checked against */
    memset(g_ss_dyn, 0, sizeof g_ss_dyn);
    rt_log("[ss] addresses taken as they are: racers, REL code and data %08X-%08X; others when unchanged since this frame on both machines", g_rel_base, g_rel_bss);
    rt_log("[ss] frame %u: state sync on (seat %d of %d, %d racers; racer owners:%s; extrapolation %s; word order %s)",
           f, g_me + 1, g_players, ss_racer_count(), who, g_ss_extrap ? "on" : "off",
           ld32(GAME_PLAYERS) == ss_be32(ss_racer(0)) ? "ok" : "UNEXPECTED");
}

static int g_ss_fan = -1;  /* SR_SS_FAN=0: one packet per seat, as before (to compare) */
static void ss_flush(const uint8_t* m, int len) {
    if (g_ss_fan < 0) { const char* e = getenv("SR_SS_FAN"); g_ss_fan = e ? atoi(e) : 1; }
    unsigned seats = 0;
    for (int p = 0; p < g_players; p++) {
        if (p == g_me || g_gone[p] || !g_peers[p].addr.sin_port) continue;
        if (g_ss_fan) { seats |= 1u << p; continue; }
        send_peer(p, m, len);
        g_ss_st.pkts++; g_ss_st.bytes += (unsigned)len;
    }
    if (seats) { int k = send_seats(seats, m, len); g_ss_st.pkts += (unsigned)k; g_ss_st.bytes += (unsigned)(k * len); }
}
enum { SS_DYN_MAX = 48, SS_EVQ = 16, SS_EV_SENDS = 6, SS_PEND = 96 };  /* lists in a packet: 100 + 8 + 116 + 16 bytes at most (one length byte) */
/* Pickups (item boxes, rings): what a racer we own took, sent with the racer for SS_EV_SENDS sends; and what the
 * racers owned elsewhere took, until the object's own task has run its "taken" code here. */
typedef struct { uint8_t seq, left; uint16_t kind; uint32_t id; } SsEv;
static SsEv g_ss_ev_out[SS_RACERS][SS_EVQ];
static uint8_t g_ss_ev_seq[SS_RACERS];
static uint8_t g_ss_ev_seen[SS_RACERS][32]; static uint8_t g_ss_ev_seen_n[SS_RACERS];
static struct { uint8_t on, racer; uint16_t kind; uint32_t id, until; } g_ss_pend[SS_PEND];
static int g_ss_pend_n;
static uint32_t g_ss_fin_r[SS_RACERS];  /* the race frame, on its owner's machine, at which the racer finished (0: not yet) */
static uint16_t g_ss_dyn_out[SS_DYN_MAX]; static int g_ss_dyn_n;  /* the racer being sent */
static uint8_t g_ss_took[SS_RACERS];  /* host: this racer was a seat's that left; ours now, the game's CPU drives it */
static void ss_seat_gone(int p, const char* why);
static uint8_t g_ss_host_moved;  /* this race: the host left and this machine counts on the next one (flag 0x20 tells the others) */
static int ss_host_quiet(void) { uint64_t now = platform_now_ns(); return now > g_peers[g_host].last_recv_ns && now - g_peers[g_host].last_recv_ns > 2000000000ull; }
static int ss_header(uint8_t* m, int i, uint32_t r, const GcPad* pad) {
    m[0] = 'S'; m[1] = 'R'; m[2] = M_STATE; m[3] = (uint8_t)g_me; m[4] = (uint8_t)i;
    m[5] = (uint8_t)((pad ? 1 : 0) | (g_ss_took[i] ? 0x40 : 0) | (g_ss_host_moved ? 0x20 : 0)); m[6] = ss_race_id(); m[7] = 0;
    put32(m + 8, r);
    if (pad) pack(pad, m + 12); else memset(m + 12, 0, 8);
    /* a run at "offset" 0xFFFF: the address words whose target changed on this machine since the switch */
    int len = SS_HDR;
    m[len] = 0xFF; m[len + 1] = 0xFF; m[len + 2] = (uint8_t)(g_ss_dyn_n * 2); m[len + 3] = 0;
    len += 4;
    for (int k = 0; k < g_ss_dyn_n; k++) { m[len++] = (uint8_t)g_ss_dyn_out[k]; m[len++] = (uint8_t)(g_ss_dyn_out[k] >> 8); }
    if (g_ss_fin_r[i]) {  /* a run at "offset" 0xFFFE: our race frame at which this racer finished */
        m[len] = 0xFE; m[len + 1] = 0xFF; m[len + 2] = 4; m[len + 3] = 0;
        put32(m + len + 4, g_ss_fin_r[i]);
        len += 8;
    }
    {   /* a run at "offset" 0xFFFD: the objects this racer took lately (number, kind, object) */
        int at = len + 4, n = 0;
        for (int k = 0; k < SS_EVQ; k++) {
            const SsEv* e = &g_ss_ev_out[i][k];
            if (!e->left) continue;
            m[at] = e->seq; m[at + 1] = (uint8_t)e->kind; m[at + 2] = (uint8_t)(e->kind >> 8);
            put32(m + at + 3, e->id);
            at += 7; n++;
        }
        if (n) { m[len] = 0xFD; m[len + 1] = 0xFF; m[len + 2] = (uint8_t)(n * 7); m[len + 3] = 0; len = at; }
    }
    {   /* a run at "offset" 0xFFFC: state our own features keep for this racer outside game memory (the start charge) */
        int shoes_charge_pack(unsigned seat, uint8_t* out);
        int n = shoes_charge_pack((unsigned)i, m + len + 4);
        if (n > 0) { m[len] = 0xFC; m[len + 1] = 0xFF; m[len + 2] = (uint8_t)n; m[len + 3] = 0; len += 4 + n; }
    }
    m[7] = (uint8_t)(len - SS_HDR);  /* the record's bytes follow these lists */
    return len;
}
/* a number in 7-bit pieces, low first (the top bit: more follow) */
static int ss_put_var(uint8_t* m, unsigned v) {
    int n = 0;
    while (v >= 128) { m[n++] = (uint8_t)(v | 128u); v >>= 7; }
    m[n++] = (uint8_t)v;
    return n;
}
static const uint8_t* ss_local_tab(void) {  /* ss_local_only for every offset */
    static uint8_t tab[GAME_PLAYER_SIZE]; static int ready;
    if (!ready) { for (unsigned j = 0; j < GAME_PLAYER_SIZE; j++) tab[j] = (uint8_t)ss_local_only(j); ready = 1; }
    return tab;
}
/* One racer's bytes to every other seat we have an address for.
 * Which bytes (SR_SS_DELTA=0: all that ever changed, every time, as the first version did):
 *  - those that changed in one of the last g_ss_window sends (SR_SS_WINDOW, 3), so a change is still there when one
 *    or two packets in a row are lost;
 *  - a part of the record in turns, so everything that ever changed is sent again within g_ss_refresh sends
 *    (SR_SS_REFRESH, 60): what a longer loss left stale is put right within about a second;
 *  - never the ranges the receiver keeps for itself (ss_local_only).
 * How: whole 4-byte words, as runs of (distance from the end of the run before, length, bytes), the two numbers in
 * 7-bit pieces: two bytes a run in most cases. Every packet can be used by itself. */
static void ss_send_racer(int i, uint32_t r, const GcPad* pad) {
    const uint8_t* cur = ss_racer(i);
    const uint8_t* loc = ss_local_tab();
    uint8_t* mask = g_ss_mask[i];
    uint8_t* since = g_ss_since[i];
    static uint8_t sel[GAME_PLAYER_SIZE];  /* game thread only */
    unsigned span = !g_ss_delta ? GAME_PLAYER_SIZE : g_ss_refresh > 0 ? (GAME_PLAYER_SIZE + (unsigned)g_ss_refresh - 1) / (unsigned)g_ss_refresh : 0;
    unsigned c0 = g_ss_cursor[i], nsel = 0;
    for (unsigned j = 0; j < GAME_PLAYER_SIZE; j++) {
        int changed = cur[j] != g_ss_prev[i][j];
        if (changed) { since[j] = 0; mask[j] = 1; }
        else if (since[j] < 255) since[j]++;
        if (cur[j] != g_ss_base[i][j]) mask[j] = 1;
        unsigned d = j >= c0 ? j - c0 : j + GAME_PLAYER_SIZE - c0;
        sel[j] = mask[j] && !loc[j] && ((int)since[j] < g_ss_window || d < span);
        if (pad) { g_ss_st.changed += (unsigned)changed; g_ss_st.mask += mask[j]; g_ss_hist[j / 4] |= (uint8_t)(changed ? 0x80 : 0); }  /* numbers for our own racer */
    }
    /* whole 4-byte words: a number's bytes belong together. Sent byte by byte, a top byte that never changes here
     * was never sent, and a copy whose own stepping had changed it kept a mix of two numbers. */
    for (unsigned w = 0; w < GAME_PLAYER_SIZE; w += 4) {
        uint8_t any = sel[w] | sel[w + 1] | sel[w + 2] | sel[w + 3];
        sel[w] = sel[w + 1] = sel[w + 2] = sel[w + 3] = any;
        nsel += any ? 4u : 0u;
        if (pad && (g_ss_hist[w / 4] & 0x80)) g_ss_hist[w / 4] = (uint8_t)((g_ss_hist[w / 4] & 0x7F) < 0x7F ? (g_ss_hist[w / 4] & 0x7F) + 1 : 0x7F);
    }
    g_ss_cursor[i] = (uint16_t)((c0 + span) % GAME_PLAYER_SIZE);
    memcpy(g_ss_prev[i], cur, GAME_PLAYER_SIZE);
    g_ss_dyn_n = 0;
    for (unsigned w = 0; w < GAME_PLAYER_SIZE && g_ss_dyn_n < SS_DYN_MAX; w += 4) {
        if (!(mask[w] | mask[w + 1] | mask[w + 2] | mask[w + 3])) continue;
        uint32_t v = ss_be32(cur + w);
        if (ss_addr_kind(v) == 2 && !ss_same_since_switch(v)) g_ss_dyn_out[g_ss_dyn_n++] = (uint16_t)w;
    }
    uint8_t m[SS_PKT];
    int len = ss_header(m, i, r, pad);
    unsigned pos = 0, runs = 0;  /* pos: where the run before ended, in this packet */
    for (unsigned j = 0; j < GAME_PLAYER_SIZE;) {
        while (j < GAME_PLAYER_SIZE && !sel[j]) j++;
        if (j >= GAME_PLAYER_SIZE) break;
        unsigned end = j + 1;
        while (end < GAME_PLAYER_SIZE && sel[end]) end++;
        while (j < end) {
            if (SS_PKT - len < 8) { ss_flush(m, len); len = ss_header(m, i, r, pad); pos = 0; }
            unsigned room = (unsigned)(SS_PKT - len - 4), take = end - j < room ? end - j : room;
            len += ss_put_var(m + len, j - pos);
            len += ss_put_var(m + len, take);
            memcpy(m + len, cur + j, take);
            len += (int)take; j += take; pos = j; runs++;
        }
    }
    ss_flush(m, len);  /* the last one; with nothing to send, the frame number and the controller alone */
    for (int k = 0; k < SS_EVQ; k++) if (g_ss_ev_out[i][k].left) g_ss_ev_out[i][k].left--;
    if (pad) { g_ss_st.sel += nsel; g_ss_st.runs += runs; g_ss_st.sends++; }
}

/* net_handle: a racer's bytes from the seat that owns it */
static void ss_handle(int p, const uint8_t* m, int len) {
    if (!g_ss_on || len < SS_HDR || m[3] != p || m[4] >= SS_RACERS || m[6] != ss_race_id()) return;  /* before our switch: the next frame's packets repeat it all */
    int i = m[4];
    g_ss_at[p] = (uint8_t)(m[6] + 1);  /* it is in this race (ss_start_wait) */
    /* another seat has already gone on without our host (flag 0x20), and our host has been quiet for two seconds:
     * its goodbye did not reach us. (A host we still hear is fine for us: that seat's own line to it broke.) */
    if ((m[5] & 0x20) && !g_is_host && p != g_host && ss_host_quiet()) ss_host_gone("is gone for the others");
    if (g_ss_owner[i] != p) {
        /* the host drives the racer of a seat that left (flag 0x40): its owner from the first such packet */
        if (p != g_host || !(m[5] & 0x40) || g_ss_owner[i] == g_me) return;
        ss_seat_gone(g_ss_owner[i], "the host says");
    }
    uint32_t r = get32(m + 8);
    if (!g_ss_playing) {  /* as it arrives */
        if (g_ss_test_loss) {
            static uint32_t rng = 0x9E3779B9u;
            rng = rng * 1664525u + 1013904223u;
            if ((int)((rng >> 8) % 100u) < g_ss_test_loss) return;
        }
        if ((m[5] & 1) && r > g_ss_peer_r[p] && r - g_ss_r + 600u <= 1200u) {  /* a race frame far from ours is no clock (the number is another machine's) */
            g_ss_peer_r[p] = r; g_ss_peer_ns[p] = platform_now_ns();
            if (g_ss_step_ns) {  /* its race frame against ours at this moment (ours counts on between two steps) */
                double part = (double)(g_ss_peer_ns[p] - g_ss_step_ns) * 60e-9;
                g_ss_lead_s[p][g_ss_lead_n[p]++ % SS_LEADW] = (float)((double)r - ((double)g_ss_r + (part < 3.0 ? part : 3.0)));
            }
            int o = (int)((int32_t)g_ss_r - (int32_t)r);
            g_ss_off[p][g_ss_off_n[p]++ % SS_OFFW] = (int8_t)(o < -8 ? -8 : o > 100 ? 100 : o);
        }
        if (g_ss_buf && len <= SS_PKT && (int32_t)(r + (uint32_t)g_ss_d[p] - g_ss_r) > 0) {  /* not its turn yet */
            for (int k = 0; k < SS_Q; k++) {
                if (g_ss_q[i][k].on) continue;
                g_ss_q[i][k].on = 1; g_ss_q[i][k].r = r; g_ss_q[i][k].p = (uint8_t)p; g_ss_q[i][k].len = (uint16_t)len;
                memcpy(g_ss_q[i][k].m, m, (size_t)len);
                return;
            }
            g_ss_bufst.full++;
            /* no room: the oldest one waiting is used now and this one takes its place. Using this one now made the racer
             * jump to its newest frame, stand there until the rest had caught up, and jump again. */
            int old = -1;
            for (int k = 0; k < SS_Q && !g_ss_oldbuf; k++) if (old < 0 || g_ss_q[i][k].r < g_ss_q[i][old].r) old = k;
            if (old >= 0 && g_ss_q[i][old].r < r) {
                g_ss_playing = 1;
                ss_handle(g_ss_q[i][old].p, g_ss_q[i][old].m, g_ss_q[i][old].len);
                g_ss_playing = 0;
                g_ss_q[i][old].r = r; g_ss_q[i][old].p = (uint8_t)p; g_ss_q[i][old].len = (uint16_t)len;
                memcpy(g_ss_q[i][old].m, m, (size_t)len);
                return;
            }
        } else if (g_ss_buf && (int32_t)(r + (uint32_t)g_ss_d[p] - g_ss_r) < 0) g_ss_bufst.late++;
    }
    g_ss_st.recv++;
    if (r < g_ss_rframe[i]) { g_ss_st.stale++; return; }  /* an older frame arriving late */
    if (r > g_ss_rframe[i]) {
        static int gap_on = -1;
        if (gap_on < 0) gap_on = getenv("SR_TEST_NOGAPFIX") == NULL;
        const uint32_t pace = (uint32_t)ss_rate(ss_racer_index(racer_for_port(p)) == i), missed = (r - g_ss_rframe[i]) / pace;
        if (g_ss_new_owner[i]) g_ss_new_owner[i] = 0;
        else if (gap_on && g_ss_delta && g_ss_refresh > 0 && missed > (uint32_t)g_ss_window) {
            static unsigned said;
            if (!g_ss_heal[i] && said++ < 40) rt_log("[ss] r=%u: racer %d: %u of its owner's sends are missing: only its place is taken until all of it has come again", g_ss_r, i + 1, missed - 1);
            g_ss_heal[i] = r + pace * (uint32_t)(g_ss_refresh + 1);
        } else if (g_ss_heal[i] && r >= g_ss_heal[i]) g_ss_heal[i] = 0;
        g_ss_rframe[i] = r; g_ss_fresh[i] = 1;
        if (m[5] & 1) {
            unpack(m + 12, &g_ss_pad[p]);
            g_ss_pad[p].buttons &= (uint16_t)~(PAD_LOADED_MASK | PAD_SEAT_LEFT | PAD_SEAT_CPU);  /* lockstep's own bits: never from a racer packet */
        }
    }
    int lists = SS_HDR + m[7];  /* the two lists (below), then the record's runs */
    if (lists > len) return;
    for (int at = SS_HDR; at + 4 <= lists;) {
        unsigned off = (unsigned)m[at] | (unsigned)m[at + 1] << 8, n = (unsigned)m[at + 2] | (unsigned)m[at + 3] << 8;
        at += 4;
        if (at + (int)n > lists) return;
        if (off == 0xFFFFu) {  /* the owner's list of address words it cannot vouch for */
            memset(g_ss_dyn[i], 0, sizeof g_ss_dyn[i]);
            for (unsigned k = 0; k + 1 < n; k += 2) {
                unsigned w = (unsigned)m[at + k] | (unsigned)m[at + k + 1] << 8;
                if (w < GAME_PLAYER_SIZE) g_ss_dyn[i][w / 4] = 1;
            }
        } else if (off == 0xFFFEu) {  /* the owner's race frame at this racer's finish */
            if (n >= 4) g_ss_fin_r[i] = get32(m + at);
        } else if (off == 0xFFFCu) {  /* our own features' state for this racer (shoes_gear.c) */
            void shoes_charge_unpack(unsigned seat, const uint8_t* in, int n);
            if (r >= g_ss_rframe[i]) shoes_charge_unpack((unsigned)i, m + at, (int)n);
        } else if (off == 0xFFFDu) {  /* the objects it took lately: each one once */
            for (unsigned k = 0; k + 7 <= n; k += 7) {
                uint8_t seq = m[at + k];
                int known = 0;
                for (int q = 0; q < 32 && q < g_ss_ev_seen_n[i]; q++) known |= g_ss_ev_seen[i][q] == seq;
                if (known) continue;
                g_ss_ev_seen[i][g_ss_ev_seen_n[i] % 32] = seq;
                if (g_ss_ev_seen_n[i] < 64) g_ss_ev_seen_n[i]++; else g_ss_ev_seen_n[i] = 32 + (g_ss_ev_seen_n[i] + 1) % 32;
                for (int q = 0; q < SS_PEND; q++) {
                    if (g_ss_pend[q].on) continue;
                    g_ss_pend[q].on = 1; g_ss_pend[q].racer = (uint8_t)i;
                    g_ss_pend[q].kind = (uint16_t)(m[at + k + 1] | m[at + k + 2] << 8);
                    g_ss_pend[q].id = get32(m + at + k + 3);
                    g_ss_pend[q].until = g_ss_r + 180;
                    g_ss_pend_n++;
                    break;
                }
            }
        }
        at += (int)n;
    }
    unsigned pos = 0;
    for (int at = lists; at < len;) {
        unsigned v[2];
        for (int k = 0; k < 2; k++) {
            unsigned x = 0; int shift = 0;
            for (;;) {
                if (at >= len || shift > 14) return;
                uint8_t b = m[at++];
                x |= (unsigned)(b & 127u) << shift;
                if (!(b & 128u)) break;
                shift += 7;
            }
            v[k] = x;
        }
        pos += v[0];
        if (pos + v[1] > GAME_PLAYER_SIZE || at + (int)v[1] > len) return;
        memcpy(g_ss_remote[i] + pos, m + at, v[1]);
        memset(g_ss_got[i] + pos, 1, v[1]);
        at += (int)v[1]; pos += v[1];
    }
}

/* each frame, before the copies are made: every seat's D, the packets whose turn it is, and how evenly the other
 * racers' frames came (the summary) */
static void ss_playout(uint32_t r) {
    for (int p = 0; p < g_players && p < MAXP; p++) {
        unsigned n = g_ss_off_n[p] < SS_OFFW ? g_ss_off_n[p] : SS_OFFW;
        if (p == g_me || n < 20) continue;
        int8_t t[SS_OFFW];
        memcpy(t, g_ss_off[p], n);
        for (unsigned a = 1; a < n; a++) for (unsigned b = a; b > 0 && t[b] < t[b - 1]; b--) { int8_t x = t[b]; t[b] = t[b - 1]; t[b - 1] = x; }
        int want = t[n - 1 - n / 30], cap = t[n / 2] + 6;  /* all but the latest 3 % of them; not far above the usual one */
        if (want > cap) want = cap;
        if (want < 0) want = 0;
        if (want > g_ss_d[p]) { g_ss_d[p] = want; g_ss_d_calm[p] = 0; }
        /* down slowly, a frame after 3 calm seconds; well above what the last two seconds needed (one long hitch of
         * that machine: 11 frames where 4 would do, for 20 s) a frame every 45 frames */
        /* far above it (that machine stood for a second or two and has caught up): an eighth of the rest each frame, so
         * the racers run fast for about half a second. At a frame every 45 it stayed over a second behind for a
         * minute, with more packets waiting than there is room for (player report, LAN, 2026-12-26) */
        else if (g_ss_d[p] - want >= 8 && !g_ss_oldbuf) { g_ss_d[p] -= (g_ss_d[p] - want + 7) / 8; g_ss_d_calm[p] = 0; }
        else if (want < g_ss_d[p] && ++g_ss_d_calm[p] >= (g_ss_d[p] - want >= 2 ? 45u : 180u)) { g_ss_d[p]--; g_ss_d_calm[p] = 0; }
        else if (want == g_ss_d[p]) g_ss_d_calm[p] = 0;
    }
    g_ss_playing = 1;
    for (int i = 0; g_ss_buf && i < SS_RACERS; i++) {
        for (;;) {
            int best = -1;
            for (int k = 0; k < SS_Q; k++) {
                if (!g_ss_q[i][k].on || (int32_t)(g_ss_q[i][k].r + (uint32_t)g_ss_d[g_ss_q[i][k].p] - r) > 0) continue;
                if (best < 0 || g_ss_q[i][k].r < g_ss_q[i][best].r) best = k;
            }
            if (best < 0) break;
            g_ss_q[i][best].on = 0;
            ss_handle(g_ss_q[i][best].p, g_ss_q[i][best].m, g_ss_q[i][best].len);
        }
    }
    g_ss_playing = 0;
    for (int i = 0; i < ss_racer_count(); i++) {
        if (g_ss_owner[i] == g_me || !g_ss_rframe[i]) continue;
        uint32_t adv = g_ss_seen_r[i] ? g_ss_rframe[i] - g_ss_seen_r[i] : 1;
        if (adv == 1) g_ss_bufst.one++;
        else if (!adv) g_ss_bufst.none++;
        else { g_ss_bufst.jump++; if (adv > g_ss_bufst.jump_max) g_ss_bufst.jump_max = adv; }
        if (adv) {  /* how old the owner's frame is as it is first used */
            int age = (int)((int32_t)r - (int32_t)g_ss_rframe[i]);
            if (!g_ss_bufst.age_n || age < g_ss_bufst.age_lo) g_ss_bufst.age_lo = age;
            if (!g_ss_bufst.age_n || age > g_ss_bufst.age_hi) g_ss_bufst.age_hi = age;
            g_ss_bufst.age_n++; g_ss_bufst.age_sum += (unsigned)(age < 0 ? 0 : age);
        }
        g_ss_seen_r[i] = g_ss_rframe[i];
    }
}

/* the newest received bytes of a racer owned elsewhere, over the live racer */
static void ss_apply(int i, uint32_t r) {
    if (!g_ss_rframe[i]) return;
    if (g_ss_hold_until[i]) {  /* we hit this racer: our copy reacts by itself until its owner's packets are from after the hit */
        int past = g_ss_hold_need[i] != 0xFFFFFFFFu && g_ss_rframe[i] > g_ss_hold_need[i];  /* the packet of that very frame was made before the hit ran */
        if (!past && r < g_ss_hold_until[i]) return;
        rt_log("[sshit] r=%u: racer %d's copy follows its owner again (%s)", r, i + 1, past ? "its packets are from after the hit" : "time ran out");
        g_ss_hold_until[i] = 0;
    }
    uint8_t* live = ss_racer(i);
    const uint8_t* rem = g_ss_remote[i];
    uint32_t age = r > g_ss_rframe[i] ? r - g_ss_rframe[i] : 0;
    if (r < g_ss_rframe[i]) g_ss_st.late++;  /* the sender is ahead of us in race frames */
    g_ss_st.age_sum += age; g_ss_st.age_n++;
    if (age > g_ss_st.age_max) g_ss_st.age_max = age;
    float pos[3];
    for (int k = 0; k < 3; k++) pos[k] = ss_bef(rem + SS_POS + k * 4);
    if (g_ss_fresh[i]) {
        if (g_ss_lastpos_r[i] && g_ss_rframe[i] > g_ss_lastpos_r[i])
            for (int k = 0; k < 3; k++) g_ss_vel[i][k] = (pos[k] - g_ss_lastpos[i][k]) / (float)(g_ss_rframe[i] - g_ss_lastpos_r[i]);
        memcpy(g_ss_lastpos[i], pos, sizeof pos); g_ss_lastpos_r[i] = g_ss_rframe[i];
        /* how far our own stepping of this racer was from where its owner had it (the game's physics as the guess) */
        double d = 0;
        for (int k = 0; k < 3; k++) { double e = ss_bef(live + SS_POS + k * 4) - pos[k] - (g_ss_extrap ? g_ss_vel[i][k] * (float)age : 0); d += e * e; }
        d = sqrt(d);
        g_ss_st.err_sum += d; g_ss_st.err_n++;
        if (d > g_ss_st.err_max) g_ss_st.err_max = d;
    }
    /* pass 1: which words can be taken. An address is taken when it means the same on both machines (above). If the
     * owner's racer holds on to something we cannot refer to and ours holds nothing there, its state cannot be made
     * true here (a state's routine would follow an address we do not have: the crash of 2026-12-21, a CPU racer in a
     * spin section on its owner's machine only): then only its place and heading are taken, and the game here keeps
     * stepping it by itself. */
    /* Words the owner has never sent are taken too (SR_SS_GOTONLY=1: not, as before 2026-12-22). The owner sends
     * every word that ever differed from the baseline, so a word it never sent still holds the baseline there,
     * and `rem` (baseline + what came) is the owner's record. A word that only this machine changed on its copy
     * (its own run of the finish chose another goal animation, a touch that never happened on the owner's
     * machine) used to stay for good, next to the owner's state for everything else: a state routine then
     * indexed its tables with a mix of both (crash in the racer's state routine after a finish, seen twice). */
    static int got_only = -1;
    if (got_only < 0) got_only = getenv("SR_SS_GOTONLY") != NULL;
    static uint8_t take[GAME_PLAYER_SIZE / 4];
    int elsewhere = 0; unsigned ew = 0; uint32_t ev = 0;
    for (unsigned w = 0; w < GAME_PLAYER_SIZE; w += 4) {
        take[w / 4] = 0;
        int got = g_ss_got[i][w] | g_ss_got[i][w + 1] | g_ss_got[i][w + 2] | g_ss_got[i][w + 3];
        if (!got && got_only) continue;
        uint32_t rv = ss_be32(rem + w), lv = ss_be32(live + w);
        if (rv == lv) { g_ss_here[i][w / 4] = 0; continue; }
        if (!got) {
            /* Changed here, and its owner has never sent it: only frames of the owner from AFTER the change can say
             * that the change is wrong. The copy runs the same game, so at a moment every racer changes (GO) it
             * changes the word at the same race frame as its owner, whose packet with it is still on its way (the
             * line's delay, the playout buffer's wait). Setting it back in between put start-of-race values into a
             * racer that had just started (a crash at GO with the buffer on a shaky line, fn 818C07DC). */
            if (!g_ss_here[i][w / 4]) g_ss_here[i][w / 4] = r;
            if (g_ss_rframe[i] <= g_ss_here[i][w / 4] + 1) continue;
            g_ss_st.back++;
            static uint8_t said_w[GAME_PLAYER_SIZE / 4]; static unsigned said;
            if (!said_w[w / 4] && said < 60) {
                said_w[w / 4] = 1; said++;
                rt_log("[ss] r=%u: racer %d +0x%03X was changed here only (%08X; its owner never sent it, baseline %08X): set back", r, i + 1, w, lv, rv);
            }
        }
        int loc = ss_local_only(w) + ss_local_only(w + 1) + ss_local_only(w + 2) + ss_local_only(w + 3);
        if (loc == 4) continue;
        if (loc) { take[w / 4] = 2; continue; }  /* bytes of different kinds share the word (never an address): byte by byte */
        int kr = ss_addr_kind(rv), kl = ss_addr_kind(lv), ok = 1;
        if (kr == 2) ok = !g_ss_dyn[i][w / 4] && ss_same_since_switch(rv);
        else if (kl == 2 && kr == 0) ok = ss_same_since_switch(lv);  /* ours points at something made here: it stays */
        if (ok) { take[w / 4] = 1; continue; }
        g_ss_st.ptr_skips++;
        if (kr == 2 && kl != 2 && !elsewhere) { elsewhere = 1; ew = w; ev = rv; }
        if (!g_ss_ptr_seen[i][w / 4]) {
            g_ss_ptr_seen[i][w / 4] = 1;
            rt_log("[ss] racer %d +0x%03X holds an address only one machine has (ours %08X, theirs %08X): left alone", i + 1, w, lv, rv);
        }
    }
    if (elsewhere != g_ss_elsewhere[i]) {
        g_ss_elsewhere[i] = (uint8_t)elsewhere;
        static unsigned said;
        if (said++ < 40)
            rt_log(elsewhere ? "[ss] r=%u: racer %d holds on to something only its owner has (+0x%03X = %08X): only its place is taken"
                             : "[ss] r=%u: racer %d is taken whole again", r, i + 1, ew, ev);
    }
    g_ss_st.elsewhere += (unsigned)elsewhere;
    /* pass 2 */
    for (unsigned w = 0; w < GAME_PLAYER_SIZE; w += 4) {
        if (!take[w / 4] || ((elsewhere || g_ss_heal[i]) && (w < SS_POS || w >= SS_POS + 0x2Cu))) continue;
        if (take[w / 4] == 2) { for (unsigned b = w; b < w + 4; b++) if ((g_ss_got[i][b] || !got_only) && !ss_local_only(b)) live[b] = rem[b]; }
        else memcpy(live + w, rem + w, 4);
    }
    if (g_ss_extrap && age)
        for (int k = 0; k < 3; k++) ss_putf(live + SS_POS + k * 4, pos[k] + g_ss_vel[i][k] * (float)age);
    g_ss_fresh[i] = 0;
    g_ss_st.applied++;
}

static void ss_report(uint32_t f, uint32_t r) {
    {
        static int shots[8], nshots = -1;
        if (nshots < 0) {
            nshots = 0;
            for (const char* e = getenv("SR_SS_SHOT"); e && *e && nshots < 8; ) {
                char* end; shots[nshots++] = (int)strtol(e, &end, 10);
                e = *end == ',' ? end + 1 : NULL;
            }
        }
        for (int i = 0; i < nshots; i++)
            if ((int)r == shots[i]) {
                void overlay_request_screenshot(void);
                overlay_request_screenshot();
                char t[160] = ""; int n = 0;
                for (int p = 0; p < g_players && n < (int)sizeof t - 40; p++) {
                    uint32_t q = racer_for_port(p);
                    if (q) n += snprintf(t + n, sizeof t - (size_t)n, " seat %d state %u clip %u/%u flags %08X;", p + 1, ld8(q + 0x1034u), ld32(q + 0x760u), ld32(q + 0x764u), ld32(q + 0xA28u));
                }
                rt_log("[ss] picture at race frame %u:%s", r, t);
            }
    }
    if (r % 30 == 0) {
        int n = ss_racer_count();
        for (int i = 0; i < n; i++) {
            const uint8_t* q = ss_racer(i);
            rt_log("[sspos] r=%u racer=%d own=%d lap=%d x=%.2f y=%.2f z=%.2f", r, i + 1, g_ss_owner[i] == g_me,
                   q[0x102A], ss_bef(q + SS_POS), ss_bef(q + SS_POS + 4), ss_bef(q + SS_POS + 8));
        }
    }
    if (++g_ss_st.frames < (unsigned)g_ss_log) return;
    unsigned n = g_ss_st.frames, own = 0;
    for (int i = 0; i < ss_racer_count(); i++) own += g_ss_owner[i] == g_me;
    double mine = g_ss_st.sends ? (double)g_ss_st.sends : 1.0;
    rt_log("[ss] frame %u (race frame %u): sent %.1f packets, %.0f bytes a frame (%u racers; our own: %.0f bytes ever changed, %.0f changed "
           "per send, %.0f sent in %.0f runs, %.1f sends a frame); received %.1f packets a frame (%u older ones dropped); age of the others' racers %.2f frames "
           "(most %u, %u ahead of us); our guess was off by %.2f units (most %.2f); %u address words left alone, %u racer-frames place only; %u frames at catch-up pace",
           f, r, (double)g_ss_st.pkts / n, (double)g_ss_st.bytes / n, own, (double)g_ss_st.mask / mine,
           (double)g_ss_st.changed / mine, (double)g_ss_st.sel / mine, (double)g_ss_st.runs / mine, (double)g_ss_st.sends / n,
           (double)g_ss_st.recv / n, g_ss_st.stale,
           g_ss_st.age_n ? g_ss_st.age_sum / g_ss_st.age_n : 0, g_ss_st.age_max, g_ss_st.late,
           g_ss_st.err_n ? g_ss_st.err_sum / g_ss_st.err_n : 0, g_ss_st.err_max, g_ss_st.ptr_skips, g_ss_st.elsewhere, g_ss_fast);
    if (getenv("SR_SS_HIST") && g_ss_st.sends >= 100) {  /* which words of our own racer change in most sends */
        char line[900] = ""; int at = 0; unsigned words = 0, need = g_ss_st.sends > 250 ? 100 : g_ss_st.sends * 2 / 5;
        const uint8_t* loc = ss_local_tab();
        for (unsigned w = 0; w < GAME_PLAYER_SIZE / 4;) {
            if ((g_ss_hist[w] & 0x7F) < need || loc[w * 4]) { w++; continue; }
            unsigned e = w;
            while (e < GAME_PLAYER_SIZE / 4 && (g_ss_hist[e] & 0x7F) >= need && !loc[e * 4]) e++;
            words += e - w;
            if (at < (int)sizeof line - 16) at += snprintf(line + at, sizeof line - (size_t)at, " %03X-%03X", w * 4, e * 4);
            w = e;
        }
        rt_log("[sshist] r=%u: %u words of our own racer changed in most sends:%s", r, words, line);
    }
    if (g_ss_bump_n.sent | g_ss_bump_n.local | g_ss_bump_n.skipped | g_ss_bump_n.got | g_ss_bump_n.applied)
        rt_log("[ssbump] r=%u: frames of pushing since the last summary: our racers pushed racers of other machines %u (told them), "
               "racers of other machines would have pushed ours here %u (not worked out here), pushes other machines told us of %u, "
               "of which happened %u; pushes on our racers worked out here %u", r, g_ss_bump_n.sent, g_ss_bump_n.skipped,
               g_ss_bump_n.got, g_ss_bump_n.applied, g_ss_bump_n.local);
    memset(&g_ss_bump_n, 0, sizeof g_ss_bump_n);
    memset(g_ss_hist, 0, sizeof g_ss_hist);
    {
        char t[96]; int n = 0;
        t[0] = 0;
        for (int p = 0; p < g_players && p < MAXP; p++) if (p != g_me && !g_gone[p]) n += snprintf(t + n, sizeof t - (size_t)n, " %d:%d", p + 1, g_ss_d[p]);
        unsigned all = g_ss_bufst.one + g_ss_bufst.none + g_ss_bufst.jump;
        rt_log("[ssbuf] r=%u: other racers' frames since the last summary: %u came one at a time (%.1f %%), %u frames brought none, "
               "%u brought several (most %u); a frame was %d to %d frames old when first used (%.1f on average); %u packets came "
               "after their turn, %u found no room; frames of waiting for each seat:%s%s",
               r, g_ss_bufst.one, all ? 100.0 * g_ss_bufst.one / all : 0.0, g_ss_bufst.none, g_ss_bufst.jump, g_ss_bufst.jump_max,
               g_ss_bufst.age_lo, g_ss_bufst.age_hi, g_ss_bufst.age_n ? (double)g_ss_bufst.age_sum / g_ss_bufst.age_n : 0.0,
               g_ss_bufst.late, g_ss_bufst.full, t, g_ss_buf ? "" : " (buffer off)");
        memset(&g_ss_bufst, 0, sizeof g_ss_bufst);
    }
    if (g_ss_skipped || g_ss_pulled || g_ss_own_max)
        rt_log("[sspace] r=%u: pictures left out since the last summary: %u behind our own clock (most %d frames behind), "
               "%u behind another machine", r, g_ss_skipped, (int)g_ss_own_max, g_ss_pulled);
    g_ss_skipped = g_ss_pulled = g_ss_own_max = 0;
    g_ss_fast = 0;
    memset(&g_ss_st, 0, sizeof g_ss_st);
}


/* ---- hits between racers of different machines ---- */
enum { SS_HITQ = 8, SS_SEEN = 16 };
static int g_ss_hits = 1, g_ss_hit_apply;
typedef struct { uint8_t on, att, vic, kind, peer; uint16_t seq; unsigned age; } SsHit;
static SsHit g_ss_out[SS_HITQ], g_ss_in[SS_HITQ];
static uint16_t g_ss_seq;
static struct { uint16_t seq; uint32_t applied_r; uint8_t used; } g_ss_seen[MAXP][SS_SEEN];
static uint32_t g_ss_cool[SS_RACERS][SS_RACERS];  /* [attacker][victim]: repeats are ignored until this race frame */
static uint32_t g_ss_hit_next[SS_RACERS][SS_RACERS];  /* [attacker][victim]: a hit message from its owner is taken again from this race frame */
static int g_ss_test_at = -1, g_ss_test_seat = 2, g_ss_test_vic;  /* SR_SS_TEST_ATTACK=<race frame>,<attacking seat>[,<attacked seat>] */
void f_81896E54(Cpu* c);

static int ss_racer_index(uint32_t racer) {
    if (racer < GAME_PLAYERS || racer >= GAME_PLAYERS + SS_RACERS * GAME_PLAYER_SIZE) return -1;
    return (int)((racer - GAME_PLAYERS) / GAME_PLAYER_SIZE);
}

/* patches.txt 8188B13C, where the collision code calls the attack routine: 1 = do not run it on this machine */
int ss_hit_gate(uint32_t att, uint32_t vic, uint32_t kind) {
    if (!g_ss_on || g_ss_hit_apply || kind == 0 || kind == 2) return 0;  /* the routine itself does nothing for kinds 0 and 2 */
    int a = ss_racer_index(att), v = ss_racer_index(vic);
    if (a < 0 || v < 0) return 0;
    int ours_a = g_ss_owner[a] == g_me, ours_v = g_ss_owner[v] == g_me;
    if (ours_a && ours_v) return 0;
    uint32_t r = g_ss_r;
    if (!g_ss_hits) {
        if (r >= g_ss_cool[a][v]) {
            g_ss_cool[a][v] = r + 120;
            rt_log("[sshit] r=%u: racer %d hits racer %d here (attacker %s, victim %s); hit messages are off", r, a + 1, v + 1,
                   ours_a ? "ours" : "not ours", ours_v ? "ours" : "not ours");
        }
        return 0;
    }
    if (!ours_a) {  /* its owner decides */
        if (r >= g_ss_cool[a][v]) {
            g_ss_cool[a][v] = r + 120;
            rt_log("[sshit] r=%u: racer %d touches racer %d here; not run, racer %d's machine decides", r, a + 1, v + 1, a + 1);
        }
        return 1;
    }
    if (r < g_ss_cool[a][v]) return 1;
    g_ss_cool[a][v] = r + 120;
    int k = 0;
    while (k < SS_HITQ && g_ss_out[k].on) k++;
    if (k == SS_HITQ) k = 0;
    g_ss_out[k] = (SsHit){1, (uint8_t)a, (uint8_t)v, (uint8_t)kind, (uint8_t)g_ss_owner[v], ++g_ss_seq, 0};
    g_ss_hold_until[v] = r + 90; g_ss_hold_need[v] = 0xFFFFFFFFu;
    rt_log("[sshit] r=%u: our racer %d hits racer %d (kind %u): told seat %d (message %u)", r, a + 1, v + 1, kind, g_ss_owner[v] + 1, g_ss_seq);
    return 0;
}

static void ss_hit_ack(int p, uint16_t seq, uint32_t applied_r) {
    uint8_t m[12] = {'S', 'R', M_HITACK, (uint8_t)g_me, (uint8_t)seq, (uint8_t)(seq >> 8), 0, 0};
    put32(m + 8, applied_r);
    send_peer(p, m, sizeof m);
}

/* patches.txt 81816298 (the racer's step fn 81815C2C, racer r29, right after its collision pass: where the game's own
 * hits happen): a hit another machine reported on a racer we own happens now, through the game's own routine */
static int g_ss_test_force;
static int g_ss_call_fn; static float g_ss_call_f[2];  /* ss_call_game: f1 and f2 for the next call */
static void ss_call_game(Cpu* c, uint32_t sp, void (*fn)(Cpu*), uint32_t a, uint32_t b, uint32_t k) {
    static Cpu saved;  /* game thread only */
    saved = *c;
    c->r[1] = (sp - 0x400u) & ~15u;  /* below the caller's live frame */
    c->r[3] = a; c->r[4] = b; c->r[5] = k;
    for (int q = 0; q < g_ss_call_fn; q++) c->f[1 + q].ps0 = c->f[1 + q].ps1 = (double)g_ss_call_f[q];
    g_ss_call_fn = 0;
    c->lr = 0;
    fn(c);
    *c = saved;
}
static void ss_call_attack(Cpu* c, uint32_t sp, uint32_t att, uint32_t vic, uint32_t kind) {
    ss_call_game(c, sp, f_81896E54, att, vic, kind);
}
static void ss_finish_tick(Cpu* c, uint32_t sp, uint32_t racer, int i);
static void ss_bump_tick(Cpu* c, uint32_t sp, uint32_t racer, int i);
void ss_hit_tick(Cpu* c, uint32_t sp, uint32_t racer) {
    if (!g_ss_on) return;
    int v = ss_racer_index(racer);
    if (v >= 0) ss_finish_tick(c, sp, racer, v);
    if (v >= 0) ss_bump_tick(c, sp, racer, v);
    if (g_ss_test_force && racer == racer_for_port(g_me)) {  /* SR_SS_TEST_ATTACK: as if the collision code had found the hit */
        g_ss_test_force = 0;
        for (int p = 0; p < g_players; p++) {
            uint32_t other = p == g_me || (g_ss_test_vic && p != g_ss_test_vic - 1) ? 0 : racer_for_port(p);
            if (!other) continue;
            int skip = ss_hit_gate(racer, other, 1);
            rt_log("[sshit] r=%u: test: our racer %d attacks racer %d through the game's routine%s", g_ss_r, v + 1, ss_racer_index(other) + 1, skip ? " (not run)" : "");
            if (!skip) ss_call_attack(c, sp, racer, other, 1);
            break;
        }
    }
    for (int k = 0; k < SS_HITQ; k++) {
        SsHit* e = &g_ss_in[k];
        if (!e->on || e->vic != v) continue;
        e->on = 0;
        unsigned before = ld8(racer + 0x1034u);
        g_ss_hit_apply = 1;
        ss_call_attack(c, sp, GAME_PLAYERS + e->att * GAME_PLAYER_SIZE, racer, e->kind);
        g_ss_hit_apply = 0;
        for (int i = 0; i < SS_SEEN; i++)
            if (g_ss_seen[e->peer][i].used && g_ss_seen[e->peer][i].seq == e->seq) g_ss_seen[e->peer][i].applied_r = g_ss_r;
        ss_hit_ack(e->peer, e->seq, g_ss_r);
        rt_log("[sshit] r=%u: racer %d's hit on our racer %d happens now (message %u from seat %d; state %u -> %u)", g_ss_r,
               e->att + 1, v + 1, e->seq, e->peer + 1, before, ld8(racer + 0x1034u));
    }
}

/* net_handle: M_HIT (seat, seq u16, attacker, victim, kind, 0, 0, 0, race frame) and M_HITACK (seat, seq u16, 0, 0, the
 * victim's race frame when the hit happened) */
static void ss_hit_handle(int p, const uint8_t* m, int len) {
    if (!g_ss_on || m[3] != p) return;
    {   /* SR_SS_TEST_DROP=<n> (tests): the first n hit messages and confirmations that arrive are lost */
        static int drop = -1;
        if (drop < 0) drop = getenv("SR_SS_TEST_DROP") ? atoi(getenv("SR_SS_TEST_DROP")) : 0;
        if (drop > 0) { drop--; rt_log("[sshit] r=%u: test: a hit %s from seat %d is dropped", g_ss_r, m[2] == M_HIT ? "message" : "confirmation", p + 1); return; }
    }
    uint16_t seq = (uint16_t)(m[4] | m[5] << 8);
    if (m[2] == M_HITACK) {
        if (len < 12) return;
        for (int k = 0; k < SS_HITQ; k++) {
            SsHit* e = &g_ss_out[k];
            if (!e->on || e->peer != p || e->seq != seq) continue;
            e->on = 0;
            g_ss_hold_need[e->vic] = get32(m + 8);
            rt_log("[sshit] r=%u: seat %d confirms the hit on racer %d (message %u, after %u frames; it happened at its race frame %u)",
                   g_ss_r, p + 1, e->vic + 1, seq, e->age, get32(m + 8));
        }
        return;
    }
    if (len < 16 || m[6] >= SS_RACERS || m[7] >= SS_RACERS || g_ss_owner[m[6]] != p || g_ss_owner[m[7]] != g_me) return;
    int free_slot = -1;
    for (int i = 0; i < SS_SEEN; i++) {
        if (g_ss_seen[p][i].used && g_ss_seen[p][i].seq == seq) {  /* a repeat: answer again once it has happened */
            if (g_ss_seen[p][i].applied_r) ss_hit_ack(p, seq, g_ss_seen[p][i].applied_r);
            return;
        }
        if (!g_ss_seen[p][i].used && free_slot < 0) free_slot = i;
    }
    if (m[8] == 0 || m[8] == 2) return;  /* kinds the game's routine does nothing for: never sent (ss_hit_gate) */
    if (g_ss_r < g_ss_hit_next[m[6]][m[7]]) return;  /* a machine sends one hit of a racer on another in 120 frames */
    int k = 0;
    while (k < SS_HITQ && g_ss_in[k].on) k++;
    if (k == SS_HITQ) return;  /* no room: not marked as seen, so its repeat is taken */
    g_ss_hit_next[m[6]][m[7]] = g_ss_r + 60;
    if (free_slot < 0) free_slot = seq % SS_SEEN;
    g_ss_seen[p][free_slot].used = 1; g_ss_seen[p][free_slot].seq = seq; g_ss_seen[p][free_slot].applied_r = 0;
    g_ss_in[k] = (SsHit){1, m[6], m[7], m[8], (uint8_t)p, seq, 0};
    rt_log("[sshit] r=%u: seat %d says its racer %d hit our racer %d at its race frame %u (message %u)", g_ss_r, p + 1, m[6] + 1, m[7] + 1,
           get32(m + 12), seq);
}

/* once a frame: unanswered hit messages again; the test attack; the players' racers' states around it */
static void ss_hit_frame(uint32_t r, GcPad* local) {
    for (int k = 0; k < SS_HITQ; k++) {
        SsHit* e = &g_ss_out[k];
        if (!e->on) continue;
        if (e->age++ > 180) { e->on = 0; rt_log("[sshit] r=%u: message %u was never confirmed", r, e->seq); continue; }
        uint8_t m[16] = {'S', 'R', M_HIT, (uint8_t)g_me, (uint8_t)e->seq, (uint8_t)(e->seq >> 8), e->att, e->vic, e->kind, 0, 0, 0};
        put32(m + 12, r);
        e->peer = (uint8_t)g_ss_owner[e->vic];  /* the racer's owner now (a seat that left: the host) */
        if (e->peer == g_me) { e->on = 0; continue; }
        send_peer(e->peer, m, sizeof m);
    }
    static int bump_test;
    if (g_ss_test_at < 0) {
        const char* t = getenv("SR_SS_TEST_ATTACK");
        if (!t && (t = getenv("SR_SS_TEST_BUMP")) != NULL) bump_test = 1;
        g_ss_test_at = t ? atoi(t) : 0;
        if (t && strchr(t, ',')) { g_ss_test_seat = atoi(strchr(t, ',') + 1); if (strchr(strchr(t, ',') + 1, ',')) g_ss_test_vic = atoi(strchr(strchr(t, ',') + 1, ',') + 1); }
        if (getenv("SR_SS_HITS")) g_ss_hits = atoi(getenv("SR_SS_HITS"));
    }
    uint32_t t0 = (uint32_t)g_ss_test_at;
    int mine = -1, other = -1;
    for (int i = 0; i < SS_RACERS; i++) {
        uint32_t racer = GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE;
        if (racer == racer_for_port(g_me)) mine = i;
        else for (int p = 0; p < g_players; p++) if (p != g_me && (!g_ss_test_vic || p == g_ss_test_vic - 1) && racer == racer_for_port(p) && other < 0) other = i;
    }
    if (t0 && mine >= 0 && other >= 0 && r + 90 >= t0 && r < t0 + 240) {
        *local = k_neutral;  /* both players coast, stick forward */
        local->stick_y = 228;
        if (g_me + 1 == g_ss_test_seat) {
            if (r == t0 + 8 && !bump_test) g_ss_test_force = 1;
            if (r >= t0 && r < t0 + 60 && !bump_test) local->buttons |= 0x0200u;  /* boost, held (also right with Hold to boost) */
            if (bump_test && r >= t0 && r < t0 + 45) {  /* a quarter faster than the racer in front: it runs into it */
                uint8_t* me = ss_racer(mine);
                float want = ss_bef(ss_racer(other) + 0xAAC) * 1.25f;
                if (ss_bef(me + 0xAAC) < want) ss_putf(me + 0xAAC, want);
            }
            if (r + 2 >= t0 && r < t0) {  /* right behind the other player's racer, same heading and speed */
                uint8_t* me = ss_racer(mine); const uint8_t* it = ss_racer(other);
                const float* v = g_ss_vel[other];
                float n = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                if (n > 0.05f) {
                    memcpy(me + 0x1E4, it + 0x1E4, 0x2C);
                    memcpy(me + 0xAA8, it + 0xAA8, 0x10);
                    for (int k = 0; k < 3; k++) ss_putf(me + SS_POS + k * 4, ss_bef(it + SS_POS + k * 4) - v[k] / n * (bump_test ? 1.5f : 2.5f));
                    me[0x984] = 0; me[0x985] = 0x01; me[0x986] = 0x86; me[0x987] = 0xA0;  /* a full tank (100,000): a boost needs air */
                    rt_log("[sshit] r=%u: test: our racer %d placed 2.5 units behind racer %d (it moves %.2f units a frame)", r, mine + 1, other + 1, n);
                } else rt_log("[sshit] r=%u: test: racer %d is not moving, no placement", r, other + 1);
            }
        }
        static uint8_t last[SS_RACERS];
        int who[2] = {mine, other};
        for (int w = 0; w < 2; w++) {
            const uint8_t* q = ss_racer(who[w]);
            static int32_t last_air[SS_RACERS];
            int32_t air = (int32_t)ss_be32(q + 0x984), reward = (int32_t)ss_be32(q + 0x988);
            if (last_air[who[w]] && (air - last_air[who[w]] > 5000 || last_air[who[w]] - air > 5000))
                rt_log("[sshit] r=%u: racer %d (%s) air %d -> %d (pending %d, state %u, attacker field %08X)", r, who[w] + 1, who[w] == mine ? "ours" : "copy",
                       last_air[who[w]], air, reward, q[0x1034], ss_be32(q + 0xF38));
            last_air[who[w]] = air;
            if (q[0x1034] != last[who[w]] || (r >= t0 && r < t0 + 48 && (r - t0) % 6 == 0) || r == t0 + 200)
                rt_log("[sshit] r=%u: racer %d (%s) state %u -> %u, air %u, speed %.3f, boosting %d, buttons held %04X, flags %08X %08X, level %u", r, who[w] + 1, who[w] == mine ? "ours" : "copy",
                       last[who[w]], q[0x1034], ss_be32(q + 0x984), ss_bef(q + 0xAAC), (ss_be32(q + 0xA28) >> 10) & 1,
                       ld32(ss_be32(q) + 8u), ss_be32(q + 0xA28), ss_be32(q + 0x9D4), q[0x102E]);
            last[who[w]] = q[0x1034];
        }
    }
}

/* netplay_latch, in a session: 1 = state sync made this frame's controllers (and the lockstep step is skipped) */
/* ---- The finish, and back to lockstep ----
 * A racer's finish is decided on the machine that owns it, like everything else about it. The game's lap routines
 * (fn 818A06DC, and 818A021C in race kind 200: course object r3, racer r4) are called when a racer passes the line;
 * a pass on the last lap is the finish: place, time, the count the race task waits for, hand-over to the CPU.
 *  - On a machine that does not own the racer, a pass that would be the finish is not run (ss_lap_gate): its copy
 *    there is a little behind or ahead of the real one and may not have finished at all.
 *  - When the owner's record says it has finished (lap above the lap count), the same routine runs here for the copy
 *    (ss_finish_tick, from the racer's own step), so this game counts the finish, shows it and ends its race too.
 *    The record itself (time, place) keeps coming from the owner.
 * After the results every game goes back to the menus by itself (netplay.c native_end_menu chooses Back to Menu).
 * The games are no longer equal then, but an in-game session never needed equal memory, only equal racers, menus,
 * clocks and random numbers (it starts from whatever each machine did before). So on its first menu frame each
 * machine stops and tells the host (M_SSEND); when all are there the host names a frame number above everyone's
 * (M_SSGO) and each machine does what a session start does (the racer records cleared, the random seed, game time
 * and the timers, the audio interrupt phase, the load gate) and goes on in lockstep from that frame: the vote,
 * Player Entry and the next stage load run as before, and the next race switches to state sync again. */
enum { SS_RACE_KIND = 0x81A16CA0u, SS_FIN_TIME = 0xD80 /* the race clock (1/100 s) at the racer's last pass of the line */ };
void f_818A06DC(Cpu* c);
void f_818A021C(Cpu* c);
static uint32_t g_ss_path;                /* the course object the game hands its lap routines */
static uint8_t g_ss_fin_done[SS_RACERS];  /* its finish has run in this game */
static uint8_t g_ss_fin_owed[SS_RACERS];  /* a copy passed the line on its last lap here and waits for its owner's finish */
static int g_ss_fin_force;
static int ss_laps(void) { return (int)(ld32(GAME_LAP_TOTAL) & 0x7Fu); }
static int ss_fin_on(void) { static int on = -1; if (on < 0) { const char* e = getenv("SR_SS_FINISH"); on = e ? atoi(e) : 1; } return on; }

/* The boss stage (track 15): the game counts a lap there only when its boss has taken enough damage (818A0790 on, by the boss task's
 * counts at 81A16CD0). Each machine fights its own boss, so a finish that a racer's owner decided was refused by another machine
 * whose boss was less far: that racer never finished there, the race never ended and the room waited in vain ("softlock after a race
 * on Babylon Guardian", a player's report on v0.16.5, 2026-12-28). A pass that is already decided counts as on any other track.
 * SR_TEST_NOBOSSFIX=1: only the test's own finish does. */
static int g_ss_decided;
int ss_lap_decided(void) {
    static int off = -1, laps;
    if (off < 0) { off = getenv("SR_TEST_NOBOSSFIX") != NULL; laps = getenv("SR_TEST_BOSSLAPS") != NULL; }
    if (laps && !g_ss_fin_force) return 1;  /* tests: racers that do not fight the boss get their laps on their own machine */
    return g_ss_decided > (off ? 1 : 0);
}
/* patches.txt 818A06DC / 818A021C, at their entry: 1 = this pass of the line is not run on this machine */
int ss_lap_gate(uint32_t path, uint32_t racer) {
    if (!g_ss_on) return 0;
    g_ss_path = path;
    int i = ss_racer_index(racer);
    if (i < 0 || g_ss_owner[i] == g_me || g_ss_fin_force || !ss_fin_on()) return 0;
    if ((int)ld8(racer + 0x102Au) < ss_laps()) return 0;
    static uint32_t said[SS_RACERS];
    if (!g_ss_fin_done[i] && said[i] != g_ss_f0) {
        said[i] = g_ss_f0;
        rt_log("[ssfin] r=%u: racer %d passes the line on its last lap here; not run, seat %d decides its finish", g_ss_r, i + 1, g_ss_owner[i] + 1);
    }
    if (!g_ss_fin_done[i]) g_ss_fin_owed[i] = 1;
    return 1;
}
static int ss_human(uint32_t racer) {
    for (int p = 0; p < g_players; p++) if (racer_for_port(p) == racer) return 1;
    return 0;
}
/* from the racer's step (ss_hit_tick) */
static void ss_finish_tick(Cpu* c, uint32_t sp, uint32_t racer, int i) {
    int laps = ss_laps();
    if (g_ss_fin_done[i]) return;
    if (g_ss_owner[i] == g_me) {  /* ours: the game ran it by itself */
        if (g_ss_fin_owed[i]) {
            /* a racer taken over from a seat that left (ss_seat_gone) after its copy had passed the line here on
             * its last lap: that pass was held back for an owner that never sent its finish, and left alone the
             * racer would ride one lap more. The pass runs now. */
            g_ss_fin_owed[i] = 0;
            if (g_ss_path && (int)ld8(racer + 0x102Au) == laps && !(ld32(racer + 0xBA8u) & 0x00080000u)) {
                rt_log("[ssfin] r=%u: racer %d is ours now and had passed the line on its last lap: its finish runs now", g_ss_r, i + 1);
                g_ss_decided = 1;
                ss_call_game(c, sp, ld32(SS_RACE_KIND) == 200 ? f_818A021C : f_818A06DC, g_ss_path, racer, 0);
            }
        }
        static int test_at = -2, test_seat;
        if (test_at == -2) {  /* SR_SS_TEST_FINISH=<race frame>[,<seat>] (tests): our player's racer finishes at that race frame */
            const char* e = getenv("SR_SS_TEST_FINISH");
            test_at = -1;
            if (e) sscanf(e, "%d,%d", &test_at, &test_seat);
        }
        /* SR_SS_TEST_TIE=<n> (tests): all our CPU racers finish on one race frame, n frames after our player's racer */
        static int tie_at = -2;
        if (tie_at == -2) { const char* e = getenv("SR_SS_TEST_TIE"); tie_at = e ? atoi(e) : -1; }
        const int own = ss_racer_index(racer_for_port(g_me));
        if (tie_at > 0 && own >= 0 && g_ss_fin_r[own] && g_ss_r == g_ss_fin_r[own] + (uint32_t)tie_at && !ss_human(racer) && g_ss_path && (int)ld8(racer + 0x102Au) <= laps) {
            g_ss_decided = 2;
            st8(racer + 0x102Au, (uint8_t)laps);
            st8(racer + 0x102Bu, (uint8_t)laps);
            ss_call_game(c, sp, ld32(SS_RACE_KIND) == 200 ? f_818A021C : f_818A06DC, g_ss_path, racer, 0);
        }
        if (test_at > 0 && g_ss_r >= (uint32_t)test_at && (!test_seat || test_seat == g_me + 1) && racer == racer_for_port(g_me) &&
            g_ss_path && (int)ld8(racer + 0x102Au) <= laps) {
            st8(racer + 0x102Au, (uint8_t)laps);
            st8(racer + 0x102Bu, (uint8_t)laps);
            rt_log("[ssfin] r=%u: test: our racer %d passes the line on its last lap now", g_ss_r, i + 1);
            g_ss_decided = 2;
            ss_call_game(c, sp, ld32(SS_RACE_KIND) == 200 ? f_818A021C : f_818A06DC, g_ss_path, racer, 0);
        }
        g_ss_decided = 0;
        if ((int)ld8(racer + 0x102Au) > laps && (ld32(racer + 0xBA8u) & 0x00080000u)) {
            if (racer == racer_for_port(g_me) && getenv("SR_SS_TEST_DIE")) {
                /* tests: this game is gone the moment its player passes the finish line, before anyone is told */
                rt_log("[ssfin] r=%u: test: our racer %d finished; this game stops here without a word (SR_SS_TEST_DIE)", g_ss_r, i + 1);
                fflush(NULL);
                _Exit(3);
            }
            g_ss_fin_done[i] = 1;
            g_ss_fin_r[i] = g_ss_r;
            rt_log("[ssfin] r=%u: our racer %d finished: place %u, race clock %u (1/100 s); finished: %u players, %u racers", g_ss_r, i + 1,
                   1u + ld8(racer + 0x102Cu), ld32(racer + SS_FIN_TIME), ld8(0x81A16CB4u), ld8(0x81A16CB5u));
        }
        return;
    }
    if (!ss_fin_on() || !g_ss_path || !g_ss_got[i][0x102A] || (int)g_ss_remote[i][0x102A] <= laps || !g_ss_fin_r[i]) return;
    uint32_t kind = ld32(SS_RACE_KIND);
    unsigned count0 = ld8(0x81A16CB4u);
    st8(racer + 0x102Au, (uint8_t)laps);
    st8(racer + 0x102Bu, (uint8_t)laps);
    st32(racer + 0xBA8u, ld32(racer + 0xBA8u) & ~0x00080000u);
    if (ss_human(racer)) st8(racer + 0xBCu, 0);  /* as it was when it passed the line */
    g_ss_fin_force = 1; g_ss_decided = 1;
    ss_call_game(c, sp, kind == 200 ? f_818A021C : f_818A06DC, g_ss_path, racer, 0);
    g_ss_fin_force = 0; g_ss_decided = 0;
    g_ss_fin_done[i] = 1;
    rt_log("[ssfin] r=%u: racer %d finished on seat %d's machine (at its race frame %u, race clock %u, place %u there); run here: place %u, "
           "finish count %u -> %u, race kind %u", g_ss_r, i + 1, g_ss_owner[i] + 1, g_ss_fin_r[i], ss_be32(g_ss_remote[i] + SS_FIN_TIME),
           1u + g_ss_remote[i][0x102C], 1u + ld8(racer + 0x102Cu), count0, ld8(0x81A16CB4u), kind);
}
/* once a frame: the places of the racers that have finished. Each machine places its own racer as it passes the line,
 * from what it knows then; two that finish within the network delay of each other would both take the same place.
 * Every machine knows the race frame at which each racer finished on its owner's machine (sent with the racer), so
 * the same rule gives the same places everywhere: the earlier race frame first; in the same frame, two racers of one
 * machine as its game ordered them (its finish score at +0xBC4, higher = earlier), others by racer number. */
static void ss_places(void) {
    int laps = ss_laps(), n = ss_racer_count(), fin[SS_RACERS] = {0};
    float score[SS_RACERS] = {0};
    if (!ss_fin_on()) return;
    for (int i = 0; i < n; i++) {
        const uint8_t* q = g_ss_owner[i] == g_me ? ss_racer(i) : g_ss_remote[i];
        fin[i] = g_ss_fin_done[i] && g_ss_fin_r[i] && (int)q[0x102A] > laps;
        score[i] = ss_bef(q + 0xBC4);
    }
    for (int i = 0; i < n; i++) {
        if (!fin[i]) continue;
        unsigned place = 0;
        for (int j = 0; j < n; j++) {
            if (j == i || !fin[j]) continue;
            int first = g_ss_fin_r[j] != g_ss_fin_r[i] ? g_ss_fin_r[j] < g_ss_fin_r[i] :
                        g_ss_owner[j] == g_ss_owner[i] && score[j] != score[i] ? score[j] > score[i] : j < i;
            place += (unsigned)first;
        }
        uint8_t* live = ss_racer(i);
        if (live[0x102C] == place) continue;
        static unsigned said;
        if (g_ss_owner[i] == g_me && said++ < 40)
            rt_log("[ssfin] r=%u: our racer %d: place %u -> %u (every machine's finish frames compared)", g_ss_r, i + 1, 1u + live[0x102C], 1u + place);
        live[0x102C] = (uint8_t)place;
    }
}

/* A check kept until one crash is explained (docs/notes/state-sync.md, the tie test): the racer step around its state
 * routine (patches.txt 81816108 / 81816128). If the racer register or the stack pointer comes back changed, the log
 * gets the registers and the stack. */
static struct { uint32_t racer, sp; uint8_t state, bc, place, lap; } g_ss_pre;
void ss_state_pre(uint32_t racer, uint32_t sp) {
    if (!g_ss_on) return;
    g_ss_pre.racer = racer; g_ss_pre.sp = sp;
    if (ss_racer_index(racer) >= 0) { g_ss_pre.state = ld8(racer + 0x1034u); g_ss_pre.bc = ld8(racer + 0xBCu); g_ss_pre.place = ld8(racer + 0x102Cu); g_ss_pre.lap = ld8(racer + 0x102Au); }
}
void ss_state_post(Cpu* c) {
    if (!g_ss_on || (c->r[29] == g_ss_pre.racer && c->r[1] == g_ss_pre.sp)) return;
    static unsigned said;
    if (said++ > 3) return;
    int i = ss_racer_index(g_ss_pre.racer);
    rt_log("[ssdiag] r=%u: after the state routine of racer %d (state %u, cpu %u, place %u, lap %u, owner seat %d, finish run %d): r29 %08X (was %08X), "
           "r1 %08X (was %08X), r28 %08X r30 %08X r31 %08X lr %08X", g_ss_r, i + 1, g_ss_pre.state, g_ss_pre.bc, g_ss_pre.place + 1u, g_ss_pre.lap,
           i >= 0 ? g_ss_owner[i] + 1 : 0, i >= 0 ? g_ss_fin_done[i] : -1, c->r[29], g_ss_pre.racer, c->r[1], g_ss_pre.sp, c->r[28], c->r[30], c->r[31], c->lr);
    for (uint32_t a = g_ss_pre.sp - 0x100u; a < g_ss_pre.sp + 0x40u; a += 32)
        rt_log("[ssdiag]   %08X: %08X %08X %08X %08X %08X %08X %08X %08X", a, ld32(a), ld32(a + 4), ld32(a + 8), ld32(a + 12), ld32(a + 16), ld32(a + 20), ld32(a + 24), ld32(a + 28));
}
/* ---- Item boxes and rings ----
 * Both are objects of the track with a task of their own. The task sees a racer touch it and goes to "taken"
 * (hidden, back after a while); the racer's collision pass, separately, gives the racer the item or the ring.
 * Left alone, a copy of a racer takes them on this machine too, at the place this machine has it: measured at 150 ms
 * with six CPU racers, the other machine saw none of 4 boxes its owner's racers took and took 2 others; of 75 rings
 * it saw 61 and took 5 others. So here too the owner decides:
 *  - a racer owned elsewhere takes nothing on this machine (ss_pick_gate at the object's task, ss_pick_copy at the
 *    racer's side);
 *  - when our racer takes one, the object goes out with the racer's packets for a few sends, as a number made from
 *    its kind and its place on the track (the same on every machine: it comes from the stage's files);
 *  - a machine that hears of it makes that object's task run its own "taken" code (ss_pick_force).
 * The racer's rings, air and item effects are in its record and come with it as before. Two players who take the same
 * box within the network delay of each other both get it. SR_SS_PICKUPS=0: off, as before. */
static int g_ss_pick_forced;
static int ss_pick_on(void) { static int on = -1; if (on < 0) { const char* e = getenv("SR_SS_PICKUPS"); on = e ? atoi(e) : 1; } return on; }
static uint32_t ss_obj_id(uint32_t task) {
    /* An object that was there when the room switched to state sync has the same task at the same address on
     * every machine (memory was equal then): its address names it, wherever the object is by now. The place it
     * is at did not hold up as a name: rings that fly to a Chaos Emerald rider are somewhere else on each
     * machine at the moment they are taken (2026-12-24, after main gave every Chaos Emerald rider the Super
     * tuning online: of 63 rings Super Shadow took, the other machine applied 11). Top bit set = named by
     * address; an object made since (a ring a racer dropped) keeps the name made from its place. */
    {
        uint32_t off = task - 0x80000000u;
        if (g_ss_ram0 && off >= 16 && off + 0x20u <= GUEST_RAM_SIZE &&
            !memcmp(mem_phys(off), g_ss_ram0 + off, 4) && !memcmp(mem_phys(off + 0x10u), g_ss_ram0 + off + 0x10u, 4) &&
            !memcmp(mem_phys(off + 0x16u), g_ss_ram0 + off + 0x16u, 2))
            return 0x80000000u | (off & 0x03FFFFFFu);
    }
    uint32_t work = ld32(task + 0x10u);
    if (work < 0x80000000u || work >= 0x81C00000u) return 0;
    uint32_t obj = ld32(work + 0x24u);
    if (obj < 0x80000000u || obj >= 0x81C00000u) return 0;
    uint32_t h = 2166136261u ^ ld16(task + 0x16u);
    for (uint32_t k = 0; k < 12; k++) h = (h ^ ld8(obj + 0x3Cu + k)) * 16777619u;
    h &= 0x7FFFFFFFu;
    return h ? h : 1;
}
/* at the object's task, where it found a racer touching it (toucher: that racer's task, +0x1C its number): 1 = not here */
int ss_pick_gate(uint32_t toucher, uint32_t task) {
    if (g_ss_pick_forced) { g_ss_pick_forced = 0; return 0; }  /* we jumped here from ss_pick_force */
    if (!g_ss_on || !ss_pick_on()) return 0;
    unsigned i = ld8(toucher + 0x1Cu);
    if (i >= SS_RACERS) return 0;
    if (g_ss_owner[i] != g_me) return 1;
    uint32_t id = ss_obj_id(task);
    if (!id) return 0;
    int k = 0;
    for (int q = 1; q < SS_EVQ; q++) if (g_ss_ev_out[i][q].left < g_ss_ev_out[i][k].left) k = q;  /* a free one, or the oldest */
    g_ss_ev_out[i][k] = (SsEv){++g_ss_ev_seq[i], SS_EV_SENDS, (uint16_t)ld16(task + 0x16u), id};
    return 0;
}
/* 1 = in this race another machine decides about the racer; ours only steps it on between two of its packets */
int netplay_ss_copy(uint32_t racer) { const int i = ss_racer_index(racer); return g_ss_on && i >= 0 && g_ss_owner[i] != g_me; }
/* the racer's side of a pickup (its collision pass): 1 = a racer owned elsewhere gets nothing from this machine */
int ss_pick_copy(uint32_t racer) {
    int i = ss_racer_index(racer);
    return g_ss_on && ss_pick_on() && i >= 0 && g_ss_owner[i] != g_me;
}
void ss_event(uint32_t racer, uint32_t kind, uint32_t a, uint32_t b);
/* at the top of an object's task, every frame: 1 = its owner's machine says a racer took it: run the "taken" code now */
int ss_pick_force(uint32_t task) {
    if (!g_ss_on || !g_ss_pend_n) return 0;
    uint32_t id = ss_obj_id(task);
    uint16_t kind = (uint16_t)ld16(task + 0x16u);
    for (int q = 0; q < SS_PEND; q++) {
        if (!g_ss_pend[q].on || g_ss_pend[q].id != id || g_ss_pend[q].kind != kind) continue;
        g_ss_pend[q].on = 0; g_ss_pend_n--;
        if (ld8(task + 0x14u) != 3) return 0;  /* not there to be taken (we took it ourselves a moment ago) */
        ss_event(GAME_PLAYERS + g_ss_pend[q].racer * GAME_PLAYER_SIZE, kind, task, 99);
        g_ss_pick_forced = 1;
        return 1;
    }
    return 0;
}
static void ss_pick_frame(void) {  /* once a frame: what no object answered to is given up */
    for (int q = 0; q < SS_PEND && g_ss_pend_n; q++)
        if (g_ss_pend[q].on && g_ss_r > g_ss_pend[q].until) {
            static unsigned said;
            if (said++ < 12) rt_log("[ss] r=%u: racer %d took an object (kind %u, %08X) that this machine did not find", g_ss_r, g_ss_pend[q].racer + 1, g_ss_pend[q].kind, g_ss_pend[q].id);
            g_ss_pend[q].on = 0; g_ss_pend_n--;
        }
}
/* ---- Bumps ----
 * When two racers touch, the game works out which one is the stronger right now (speed, heading, the character) and,
 * in the pass of the stronger one, pushes the other: every frame they touch (collision pass fn 81888D3C from 818892D8;
 * the push itself is fn 8188D8DC(the pushed racer +0x5B8, a direction in that racer's own frame, two numbers), then
 * fn 8188D838(the pushed racer, 0x10, 0) unless the pusher's flag +0xBA8 bit 0x100 is set, and the bump sound).
 * The racer that gets pushed is the OTHER one, not the one whose pass runs. So on the pusher's machine the push
 * landed on a copy and was gone with the next packet, and the real racer moved only if its own machine happened to
 * see the two touch as well, a network delay later and from another angle.
 * As for attacks, the pusher's machine decides: a push by our racer on a racer owned elsewhere also goes to that
 * racer's owner (M_BUMP, one small message a frame while they touch; none is repeated, a lost one is one frame of
 * push), which runs the same game functions on its own racer from that racer's step. A push by a racer owned
 * elsewhere on ours is not worked out here. Nothing is held: the pusher sees the other racer give way when its
 * record comes back, one round trip later. SR_SS_BUMPS=0: off, as before.
 * SR_SS_TEST_BUMP=<race frame>[,<seat>] (tests): both players coast; that seat's racer is put right behind the other
 * player's and kept a quarter faster for 45 frames, so it runs into it. */
void f_8188D8DC(Cpu* c);
void f_8188D838(Cpu* c);
void f_8188D79C(Cpu* c);
enum { SS_BUMPQ = 16 };
static struct { uint8_t on, pusher, flags; uint32_t vec[3], k[3]; } g_ss_bump_in[SS_RACERS][SS_BUMPQ];
static struct { uint8_t left, to, len; uint8_t m[40]; } g_ss_bump_out[8];  /* each message goes out three frames in a row */
static uint8_t g_ss_bump_seq, g_ss_bump_seen[MAXP][8], g_ss_bump_seen_n[MAXP];
static int ss_bump_on(void) { static int on = -1; if (on < 0) { const char* e = getenv("SR_SS_BUMPS"); on = e ? atoi(e) : 1; } return on; }
void ss_event(uint32_t racer, uint32_t kind, uint32_t a, uint32_t b);
/* patches.txt 8188957C: the game is about to push `victim` (vec: 3 floats on the game's stack; consts: the routine's
 * table of numbers). 1 = not on this machine */
int ss_bump(uint32_t pusher, uint32_t victim, uint32_t vec, uint32_t consts) {
    if (!g_ss_on) return 0;
    int a = ss_racer_index(pusher), v = ss_racer_index(victim);
    if (a < 0 || v < 0) return 0;
    int ours_a = g_ss_owner[a] == g_me, ours_v = g_ss_owner[v] == g_me;
    ss_event(victim, 3, pusher, (uint32_t)(ours_a ? 1 : 0));
    if (!ss_bump_on() || (ours_a && ours_v)) { g_ss_bump_n.local += (unsigned)ours_v; return 0; }
    if (!ours_a) { g_ss_bump_n.skipped++; return 1; }  /* its owner decides, and tells the owner of the racer it pushes */
    uint8_t m[48] = {'S', 'R', M_BUMP, (uint8_t)g_me, ss_race_id(), (uint8_t)a, (uint8_t)v,
                     (uint8_t)((ld32(pusher + 0xBA8u) & 0x100u) ? 0 : 1)};
    put32(m + 8, g_ss_r);
    for (int k = 0; k < 3; k++) put32(m + 12 + k * 4, ld32(vec + (uint32_t)k * 4u));
    put32(m + 24, ld32(consts + 0x1BCu)); put32(m + 28, ld32(consts + 0x1C0u)); put32(m + 32, ld32(consts + 0x19Cu));
    m[36] = ++g_ss_bump_seq;
    int slot = 0;
    for (int q = 1; q < 8; q++) if (g_ss_bump_out[q].left < g_ss_bump_out[slot].left) slot = q;
    g_ss_bump_out[slot].left = 3; g_ss_bump_out[slot].to = (uint8_t)g_ss_owner[v]; g_ss_bump_out[slot].len = 37;
    memcpy(g_ss_bump_out[slot].m, m, 37);
    g_ss_bump_n.sent++;
    rt_log("[ssbump] r=%u: our racer %d pushes racer %d (seat %d's): told (message %u)", g_ss_r, a + 1, v + 1, g_ss_owner[v] + 1, g_ss_bump_seq);
    return 0;  /* here the game goes on: the copy is pushed for this frame, the sound plays */
}
/* net_handle: M_BUMP (seat, race id, pusher, pushed, flags, the sender's race frame, direction 3 x f32, three numbers) */
static void ss_bump_handle(int p, const uint8_t* m, int len) {
    if (!g_ss_on || len < 37 || m[3] != p || m[4] != ss_race_id() || m[5] >= SS_RACERS || m[6] >= SS_RACERS) return;
    int a = m[5], v = m[6];
    if (g_ss_owner[a] != p || g_ss_owner[v] != g_me) return;
    for (int k = 0; k < 6; k++) {  /* the numbers go into the game's own push routine: ordinary ones only (not a NaN, not huge) */
        uint32_t w = get32(m + 12 + k * 4); float x;
        memcpy(&x, &w, 4);
        if (!(x > -1e4f && x < 1e4f)) return;
    }
    for (int q = 0; q < 8 && q < g_ss_bump_seen_n[p]; q++) if (g_ss_bump_seen[p][q] == m[36]) return;  /* a repeat */
    g_ss_bump_seen[p][g_ss_bump_seen_n[p] % 8] = m[36];
    g_ss_bump_seen_n[p] = (uint8_t)(g_ss_bump_seen_n[p] < 16 ? g_ss_bump_seen_n[p] + 1 : 8 + (g_ss_bump_seen_n[p] + 1) % 8);
    g_ss_bump_n.got++;
    for (int q = 0; q < SS_BUMPQ; q++) {
        if (g_ss_bump_in[v][q].on) continue;
        g_ss_bump_in[v][q].on = 1; g_ss_bump_in[v][q].pusher = (uint8_t)a; g_ss_bump_in[v][q].flags = m[7];
        for (int k = 0; k < 3; k++) { g_ss_bump_in[v][q].vec[k] = get32(m + 12 + k * 4); g_ss_bump_in[v][q].k[k] = get32(m + 24 + k * 4); }
        return;
    }
}
static float ss_wf(uint32_t w) { float f; memcpy(&f, &w, 4); return f; }
/* from the racer's step (ss_hit_tick): the pushes other machines' racers gave this racer of ours since the last step */
static void ss_bump_tick(Cpu* c, uint32_t sp, uint32_t racer, int i) {
    if (g_ss_owner[i] != g_me) return;
    uint32_t vec = (sp - 0x200u) & ~15u;  /* free stack between the caller's frame and the call's own */
    int n = 0;
    for (int q = 0; q < SS_BUMPQ; q++) {
        if (!g_ss_bump_in[i][q].on) continue;
        g_ss_bump_in[i][q].on = 0;
        if (n++ >= 2) continue;  /* the game gives one push a frame; a burst after a stall is not piled up */
        for (uint32_t k = 0; k < 3; k++) st32(vec + k * 4u, g_ss_bump_in[i][q].vec[k]);
        g_ss_call_f[0] = ss_wf(g_ss_bump_in[i][q].k[0]); g_ss_call_f[1] = ss_wf(g_ss_bump_in[i][q].k[1]); g_ss_call_fn = 2;
        ss_call_game(c, sp, f_8188D8DC, racer + 0x5B8u, vec, 0);
        if (g_ss_bump_in[i][q].flags & 1) {
            g_ss_call_f[0] = ss_wf(g_ss_bump_in[i][q].k[2]); g_ss_call_fn = 1;
            ss_call_game(c, sp, f_8188D838, racer, 0x10, 0);
        }
        ss_call_game(c, sp, f_8188D79C, 0xA9011A00u, 0, 0);
        g_ss_bump_n.applied++;
        rt_log("[ssbump] r=%u: racer %d pushes our racer %d (told by seat %d): direction %.2f %.2f %.2f, our push now %.3f %.3f %.3f", g_ss_r,
               g_ss_bump_in[i][q].pusher + 1, i + 1, g_ss_owner[g_ss_bump_in[i][q].pusher] + 1, (double)ss_wf(g_ss_bump_in[i][q].vec[0]),
               (double)ss_wf(g_ss_bump_in[i][q].vec[1]), (double)ss_wf(g_ss_bump_in[i][q].vec[2]), (double)ss_bef(ss_racer(i) + 0x5B8),
               (double)ss_bef(ss_racer(i) + 0x5BC), (double)ss_bef(ss_racer(i) + 0x5C0));
        ss_event(racer, 4, GAME_PLAYERS + g_ss_bump_in[i][q].pusher * GAME_PLAYER_SIZE, 0);
    }
}
static void ss_bump_frame(void) {  /* once a frame: the bump messages still to repeat */
    for (int q = 0; q < 8; q++) {
        if (!g_ss_bump_out[q].left) continue;
        g_ss_bump_out[q].left--;
        int to = g_ss_owner[g_ss_bump_out[q].m[6] % SS_RACERS];  /* the pushed racer's owner now (a seat that left: the host) */
        if (to != g_me && !g_gone[to] && (g_peers[to].addr.sin_port || to == g_host)) send_peer(to, g_ss_bump_out[q].m, g_ss_bump_out[q].len);
    }
}
/* SR_SS_EVLOG=1 (measuring): what the game's collision pass does to a racer on this machine: an item box taken (kind
 * 2010; a = its task, b = the item type), a ring (2100), caught by another racer's object 2020, knocked by a racer in
 * a powered-up state (kind 1; a = that racer). The test compares the machines: what a racer's owner saw is what
 * happened; what another machine saw happen to its copy is only that machine's guess. */
void ss_event(uint32_t racer, uint32_t kind, uint32_t a, uint32_t b) {
    static int on = -1;
    if (on < 0) on = getenv("SR_SS_EVLOG") != NULL;
    int i = ss_racer_index(racer);
    if (!on || !g_ss_on || i < 0) return;
    const uint8_t* q = ss_racer(i);
    int other = kind == 1 || kind == 3 || kind == 4 ? ss_racer_index(a) : -1;
    rt_log("[ssev] r=%u racer=%d own=%d kind=%u a=%d b=%u x=%.1f y=%.1f z=%.1f", g_ss_r, i + 1, g_ss_owner[i] == g_me, kind,
           other >= 0 ? other + 1 : (int)(a & 0xFFFFFF), b, (double)ss_bef(q + SS_POS), (double)ss_bef(q + SS_POS + 4), (double)ss_bef(q + SS_POS + 8));
}
static uint8_t g_ss_end_have[MAXP];   /* host: this seat is back in the menus and waits */
static uint32_t g_ss_end_f[MAXP];     /* ... at this session frame of its own */
static uint32_t g_ss_go;              /* the frame lockstep goes on from (0: not named yet) */
static uint32_t g_ss_last_go; static uint8_t g_ss_last_id;  /* host: the last race's, for a guest that asks again */
static void ss_end_send(int p, int type, uint32_t frame, uint8_t id, uint8_t delay) {
    uint8_t m[12] = {'S', 'R', (uint8_t)type, (uint8_t)g_me, id, delay, 0, 0};
    put32(m + 8, frame);
    send_peer(p, m, sizeof m);
}
/* net_handle: M_SSEND (seat, race id, 0, 0, 0, that machine's session frame) and M_SSGO (seat, race id, a new input
 * delay or 0, 0, 0, the frame lockstep goes on from) */
static uint8_t g_ss_go_delay, g_ss_last_delay;
static int g_ss_skip_n;  /* frames of START still to press here: the host pressed it between two races of a story (ss_step) */
static void ss_end_handle(int p, const uint8_t* m, int len) {
    if (len < 12 || m[3] != p) return;
    g_peers[p].last_recv_ns = platform_now_ns();
    if (m[2] == M_SSEND && m[5] == 2) {  /* the host's START between races: a story scene is skipped for the room */
        if (p == g_host && !g_is_host) g_ss_skip_n = 6;
        return;
    }
    if (m[2] == M_SSEND) {
        if (!g_is_host || m[5] == 1) return;  /* 1: only "still here" from a machine that waits in the menus */
        if (g_ss_on && m[4] == ss_race_id()) { g_ss_end_have[p] = 1; g_ss_end_f[p] = get32(m + 8); }
        else if (!g_ss_on && g_ss_last_go && m[4] == g_ss_last_id) ss_end_send(p, M_SSGO, g_ss_last_go, m[4], g_ss_last_delay);  /* our answer was lost */
    } else if (p == g_host && g_ss_on && m[4] == ss_race_id() && !g_ss_go) {
        g_ss_go = get32(m + 8);
        g_ss_go_delay = m[5];
    }
}
/* what a session's start does (native_lobby.inc live_accept), at the frame every machine goes on from */
static int g_ss_keep_racers;  /* this hand-back is in the middle of a story: the racers keep who they are (ss_step) */
static void ss_resume(uint32_t go) {
    void ai_det_align(void);
    uint64_t ppc_detclock_base(void); void ppc_detclock_session(uint64_t before);
    g_ss_on = 0; g_ss_run = 0; g_catch_up = 0;
    if (g_ss_keep_racers) {
        /* only what lockstep's checksum compares of a racer (seats.c seats_sim_hash) is set to nothing: character,
         * gear and controller stay for the story's next race; and no race is "on" until its start line */
        static const struct { uint16_t from, to; } k[] = {{0x0BC, 0x0BD}, {0x1E4, 0x210}, {0x984, 0x988}, {0xA28, 0xA2C},
                                                         {0xAA8, 0xAB8}, {0xFF8, 0xFFC}, {0x1028, 0x1030}, {0x1034, 0x1035}};
        for (uint32_t i = 0; i < 8; i++)
            for (unsigned j = 0; j < sizeof k / sizeof k[0]; j++)
                memset(mem_phys((GAME_PLAYERS + i * GAME_PLAYER_SIZE + k[j].from) & 0x3FFFFFFFu), 0, (size_t)(k[j].to - k[j].from));
        /* and the race's phase, which lockstep's checksum compares too: the machines can stand in different ones when a
         * story race is over (PC + Mac and two PC copies, 2026-12-26: 0x0A on the machine whose game had called the
         * race finished, 0x0E on the other; the games "no longer matched" on the first frame back in step). The next
         * race writes its own. */
        st32(GAME_RACE_PHASE, 0);
        g_ss_keep_racers = 0;
        g_race_live_reset = 1;
    } else
    memset(mem_phys(GAME_PLAYERS & 0x3FFFFFFFu), 0, 8u * GAME_PLAYER_SIZE);
    if (native_seed_addr >= 0x80000000u && native_seed_addr < 0x81800000u)
        st32(native_seed_addr, (0x2468ACE1u + go * 675000u) ^ room_seed_mix());
    {
        uint64_t before = ppc_detclock_base();
        ppc_detclock_session(before);
        timers_align(before);
    }
    ai_det_align();
    g_gate_jobs = 0;
    g_gate_open = 0;  /* opens on the first frame every machine's loader is idle (the same frame everywhere) */
    /* lockstep's counters: every frame before `go` counts as played and confirmed, and, as at a session start,
     * the next g_delay frames are neutral for every seat and known everywhere without being sent. Without that
     * every machine owed every other the first delay's worth of inputs of all seats at once: more than one packet
     * holds in a room of eight on a slow line (26 frames x 8 seats), so those lines crawled at a few frames per
     * round trip and the host dropped them. */
    uint32_t upto = go - 1 + (uint32_t)g_delay;
    g_local_upto = g_host_horizon = g_sent_upto = upto;
    g_sum_upto = 0;
    memset(g_in_f, 0, sizeof g_in_f);
    memset(g_sum_mine_f, 0, sizeof g_sum_mine_f);
    memset(g_late, 0, sizeof g_late);
    for (uint32_t k = 0; k < (uint32_t)g_delay; k++) pack(&k_neutral, g_proposed[(go + k) % RING]);
    for (int s = 0; s < MAXP; s++) {
        for (uint32_t k = 0; k < (uint32_t)g_delay; k++) { uint32_t f = go + k; pack(&k_neutral, g_in[s][f % RING]); g_in_f[s][f % RING] = f; }
        g_have[s] = upto;
        if (g_gone[s]) g_gone_filled[s] = upto;
    }
    for (int p = 0; p < MAXP; p++) {
        for (int s = 0; s < MAXP; s++) g_peers[p].ack[s] = upto;
        memset(g_peers[p].sum_frames, 0, sizeof g_peers[p].sum_frames);
    }
    g_host_tick = platform_now_ns();
    finish_mask = 0;
}
/* ss_step, on this game's first menu frame after the race: wait for the room, then lockstep */
/* A seat that leaves, or stops answering, during a state-sync race. Lockstep's own watch (confirm_inputs) does not
 * run here. Host: a seat that said goodbye (net_handle M_BYE -> drop_seat), or SR_SS_QUIET seconds (8, the patience
 * lockstep has with a quiet guest) without a packet, in which case it is dropped the way lockstep drops one
 * (drop_seat: it is told, and its inputs are neutral after the return to the menus). Its racer becomes the host's
 * and the game's own CPU drives it from where it was (racer +0xBC = 1, as seat_left_frame does in lockstep), so it
 * finishes the race and the race ends for the others. The host's packets for that racer carry flag 0x40 and the
 * others take the host as its owner from the first one. A guest whose host says goodbye, or is silent two seconds
 * longer, goes on with the next host (ss_host_gone below). */
/* The host leaves (goodbye) or goes silent in a state-sync race: the lowest seat still there is the host from here,
 * the rule lockstep's hand-over uses (mig_next). Nothing has to be pieced together as in lockstep (no shared input
 * stream in a race): every guest works the new host out by itself, the new host takes the old one's racers (its
 * player's, which the CPU drives from here, and the racers nobody drives) and its duties (watching for silent
 * seats, naming the frame lockstep goes on from after the race), and is lockstep's host afterwards (ss_resume
 * sets lockstep's counters on every machine anyway). A guest whose goodbye from the old host was lost follows the
 * others once it has not heard its host for two seconds (flag 0x20 on their packets). 0: nobody else is left. */
static int ss_host_gone(const char* why) {
    if (g_is_host || !g_ss_on) return 1;
    int old = g_host;
    g_gone[old] = 1;
    for (int p = 0; p < g_players; p++)
        if (p != g_me && ((g_seats_gone | g_left_seen) >> p & 1)) g_gone[p] = 1;  /* the old host's last word on who has left */
    int alive = 0, c = -1;
    for (int p = g_players - 1; p >= 0; p--) if (!g_gone[p]) { alive++; c = p; }
    if (alive < 2) return 0;
    uint64_t now = platform_now_ns();
    g_host = c;
    g_ss_host_moved = 1;
    if (c == g_me) {
        g_is_host = 1;
        g_host_tick = now;
        g_fwd_pending = 0;
        memset(g_late, 0, sizeof g_late);
        memset(g_ss_end_have, 0, sizeof g_ss_end_have); memset(g_ss_end_f, 0, sizeof g_ss_end_f);
        for (int p = 0; p < g_players; p++) if (p != g_me && !g_gone[p]) g_peers[p].last_recv_ns = now;  /* each its full time to be heard */
    } else {
        g_peers[c].last_recv_ns = now;
    }
    rt_log("[ss] race frame %u: the host (seat %d) %s; %s (seat %d) is the host from here", g_ss_r, old + 1, why,
           c == g_me ? "this machine" : "the lowest seat still there", c + 1);
    ss_seat_gone(old, "it was the host");
    return 1;
}
static int ss_racing(void) { return g_ss_on && !g_net_ended; }

static void ss_end_send(int p, int type, uint32_t frame, uint8_t id, uint8_t delay);
static void ss_watch(uint32_t f);
/* The start line (2026-12-24). Lockstep takes the machines to the switch frame at different moments: a guest runs a
 * little behind its host, and a machine that was slow in the menus or at loading far behind (a test copy that drew
 * at 37 fps reached it 21 s after its host; the host's racers had finished the race while its own game was still in
 * the countdown, and the game crashed on such a racer, fn 81868054). So every machine stops at its first race frame
 * until each other seat says it is there too (M_SSAT, or a racer packet of this race): the race starts together,
 * as a racing game's loading screen does. The last to arrive goes at once, the others when its word reaches them;
 * what is left (one trip of the line) the clocks settle. A machine on its way still needs the lockstep inputs of
 * the last frames, so those keep going out. SR_SS_NOSTARTWAIT=1: as before. */
static uint64_t g_ss_wait_ns = 30000000000ull;  /* 30 s at a session's first race; longer at a following one (ss_step) */
static void ss_start_wait(uint32_t f) {
    static int off = -1;
    if (off < 0) off = getenv("SR_SS_NOSTARTWAIT") != NULL;
    if (off) return;
    uint8_t id = ss_race_id();
    uint64_t t0 = platform_now_ns(), last = 0, inputs = 0;
    int missing = 0;
    while (!g_net_ended) {
        uint64_t now = platform_now_ns();
        if (now - last > 30000000ull) {
            for (int p = 0; p < g_players; p++) if (p != g_me && !g_gone[p]) ss_end_send(p, M_SSAT, f, id, 0);
            last = now;
        }
        missing = 0;
        for (int p = 0; p < g_players; p++) if (p != g_me && !g_gone[p] && g_ss_at[p] != (uint8_t)(id + 1)) missing++;
        if (!missing) break;
        if (now - t0 > g_ss_wait_ns) break;  /* the race goes on; ss_watch deals with a seat that is gone */
        if (!g_ss_host_moved && now - inputs > 16000000ull) { net_send_input(); inputs = now; }
        net_poll(2);
        if (g_inet) relay_direct_pump();  /* as in lockstep's wait: the direct links and the server's member list */
        vi_det_keepalive();  /* the game is held on purpose */
        ping_tick();
        ss_watch(f);
    }
    uint64_t ms = (platform_now_ns() - t0) / 1000000ull;
    rt_log("[ss] frame %u: the start line: waited %llu ms for the other machines%s", f, (unsigned long long)ms,
           missing ? " (not all came: going on without them)" : "");
}

/* frame_pacing.c, at every frame end of an online session: -1 not in a state-sync race, 1 the next iteration runs
 * the game without drawing and without waiting for the retrace, 0 it draws (see "Pace" at the top) */
static int g_ss_slow, g_ss_slow_on = -1;  /* SR_SS_SLOWPACE=0: every machine keeps the one frame (to compare) */
int netplay_ss_skip(void) {
    if (g_ss_slow_on < 0) { const char* e = getenv("SR_SS_SLOWPACE"); g_ss_slow_on = e ? atoi(e) : 1; }
    if (!g_net || g_net_ended || !g_ss_on || !g_ss_pace) { g_ss_skip_row = 0; g_ss_slow = 0; return -1; }
    /* One frame behind our own clock is let be: a single late frame costs no picture. A machine that leaves pictures
     * out all the time (it cannot draw 60 a second) gets no such frame: it would sit a frame further behind for
     * the whole race, and the others would show its racer that much later (OLED Switch against a PC, 2026-12-25:
     * its racer was 7-9 frames old on the PC). g_ss_slow: 8 up for each picture left out, 1 down for each drawn. */
    const int slow = g_ss_slow_on && g_ss_slow > 60;
    int want = slow ? g_ss_own : g_ss_own >= 2 ? g_ss_own - 1 : 0, pull = 0;
    if (!want && g_ss_pull > 0) { want = 1; pull = 1; }
    int cap = pull ? (g_ss_pull >= 30 ? 4 : g_ss_pull >= 8 ? 2 : 1) : want >= 10 ? 4 : want >= 4 ? 2 : 1;
    if (!want || g_ss_skip_row >= cap) { g_ss_skip_row = 0; if (g_ss_slow > 0) g_ss_slow--; return 0; }
    g_ss_skip_row++;
    if (pull) {  /* a frame gained on the others: their packets read one frame less ahead from here on */
        g_ss_pull--; g_ss_pulled++;
        FOR_PEERS(p) for (int k = 0; k < SS_LEADW; k++) g_ss_lead_s[p][k] -= 1.0f;
    } else { g_ss_skipped++; if (g_ss_slow < 400) g_ss_slow += 8; }
    return 1;
}
static void ss_session_reset(void) {
    g_ss_on = 0; g_ss_run = 0; g_ss_races = 0; g_ss_last_go = 0; g_ss_last_id = 0; g_ss_last_delay = 0;
    memset(g_ss_at, 0, sizeof g_ss_at);  /* race numbers start over: a seat's "I am in race N" of the session before is no answer now */
}
static void ss_seat_gone(int p, const char* why) {
    if (p < 0 || p >= g_players || p == g_me) return;
    for (int i = 0; i < SS_RACERS; i++) {
        if (g_ss_owner[i] != p) continue;
        g_ss_owner[i] = g_host;
        g_ss_rframe[i] = 0; g_ss_heal[i] = 0; g_ss_new_owner[i] = 1;
        if (g_is_host) {
            g_ss_took[i] = 1;
            /* what the old owner ever sent is sent on, also where our copy holds the start value again: the others
             * would keep the old owner's last value for it otherwise */
            for (unsigned j = 0; j < GAME_PLAYER_SIZE; j++) if (g_ss_got[i][j]) { g_ss_mask[i][j] = 1; g_ss_since[i][j] = 0; }
        }
        rt_log("[ss] race frame %u: seat %d is gone (%s); its racer %d is the host's from here and the CPU drives it", g_ss_r, p + 1,
               why, i + 1);
    }
    g_ss_pad[p] = k_neutral;
    seat_left_frame(p, g_frame);  /* the banner, the log line, and on the host the racer's CPU flag */
}
static void ss_watch(uint32_t f) {
    static double quiet = -1;
    if (quiet < 0) { const char* e = getenv("SR_SS_QUIET"); quiet = e ? atof(e) : 8.0; if (quiet < 1.0) quiet = 1.0; }
    uint64_t now = platform_now_ns();
    if (g_is_host) {
        for (int p = 0; p < g_players; p++) {
            if (p == g_me) continue;
            if (g_gone[p]) {  /* it said goodbye (or was dropped) and its racer is still its own */
                for (int i = 0; i < SS_RACERS; i++) if (g_ss_owner[i] == p) { ss_seat_gone(p, "it left"); break; }
                continue;
            }
            if (now <= g_peers[p].last_recv_ns || (double)(now - g_peers[p].last_recv_ns) < quiet * 1e9) continue;
            if (!drop_seat(p, "stopped answering (state sync)")) {
                net_end(BYE_LOST, f, "last guest stopped answering", "Connection lost.");
                return;
            }
            ss_seat_gone(p, "no packet for too long");
        }
    } else if (now > g_peers[g_host].last_recv_ns && (double)(now - g_peers[g_host].last_recv_ns) > (quiet + 2.0) * 1e9) {
        if (!ss_host_gone("stopped answering"))
            net_end(BYE_LOST, f, "connection lost: the other player stopped answering (state sync)",
                    "Connection lost: a player stopped answering.\nThe online session has ended.");
    }
}

static int ss_hold(GcPad* pads, uint32_t* fp) {
    uint64_t t0 = platform_now_ns(), last = 0, here = 0;
    uint8_t id = ss_race_id();
    if (menu_screen(NULL) >= 0)
    rt_log("[ss] frame %u (race frame %u): back in the menus (screen %02X) after %u race frames; waiting for the room", *fp, g_ss_r,
           (unsigned)menu_screen(NULL) & 0xFFu, g_ss_r);
    else rt_log("[ss] frame %u (race frame %u): this race's scene is over; waiting for the room, then lockstep until the next start line", *fp, g_ss_r);
    {   /* the places this game ended the race with (the test compares the machines) */
        char t[64]; int n = 0;
        for (int i = 0; i < ss_racer_count(); i++) n += snprintf(t + n, sizeof t - (size_t)n, " %u", 1u + ss_racer(i)[0x102C]);
        rt_log("[ssfin] race %02X ended with the places (racers 1-%d):%s", id, ss_racer_count(), t);
    }
    g_catch_up = 0;
    while (!g_ss_go && !g_net_ended) {
        uint64_t now = platform_now_ns();
        if (g_is_host) {
            int all = 1; uint32_t top = *fp;
            for (int p = 0; p < g_players; p++) {
                if (p == g_me || g_gone[p]) continue;
                if (!g_ss_end_have[p]) all = 0;
                else if (g_ss_end_f[p] > top && g_ss_end_f[p] - *fp <= 36000u) top = g_ss_end_f[p];  /* a number from another machine: only one near ours counts (ten minutes of frames) */
            }
            if (all) { g_ss_go = top + 64; break; }
        } else if (now - last > 30000000ull) {
            ss_end_send(g_host, M_SSEND, *fp, id, 0);
            last = now;
        }
        if (now - here > 250000000ull) {
            /* a machine that waits here sends no racer any more: without a word now and then the machines still
             * in the race took it for gone (a host that was through its screens 13 s before the last player:
             * the others made a new host, the old one dropped them all) */
            for (int p = 0; p < g_players; p++) if (p != g_me && !g_gone[p] && !(p == g_host && !g_is_host)) ss_end_send(p, M_SSEND, *fp, id, 1);
            here = now;
        }
        if (now - t0 > 45000000000ull) {
            net_end(BYE_LOST, *fp, "the room did not meet in the menus after the race (state sync)", "Connection lost.");
            return 0;
        }
        net_poll(2);
        if (g_inet) relay_direct_pump();  /* as in lockstep's wait: the direct links and the server's member list */
        vi_det_keepalive();  /* the game is held on purpose */
        ping_tick();
        ss_watch(*fp);
    }
    if (g_net_ended) return 0;
    uint32_t go = g_ss_go;
    if (!g_is_host && go - *fp - 1u >= 80000u) {  /* the host's number is taken only if it lies shortly after our own frame */
        net_end(BYE_LOST, *fp, "connection lost: the host named a frame far from ours to go on from (state sync)",
                "Connection lost: the room could not go back to the menus together.\nThe online session has ended.");
        return 0;
    }
    uint8_t delay = g_is_host ? 0 : g_ss_go_delay;
    if (g_is_host && g_host != 0) {
        /* A host that took over: the room's input delay was made for the lines to the old host. The lobby's rule
         * (lan_lobby.c: the slowest round trip, in frames, plus one) on this host's own lines; it only goes up, so
         * a delay somebody chose by hand stays. Without it the menus crawled after a hand-over to a far seat
         * (18 ms waited per frame). Lockstep's counters start over at `go` anyway, on every machine. */
        int worst = -1;
        for (int p = 0; p < g_players; p++) {
            if (p == g_me || g_gone[p]) continue;
            int m = median5(&g_peers[p]);
            if (m > worst) worst = m;
        }
        int d = worst >= 0 ? (worst + 16666) / 16667 + 1 : 0;
        if (d > 60) d = 60;
        if (d > g_delay) delay = (uint8_t)d;
    }
    if (g_is_host) {
        g_ss_last_go = go; g_ss_last_id = id; g_ss_last_delay = delay;
        for (int p = 0; p < g_players; p++) if (p != g_me && !g_gone[p]) ss_end_send(p, M_SSGO, go, id, delay);
    }
    if (delay >= 1 && delay <= 60 && delay != g_delay) {
        rt_log("[ss] frame %u: the room's input delay goes from %d to %d frames (the host changed)", *fp, g_delay, delay);
        g_delay = delay;
    }
    ss_resume(go);
    rt_log("[ss] frame %u: lockstep goes on from frame %u (waited %.0f ms for the room; racer records cleared, seed, game time, "
           "timers and load gate set as at a session start)", *fp, go, (double)(platform_now_ns() - t0) / 1e6);
    *fp = go - 1;
    for (int p = 0; p < MAXP; p++) pads[p] = k_neutral;
    return 1;
}
static void ss_race_reset(void) {
    memset(g_ss_mask, 0, sizeof g_ss_mask); memset(g_ss_got, 0, sizeof g_ss_got);
    memset(g_ss_since, 255, sizeof g_ss_since); memset(g_ss_cursor, 0, sizeof g_ss_cursor);
    memset(g_ss_heal, 0, sizeof g_ss_heal); memset(g_ss_new_owner, 0, sizeof g_ss_new_owner);
    memset(g_ss_rframe, 0, sizeof g_ss_rframe); memset(g_ss_fresh, 0, sizeof g_ss_fresh);
    memset(g_ss_vel, 0, sizeof g_ss_vel); memset(g_ss_lastpos, 0, sizeof g_ss_lastpos); memset(g_ss_lastpos_r, 0, sizeof g_ss_lastpos_r);
    memset(g_ss_ptr_seen, 0, sizeof g_ss_ptr_seen); memset(g_ss_elsewhere, 0, sizeof g_ss_elsewhere);
    memset(g_ss_hold_until, 0, sizeof g_ss_hold_until); memset(g_ss_hold_need, 0, sizeof g_ss_hold_need);
    memset(g_ss_peer_r, 0, sizeof g_ss_peer_r); memset(g_ss_peer_ns, 0, sizeof g_ss_peer_ns);
    memset(g_ss_out, 0, sizeof g_ss_out); memset(g_ss_in, 0, sizeof g_ss_in); memset(g_ss_seen, 0, sizeof g_ss_seen);
    memset(g_ss_cool, 0, sizeof g_ss_cool); memset(g_ss_hit_next, 0, sizeof g_ss_hit_next);
    memset(g_ss_fin_done, 0, sizeof g_ss_fin_done); memset(g_ss_fin_r, 0, sizeof g_ss_fin_r);
    memset(g_ss_fin_owed, 0, sizeof g_ss_fin_owed);
    memset(g_ss_ev_out, 0, sizeof g_ss_ev_out); memset(g_ss_ev_seq, 0, sizeof g_ss_ev_seq);
    memset(g_ss_ev_seen, 0, sizeof g_ss_ev_seen); memset(g_ss_ev_seen_n, 0, sizeof g_ss_ev_seen_n);
    memset(g_ss_pend, 0, sizeof g_ss_pend); g_ss_pend_n = 0; g_ss_pick_forced = 0;
    memset(g_ss_bump_in, 0, sizeof g_ss_bump_in); memset(g_ss_bump_out, 0, sizeof g_ss_bump_out);
    memset(g_ss_bump_seen, 0, sizeof g_ss_bump_seen); memset(g_ss_bump_seen_n, 0, sizeof g_ss_bump_seen_n);
    memset(g_ss_end_have, 0, sizeof g_ss_end_have); memset(g_ss_end_f, 0, sizeof g_ss_end_f);
    g_ss_go = 0; g_ss_go_delay = 0; g_ss_fast = 0; g_ss_path = 0; g_ss_r = 0;
    memset(g_ss_took, 0, sizeof g_ss_took); g_ss_host_moved = 0;
}

/* Tag Mode (2026-12-25): two partners share one air gauge. The game keeps the pair's air in a team record (u32 at
 * 81A8BFFC + pair x 0x5C; found by scanning memory for a pair's value at four moments of a race) and every frame
 * adds what each partner's own air changed by to it, then writes it to both. A partner's air arriving from its own
 * machine counted as such a change every frame: the gauge flashed and ran away (testers). So each pair's air has
 * one owner, the machine of the pair's first racer:
 *  - there, a partner driven elsewhere gets the pair's value back after its packet: no change from the network, and
 *    the game itself works out what that partner uses from what it is doing (a boost, a trick);
 *  - on every other machine the owner's value is the pair's: first racer, second racer and the team record. */
#define TAG_TEAM_AIR 0x81A8BFFCu
#define TAG_TEAM_SIZE 0x5Cu
/* Survival (400 the Race Stage, 500 the Battle Stage). The mode keeps a book of its own: a manager task (its address
 * at 81A87284; in its work +0x00 points at the racers' records, 0xD4 bytes each, +0x1C is the Emerald holder's count,
 * +0x24 the count to reach, +0x27 the racer holding the Chaos Emerald), and the last eight bytes of a racer's record
 * (+0xCC hit points, +0xCD the hit points at the start, +0xCE gates passed with the Emerald, +0xD1 its state, 2 =
 * out). Every machine works the book out from what it sees, a moment apart: a two-copy Race Stage had the holder's
 * count at 3 on the host and 2 on the guest, and the host's game decided the match while the guest's raced on. So
 * the book is the host's: it sends it ten times a second (M_SSBOOK) and the other machines write it over theirs
 * every frame. */
#define SURV_MGR 0x81A87284u
#define SURV_REC 0xD4u
static uint8_t g_surv_book[8 + MAXP * 8];
static int g_surv_n;         /* racers in the book we hold; 0 = none yet for this race */
static uint8_t g_surv_id;
static int surv_ram(uint32_t a) { return a >= 0x80000000u && a < 0x80000000u + GUEST_RAM_SIZE - 0x1000u; }
static uint32_t surv_work(uint32_t* recs) {
    const uint32_t mgr = ld32(SURV_MGR);
    if (!surv_ram(mgr)) return 0;
    const uint32_t work = ld32(mgr + 0x10u);
    if (!surv_ram(work)) return 0;
    *recs = ld32(work);
    return surv_ram(*recs) ? work : 0;
}
static void ss_surv(uint32_t r) {
    const uint32_t kind = ld32(GAME_KIND_ADDR);
    if (kind != 400u && kind != 500u) { g_surv_n = 0; return; }
    uint32_t recs = 0;
    const uint32_t work = surv_work(&recs);
    const int n = ss_racer_count();
    if (!work || n < 1 || n > MAXP) return;
    if (g_is_host) {
        if (r % 6u) return;
        uint8_t m[8 + 8 + MAXP * 8] = {'S', 'R', M_SSBOOK, (uint8_t)g_me, ss_race_id(), (uint8_t)n, 0, 0};
        for (int i = 0; i < 4; i++) { m[8 + i] = ld8(work + 0x1Cu + (uint32_t)i); m[12 + i] = ld8(work + 0x24u + (uint32_t)i); }
        for (int k = 0; k < n; k++)
            for (int i = 0; i < 8; i++) m[16 + k * 8 + i] = ld8(recs + (uint32_t)k * SURV_REC + 0xCCu + (uint32_t)i);
        for (int p = 0; p < g_players; p++) if (p != g_me && !g_gone[p]) send_peer(p, m, 16 + n * 8);
        return;
    }
    if (!g_surv_n || g_surv_id != ss_race_id() || g_surv_n != n) return;
    for (int i = 0; i < 4; i++) { st8(work + 0x1Cu + (uint32_t)i, g_surv_book[i]); st8(work + 0x24u + (uint32_t)i, g_surv_book[4 + i]); }
    for (int k = 0; k < n; k++)
        for (int i = 0; i < 8; i++) st8(recs + (uint32_t)k * SURV_REC + 0xCCu + (uint32_t)i, g_surv_book[8 + k * 8 + i]);
}
/* net_handle: M_SSBOOK (seat, race id, racers, 0, 0, the manager's two words, eight bytes a racer) from the host */
static void ss_surv_handle(int p, const uint8_t* m, int len) {
    const int n = len >= 16 ? m[5] : 0;
    if (p != g_host || g_is_host || n < 1 || n > MAXP || len < 16 + n * 8) return;
    memcpy(g_surv_book, m + 8, (size_t)(8 + n * 8));
    g_surv_n = n; g_surv_id = m[4];
}
static void ss_tag_air(void) {
    if (ld32(GAME_KIND_ADDR) != 300u) return;
    const int n = ss_racer_count();
    for (int k = 0; 2 * k + 1 < n && k < 4; k++) {
        const uint32_t a = GAME_PLAYERS + (uint32_t)(2 * k) * GAME_PLAYER_SIZE, b = a + GAME_PLAYER_SIZE;
        const uint32_t team = TAG_TEAM_AIR + (uint32_t)k * TAG_TEAM_SIZE;
        if (g_ss_owner[2 * k] == g_me) {
            if (g_ss_owner[2 * k + 1] != g_me) st32(b + 0x984u, ld32(team));
        } else {
            const uint32_t v = ld32(a + 0x984u);
            st32(b + 0x984u, v);
            st32(team, v);
        }
    }
}
static int g_ss_went, g_ss_inter;   /* this race's racers have left the start line; its scene is over and the next has not begun */
static uint32_t g_ss_inter_n;       /* frames between races so far */
static int ss_step(GcPad* pads, uint32_t* fp) {
    uint32_t f = *fp;
    (void)ss_env();  /* the test switches; the room's choice (g_ss_room) was made when the session began */
    if (!g_ss_room || g_net_ended) { g_ss_on = 0; return 0; }
    if (!g_ss_on) {
        /* the racers are on the start line (race_live, netplay.c: every track gives that sign; the race phase 0xE
         * this waited for until 2026-12-25 is not set on every track, so races there stayed lockstep) */
        int racing = race_live() && ss_kind() && (!ss_story_kind() || find_game_task(0x81838714u));  /* a story: only while its race task is there (what follows a story race also has racer 1 "on the line": a second switch during the results, 2026-12-26) */  /* a plain race only: Tag, Survival, Grand Prix and Story stay lockstep (ss_kind, netplay.c) */
        g_ss_run = racing ? g_ss_run + 1 : 0;
        if (g_ss_run < 30) return 0;
        g_ss_went = g_ss_inter = 0;
        g_ss_wait_ns = 30000000000ull;
        ss_begin(f);
        ss_start_wait(f);
        if (g_net_ended) { g_ss_on = 0; return 0; }
    }
    if (menu_screen(NULL) >= 0) return ss_hold(pads, fp);  /* the race, its results and the way back are over */
    uint32_t r = f - g_ss_f0 + 1;
    {   /* SR_SS_TEST_FALL=<race frame>[,<every n frames>] (tests): our own racer is put far below the track there,
         * so the game brings it back with its fade: what the other machines draw of that is the thing to look at */
        static int at = -1, every;
        if (at < 0) { const char* e = getenv("SR_SS_TEST_FALL"); at = e ? atoi(e) : 0; const char* q = e ? strchr(e, ',') : NULL; every = q ? atoi(q + 1) : 0; }
        uint32_t mine = racer_for_port(g_me);
        if (at > 0 && mine && r >= (uint32_t)at && (r == (uint32_t)at || (every > 0 && (r - (uint32_t)at) % (uint32_t)every == 0))) {
            st32(mine + 0x1E8u, 0xC4FA0000u);  /* y = -2000 */
            rt_log("[ss] r=%u: test: our racer dropped below the track (SR_SS_TEST_FALL)", r);
        }
    }
    g_ss_r = r;
    GcPad local;
    input_get_pad(0, &local);
    auto_spin_pad(g_me, &local, f);
    {   /* SR_TEST_IDLE_END=1 (tests): a player who puts the controller down once their racer has finished */
        static int idle = -1;
        if (idle < 0) idle = getenv("SR_TEST_IDLE_END") != NULL;
        const uint32_t q = idle ? racer_for_port(g_me) : 0;
        if (q && (ld8(q + 0xBCu) || g_ss_inter)) local = k_neutral;
    }
    /* The next race of the same session (2026-12-25). A Grand Prix and a story go from one race to the next with no
     * menu between, so there is nothing for ss_hold to meet in. Each machine goes through what lies between (results,
     * points, scenes, the load) by itself; while its race scene is gone it sends and takes no racers, only a word
     * that it is still here. When its racers stand on the next start line it begins again as at a session's first
     * race: a new race number, new baselines, and the wait for the room (up to two minutes: the others may still be
     * finishing). What lies between listens to player 1 on every machine: there this machine's own player answers,
     * and after five seconds A is pressed for them once a second, so a room moves on together without anyone waiting
     * on one player. */
    const uint32_t kind_now = ld32(GAME_KIND_ADDR);
    const int match_kind = kind_now == 300u || kind_now == 400u || kind_now == 500u;  /* Tag, Survival: the next match begins on the same scene */
    if (ss_chain_kind() || match_kind) {
        const uint32_t own = racer_for_port(g_me);
        const unsigned st = own ? ld8(own + 0x1034u) : 0u;
        const int scene = match_kind || find_game_task(0x81838714u) != 0;  /* Tag and Survival run their own race task: there the racer's state alone says it */
        if (st >= 2u && scene) g_ss_went = 1;
        if (!scene && !g_ss_inter && ss_story_kind()) {
            /* a story: what lies between its races (scenes, the load) runs in lockstep, so the host's START skips a
             * scene for every machine at the same frame. The machines meet here as they do in the menus (ss_hold). */
            g_ss_went = 0;
            g_ss_keep_racers = 1;
            return ss_hold(pads, fp);
        }
        if (!scene && !g_ss_inter && !match_kind) {
            g_ss_inter = 1; g_ss_inter_n = 0;
            rt_log("[ss] frame %u (race frame %u): this race's scene is over; between races (no racers sent or taken)", f, r);
            {   /* the places this game ended the race with (the test compares the machines) */
                char t[64]; int n = 0;
                for (int i = 0; i < ss_racer_count(); i++) n += snprintf(t + n, sizeof t - (size_t)n, " %u", 1u + ss_racer(i)[0x102C]);
                rt_log("[ssfin] race %02X ended with the places (racers 1-%d):%s", ss_race_id(), ss_racer_count(), t);
            }
        }
        if ((g_ss_inter && scene && st == 1u) || (match_kind && g_ss_went && scene && st == 1u && !ld32(0x81A16CC0u))) {
            rt_log("[ss] frame %u: the next race stands on its start line after %u frames between races", f, g_ss_inter_n);
            g_ss_inter = g_ss_went = 0;
            g_ss_wait_ns = 120000000000ull;
            ss_begin(f);
            ss_start_wait(f);
            if (g_net_ended) { g_ss_on = 0; return 0; }
            r = f - g_ss_f0 + 1;
            g_ss_r = r;
        }
        if (g_ss_inter) {
            net_poll(0);
            if (g_inet) relay_chat_pump();
            ping_tick();
            ss_watch(f);
            if (g_net_ended) { g_ss_on = 0; return 0; }
            if (g_ss_inter_n++ % 15u == 0)
                for (int p = 0; p < g_players; p++) if (p != g_me && !g_gone[p]) ss_end_send(p, M_SSEND, f, ss_race_id(), 1);
            local.buttons &= (uint16_t)~(PAD_LOADED_MASK | PAD_SEAT_LEFT | PAD_SEAT_CPU);
            /* START skips a story scene: the host's alone (maintainer, 2026-12-25), and told to the others so the
             * room skips together; each machine presses it where its own game stands */
            if (g_is_host) {
                if ((local.buttons & 0x1000u) && g_ss_inter_n % 4u == 0)
                    for (int p = 0; p < g_players; p++) if (p != g_me && !g_gone[p]) ss_end_send(p, M_SSEND, f, ss_race_id(), 2);
            } else {
                local.buttons &= (uint16_t)~0x1000u;
                if (g_ss_skip_n > 0) { g_ss_skip_n--; local.buttons |= 0x1000u; }
            }
            if (g_ss_inter_n > 300u && g_ss_inter_n % 60u < 4u) local.buttons |= 0x0100u;
            static unsigned notice;  /* the save notice alone: after a second */
            notice = save_notice_up() ? notice + 1 : 0;
            if (notice == 1) rt_log("[ss] frame %u: the save notice is up, %u frames after the race's scene", f, g_ss_inter_n);
            { static unsigned was; if (was && !notice) rt_log("[ss] frame %u: the save notice is answered after %u frames", f, was); was = notice; }
            if (notice > 60u && notice % 30u < 4u) local.buttons |= 0x0100u;
            for (int p = 0; p < MAXP; p++) pads[p] = k_neutral;
            pads[0] = local;
            if (g_me < MAXP) pads[g_me] = local;
            return 1;
        }
    }
    local.buttons &= (uint16_t)~(PAD_LOADED_MASK | PAD_SEAT_LEFT | PAD_SEAT_CPU);
    g_ss_pad[g_me] = local;
    {   /* SR_SS_TEST_STALL=<race frame>:<ms> (tests): this machine stands still once, as at a long hitch */
        static int at = -1, ms;
        if (at < 0) { const char* e = getenv("SR_SS_TEST_STALL"); at = 0; if (e && sscanf(e, "%d:%d", &at, &ms) != 2) at = 0; }
        if (at && r == (uint32_t)at) { rt_log("[ss] r=%u: standing still for %d ms (test)", r, ms); platform_sleep_ns((uint64_t)ms * 1000000ull); at = 0; }
    }
    g_ss_step_ns = platform_now_ns();
    {   /* our own clock: the retraces that passed since the race began against the race frames run. The frame end
         * keeps one or two late retraces for the next frames (vi.c), so a frame behind is not yet a reason */
        int raw = (int32_t)(vi_field_count() - g_ss_tick0) - (int32_t)r;
        if (raw < g_ss_own_base) g_ss_own_base = raw;
        g_ss_own = raw - g_ss_own_base;
        if (g_ss_own > 600) {  /* ten seconds: a machine that cannot run the steps either; it starts again from here */
            rt_log("[sspace] r=%u: %d frames behind our own clock: counting from here again", r, g_ss_own);
            g_ss_own_base = raw; g_ss_own = 0;
        }
        if ((unsigned)g_ss_own > g_ss_own_max) g_ss_own_max = (unsigned)g_ss_own;
    }
    net_poll(0);
    /* the direct links' probes and the question to the online server who is in the room (relay.c direct_pump), once a
     * race frame as lockstep does: without it a machine whose links are all direct (the same home network) said
     * nothing to the server for a whole race, the server let its seat go after 20 s, and the room lost that player
     * on the way back to the menus (OLED with a PC and a Mac at home, 2026-12-25) */
    if (g_inet) relay_chat_pump();
    ping_tick();
    ss_watch(f);
    if (g_net_ended) { g_ss_on = 0; return 0; }
    if (g_ss_clock) {  /* behind another machine's race clock: catch up until level */
        double lead = 0;
        uint64_t now = platform_now_ns();
        FOR_PEERS(p) {
            int rtt = median5(&g_peers[p]);
            if (g_gone[p] || !g_ss_peer_r[p] || rtt < 0) continue;
            double ahead;
            if (g_ss_pace) {  /* the best of its last packets: one that did not wait to be read */
                unsigned n = g_ss_lead_n[p] < SS_LEADW ? g_ss_lead_n[p] : SS_LEADW;
                if (n < 8 || now - g_ss_peer_ns[p] > 500000000ull) continue;
                float best = g_ss_lead_s[p][0];
                for (unsigned k = 1; k < n; k++) if (g_ss_lead_s[p][k] > best) best = g_ss_lead_s[p][k];
                /* the shortest round trip, not the usual one: a ping waits up to a frame at each end before it
                 * is read, and with the usual one every machine saw the others about a frame too far ahead and
                 * all of them kept catching up with each other (three copies: a picture left out every 40) */
                for (int k = 0; k < g_peers[p].rtt_n; k++) if (g_peers[p].rtt_us[k] < g_ss_rtt_lo[p]) g_ss_rtt_lo[p] = g_peers[p].rtt_us[k];
                ahead = best + g_ss_rtt_lo[p] * 30e-6;
            } else ahead = g_ss_peer_r[p] + (double)(now - g_ss_peer_ns[p]) * 60e-9 + rtt * 30e-6 - r;
            if (ahead > lead) lead = ahead;
        }
        int fast = lead > (g_catch_up ? (g_ss_pace ? 0.75 : 0.5) : 2.0);
        static unsigned said;
        if (fast != g_catch_up && said++ < 40)
            rt_log("[ss] race frame %u: %s (the furthest race clock is %.1f frames ahead of ours)", r, fast ? "catching up" : "level", lead);
        g_catch_up = fast;
        g_ss_fast += (unsigned)fast;
        g_ss_pull = fast ? (lead > 60.0 ? 60 : (int)(lead + 0.5)) : 0;
    }
    if (r < 600 && !g_ss_host_moved) net_send_input();  /* a machine still on its way to the switch frame needs the last lockstep inputs */
    int n = ss_racer_count();
    ss_playout(r);
    for (int i = 0; i < n; i++)
        if (g_ss_owner[i] != g_me) ss_apply(i, r);
    ss_tag_air();
    ss_surv(r);
    ss_places();
    ss_pick_frame();
    ss_bump_frame();
    ss_hit_frame(r, &local);
    g_ss_pad[g_me] = local;
    for (int i = 0; i < n; i++) {
        if (g_ss_owner[i] != g_me) continue;
        int mine = racer_for_port(g_me) == GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE;
        /* our own racer every frame; the racers nobody drives 20 times a second, in turns (the server's packet limit) */
        if ((r + (mine ? 0u : (uint32_t)i)) % (uint32_t)ss_rate(mine) == 0) ss_send_racer(i, r, mine ? &local : NULL);
    }
    for (int p = 0; p < g_players; p++) pads[p] = g_gone[p] ? k_neutral : g_ss_pad[p];
    ss_report(f, r);
    return 1;
}

/* cpu_racers.c: racer i (0-7) is driven by this machine; in a state-sync room every other racer arrives as bytes of its owner's memory
 * (Unfair's rings are given by the owner only). */
int netplay_racer_is_ours(unsigned i) { return !g_ss_on || (i < SS_RACERS && g_ss_owner[i] == g_me); }
/* cpu_racers.c: a state-sync race is on: its marks in the track's path and what follows from them are off (see careful() there) */
int netplay_state_sync_race(void) { return g_ss_on; }
