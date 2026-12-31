/* Online every player hears only their own racer (maintainer, 2026-12-29; players: "a lot of incorrect audio").
 *
 * The game makes a racer's sounds (gear, boost, jump, trick, attack, voice) for human racers only: computer racers are silent.
 * In split screen that is right, everybody sits at the same speakers. In a room each device plays its own race, and the other players,
 * humans too, were as loud as oneself. Announcer, countdown, menus and HUD belong to no racer and stay.
 *
 * A sound is asked for at 80089120 (r3 = id, class in the top byte), through a few relatives of it with their own volume, or, with a place on
 * the track, at 8008D78C. The code of a racer keeps its record in one of the callee-saved registers there, never two (545 different requests of a two-player race logged, 2026-12-29).
 *
 * - State sync (nearly every race): the sound memory is each machine's own, so the request is not made (-3, the game's own "not
 *   played"). The gear's running sound (A5n / A6n, n = player) starts with everybody at the race's set-up: it is kept at value 0.
 * - In step (Story rooms, and until a race goes live): the request has to be the same everywhere. It is made, and the mixer leaves the voices
 *   it starts out of what this device plays. Read only: the driver's voice table (64 x 0x128 at *(r13 - 0x75E8) + 0x240C)
 *   has the kind (+0: 2 one-shot, 3 running, 4 placed), the sound bank (+2), class nibble and note (+0x18), a serial number (+0x24), the handle (+0x28) and the AX voice (+0x3C, its index
 *   at +0x18). */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "runtime.h"

int netplay_in_session(void);
int netplay_sounds_free(void);
uint32_t netplay_local_racer(void);

static int racer_ok(uint32_t r) {
    const uint32_t d = r - GAME_PLAYERS;
    return d < 8u * GAME_PLAYER_SIZE && d % GAME_PLAYER_SIZE == 0;
}
/* 1 = this racer is another player's: not heard here. 0 for everybody while this device only watches (no racer of its own). */
int other_players_racer(uint32_t racer) {
    static int off = -1;  /* SR_OTHER_SOUNDS=1 (tests): everybody is heard, as up to v0.16.7 */
    if (off < 0) { const char* e = getenv("SR_OTHER_SOUNDS"); off = e && *e == '1'; }
    if (off || !netplay_in_session() || !racer_ok(racer)) return 0;
    const uint32_t own = netplay_local_racer();
    return own && own != racer;
}
static uint32_t request_racer(const Cpu* c) {
    for (int i = 31; i >= 14; i--) if (racer_ok(c->r[i])) return c->r[i];
    return 0;
}

/* ---- in step: whose voice is it ---- */
#define PENDING 32u
#define FRESH 4  /* sound lists (5 ms each) a request waits for its voices: they come with the next one or two */
static struct { uint32_t id; int other; volatile unsigned at; uint16_t got[4]; unsigned ngot; } g_req[PENDING];  /* got: bank and note of the voices given to it */
static volatile unsigned g_nreq, g_list;
static volatile uint32_t g_driver;  /* the driver's struct, from r13 at a request */
static struct { uint32_t pb; int part; } g_quiet[64];  /* part: how much of it is left out, of 256 */
static volatile int g_active;       /* voices are being told apart */
static struct { uint32_t id; uint8_t bank, note; } g_note[128];  /* id -> bank and note, learned when only one id was waiting */
static unsigned g_nnote;

/* may this request have started that voice? 2 = seen before, 1 = possible. Banks 0 and 1 (menus, racing) are the id's own; the characters'
 * voices (ids A902 and up) play from banks numbered as they were loaded. A request may play more than one note. */
