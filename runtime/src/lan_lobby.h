/* LAN lobby, SRLB v1, compatible with launcher/lobby.cpp. Call from one thread only.
 * Packets use little-endian integers and length-prefixed strings; names are never account names. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { LAN_IDLE, LAN_HOSTING, LAN_JOINING, LAN_JOINED, LAN_STARTING };
enum { LAN_DELAY_MAX = 60 }; /* input delay cap in frames (15 until v0.14.1, 20 until v0.15.2). Since PROTO 8 the host fills
                              * in a late input instead of waiting, so a cap below the round trip did not keep 60 fps: it
                              * threw the far player's presses away (user, 2026-12-19: raise it). 60 = 1 s, the most a
                              * v0.15.x guest accepts in WELCOME (netplay.c). */
enum { LAN_MAX_FOUND = 16, LAN_NAME = 21, LAN_ADDRESS = 72 /* a typed address: a name of up to 63 characters + :port */, LAN_MAX_PLAYERS = 8,  /* the game's 8 racers (seats 5-8: seats.c) */
       LAN_ROOM_DEFAULT = 4 };  /* initial choice, including the host */
int lan_room_limit(void);  /* SR_ROOM_SEATS=<2-8> sets the initial choice for tests */
void lan_set_room_limit(int n);  /* host choice before opening a room */
typedef struct {
    char name[LAN_NAME], ip[48];
    int players, max_players, open, compatible;
    uint64_t seen;
} LanFound;
typedef struct {
    int state, me, players, count, ready;
    char names[LAN_MAX_PLAYERS][LAN_NAME], host_ip[48], my_ip[48], error[192]; /* my_ip: empty when unknown */
    LanFound found[LAN_MAX_FOUND];
    /* internet mode (inet.c): one UDP socket on 7777 for the lobby and the game */
    int inet, inet_ready, waiting, pending, punching;
    char my_code[20], note[200], pending_name[LAN_NAME];
    int rtt_ms, jitter_ms, samples, delay, delay_auto, delay_manual;
} LanLobby;
int lan_network_init(void);  /* once per process, also used by netplay */
void lan_native_session(int native);
uint64_t lan_session_compat(void);
int lan_lobby_open(void);
const LanLobby* lan_lobby_poll(void);
void lan_lobby_host(const char* name);
void lan_lobby_join(const char* ip, const char* name); /* a number address or a name, with an optional :port */
void lan_lobby_leave(void);
void lan_lobby_start(void);
void lan_lobby_close(void);
void lan_clean_name(char out[LAN_NAME], const char* name);
/* Internet: host/join by invite code; the host approves each player; both may add the other's code. */
void lan_lobby_host_inet(const char* name);
void lan_lobby_join_inet(const char* code, const char* name);
void lan_lobby_add_code(const char* code); /* host: punch toward the friend's own code */
void lan_lobby_answer(int accept);         /* host: the waiting player */
void lan_lobby_set_delay(int frames);      /* host: 0 = automatic from the measured ping */
/* Through the online server (relay.c): connect, then create, join or quick-search a room; the rest of the lobby
 * (players, Start race, handoff) works as for internet rooms, with every packet carried by the server. */
int lan_lobby_relay_open(const char* name);   /* 1 = connecting (relay_info() for the state and counts) */
int lan_lobby_relay(void);                    /* 1 while the lobby uses the online server */
void lan_lobby_relay_create(int is_public);
void lan_lobby_relay_join(const char* code);  /* a private room's 10-digit code */
void lan_lobby_relay_join_room(uint32_t id);  /* a public room from the list */
void lan_lobby_relay_quick(int on);
void lan_lobby_relay_list(int page);
const char* lan_lobby_local_name(void);
void lan_lobby_handoff(void);  /* when ready: socket and addresses go to netplay (call before close) */
int lan_lobby_take_game(long long* socket, void* peers_sockaddr_in, int* delay);
#ifdef __cplusplus
}
#endif
