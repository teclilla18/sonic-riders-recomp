/* Computer racers: measurements (SR_CPULOG=1). docs/notes/cpu-racers.md has the facts found with it. */
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#define MKDIR(p) mkdir(p, 0777)
#endif
#include "game_addrs.h"
#include "runtime.h"
#include "settings.h"

#define R_GEAR     0xBBu
#define R_CPU      0xBCu
#define R_IS_CPU   0xBDu
#define R_AIR      0x984u
#define R_REWARD   0x988u
#define R_SPEED    0xAACu
#define R_FLAGS    0xA28u     /* bit 0x400 boosting */
#define R_COURSE   0x820u     /* the computer racers' path: +0x08 points (12 bytes), +0x0C nodes (0x30 bytes) */
#define R_NODE     0x836u
#define R_HELP     0x7F8u     /* f32 added to the top speed by the gap */
#define R_LEVEL    0x847u
#define R_ORDER    0x84Bu
#define R_BOOSTS   0x849u
#define R_ABILITY  0xBD0u
#define R_INDEX    0x1029u
#define R_LAP      0x102Au
#define R_RLEVEL   0x102Eu
#define R_STATE    0x1034u
#define RACE_CLOCK 0x81A16E40u

typedef struct {
    uint8_t live, lap, state, boosting, done;
    uint16_t node;
    unsigned pits, spins, falls, steps, boosts, tricks, rank[8], rails, flies, foot, laps_boosts, attacks, short_nodes, mark_boost, mark_jump;
    double air, speed, help;
    unsigned lap_start;
} Seen;
static Seen g_seen[8];

static unsigned clock_now(void) { return ld8(RACE_CLOCK) + 100u * ld8(RACE_CLOCK + 1u) + 6000u * ld8(RACE_CLOCK + 2u); }

static int log_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("SR_CPULOG") ? atoi(getenv("SR_CPULOG")) : 0;
    return on;
}

static void report(uint32_t racer, unsigned n, Seen* s, const char* what) {
    unsigned t = clock_now(), k = s->steps ? s->steps : 1u;
    rt_log("[cpulog] %s racer %u cpu %u char %u gear %u lap %u time %.2f lap %.2f boosts %u air %.2f speed %.1f help %.1f "
           "tricks %u ranks C%u B%u A%u AA%u S%u SS%u X%u rails %u flies %u foot %u falls %u spins %u pits %u attacks %u place %u row %d short %u marks %u/%u",
           what, n, ld8(racer + R_IS_CPU), ld8(racer + 0xBAu), ld8(racer + R_GEAR), s->lap, t / 100.0, (t - s->lap_start) / 100.0,
           s->boosts, s->air / k, s->speed / k, s->help / k, s->tricks, s->rank[0], s->rank[1], s->rank[2], s->rank[3], s->rank[4],
           s->rank[5], s->rank[6], s->rails, s->flies, s->foot, s->falls, s->spins, s->pits, s->attacks, ld8(racer + 0x102Cu) + 1u,
           5 + ld8(racer + R_ORDER) - ld8(racer + R_LEVEL), s->short_nodes, s->mark_boost, s->mark_jump);
    uint8_t state = s->state, boosting = s->boosting;
    uint16_t node = s->node;
    memset(s, 0, sizeof *s);
    s->live = 1; s->state = state; s->boosting = boosting; s->node = node; s->lap_start = t;
}

static void log_course(uint32_t racer) {
    uint32_t c = ld32(racer + R_COURSE);
    if (c < 0x80000000u || c >= 0x82800000u) return;
    unsigned count = (ld32(c + 16u) - ld32(c + 12u)) / 0x30u, bits[16] = {0}, slow = 0, need[33] = {0}, routes = 0;
    rt_log("[cpulog] course %08X: %08X %08X %08X %08X %08X %08X track %u kind %u", c, ld32(c), ld32(c + 4), ld32(c + 8), ld32(c + 12),
           ld32(c + 16), ld32(c + 20), ld32(0x81A16CA8u), ld32(0x81A16CA0u));
    if (count > 4096u) count = 4096u;
    for (unsigned i = 0; i < count; i++) {
        uint32_t node = ld32(c + 12u) + 0x30u * i;
        for (int b = 0; b < 16; b++) bits[b] += ld16(node + 6u) >> b & 1u;
        slow += ldf32(node + 0xCu) > 0.0f;
        need[ld16(node + 4u) <= 32u ? ld16(node + 4u) : 32u]++;
        routes += ld8(node + 0x2Cu) > 0;
        if (log_on() >= 3)
            rt_log("[cpunode] %u point %u need %u flags %04X speed %.1f turn %.1f trick %u/%u prio %u weight %u at %.0f %.0f %.0f", i, ld16(node + 2u),
                   ld16(node + 4u), ld16(node + 6u), (double)ldf32(node + 0xCu), (double)ldf32(node + 0x10u), ld32(node + 0x14u), ld32(node + 0x18u),
                   ld8(node + 0x2Cu), ld8(node + 0x2Du), (double)ldf32(ld32(c + 8u) + 12u * ld16(node + 2u)),
                   (double)ldf32(ld32(c + 8u) + 12u * ld16(node + 2u) + 4u), (double)ldf32(ld32(c + 8u) + 12u * ld16(node + 2u) + 8u));
    }
    rt_log("[cpulog] nodes %u flags 1:%u 2:%u 4:%u 8:%u 10:%u 20:%u 40:%u 80:%u 100:%u 200:%u 400:%u 800:%u 1000:%u 2000:%u 4000:%u 8000:%u; speed limit %u; "
           "need type 1:%u 2:%u 3:%u other:%u; priority > 0: %u", count, bits[0], bits[1], bits[2], bits[3], bits[4], bits[5], bits[6], bits[7],
           bits[8], bits[9], bits[10], bits[11], bits[12], bits[13], bits[14], bits[15], slow, need[1], need[2], need[3],
           count - need[0] - need[1] - need[2] - need[3], routes);
}

/* A race in a few lines of every log: the level, and each racer's laps, time and place at the end (nothing is written to the game) */
static void race_report(uint32_t racer) {
    static struct { uint8_t lap, over; unsigned at, laps[3]; } r[8];
    static int told;
    unsigned n = ld8(racer + R_INDEX), t = clock_now(), lap = ld8(racer + R_LAP);
    if (n >= 8) return;
    if (!t) { memset(&r[n], 0, sizeof r[n]); told = 0; return; }
    if (r[n].over) return;
    if (!told) { told = 1; rt_log("[race] track %u kind %u, computer racers: %d", ld32(0x81A16CA8u), ld32(0x81A16CA0u), settings_cpu_level()); }
    int over = (ld32(racer + 0xBA8u) & 0x00080000u) != 0;
    if (lap == r[n].lap && !over) return;
    if (r[n].lap >= 1 && r[n].lap <= 3) r[n].laps[r[n].lap - 1] = t - r[n].at;
    r[n].lap = (uint8_t)lap; r[n].at = t;
    if (!over) return;
    r[n].over = 1;
    unsigned* l = r[n].laps;
    rt_log("[race] %s racer %u char %u gear %u: %u:%05.2f laps %.2f %.2f %.2f place %u", ld8(racer + R_IS_CPU) ? "computer" : "player", n + 1, ld8(racer + 0xBAu), ld8(racer + R_GEAR),
           t / 6000u, (t % 6000u) / 100.0, l[0] / 100.0, l[1] / 100.0, l[2] / 100.0, ld8(racer + 0x102Cu) + 1u);
}

/* 81815ED0: after the racer's driver, before the fuel step takes the air rewards */
/* ---- Learned laps (user, 2026-12-31: "racers that learn from my best laps"). Player 1's best lap of a track is kept as his speed at every
 * point of the computer racers' path: saves/learned/track<nn>.txt, written when a lap beats the one on file. Unfair's racers are brought up
 * to that speed wherever they ride slower (learned_pace), so they are at least as quick as the player ever was there. All of it is this
 * machine's own: used and recorded only in plain offline play (netplay_own_save: no room, no recording), never part of a room's race.
 * Recording writes nothing into the game, so Original stays as it is. SR_CPU_LEARN_FROM=<racer 0-7> (tests): that racer's laps, a
 * computer racer's too. */
enum { LEARN_POINTS = 1024, SPOTS_MAX = 1500, SPOT_EVERY = 6, SPOT_LEAD = 8 };
/* where he was, ten times a second: the line he rode. node: the path point nearest to him (0xFFFF none); flags: 1 riding on the road, 2 a
 * boost began there */
typedef struct { float x, y, z; uint16_t node; uint8_t flags; } Spot;
typedef struct { unsigned track, count, key, time, seen, spots; uint16_t v[LEARN_POINTS]; Spot s[SPOTS_MAX]; } Lap;  /* v: km/h x 10, 0 = he was never near that point */
/* each computer racer on the learned line: the spot he is at, whether his aim is ours, a boost to press at the end of the driver's step */
static struct { int at, on, close; unsigned steps, held, boosts, sets; uint8_t boost; } g_line[8];
static Lap g_best, g_lap;
static int g_best_ok;  /* 0 not looked for yet, 1 on file, -1 none */
const char* own_ach_saves_dir(void);
int netplay_own_save(void);

