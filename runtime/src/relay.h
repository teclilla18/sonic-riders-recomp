/* Online relay client (RRLY v1, server/relay, docs/notes/online-relay.md). It rides on inet.c's one UDP socket:
 * the lobby and netplay keep their own protocols and see each other seat as a virtual address
 * (127.88.0.<seat+1>:7777); relay.c wraps what they send into DATA for the server and unwraps FROM.
 * Lobby thread only until the socket is handed to netplay; after that, only netplay calls relay_wrap /
 * relay_unwrap. Only the other members of the same room learn this device's public address (direct links:
 * relay.c, PEERS), and only when both games support them. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { RELAY_OFF, RELAY_CONNECTING, RELAY_ONLINE, RELAY_FAILED };
enum { RELAY_SEATS = 8, RELAY_NAME = 21 };
/* same-house direct links (relay.c): what to broadcast on the home network, and what was heard there */
int relay_lan_wanted(uint64_t* tag, int* seat);
void relay_lan_hint(uint64_t tag, int seat, uint32_t ip, int port);  /* the server's maxSeats; rooms are created with lan_room_limit() */
enum { RELAY_ROOM_OPEN, RELAY_ROOM_RACING, RELAY_ROOM_RETURNING };
typedef struct {
    int state;               /* RELAY_* */
    int counts_ok;           /* counts below are from the server (else unknown: never shown as zero) */
    int players_online, public_rooms, players_racing, races_today;
    int rtt_ms;              /* to the server, -1 unknown */
    char error[192];         /* the server's last error, in plain words; empty = none */
    int error_code;
    int in_room, seat, room_state, seats, count, searching;
    uint32_t room_id;
    char code[12];           /* private room: 10 digits; empty for a public room */
    char names[RELAY_SEATS][RELAY_NAME];
    int used[RELAY_SEATS], ready[RELAY_SEATS];
    int rooms_total, rooms_n;  /* last ROOMS answer */
    uint32_t requested_room, notified_room;
    struct { uint32_t id; char host[RELAY_NAME]; int players, seats, racing, same, ping, join_notices; } rooms[8];
} RelayInfo;

int net_random_index(int count);  /* uniform choice in [0, count) for a room-sized list */
const char* relay_default_server(void);            /* SR_RELAY, else the built-in server ("" = none yet) */
int relay_begin(const char* server, const char* name); /* needs inet_open_plain(); 1 = started */
const RelayInfo* relay_info(void);                  /* the state as last polled (no side effects) */
const RelayInfo* relay_poll(void);                  /* lobby thread, each frame: handshake, keepalive, timeouts */
void relay_end(void);                               /* leave the room and forget the session */
int relay_active(void);
void relay_create(int is_public, int seats);
void relay_join_code(const char* code);
void relay_join_id(uint32_t id);
void relay_request_join(uint32_t id);
void relay_quick(int on);
void relay_list(int page);
void relay_leave(void);
void relay_set_ready(int ready);
void relay_race(int racing);                        /* host: 1 = the race starts, 0 = back in the room */
void relay_chat_pump(void);                         /* network owner sends the queued overlay message */
int relay_restore_party_ticket(void);               /* startup, after platform files are available */
int relay_can_return_party(void);                    /* render thread queries the host's capability */
void relay_request_party_return(void);               /* render thread queues the host's request */
int relay_party_return_ready(void);                  /* ticket saved, safe to restart */
void relay_party_return_pump(void);                  /* network owner sends/retries the request */
void relay_seat_addr(int seat, void* sockaddr_in_out); /* the virtual address of a seat */
/* The largest DATA payload the server forwards (server/relay/proto.go maxPayload: keep both equal). */
enum { RELAY_MAX_PAYLOAD = 1024 };
int relay_seat_of(const void* sockaddr_in);         /* -1 when not a virtual seat address */
/* Datagram from the socket: returns the payload length (from = the sender's virtual address) for DATA from a
 * player, 0 when it was the server's own message (handled), -1 when it was not from the server at all. */
int relay_unwrap(unsigned char* b, int n, void* from_sockaddr_in);
/* Wraps a payload for a virtual seat address; returns the bytes to send to relay_server(), or 0 when `to` is not a
 * seat address. */
int relay_wrap(const void* payload, int n, const void* to_sockaddr_in, unsigned char* out, int cap);
int relay_wrap_seats(const void* payload, int n, unsigned seat_mask, unsigned char* out, int cap);  /* one packet, several seats */
const void* relay_server(void);                     /* struct sockaddr_in* of the server */
/* Direct links: 1 and the seat's own public address when a virtual seat address can be reached straight (send the
 * payload there unwrapped), 0 = send through the server. */
int relay_direct_to(const void* to_sockaddr_in, void* real_sockaddr_in_out);
void relay_direct_pump(void);                       /* network owner: probes, and falls back when a link goes quiet */
#ifdef __cplusplus
}
#endif
