/* Portable counterpart of the Windows launcher's SRLB v1 lobby. No game code runs here.
 * The render thread polls nonblocking sockets, with bounded work per frame. */
#include "lan_lobby.h"
#include "net_compat.h"
#include "runtime.h"
#include "inet.h"
#include "relay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET Sock;
#define BAD INVALID_SOCKET
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>  /* sockaddr_in: FreeBSD's arpa/inet.h (the PS5's) does not bring it */
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int Sock;
#define BAD (-1)
#define closesocket close
#endif
#include "lan_address.h"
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
enum { ANNOUNCE=1, JOIN, LIST, REFUSE, PING, LEAVE, START, FIND, PUNCH, PONG, WAIT, CODEFIND, CODEHERE, LANSEAT }; /* 9-11: internet mode only; 12-13: discovery port, internet rooms */
static LanLobby v;
static Sock discovery=BAD, session=BAD;
typedef struct {
    struct sockaddr_in addr;
    uint64_t heard;
    int rtt_us[16], rtt_n, rtt_i, median, jitter, best, answers; /* best: the quickest answer so far, 0 = none; answers: all of them */
} LobbyPeer;
static struct sockaddr_in host;
static int room_limit;
int lan_room_limit(void) {
    if (!room_limit) {
        const char* e = getenv("SR_ROOM_SEATS");
        int n = e ? atoi(e) : LAN_ROOM_DEFAULT;
        room_limit = n >= 2 && n <= LAN_MAX_PLAYERS ? n : LAN_ROOM_DEFAULT;
    }
    return room_limit;
}
void lan_set_room_limit(int n) {
    if (v.state == LAN_IDLE && n >= 2 && n <= LAN_MAX_PLAYERS) room_limit = n;
}
static LobbyPeer peers[LAN_MAX_PLAYERS];  /* guests are at 1..players-1 on host, host stats at 0 on guest */
static Sock game_socket=BAD;
static uint64_t tick, heard, joining, starting, search;
static char my_name[LAN_NAME];
static int networking;
static uint32_t subnet_broadcast; /* host order; 0 = unknown */
static _Atomic uint32_t found_ip; /* written once by the lookup thread */
static _Atomic int lookup_started;
int lan_network_init(void) {
    if (networking) return 1;
#ifdef _WIN32
    WSADATA wd;
    if (WSAStartup(MAKEWORD(2,2), &wd)) return 0;
#endif
#ifdef __SWITCH__
    if (R_FAILED(socketInitializeDefault())) return 0;
#endif
    networking=1;
    return 1;
}
void lan_clean_name(char out[LAN_NAME], const char* name) {
    int n=0;
    for (const unsigned char* p=(const unsigned char*)name; *p && n<LAN_NAME-1; p++)
        if (*p>=32 && *p<127) out[n++]=(char)*p;
    while (n && out[n-1]==' ') n--;
    out[n]=0;
}
static struct sockaddr_in address(uint32_t ip, int port) {
    struct sockaddr_in a;
    memset(&a,0,sizeof a); a.sin_family=AF_INET; a.sin_addr.s_addr=htonl(ip); a.sin_port=htons((uint16_t)port);
    return a;
}
static Sock udp(int port, int reuse) {
    Sock s=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if (s==BAD) return s;
    int on=1;
    if (reuse) setsockopt(s,SOL_SOCKET,SO_REUSEADDR,(const char*)&on,sizeof on);
    setsockopt(s,SOL_SOCKET,SO_BROADCAST,(const char*)&on,sizeof on);
#ifdef _WIN32
    u_long nb=1; ioctlsocket(s,FIONBIO,&nb);
    BOOL off=FALSE; DWORD got;
    WSAIoctl(s,(DWORD)_WSAIOW(IOC_VENDOR,12),&off,sizeof off,NULL,0,&got,NULL,NULL);
#elif defined(SR_PS5)
    ps5_socket_nonblocking(s);
#else
    fcntl(s,F_SETFL,fcntl(s,F_GETFL,0)|O_NONBLOCK);
#endif
    struct sockaddr_in a=address(INADDR_ANY,port);
    if (bind(s,(struct sockaddr*)&a,sizeof a)) { closesocket(s); return BAD; }
    return s;
}
/* This device's IPv4 address: a connected UDP socket sends nothing; getsockname gives the chosen interface.
 * Consoles may not send 255.255.255.255 at all, so rooms also go to the /24 network's own broadcast address. */
