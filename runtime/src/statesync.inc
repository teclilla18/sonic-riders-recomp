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
 *  - sender: every byte of an owned racer that has ever differed from the baseline is sent each frame, as runs of
 *    (offset, length, bytes) in packets of at most SS_PKT bytes, each usable by itself (UDP may lose any of them);
 *  - receiver: the runs land in a copy of the racer; at each frame end that copy is written over the live racer,
 *    word by word, except words that hold a pointer into game memory on either side (heap addresses differ once
 *    the games differ) and the ranges the drawing code keeps per device (seats.c).
 * Between two packets the receiving game steps the racer itself with the sender's last controller, so the game's
 * own physics fill the gaps.
 *
 * Race clocks: the machines reach the switch frame at different moments (a guest runs behind its host by about the
 * network delay), so one would see the others far in the past and be seen almost live. Each machine estimates where
 * the others' race clocks are now (newest race frame received + the time since + half the measured round trip) and,
 * when it is behind, runs a little faster until it is level (the frame clock's catch-up pace, vi.c); nobody slows
 * down. SR_SS_CLOCK=0 turns that off.
 *
 * SR_SS_EXTRAP=1: the received position is moved on by the racer's last movement times the packet's age.
 * SR_SS_SKIP=<from>-<to>[,...] (hex offsets): more ranges of the racer record that stay local.
 * SR_SS_ONLY=<from>-<to>[,...]: only these ranges are taken from packets.
 * SR_SS_NEARPTR=<bytes, hex>: an address word is taken when it is within that distance of ours (0 = never).
 * SR_SS_SHOT=<race frame>[,...]: a picture at those frames of the race (the same race frame on every machine).
 * SR_SS_LOG=<n>: a summary line every n frames (default 300) and a position line for every racer every 30. */
enum { SS_PKT = 1000 /* the online server passes 1024 bytes on */, SS_HDR = 20, SS_RACERS = 8, SS_POS = 0x1E4 };

static int g_ss_env = -1, g_ss_on, g_ss_extrap, g_ss_clock = 1, g_ss_log = 300;
static uint32_t g_ss_peer_r[MAXP]; static uint64_t g_ss_peer_ns[MAXP];  /* each seat's newest race frame, and when it came */
static unsigned g_ss_fast;                                 /* frames run at the catch-up pace (since the last summary) */
static uint32_t g_ss_f0;                                   /* the session frame the switch happened at */
static unsigned g_ss_run;                                  /* frames of a running race seen in a row */
static int g_ss_owner[SS_RACERS];                          /* the seat that owns racer i */
static uint8_t g_ss_base[SS_RACERS][GAME_PLAYER_SIZE];     /* the racers at the switch: equal on every machine */
static uint8_t g_ss_mask[SS_RACERS][GAME_PLAYER_SIZE];     /* sender: 1 = this byte has differed from the baseline */
static uint8_t g_ss_remote[SS_RACERS][GAME_PLAYER_SIZE];   /* receiver: the newest bytes of a racer owned elsewhere */
static uint8_t g_ss_got[SS_RACERS][GAME_PLAYER_SIZE];      /* receiver: 1 = received at least once */
static uint8_t g_ss_prev[SS_RACERS][GAME_PLAYER_SIZE];     /* sender: the racer one frame ago (bytes changed per frame) */
static uint32_t g_ss_rframe[SS_RACERS];                    /* receiver: the newest race frame of that racer */
static float g_ss_vel[SS_RACERS][3];                       /* receiver: movement per frame between its last two frames */
static float g_ss_lastpos[SS_RACERS][3]; static uint32_t g_ss_lastpos_r[SS_RACERS];
static int g_ss_fresh[SS_RACERS];                          /* receiver: a newer frame arrived since the last apply */
static GcPad g_ss_pad[MAXP];                               /* the newest controller of each seat */
static uint8_t g_ss_ptr_seen[SS_RACERS][GAME_PLAYER_SIZE / 4];
static struct {
    unsigned frames, pkts, bytes, mask, changed, recv, stale, applied, ptr_skips, age_n, age_max, late;
    double age_sum, err_sum, err_max; unsigned err_n;
} g_ss_st;

static uint8_t* ss_racer(int i) { return mem_phys((GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE) & 0x3FFFFFFFu); }
static uint32_t ss_be32(const uint8_t* b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }
static float ss_bef(const uint8_t* b) { uint32_t v = ss_be32(b); float f; memcpy(&f, &v, 4); return f; }
static void ss_putf(uint8_t* b, float f) { uint32_t v; memcpy(&v, &f, 4); b[0] = (uint8_t)(v >> 24); b[1] = (uint8_t)(v >> 16); b[2] = (uint8_t)(v >> 8); b[3] = (uint8_t)v; }
/* a word that is an address in game memory, outside the racer array (racers may point at each other: the same
 * addresses on every machine). As a float such a word would be a negative number below 1e-37: not a real value. */
static int ss_is_ptr(uint32_t v) {
    if (v >= GAME_PLAYERS && v < GAME_PLAYERS + SS_RACERS * GAME_PLAYER_SIZE) return 0;
    return v >= 0x80003000u && v < 0x81C00000u;
}
/* kept per device by the drawing code and the loader thread (seats.c seats_sim_hash): never taken from a packet */
static struct { unsigned from, to; } g_ss_skip[16], g_ss_only[16];
static int g_ss_nskip, g_ss_nonly; static uint32_t g_ss_nearptr;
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
static int ss_local_only(unsigned off) {
    for (int i = 0; i < g_ss_nskip; i++) if (off + 4 > g_ss_skip[i].from && off < g_ss_skip[i].to) return 1;
    if (g_ss_nonly) {
        int in = 0;
        for (int i = 0; i < g_ss_nonly; i++) if (off + 4 > g_ss_only[i].from && off < g_ss_only[i].to) in = 1;
        if (!in) return 1;
    }
    static const struct { uint16_t from, to; } k[] = {
        {0x000, 0x004}, {0x00C, 0x0BA}, {0x0BE, 0x0BF}, {0xDC4, 0xE74}, {0xFD8, 0xFDC}, {0x1000, 0x1004}, {0x1036, 0x1037} };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) if (off + 4 > k[i].from && off < k[i].to) return 1;
    return 0;
}

