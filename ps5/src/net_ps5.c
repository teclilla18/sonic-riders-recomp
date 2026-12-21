/*
 * Sonic Riders for the PlayStation 5 - the online code's socket calls (runtime inet.c, lan_lobby.c, netplay.c).
 *
 * Upstream's online code expects its sockets never to wait: each frame it reads until nothing is waiting and sends
 * its lobby announcements, from the game and render threads, after making every socket non-blocking with fcntl.
 * On the console the first lobby poll after Quick Race never came back (klog of 2026-12-20: the last line was
 * "[lobby] this device", right before that poll's first read and its first broadcast). runtime.patch sends those
 * files' recvfrom, recv, sendto and send here, and their "make it non-blocking" step to ps5_socket_nonblocking:
 *
 *  - every call adds MSG_DONTWAIT, which makes that one call return at once whatever mode the socket is in;
 *  - sockets are made non-blocking three ways: fcntl's O_NONBLOCK, the FIONBIO ioctl, and Sony's own socket
 *    option (SO_NBIO, 0x1200 on the PS4; the console ignores it if it does not know it);
 *  - the first call of each kind to each kind of address, every error but "nothing waiting", and any call that
 *    takes over 20 ms are logged as "[ps5] net:", so a call that still waits is the log's last line. Addresses are
 *    logged by kind (broadcast, this network, loopback, internet) and port only: no other player's address.
 *
 * Name lookup lives here too (the second half): the SDK's platform layer has getaddrinfo only as a stub that always
 * fails (its libc.c), so the online server's name was never found (klog of 2026-12-20 18:23: "The online server's
 * name could not be found"). tools/link-title.sh binds getaddrinfo and freeaddrinfo to ps5net_getaddrinfo below.
 *
 * SPDX-License-Identifier: MIT
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <netdb.h>
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>

#include "runtime.h"  /* rt_log */

#define SONY_SO_NBIO 0x1200

enum { OP_RECVFROM, OP_RECV, OP_SENDTO, OP_SEND, OPS };
static const char* const k_op[OPS] = {"recvfrom", "recv", "sendto", "send"};

static _Atomic int g_seen_n, g_errors, g_slow, g_nb_logged;
static _Atomic uint32_t g_seen[32];  /* op, address kind and port of the calls logged so far */

static uint64_t now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