/* Runs on its own thread: a socket call that hangs on some console network layers must never freeze the lobby. */
static int find_local_address(void* unused) {
    (void)unused;
    uint32_t local_ip=0;
    Sock s=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if (s==BAD) return 0;
    struct sockaddr_in to=address(0xC0A80001u,9), me; socklen_t ml=sizeof me; /* any private address works */
    if (!connect(s,(struct sockaddr*)&to,sizeof to) && !getsockname(s,(struct sockaddr*)&me,&ml))
        local_ip=ntohl(me.sin_addr.s_addr);
    closesocket(s);
#if defined(__SWITCH__) && !defined(__SWITCH2__)
    if (!local_ip) local_ip=ntohl((uint32_t)gethostid());
#endif
    if (local_ip && (local_ip>>24)!=127) atomic_store(&found_ip,local_ip);
    return 0;
}
static void use_local_address(void) { /* poll thread: adopt the lookup's result once */
    uint32_t ip=atomic_load(&found_ip);
    if (!ip || v.my_ip[0]) return;
#ifndef __SWITCH2__
    subnet_broadcast=ip|0xFFu; /* Switch 2: sending to it blocks for ~200 ms per packet on hardware */
#endif
    struct in_addr a; a.s_addr=htonl(ip); inet_ntop(AF_INET,&a,v.my_ip,sizeof v.my_ip);
    rt_log("[lobby] this device: %s%s",v.my_ip,subnet_broadcast?", rooms also sent to x.x.x.255":"");
}
static void send_everywhere(Sock s,const void* data,int n,int port) {
    uint32_t to[3]={INADDR_BROADCAST,subnet_broadcast,INADDR_LOOPBACK};
    for (int i=0;i<3;i++) if (to[i]) {
        struct sockaddr_in a=address(to[i],port);
        if (s!=BAD) sendto(s,(const char*)data,n,0,(const struct sockaddr*)&a,sizeof a);
    }
}
typedef struct { unsigned char b[256]; int n; } Packet;
static Packet packet(int type) { Packet p={{'S','R','L','B',1,0},6}; p.b[5]=(unsigned char)type; return p; }
static void string(Packet* p,const char* s) {
    size_t n=strlen(s); if (n>63) n=63;
    p->b[p->n++]=(unsigned char)n; memcpy(p->b+p->n,s,n); p->n+=(int)n;
}
static void compat(Packet* p) {
    for (int i=0;i<8;i++) p->b[p->n++]=(unsigned char)((uint64_t)lan_session_compat()>>(i*8));
}
static void send_packet(Packet p,Sock s,const struct sockaddr_in* a) {
    if (s!=BAD) sendto(s,(const char*)p.b,p.n,0,(const struct sockaddr*)a,sizeof *a);
}
static int read_string(const unsigned char* b,int n,int* pos,char* out,int cap) {
    if (*pos>=n) return 0;
    int len=b[(*pos)++]; if (*pos+len>n) return 0;
    int k=len<cap-1?len:cap-1; memcpy(out,b+*pos,(size_t)k); out[k]=0; *pos+=len;
    for (int i=0;i<k;i++) if ((unsigned char)out[i]<32 || (unsigned char)out[i]>126) out[i]='?';
    return 1;
}
static int same(const struct sockaddr_in* a,const struct sockaddr_in* b) {
    return a->sin_addr.s_addr==b->sin_addr.s_addr && a->sin_port==b->sin_port;
}
static int peer_slot(const struct sockaddr_in* addr) {
    for (int p=1; p<v.players; p++)
        if (same(&peers[p].addr,addr)) return p;
    return 0;
}
static void add_peer(const struct sockaddr_in* addr,const char* name,uint64_t now) {
    int p=v.players++;
    peers[p]=(LobbyPeer){.addr=*addr,.heard=now};
    snprintf(v.names[p],LAN_NAME,"%s",name);
}
static void remove_peer(int p) {
    for (int i=p; i+1<v.players; i++) {
        peers[i]=peers[i+1];
        memcpy(v.names[i],v.names[i+1],LAN_NAME);
    }
    v.players--;
}
/* ---- internet mode: the same states, but packets go through inet.c's one socket (inet_send / inet_recv) ---- */
static int inet_mode, handed;
static uint64_t sid;                       /* random session id from the host, in every internet packet after JOIN */
static struct sockaddr_in pend, punch_to;  /* host: the player waiting for approval; the friend's own code */
static uint64_t pend_heard, punch_since, punch_last, join_window, ping_last, first_contact;
static int join_count;
static struct { struct sockaddr_in addr; uint64_t until; } refused[20];
static uint32_t code_ip; /* joiner: the host's address from the code (its port may be rewritten by a router) */
static uint32_t code_pub_ip; static int code_pub_port; /* joiner: the code as typed, for the home-network probe */
static uint64_t probe_last; /* joiner: last CODEFIND (same-house joiners: most routers do not loop back) */
static uint64_t rnd(void) {
    static uint64_t x;
    if (!x) x=platform_now_ns()^((uint64_t)(uintptr_t)&x<<21)^0xD1B54A32D192ED03ull;
    x^=x<<13; x^=x>>7; x^=x<<17; return x;
}
static void ssend(Packet p,const struct sockaddr_in* a) {
    if (inet_mode) inet_send(p.b,p.n,a); else send_packet(p,session,a);
}
static void put_sid(Packet* p) { for (int i=0;i<8;i++) p->b[p->n++]=(unsigned char)(sid>>(8*i)); }
static int sid_ok(const unsigned char* b,int n) { /* bytes 6..13 */
    if (n<14) return 0;
    uint64_t s=0; for (int i=0;i<8;i++) s|=(uint64_t)b[6+i]<<(8*i);
    return s==sid;
}

static int relay_mode, relay_seated; /* through the online server (relay.c); seated = the room is set up here */
static void close_session(void) {
    if (relay_mode && !handed) relay_end();
    relay_mode=relay_seated=0;
    if (inet_mode) { if (!handed) inet_close(); }
    else if (session!=BAD) closesocket(session);
    session=BAD;
}
static void fail(const char* error) {
    close_session(); v.state=LAN_IDLE; v.players=0; v.ready=0; v.waiting=v.pending=v.punching=0;
    snprintf(v.error,sizeof v.error,"%s",error);
    rt_log("[lobby] stopped: %.120s",error);
}
static void list(void) {
    Packet p=packet(LIST); p.b[p.n++]=(unsigned char)v.players;
    for (int i=0;i<v.players;i++) string(&p,v.names[i]);
    if (inet_mode) put_sid(&p);
    for (int i=1; i<v.players; i++) ssend(p,&peers[i].addr);
}
static void announce(const struct sockaddr_in* to) {
    if (inet_mode) return; /* internet rooms are never broadcast */
    Packet p=packet(ANNOUNCE); compat(&p);
    p.b[p.n++]=(unsigned char)v.players; p.b[p.n++]=lan_room_limit(); p.b[p.n++]=(unsigned char)(v.state==LAN_HOSTING && v.players<lan_room_limit());
    string(&p,my_name);
    if (to) send_packet(p,session,to); else send_everywhere(session,p.b,p.n,7779);
}
/* Boot clients begin at the title, native clients at Mode Select. Never
 * match these two different starting points in discovery or via relay. */