static int ss_env(void) {
    if (g_ss_env < 0) {
        g_ss_env = getenv("SR_SS") && atoi(getenv("SR_SS"));
        g_ss_extrap = getenv("SR_SS_EXTRAP") && atoi(getenv("SR_SS_EXTRAP"));
        g_ss_nskip = ss_ranges(getenv("SR_SS_SKIP"), g_ss_skip);
        g_ss_nonly = ss_ranges(getenv("SR_SS_ONLY"), g_ss_only);
        if (getenv("SR_SS_NEARPTR")) g_ss_nearptr = (uint32_t)strtoul(getenv("SR_SS_NEARPTR"), NULL, 16);
        if (getenv("SR_SS_CLOCK")) g_ss_clock = atoi(getenv("SR_SS_CLOCK"));
        if (getenv("SR_SS_LOG")) g_ss_log = atoi(getenv("SR_SS_LOG"));
        if (g_ss_log < 1) g_ss_log = 300;
    }
    return g_ss_env;
}

static int ss_racer_count(void) {
    uint32_t n = ld32(GAME_TOP_MODE);
    return n >= 1 && n <= SS_RACERS ? (int)n : SS_RACERS;
}

static void ss_begin(uint32_t f) {
    g_ss_on = 1; g_ss_f0 = f; g_catch_up = 0;
    memset(&g_ss_st, 0, sizeof g_ss_st);
    char who[96]; int n = 0;
    for (int i = 0; i < SS_RACERS; i++) {
        memcpy(g_ss_base[i], ss_racer(i), GAME_PLAYER_SIZE);
        memcpy(g_ss_remote[i], g_ss_base[i], GAME_PLAYER_SIZE);
        memcpy(g_ss_prev[i], g_ss_base[i], GAME_PLAYER_SIZE);
        g_ss_owner[i] = g_host;
        for (int p = 0; p < g_players; p++)
            if (!g_gone[p] && racer_for_port(p) == GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE) g_ss_owner[i] = p;
        n += snprintf(who + n, sizeof who - (size_t)n, " %d", g_ss_owner[i] + 1);
    }
    for (int p = 0; p < MAXP; p++) g_ss_pad[p] = k_neutral;
    rt_log("[ss] frame %u: state sync on (seat %d of %d, %d racers; racer owners:%s; extrapolation %s; word order %s)",
           f, g_me + 1, g_players, ss_racer_count(), who, g_ss_extrap ? "on" : "off",
           ld32(GAME_PLAYERS) == ss_be32(ss_racer(0)) ? "ok" : "UNEXPECTED");
}