static int learn_from(void) {
    static int from = -2;
    if (from == -2) from = getenv("SR_CPU_LEARN_FROM") ? atoi(getenv("SR_CPU_LEARN_FROM")) : -1;
    return from;
}
static int learn_allowed(void) {
    uint32_t kind = ld32(0x81A16CA0u);
    return netplay_own_save() && kind != 200u && kind != 300u && kind != 400u && kind != 500u;
}
/* the path of this race (every racer points at the same one; a player's own pointer is not relied on) */
static uint32_t learn_course(unsigned* count) {
    for (unsigned i = 0; i < 8u && i < ld32(0x8021B8C0u); i++) {
        uint32_t r = 0x81A0D740u + 0x1080u * i, c = ld32(r + R_COURSE);
        if (!ld8(r + R_IS_CPU) || c < 0x80000000u || c >= 0x81C00000u) continue;
        uint32_t points = ld32(c + 8u), nodes = ld32(c + 0xCu), n = (ld32(c + 0x10u) - nodes) / 0x30u;
        if (points < 0x80000000u || points >= 0x81C00000u || nodes < 0x80000000u || nodes >= 0x81C00000u || !n || n > LEARN_POINTS) continue;
        *count = n;
        return c;
    }
    return 0;
}
static void learn_path(char* out, size_t n, unsigned track) { snprintf(out, n, "%s/learned/track%02u.txt", own_ach_saves_dir(), track); }
/* a lap on file belongs to this path only: the same number of points at the same places (a changed track starts anew) */
static unsigned learn_key(uint32_t c, unsigned count) {
    uint32_t points = ld32(c + 8u), nodes = ld32(c + 0xCu);
    unsigned key = count;
    for (unsigned i = 0; i < count; i++) {
        uint32_t at = points + 0xCu * ld16(nodes + 0x30u * i + 2u);
        key = key * 31u + ld32(at) + ld32(at + 4u) * 7u + ld32(at + 8u) * 13u;
    }
    return key;
}
static void learn_open(uint32_t c, unsigned count) {
    unsigned track = ld32(0x81A16CA8u);
    if (g_best_ok && g_lap.track == track && g_lap.count == count) return;
    memset(&g_lap, 0, sizeof g_lap);
    memset(&g_best, 0, sizeof g_best);
    g_lap.track = track; g_lap.count = count; g_lap.key = learn_key(c, count);
    g_best_ok = -1;
    char path[320];
    if (!own_ach_saves_dir()[0]) return;
    learn_path(path, sizeof path, track);
    FILE* f = fopen(path, "r");
    if (!f) return;
    unsigned version = 0, n = 0;
    if (fscanf(f, "learned %u track %u points %u key %x time %u", &version, &g_best.track, &g_best.count, &g_best.key, &g_best.time) == 5 && version == 2u &&
        g_best.track == track && g_best.count == count && g_best.key == g_lap.key && g_best.time) {
        unsigned v, spots = 0;
        while (n < count && fscanf(f, "%u", &v) == 1) g_best.v[n++] = (uint16_t)(v > 9999u ? 9999u : v);
        if (n == count && fscanf(f, " spots %u", &spots) == 1 && spots <= SPOTS_MAX) {
            int x, y, z; unsigned node, flags;
            while (g_best.spots < spots && fscanf(f, "%d %d %d %u %u", &x, &y, &z, &node, &flags) == 5) {
                Spot* p = &g_best.s[g_best.spots++];
                p->x = (float)x / 10.0f; p->y = (float)y / 10.0f; p->z = (float)z / 10.0f; p->node = (uint16_t)node; p->flags = (uint8_t)flags;
            }
            if (g_best.spots != spots) n = 0;
        } else n = 0;
    }
    fclose(f);
    if (n == count) { g_best_ok = 1; rt_log("[learn] track %u: the player's best lap on file, %u.%02u s", track, g_best.time / 100u, g_best.time % 100u); }
    else memset(&g_best, 0, sizeof g_best);
}
static void learn_save(void) {
    char path[320], tmp[330];
    if (!own_ach_saves_dir()[0]) return;
    snprintf(path, sizeof path, "%s/learned", own_ach_saves_dir());
    MKDIR(path);
    learn_path(path, sizeof path, g_best.track);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE* f = fopen(tmp, "w");
    if (!f) { rt_log("[learn] cannot write %s", tmp); return; }
    fprintf(f, "learned 2 track %u points %u key %08x time %u\n", g_best.track, g_best.count, g_best.key, g_best.time);
    for (unsigned i = 0; i < g_best.count; i++) fprintf(f, "%u%c", g_best.v[i], i % 16u == 15u ? '\n' : ' ');
    fprintf(f, "\nspots %u\n", g_best.spots);
    for (unsigned i = 0; i < g_best.spots; i++) {
        const Spot* p = &g_best.s[i];
        fprintf(f, "%d %d %d %u %u\n", (int)(p->x * 10.0f), (int)(p->y * 10.0f), (int)(p->z * 10.0f), p->node, p->flags);
    }
    fclose(f);
    remove(path);
    rename(tmp, path);
}
/* cpu_racer_log, every racer, every step */
static int learning_on(void);
static void learn_record(uint32_t racer) {
    static unsigned lap_was, lap_at, over, tick;
    static int timer_was, boosted;
    unsigned n = ld8(racer + R_INDEX), t = clock_now(), lap = ld8(racer + R_LAP), count = 0;
    if (!learning_on()) return;  /* nothing is recorded or read while the level in use does not learn */
    if (learn_from() >= 0 ? (int)n != learn_from() : n != 0u) return;
    if (!t) { lap_was = 0; over = 0; g_best_ok = 0; memset(g_line, 0, sizeof g_line); return; }
    int done = (ld32(racer + 0xBA8u) & 0x00080000u) != 0;
    /* a player's racer: never a computer racer's, and not while the game drives it (it takes over at the line: that lap still counts) */
    if (!learn_allowed()) return;
    uint32_t c = learn_course(&count);
    if (!c) return;
    learn_open(c, count);  /* the lap on file is for the computer racers, whoever rides this racer */
    if (over || (learn_from() < 0 && (ld8(racer + R_IS_CPU) || (ld8(racer + R_CPU) && !done)))) return;
    if (lap != lap_was || done) {
        if (lap_was >= 1u && g_lap.seen >= count / 4u + 4u) {  /* a whole lap: he was near a quarter of the points at least (shortcuts skip many) */
            g_lap.time = t - lap_at;
            if (!g_best.time || g_lap.time < g_best.time) {
                g_best = g_lap; g_best_ok = 1;
                if (g_best.spots >= SPOTS_MAX) g_best.spots = 0;  /* a lap of 150 s or more: the line would not close; the speeds are kept */
                learn_save();
                rt_log("[learn] track %u: a new best lap learned, %u.%02u s (%u of %u points, a line of %u spots)", g_lap.track, g_lap.time / 100u, g_lap.time % 100u, g_lap.seen, count, g_lap.spots);
            }
        }
        memset(g_lap.v, 0, sizeof g_lap.v); g_lap.seen = 0; g_lap.spots = 0;
        lap_was = lap; lap_at = t; over = (unsigned)done;
        if (done) return;
    }
    if (lap < 1u) return;
    uint32_t points = ld32(c + 8u), nodes = ld32(c + 0xCu);
    float x = ldf32(racer + 0x1E4u), y = ldf32(racer + 0x1E8u), z = ldf32(racer + 0x1ECu), best = 60.0f * 60.0f;
    unsigned at = count;
    for (unsigned i = 0; i < count; i++) {
        uint32_t p = points + 0xCu * ld16(nodes + 0x30u * i + 2u);
        float dx = ldf32(p) - x, dy = ldf32(p + 4u) - y, dz = ldf32(p + 8u) - z, d = dx * dx + 4.0f * dy * dy + dz * dz;  /* another floor is farther than it looks */
        if (d < best) best = d, at = i;
    }
    int timer = (int)ld32(racer + 0x8ACu);  /* the boost's time left: it jumps up when one begins */
    if (timer > timer_was) boosted = 1;
    timer_was = timer;
    if (++tick % SPOT_EVERY == 0u && g_lap.spots < SPOTS_MAX) {
        Spot* p = &g_lap.s[g_lap.spots++];
        unsigned state = ld8(racer + R_STATE);
        p->x = x; p->y = y; p->z = z; p->node = (uint16_t)(at == count ? 0xFFFFu : at);
        p->flags = (uint8_t)((state == 5u || state == 16u ? 1u : 0u) | (boosted ? 2u : 0u));
        boosted = 0;
    }
    if (at == count) return;
    float kmh = ldf32(racer + R_SPEED) * 2160.0f;
    unsigned v = kmh > 9999.0f ? 9999u : kmh > 0.0f ? (unsigned)kmh : 0u;
    if (!v) v = 1u;
    if (!g_lap.v[at]) g_lap.seen++;
    if (v > g_lap.v[at]) g_lap.v[at] = (uint16_t)v;
}

