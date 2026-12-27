/* Online relay client: see relay.h and docs/notes/online-relay.md. Our own protocol (RRLY v1). */
#define _CRT_RAND_S
#include "relay.h"
#include "online_boot.h"
#include "lan_lobby.h"
#include "inet.h"
#include "net_compat.h"
#include "overlay.h"
#include "runtime.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif
#ifdef __SWITCH__
#include <switch.h>
#endif

extern const char g_build_version[];

enum { T_HELLO = 1, T_COOKIE, T_WELCOME, T_KEEPALIVE, T_COUNTS, T_CREATE = 10, T_ROOM, T_LIST, T_ROOMS, T_JOIN, T_ERROR,
       T_LEAVE, T_READY, T_START, T_QUICK, T_JOIN_REQUEST, T_JOIN_NOTICE, T_CHAT_SEND, T_CHAT_LINE, T_CHAT_ERROR, T_RETURN_ROOM,
       T_PEERS, T_DATA = 30, T_FROM, T_PUNCH = 40 };
enum { HELLO_SIZE = 128, BUILD = 40, COOKIE = 16, CODE = 10, VIRT_NET = 0x7F580000u /* 127.88.0.0 */, VIRT_PORT = 7777 };

static RelayInfo ri;
static int direct_off(void);
static void direct_reset(void);
static struct sockaddr_in server;
static char server_name[128], my_name[RELAY_NAME];
static uint8_t cookie[COOKIE], player_id[16];
static uint64_t token, hello_last, keep_last, keep_sent, heard, started;
/* hello resends wait longer each time (1 s, 2 s, 4 s): at a round trip over 0.5 s the old fixed 0.5 s resend made the
 * server open a second session and drop the first, which the game had already taken: it was then ignored and gave
 * up 15 s later ("Lost the online server", far-away players, Discord 2026-12-19) */
static uint64_t hello_gap, online_since;
static uint64_t resume_token, return_attempt, return_sent;
static char resume_server[sizeof server_name];
static _Atomic int return_allowed, return_requested, return_ready;
static _Atomic int resolved; /* 0 resolving, 1 done, -1 failed */
static uint32_t resolved_ip; static int resolved_port;
static unsigned data_out, data_in, data_drop; static uint64_t stats_last; /* SR_RELAYLOG=1: every 5 s */

const char* relay_default_server(void) {
    const char* e = getenv("SR_RELAY");
    if (e && *e) return e;
    if (resume_token && resume_server[0]) return resume_server;
    return "129.158.207.246:7790"; /* the Riders Rebuilt relay (Oracle Cloud US East, reserved address; user OK 2026-12-01) */
}