static int plays(uint32_t id, uint8_t bank, uint8_t nibble, uint8_t note) {
    if ((nibble & 0xF0u) != 0x90u) return 0;
    const uint8_t own = (uint8_t)(id >> 16);
    for (unsigned i = 0; i < g_nnote; i++) if (g_note[i].id == id && g_note[i].bank == bank && g_note[i].note == note) return 2;
    return own <= 1u || bank <= 1u ? own == bank : 1;
}
static uint32_t ax_pb(uint32_t vpb) {  /* AX's parameter blocks (index 56 at 801BF3C0) */
    return vpb >= 0x80000000u && vpb < 0x817F0000u ? 0x801BBE60u + ld32(vpb + 0x18u) * 0xF4u : 0;
}
static int placed_quiet(uint32_t handle);  /* 0..256 */
/* mixer, before each list */
void other_sounds_list(void) {
    if (!g_active) return;
    const unsigned now = ++g_list;
    const uint32_t s = g_driver;
    if (s < 0x80000000u || s >= 0x81700000u) return;
    static uint32_t seen[64];
    const unsigned n = g_nreq;
    int waiting = 0;
    for (unsigned k = n > PENDING ? n - PENDING : 0; k < n; k++) waiting |= now - g_req[k % PENDING].at <= FRESH;
    int quiet = 0;
    for (uint32_t i = 0; i < 64; i++) {
        const uint32_t v = s + 0x240Cu + i * 0x128u, serial = ld32(v + 0x24u);
        if (ld8(v) == 0xFFu) { g_quiet[i].pb = 0; seen[i] = serial; continue; }
        if (ld8(v) == 3u) {  /* a gear's running sound (requests A5n / A6n): the player number n at +6 */
            const uint32_t own = netplay_in_session() ? netplay_local_racer() : 0;
            seen[i] = serial;
            g_quiet[i].part = 256;
            g_quiet[i].pb = own && other_players_racer(own == GAME_PLAYERS ? GAME_PLAYERS + GAME_PLAYER_SIZE : GAME_PLAYERS) && ld8(v + 6u) != ld32(own + 0xBD4u)
                                ? ax_pb(ld32(v + 0x3Cu)) : 0;
            quiet |= g_quiet[i].pb != 0;
            continue;
        }
        if (ld8(v) == 4u) {  /* a sound with a place on the track: may change while it plays (a car drives off) */
            seen[i] = serial;
            g_quiet[i].part = placed_quiet(ld32(v + 0x28u));
            g_quiet[i].pb = g_quiet[i].part ? ax_pb(ld32(v + 0x3Cu)) : 0;
            quiet |= g_quiet[i].pb != 0;
            continue;
        }
        if (serial != seen[i]) {  /* another sound in this place */
            seen[i] = serial;
            g_quiet[i].pb = 0;
            const uint8_t bank = ld8(v + 2u), nibble = ld8(v + 0x18u), note = ld8(v + 0x19u);
            if (!nibble) { seen[i] = serial - 1u; continue; }  /* not filled in yet: at the next list */
            const uint32_t vpb = ld32(v + 0x3Cu);
            int best = -1, sure = 0, ids = 0;
            uint32_t only = 0;
            const uint16_t key = (uint16_t)(bank << 8 | note);
            /* the voice belongs to the oldest request that is known to play this note and has not had it yet, else to the oldest that may */
            for (unsigned k = n > PENDING ? n - PENDING : 0; k < n; k++) {
                const unsigned r = k % PENDING;
                if (now - g_req[r].at > FRESH) continue;
                const int p = plays(g_req[r].id, bank, nibble, note);
                int had = 0;
                for (unsigned q = 0; q < g_req[r].ngot && q < 4; q++) had |= g_req[r].got[q] == key;
                if (!p || had) continue;
                if (only != g_req[r].id) { only = g_req[r].id; ids++; }
                if (p > sure) { sure = p; best = (int)r; }
            }
            if (best >= 0) {
                if (g_req[best].ngot < 4) g_req[best].got[g_req[best].ngot++] = key;
                if (ids == 1 && sure != 2 && g_nnote < 128) {
                    g_note[g_nnote].id = only; g_note[g_nnote].bank = bank; g_note[g_nnote].note = note; g_nnote++;
                }
                if (g_req[best].other) { g_quiet[i].part = 256; g_quiet[i].pb = ax_pb(vpb); }
            }
        }
        quiet |= g_quiet[i].pb != 0;
    }
    if (!waiting && !quiet && !netplay_in_session()) g_active = 0;
}
/* how much of this voice is not heard here: 0 nothing .. 256 all of it */
int other_sounds_quiet(uint32_t pb) {
    if (!g_active) return 0;
    for (int i = 0; i < 64; i++) if (g_quiet[i].pb == pb) return g_quiet[i].part;
    return 0;
}
int other_sounds_any(void) { return g_active; }