static int native_session;
void lan_native_session(int native) { native_session = native; }
uint64_t lan_session_compat(void) {
    return (uint64_t)NET_COMPAT | ((uint64_t)native_session << 32);
}
int lan_lobby_open(void) {
    handed = inet_mode = 0;
    memset(&v,0,sizeof v); tick=heard=joining=starting=search=0;
    if (!lan_network_init()) { fail("Could not start networking. Connect both devices to the same home network."); return 0; }
    subnet_broadcast=0;
#ifndef __SWITCH2__
    if (!atomic_exchange(&lookup_started,1)) rt_thread_start(find_local_address,NULL);
#endif
    discovery=udp(7779,1);
    if (discovery==BAD) { fail("Could not search for races (UDP 7779). Close another online lobby and try again."); return 0; }
    return 1;
}
static void inet_reset(void) {
    inet_mode=1; handed=0; sid=0; join_count=0; join_window=ping_last=first_contact=0;
    memset(peers,0,sizeof peers);
    v.inet=1; v.inet_ready=0; v.my_code[0]=v.note[0]=0; v.waiting=v.pending=v.punching=0;
    v.rtt_ms=v.jitter_ms=v.samples=0; v.delay_auto=v.delay=6; v.delay_manual=0;
}
/* ---- Local Network Play, a typed address: a number address or a name, with an optional :port (7778 when left out).
 * Names let a player use a dynamic-DNS name or a tunnel service, which gives a name and a port of its own. The
 * whole room and its race use the one session socket, so one forwarded UDP port is enough. The name is looked up
 * on a helper thread (it can take seconds); lan_lobby_poll picks the answer up. */
typedef struct { _Atomic int refs, done; uint32_t ip; char name[LAN_ADDRESS]; } Lookup;  /* ip: network order, 0 = not found */
static Lookup* lookup;
static void lookup_unref(Lookup* l) { if (atomic_fetch_sub(&l->refs,1)==1) free(l); }
static int lookup_thread(void* p) {
    Lookup* l=p;
    struct addrinfo hints, *res=NULL;
    memset(&hints,0,sizeof hints); hints.ai_family=AF_INET; hints.ai_socktype=SOCK_DGRAM;
    if (!getaddrinfo(l->name,NULL,&hints,&res) && res) {
        l->ip=((struct sockaddr_in*)res->ai_addr)->sin_addr.s_addr;
        freeaddrinfo(res);
    }
    atomic_store(&l->done,1);
    lookup_unref(l);
    return 0;
}
static void lookup_drop(void) { if (lookup) { lookup_unref(lookup); lookup=NULL; } }
void lan_lobby_host(const char* name) {
    if (v.state!=LAN_IDLE) return;
    lan_clean_name(my_name,name); if (!my_name[0]) return;
    inet_mode=0; v.inet=0;
    session=udp(7778,0);
    if (session==BAD) { fail("Could not host a race (UDP 7778). Close another hosted lobby and try again."); return; }
    v.error[0]=0; v.state=LAN_HOSTING; rt_log("[lobby] hosting as \"%s\" at %s",my_name,v.my_ip[0]?v.my_ip:"(address unknown)"); v.me=0; v.players=1; tick=0;
    snprintf(v.names[0],LAN_NAME,"%s",my_name);
}
void lan_lobby_join(const char* ip,const char* name) {
    if (v.state!=LAN_IDLE) return;
    lan_clean_name(my_name,name); if (!my_name[0]) return;
    inet_mode=0; v.inet=0;
    char target[LAN_ADDRESS]; int port; uint32_t number=0;
    int kind=lan_parse_address(ip,target,&port,&number);
    if (!kind) { fail("That address is not valid. It looks like 10.0.0.114, or a name like play.example.com:7778."); return; }
    host=address(0,port); host.sin_addr.s_addr=number;
    lookup_drop();
    if (kind==2) {
        lookup=calloc(1,sizeof *lookup);
        if (!lookup) { fail("Out of memory."); return; }
        lookup->refs=2; snprintf(lookup->name,sizeof lookup->name,"%s",target);
        rt_thread_start(lookup_thread,lookup);
    }
    rt_log("[lobby] joining %s, port %d",kind==2?"a named address (looking it up)":target,port);
    session=udp(0,0); if (session==BAD) { fail("Could not join. Please report it with sonicriders.log from both machines."); return; }
    snprintf(v.host_ip,sizeof v.host_ip,"%s",ip); v.error[0]=0;
    v.state=LAN_JOINING; v.me=1; joining=platform_now_ns(); tick=0;
}
static int inet_start(void) {
    inet_reset();
    if (!inet_open()) { inet_mode=0; v.inet=0; fail("Could not open the game's internet port (UDP 7777 and 7787 are busy). Close other copies of the game."); return 0; }
    return 1;
}
void lan_lobby_host_inet(const char* name) {
    if (v.state!=LAN_IDLE) return;
    lan_clean_name(my_name,name); if (!my_name[0]) return;
    if (!inet_start()) return;
    v.error[0]=0; v.state=LAN_HOSTING; v.me=0; v.players=1; tick=0;
    snprintf(v.names[0],LAN_NAME,"%s",my_name);
    rt_log("[lobby] hosting an internet race as \"%s\"",my_name);
}
void lan_lobby_join_inet(const char* code,const char* name) {
    if (v.state!=LAN_IDLE) return;
    lan_clean_name(my_name,name); if (!my_name[0]) return;
    uint32_t ip; int port;
    const char* bad=inet_code_decode(code,&ip,&port);
    if (bad) { snprintf(v.error,sizeof v.error,"%s",bad); return; }
    if (!inet_start()) return;
    host=address(ip,port); code_ip=ip; code_pub_ip=ip; code_pub_port=port; probe_last=0;
    inet_ntop(AF_INET,&host.sin_addr,v.host_ip,sizeof v.host_ip);
    v.error[0]=0; v.state=LAN_JOINING; v.me=1; joining=platform_now_ns(); tick=0;
    char masked[20]; inet_mask(ip,masked,sizeof masked);
    rt_log("[lobby] joining an internet race by code (%s, port %d)",masked,port);
}
void lan_lobby_add_code(const char* code) {
    if (!inet_mode || v.state!=LAN_HOSTING) return;
    uint32_t ip; int port;
    const char* bad=inet_code_decode(code,&ip,&port);
    if (bad) { snprintf(v.error,sizeof v.error,"%s",bad); return; }
    punch_to=address(ip,port); punch_since=platform_now_ns(); punch_last=0; v.punching=1; v.error[0]=0;
    rt_log("[lobby] host punching toward the friend's code (port %d)",port);
}
void lan_lobby_answer(int accept) {
    if (!inet_mode || !v.pending || v.state!=LAN_HOSTING) return;
    v.pending=0;
    if (accept && v.players<lan_room_limit()) {
        if (!sid) sid=rnd();
        add_peer(&pend,v.pending_name,platform_now_ns());
        if (same(&pend,&punch_to)) v.punching=0;
        char ip[48]; inet_mask(ntohl(pend.sin_addr.s_addr),ip,sizeof ip);
        rt_log("[lobby] host accepted %s from %s:%u",v.pending_name,ip,ntohs(pend.sin_port));
        list();
    } else {
        Packet p=packet(REFUSE); string(&p,"The host said no."); for (int i=0;i<3;i++) ssend(p,&pend);
        int k=0; for (int i=1;i<20;i++) if (refused[i].until<refused[k].until) k=i;
        refused[k].addr=pend; refused[k].until=platform_now_ns()+60000000000ull;
        rt_log("[lobby] host refused %s",v.pending_name);
    }
}
void lan_lobby_set_delay(int frames) { v.delay_manual=frames<0?0:frames>LAN_DELAY_MAX?LAN_DELAY_MAX:frames; v.delay=v.delay_manual?v.delay_manual:v.delay_auto; }
const char* lan_lobby_local_name(void) { return my_name; }