void cpu_racer_log(uint32_t racer) {
    race_report(racer);
    learn_record(racer);
    if (!log_on()) return;
    unsigned n = ld8(racer + R_INDEX);
    if (n >= 8) return;
    Seen* s = &g_seen[n];
    unsigned state = ld8(racer + R_STATE), lap = ld8(racer + R_LAP), t = clock_now();
    if (state <= 1 && t == 0) {
        if (s->live && s->steps) memset(s, 0, sizeof *s);
        if (!s->live) {
            if (!n) log_course(racer);
            rt_log("[cpulog] racer %u cpu %u char %u gear %u level %u order %u ability %08X air %d top %.1f %.1f %.1f boost %.1f cost %d",
                   n, ld8(racer + R_IS_CPU), ld8(racer + 0xBAu), ld8(racer + R_GEAR), ld8(racer + R_LEVEL), ld8(racer + R_ORDER),
                   ld32(racer + R_ABILITY), (int)ld32(racer + 0x8F8u), ldf32(racer + 0x8E4u) * 216.0, ldf32(racer + 0x91Cu) * 216.0,
                   ldf32(racer + 0x954u) * 216.0, ldf32(racer + 0x910u) * 216.0, (int)ld32(racer + 0x904u));
            s->live = 1;
        }
        s->state = (uint8_t)state;
        return;
    }
    static int run_on = -1;  /* SR_CPU_RUNON=1 (tests): the race goes on until every racer is over the line */
    if (run_on < 0) run_on = getenv("SR_CPU_RUNON") && atoi(getenv("SR_CPU_RUNON"));
    if (run_on && ld8(0x81A16CB4u)) st8(0x81A16CB4u, 0);
    if (!s->live || s->done) return;
    uint32_t block = racer + 0x8DCu + 0x38u * ld8(racer + R_RLEVEL);
    int max = (int)ld32(block + 0x1Cu), boosting = (ld32(racer + R_FLAGS) & 0x400u) != 0;
    if (lap != s->lap) {
        if (s->lap) report(racer, n, s, "lap");
        s->lap = (uint8_t)lap;
        s->lap_start = t;
    }
    s->steps++;
    s->air += max > 0 ? (double)(int)ld32(racer + R_AIR) / max : 0;
    s->speed += ldf32(racer + R_SPEED) * 216.0;
    s->help += ldf32(racer + R_HELP) * 216.0;
    if (boosting && !s->boosting) s->boosts++;
    s->boosting = (uint8_t)boosting;
    int gain = (int)ld32(racer + R_REWARD);
    static const int rank[7] = {20000, 30000, 40000, 45000, 50000, 60000, 100000};
    for (int i = 0; i < 7; i++) if (gain == rank[i]) s->rank[i]++;
    if (state != s->state) {
        if (state >= 8 && state <= 13 && !(s->state >= 8 && s->state <= 13)) s->tricks++;
        if (state == 18) s->rails++;
        if (state == 19) s->flies++;
        if (state == 21) s->attacks++;
        if (state == 0 && (ld32(racer + 0xBA8u) & 0x02000000u)) { s->pits++; rt_log("[cpulog] racer %u in a pit at %.2f, air %d", n, t / 100.0, (int)ld32(racer + R_AIR)); }
        if (s->state == 0 && log_on() >= 2) rt_log("[cpulog] racer %u goes on at %.2f, air %d", n, t / 100.0, (int)ld32(racer + R_AIR));
        if (state == 3) s->falls++;
        if (state == 22 || state == 17 || state == 23) s->spins++;  /* 23: caught in a tornado */
        if (log_on() >= 2) rt_log("[cpustate] racer %u t %.2f state %u -> %u gain %d grade %u kind %u turn %u node %u at %.0f %.0f %.0f speed %.0f", n, t / 100.0, s->state, state, gain, ld8(racer + 0x9FEu), ld8(racer + 0x9F8u), ld32(racer + 0x7F0u), ld16(racer + R_NODE), (double)ldf32(racer + 0x1E4u),
                                    (double)ldf32(racer + 0x1E8u), (double)ldf32(racer + 0x1ECu), ldf32(racer + R_SPEED) * 216.0);
        s->state = (uint8_t)state;
    }
    s->foot += state == 25;
    unsigned node = ld16(racer + R_NODE);
    uint32_t c = ld32(racer + R_COURSE);
    if (node != s->node && c >= 0x80000000u && c < 0x82800000u) {
        unsigned f = ld16(ld32(c + 12u) + 0x30u * node + 6u);
        s->short_nodes += (f & 8u) != 0; s->mark_boost += (f & 0x200u) != 0; s->mark_jump += (f & 0x100u) != 0;
        s->node = (uint16_t)node;
    }
    if (log_on() >= 2 && s->steps % 60 == 0)
        rt_log("[cputick] racer %u t %.2f lap %u state %u speed %.1f top %.1f help %.1f air %d/%d gap %d score %.0f node %u boosts %u rlv %u rings %u",
               n, t / 100.0, lap, state, ldf32(racer + R_SPEED) * 216.0, ldf32(racer + 0xAB4u) * 216.0, ldf32(racer + R_HELP) * 216.0,
               (int)ld32(racer + R_AIR), max, (int)ld32(racer + 0xBF0u), (double)ldf32(racer + 0xBC4u), node, ld8(racer + R_BOOSTS),
               ld8(racer + R_RLEVEL), ld32(racer + 0xB98u));
    if (ld32(racer + 0xBA8u) & 0x00080000u) { report(racer, n, s, "finish"); s->done = 1; }
}

/* ---- The option "Computer racers": Original / Hard / Expert. Nothing is remembered here between steps: what a racer has
 * done is in the game's own memory (air, boosts, path), so every machine of a room gets the same race. */
typedef struct {
    int row;        /* the game's own table of 13 drivers, 0 = the best; -1 = the one the game gives */
    int spread;     /* 1: the racers get rows row .. row + 3 by their order, 0: all the same */
    int ahead;      /* % of the game's slowing down of a racer ahead of the player; -1: the full speed help at every gap, ahead too */
    int behind;     /* % of its speeding up of a racer behind */
    int boost;      /* 1: boosts whenever the way is straight and the air allows it */
    int margin;     /* km/h below the boost speed at which a new boost is worth its air */
    int reserve;    /* % of the air a boost must leave */
    int floor;      /* % of the air a computer racer never drops below; 0: it can run dry and goes on foot, like a player */
    int route;      /* 1: takes its type's shortcut whenever there is one */
    int gear;       /* 1: a gear of the player's own list, picked by the game's random button */
    /* Unfair only */
    int top, fast;  /* km/h more top speed and boost speed than a player would have, at every level of the racer */
    int free;       /* 1: the tank is full at every step, as in Original (Unfair: paying for it made its best racer 13 s slower on track 1) */
    int attack;     /* % a second for a boost at the racer in front; 0 = the game's 10 */
    int tornado;    /* what a tornado must be worth (tornado_worth): 0 = never, 1 = any one rival, 2 = a player, the next in the order or two at once */
    int pit;        /* % of the air below which it looks for an air pit; 0 = never */
    int rings;      /* a ring out of thin air every so many steps, up to the highest level's (Unfair); 0 = never */
    int learn;      /* % of the player's own best lap speed, point by point, that it is brought up to; 0 = not (learned laps) */
    int line;       /* 1: rides the line of the player's best lap, takes the forks he took and boosts where he did (learned laps) */
    int bend;       /* km/h: brakes down to this before a sharp bend (the game's driver has no such rule; its racers never were that fast) */
} Skill;