/* The driver's queue (128 entries of 8 bytes at +0x4E0, written at +0xCE3, taken from +0xCFA). Every function that writes to it is a door
 * (patches.txt): the entries that appear until the next door belong to the racer seen at this one. */
static uint8_t g_owner[128];  /* 1 = another player's */
static int g_ctx;
static unsigned g_written;
static void queue_owners(uint32_t s) {
    const unsigned w = ld8(s + 0xCE3u) & 0x7Fu;
    for (; g_written != w; g_written = (g_written + 1u) & 0x7Fu) g_owner[g_written] = (uint8_t)g_ctx;
}
static uint32_t driver(const Cpu* c) {
    const uint32_t s = ld32(c->r[13] - 0x75E8u);
    return s >= 0x80000000u && s < 0x81700000u ? s : 0;
}
static int door(Cpu* c) {  /* 1 = the request is another player's */
    const uint32_t racer = request_racer(c);
    if (!racer && c->lr >= 0x80080000u && c->lr < 0x80090000u) return g_ctx;  /* one door calling another */
    const uint32_t s = driver(c), channel = c->r[3];
    if (s) queue_owners(s);
    /* Named channels (r3 below 256, set up by 818E0BC4): 0x38-0x43 are three sounds of a boost with one channel per player each. A racer's
     * code only prepares its channel; a helper that knows no racer plays it (818E0668). The player number is racer +0xBD4. */
    const uint32_t own = netplay_local_racer();
    if (channel >= 0x38u && channel <= 0x43u && own && other_players_racer(own == GAME_PLAYERS ? GAME_PLAYERS + GAME_PLAYER_SIZE : GAME_PLAYERS))
        return g_ctx = (channel & 3u) != (ld32(own + 0xBD4u) & 3u);
    return g_ctx = other_players_racer(racer);
}
/* patches.txt, before everything else that looks at a request. 1 = not made (returns -3). */
/* A tornado's whoosh (8186E42C, A9011D00) is the one sound of a racer the game makes without asking whether a computer drives: its own computer racers
 * never leave a tornado. Those of cpu_racers.c do, and are silent as in everything else (the maintainer, 2026-12-30). The same on every machine of a room. */
static int computers_tornado(const Cpu* c) {
    if (c->lr != 0x8186E430u) return 0;
    const uint32_t racer = request_racer(c);
    return racer && ld8(racer + 0xBCu);
}
int other_sound(Cpu* c) {
    if (computers_tornado(c)) return 1;
    if (!netplay_in_session()) { g_ctx = 0; return 0; }
    const uint32_t id = c->r[3], cls = id >> 24;
    const int other = door(c);
    if (!other || !netplay_sounds_free()) return 0;
    if (cls == 0xA5u || cls == 0xA6u) { c->r[3] = id & ~0xFF00u; return 0; }  /* the running sound at rest */
    return 1;
}
int other_sound_door(Cpu* c) {
    if (!netplay_in_session()) { g_ctx = 0; return 0; }
    return door(c) && netplay_sounds_free();
}
/* the driver takes an entry: from here its voices follow within a few lists */
void other_sound_taken(Cpu* c, uint32_t id) {
    const uint32_t s = driver(c), cls = id >> 24;
    if (!s || !netplay_in_session()) return;
    queue_owners(s);
    if (netplay_sounds_free() || cls != 0xA9u) return;
    if (!g_active) { memset(g_quiet, 0, sizeof g_quiet); g_active = 1; }
    g_driver = s;
    const unsigned k = g_nreq;
    g_req[k % PENDING].id = id;
    g_req[k % PENDING].other = g_owner[ld8(s + 0xCFAu) & 0x7Fu];
    g_req[k % PENDING].at = g_list;
    g_req[k % PENDING].ngot = 0;
    g_nreq = k + 1;
}
/* 8008D78C: a sound with a place on the track (class AE: skate pushes, boards; the handle comes back in r3). The callers look a handle
 * up in the voice table each time, so one that plays nothing (-1) is safe. */