enum { LOCAL_DELAY = 4, LOCAL_FAR_US = 70000, LOCAL_SURE = 30 };
static int local_delay(void);
void lan_lobby_handoff(void) {
    if (handed) return;
    if (inet_mode) inet_handoff();
    else { game_socket=session; session=BAD; }
    handed=1;
}
int lan_lobby_take_game(long long* sock,void* peer_addrs,int* delay) {
    if (!handed) return 0;
    struct sockaddr_in* out=peer_addrs;
    if (inet_mode) {
        if (!inet_take(sock)) return 0;
    } else {
        if (game_socket==BAD) return 0;
        *sock=(long long)game_socket; game_socket=BAD;
    }
    if (v.me==0) for (int p=1; p<v.players; p++) out[p]=peers[p].addr;
    else out[0]=host;
    *delay=inet_mode?v.delay:v.me==0?local_delay():LOCAL_DELAY; /* a guest gets the host's in WELCOME */
    return v.players;
}
void lan_lobby_leave(void) {
    Packet p=packet(LEAVE); if (inet_mode) put_sid(&p);
    for (int i=0;i<3;i++) {
        if (v.state==LAN_HOSTING) {
            for (int j=1; j<v.players; j++) ssend(p,&peers[j].addr);
        }
        else if (v.state==LAN_JOINING || v.state==LAN_JOINED) ssend(p,&host);
    }
    close_session(); v.state=LAN_IDLE; v.players=v.ready=0; v.error[0]=0; v.waiting=v.pending=v.punching=0;
    if (inet_mode) { inet_mode=0; v.inet=0; }
}
void lan_lobby_close(void) { close_session(); if (discovery!=BAD) closesocket(discovery); discovery=BAD; }
/* Local Network Play's input delay. On a home network it stays at the 4 frames these rooms always had. A guest that is
 * really far away (a VPN, a tunnel, a named server) cannot get its presses to the host and back in that time, so only
 * then the delay follows the ping, by the online rooms' rule, never under 4. The quickest answer decides: one under
 * 70 ms (as measured: up to two screen frames more than the network) proves the guest is near, and a device that is busy loading or on wobbly Wi-Fi only makes others slower
 * (a phone and a PC in one house: 5 ms apart, median 67 ms just after joining, 2026-12-23). A guest counts as far
 * after LOCAL_SURE slow answers. Guests older than this do not answer the pings: 4 frames, as before. */
static int local_delay(void) {
    int d=LOCAL_DELAY;
    for (int i=1;i<v.players;i++) {
        const LobbyPeer* p=&peers[i];
        if (p->answers<LOCAL_SURE || p->best<=LOCAL_FAR_US) continue;
        int need=(p->median+4*p->jitter+16666)/16667+1;
        if (need>d) d=need;
    }
    return d>LAN_DELAY_MAX?LAN_DELAY_MAX:d;
}
static int local_unmeasured(void) { /* a guest that may be far, not sure yet */
    for (int i=1;i<v.players;i++) if (peers[i].answers<LOCAL_SURE && (!peers[i].best || peers[i].best>LOCAL_FAR_US)) return 1;
    return 0;
}
/* Start waits (4 s at most) until every guest has answered 3 pings: a room started at once used the 6-frame
 * default, and at 600 ms ping nearly all of the guest's presses were replaced (test 2026-12-19). */
static uint64_t start_asked;
static void start_now(void) {
    start_asked=0;
    v.state=LAN_STARTING; starting=platform_now_ns(); tick=0;
    if (relay_mode) relay_race(1);
    if (!inet_mode) {
        for (int i=1;i<v.players;i++) rt_log("[lobby] player %d: quickest answer %d ms, median %d ms (%d answers)",i+1,(peers[i].best+500)/1000,(peers[i].median+500)/1000,peers[i].answers);
        rt_log("[lobby] starting: input delay %d frames (local network)",local_delay());
    }
    if (inet_mode) rt_log("[lobby] starting: ping %d ms, jitter %d ms (%d samples), input delay %d frames%s",
                          v.rtt_ms,v.jitter_ms,v.samples,v.delay,v.delay_manual?" (chosen by hand)":" (automatic)");
}
void lan_lobby_start(void) {
    if (v.state!=LAN_HOSTING || v.players<2) return;
    if (!inet_mode && local_unmeasured()) { if (!start_asked) start_asked=platform_now_ns(); return; }
    if (inet_mode && !v.delay_manual && v.samples<3) {
        if (!start_asked) { start_asked=platform_now_ns(); rt_log("[lobby] Start: measuring the ping first (%d samples)",v.samples); }
        return;
    }
    start_now();
}
static void update_delay(void) {
    int longest=0, second=0, rtt=0, jitter=0;
    v.samples=v.me==0 && v.players<2?0:16;
    for (int i=v.me==0; i<(v.me==0?v.players:1); i++) {
        const LobbyPeer* p=&peers[i];
        int leg=p->median/2+2*p->jitter;
        if (leg>longest) { second=longest; longest=leg; } else if (leg>second) second=leg;
        if (p->median>rtt) rtt=p->median;
        if (p->jitter>jitter) jitter=p->jitter;
        if (p->rtt_n<v.samples) v.samples=p->rtt_n;
    }
    v.rtt_ms=(rtt+500)/1000; v.jitter_ms=(jitter+500)/1000;
    /* PROTO 8 (v0.15.0, netplay.c confirm_inputs): the host decides every frame and fills in an input that is not
     * there yet, and a guest plays a frame only once the host's decision is back. So a guest runs one leg behind the
     * host, and its own input must make the whole round trip (guest -> host, decision -> guest) inside the delay, or
     * the host replaces it with the previous one: at the old one-leg rule a 2-player room at 184 ms ping had ~600 of
     * 600 guest frames filled in (test 2026-12-19). Another guest's input crosses two legs (guest -> host -> guest),
     * which is never more than twice the slowest one. */
    (void)second;
    int need=2*longest;
    int d=(need+16666)/16667+1;
    v.delay_auto=d<2?2:d>LAN_DELAY_MAX?LAN_DELAY_MAX:d;
    if (v.state!=LAN_STARTING) v.delay=v.delay_manual?v.delay_manual:v.delay_auto; /* fixed once Start is pressed */
}
static void rtt_add(int slot,int us) {
    LobbyPeer* p=&peers[slot];
    if (!p->best || us<p->best) p->best=us>0?us:1;
    p->answers++;
    p->rtt_us[p->rtt_i]=us; p->rtt_i=(p->rtt_i+1)%16; if (p->rtt_n<16) p->rtt_n++;
    int s[16]; memcpy(s,p->rtt_us,sizeof s);
    for (int i=1;i<p->rtt_n;i++) for (int j=i;j>0 && s[j]<s[j-1];j--) { int t=s[j]; s[j]=s[j-1]; s[j-1]=t; }
    p->median=s[p->rtt_n/2];
    long dev=0;
    for (int i=0;i<p->rtt_n;i++) dev+=labs((long)p->rtt_us[i]-p->median);
    p->jitter=(int)(dev/p->rtt_n);
    update_delay();
}