enum { LEVELS = 4 };
static const Skill k_skill[LEVELS] = {
    {-1, 0, 100, 100, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {3, 1, 0, 80, 1, 60, 25, 0, 1, 1, 0, 0, 0, 0, 2, 8, 0, 0, 0, 240},
    {0, 0, 0, 100, 2, 30, 15, 0, 1, 1, 0, 0, 0, 0, 2, 14, 0, 0, 0, 240},
    {0, 0, -1, 100, 2, 30, 15, 0, 1, 1, 60, 75, 1, 25, 1, 0, 30, 0, 0, 240},  /* learn, line: 100, 1 once a lap ridden by a player has been tried (v0.16.10 ships without) */
};

static const Skill* skill(void) {
    static Skill test;
    static int tuned = -1;
    int level = settings_cpu_level();
    if (level <= 0 || level >= LEVELS) return NULL;
    if (tuned < 0) {  /* SR_CPU_TUNE="row=0,boost=1,...": one part at a time (tests) */
        const char* e = getenv("SR_CPU_TUNE");
        tuned = e != NULL;
        test = k_skill[level];
        static const char* const name[20] = {"row", "spread", "ahead", "behind", "boost", "margin", "reserve", "floor", "route", "gear", "top", "fast", "free", "attack", "tornado", "pit", "rings", "learn", "line", "bend"};
        for (int i = 0; e && i < 20; i++) {
            const char* at = strstr(e, name[i]);
            if (at && at[strlen(name[i])] == '=') ((int*)&test)[i] = atoi(at + strlen(name[i]) + 1);
        }
    }
    return tuned ? &test : &k_skill[level];
}

static int learning_on(void) { const Skill* s = skill(); return s && (s->learn || s->line); }

/* Free Race, Grand Prix and story races; missions, Tag Mode and Survival have drivers of their own */
static const Skill* skill_of(uint32_t racer) {
    const Skill* s = skill();
    if (!s || ld8(racer + R_IS_CPU) != 1) return NULL;
    uint32_t kind = ld32(0x81A16CA0u);
    return kind == 200u || kind == 300u || kind == 400u || kind == 500u ? NULL : s;
}

/* The game's count of straight boosts (+0x849; not counted with these levels, 818A2254) holds here that the racer fell off,
 * and in which lap: until the next one it drives as in Original, so no fall can repeat because of us.
 * Without that mark it is the pause after a tornado, one less every 8 steps. */
#define FELL 0x80u
static void pit(uint32_t racer, const Skill* s);
static int fell(uint32_t racer) { return ld8(racer + R_BOOSTS) & FELL; }

static uint32_t level_block(uint32_t racer) { return racer + 0x8DCu + 0x38u * (ld8(racer + R_RLEVEL) % 3u); }

/* 818F2008 builds the numbers of a racer's three levels from his character and gear, but gives a computer racer one fixed set: 162 km/h
 * and a boost of 230 from the first second, whatever he rides and however many rings he has (a player on the default gear: 200, 230 with 30
 * rings, 250 with 60). 1: he gets a player's. */
int cpu_racer_levels(uint32_t racer) { return skill_of(racer) != NULL; }
/* 818F2458, the three levels are built (Unfair) */
void cpu_racer_faster(uint32_t racer) {
    const Skill* s = skill_of(racer);
    for (uint32_t i = 0; s && s->top && i < 3u; i++) {
        uint32_t b = racer + 0x8DCu + 0x38u * i;
        stf32(b + 0x08u, ldf32(b + 0x08u) + (float)s->top / 216.0f);
        stf32(b + 0x34u, ldf32(b + 0x34u) + (float)s->fast / 216.0f);
    }
}

/* A sharp bend ahead (the way turns by more than 60 degrees from where he is heading, within about a second): down to s->bend km/h, 1.5 % a
 * step; and down to the speed a point of the path asks for, 3 % a step. The path has hardly any speeds for its bends, and the game's racers never rode faster than 232 km/h; ours flew off U-turns at 280 to 300. */
int netplay_racer_is_ours(unsigned i);  /* netplay.c (statesync.inc) */
int netplay_state_sync_race(void);
static void bend(uint32_t racer, const Skill* s) {
    unsigned state = ld8(racer + R_STATE);
    uint32_t c = ld32(racer + R_COURSE);
    float v = ldf32(racer + R_SPEED), cap = (float)s->bend / 216.0f;
    if (!s->bend || netplay_state_sync_race() || (state != 5u && state != 16u) || c < 0x80000000u || c >= 0x81C00000u) return;
    uint32_t points = ld32(c + 8u), nodes = ld32(c + 0xCu), count = (ld32(c + 0x10u) - nodes) / 0x30u;
    if (nodes < 0x80000000u || nodes >= 0x81C00000u || points < 0x80000000u || points >= 0x81C00000u || count > 4096u) return;
    float x = ldf32(racer + 0x1E4u), z = ldf32(racer + 0x1ECu), fx = ldf32(racer + 0x358u), fz = ldf32(racer + 0x360u), along = 0.0f;
    for (uint32_t k = 0; k < 5u && along < v * 70.0f; k++) {
        unsigned n = ld16(racer + (k ? R_NODE + 2u + 2u * k : R_NODE));  /* +0x836 the next point, +0x83A.. the four after it */
        if (n >= count) return;
        float limit = ldf32(nodes + 0x30u * n + 0xCu) / 216.0f;  /* the point's own speed (few have one), or the one a fall left there */
        if (limit > 0.0f && v > limit + 0.03f) {
            stf32(racer + R_SPEED, v * 0.97f > limit ? v * 0.97f : limit);
            return;
        }
        uint32_t at = points + 0xCu * ld16(nodes + 0x30u * n + 2u);
        float dx = ldf32(at) - x, dz = ldf32(at + 8u) - z, len2 = dx * dx + dz * dz, dot = fx * dx + fz * dz;
        if (k && v > cap && len2 > 16.0f && (dot < 0.0f || dot * dot < 0.25f * len2 * (fx * fx + fz * fz))) {
            stf32(racer + R_SPEED, v * 0.985f > cap ? v * 0.985f : cap);
            return;
        }
        along += (dx < 0.0f ? -dx : dx) + (dz < 0.0f ? -dz : dz);
        x += dx; z += dz;
    }
}

/* He fell off the road (not out of a flight): the point he rode for and the one before get a speed in the track's own path, 170.5 km/h, and
 * 20 less for every fall after that, down to 90.5 (the half marks it as ours: there these racers also jump and ride as the game's own do,
 * careful()). Every racer of these levels brakes for it (bend), so the same fall is not repeated
 * by the whole field lap after lap. The path is loaded again with the track. */
static int fell_here(uint32_t racer) {
    uint32_t c = ld32(racer + R_COURSE);
    if (c < 0x80000000u || c >= 0x81C00000u || netplay_state_sync_race()) return 0;
    uint32_t nodes = ld32(c + 0xCu), count = (ld32(c + 0x10u) - nodes) / 0x30u;
    if (nodes < 0x80000000u || nodes >= 0x81C00000u || count > 4096u) return 0;
    for (uint32_t k = 0; k <= 2u; k += 2u) {
        unsigned n = ld16(racer + R_NODE + k);
        float limit = n < count ? ldf32(nodes + 0x30u * n + 0xCu) : 0.0f;
        if (limit > 0.0f && limit < 171.0f && ((int)(limit * 2.0f) & 1)) return 1;
    }
    return 0;
}
/* Not in a state-sync race (the new online way): there every machine drives the computer racers by itself between the owner's packets,
 * and only the owner would know the marks. With them the receiving game crashed in about half of the rooms, in the game's task list, a
 * saved register overwritten; where exactly was not found. Without marks, braking and this rule: 0 of 8, as the release before. */
static int careful(uint32_t racer) { return !netplay_state_sync_race() && (fell(racer) || fell_here(racer)); }
static void slower_here(uint32_t racer, const Skill* s) {
    uint32_t c = ld32(racer + R_COURSE);
    if (!s->bend || ld8(racer + 0x1035u) == 19u || c < 0x80000000u || c >= 0x81C00000u || netplay_state_sync_race()) return;
    uint32_t nodes = ld32(c + 0xCu), count = (ld32(c + 0x10u) - nodes) / 0x30u;
    if (nodes < 0x80000000u || nodes >= 0x81C00000u || count > 4096u) return;
    for (uint32_t k = 0; k <= 2u; k += 2u) {
        unsigned n = ld16(racer + R_NODE + k);
        if (n >= count) continue;
        float now = ldf32(nodes + 0x30u * n + 0xCu);
        stf32(nodes + 0x30u * n + 0xCu, !(now > 0.0f) || now > 170.5f ? 170.5f : now > 110.5f ? now - 20.0f : now > 90.5f ? 90.5f : now);
    }
    if (log_on()) rt_log("[cpulog] racer %u fell at %.2f: points %u and %u slower", ld8(racer + R_INDEX), clock_now() / 100.0, ld16(racer + R_NODE), ld16(racer + R_NODE + 2u));
}

/* May this racer use that point of the path (some are for one type only: grind, fly, power)? */
static int point_usable(uint32_t racer, uint32_t nodes, unsigned count, unsigned node) {
    if (node >= count) return 1;  /* the player was nowhere near the path: a way of his own */
    unsigned need = ld16(nodes + 0x30u * node + 4u);
    return !need || (need <= 32u && (ld32(racer + R_ABILITY) >> (need - 1u) & 1u));
}
/* The line of the player's best lap: while a racer rides on the road within 30 units of it, he steers for the spot the player reached half
 * a second later (the driver steers for +0x7D8, as for an air pit), so he cuts the bends and takes the ways the player took, marked in the
 * path or not. Not through the air, a rail or a flight (there the player was not riding on the road), not over points this racer's type
 * may not use, and not where a racer fell (careful). The driver's own point of the path is moved along when it has fallen behind him.
 * Where the player began a boost, he begins one (cpu_racer_air presses it). */
static void learned_line(uint32_t racer, const Skill* s) {
    unsigned i = ld8(racer + R_INDEX), count = 0;
    if (i >= 8u) return;
    int follow = 0, done = (ld32(racer + 0xBA8u) & 0x00080000u) != 0;
    uint32_t c = 0;
    g_line[i].boost = 0;
    if (s->line && g_best_ok == 1 && g_best.spots >= 20u && learn_allowed() && ld8(racer + R_LAP) && !done && (c = learn_course(&count)) != 0 &&
        count == g_best.count && ld32(0x81A16CA8u) == g_best.track && ld8(racer + R_STATE) == 5u) {
        g_line[i].steps++;
        uint32_t nodes = ld32(c + 0xCu), points = ld32(c + 8u);
        int n = (int)g_best.spots, wide = !g_line[i].close && (ld32(0x8021BB64u) + 13u * i) % 30u == 0u, found = -1;
        float x = ldf32(racer + 0x1E4u), y = ldf32(racer + 0x1E8u), z = ldf32(racer + 0x1ECu), best = 30.0f * 30.0f;
        if (!careful(racer) && (g_line[i].close || wide))
            for (int k = wide ? 0 : -4; k < (wide ? n : 40); k++) {
                int j = ((g_line[i].at + k) % n + n) % n;
                float dx = g_best.s[j].x - x, dy = g_best.s[j].y - y, dz = g_best.s[j].z - z, d = dx * dx + 4.0f * dy * dy + dz * dz;
                if (d < best) best = d, found = j;
            }
        g_line[i].close = found >= 0;
        if (found >= 0) {
            const Spot* to = NULL;
            g_line[i].at = found;
            for (int k = 0; k <= SPOT_LEAD; k++) {
                const Spot* p = &g_best.s[(found + k) % n];
                if (!(p->flags & 1u) || !point_usable(racer, nodes, count, p->node)) { to = NULL; break; }
                if ((p->flags & 2u) && k <= 1) g_line[i].boost = 1;
                to = p;
            }
            /* Where the line runs over the driver's own next point of the path (within 15 units, in the next three seconds) the driver is left
             * to itself: steering for a spot so near made these racers slower (Metal City: 107 -> 113 s). The line is taken where the player
             * went another way: a cut bend, a shortcut. */
            unsigned own = ld16(racer + R_NODE);
            if (to && own < count) {
                uint32_t at = points + 0xCu * ld16(nodes + 0x30u * own + 2u);
                float px = ldf32(at), py = ldf32(at + 4u), pz = ldf32(at + 8u);
                for (int k = 0; k <= 30; k++) {
                    const Spot* p = &g_best.s[(found + k) % n];
                    if ((p->x - px) * (p->x - px) + 4.0f * (p->y - py) * (p->y - py) + (p->z - pz) * (p->z - pz) < 15.0f * 15.0f) { to = NULL; break; }
                }
            }
            if (to && (to->x - x) * (to->x - x) + (to->z - z) * (to->z - z) > 36.0f) {
                stf32(racer + 0x7D8u, to->x); stf32(racer + 0x7DCu, to->y); stf32(racer + 0x7E0u, to->z);
                follow = 1;
                g_line[i].held++;
                unsigned now = ld16(racer + R_NODE);
                if (to->node < count && to->node != now && now < count && (ld32(0x8021BB64u) + i) % 10u == 0u) {
                    uint32_t at = points + 0xCu * ld16(nodes + 0x30u * now + 2u);
                    if ((ldf32(at) - x) * ldf32(racer + 0x358u) + (ldf32(at + 8u) - z) * ldf32(racer + 0x360u) < 0.0f) {  /* his point lies behind him */
                        st16(racer + R_NODE, to->node);
                        g_line[i].sets++;
                    }
                }
            }
        }
    }
    if (!follow && g_line[i].on) {  /* off the line (a jump, a fall, the finish too): the driver's own aim again */
        uint32_t cc = ld32(racer + R_COURSE);
        if (cc >= 0x80000000u && cc < 0x81C00000u) {
            uint32_t nodes = ld32(cc + 0xCu), points = ld32(cc + 8u), cnt = (ld32(cc + 0x10u) - nodes) / 0x30u;
            unsigned now = ld16(racer + R_NODE);
            if (nodes >= 0x80000000u && nodes < 0x81C00000u && points >= 0x80000000u && points < 0x81C00000u && cnt <= 4096u && now < cnt) {
                uint32_t at = points + 0xCu * ld16(nodes + 0x30u * now + 2u);
                for (uint32_t k = 0; k < 0xCu; k += 4u) st32(racer + 0x7D8u + k, ld32(at + k));
            }
        }
    }
    g_line[i].on = follow;
    if (done && g_line[i].steps) {
        if (log_on()) rt_log("[learn] racer %u rode the player's line for %u of %u steps on the road, %u boosts at his places, its point of the path moved %u times",
                             i, g_line[i].held, g_line[i].steps, g_line[i].boosts, g_line[i].sets);
        g_line[i].steps = 0;
    }
}

/* Where the player's best lap was faster than this racer is now, he is brought up to it, 1 % and 1 km/h a step: riding on the road, between
 * two points the player passed, and not where a racer fell before (careful). bend() comes after it and may still brake. */
static void learned_pace(uint32_t racer, const Skill* s) {
    if (!s->learn || g_best_ok != 1 || !learn_allowed() || ld8(racer + R_STATE) != 5u || !ld8(racer + R_LAP) || careful(racer) ||
        (ld32(racer + 0xBA8u) & 0x00080000u)) return;
    unsigned count = 0, a = ld16(racer + R_NODE), b = ld16(racer + R_NODE + 2u);
    if (!learn_course(&count) || count != g_best.count || ld32(0x81A16CA8u) != g_best.track || a >= count || b >= count) return;
    unsigned kmh = g_best.v[a] < g_best.v[b] ? g_best.v[a] : g_best.v[b];
    float v = ldf32(racer + R_SPEED), to = (float)kmh / 2160.0f * (float)s->learn / 100.0f;
    if (kmh && v < to) stf32(racer + R_SPEED, v * 1.01f + 0.005f < to ? v * 1.01f + 0.005f : to);
}

/* 8189F498, before the driver's step. A flight can go wrong for good: the speed sinks to the game's floor of 40 km/h, the racer neither
 * flies on nor falls, and hangs in the air for the rest of the race (Dark Desert and Ice Factory, v0.16.9 too: up to two of seven never
 * finished). A speed of our own did not end it, in either direction. After 15 s in one flight (they take 5 to 11) this answers 1 once,
 * and the hook has the game's own routine put him back on the road (fn 818D1AAC, state 3, as after a fall). Its falling state (7) did not
 * do: by then he is far outside the track and does not drop. The count is the same on every machine of a room (they start the race together). */
int cpu_racer_hung(uint32_t racer) {
    static uint16_t flying[8];
    unsigned i = ld8(racer + R_INDEX);
    if (i >= 8u) return 0;
    if (!skill_of(racer) || ld8(racer + R_STATE) != 19u) { flying[i] = 0; return 0; }
    if (++flying[i] <= 900u) return 0;
    flying[i] = 0;
    if (log_on()) rt_log("[cpulog] racer %u hung in a flight at %.2f: put back on the road", i, clock_now() / 100.0);
    return 1;
}

/* 818D1AAC (the game's state setter), asked for state 3 = "fell, put him back": Unfair's racers do not fall. The racer is set on the
 * next point of the common road ahead of him instead (not one only a type may use, not a flight's), a little above it, at 170 km/h at
 * most, and the game's own fall never starts: no wait, no 50 km/h, no lost rings. At most once in 3 s a racer: a second fall right
 * after it is the game's own (so a point that does not hold him cannot loop). Returns 1 when the setter is to be left out. */
static float g_saved[8];  /* the speed he comes back with once he rides again (landing leaves him about 50 km/h) */
int cpu_racer_saved(uint32_t racer, uint32_t state) {
    static unsigned last[8];
    const Skill* s;
    unsigned i = ld8(racer + R_INDEX), t = clock_now();
    static int off = -1;  /* SR_CPU_NOSAVE=1 (tests): the game's own falls */
    if (off < 0) off = getenv("SR_CPU_NOSAVE") && atoi(getenv("SR_CPU_NOSAVE"));
    if (state != 3u || off || i >= 8u || !(s = skill_of(racer)) || !s->rings || !ld8(racer + R_CPU) || !netplay_racer_is_ours(i) || !ld8(racer + R_LAP) || !t) return 0;
    if (ld8(racer + R_STATE) == 3u) return 0;
    if (last[i] && t >= last[i] && t - last[i] < 300u) return 0;
    uint32_t c = ld32(racer + R_COURSE);
    if (c < 0x80000000u || c >= 0x81C00000u) return 0;
    uint32_t points = ld32(c + 8u), nodes = ld32(c + 0xCu), count = (ld32(c + 0x10u) - nodes) / 0x30u;
    if (nodes < 0x80000000u || nodes >= 0x81C00000u || points < 0x80000000u || points >= 0x81C00000u || count > 4096u) return 0;
    for (uint32_t k = 0; k < 5u; k++) {
        unsigned n = ld16(racer + (k ? R_NODE + 2u + 2u * k : R_NODE));
        if (n >= count) return 0;
        uint32_t node = nodes + 0x30u * n;
        if (ld16(node + 4u) || (ld16(node + 6u) & 0x1800u)) continue;
        uint32_t at = points + 0xCu * ld16(node + 2u);
        stf32(racer + 0x1E4u, ldf32(at)); stf32(racer + 0x1E8u, ldf32(at + 4u) + 1.5f); stf32(racer + 0x1ECu, ldf32(at + 8u));
        if (ldf32(racer + R_SPEED) > 170.0f / 216.0f) stf32(racer + R_SPEED, 170.0f / 216.0f);
        g_saved[i] = ldf32(racer + R_SPEED);
        last[i] = t;
        if (log_on()) rt_log("[cpulog] racer %u saved from a fall at %.2f: set on point %u", i, t / 100.0, n);
        return 1;
    }
    return 0;
}

/* 8189F498: the row of the game's driver table is 5 + order - level: a fully charged jump, quick spins, a good start */
void cpu_racer_step(uint32_t racer) {
    const Skill* s = skill_of(racer);
    if (!s) return;
    unsigned mark = FELL | (ld8(racer + R_LAP) & 0x7Fu);
    if (ld8(racer + R_STATE) == 3u) {
        if (ld8(racer + R_BOOSTS) != mark) slower_here(racer, s);
        st8(racer + R_BOOSTS, (uint8_t)mark);
    }
    else if (fell(racer)) { if (ld8(racer + R_BOOSTS) != mark) st8(racer + R_BOOSTS, 0); }
    else if (ld8(racer + R_BOOSTS) && ld32(0x8021BB64u) % 8u == 0u) st8(racer + R_BOOSTS, (uint8_t)(ld8(racer + R_BOOSTS) - 1u));
    pit(racer, s);
    learned_line(racer, s);
    learned_pace(racer, s);
    bend(racer, s);
    /* Unfair: rings come by themselves, 2 a second, so its racers reach every level (30, 60, and with Riders Rebuilt 140 and 200) as a
     * player who takes the ring capsules does. Left alone they often stayed at level 1 for a whole race. */
    if (s->rings && netplay_racer_is_ours(ld8(racer + R_INDEX)) && ld8(racer + R_LAP) && !(ld32(racer + 0xBA8u) & 0x00080000u) && (ld32(0x8021BB64u) + 7u * ld8(racer + R_INDEX)) % (unsigned)s->rings == 0u &&
        ld32(racer + 0xB98u) < (settings_ring_cap() == 100 ? 100u : 200u))
        st32(racer + 0xB98u, ld32(racer + 0xB98u) + 1u);
    /* Unfair: a fall costs its racers little. The game puts a fallen racer back at 50 km/h with no rings (so at level 1); they come back
     * with the rings they had and at the speed they rode before, 120 km/h at most (faster, they flew off the same bend again: Babylon Garden, 36 falls for 16). */
    static struct { uint32_t rings; float speed; uint8_t was; } keep[8];
    unsigned ki = ld8(racer + R_INDEX) & 7u, now = ld8(racer + R_STATE);
    if (s->rings && netplay_racer_is_ours(ki)) {
        if (keep[ki].was == 3u && now != 3u && ld8(racer + R_LAP)) {
            float back = keep[ki].speed < 120.0f / 216.0f ? keep[ki].speed : 120.0f / 216.0f;
            if (ld32(racer + 0xB98u) < keep[ki].rings) st32(racer + 0xB98u, keep[ki].rings);
            if (ldf32(racer + R_SPEED) < back) stf32(racer + R_SPEED, back);
            if (log_on()) rt_log("[cpulog] racer %u back from a fall at %.2f: rings %u, %.0f km/h", ki, clock_now() / 100.0, keep[ki].rings, back * 216.0);
        }
        else if (g_saved[ki] > 0.0f && now == 5u) {
            if (ldf32(racer + R_SPEED) < g_saved[ki]) stf32(racer + R_SPEED, g_saved[ki]);
            g_saved[ki] = 0.0f;
        }
        else if (now == 5u || now == 16u) { keep[ki].rings = ld32(racer + 0xB98u); keep[ki].speed = ldf32(racer + R_SPEED); }
        keep[ki].was = (uint8_t)now;
    }
    if (s->row < 0) return;
    unsigned order = ld8(racer + R_ORDER), row = (unsigned)s->row + (s->spread ? order % 4u : 0u);
    st8(racer + R_LEVEL, careful(racer) ? 0u : (uint8_t)(5u + order - row));  /* 0: the rows of the game's own Free Race */
}

/* 8189F640, once the driver has noted the point he was at (+0x842): a racer who fell off a type's own way (a flight, a rail) is
 * put back on the road beside it, but still aims for that way and rides off the edge again, for good (Sand Ruins, a fly racer: 125
 * falls in 415 s). He takes the nearest point of the common road ahead of him instead; the driver finds the rest from there. */
void cpu_racer_back_on_road(uint32_t racer) {
    if (!skill_of(racer) || !fell(racer) || ld8(racer + R_STATE) != 5u || ld8(racer + 0x846u) != 3u) return;  /* +0x846: the state the driver ran last, so once */
    uint32_t c = ld32(racer + R_COURSE), points = ld32(c + 8u), nodes = ld32(c + 0xCu), count = (ld32(c + 0x10u) - nodes) / 0x30u;
    uint32_t now = nodes + 0x30u * ld16(racer + R_NODE);
    if (count > 4096u || (!ld16(now + 4u) && !(ld16(now + 6u) & 0x800u))) return;
    float best = 1e30f;
    unsigned to = count;
    for (int ahead = 1; ahead >= 0 && to == count; ahead--)
        for (unsigned i = 0; i < count; i++) {
            uint32_t n = nodes + 0x30u * i, at = points + 0xCu * ld16(n + 2u);
            if (ld16(n + 4u) || (ld16(n + 6u) & 0x800u)) continue;
            float x = ldf32(at) - ldf32(racer + 0x1E4u), y = ldf32(at + 4u) - ldf32(racer + 0x1E8u), z = ldf32(at + 8u) - ldf32(racer + 0x1ECu);
            float d = x * x + 4.0f * y * y + z * z;  /* another floor is farther than it looks */
            if (ahead && x * ldf32(racer + 0x358u) + z * ldf32(racer + 0x360u) <= 0.0f) continue;
            if (d < best) best = d, to = i;
        }
    if (to == count) return;
    if (log_on()) rt_log("[cpulog] racer %u back on the road: point %u instead of %u", ld8(racer + R_INDEX), to, ld16(racer + R_NODE));
    st16(racer + R_NODE, (uint16_t)to);
}

/* Whom would a tornado behind this racer catch? It stands where he is now, so: rivals 10 to 60 units back who ride on the ground into that
 * very spot (their way passes within 3 units of it), are there in half a second to less than two, and are no slower than he is, or are
 * surfing in his turbulence. A player's racer, and the one right behind him in the order, are worth it alone (2); anybody else only as
 * two at once, or for a racer who takes any (Unfair). */
static int tornado_worth(uint32_t racer, unsigned* who) {
    int worth = 0;
    *who = 0;
    for (unsigned i = 0; i < 8u && i < ld32(0x8021B8C0u); i++) {
        uint32_t r = 0x81A0D740u + 0x1080u * i;
        unsigned state = ld8(r + R_STATE);
        if (r == racer || (state != 5u && state != 16u) || (ld32(r + 0xBA8u) & 0x00080000u)) continue;
        float x = ldf32(racer + 0x1E4u) - ldf32(r + 0x1E4u), y = ldf32(racer + 0x1E8u) - ldf32(r + 0x1E8u), z = ldf32(racer + 0x1ECu) - ldf32(r + 0x1ECu);
        float ahead = x * ldf32(r + 0x358u) + y * ldf32(r + 0x35Cu) + z * ldf32(r + 0x360u), v = ldf32(r + R_SPEED);
        float off = x * x + y * y + z * z - ahead * ahead;
        if (ahead < 10.0f || ahead > 60.0f || off > 9.0f) continue;
        if (v < 0.4f || ahead < 25.0f * v || ahead > 110.0f * v) continue;  /* v: units a step */
        if (state != 16u && v < ldf32(racer + R_SPEED) - 0.1f) continue;    /* he drops back anyway */
        *who |= 1u << i;
        worth += !ld8(r + R_IS_CPU) || ld8(r + 0x102Cu) == ld8(racer + 0x102Cu) + 1u ? 2 : 1;
    }
    return worth;
}

/* A racer low on air (or on foot) pulls into an air pit, as a player would (the game's own computer racers never do; their tank was
 * always full). Pits are tasks of kind 0x82A, work +0x00 the place, +0x38 the racer in it. Ours is the nearest free one up to 90 units
 * ahead that is on this floor and not far to the side. The driver steers for the point at +0x7D8, which it takes
 * from the path only when it reaches a new one: the pit's place goes there, and the path's point again when it is not wanted any more. */
static uint32_t pit_ahead(uint32_t racer, int aimed) {  /* aimed: the pit he steers for now, whether it is still wanted or not */
    uint32_t head = ld32(0x8021C30Cu), found = 0;
    if (head < 0x80000000u || head >= 0x81C00000u) return 0;
    float best = 90.0f, px = ldf32(racer + 0x1E4u), py = ldf32(racer + 0x1E8u), pz = ldf32(racer + 0x1ECu);
    uint32_t t = ld32(head + 8u);
    for (int n = 0; n < 2048 && t != head && t >= 0x80000000u && t < 0x81C00000u; n++, t = ld32(t + 8u)) {
        if (ld16(t + 0x16u) != 0x82Au) continue;
        uint32_t w = ld32(t + 0x10u);
        if (w < 0x80000000u) continue;
        if (aimed) { if (ld32(w) == ld32(racer + 0x7D8u) && ld32(w + 8u) == ld32(racer + 0x7E0u)) return w; continue; }
        if ((ld32(w + 0x38u) && ld32(w + 0x38u) != racer)) continue;
        float x = ldf32(w) - px, y = ldf32(w + 4u) - py, z = ldf32(w + 8u) - pz;
        float ahead = x * ldf32(racer + 0x358u) + z * ldf32(racer + 0x360u), side2 = x * x + z * z - ahead * ahead;
        if (ahead < 2.0f || ahead >= best || y > 6.0f || y < -6.0f || side2 > (4.0f + 0.35f * ahead) * (4.0f + 0.35f * ahead)) continue;
        best = ahead; found = w;
    }
    return found;
}
static int low(uint32_t racer, const Skill* s) {
    uint32_t b = level_block(racer);
    if (!s->pit || s->free) return 0;
    int limit = s->pit;
    uint32_t gear = ld32(racer + 0xA44u);
    if (gear >= 0x80000000u && ldf32(gear + 0x54u) <= -0.9f) limit += 25;  /* no air from tricks: the pits are all he has */
    return ld8(racer + R_STATE) == 25u || (int)ld32(racer + R_AIR) < (int)ld32(b + 0x1Cu) / 100 * limit;
}
/* Pushing against a wall (seen beside a ramp whose top was the next point, and after a knock): the driver steers for the point through the
 * wall for as long as it takes. For who is hardly moving, the next point becomes one of the common road on this floor that lies farther back,
 * with room for a run-up; the driver goes on from there. +0x849 from 127 down to 100: the wait until he may do it again (3.6 s). */
enum { BACK_MOST = 127, BACK_LAST = 100 };
static uint32_t point_of(uint32_t c, unsigned node) { return ld32(c + 8u) + 0xCu * ld16(ld32(c + 0xCu) + 0x30u * node + 2u); }
static int behind(uint32_t racer, uint32_t c) {
    uint32_t nodes = ld32(c + 0xCu), count = (ld32(c + 0x10u) - nodes) / 0x30u, to = point_of(c, ld16(racer + R_NODE));
    int found = -1;
    float px = ldf32(racer + 0x1E4u), py = ldf32(racer + 0x1E8u), pz = ldf32(racer + 0x1ECu), tx = ldf32(to), tz = ldf32(to + 8u);
    float mine = (tx - px) * (tx - px) + (tz - pz) * (tz - pz), best = 120.0f * 120.0f;
    for (uint32_t i = 0; i < count && i < 4096u; i++) {
        if (ld16(nodes + 0x30u * i + 4u) || i == ld16(racer + R_NODE)) continue;
        uint32_t at = point_of(c, i);
        float x = ldf32(at) - px, y = ldf32(at + 4u) - py, z = ldf32(at + 8u) - pz, d = x * x + z * z;
        float far = (tx - ldf32(at)) * (tx - ldf32(at)) + (tz - ldf32(at + 8u)) * (tz - ldf32(at + 8u));
        if (y > 8.0f || y < -8.0f || d < 400.0f || d >= best || far < mine) continue;
        best = d; found = (int)i;
    }
    return found;
}
static void aim(uint32_t racer, uint32_t from) {
    for (uint32_t i = 0; i < 0xCu; i += 4u) if (ld32(racer + 0x7D8u + i) != ld32(from + i)) st32(racer + 0x7D8u + i, ld32(from + i));
}
static void turn_back(uint32_t racer, uint32_t c) {
    unsigned v = ld8(racer + R_BOOSTS);
    if (v == BACK_LAST) st8(racer + R_BOOSTS, 0);
    if (v >= BACK_LAST || (ld32(0x8021BB64u) + 11u * ld8(racer + R_INDEX)) % 90u || ldf32(racer + R_SPEED) * 216.0f > 45.0f || !ld8(racer + R_LAP)) return;
    int to = behind(racer, c);
    if (to < 0) return;
    if (log_on()) rt_log("[cpulog] racer %u turns back at %.2f, point %d instead of %u", ld8(racer + R_INDEX), clock_now() / 100.0, to, ld16(racer + R_NODE));
    st16(racer + R_NODE, (uint16_t)to);
    aim(racer, point_of(c, (unsigned)to));
    st8(racer + R_BOOSTS, BACK_MOST);
}
static void pit(uint32_t racer, const Skill* s) {
    uint32_t c = ld32(racer + R_COURSE), at = racer + 0x7D8u, from = 0;
    unsigned state = ld8(racer + R_STATE);
    if ((state != 5u && state != 25u) || c < 0x80000000u || (ld32(racer + 0xBA8u) & 0x02000000u)) return;
    turn_back(racer, c);  /* for every level, also the ones that look for no pit */
    if (!s->pit || (ld32(racer + 0x9D4u) & 0x4000u)) return;
    if (low(racer, s)) from = pit_ahead(racer, 0);
    if (from && log_on() && ld32(at) != ld32(from))
        rt_log("[cpulog] racer %u heads for a pit at %.2f, air %d state %u", ld8(racer + R_INDEX), clock_now() / 100.0, (int)ld32(racer + R_AIR), state);
    if (!from && !pit_ahead(racer, 1)) return;  /* the driver's own aim stays as it is */
    aim(racer, from ? from : point_of(c, ld16(racer + R_NODE)));
}

/* The end of the driver's step: the tornado button (L + R, +0xA28 bit 0x8000; the game takes the air, level block +0x2C). The game's own
 * racers have it as a roll at marked points of a track, with a chance of 0 but in Battle Stage. */
static int flight_ahead(uint32_t racer);
static void tornado(uint32_t racer, const Skill* s) {
    uint32_t b = level_block(racer);
    if (!s->tornado || ld8(racer + R_STATE) != 5u || ld8(racer + R_BOOSTS) || (int)ld32(racer + 0xB90u) > 0) return;
    if ((ld32(0x8021BB64u) + 5u * ld8(racer + R_INDEX)) % 10u) return;      /* looks back six times a second */
    int air = (int)ld32(racer + R_AIR), cost = (int)ld32(b + 0x2Cu), boost = (int)ld32(b + 0x28u);
    if (clock_now() < 1000u || air < cost + boost) return;                                         /* a boost must be left to get away */
    unsigned who;
    if (tornado_worth(racer, &who) < s->tornado) return;
    st32(racer + R_FLAGS, ld32(racer + R_FLAGS) | 0x8000u);
    st8(racer + R_BOOSTS, 75u);                                             /* ten seconds until the next */
    if (log_on()) rt_log("[cpulog] racer %u tornado at %.2f for racers %02X, place %u, air %d cost %d", ld8(racer + R_INDEX), clock_now() / 100.0, who,
                         ld8(racer + 0x102Cu) + 1u, air, cost);
}

/* 8189F8F0: real air instead of a full tank every step: tricks, rails and rings earn it, boosts and drifts cost it */
uint32_t cpu_racer_air(uint32_t racer, uint32_t full) {
    const Skill* s = skill_of(racer);
    if (!s || !s->boost) return full;
    int air = (int)ld32(racer + R_AIR), least = (int)full / 100 * s->floor;
    uint32_t flags = ld32(racer + R_FLAGS);
    /* Bit 0x2000 books the price of a boost (fn 8186E3A0), every step it is set. For a boost the driver sets it for one step, with the boost
     * button 0x400. One stage's driver holds it alone all race long, which cost nothing with a tank filled every step: now it emptied the
     * tank in two steps and the racers ran the whole race on foot. Paid once, and only with a boost. (+0xA2C: the buttons of the step before.) */
    if ((flags & 0x2000u) && (!(flags & 0x400u) || (ld32(racer + 0xA2Cu) & 0x2000u))) st32(racer + R_FLAGS, flags &= ~0x2000u);
    /* After a fall he is put down 1.6 s before a flight that needs speed: at 98 km/h it ends in the same fall, again and again (75 times in
     * one race). Fallen racers do not boost (boost_ok), but for this run-up he does. */
    if (fell(racer) && ld8(racer + R_STATE) == 5u && flight_ahead(racer) && ldf32(racer + R_SPEED) * 216.0f < 150.0f && !(flags & 0x400u) &&
        (int)ld32(racer + 0xB90u) <= 0 && (s->free || air >= (int)ld32(level_block(racer) + 0x28u)))  /* not +0x8AC: the boost's time left stands still after a fall */
        st32(racer + R_FLAGS, flags | 0x2400u);
    unsigned li = ld8(racer + R_INDEX);
    if (li < 8u && g_line[li].boost) {  /* learned_line: the player began a boost here */
        g_line[li].boost = 0;
        flags = ld32(racer + R_FLAGS);
        if (ld8(racer + R_STATE) == 5u && !(flags & 0x400u) && (int)ld32(racer + 0xB90u) <= 0 &&
            (s->free || air >= (int)ld32(level_block(racer) + 0x28u))) {
            st32(racer + R_FLAGS, flags | 0x2400u);
            g_line[li].boosts++;
        }
    }
    if (s->free) { tornado(racer, s); return full; }
    if (!ld8(racer + R_LAP)) return full;       /* the start: everybody crosses the line with a full tank */
    if ((ld32(racer + 0xBA8u) & 0x02000000u) && air < (int)full / 100 * 90)  /* in a pit: the button leaves it, and the game's driver taps it twice a second */
        st32(racer + R_FLAGS, ld32(racer + R_FLAGS) & ~0x10u);
    tornado(racer, s);
    if (!s->floor) return (uint32_t)(air > (int)full ? (int)full : air);
    return (uint32_t)(air < least ? least : air > (int)full ? (int)full : air);
}

/* 818160CC, the step's air is paid: some gears take more for a boost than the level's price, which could empty the tank
 * in one step and put the racer on foot */
void cpu_racer_floor(uint32_t racer) {
    const Skill* s = skill_of(racer);
    if (!s || !s->boost || !s->floor || !ld8(racer + R_CPU)) return;
    int least = (int)ld32(level_block(racer) + 0x1Cu) / 100 * s->floor;
    if ((int)ld32(racer + R_AIR) < least) st32(racer + R_AIR, (uint32_t)least);
}

uint32_t cpu_racer_gap(uint32_t racer, uint32_t gap) {
    static int test = -1, forced;  /* SR_CPU_TESTGAP=<1/100 s> (tests): as if the player were that far ahead (< 0: behind), at every level */
    if (test < 0) { const char* e = getenv("SR_CPU_TESTGAP"); test = e != NULL; forced = e ? atoi(e) : 0; }
    if (test) gap = (uint32_t)forced;
    const Skill* s = skill_of(racer);
    if (!s) return gap;
    int g = s->ahead < 0 ? 3000 : (int)gap;  /* 30 s: +70 km/h, and with it the game steers these racers better (+0x7FC..) */
    if (g > 0 && careful(racer)) return 0;  /* no extra speed where the racer just went over the edge */
    return (uint32_t)(g * (g < 0 ? s->ahead : s->behind) / 100);
}

/* a flight (fly type) starts within the next points: with a boost the racer shoots past its path and falls */
static int flight_ahead(uint32_t racer) {
    uint32_t nodes = ld32(ld32(racer + R_COURSE) + 0xCu);
    for (uint32_t k = 0; k <= 0xAu; k += 2u) {
        unsigned n = ld16(racer + R_NODE + k);
        if (k != 2u && n != 0xFFFFu && (ld16(nodes + 0x30u * n + 6u) & 0x1800u)) return 1;  /* +0x838 is the point before */
    }
    return 0;
}

static int boost_ok(uint32_t racer, const Skill* s) {
    if (ld8(racer + R_BOOSTS) >= 100u || fell_here(racer) || flight_ahead(racer) || low(racer, s)) return 0;  /* fell, or turning back */
    uint32_t b = level_block(racer);
    return (int)ld32(racer + R_AIR) >= (int)ld32(b + 0x28u) + (int)ld32(b + 0x1Cu) / 100 * s->reserve;
}

double cpu_racer_boost_below(uint32_t racer, double speed) {
    const Skill* s = skill_of(racer);
    if (!s || !s->boost) return speed;
    return (double)ldf32(level_block(racer) + 0x34u) - s->margin / 216.0;
}

/* 818A21E4: is the way straight ahead? The game's own answer is always no: it takes the angle between the racer's
 * direction and the way to the next two points with heights it never filled in (0 of 73,000 checks, 2026-12-30), so
 * its computer racers only ever boost at a racer in front of them. to = the ways to the points (x, y, z each). */
uint32_t cpu_racer_straight(uint32_t racer, uint32_t to, uint32_t game) {
    const Skill* s = skill_of(racer);
    if (!s || !s->boost) return game;
    float hx = ldf32(racer + 0x358u), hz = ldf32(racer + 0x360u);
    float wx = 0.5f * (ldf32(to) + ldf32(to + 0xCu)), wz = 0.5f * (ldf32(to + 8u) + ldf32(to + 0x14u));
    float dot = hx * wx + hz * wz, h2 = hx * hx + hz * hz, w2 = wx * wx + wz * wz;
    float cos2 = s->boost >= 2 ? 0.94f : 0.97f;  /* within about 14 / 10 degrees; squares: no maths library, the same everywhere */
    return dot > 0.0f && dot * dot >= cos2 * h2 * w2;
}

uint32_t cpu_racer_boosts(uint32_t racer, uint32_t most) {
    const Skill* s = skill_of(racer);
    if (!s || !s->boost) return most;
    return boost_ok(racer, s) ? 256u : 0u;
}

int cpu_racer_uncounted(uint32_t racer) {
    const Skill* s = skill_of(racer);
    return s && s->boost;
}

int cpu_racer_no_attack(uint32_t racer) {
    const Skill* s = skill_of(racer);
    return s && s->boost && !boost_ok(racer, s);
}

/* 818A1C50: the chance of that boost in a second */
double cpu_racer_attack(uint32_t racer, double game) {
    const Skill* s = skill_of(racer);
    return s && s->attack ? (double)s->attack : game;
}

/* a node only some types may use (grind, fly, power) comes before the common way */
uint32_t cpu_racer_route(uint32_t racer, uint32_t node, uint32_t priority) {
    const Skill* s = skill_of(racer);
    if (!s) return priority;
    if (ld16(node + 4u)) return fell(racer) ? 255u : s->route ? 0u : priority;  /* the lowest number wins; equal ones by weight */
    /* A fork of the common road: the way the player's best lap took comes first, after the racer's own type's way. (Put before it, it
     * took the racers off their own shortcuts: 4 s slower on two tracks.) */
    if (s->line && g_best_ok == 1 && learn_allowed() && !fell(racer)) {
        uint32_t c = ld32(racer + R_COURSE), nodes = c >= 0x80000000u && c < 0x81C00000u ? ld32(c + 0xCu) : 0u;
        unsigned count = nodes ? (ld32(c + 0x10u) - nodes) / 0x30u : 0u, at = nodes && node >= nodes ? (node - nodes) / 0x30u : count;
        if (count == g_best.count && ld32(0x81A16CA8u) == g_best.track && at < count && g_best.v[at] && priority > 1u) return 1u;
    }
    return priority;
}

/* 8193F558, Player Entry: the computer racers get their gear after the players are done. The game starts its search at
 * the first gear, which every character has; 2 = its random pick (the player's R button): one the save owns and the
 * character can ride (cpu_racer_gear_roll). */
static int gear_mode(void) {  /* the menu's race kind (its work +0x0E): Free Race, World Grand Prix, our story pick (netplay.c) */
    const Skill* s = skill();
    uint32_t task = ld32(0x8021C314u), menu = task >= 0x80000000u ? ld32(task + 0x18u) : 0u, work = menu >= 0x80000000u ? ld32(menu + 0x10u) : 0u;
    if (!s || !s->gear || work < 0x80000000u) return 0;
    unsigned kind = ld8(work + 0x0Eu);
    return kind == 0u || kind == 2u || kind == 100u;
}

uint32_t cpu_racer_gear_pick(uint32_t game) { return gear_mode() ? 2u : game; }

/* 81941618, the random pick itself (table = the gear table, roll = the game's 15 random bits, game = its pick among its own
 * 41 gears; also the player's R button). A computer racer whose character may ride added gears (Running Gear, gear/<Name>/)
 * gets one of them for half of the rolls; the cycler's own checks follow (rider, owned) and roll again. The same rider check
 * leaves them out in a room where not everybody has them. */
uint32_t cpu_racer_gear_roll(uint32_t racer, uint32_t table, uint32_t roll, uint32_t game) {
    uint32_t char_slots_gear_rider(uint32_t racer, uint32_t gear, uint32_t bit);
    int char_slots_gear_last(void);
    if (!ld8(racer + R_CPU) || !gear_mode()) return game;
    static int always = -1;  /* SR_CPU_ADDEDGEAR=1 (tests): always an added one when there is one; =<gear>: that one */
    if (always < 0) always = getenv("SR_CPU_ADDEDGEAR") ? atoi(getenv("SR_CPU_ADDEDGEAR")) : 0;
    uint32_t added[24], n = 0, bit = 1u << (ld8(racer + 0xBAu) & 31u);
    for (uint32_t g = 41u; g <= (uint32_t)char_slots_gear_last() && g < 64u && n < 24u; g++)
        if (ld32(table + g * 0x1D0u) & char_slots_gear_rider(racer, g, bit)) added[n++] = g;
    for (uint32_t i = 0; always > 1 && i < n; i++) if (added[i] == (uint32_t)always) return added[i];
    if (n && ((roll & 1u) || always)) return added[(roll >> 1) % n];
    /* A gear he could never fill up again: no pits (gear record +0x60 bit 0x4000, racer +0x9D4) and no air from tricks (+0x54 = -1) or rings
     * for air (bit 0x400): on foot for the rest of the race. The Chaos Emerald is one of them */
    uint32_t rec = table + game * 0x1D0u, kind = ld32(rec + 0x60u);
    return (kind & 0x4000u) && ((kind & 0x400u) || ldf32(rec + 0x54u) <= -1.0f) ? 0u : game;
}

void cpu_racer_gear_done(uint32_t racer) {
    if (gear_mode()) rt_log("[cpu] racer character %u rides gear %u", ld8(racer + 0xBAu), ld8(racer + R_GEAR));
}