static void ss_flush(const uint8_t* m, int len) {
    for (int p = 0; p < g_players; p++) {
        if (p == g_me || g_gone[p] || !g_peers[p].addr.sin_port) continue;
        send_peer(p, m, len);
        g_ss_st.pkts++; g_ss_st.bytes += (unsigned)len;
    }
}
static int ss_header(uint8_t* m, int i, uint32_t r, const GcPad* pad) {
    m[0] = 'S'; m[1] = 'R'; m[2] = M_STATE; m[3] = (uint8_t)g_me; m[4] = (uint8_t)i;
    m[5] = pad ? 1 : 0; m[6] = m[7] = 0;
    put32(m + 8, r);
    if (pad) pack(pad, m + 12); else memset(m + 12, 0, 8);
    return SS_HDR;
}
/* one racer's bytes to every other seat we have an address for */
static void ss_send_racer(int i, uint32_t r, const GcPad* pad) {
    const uint8_t* cur = ss_racer(i);
    uint8_t* mask = g_ss_mask[i];
    for (unsigned j = 0; j < GAME_PLAYER_SIZE; j++) {
        if (cur[j] != g_ss_base[i][j]) mask[j] = 1;
        if (pad) { g_ss_st.changed += cur[j] != g_ss_prev[i][j]; g_ss_st.mask += mask[j]; }  /* numbers for our own racer */
    }
    memcpy(g_ss_prev[i], cur, GAME_PLAYER_SIZE);
    uint8_t m[SS_PKT];
    int len = ss_header(m, i, r, pad);
    for (unsigned j = 0; j < GAME_PLAYER_SIZE;) {
        while (j < GAME_PLAYER_SIZE && !mask[j]) j++;
        if (j >= GAME_PLAYER_SIZE) break;
        unsigned end, quiet = 0;  /* a run ends where four bytes in a row never changed */
        for (end = j; end < GAME_PLAYER_SIZE && quiet < 4; end++) quiet = mask[end] ? 0 : quiet + 1;
        end -= quiet;
        while (j < end) {
            if (SS_PKT - len < 12) { ss_flush(m, len); len = ss_header(m, i, r, pad); }
            unsigned room = (unsigned)(SS_PKT - len - 4), take = end - j < room ? end - j : room;
            m[len] = (uint8_t)j; m[len + 1] = (uint8_t)(j >> 8); m[len + 2] = (uint8_t)take; m[len + 3] = (uint8_t)(take >> 8);
            memcpy(m + len + 4, cur + j, take);
            len += 4 + (int)take; j += take;
        }
    }
    ss_flush(m, len);  /* the last one; with nothing changed yet, the frame number and the controller alone */
}

/* net_handle: a racer's bytes from the seat that owns it */
static void ss_handle(int p, const uint8_t* m, int len) {
    if (!g_ss_on || len < SS_HDR || m[3] != p || m[4] >= SS_RACERS) return;  /* before our switch: the next frame's packets repeat it all */
    int i = m[4];
    if (g_ss_owner[i] != p) return;
    uint32_t r = get32(m + 8);
    g_ss_st.recv++;
    if (r < g_ss_rframe[i]) { g_ss_st.stale++; return; }  /* an older frame arriving late */
    if (r > g_ss_rframe[i]) {
        g_ss_rframe[i] = r; g_ss_fresh[i] = 1;
        if (m[5] & 1) { unpack(m + 12, &g_ss_pad[p]); g_ss_peer_r[p] = r; g_ss_peer_ns[p] = platform_now_ns(); }
    }
    for (int at = SS_HDR; at + 4 <= len;) {
        unsigned off = (unsigned)m[at] | (unsigned)m[at + 1] << 8, n = (unsigned)m[at + 2] | (unsigned)m[at + 3] << 8;
        at += 4;
        if (off + n > GAME_PLAYER_SIZE || at + (int)n > len) return;
        memcpy(g_ss_remote[i] + off, m + at, n);
        memset(g_ss_got[i] + off, 1, n);
        at += (int)n;
    }
}