static int read_members(const unsigned char* b,int n) {
    int count=b[6], pos=7;
    if (count<2 || count>LAN_MAX_PLAYERS) return 0;
    char names[LAN_MAX_PLAYERS][LAN_NAME]={{0}};
    for (int i=0; i<count; i++)
        if (!read_string(b,n,&pos,names[i],LAN_NAME)) return 0;
    if (inet_mode) {
        if (pos+8!=n) return 0;
        uint64_t s=0;
        for (int i=0; i<8; i++) s|=(uint64_t)b[pos+i]<<(8*i);
        if (!s || (sid && s!=sid)) return 0;
        sid=s;
    } else if (pos!=n) return 0;
    memcpy(v.names,names,sizeof names);
    v.players=count;
    v.state=LAN_JOINED;
    v.waiting=0;
    return 1;
}

static void expire_peers(uint64_t now) {
    for (int p=1; p<v.players;) {
        if (peers[p].heard>=now || now-peers[p].heard<=6000000000ull) { p++; continue; } /* heard may be newer than now */
        rt_log("[lobby] lost %s",v.names[p]);
        remove_peer(p);
        if (inet_mode) update_delay();
    }
}

static void send_start(void) {
    Packet p=packet(START);
    if (inet_mode) { put_sid(&p); p.b[p.n++]=(unsigned char)v.delay; }
    for (int i=1; i<v.players; i++) ssend(p,&peers[i].addr);
}
static int refused_peer(const struct sockaddr_in* addr,uint64_t now) {
    for (int i=0;i<20;i++) if (refused[i].until>now && same(&refused[i].addr,addr)) return 1;
    return 0;
}
static void inet_packet(const unsigned char* b,int n,const struct sockaddr_in* from,uint64_t now) {
    int t=b[5], pos=6;
    int slot=v.me==0?peer_slot(from):0;
    if (!first_contact) first_contact=now;
    if ((t==PING || t==PONG) && n==22 && sid && sid_ok(b,n)) { /* timestamped keepalives (both directions) */
        if (v.me==0 ? !slot : !same(&host,from)) return;
        if (v.me==0) peers[slot].heard=now;
        else heard=now;
        if (t==PING) { Packet p=packet(PONG); memcpy(p.b+6,b+6,16); p.n=22; ssend(p,from); }
        else { uint64_t sent=0; for (int i=0;i<8;i++) sent|=(uint64_t)b[14+i]<<(8*i);
               if (sent<=now && now-sent<5000000000ull) rtt_add(slot,(int)((now-sent)/1000)); }
        return;
    }
    if (v.state==LAN_HOSTING || (v.state==LAN_STARTING && v.me==0)) {
        if (t==JOIN && n>=15 && v.state==LAN_HOSTING) {
            if (now-join_window>1000000000ull) { join_window=now; join_count=0; }
            if (++join_count>32) return;
            uint64_t c=0; for (int i=0;i<8;i++) c|=(uint64_t)b[6+i]<<(8*i);
            char name[LAN_NAME]; pos=14; if (!read_string(b,n,&pos,name,sizeof name) || !name[0]) return;
            const char* no=NULL;
            if (c!=lan_session_compat()) no="Different online version. Install the same Online Beta on both devices.";
            else if (refused_peer(from,now)) no="The host said no.";
            else if (slot) { peers[slot].heard=now; list(); return; }
            else if (v.players>=lan_room_limit()) no="This race is full.";
            if (no) { Packet p=packet(REFUSE); string(&p,no); ssend(p,from); return; }
            if (v.pending && !same(&pend,from)) { ssend(packet(WAIT),from); return; }
            if (!v.pending) {
                char ip[48]; inet_mask(ntohl(from->sin_addr.s_addr),ip,sizeof ip);
                rt_log("[lobby] %s asks to join from %s:%u",name,ip,ntohs(from->sin_port));
                pend=*from; v.pending=1; snprintf(v.pending_name,LAN_NAME,"%s",name);
            }
            pend_heard=now;
            ssend(packet(WAIT),from);
            if (relay_mode) lan_lobby_answer(1); /* the server already checked the version and the room's seats */
        } else if (v.state==LAN_HOSTING && slot && t==LEAVE && sid_ok(b,n)) {
            rt_log("[lobby] %s left",v.names[slot]); remove_peer(slot); update_delay(); list();
        }
        return;
    }
    if (v.state!=LAN_JOINING && v.state!=LAN_JOINED) return;
    /* joiner: before the host answers, accept its address with any port (a router may rewrite it); after, exactly */
    int from_host=v.state==LAN_JOINED||sid ? same(&host,from) : from->sin_addr.s_addr==htonl(code_ip);
    if (!from_host) return;
    if (!sid && !same(&host,from)) {
        rt_log("[lobby] the host answers from port %u (code said %u)",ntohs(from->sin_port),ntohs(host.sin_port));
        host=*from;
    }
    heard=now;
    if (t==PUNCH && !sid) { tick=0; } /* the host opened its side: send JOIN right away */
    else if (t==WAIT && !v.waiting) { v.waiting=1; rt_log("[lobby] reached the host; waiting to be let in"); }
    else if (t==LIST && n>=7) {
        int first=v.state==LAN_JOINING;
        if (read_members(b,n) && first) rt_log("[lobby] the host let us in");
    } else if (t==REFUSE) {
        char reason[160]; if (read_string(b,n,&pos,reason,sizeof reason)) fail(reason);
    } else if (t==LEAVE && sid_ok(b,n)) fail("The host closed the race.");
    else if (t==START && v.state==LAN_JOINED && n==15 && sid_ok(b,n)) {
        v.delay=b[14]; v.state=LAN_STARTING; v.ready=1;
        rt_log("[lobby] host started: ping %d ms, input delay %d frames",v.rtt_ms,v.delay);
    }
}
static void inet_timers(uint64_t now) {
    const InetInfo* in=inet_info();
    if (!relay_mode && in->ready && v.inet_ready && strcmp(v.my_code,in->code)) { /* the network moved our port: a new code */
        snprintf(v.my_code,sizeof v.my_code,"%s",in->code);
        snprintf(v.note,sizeof v.note,"Your code changed because your network moved the game's port. Send the new code.");
    }
    if (!relay_mode && in->ready && !v.inet_ready) {
        v.inet_ready=1; snprintf(v.my_code,sizeof v.my_code,"%s",in->code); snprintf(v.note,sizeof v.note,"%s",in->note);
        if (!in->code[0] && v.state==LAN_HOSTING) fail(in->note);
    }
    if (v.state==LAN_HOSTING) {
        if (v.pending && now-pend_heard>6000000000ull) { v.pending=0; rt_log("[lobby] the waiting player stopped asking"); }
        expire_peers(now);
        if (now-tick>1000000000ull) { tick=now; list(); }
        if (v.punching && v.players<lan_room_limit()) { /* both send at once: 10 a second for 3 s, then 4 a second, up to 60 s */
            uint64_t age=now-punch_since, gap=age<3000000000ull?100000000ull:250000000ull;
            if (age>60000000000ull) { v.punching=0; snprintf(v.error,sizeof v.error,"Could not reach your friend's code. Check it, and ask them to try joining again."); }
            else if (now-punch_last>gap) { punch_last=now; Packet p=packet(PUNCH); compat(&p); ssend(p,&punch_to); }
        }
    } else if (v.state==LAN_JOINING) {
        uint64_t age=now-joining, gap=age<3000000000ull?100000000ull:500000000ull;
        if (now-tick>gap) { tick=now; Packet p=packet(JOIN); compat(&p); string(&p,my_name); ssend(p,&host); }
        if (v.waiting && now-heard>6000000000ull) fail("Lost the host while waiting. Ask them to host again.");
        else if (!v.waiting && age>90000000000ull) /* long enough for the host to add this player's code */
            fail("Could not reach your friend. Try: your friend hosts and you join, or the other way round; both add each other's codes; "
                 "or turn on UPnP on the router. Some mobile and work networks cannot connect directly without a relay server, which this beta doesn't have.");
    } else if (v.state==LAN_JOINED && now-heard>6000000000ull) fail("Lost the host. Please report it with sonicriders.log from both machines.");
    if (v.state==LAN_STARTING && v.me==0) {
        if (now-tick>200000000ull) { tick=now; list(); send_start(); }
        if (now-starting>1500000000ull) v.ready=1;
    }
    int connected=(v.state==LAN_HOSTING && v.players>=2) || v.state==LAN_JOINED || (v.state==LAN_STARTING && !v.ready);
    if (connected && sid && now-ping_last>250000000ull) {
        ping_last=now; Packet p=packet(PING); put_sid(&p);
        for (int i=0;i<8;i++) p.b[p.n++]=(unsigned char)(now>>(8*i));
        if (v.me==0) {
            for (int i=1; i<v.players; i++) ssend(p,&peers[i].addr);
        } else ssend(p,&host);
    }
}