/* 0 none, 1 broadcast, 2 loopback, 3 this network (private ranges), 4 internet */
static int addr_kind(const struct sockaddr* a, unsigned* port) {
    *port = 0;
    if (!a || a->sa_family != AF_INET) return 0;
    const struct sockaddr_in* in = (const struct sockaddr_in*)a;
    uint32_t ip = ntohl(in->sin_addr.s_addr);
    *port = ntohs(in->sin_port);
    if (ip == 0xFFFFFFFFu || (ip & 0xFFu) == 0xFFu) return 1;
    if ((ip >> 24) == 127) return 2;
    if ((ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8) return 3;
    return 4;
}

static const char* kind_name(int k) {
    static const char* const names[] = {"", " to the broadcast address", " to this console (loopback)",
                                        " to this network", " to the internet"};
    return names[k];
}

/* 1 the first time this op goes to this kind of address and port (the call is logged before it is made) */
static int first_of_kind(int op, int kind, unsigned port) {
    uint32_t key = (uint32_t)op << 28 | (uint32_t)kind << 24 | (port & 0xFFFFu);
    int n = atomic_load(&g_seen_n);
    for (int i = 0; i < n && i < 32; i++)
        if (atomic_load(&g_seen[i]) == key) return 0;
    int at = atomic_fetch_add(&g_seen_n, 1);
    if (at >= 32) return 0;
    atomic_store(&g_seen[at], key);
    return 1;
}

static void before(int op, int s, const struct sockaddr* a, size_t n, int* logged) {
    unsigned port;
    int kind = addr_kind(a, &port);
    *logged = first_of_kind(op, kind, port);
    if (!*logged) return;
    if (kind)
        rt_log("[ps5] net: first %s on socket %d%s, port %u (%zu bytes)", k_op[op], s, kind_name(kind), port, n);
    else
        rt_log("[ps5] net: first %s on socket %d (%zu bytes)", k_op[op], s, n);
}

static void after(int op, int s, ssize_t r, int err, uint64_t t0, int logged) {
    uint64_t us = now_us() - t0;
    int waiting = r < 0 && (err == EAGAIN || err == EWOULDBLOCK);
    if (logged)
        rt_log("[ps5] net:   %s returned %zd%s in %llu us", k_op[op], r,
               waiting ? " (nothing waiting)" : r < 0 ? " (error)" : "", (unsigned long long)us);
    if (us > 20000 && atomic_fetch_add(&g_slow, 1) < 20)
        rt_log("[ps5] net: %s on socket %d took %llu ms", k_op[op], s, (unsigned long long)(us / 1000));
    if (r < 0 && !waiting && atomic_fetch_add(&g_errors, 1) < 12)
        rt_log("[ps5] net: %s on socket %d failed: errno %d (%s)", k_op[op], s, err, strerror(err));
}

ssize_t ps5_recvfrom(int s, void* b, size_t n, int f, struct sockaddr* a, socklen_t* l) {
    int logged;
    before(OP_RECVFROM, s, NULL, n, &logged);
    uint64_t t0 = now_us();
    ssize_t r = recvfrom(s, b, n, f | MSG_DONTWAIT, a, l);
    int err = errno;
    after(OP_RECVFROM, s, r, err, t0, logged);
    errno = err;
    return r;
}

ssize_t ps5_recv(int s, void* b, size_t n, int f) {
    int logged;
    before(OP_RECV, s, NULL, n, &logged);
    uint64_t t0 = now_us();
    ssize_t r = recv(s, b, n, f | MSG_DONTWAIT);
    int err = errno;
    after(OP_RECV, s, r, err, t0, logged);
    errno = err;
    return r;
}

ssize_t ps5_sendto(int s, const void* b, size_t n, int f, const struct sockaddr* a, socklen_t l) {
    int logged;
    before(OP_SENDTO, s, a, n, &logged);
    uint64_t t0 = now_us();
    ssize_t r = sendto(s, b, n, f | MSG_DONTWAIT, a, l);
    int err = errno;
    after(OP_SENDTO, s, r, err, t0, logged);
    errno = err;
    return r;
}

ssize_t ps5_send(int s, const void* b, size_t n, int f) {
    int logged;
    before(OP_SEND, s, NULL, n, &logged);
    uint64_t t0 = now_us();
    ssize_t r = send(s, b, n, f | MSG_DONTWAIT);
    int err = errno;
    after(OP_SEND, s, r, err, t0, logged);
    errno = err;
    return r;
}

/* the online code's "make this socket non-blocking", three ways; the first sockets log which ways took */
int ps5_socket_nonblocking(int s) {
    int one = 1;
    int flags = fcntl(s, F_GETFL, 0);
    int r_fcntl = flags >= 0 ? fcntl(s, F_SETFL, flags | O_NONBLOCK) : -1;
    int e_fcntl = r_fcntl < 0 ? errno : 0;
    int now = fcntl(s, F_GETFL, 0);
    int r_ioctl = ioctl(s, FIONBIO, &one);
    int e_ioctl = r_ioctl < 0 ? errno : 0;
    int r_nbio = setsockopt(s, SOL_SOCKET, SONY_SO_NBIO, &one, sizeof one);
    int e_nbio = r_nbio < 0 ? errno : 0;
    if (atomic_fetch_add(&g_nb_logged, 1) < 4)
        rt_log("[ps5] net: socket %d made non-blocking: fcntl %s (flags %#x -> %#x), FIONBIO %s, SO_NBIO %s", s,
               r_fcntl < 0 ? strerror(e_fcntl) : "ok", (unsigned)flags, (unsigned)now,
               r_ioctl < 0 ? strerror(e_ioctl) : "ok", r_nbio < 0 ? strerror(e_nbio) : "ok");
    return r_fcntl >= 0 || r_ioctl >= 0 || r_nbio >= 0 ? 0 : -1;
}

/* ---------------------------------------------------------------------------------------------- name lookup */
/* The title's getaddrinfo (tools/link-title.sh binds it here): a numeric address as it is; a name through the
 * console's own resolver (libSceNet, loaded when first needed, which asks the DNS servers set in the PS5's network
 * settings); and if that cannot be used or finds nothing, a DNS query of its own to the router (this network's .1)
 * and then to two public resolvers. IPv4 and one address: all the online code asks for. Names are logged, never
 * addresses. */

int sceKernelLoadStartModule(const char* path, size_t argc, const void* argv, uint32_t flags, void* opt, int* res);
int sceKernelDlsym(int handle, const char* symbol, void** addr);

static pthread_mutex_t g_dns_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_sony;  /* 0 = not tried, 1 = ready, -1 = cannot be used */
static int g_sony_pool = -1;
static int (*p_net_init)(void);
static int (*p_pool_create)(const char*, int, int);
static int (*p_resolver_create)(const char*, int, int);
static int (*p_resolver_destroy)(int);
static int (*p_resolve)(int, const char*, uint32_t*, int, int, int);  /* sceNetResolverStartNtoa */

static void* net_sym(int handle, const char* name) {
    void* f = NULL;
    return sceKernelDlsym(handle, name, &f) == 0 ? f : NULL;
}

static int sony_ready(void) {  /* with g_dns_lock held */
    if (g_sony) return g_sony > 0;
    g_sony = -1;
    static const char* const paths[] = {"/system/common/lib/libSceNet.sprx", "/system_ex/common_ex/lib/libSceNet.sprx",
                                        "libSceNet.sprx"};
    int h = -1;
    for (size_t i = 0; i < sizeof paths / sizeof paths[0] && h < 0; i++) h = sceKernelLoadStartModule(paths[i], 0, NULL, 0, NULL, NULL);
    if (h < 0) {
        rt_log("[ps5] net: the console's resolver (libSceNet) did not load (0x%08x)", (unsigned)h);
        return 0;
    }
    p_net_init = (int (*)(void))net_sym(h, "sceNetInit");
    p_pool_create = (int (*)(const char*, int, int))net_sym(h, "sceNetPoolCreate");
    p_resolver_create = (int (*)(const char*, int, int))net_sym(h, "sceNetResolverCreate");
    p_resolver_destroy = (int (*)(int))net_sym(h, "sceNetResolverDestroy");
    p_resolve = (int (*)(int, const char*, uint32_t*, int, int, int))net_sym(h, "sceNetResolverStartNtoa");
    if (!p_pool_create || !p_resolver_create || !p_resolver_destroy || !p_resolve) {
        rt_log("[ps5] net: libSceNet lacks a resolver function");
        return 0;
    }
    if (p_net_init) p_net_init();  /* already initialized is fine */
    g_sony_pool = p_pool_create("SonicRidersDNS", 32 * 1024, 0);
    if (g_sony_pool < 0) {
        rt_log("[ps5] net: the resolver's memory pool: 0x%08x", (unsigned)g_sony_pool);
        return 0;
    }
    g_sony = 1;
    return 1;
}

static int sony_resolve(const char* host, uint32_t* ip_be, int* error) {
    int ok = 0;
    *error = 0;
    pthread_mutex_lock(&g_dns_lock);
    if (sony_ready()) {
        int rid = p_resolver_create("SonicRidersDNS", g_sony_pool, 0);
        if (rid < 0) *error = rid;
        else {
            uint32_t a = 0;
            int r = p_resolve(rid, host, &a, 0, 0, 0);  /* the system's own timeout and retries */
            if (r >= 0 && a) {
                *ip_be = a;
                ok = 1;
            } else *error = r;
            p_resolver_destroy(rid);
        }
    } else *error = -1;
    pthread_mutex_unlock(&g_dns_lock);
    return ok;
}

static int skip_name(const uint8_t* r, size_t m, size_t* p) {
    while (*p < m) {
        uint8_t l = r[*p];
        if (l == 0) { (*p)++; return 1; }
        if ((l & 0xC0) == 0xC0) { if (*p + 2 > m) return 0; *p += 2; return 1; }
        if (l & 0xC0) return 0;
        *p += 1u + l;
    }
    return 0;
}

static int dns_answer(const uint8_t* r, size_t m, uint16_t id, uint32_t* ip_be) {
    if (m < 12 || (uint16_t)(r[0] << 8 | r[1]) != id || !(r[2] & 0x80) || (r[3] & 0x0F)) return 0;
    unsigned questions = (unsigned)(r[4] << 8 | r[5]), answers = (unsigned)(r[6] << 8 | r[7]);
    size_t p = 12;
    for (unsigned i = 0; i < questions; i++) {
        if (!skip_name(r, m, &p) || p + 4 > m) return 0;
        p += 4;
    }
    for (unsigned i = 0; i < answers; i++) {  /* a CNAME comes first; the first A record is the address */
        if (!skip_name(r, m, &p) || p + 10 > m) return 0;
        unsigned type = (unsigned)(r[p] << 8 | r[p + 1]), cls = (unsigned)(r[p + 2] << 8 | r[p + 3]);
        size_t len = (size_t)(r[p + 8] << 8 | r[p + 9]);
        p += 10;
        if (p + len > m) return 0;
        if (type == 1 && cls == 1 && len == 4) {
            memcpy(ip_be, r + p, 4);
            return 1;
        }
        p += len;
    }
    return 0;
}

/* one A query to server (network order) on port 53, waiting up to ms for the answer */
static int dns_query(uint32_t server_be, const char* host, uint32_t* ip_be, int ms) {
    uint8_t q[300];
    size_t n = 0;
    uint16_t id;
    arc4random_buf(&id, sizeof id);
    q[n++] = (uint8_t)(id >> 8); q[n++] = (uint8_t)id; q[n++] = 0x01; q[n++] = 0x00;  /* recursion desired */
    q[n++] = 0; q[n++] = 1; q[n++] = 0; q[n++] = 0; q[n++] = 0; q[n++] = 0; q[n++] = 0; q[n++] = 0;
    for (const char* at = host; *at;) {
        const char* dot = strchr(at, '.');
        size_t len = dot ? (size_t)(dot - at) : strlen(at);
        if (!len || len > 63 || n + len + 6 > sizeof q) return 0;
        q[n++] = (uint8_t)len;
        memcpy(q + n, at, len);
        n += len;
        at += len;
        if (*at == '.') at++;
    }
    q[n++] = 0; q[n++] = 0; q[n++] = 1; q[n++] = 0; q[n++] = 1;  /* type A, class IN */
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return 0;
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_len = sizeof to;
    to.sin_family = AF_INET;
    to.sin_port = htons(53);
    to.sin_addr.s_addr = server_be;
    int ok = 0;
    if (sendto(s, q, n, MSG_DONTWAIT, (struct sockaddr*)&to, sizeof to) == (ssize_t)n) {
        for (int waited = 0; !ok && waited < ms; waited += 10) {  /* polled: no select needed */
            uint8_t r[1500];
            ssize_t m = recvfrom(s, r, sizeof r, MSG_DONTWAIT, NULL, NULL);
            if (m > 0) ok = dns_answer(r, (size_t)m, id, ip_be);
            else nanosleep(&(struct timespec){0, 10000000}, NULL);
        }
    }
    close(s);
    return ok;
}

static uint32_t router_guess(void) {  /* this network's .1, from the address a socket to the internet would use */
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return 0;
    struct sockaddr_in to, me;
    memset(&to, 0, sizeof to);
    to.sin_len = sizeof to;
    to.sin_family = AF_INET;
    to.sin_port = htons(53);
    to.sin_addr.s_addr = htonl(0x01010101u);
    socklen_t ml = sizeof me;
    uint32_t guess = 0;
    if (!connect(s, (struct sockaddr*)&to, sizeof to) && !getsockname(s, (struct sockaddr*)&me, &ml)) {
        uint32_t ip = ntohl(me.sin_addr.s_addr);
        if (ip) guess = htonl((ip & 0xFFFFFF00u) | 1u);
    }
    close(s);
    return guess;
}

static int resolve_name(const char* host, uint32_t* ip_be) {
    int sony_error;
    if (sony_resolve(host, ip_be, &sony_error)) {
        rt_log("[ps5] net: found %s through the console's resolver", host);
        return 1;
    }
    struct { uint32_t ip; const char* name; } servers[3] = {
        {router_guess(), "the router"}, {htonl(0x01010101u), "1.1.1.1"}, {htonl(0x08080808u), "8.8.8.8"}};
    for (int i = 0; i < 3; i++) {
        if (servers[i].ip && dns_query(servers[i].ip, host, ip_be, 1500)) {
            rt_log("[ps5] net: found %s through a DNS query to %s (the console's resolver: 0x%08x)", host,
                   servers[i].name, (unsigned)sony_error);
            return 1;
        }
    }
    rt_log("[ps5] net: could not find %s: the console's resolver 0x%08x, no DNS answer from the router, 1.1.1.1 or "
           "8.8.8.8: is the PS5 connected to the internet?", host, (unsigned)sony_error);
    return 0;
}

int ps5net_getaddrinfo(const char* node, const char* service, const struct addrinfo* hints, struct addrinfo** res) {
    if (!res) return EAI_FAIL;
    *res = NULL;
    if (!node && !service) return EAI_NONAME;
    int family = hints ? hints->ai_family : AF_UNSPEC;
    if (family != AF_UNSPEC && family != AF_INET) return EAI_FAMILY;
    unsigned long port = 0;
    if (service && *service) {
        char* end;
        port = strtoul(service, &end, 10);
        if (*end || port > 65535) return EAI_SERVICE;
    }
    uint32_t ip_be = 0;
    if (!node) ip_be = htonl(hints && (hints->ai_flags & AI_PASSIVE) ? INADDR_ANY : INADDR_LOOPBACK);
    else if (inet_pton(AF_INET, node, &ip_be) != 1) {
        if (hints && (hints->ai_flags & AI_NUMERICHOST)) return EAI_NONAME;
        if (!resolve_name(node, &ip_be)) return EAI_NONAME;
    }
    struct { struct addrinfo ai; struct sockaddr_in in; }* b = calloc(1, sizeof *b);
    if (!b) return EAI_MEMORY;
    b->in.sin_len = sizeof b->in;
    b->in.sin_family = AF_INET;
    b->in.sin_port = htons((uint16_t)port);
    b->in.sin_addr.s_addr = ip_be;
    b->ai.ai_family = AF_INET;
    b->ai.ai_socktype = hints ? hints->ai_socktype : 0;
    b->ai.ai_protocol = hints ? hints->ai_protocol : 0;
    b->ai.ai_addrlen = sizeof b->in;
    b->ai.ai_addr = (struct sockaddr*)&b->in;
    *res = &b->ai;
    return 0;
}

void ps5net_freeaddrinfo(struct addrinfo* ai) {
    free(ai);  /* the addrinfo and its address are one block */
}