static int g_placed;
static struct { uint32_t handle; int part; } g_far[64];  /* the track's own sounds: what is left out of them, of 256 */
static uint32_t g_handle[64];  /* handles of the other players' placed sounds, in step */
static unsigned g_nhandle;
int other_sound_placed(Cpu* c) {
    g_placed = netplay_in_session() && other_players_racer(request_racer(c));
    return g_placed && netplay_sounds_free();
}
void other_sound_handle(Cpu* c, uint32_t handle) {
    if (!netplay_in_session() || handle >= 0xFFFFFF00u) return;
    for (int k = 0; k < 64; k++) if (g_handle[k] == handle) g_handle[k] = 0;  /* numbers come round again */
    g_far[handle & 63u].handle = 0;
    if (!g_placed) return;
    g_placed = 0;
    if (!g_active) { memset(g_quiet, 0, sizeof g_quiet); g_active = 1; }
    g_driver = driver(c);
    g_handle[g_nhandle++ % 64u] = handle;
}
/* The track's own sounds (passing cars and the like, 818B8144: r3 handle, r4 = 0, r5 the view matrices, r6 the place) are always placed for
 * the first view's camera, that is player 1's: in a room everybody heard the cars around player 1. State sync: this device's own view
 * listens. In step the game has to do the same everywhere, so there the mixer takes away what our own distance costs: the driver's volume
 * falls as e^(-distance / 200) (measured 25-325 units, 2026-12-30). One that is near us but not near player 1 stays as quiet as it was. */
#define FALLOFF 200.0f
static float fld(uint32_t a) { const uint32_t u = ld32(a); float f; memcpy(&f, &u, 4); return f; }
void other_sound_listener(Cpu* c) {
    int netplay_view_player(void);
    if (!netplay_in_session() || c->r[4] || c->r[5] != 0x81A0583Cu) return;
    const uint32_t own = netplay_local_racer();
    if (!own || !other_players_racer(own == GAME_PLAYERS ? GAME_PLAYERS + GAME_PLAYER_SIZE : GAME_PLAYERS)) return;
    const int view = netplay_view_player();
    if (view <= 0 || view > 3) return;  /* the first view is ours */
    if (netplay_sounds_free()) {
        c->r[4] = (uint32_t)view;
        c->r[5] += (uint32_t)view * 0x30u;
        return;
    }
    float away[2];
    for (int k = 0; k < 2; k++) {
        const uint32_t eye = 0x81A05D88u + (uint32_t)(k ? view : 0) * 0x38u, at = c->r[6];
        const float x = fld(at) - fld(eye), y = fld(at + 4) - fld(eye + 4), z = fld(at + 8) - fld(eye + 8);
        away[k] = sqrtf(x * x + y * y + z * z);
    }
    const float heard = expf((away[0] - away[1]) / FALLOFF);
    if (!g_active) { memset(g_quiet, 0, sizeof g_quiet); g_active = 1; }
    g_driver = driver(c);
    g_far[c->r[3] & 63u].part = heard >= 1.0f ? 0 : heard < 0.02f ? 256 : (int)(256.0f * (1.0f - heard));
    g_far[c->r[3] & 63u].handle = c->r[3];
}
static int placed_quiet(uint32_t handle) {
    for (unsigned k = 0; k < 64; k++) if (g_handle[k] && g_handle[k] == handle) return 256;
    return g_far[handle & 63u].handle == handle ? g_far[handle & 63u].part : 0;
}