/* ---- through the online server (relay.c): the same lobby, every packet carried by the server */
int lan_lobby_relay_open(const char* name) {
    if (v.state!=LAN_IDLE || relay_mode) return relay_mode;
    const char* srv=relay_default_server();
    if (!srv[0]) { snprintf(v.error,sizeof v.error,"No online server is set up in this version yet."); return 0; }
    lan_clean_name(my_name,name); if (!my_name[0]) return 0;
    inet_reset();
    if (!inet_open_plain()) { inet_mode=0; v.inet=0; fail("Could not open a network socket. Close other copies of the game."); return 0; }
    relay_mode=1; relay_seated=0; v.inet_ready=1; v.error[0]=0; v.my_code[0]=0; v.note[0]=0;
    relay_begin(srv,my_name);
    return 1;
}
int lan_lobby_relay(void) { return relay_mode; }
void lan_lobby_relay_create(int is_public) { if (relay_mode && v.state==LAN_IDLE) relay_create(is_public,lan_room_limit()); }
void lan_lobby_relay_join(const char* code) { if (relay_mode && v.state==LAN_IDLE) relay_join_code(code); }
void lan_lobby_relay_join_room(uint32_t id) { if (relay_mode && v.state==LAN_IDLE) relay_join_id(id); }
void lan_lobby_relay_quick(int on) { if (relay_mode && v.state==LAN_IDLE) relay_quick(on); }
void lan_lobby_relay_list(int page) { if (relay_mode) relay_list(page); }
static void relay_step(uint64_t now) {
    const RelayInfo* r=relay_poll();
    if (r->state==RELAY_FAILED) { fail(r->error); return; }
    if (r->state!=RELAY_ONLINE) return;
    if (!relay_seated && r->in_room && r->room_state==RELAY_ROOM_OPEN && v.state==LAN_IDLE) {
        relay_seated=1;
        if (r->seat==0) { /* we host: the room's other seats join us through the server */
            v.state=LAN_HOSTING; v.me=0; v.players=1; tick=0;
            snprintf(v.names[0],LAN_NAME,"%s",my_name);
            snprintf(v.my_code,sizeof v.my_code,"%s",r->code);
            rt_log("[lobby] hosting through the online server%s",r->code[0]?" (private room)":"");
        } else {
            relay_seat_addr(0,&host); code_ip=ntohl(host.sin_addr.s_addr); code_pub_ip=0;
            inet_ntop(AF_INET,&host.sin_addr,v.host_ip,sizeof v.host_ip);
            v.state=LAN_JOINING; v.me=1; joining=now; tick=0;
            rt_log("[lobby] joining a room through the online server (seat %d)",r->seat+1);
        }
    } else if (relay_seated && !r->in_room && (v.state==LAN_HOSTING || v.state==LAN_JOINING || v.state==LAN_JOINED)) {
        fail(r->error[0]?r->error:"The room closed.");
    }
}