static void put16(uint8_t* p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put64(uint8_t* p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static unsigned get16(const uint8_t* p) { return p[0] | p[1] << 8; }
static uint32_t get32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t get64(const uint8_t* p) { return (uint64_t)get32(p) | (uint64_t)get32(p + 4) << 32; }
static void field(uint8_t* dst, int cap, const char* s) { memset(dst, 0, cap); if (s) strncpy((char*)dst, s, cap - 1); }
static void text(char* dst, int cap, const uint8_t* src, int n) { /* printable characters only */
    int k = 0;
    for (int i = 0; i < n && src[i] && k + 1 < cap; i++) if (src[i] >= 32 && src[i] < 127) dst[k++] = (char)src[i];
    dst[k] = 0;
}

static void random_bytes(uint8_t* b, int n) {
#ifdef _WIN32
    for (int i = 0; i < n; i++) { unsigned v = 0; rand_s(&v); b[i] = (uint8_t)v; }
#elif defined(__SWITCH__)
    randomGet(b, n);
#elif defined(SR_PS5)
    arc4random_buf(b, (size_t)n);
#else
    FILE* f = fopen("/dev/urandom", "rb");
    size_t got = f ? fread(b, 1, n, f) : 0;
    if (f) fclose(f);
    for (int i = (int)got; i < n; i++) b[i] = (uint8_t)(platform_now_ns() >> (i % 8 * 8)) ^ (uint8_t)rand();
#endif
}

/* Reject the incomplete final group so every seat has the same odds. */
int net_random_index(int count) {
    if (count <= 1 || count > 256) return 0;
    uint8_t draw;
    do { random_bytes(&draw, 1); } while (draw >= 256 - 256 % count);
    return draw % count;
}

/* An anonymous id kept next to settings.ini: the server uses it only to replace this device's older session (a
 * phone that changed networks). Other players never see it. */
static void relay_file(char path[512], const char* filename) {
    snprintf(path, 512, "%s", platform_settings_path());
    char* slash = strrchr(path, '/'); char* back = strrchr(path, '\\');
    if (back > slash) slash = back;
    if (slash) snprintf(slash + 1, 512 - (slash + 1 - path), "%s", filename);
    else snprintf(path, 512, "%s", filename);
}

static void load_player_id(void) {
    char path[512];
    relay_file(path, "online_id.txt");
    FILE* f = fopen(path, "rb");
    char hex[40] = {0};
    if (f) { size_t n = fread(hex, 1, 32, f); fclose(f); hex[n] = 0; }
    int ok = strlen(hex) == 32;
    for (int i = 0; ok && i < 16; i++) { unsigned v; ok = sscanf(hex + 2 * i, "%2x", &v) == 1; player_id[i] = (uint8_t)v; }
    if (ok) return;
    random_bytes(player_id, 16);
    if ((f = fopen(path, "wb"))) { for (int i = 0; i < 16; i++) fprintf(f, "%02x", player_id[i]); fclose(f); }
}

int relay_restore_party_ticket(void) {
    char path[512];
    relay_file(path, "online-return.bin");
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    uint8_t bytes[16 + sizeof resume_server];
    size_t len = fread(bytes, 1, sizeof bytes, f);
    fclose(f);
    time_t now = time(NULL);
    if (len != sizeof bytes || now < 0 || (uint64_t)now >= get64(bytes + 8) ||
        !get64(bytes) || !memchr(bytes + 16, 0, sizeof resume_server)) {
        remove(path);
        return 0;
    }
    const char* override = getenv("SR_RELAY");
    if (override && *override && strcmp(override, (const char*)bytes + 16)) return 0;
    resume_token = get64(bytes);
    memcpy(resume_server, bytes + 16, sizeof resume_server);
    return 1;
}

static int save_party_ticket(void) {
    time_t now = time(NULL);
    if (now < 0) return 0;
    uint8_t bytes[16 + sizeof resume_server] = {0};
    put64(bytes, token);
    put64(bytes + 8, (uint64_t)now + 90);
    snprintf((char*)bytes + 16, sizeof resume_server, "%s", server_name);
    char path[512];
    relay_file(path, "online-return.bin");
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    size_t written = fwrite(bytes, 1, sizeof bytes, f);
    if (fclose(f) == 0 && written == sizeof bytes) return 1;
    remove(path);
    return 0;
}

static int platform_code(void) {
#if defined(__ANDROID__)
    return 3;
#elif defined(__SWITCH__)
    return 2;
#elif defined(_WIN32)
    return 1;
#else
    return 4;
#endif
}

static void send_server(const uint8_t* b, int n) { inet_send(b, n, &server); }

static int head(uint8_t* b, int type, int with_token) {
    b[0] = 'R'; b[1] = 'R'; b[2] = 1; b[3] = (uint8_t)type;
    if (!with_token) return 4;
    put64(b + 4, token);
    return 12;
}

static void send_hello(void) {
    uint8_t b[HELLO_SIZE] = {0};
    int n = head(b, T_HELLO, 0);
    put64(b + n, lan_session_compat()); n += 8;
    field(b + n, BUILD, g_build_version); n += BUILD;
    memcpy(b + n, player_id, 16); n += 16;
    field(b + n, RELAY_NAME, my_name); n += RELAY_NAME;
    b[n++] = (uint8_t)platform_code();
    memcpy(b + n, cookie, COOKIE);
    b[n + COOKIE] = direct_off() ? 7 : 15; /* join notices, room chat, party return, direct links (8) */
    if (resume_token && !strcmp(server_name, resume_server))
        put64(b + n + COOKIE + 1, resume_token);
    send_server(b, HELLO_SIZE);
}

static void send_simple(int type, const uint8_t* body, int len) {
    if (ri.state != RELAY_ONLINE) return;
    {   /* SR_TEST_ASKLOST=1 (tests): the first CREATE, JOIN, READY and START of this game never leave it */
        static int on = -1; static unsigned lost;
        if (on < 0) on = getenv("SR_TEST_ASKLOST") != NULL;
        if (on && (type == T_CREATE || type == T_JOIN || type == T_READY || type == T_START) && !(lost >> type & 1u)) {
            lost |= 1u << type; rt_log("[relay] request %d lost on purpose (test)", type); return;
        }
    }
    uint8_t b[64];
    int n = head(b, type, 1);
    if (len) memcpy(b + n, body, len);
    send_server(b, n + len);
}

/* What a player asks of the server is repeated until the server's answer shows it was heard. Each was one packet, sent
 * once: with a few packets in a hundred lost, a room was never opened or a join never answered and the player sat there;
 * a lost START left the room marked open while it raced, so others saw it in the list, went in and lost it again
 * (players' reports, 2026-12-26; repeated with three copies and 3 % loss). A repeat does no harm: a JOIN of the room one
 * is in is answered with that room, READY and START only set a state. */
static struct { int type, n; uint8_t body[32]; uint64_t since, sent; } ask;  /* CREATE, JOIN: until a room or an error comes */
static int want_ready = -1, want_race;
static uint64_t ready_sent, race_sent;
static void ask_clear(void) { ask.type = 0; want_ready = -1; want_race = 0; }
static uint64_t ask_gap(void) { return 700000000ull + (uint64_t)(ri.rtt_ms > 0 ? ri.rtt_ms : 0) * 2000000ull; }
static void ask_server(int type, const uint8_t* body, int n) {
    ask.type = type; ask.n = n;
    memcpy(ask.body, body, (size_t)n);
    ask.since = ask.sent = platform_now_ns();
    send_simple(type, body, n);
}
static void ask_pump(uint64_t now) {
    if (ri.state != RELAY_ONLINE) { ask_clear(); return; }
    if (ask.type) {
        if (ri.in_room || ri.error[0]) ask.type = 0;
        else if (now - ask.since > 8000000000ull) {
            ask.type = 0;
            snprintf(ri.error, sizeof ri.error, "The online server did not answer. Please try again.");
            rt_log("[relay] no answer to a room request for 8 s");
        } else if (now - ask.sent > ask_gap()) {
            ask.sent = now;
            rt_log("[relay] no answer yet: asking for the room again");
            send_simple(ask.type, ask.body, ask.n);
        }
    }
    if (!ri.in_room) { want_ready = -1; want_race = 0; return; }
    if (ri.room_state != RELAY_ROOM_OPEN) { want_ready = -1; want_race = 0; return; }
    if (want_ready >= 0 && ri.seat >= 0 && ri.seat < RELAY_SEATS) {
        if ((ri.ready[ri.seat] != 0) == want_ready) want_ready = -1;
        else if (now - ready_sent > ask_gap()) { uint8_t b[1] = {(uint8_t)want_ready}; ready_sent = now; send_simple(T_READY, b, 1); }
    }
    if (want_race && ri.seat == 0 && now - race_sent > ask_gap()) {
        uint8_t b[1] = {1};
        race_sent = now;
        rt_log("[relay] the server still shows this room as open: telling it again that it races");
        send_simple(T_START, b, 1);
    }
}

/* ---- Direct links (server PEERS, HELLO capability 8; docs/notes/online-relay.md "Direct links").
 * While players share a room, the server tells each game the public address it sees for the other members and a
 * random room key. The games send small PUNCH packets straight to each other (UDP hole punching, from the same
 * socket the server knows). A seat whose PUNCH answers keep arriving is "up": lobby and race packets for it go
 * straight there instead of through the server, which saves the detour (EU <-> US server <-> EU). Without answers
 * for DIRECT_DOWN_NS the seat goes back to the server at once; the server session stays open all the time.
 * Packets from an address are accepted only after a PUNCH with the room key and that seat came from it. Nothing in
 * the lockstep changes: a direct packet is handed over with the seat's virtual address, like FROM. SR_DIRECT=0
 * turns it off (tests, or a player who wants the server path). */
enum { DIRECT_PUNCH_SIZE = 22 };
#define DIRECT_DOWN_NS 1000000000ull
/* addr: where PUNCH and game packets go (the server's public address of the seat, or its home-network address once
 * that answered); pub: the public address from PEERS (a new one means the seat moved); lan: the seat's home-network
 * address, heard from its LAN hint (lan_lobby.c LANSEAT). Two devices behind one router share the public address and
 * most routers do not loop it back, so without lan they always went through the server (2026-12-21: 67 ms, 10
 * frames of input delay between a PC and a device in the same house). */
typedef struct { struct sockaddr_in addr, pub, lan; int known, verified, up, rtt_ms, lan_known; uint64_t since, heard_answer, sent; } Direct;
static Direct direct[RELAY_SEATS];
static uint64_t direct_key, peers_asked, direct_log;
static unsigned direct_sent, direct_got; /* game packets on direct links (SR_RELAYLOG=1 logs them every 5 s) */
static int direct_seat = -1;
static int direct_off(void) {
    static int off = -1;
    if (off < 0) off = getenv("SR_DIRECT") && !atoi(getenv("SR_DIRECT"));
    return off;
}
static void direct_reset(void) {
    for (int s = 0; s < RELAY_SEATS; s++)
        if (direct[s].up) rt_log("[direct] seat %d: back through the online server (left the room)", s + 1);
    memset(direct, 0, sizeof direct);
    direct_key = 0; direct_seat = -1; peers_asked = 0;
}
static void direct_send_punch(int s, int answer, uint64_t t) {
    uint8_t b[DIRECT_PUNCH_SIZE];
    head(b, T_PUNCH, 0);
    put64(b + 4, direct_key); b[12] = (uint8_t)direct_seat; b[13] = (uint8_t)answer; put64(b + 14, t);
    Direct* d = &direct[s];
    static int no_pub = -1; /* SR_TEST_NO_PUBLIC_PUNCH=1 (tests): the public path is dead, as behind a router without hairpin */
    if (no_pub < 0) no_pub = getenv("SR_TEST_NO_PUBLIC_PUNCH") != NULL;
    int on_pub = d->addr.sin_addr.s_addr == d->pub.sin_addr.s_addr && d->addr.sin_port == d->pub.sin_port;
    if (!(no_pub && on_pub)) inet_send(b, sizeof b, &d->addr);
    if (d->lan_known && on_pub) inet_send(b, sizeof b, &d->lan); /* not up yet: try the home network too */
}
static void direct_pump(uint64_t now) {
    ask_pump(now);
    if (direct_off() || ri.state != RELAY_ONLINE || !ri.in_room || ri.room_state == RELAY_ROOM_RETURNING) {
        if (direct_key || direct_seat >= 0) direct_reset();
        return;
    }
    if (now - peers_asked > 1000000000ull) { peers_asked = now; send_simple(T_PEERS, NULL, 0); } /* members change */
    if (!direct_key || direct_seat < 0) return;
    static int verbose = -1;
    if (verbose < 0) verbose = getenv("SR_RELAYLOG") && atoi(getenv("SR_RELAYLOG")) > 0;
    if (verbose && now - direct_log > 5000000000ull) {
        direct_log = now;
        rt_log("[direct] game packets direct: sent %u, received %u; through the server: sent %u, received %u",
               direct_sent, direct_got, data_out, data_in);
    }
    for (int s = 0; s < RELAY_SEATS; s++) {
        Direct* d = &direct[s];
        if (!d->known) continue;
        if (d->up && now - d->heard_answer > DIRECT_DOWN_NS) {
            d->up = 0;
            rt_log("[direct] seat %d: no answer for 1 s, back through the online server", s + 1);
        }
        /* fast while trying (10 a second for 3 s, then 2), 4 a second once up: keeps the router's door open */
        uint64_t gap = d->up ? 250000000ull : now - d->since < 3000000000ull ? 100000000ull : 500000000ull;
        if (now - d->sent > gap) { d->sent = now; direct_send_punch(s, 0, now); }
    }
}
static void direct_peers(const uint8_t* b, int n, uint64_t now) { /* T_PEERS body: key, my seat, count, entries */
    if (direct_off() || n < 10) return;
    uint64_t key = get64(b); int me = b[8], count = b[9];
    if (me >= RELAY_SEATS || n < 10 + count * 7) return;
    if (key != direct_key) { direct_reset(); direct_key = key; }
    direct_seat = me;
    int listed[RELAY_SEATS] = {0};
    for (int i = 0; i < count; i++) {
        const uint8_t* e = b + 10 + i * 7;
        int s = e[0];
        if (s >= RELAY_SEATS || s == me) continue;
        struct sockaddr_in a; memset(&a, 0, sizeof a);
        a.sin_family = AF_INET; memcpy(&a.sin_addr.s_addr, e + 1, 4); a.sin_port = htons((uint16_t)get16(e + 5));
        listed[s] = 1;
        Direct* d = &direct[s];
        if (!d->known || d->pub.sin_addr.s_addr != a.sin_addr.s_addr || d->pub.sin_port != a.sin_port) {
            if (d->up) rt_log("[direct] seat %d moved: trying again", s + 1);
            memset(d, 0, sizeof *d);
            d->addr = d->pub = a; d->known = 1; d->since = now;
            rt_log("[direct] seat %d: trying a direct link", s + 1);
        }
    }
    for (int s = 0; s < RELAY_SEATS; s++)
        if (!listed[s] && direct[s].known) {
            if (direct[s].up) rt_log("[direct] seat %d left: direct link closed", s + 1);
            memset(&direct[s], 0, sizeof direct[s]);
        }
}
/* A datagram that did not come from the server: a PUNCH, or lobby / race data from a verified seat. */
static int direct_in(unsigned char* b, int n, struct sockaddr_in* from) {
    int s = -1;
    int via_lan = 0;
    for (int i = 0; i < RELAY_SEATS && s < 0; i++)
        if (direct[i].known && direct[i].addr.sin_addr.s_addr == from->sin_addr.s_addr && direct[i].addr.sin_port == from->sin_port) s = i;
    for (int i = 0; i < RELAY_SEATS && s < 0; i++)
        if (direct[i].known && direct[i].lan_known && direct[i].lan.sin_addr.s_addr == from->sin_addr.s_addr &&
            direct[i].lan.sin_port == from->sin_port) s = i, via_lan = 1;
    if (s < 0) return -1; /* not ours: the caller handles it as before */
    Direct* d = &direct[s];
    {   /* SR_TEST_NO_PUBLIC_PUNCH=1: nothing arrives on the public path either */
        static int no_pub = -1;
        if (no_pub < 0) no_pub = getenv("SR_TEST_NO_PUBLIC_PUNCH") != NULL;
        if (no_pub && !via_lan && d->addr.sin_addr.s_addr == d->pub.sin_addr.s_addr && d->addr.sin_port == d->pub.sin_port) return 0;
    }
    uint64_t now = platform_now_ns();
    static uint64_t drop_ns = 1, first_up; /* SR_DIRECT_DROP_AFTER=<s>: test hook, this game goes deaf to direct
                                             * packets that long after the first link came up (fallback test) */
    if (drop_ns == 1) drop_ns = getenv("SR_DIRECT_DROP_AFTER") ? (uint64_t)atoi(getenv("SR_DIRECT_DROP_AFTER")) * 1000000000ull : 0;
    if (drop_ns && first_up && now - first_up > drop_ns) return 0;
    if (n == DIRECT_PUNCH_SIZE && b[0] == 'R' && b[1] == 'R' && b[2] == 1 && b[3] == T_PUNCH) {
        if (get64(b + 4) != direct_key || b[12] != s) return 0;
        if (via_lan) d->addr = d->lan; /* the seat answers on the home network: use that path from now on */
        d->verified = 1;
        if (!b[13]) { direct_send_punch(s, 1, get64(b + 14)); return 0; }
        uint64_t t = get64(b + 14);
        if (t > now || now - t > 5000000000ull) return 0;
        d->rtt_ms = (int)((now - t) / 1000000);
        d->heard_answer = now;
        if (!d->up) {
            d->up = 1;
            if (!first_up) first_up = now;
            int home = d->lan_known && d->addr.sin_addr.s_addr == d->lan.sin_addr.s_addr && d->addr.sin_port == d->lan.sin_port;
            rt_log("[direct] seat %d: direct link up%s, %d ms round trip (online server %d ms from here)", s + 1,
                   home ? " on this home network" : "", d->rtt_ms, ri.rtt_ms);
        }
        return 0;
    }
    if (!d->verified || n < 2 || b[0] != 'S' || b[1] != 'R') return 0; /* only game packets, only after a PUNCH */
    relay_seat_addr(s, from);
    direct_got++;
    return n;
}
void relay_direct_pump(void) { direct_pump(platform_now_ns()); }

/* Same-house direct links (lan_lobby.c broadcasts these on the home network, UDP 7779). The tag is a hash of the room
 * key, so the key itself never goes on the network; a seat's home address is only used after a PUNCH from it with
 * the key. Older games ignore the broadcast and keep the server path. */
static uint64_t direct_tag(void) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (int i = 0; i < 8; i++) h = (h ^ ((direct_key >> (8 * i)) & 0xFF)) * 0x100000001B3ull;
    return h ^ 0x5352484F4D454E45ull; /* never equal to the key */
}
static int direct_nolan(void) { /* SR_DIRECT_NOLAN=1 (tests): no home-network links, the old behaviour */
    static int off = -1;
    if (off < 0) off = getenv("SR_DIRECT_NOLAN") != NULL;
    return off;
}
int relay_lan_wanted(uint64_t* tag, int* seat) {
    if (direct_off() || direct_nolan() || !direct_key || direct_seat < 0) return 0;
    int want = 0;
    for (int s = 0; s < RELAY_SEATS; s++)
        if (direct[s].known && !direct[s].up) want = 1;
    if (!want) return 0;
    *tag = direct_tag(); *seat = direct_seat;
    return 1;
}
void relay_lan_hint(uint64_t tag, int seat, uint32_t ip, int port) {
    if (direct_off() || direct_nolan() || !direct_key || tag != direct_tag() || seat < 0 || seat >= RELAY_SEATS || seat == direct_seat) return;
    Direct* d = &direct[seat];
    if (!d->known || d->up || port <= 0) return;
    int loop = (ip >> 24) == 127;
    if (d->lan_known && loop && (ntohl(d->lan.sin_addr.s_addr) >> 24) != 127) return; /* keep a real home address */
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(ip); a.sin_port = htons((uint16_t)port);
    if (d->lan_known && d->lan.sin_addr.s_addr == a.sin_addr.s_addr && d->lan.sin_port == a.sin_port) return;
    d->lan = a; d->lan_known = 1;
    rt_log("[direct] seat %d is on this home network: trying there too", seat + 1); /* never the address */
    direct_send_punch(seat, 0, platform_now_ns());
}
int relay_direct_to(const void* to, void* real_out) {
    int s = relay_seat_of(to);
    if (s < 0 || !direct[s].up) return 0;
    memcpy(real_out, &direct[s].addr, sizeof direct[s].addr);
    direct_sent++;
    return 1;
}

void relay_chat_pump(void) {
    direct_pump(platform_now_ns());
    if (ri.state != RELAY_ONLINE || !ri.in_room) return;
    char text[ROOM_CHAT_BYTES + 1];
    if (!overlay_chat_take(ri.room_id, text)) return;
    uint8_t b[12 + 4 + ROOM_CHAT_BYTES];
    int n = head(b, T_CHAT_SEND, 1);
    put32(b + n, ri.room_id);
    n += 4;
    size_t len = strlen(text);
    memcpy(b + n, text, len);
    send_server(b, n + (int)len);
}

static int resolve_thread(void* unused) {
    (void)unused;
    char host[128]; int port = 7790;
    snprintf(host, sizeof host, "%s", server_name);
    char* colon = strrchr(host, ':');
    if (colon) { port = atoi(colon + 1); *colon = 0; }
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
    if (port > 0 && port < 65536 && !getaddrinfo(host, NULL, &hints, &res) && res) {
        resolved_ip = ((struct sockaddr_in*)res->ai_addr)->sin_addr.s_addr; resolved_port = port;
        freeaddrinfo(res);
        atomic_store(&resolved, 1);
    } else atomic_store(&resolved, -1);
    return 0;
}

static void fail(const char* why) {
    ri.state = RELAY_FAILED;
    atomic_store(&return_allowed, 0);
    overlay_chat_room(0);
    snprintf(ri.error, sizeof ri.error, "%s", why);
    rt_log("[relay] %s", why);
}

int relay_begin(const char* server_addr, const char* name) {
    if (!server_addr || !*server_addr) return 0;
    memset(&ri, 0, sizeof ri);
    ri.rtt_ms = -1;
    token = 0; memset(cookie, 0, sizeof cookie);
    snprintf(server_name, sizeof server_name, "%s", server_addr);
    snprintf(my_name, sizeof my_name, "%s", name && *name ? name : "Player");
    load_player_id();
    atomic_store(&resolved, 0);
    started = platform_now_ns(); hello_last = heard = online_since = 0; hello_gap = 1000000000ull;
    ri.state = RELAY_CONNECTING;
    rt_log("[relay] connecting to the online server");
    rt_thread_start(resolve_thread, NULL);
    return 1;
}

int relay_active(void) { return ri.state == RELAY_ONLINE || ri.state == RELAY_CONNECTING; }
const void* relay_server(void) { return &server; }
const RelayInfo* relay_info(void) { return &ri; }

const RelayInfo* relay_poll(void) {
    uint64_t now = platform_now_ns();
    if (ri.state == RELAY_CONNECTING) {
        int r = atomic_load(&resolved);
        if (r < 0) { fail("The online server's name could not be found. Check this device is online. You can still race on your home network or with a direct code."); return &ri; }
        if (r == 1 && !server.sin_port) {
            memset(&server, 0, sizeof server);
            server.sin_family = AF_INET; server.sin_addr.s_addr = resolved_ip; server.sin_port = htons((uint16_t)resolved_port);
        }
        if (r == 1 && now - hello_last > hello_gap) {
            if (hello_last && hello_gap < 4000000000ull) hello_gap *= 2;
            hello_last = now; send_hello();
        }
        if (now - started > 6000000000ull)
            fail("The online server is not answering. You can still race on your home network or with a direct code.");
    } else if (ri.state == RELAY_ONLINE) {
        relay_chat_pump();
        static int verbose = -1;
        if (verbose < 0) verbose = getenv("SR_RELAYLOG") && atoi(getenv("SR_RELAYLOG")) > 0;
        if (verbose && now - stats_last > 5000000000ull) {
            stats_last = now;
            rt_log("[relay] data sent %u, received %u, not sent %u; in room %d seat %d", data_out, data_in, data_drop, ri.in_room, ri.seat);
        }
        if (now - keep_last > 2000000000ull) {
            keep_last = keep_sent = now;
            uint8_t body[2]; put16(body, ri.rtt_ms < 0 ? 0 : (unsigned)ri.rtt_ms);
            send_simple(T_KEEPALIVE, body, 2);
        }
        if (now - heard > 15000000000ull) {
            fail("Lost the online server. You can still race on your home network or with a direct code.");
            ri.counts_ok = 0;
        }
    }
    return &ri;
}

void relay_end(void) {
    ask_clear();
    if (ri.state == RELAY_ONLINE) send_simple(T_LEAVE, NULL, 0);
    ri.state = RELAY_OFF; ri.in_room = 0; ri.counts_ok = 0;
    direct_reset();
    atomic_store(&return_allowed, 0);
    overlay_chat_room(0);
    memset(&server, 0, sizeof server);
}

void relay_create(int is_public, int seats) {
    uint8_t b[2 + 4 + RELAY_NAME];
    b[0] = (uint8_t)(is_public != 0); b[1] = (uint8_t)(seats < 2 ? 2 : seats > RELAY_SEATS ? RELAY_SEATS : seats);
    put32(b + 2, 0); field(b + 6, RELAY_NAME, my_name);
    ri.error[0] = 0; ri.error_code = 0;
    ask_server(T_CREATE, b, sizeof b);
}
void relay_join_code(const char* code) {
    uint8_t b[1 + CODE + 1] = {1};
    int k = 0;
    for (const char* p = code; p && *p && k < CODE; p++) {
        char c = *p;
        if (c == 'O' || c == 'o') c = '0';
        else if (c == 'I' || c == 'i' || c == 'L' || c == 'l') c = '1';
        if (c >= '0' && c <= '9') b[1 + k++] = (uint8_t)c;
    }
    ri.error[0] = 0; ri.error_code = 0;
    ask_server(T_JOIN, b, sizeof b);
}
void relay_join_id(uint32_t id) { uint8_t b[5] = {0}; put32(b + 1, id); ri.error[0] = 0; ask_server(T_JOIN, b, 5); }

void relay_request_join(uint32_t id) {
    uint8_t b[4];
    put32(b, id);
    ri.error[0] = 0;
    ri.requested_room = id;
    ri.notified_room = 0;
    send_simple(T_JOIN_REQUEST, b, sizeof b);
}
void relay_quick(int on) {
    uint8_t b[3] = {(uint8_t)(on != 0)}; put16(b + 1, ri.rtt_ms < 0 ? 0 : (unsigned)ri.rtt_ms);
    ri.searching = on != 0; ri.error[0] = 0;
    ask.type = 0;
    send_simple(T_QUICK, b, 3);
}
void relay_list(int page) { uint8_t b[1] = {(uint8_t)page}; send_simple(T_LIST, b, 1); }
void relay_leave(void) {
    ask_clear();
    send_simple(T_LEAVE, NULL, 0);
    ri.in_room = 0;
    atomic_store(&return_allowed, 0);
    overlay_chat_room(0);
}
void relay_set_ready(int ready) { uint8_t b[1] = {(uint8_t)(ready != 0)}; want_ready = ready != 0; ready_sent = platform_now_ns(); send_simple(T_READY, b, 1); }
void relay_race(int racing) { uint8_t b[1] = {(uint8_t)(racing != 0)}; want_race = racing != 0; race_sent = platform_now_ns(); send_simple(T_START, b, 1); }

int relay_can_return_party(void) { return atomic_load(&return_allowed); }
int relay_party_return_ready(void) { return atomic_load(&return_ready); }
void relay_request_party_return(void) {
    if (relay_can_return_party() && !atomic_exchange(&return_requested, 1))
        overlay_set_banner("Asking the relay to reopen your lobby...");
}

void relay_party_return_pump(void) {
    if (!atomic_load(&return_requested)) {
        return_attempt = return_sent = 0;
        return;
    }
    uint64_t now = platform_now_ns();
    if (!return_attempt) return_attempt = now;
    if (now - return_attempt > 4000000000ull) {
        atomic_store(&return_requested, 0);
        return_attempt = return_sent = 0;
        overlay_set_banner("The relay did not confirm the lobby return. Try again.");
        return;
    }
    if (!return_sent || now - return_sent >= 250000000ull) {
        uint8_t b[4];
        put32(b, ri.room_id);
        send_simple(T_RETURN_ROOM, b, sizeof b);
        return_sent = now;
    }
}

void relay_seat_addr(int seat, void* out) {
    struct sockaddr_in* a = out;
    memset(a, 0, sizeof *a);
    a->sin_family = AF_INET; a->sin_addr.s_addr = htonl(VIRT_NET | (uint32_t)(seat + 1)); a->sin_port = htons(VIRT_PORT);
}
int relay_seat_of(const void* p) {
    const struct sockaddr_in* a = p;
    uint32_t ip = ntohl(a->sin_addr.s_addr);
    if ((ip & 0xFFFFFF00u) != VIRT_NET || ntohs(a->sin_port) != VIRT_PORT) return -1;
    int seat = (int)(ip & 0xFF) - 1;
    return seat >= 0 && seat < RELAY_SEATS ? seat : -1;
}

static void counts(const uint8_t* p) {
    ri.players_online = (int)get32(p); ri.public_rooms = (int)get32(p + 4);
    ri.players_racing = (int)get32(p + 8); ri.races_today = (int)get32(p + 12); ri.counts_ok = 1;
}

int relay_unwrap(unsigned char* b, int n, void* from_v) {
    struct sockaddr_in* from = from_v;
    if (ri.state == RELAY_OFF || !server.sin_port) return -1;
    if (from->sin_addr.s_addr != server.sin_addr.s_addr || from->sin_port != server.sin_port) return direct_in(b, n, from);
    if (n < 4 || b[0] != 'R' || b[1] != 'R' || b[2] != 1) return 0;
    uint64_t now = platform_now_ns();
    heard = now;
    switch (b[3]) {
    case T_PEERS:
        direct_peers(b + 4, n - 4, now);
        return 0;
    case T_FROM:
        if (n < 5 || b[4] >= RELAY_SEATS) return 0;
        data_in++;
        relay_seat_addr(b[4], from);
        memmove(b, b + 5, n - 5);
        return n - 5;
    case T_COOKIE:
        if (n == 4 + COOKIE && ri.state == RELAY_CONNECTING) { memcpy(cookie, b + 4, COOKIE); hello_last = 0; hello_gap = 1000000000ull; }
        return 0;
    case T_WELCOME:
        if (n >= 4 + 8 + 1 + 16 && ri.state == RELAY_ONLINE && get64(b + 4) != token && online_since &&
            now - online_since < 15000000000ull) {
            /* a resent hello was answered too: the server keeps only its newest session for this address */
            token = get64(b + 4); counts(b + 13);
            rt_log("[relay] the server answered a repeated hello: using its newest session");
            return 0;
        }
        if (n >= 4 + 8 + 1 + 16 && ri.state == RELAY_CONNECTING) {
            token = get64(b + 4); counts(b + 13);
            ri.state = RELAY_ONLINE; ri.rtt_ms = (int)((now - hello_last) / 1000000); online_since = now;
            if (resume_token && !strcmp(server_name, resume_server)) {
                char path[512];
                relay_file(path, "online-return.bin");
                remove(path);
                resume_token = 0;
            }
            keep_last = now;
            rt_log("[relay] online: %d players online, %d open public rooms, ping %d ms", ri.players_online,
                   ri.public_rooms, ri.rtt_ms);
        }
        return 0;
    case T_COUNTS:
        if (n >= 4 + 16) { counts(b + 4); if (keep_sent) ri.rtt_ms = (int)((now - keep_sent) / 1000000); keep_sent = 0; }
        return 0;
    case T_ROOM: {
        enum { FIXED = 4 + 4 + 11 + 1 + 1 + 1 + 4 + 1, PER = 3 + RELAY_NAME };
        if (ri.state != RELAY_ONLINE || n < FIXED + RELAY_SEATS * PER) return 0;
        const uint8_t* p = b + 4;
        int first = !ri.in_room;
        if (!first && ri.room_id == get32(p) && ri.room_state == RELAY_ROOM_OPEN &&
            p[16] == RELAY_ROOM_RETURNING) return 0;
        ri.room_id = get32(p); text(ri.code, sizeof ri.code, p + 4, 11);
        ri.seat = p[15]; ri.room_state = p[16]; ri.seats = p[17]; ri.count = p[22];
        p = b + FIXED;
        for (int i = 0; i < RELAY_SEATS; i++, p += PER) {
            ri.used[i] = p[0]; ri.ready[i] = p[1]; text(ri.names[i], RELAY_NAME, p + 3, RELAY_NAME);
        }
        ri.in_room = 1; ri.searching = 0;
        const int chat_flag = FIXED + RELAY_SEATS * PER;
        overlay_chat_room(n > chat_flag && (b[chat_flag] & 1) ? ri.room_id : 0);
        atomic_store(&return_allowed, n > chat_flag && (b[chat_flag] & 2) &&
                     ri.seat == 0 && ri.room_state != RELAY_ROOM_RETURNING);
        if (first) rt_log("[relay] in %s room %u, seat %d of %d%s%s", ri.code[0] ? "a private" : "a public", ri.room_id,
                          ri.seat + 1, ri.seats, ri.code[0] ? ", code " : "", ri.code);
        return 0;
    }
    case T_ROOMS: {
        enum { PER = 4 + RELAY_NAME + 4 + 2 };
        if (n < 8) return 0;
        ri.rooms_total = (int)get16(b + 4);
        int k = b[7] > 8 ? 8 : b[7];
        if (n < 8 + k * PER) return 0;
        const uint8_t* p = b + 8;
        for (int i = 0; i < k; i++, p += PER) {
            ri.rooms[i].id = get32(p); text(ri.rooms[i].host, RELAY_NAME, p + 4, RELAY_NAME);
            ri.rooms[i].players = p[25]; ri.rooms[i].seats = p[26]; ri.rooms[i].racing = p[27] & 1; ri.rooms[i].same = p[28];
            ri.rooms[i].join_notices = (p[27] & 2) != 0;
            ri.rooms[i].ping = (int)get16(p + 29);
        }
        ri.rooms_n = k;
        return 0;
    }
    case T_JOIN_REQUEST:
        if (n == 8 && get32(b + 4) == ri.requested_room && !ri.in_room) {
            ri.notified_room = ri.requested_room;
            ri.requested_room = 0;
        }
        return 0;
    case T_JOIN_NOTICE:
        if ((n == 8 + RELAY_NAME || n == 9 + RELAY_NAME) && ri.in_room && get32(b + 4) == ri.room_id) {
            char name[RELAY_NAME], notice[160];
            text(name, sizeof name, b + 8, RELAY_NAME);
            const char* action = n == 9 + RELAY_NAME && (b[8 + RELAY_NAME] & 2)
                ? "After the race, the host can use Online > Return to lobby together."
                : "To invite them, the host can create a new public room after this race.";
            snprintf(notice, sizeof notice, "%s wants to join. %s", name, action);
            rt_log("[relay] %s", notice);
            overlay_join_notice(notice);
        }
        return 0;
    case T_CHAT_LINE:
        if (n > 8 + RELAY_NAME && n <= 8 + RELAY_NAME + ROOM_CHAT_BYTES && ri.in_room && get32(b + 4) == ri.room_id) {
            char name[RELAY_NAME], line[ROOM_CHAT_BYTES + 1];
            text(name, sizeof name, b + 8, RELAY_NAME);
            memcpy(line, b + 8 + RELAY_NAME, n - 8 - RELAY_NAME);
            line[n - 8 - RELAY_NAME] = 0;
            overlay_chat_receive(name, line);
        }
        return 0;
    case T_CHAT_ERROR:
        if (n > 8 && ri.in_room && get32(b + 4) == ri.room_id) {
            char message[96];
            text(message, sizeof message, b + 8, n - 8);
            overlay_chat_error(message);
        }
        return 0;
    case T_RETURN_ROOM:
        if (n == 8 && ri.in_room && inet_handed() && get32(b + 4) == ri.room_id &&
            !relay_party_return_ready()) {
            if (!save_party_ticket()) {
                overlay_set_banner("Could not save your lobby seat. Check free space before reopening Online.");
                return 0;
            }
            atomic_store(&return_requested, 0);
            atomic_store(&return_allowed, 0);
            atomic_store(&return_ready, 1);
            rt_log("[relay] returning to the same lobby");
        }
        return 0;
    case T_ERROR:
        if (n >= 6) {
            ri.error_code = (int)get16(b + 4);
            text(ri.error, sizeof ri.error, b + 6, n - 6);
            if (ri.error_code == 5 /* the host closed the room */) {
                ri.in_room = 0;
                atomic_store(&return_allowed, 0);
                overlay_chat_room(0);
            }
            if (atomic_exchange(&return_requested, 0)) overlay_set_banner(ri.error);
            if (ri.error_code == 9 /* nobody searching */) ri.searching = 0;
            if (ri.state == RELAY_CONNECTING) fail(ri.error);
            rt_log("[relay] server says (%d): %s", ri.error_code, ri.error);
        }
        return 0;
    default:
        return 0;
    }
}

/* One packet for several seats: the server copies it to every seat of the mask (its DATA message has always
 * carried a seat mask). What a sender has for the whole room goes up once instead of once per seat. */
int relay_wrap_seats(const void* payload, int n, unsigned mask, unsigned char* out, int cap) {
    if (!(mask & 0xFFu) || ri.state != RELAY_ONLINE || n + 13 > cap) { data_drop++; return 0; }
    data_out++;
    int k = head(out, T_DATA, 1);
    out[k++] = (uint8_t)mask;
    memcpy(out + k, payload, n);
    return k + n;
}

int relay_wrap(const void* payload, int n, const void* to, unsigned char* out, int cap) {
    int seat = relay_seat_of(to);
    if (seat < 0 || ri.state != RELAY_ONLINE || n + 13 > cap) { data_drop++; return 0; }
    data_out++;
    int k = head(out, T_DATA, 1);
    out[k++] = (uint8_t)(1u << seat);
    memcpy(out + k, payload, n);
    return k + n;
}