/* the newest received bytes of a racer owned elsewhere, over the live racer */
static void ss_apply(int i, uint32_t r) {
    if (!g_ss_rframe[i]) return;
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
    for (unsigned w = 0; w < GAME_PLAYER_SIZE; w += 4) {
        if (!(g_ss_got[i][w] | g_ss_got[i][w + 1] | g_ss_got[i][w + 2] | g_ss_got[i][w + 3])) continue;
        uint32_t rv = ss_be32(rem + w), lv = ss_be32(live + w);
        if (rv == lv || ss_local_only(w)) continue;
        int close_by = g_ss_nearptr && ss_is_ptr(rv) && ss_is_ptr(lv) && (rv > lv ? rv - lv : lv - rv) <= g_ss_nearptr;
        if (!close_by && (ss_is_ptr(rv) || ss_is_ptr(lv))) {
            g_ss_st.ptr_skips++;
            if (!g_ss_ptr_seen[i][w / 4]) {
                g_ss_ptr_seen[i][w / 4] = 1;
                rt_log("[ss] racer %d +0x%03X holds an address (ours %08X, theirs %08X): left alone", i + 1, w, lv, rv);
            }
            continue;
        }
        memcpy(live + w, rem + w, 4);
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
            if ((int)r == shots[i]) { void overlay_request_screenshot(void); overlay_request_screenshot(); rt_log("[ss] picture at race frame %u", r); }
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
    double mine = (double)n;
    rt_log("[ss] frame %u (race frame %u): sent %.1f packets, %.0f bytes a frame (%u racers; our own: %.0f bytes ever changed, %.0f changed "
           "per frame); received %.1f packets a frame (%u older ones dropped); age of the others' racers %.2f frames "
           "(most %u, %u ahead of us); our guess was off by %.2f units (most %.2f); %u address words left alone; %u frames at catch-up pace",
           f, r, (double)g_ss_st.pkts / n, (double)g_ss_st.bytes / n, own, (double)g_ss_st.mask / mine,
           (double)g_ss_st.changed / mine, (double)g_ss_st.recv / n, g_ss_st.stale,
           g_ss_st.age_n ? g_ss_st.age_sum / g_ss_st.age_n : 0, g_ss_st.age_max, g_ss_st.late,
           g_ss_st.err_n ? g_ss_st.err_sum / g_ss_st.err_n : 0, g_ss_st.err_max, g_ss_st.ptr_skips, g_ss_fast);
    g_ss_fast = 0;
    memset(&g_ss_st, 0, sizeof g_ss_st);
}

/* netplay_latch, in a session: 1 = state sync made this frame's controllers (and the lockstep step is skipped) */
static int ss_step(GcPad* pads, uint32_t f) {
    if (!ss_env() || g_net_ended) return 0;
    if (!g_ss_on) {
        int racing = menu_screen(NULL) < 0 && ld32(GAME_RACE_PHASE) == 0xEu &&
                     (GAME_MODE() == GAME_TOP_MODE_RACE || GAME_MODE() == GAME_TOP_MODE_MULTIPLAYER);
        g_ss_run = racing ? g_ss_run + 1 : 0;
        if (g_ss_run < 30) return 0;
        ss_begin(f);
    }
    uint32_t r = f - g_ss_f0 + 1;
    GcPad local;
    input_get_pad(0, &local);
    auto_spin_pad(g_me, &local, f);
    local.buttons &= (uint16_t)~(PAD_LOADED_MASK | PAD_SEAT_LEFT | PAD_SEAT_CPU);
    g_ss_pad[g_me] = local;
    net_poll(0);
    ping_tick();
    if (g_ss_clock) {  /* behind another machine's race clock: run a little faster until level */
        double lead = 0;
        uint64_t now = platform_now_ns();
        FOR_PEERS(p) {
            int rtt = median5(&g_peers[p]);
            if (g_gone[p] || !g_ss_peer_r[p] || rtt < 0) continue;
            double est = g_ss_peer_r[p] + (double)(now - g_ss_peer_ns[p]) * 60e-9 + rtt * 30e-6;
            if (est - r > lead) lead = est - r;
        }
        int fast = lead > (g_catch_up ? 0.5 : 2.0);
        static unsigned said;
        if (fast != g_catch_up && said++ < 12)
            rt_log("[ss] race frame %u: %s (the furthest race clock is %.1f frames ahead of ours)", r, fast ? "catching up" : "level", lead);
        g_catch_up = fast;
        g_ss_fast += (unsigned)fast;
    }
    if (r < 600) net_send_input();  /* a machine still on its way to the switch frame needs the last lockstep inputs */
    int n = ss_racer_count();
    for (int i = 0; i < n; i++)
        if (g_ss_owner[i] != g_me) ss_apply(i, r);
    for (int i = 0; i < n; i++) {
        if (g_ss_owner[i] != g_me) continue;
        int mine = racer_for_port(g_me) == GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE;
        /* our own racer every frame; the racers nobody drives 20 times a second, in turns (the server's packet limit) */
        if (mine || (r + (uint32_t)i) % 3 == 0) ss_send_racer(i, r, mine ? &local : NULL);
    }
    for (int p = 0; p < g_players; p++) pads[p] = g_gone[p] ? k_neutral : g_ss_pad[p];
    ss_report(f, r);
    return 1;
}