/* does every guest answer pings (v0.15.7 or newer)? */
static int local_answers(void) { for (int i=1;i<v.players;i++) if (!peers[i].answers) return 0; return 1; }
const LanLobby* lan_lobby_poll(void) {
    uint64_t now=platform_now_ns();
    if (start_asked && (v.state!=LAN_HOSTING || v.players<2)) start_asked=0;
    if (start_asked && (inet_mode ? v.samples>=3 || now-start_asked>4000000000ull
                                  : !local_unmeasured() || now-start_asked>(local_answers()?5000000000ull:1500000000ull))) start_now();
    if (relay_mode && !handed) relay_step(now);
    { static uint64_t dbg; if (getenv("SR_RELAYLOG") && now-dbg>2000000000ull) { dbg=now; rt_log("[lobby-dbg] inet=%d relay=%d state=%d players=%d handed=%d sid=%d",inet_mode,relay_mode,v.state,v.players,handed,sid!=0); } }
    use_local_address();
    for (int s=0;s<2;s++) for (int budget=0;budget<32;budget++) {
        unsigned char b[512]; struct sockaddr_in from; socklen_t fl=sizeof from;
        int n;
        if (s==1 && inet_mode) { if (handed) break; n=inet_recv(b,sizeof b,&from); }
        else { Sock sk=s?session:discovery; if (sk==BAD) break; n=(int)recvfrom(sk,(char*)b,sizeof b,0,(struct sockaddr*)&from,&fl); }
        if (n<0) break;
        if (n<6 || memcmp(b,"SRLB",4) || b[4]!=1) continue;
        int pos=6;
        if (s==1 && inet_mode) { inet_packet(b,n,&from,now); continue; }
        if (b[5]==ANNOUNCE && s==0 && n>=18) {
            char name[LAN_NAME]; pos=17; if (!read_string(b,n,&pos,name,sizeof name)) continue;
            char ip[48]; inet_ntop(AF_INET,&from.sin_addr,ip,sizeof ip);
            if (v.state==LAN_HOSTING && !strcmp(name,my_name) && ntohs(from.sin_port)==7778 && (ntohl(from.sin_addr.s_addr)>>24)!=127)
                atomic_store(&found_ip,ntohl(from.sin_addr.s_addr)); /* our own room, heard back */
            int k; for (k=0;k<v.count;k++) if (!strcmp(ip,v.found[k].ip)) break;
            if (k==v.count && v.count==LAN_MAX_FOUND) continue;
            if (k==v.count) { v.count++; rt_log("[lobby] found %s's race at %s",name,ip); }
            LanFound* f=&v.found[k]; snprintf(f->name,sizeof f->name,"%s",name); snprintf(f->ip,sizeof f->ip,"%s",ip);
            uint64_t c=0; for (int i=0;i<8;i++) c|=(uint64_t)b[6+i]<<(8*i);
            f->compatible=c==lan_session_compat(); f->players=b[14]; f->max_players=b[15]; f->open=b[16]!=0; f->seen=now;
        } else if (s==0 && inet_mode && b[5]==CODEFIND && n>=12 && v.state==LAN_HOSTING) {
            /* a joiner in this house asks for the room of a code: answer only when it is ours */
            const InetInfo* in=inet_info();
            uint32_t ip=(uint32_t)b[6]|(uint32_t)b[7]<<8|(uint32_t)b[8]<<16|(uint32_t)b[9]<<24; int port=b[10]|b[11]<<8;
            static uint64_t answered; static int logged;
            if (in->ready && in->pub_ip && ip==in->pub_ip && port==in->pub_port && now-answered>500000000ull) {
                /* broadcast, like the question: two copies on one PC share port 7779, and a direct reply would
                   reach only one of them; the joiner checks that the code matches */
                answered=now;
                Packet p=packet(CODEHERE); memcpy(p.b+6,b+6,6); p.n=12;
                p.b[p.n++]=(unsigned char)in->local_port; p.b[p.n++]=(unsigned char)(in->local_port>>8);
                send_everywhere(discovery,p.b,p.n,7779);
                if (!logged) { logged=1; rt_log("[lobby] a player on this home network asked for our code: answered"); }
            }
        } else if (s==0 && b[5]==LANSEAT && n>=17) {
            /* a device in an online-server room says it is on this home network (relay.c relay_lan_hint) */
            uint64_t tag=0; for (int i=0;i<8;i++) tag|=(uint64_t)b[6+i]<<(8*i);
            relay_lan_hint(tag,b[14],ntohl(from.sin_addr.s_addr),b[15]|b[16]<<8);
        } else if (s==0 && inet_mode && b[5]==CODEHERE && n>=14 && v.state==LAN_JOINING && !sid) {
            uint32_t ip=(uint32_t)b[6]|(uint32_t)b[7]<<8|(uint32_t)b[8]<<16|(uint32_t)b[9]<<24; int port=b[10]|b[11]<<8;
            int local=b[12]|b[13]<<8;
            if (ip==code_pub_ip && port==code_pub_port && local>0 && code_ip!=ntohl(from.sin_addr.s_addr)) {
                code_ip=ntohl(from.sin_addr.s_addr); host=address(code_ip,local);
                inet_ntop(AF_INET,&host.sin_addr,v.host_ip,sizeof v.host_ip);
                rt_log("[lobby] the host is on this home network: joining it there (port %d)",local);
            }
        } else if (v.state==LAN_HOSTING && s==1) {
            int slot=peer_slot(&from);
            if (b[5]==FIND) announce(&from);
            else if (b[5]==JOIN && n>=15) {
                uint64_t c=0; for (int i=0;i<8;i++) c|=(uint64_t)b[6+i]<<(8*i);
                char name[LAN_NAME]; pos=14; if (!read_string(b,n,&pos,name,sizeof name) || !name[0]) continue;
                if (c!=lan_session_compat() || (!slot && v.players>=lan_room_limit())) {
                    Packet p=packet(REFUSE); string(&p,c!=lan_session_compat()?"Different online version. Install the same Online Beta on both devices.":"This race is full."); send_packet(p,session,&from);
                } else {
                    if (!slot) { add_peer(&from,name,now); rt_log("[lobby] %s joined, %d players",name,v.players); }
                    else peers[slot].heard=now;
                    list();
                }
            } else if (slot) {
                if (b[5]==PING) peers[slot].heard=now;
                else if (b[5]==PONG && n==14) {
                    uint64_t sent=0; for (int i=0;i<8;i++) sent|=(uint64_t)b[6+i]<<(8*i);
                    if (sent<=now && now-sent<5000000000ull) rtt_add(slot,(int)((now-sent)/1000));
                }
                else if (b[5]==LEAVE) { remove_peer(slot); list(); }
            }
        } else if ((v.state==LAN_JOINING || v.state==LAN_JOINED) && s==1 && same(&host,&from)) {
            if (b[5]==LIST && n>=7) {
                if (read_members(b,n)) heard=now;
            } else if (b[5]==REFUSE) {
                char reason[160]; if (read_string(b,n,&pos,reason,sizeof reason)) fail(reason);
            } else if (b[5]==LEAVE) fail("The host closed the race.");
            else if (b[5]==PING && n==14) { Packet p=packet(PONG); memcpy(p.b+6,b+6,8); p.n=14; send_packet(p,session,&host); }
            else if (b[5]==START && v.state==LAN_JOINED) { v.state=LAN_STARTING; v.ready=1; }
        }
    }
    for (int k=0;k<v.count;) {
        if (now-v.found[k].seen>4000000000ull) { v.found[k]=v.found[--v.count]; } else k++;
    }
    if (v.state==LAN_IDLE && now-search>1000000000ull) {
        search=now; Packet p=packet(FIND); send_everywhere(discovery,p.b,p.n,7778);
    }
    {   /* online-server rooms: tell devices on this home network where this game listens, once a second until every
         * seat's direct link is up (most routers do not loop the shared public address back; relay.c) */
        static uint64_t lan_last; uint64_t tag; int seat; const InetInfo* in=inet_info();
        if (discovery!=BAD && in->ready && in->local_port>0 && now-lan_last>1000000000ull && relay_lan_wanted(&tag,&seat)) {
            lan_last=now; Packet p=packet(LANSEAT);
            for (int i=0;i<8;i++) p.b[p.n++]=(unsigned char)(tag>>(8*i));
            p.b[p.n++]=(unsigned char)seat; p.b[p.n++]=(unsigned char)in->local_port; p.b[p.n++]=(unsigned char)(in->local_port>>8);
            send_everywhere(discovery,p.b,p.n,7779);
        }
    }
    if (inet_mode && v.state==LAN_JOINING && !sid && code_pub_ip && now-probe_last>1000000000ull) {
        probe_last=now; Packet p=packet(CODEFIND);
        for (int i=0;i<4;i++) p.b[p.n++]=(unsigned char)(code_pub_ip>>(8*i));
        p.b[p.n++]=(unsigned char)code_pub_port; p.b[p.n++]=(unsigned char)(code_pub_port>>8);
        send_everywhere(discovery,p.b,p.n,7779);
    }
    if (inet_mode) { if (!handed) inet_timers(now); return &v; }
    if (lookup && v.state!=LAN_JOINING) lookup_drop();
    if (lookup) {
        if (atomic_load(&lookup->done)) {
            host.sin_addr.s_addr=lookup->ip; lookup_drop();
            if (!host.sin_addr.s_addr) { fail("That name was not found. Check the spelling and your internet connection."); return &v; }
            joining=now; tick=0;
            rt_log("[lobby] name found: asking to join");
        } else if (now-joining>15000000000ull) { lookup_drop(); fail("Looking up that name took too long. Check your internet connection."); return &v; }
        else return &v;
    }
    if (v.state==LAN_HOSTING) {
        expire_peers(now);
        if (now-tick>1000000000ull) {
            tick=now; announce(NULL); list();
        }
        if (v.players>1 && now-ping_last>100000000ull) { /* ten a second: some fall between a busy device's pauses; measures the ping for local_delay */
            ping_last=now; Packet p=packet(PING);
            for (int i=0;i<8;i++) p.b[p.n++]=(unsigned char)(now>>(8*i));
            for (int i=1;i<v.players;i++) send_packet(p,session,&peers[i].addr);
        }
    } else if (v.state==LAN_JOINING && now-joining>6000000000ull)
        fail("No race answered. Check the address, and that both devices are on the same home network. Please report it with sonicriders.log from both machines.");
    else if (v.state==LAN_JOINED && now-heard>6000000000ull) fail("Lost the host. Please report it with sonicriders.log from both machines.");
    if (v.state==LAN_JOINING && now-tick>500000000ull) {
        tick=now; Packet p=packet(JOIN); compat(&p); string(&p,my_name); send_packet(p,session,&host);
    } else if (v.state==LAN_JOINED && now-tick>1000000000ull) { tick=now; send_packet(packet(PING),session,&host); }
    else if (v.state==LAN_STARTING && v.me==0) {
        if (now-tick>200000000ull) { tick=now; list(); send_start(); }
        if (now-starting>1500000000ull) v.ready=1;
    }
    return &v;
}
