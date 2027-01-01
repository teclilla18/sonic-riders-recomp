/* Items: a random capsule gives a player whose slot is empty an item instead of the game's own prize; with a full slot it gives that prize as before. Y uses it.
 * Computer racers get nothing yet. Offline only (it is game state no other machine knows of), not in Time Attack, Survival and missions.
 * The three shields: each takes one hit, whatever it is from (a boost, an ability, a car, something on the track), within SHIELD_STEPS; a new one takes the
 * place of the one he has (user, 2026-12-30).
 *   flame    whoever struck is charred          thunder  draws rings in as the game's Magnetic Barrier does; whoever struck crashes
 *   aqua     fills his air slowly               (bubbles, S3's shields; the pictures are its monitors)
 * Spikes and spring lie on the road where he was, TRAP_STEPS long, for whoever comes: himself too, once he has been away from them. Used in the air they fall where he lands.
 *   spikes   whoever drives into them crashes, once     spring   throws him high up and takes his speed, three times
 *   missile  straight ahead over the road until it meets somebody or something     homing   after the next rival ahead, round every bend (homing_missiles.h)
 *   swap     he and the racer one place ahead of him change places, as Sonic 2's monitor (user, 2026-12-30): once both ride and are in the same lap
 * Stick back with Y: the missiles fly straight back (user, 2026-12-30: as Mario Kart's shells).
 * (No stars, speed shoes or ring magnet: the game's own capsules have them; user, 2026-12-30.)
 * Tests: SR_ITEM_AHEAD=<units> the trap lies so far ahead of him instead; SR_ITEM_ONLY=<n> every capsule holds that one; SR_ITEM_GIVE=<n> player 1 gets it again and again; SR_ITEM_USE=1 he uses what he holds at once;
 * SR_ITEM_RIVALS=<n> the computer racers have that shield. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "items.h"
#include "runtime.h"
#include "settings.h"

enum { STEP = 0x8021BB64, KIND = 0x81A16CA0, R_AIR = 0x984, R_CPU = 0xBC, R_STATE = 0x1034, R_PAD_HELD = 8, PAD_Y = 8, RANDOM_BOX = 11,
       SHIELD_STEPS = 600, SAFE_STEPS = 75, BURST_STEPS = 26, TRAP_STEPS = 2700, SPIKES_GO = 24, SPRING_TIMES = 3, ROLL_STEPS = 40 /* the slot spins so long before it shows what he has */ };
/* How often each comes, for the leader and for the last; between them by the place (user, 2026-12-30: as Mario Kart: defence in front, catching up behind) */
/* Row 0 is the game's own prize (rings, air, speed shoes, barrier, invincibility ... by its own table): one of the pool, a third of the capsules at every
 * place (user, 2026-12-31: the game's items were never seen, since a player's slot is nearly always empty) */
static const struct { const char* file; int first, last; } k_items[ITEMS] = {{"", 50, 50}, {"flame", 18, 6}, {"thunder", 15, 9}, {"aqua", 15, 8}, {"spikes", 18, 3}, {"spring", 12, 3}, {"missile", 10, 12}, {"homing", 0, 24}, {"swap", 0, 14},
    {"lightning", 0, 10}, {"eggman", 14, 4}, {"rocket", 0, 16}, {"ghost", 10, 10}, {"bomb", 10, 12}};
static struct { ItemTrap t; int times; uint32_t away /* by racer: he has been away from it */, had[8]; } g_trap[ITEM_TRAPS];
static struct { int held, shield, y, box, drew /* rings, by the Magnetic Barrier */; uint32_t got, asked, until, safe, burst, gave, pay, mark /* a capsule gave him an item: step + 1 */; float air; int drop;
    uint32_t ghost, rocket /* step it ends */, zap_at, bolt /* step + 1 lightning struck him */; int zap /* seat + 1 of who sent it */, cpu /* the rocket took the game's driving on */, back, shots /* of a missile: three */;
    uint32_t cpu_at /* a computer racer uses it from this step on */, ram[8] /* step his rocket last ran into that racer */, rocket_all, dash /* a Flame Shield's dash: step it ends */; float dash_to; } g_it[8];   /* burst: step + 1; pay: seat + 1 of who struck */
enum { SND_GET, SND_BLOCK, SND_END, SND_SHIELD /* + item */, SND_DROP = 6, SND_SPIKES, SND_SPRING, SND_CURRENT, SND_SWAP, SND_LIGHTNING, SND_ROCKET, SND_GHOST, SND_BOOM, SND_WISP, SND_ROLL, SNDS };
enum { GHOST_STEPS = 480, ROCKET_STEPS = 240, BOMB_FUSE = 300, BOMB_REACH = 7, BOMB_AHEAD = 24 };   /* a bomb: five seconds, or a rival within three units */
static const float k_rocket_kmh = 290.0f;
static int g_snd[SNDS];
static float rf(uint32_t a) { return u32_as_f32(ld32(a)); }
static void wf(uint32_t a, float v) { uint32_t w; memcpy(&w, &v, 4); st32(a, w); }

int shoes_race_started(void);
int netplay_in_session(void);
int turb_button_prompt(unsigned racer_index);
int voice_bank_effect_load(const char* path, float gain_db, float loop_from, float loop_to);
void voice_bank_sound_keep(int racer, int handle);
void voice_bank_sound_tune(int racer, int handle, float loud, float pitch);
void voice_bank_sound(int racer, int handle, int on);
void chaos_burn(Cpu* c, uint32_t victim, uint32_t by);     /* chaos_shadow.c */
void chaos_crash(Cpu* c, uint32_t victim);
int missile_item_fire(uint32_t racer, int homing, int back);  /* chaos_shadow.c, homing_missiles.h: 0 = two of his are on their way */
void chaos_swap(Cpu* c, uint32_t a, uint32_t b);            /* chaos_shadow.c */
void missile_item_step(Cpu* c, uint32_t racer);
void lv_magnet_start(Cpu* c, uint32_t racer);              /* game_levels.c */

static int env(const char* n) { const char* e = getenv(n); return e ? atoi(e) : 0; }
static int seat_of(uint32_t r) { const uint32_t d = r - GAME_PLAYERS; return d < 8u * GAME_PLAYER_SIZE && d % GAME_PLAYER_SIZE == 0 ? (int)(d / GAME_PLAYER_SIZE) : -1; }
const char* item_file(int item) { return item > 0 && item < ITEMS ? k_items[item].file : ""; }
static int on(void) {
    const uint32_t kind = ld32(KIND);
    int party_items(void);                                  /* party.c: Party Race, or Story / World Grand Prix with their Items button on */
    return party_items() && !netplay_in_session() && ld32(GAME_TOP_MODE) != 1u /* Time Attack */ && kind != 400u && kind != 500u && kind != 600u;
}
static int player(uint32_t racer) {
    const uint32_t pad = ld32(racer);
    static int ai = -1;
    if (ai < 0) ai = env("SR_ITEM_GIVE") > 0;              /* tests: also with the game driving */
    const int s = seat_of(racer);
    return pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + 4u * GAME_PAD_SIZE && (!ld8(racer + R_CPU) || (ai && racer == GAME_PLAYERS) || (s >= 0 && g_it[s].cpu));
}
static int sound_far(int seat, int k);
static void sound(int seat, int k) {
    static const struct { const char* file; float db; } f[SNDS] = {{"items/get.wav", -9}, {"items/block.wav", -6}, {"items/end.wav", -12}, {"items/flame.wav", -9}, {"items/thunder.wav", -8}, {"items/aqua.wav", -7}, {"items/drop.wav", -9}, {"items/spikes.wav", -13}, {"items/spring.wav", -9}, {"items/thunder-loop.wav", -15}, {"items/swap.wav", -7},
        {"items/lightning.wav", -5}, {"items/rocket.wav", -8}, {"items/ghost.wav", -9}, {"items/boom.wav", -6}, {"items/wisp.wav", -9}, {"items/roll.wav", -13}};
    static int tried;
    if (!tried) {
        tried = 1;
        for (int i = 0; i < SNDS; i++) g_snd[i] = voice_bank_effect_load(f[i].file, f[i].db, 0, i == SND_CURRENT ? 100.0f : 0.0f);
    }
    if (seat < 0 || seat >= 8 || sound_far(seat, k)) return;
    if (k >= 0 && k < SNDS && g_snd[k] > 0) voice_bank_sound(seat, g_snd[k], 1);
}
/* how far the nearest player is from a place; 0 = he is one himself */
static float listener(uint32_t racer) {
    float near = 1e9f;
    if (player(racer)) return 0.0f;
    for (uint32_t r = GAME_PLAYERS; r < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; r += GAME_PLAYER_SIZE) {
        float q = 0;
        if (!player(r)) continue;
        for (uint32_t k = 0; k < 3; k++) { const float x = rf(r + 0x1E4u + 4u * k) - rf(racer + 0x1E4u + 4u * k); q += x * x; }
        if (q < near) near = q;
    }
    return sqrtf(near);
}
/* a computer racer's item is heard only near a player; its slot's sounds never */
static int sound_far(int seat, int k) {
    const uint32_t r = GAME_PLAYERS + (uint32_t)seat * GAME_PLAYER_SIZE;
    return !player(r) && (k == SND_GET || k == SND_ROLL || listener(r) > 45.0f);
}
/* computer racers take and use items too (2026-12-31; Game rules > Computer racers use items); SR_ITEM_CPU=0 / 1 (tests): never / always */
static int cpu_items(void) { static int v = -1; if (v < 0) v = getenv("SR_ITEM_CPU") ? env("SR_ITEM_CPU") : 2; return v == 2 ? g_settings.items_cpu : v; }
/* a Thunder Shield hums while it is there, never at one pitch; another racer's the louder the nearer he is, beyond 45 units not at all (user, 2026-12-30) */
static void current(uint32_t racer, int s) {
    const float away = listener(racer), loud = away < 4.0f ? 1.0f : 1.0f - (away - 4.0f) / 41.0f, t = (float)(ld32(STEP) % 36000u);
    if (g_snd[SND_CURRENT] <= 0 || loud <= 0.0f) return;
    voice_bank_sound_keep(s, g_snd[SND_CURRENT]);
    voice_bank_sound_tune(s, g_snd[SND_CURRENT], loud * loud, 1.0f + 0.07f * sinf(0.061f * t + (float)s) + 0.05f * sinf(0.173f * t + 2.0f * (float)s) + 0.03f * sinf(0.41f * t));
}
/* a Jade Ghost or an Orange Rocket: nothing touches him */
static int beyond(int s) { const uint32_t step = ld32(STEP); return (g_it[s].ghost && (int32_t)(step - g_it[s].ghost) < 0) || (g_it[s].rocket && (int32_t)(step - g_it[s].rocket) < 0); }
static void give(int s, int item, const char* why) {
    g_it[s].held = item;
    g_it[s].got = ld32(STEP);
    g_it[s].shots = item == ITEM_MISSILE ? 3 : 1;          /* three straight ones, as Mario Kart's three green shells */
    g_it[s].cpu_at = ld32(STEP) + 150u + (ld32(STEP) * 2654435761u >> 24) * 2u;   /* a computer racer: 2.5 to 11 s later */
    sound(s, SND_ROLL);
    rt_log("[items] step %u: player %d gets %s (%s, place %u)", ld32(STEP), s + 1, k_items[item].file, why, ld8(GAME_PLAYERS + (uint32_t)s * GAME_PLAYER_SIZE + 0x102Cu) + 1u);
}
/* the racer one place ahead of him, 0 = he leads. +0x102C the place */
static uint32_t ahead_of(uint32_t racer) {
    for (uint32_t i = 0; i < 8u && i < ld32(0x8021B8C0u); i++) {
        const uint32_t r = GAME_PLAYERS + i * GAME_PLAYER_SIZE;
        if (r != racer && ld8(r + 0x102Cu) + 1u == ld8(racer + 0x102Cu)) return r;
    }
    return 0;
}
/* changing places waits (up to five seconds) until both ride on the ground in the same lap: the laps are not touched */
static void swap_step(Cpu* c, uint32_t racer, int s) {
    const uint32_t r = ahead_of(racer), step = ld32(STEP);
    if (r && ld8(r + R_STATE) == 5u && ld8(racer + R_STATE) == 5u && ld8(r + 0x102Au) == ld8(racer + 0x102Au) && ld8(r + 0x102Bu) == ld8(racer + 0x102Bu)) {
        g_it[s].drop = 0;
        rt_log("[items] step %u: player %d (place %u) changes places with racer %d (place %u)", step, s + 1, ld8(racer + 0x102Cu) + 1u, seat_of(r) + 1, ld8(r + 0x102Cu) + 1u);
        chaos_swap(c, racer, r);
        sound(s, SND_SWAP);
        if (player(r)) sound(seat_of(r), SND_SWAP);
    } else if (step - g_it[s].asked > 300u) { g_it[s].drop = 0; g_it[s].held = ITEM_SWAP; g_it[s].got = step - 200u; g_it[s].cpu_at = step + 240u; }   /* he keeps it */
}
static uint32_t g_bolt_step;                               /* step + 1 the last Ivory Lightning was used */
static int pick(uint32_t racer) {
    static int only = -1;
    if (only < 0) only = env("SR_ITEM_ONLY");
    if (only > 0 && only < ITEMS) return only;
    static int own = -1;                                    /* SR_ITEM_GAME=<weight> (tests): how often the game's own prize comes; ours add up to 100 */
    if (own < 0) own = getenv("SR_ITEM_GAME") ? env("SR_ITEM_GAME") : k_items[0].first;
    uint32_t x = ld32(STEP) * 2654435761u ^ (racer >> 4) * 40503u, sum = 0;
    x ^= x >> 15; x *= 0x2C1B3C6Du; x ^= x >> 12;
    const uint32_t many = ld32(0x8021B8C0u), place = ld8(racer + 0x102Cu), last = many > 1u && many <= 8u ? many - 1u : 1u, at = place < last ? place : last;   /* 0 = he leads */
    uint32_t w[ITEMS] = {0};
    for (int i = 1; i < ITEMS; i++) sum += w[i] = (uint32_t)k_items[i].first * (last - at) + (uint32_t)k_items[i].last * at;
    sum += w[0] = sum * (uint32_t)own / 100u;            /* 50: a third of the capsules */
    x %= sum;
    for (int i = 0; i < ITEMS; i++) {
        if (x < w[i]) {
            if ((i == ITEM_SWAP || i == ITEM_LIGHTNING) && !ahead_of(racer)) return ITEM_SPIKES;
            if (i == ITEM_LIGHTNING) {                      /* one in 30 s in the whole race (it strikes everybody ahead), and never two waiting in slots */
                if (g_bolt_step && ld32(STEP) - g_bolt_step < 1800u) return ITEM_MISSILE;
                for (int k = 0; k < 8; k++) if (g_it[k].held == ITEM_LIGHTNING) return ITEM_MISSILE;
            }
            return i;
        }
        x -= w[i];
    }
    return 1;
}
/* patches.txt 81889CE0: a racer touches a capsule; type = what stands on it */
void items_box(uint32_t racer, uint32_t type) { const int s = seat_of(racer); if (s >= 0) g_it[s].box = (int)type; if (getenv("SR_CAPLOG")) rt_log("[caps] step %u: racer %d touches type %u, held %d", ld32(STEP), s + 1, type, s >= 0 ? g_it[s].held : -1); }
/* patches.txt 81880338: a capsule is made. 12 = 100 rings, 13 = max air stay what they are */
uint32_t items_capsule_type(uint32_t type) {
    if (getenv("SR_CAPLOG")) rt_log("[caps] made: type %u, items %s (mode %u, kind %u)", type, on() ? "on" : "off", ld32(GAME_TOP_MODE), ld32(KIND));
    return type < 12u && on() ? RANDOM_BOX : type;
}
/* patches.txt 81889E98: before the prize: 1 = he has an item instead */
/* who is Super now (by the emeralds on his Running Gear, or on the Chaos Emerald while he has rings) gets the game's own prizes alone; before and after it he gets
 * items as everybody does (user, 2026-12-30) */
static int super_now(uint32_t racer) {
    int emerald_super(uint32_t racer), super_shadow_racer(uint32_t racer);
    return emerald_super(racer) || (ld8(racer + GAME_RACER_GEAR) == GAME_GEAR_CHAOS_EMERALD && ld32(racer + 0xB98u) > 0 && (ld8(racer + GAME_RACER_CHARACTER) == GAME_CHAR_SUPER_SONIC || super_shadow_racer(racer)));
}
int items_take(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0 || g_it[s].box != RANDOM_BOX || g_it[s].held || !on() || (!player(racer) && !cpu_items()) || super_now(racer) || !shoes_race_started()) return 0;
    const int item = pick(racer);
    if (!item) { rt_log("[items] step %u: player %d gets the game's own prize (place %u)", ld32(STEP), s + 1, ld8(racer + 0x102Cu) + 1u); return 0; }
    give(s, item, "capsule");
    g_it[s].mark = ld32(STEP) + 1u;
    return 1;
}
int items_block(uint32_t victim, uint32_t attacker) {
    const int s = seat_of(victim), a = seat_of(attacker);
    const uint32_t step = ld32(STEP);
    int shoes_boost_guard(uint32_t racer), excalibur_look(uint32_t racer);   /* shoes_gear.c, emerald_form.c */
    if (s < 0) return 0;
    if (beyond(s)) return 1;
    /* attacker given = a boost attack (abilities, missiles and spikes give none); the sword is an ability */
    if (a >= 0 && !excalibur_look(attacker) && shoes_boost_guard(victim)) { rt_log("[guard] step %u: racer %d's boost keeps off a hit of racer %d", step, s + 1, a + 1); return 1; }
    if (g_it[s].safe && (int32_t)(step - g_it[s].safe) < 0) return 1;
    if (g_it[s].shield <= 0) return 0;
    rt_log("[items] step %u: racer %d's %s shield takes a hit%s", step, s + 1, k_items[g_it[s].shield].file, a >= 0 ? " and strikes back" : "");
    if (a >= 0 && a != s && g_it[s].shield != ITEM_AQUA) g_it[s].pay = (uint32_t)(a + 1) | (uint32_t)g_it[s].shield << 8;
    g_it[s].safe = step + SAFE_STEPS;
    g_it[s].burst = step + 1u;
    g_it[s].shield = -g_it[s].shield;                      /* kept for the colour of the burst */
    sound(s, SND_BLOCK);
    return 1;
}
int items_guard(uint32_t racer, uint32_t state) {
    const int s = seat_of(racer);
    if (s < 0 || (state != 22u && state != 23u) || !on() || (g_it[s].shield <= 0 && !beyond(s) && !(g_it[s].safe && (int32_t)(ld32(STEP) - g_it[s].safe) < 0))) return 0;
    return items_block(racer, 0);
}
static uint32_t g_hit[8];                                  /* step + 1 */
void items_hit(int by, uint32_t victim) {
    const uint32_t state = ld8(victim + R_STATE);
    if (by >= 0 && by < 8 && seat_of(victim) != by && (state == 22u || state == 23u)) { const int v = seat_of(victim); if (v >= 0) g_it[v].safe = ld32(STEP) + 150u;   /* 2.5 s in which nothing more strikes him */
        g_hit[by] = ld32(STEP) + 1u; rt_log("[items] step %u: HIT! for player %d", ld32(STEP), by + 1); }
}
uint32_t items_hit_since(unsigned seat) { return seat < 8u && g_hit[seat] ? ld32(STEP) + 1u - g_hit[seat] : ~0u; }
int items_shield(uint32_t racer, uint32_t* left, uint32_t* burst) {
    const int s = seat_of(racer);
    if (s < 0) return 0;
    const uint32_t n = ld32(STEP) + 1u - g_it[s].burst;
    *burst = g_it[s].burst && n < BURST_STEPS ? n : ~0u;
    *left = g_it[s].shield > 0 ? g_it[s].until - ld32(STEP) : 0;
    if (g_it[s].shield <= 0 && *burst == ~0u && g_it[s].ghost && (int32_t)(ld32(STEP) - g_it[s].ghost) < 0) { *left = (g_it[s].ghost - ld32(STEP)) * SHIELD_STEPS / GHOST_STEPS; return ITEM_GHOST; }
    return g_it[s].shield > 0 ? g_it[s].shield : *burst != ~0u ? -g_it[s].shield : 0;
}
int items_fx(uint32_t racer, uint32_t* bolt, uint32_t* rocket) {
    const int s = seat_of(racer);
    const uint32_t step = ld32(STEP);
    *bolt = ~0u; *rocket = 0;
    if (s < 0) return 0;
    if (g_it[s].bolt && step + 1u - g_it[s].bolt < 26u) *bolt = step + 1u - g_it[s].bolt;
    if (g_it[s].rocket && (int32_t)(step - g_it[s].rocket) < 0) *rocket = g_it[s].rocket - step;
    return *bolt != ~0u || *rocket;
}
/* What he is turned into while a wisp's power lasts, as in Sonic Colors (user, 2026-12-31: "Rocket didnt transform me into rocket form"): 1 the rocket, 2 the ghost.
 * Only with the form's model beside the game (items/form-<name>.rrwisp); without it he stays himself with the wisp at his shoulder. */
int items_form(uint32_t racer) {
    static int have[2] = {-1, -1};
    const int s = seat_of(racer);
    if (s < 0 || !on()) return 0;
    const uint32_t step = ld32(STEP);
    const int f = g_it[s].rocket && (int32_t)(step - g_it[s].rocket) < 0 ? 1 : g_it[s].ghost && (int32_t)(step - g_it[s].ghost) < 0 ? 2 : 0;
    if (!f) return 0;
    if (have[f - 1] < 0) { FILE* h = fopen(f == 1 ? "items/form-rocket.rrwisp" : "items/form-ghost.rrwisp", "rb"); have[f - 1] = h != NULL; if (h) fclose(h); }
    return have[f - 1] ? f : 0;
}
/* somebody has a shield, or one breaks (chaos_shadow.c draws them) */
int items_seen(void) {
    uint32_t a, b;
    for (int i = 0; i < ITEM_TRAPS; i++) if (g_trap[i].t.kind) return 1;
    for (uint32_t r = GAME_PLAYERS; r < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; r += GAME_PLAYER_SIZE) if (items_shield(r, &a, &b) || items_fx(r, &a, &b)) return 1;
    return 0;
}
int items_magnet_over(uint32_t racer) { const int s = seat_of(racer), was = s >= 0 && g_it[s].drew && g_it[s].shield != ITEM_THUNDER; if (was) g_it[s].drew = 0; return was; }
int items_magnet(uint32_t racer) { const int s = seat_of(racer); return s >= 0 && g_it[s].shield == ITEM_THUNDER; }
int item_held(unsigned seat, uint32_t* since) {
    if (seat >= 8u) return 0;
    *since = ld32(STEP) - g_it[seat].got;
    if (!g_it[seat].held && g_it[seat].shield > 0) { *since = 1000u; return g_it[seat].shield; }   /* his shield: Y again is its move */
    return g_it[seat].held;
}
int item_count(unsigned seat) { return seat < 8u && g_it[seat].held == ITEM_MISSILE ? g_it[seat].shots : 1; }
uint32_t items_rocket_all(uint32_t racer) { const int s = seat_of(racer); return s >= 0 && g_it[s].rocket_all ? g_it[s].rocket_all : ROCKET_STEPS; }
static int partners(int a, int b) { return ld32(KIND) == 300u && a / 2 == b / 2; }   /* Tag Mode */
static float apart(uint32_t a, uint32_t b) { float q = 0; for (uint32_t k = 0; k < 3; k++) { const float x = rf(a + 0x1E4u + 4u * k) - rf(b + 0x1E4u + 4u * k); q += x * x; } return sqrtf(q); }
/* Y again while a shield is on and the slot is empty: its move, and the shield is gone (as each of Sonic 3's shields has one).
 *   flame    a dash: 70 km/h more for a second, whoever is within 7 units is charred
 *   thunder  it strikes everybody within 14 units
 *   aqua     his air is full at once */
static void shield_move(Cpu* c, uint32_t racer, int s) {
    void chaos_shock(Cpu* c, uint32_t victim, uint32_t by);
    const int kind = g_it[s].shield;
    const uint32_t step = ld32(STEP);
    int struck = 0;
    if (kind == ITEM_AQUA) {
        const uint32_t tank = ld32(racer + 0x8DCu + ld8(racer + 0x102Eu) % 3u * 0x38u + 0x1Cu);
        if (!(ld32(racer + 0x9D4u) & 0x400u) && (int32_t)ld32(racer + R_AIR) > 0 && ld32(racer + R_AIR) < tank) st32(racer + R_AIR, tank);
    } else {
        const float reach = kind == ITEM_FLAME ? 7.0f : 14.0f;
        for (uint32_t i = 0; i < 8u && i < ld32(0x8021B8C0u); i++) {
            const uint32_t r = GAME_PLAYERS + i * GAME_PLAYER_SIZE;
            if (r == racer || partners((int)i, s) || ld8(r + R_STATE) != 5u || apart(r, racer) > reach) continue;
            if (kind == ITEM_FLAME) chaos_burn(c, r, racer); else { g_it[i].bolt = step + 1u; chaos_shock(c, r, racer); }
            items_hit(s, r); struck++;
        }
        if (kind == ITEM_FLAME) { g_it[s].dash = step + 60u; g_it[s].dash_to = fminf(300.0f / 216.0f, rf(racer + 0xAACu) + 70.0f / 216.0f); }
    }
    g_it[s].safe = step + SAFE_STEPS;
    g_it[s].burst = step + 1u;
    g_it[s].shield = -kind;
    sound(s, SND_SHIELD + kind - ITEM_FLAME);
    rt_log("[items] step %u: player %d's %s shield makes its move, %d struck", step, s + 1, k_items[kind].file, struck);
}
/* who the Jade Ghost takes an item from: the best placed racer who holds one (as Mario Kart's Boo) */
static int steal_from(int s) {
    int best = -1;
    for (uint32_t i = 0; i < 8u && i < ld32(0x8021B8C0u); i++) {
        const uint32_t r = GAME_PLAYERS + i * GAME_PLAYER_SIZE;
        if ((int)i == s || partners((int)i, s) || !g_it[i].held || ld32(STEP) - g_it[i].got < ROLL_STEPS) continue;
        if (best < 0 || ld8(r + 0x102Cu) < ld8(GAME_PLAYERS + (uint32_t)best * GAME_PLAYER_SIZE + 0x102Cu)) best = (int)i;
    }
    return best;
}
static void use(Cpu* c, uint32_t racer, int s, int back) {
    const int item = g_it[s].held;
    int stolen = -1;
    (void)c;
    if ((item == ITEM_MISSILE || item == ITEM_HOMING) && !missile_item_fire(racer, item == ITEM_HOMING, back)) return;
    if (item == ITEM_MISSILE && --g_it[s].shots > 0) { rt_log("[items] step %u: player %d uses missile, %d left", ld32(STEP), s + 1, g_it[s].shots); return; }
    if (item == ITEM_SWAP) { if (!ahead_of(racer) || g_it[s].drop) return; g_it[s].drop = item; g_it[s].asked = ld32(STEP); }
    if (item == ITEM_LIGHTNING) {                           /* everybody ahead of him: struck when he next rides on the road (items_step) */
        int any = 0;
        for (uint32_t i = 0; i < 8u && i < ld32(0x8021B8C0u); i++) {
            const uint32_t r = GAME_PLAYERS + i * GAME_PLAYER_SIZE;
            if (r == racer || ld8(r + 0x102Cu) >= ld8(racer + 0x102Cu) || (ld32(KIND) == 300u && (int)i / 2 == s / 2)) continue;
            g_it[i].zap = s + 1; g_it[i].zap_at = ld32(STEP); any = 1;
        }
        if (env("SR_ITEM_SELF")) { g_it[s].zap = s + 1; g_it[s].zap_at = ld32(STEP); any = 1; }   /* tests: it strikes him too */
        if (!any) return;                                   /* he leads: he keeps it */
        g_bolt_step = ld32(STEP) + 1u;
        sound(s, SND_LIGHTNING);
    }
    if (item == ITEM_GHOST) { g_it[s].ghost = ld32(STEP) + GHOST_STEPS; sound(s, SND_GHOST); sound(s, SND_WISP); stolen = steal_from(s); }
    if (item == ITEM_ROCKET) {                              /* the game drives him along the course for its time (as it drives a racer who has finished) */
        /* the farther back, the longer (as Mario Kart's Bullet Bill): 3 s for the leader, 25 steps more a place (5.9 s for the last) */
        g_it[s].rocket_all = 180u + 25u * (ld8(racer + 0x102Cu) < 7u ? ld8(racer + 0x102Cu) : 7u);
        g_it[s].rocket = ld32(STEP) + g_it[s].rocket_all;
        memset(g_it[s].ram, 0, sizeof g_it[s].ram);
        if (!ld8(racer + R_CPU)) { g_it[s].cpu = 1; st8(racer + R_CPU, 1); }
        sound(s, SND_ROCKET); sound(s, SND_WISP);
    }
    if (item == ITEM_EGGMAN || item == ITEM_BOMB) { g_it[s].drop = item; g_it[s].back = item == ITEM_EGGMAN || back; }
    g_it[s].held = 0;
    if (stolen >= 0) {                                      /* the ghost takes it: it is in his slot at once */
        rt_log("[items] step %u: player %d's ghost takes %s from racer %d", ld32(STEP), s + 1, k_items[g_it[stolen].held].file, stolen + 1);
        g_it[s].held = g_it[stolen].held; g_it[s].shots = g_it[stolen].shots; g_it[s].got = ld32(STEP) - ROLL_STEPS; g_it[s].cpu_at = ld32(STEP) + 300u;
        g_it[stolen].held = 0;
        sound(s, SND_GET); if (player(GAME_PLAYERS + (uint32_t)stolen * GAME_PLAYER_SIZE)) sound(stolen, SND_END);
    }
    if (item >= ITEM_FLAME && item <= ITEM_AQUA) {
        g_it[s].shield = item;
        g_it[s].until = ld32(STEP) + SHIELD_STEPS;
        g_it[s].burst = 0;
        g_it[s].air = (float)ld32(racer + R_AIR);
        sound(s, SND_SHIELD + item - ITEM_FLAME);
    }
    if (item == ITEM_SPIKES || item == ITEM_SPRING) g_it[s].drop = item;   /* items_step lays it when he is on the road */
    rt_log("[items] step %u: player %d uses %s", ld32(STEP), s + 1, k_items[item].file);
}
const ItemTrap* items_trap(int i) { return i >= 0 && i < ITEM_TRAPS && g_trap[i].t.kind ? &g_trap[i].t : NULL; }
static void lay(uint32_t racer, int s, int kind, float side, int quiet) {
    enum { R_NORMAL = 0x34C };
    int at = 0;
    for (int i = 0; i < ITEM_TRAPS; i++) { if (!g_trap[i].t.kind) { at = i; break; } if ((int32_t)(g_trap[i].t.born - g_trap[at].t.born) < 0) at = i; }
    memset(&g_trap[at], 0, sizeof g_trap[at]);
    ItemTrap* t = &g_trap[at].t;
    float yaw = rf(racer + 0x1F4u), l = 0, along;
    for (int k = 0; k < 3; k++) { t->at[k] = rf(racer + 0x1E4u + 4u * (uint32_t)k); t->up[k] = rf(racer + R_NORMAL + 4u * (uint32_t)k); l += t->up[k] * t->up[k]; }
    l = sqrtf(l);
    if (!(l > 0.5f && l < 2.0f) || !(t->up[1] / l > 0.2f)) { t->up[0] = t->up[2] = 0; t->up[1] = l = 1; }
    for (int k = 0; k < 3; k++) t->up[k] /= l;
    t->go[0] = sinf(yaw); t->go[2] = cosf(yaw);
    along = t->go[0] * t->up[0] + t->go[2] * t->up[2];
    l = 0;
    for (int k = 0; k < 3; k++) { t->go[k] -= along * t->up[k]; l += t->go[k] * t->go[k]; }
    l = sqrtf(l);
    for (int k = 0; k < 3; k++) t->go[k] = l > 0.01f ? t->go[k] / l : (float)(k == 2);
    static int ahead = -1;
    if (ahead < 0) ahead = env("SR_ITEM_AHEAD");
    for (int k = 0; k < 3; k++) t->at[k] += (float)ahead * t->go[k];
    { const float *y = t->up, *z = t->go, x[3] = {y[1] * z[2] - y[2] * z[1], y[2] * z[0] - y[0] * z[2], y[0] * z[1] - y[1] * z[0]}; for (int k = 0; k < 3; k++) t->at[k] += side * x[k]; }
    int thrown = 0;
    if (kind == ITEM_BOMB && !g_it[s].back) {               /* thrown: it comes down on the course ahead of him */
        int chaos_way_point(uint32_t racer, float far, float p[3], float go[3]);
        float p[3], go[3];
        if (chaos_way_point(racer, (float)BOMB_AHEAD, p, go)) { memcpy(t->at, p, sizeof p); thrown = 1; }
    }
    t->kind = kind; t->by = s; t->born = ld32(STEP);
    g_trap[at].away = ahead || thrown ? 0xFFu : 0xFFu & ~(1u << s);
    if (!quiet) sound(s, SND_DROP);
    rt_log("[items] step %u: player %d lays %s at %.0f %.1f %.0f", t->born, s + 1, k_items[kind].file, t->at[0], t->at[1], t->at[2]);
}
/* a bomb goes off: the bombs within its reach go off with it, the other things there are gone */
static void blast(int i, uint32_t step) {
    g_trap[i].t.hit = step + 1u;
    for (int j = 0; j < ITEM_TRAPS; j++) {
        ItemTrap* o = &g_trap[j].t;
        float q = 0;
        if (j == i || !o->kind || (o->kind == ITEM_BOMB && o->hit)) continue;
        for (int k = 0; k < 3; k++) { const float x = o->at[k] - g_trap[i].t.at[k]; q += x * x; }
        if (q > (float)(BOMB_REACH * BOMB_REACH)) continue;
        if (o->kind == ITEM_BOMB) blast(j, step); else memset(&g_trap[j], 0, sizeof g_trap[j]);
    }
}
/* once a step: old ones go */
static void traps_go(uint32_t step) {
    for (int i = 0; i < ITEM_TRAPS; i++) {
        const ItemTrap* t = &g_trap[i].t;
        if (t->kind == ITEM_BOMB && !t->hit && step - t->born > BOMB_FUSE) { blast(i, step); sound(t->by, SND_BOOM); rt_log("[items] step %u: player %d's bomb goes off", step, t->by + 1); }
        if (t->kind && (step - t->born > TRAP_STEPS || (t->hit && step + 1u - t->hit > SPIKES_GO + (t->kind >= ITEM_EGGMAN ? 12u : 0u) && (t->kind == ITEM_SPIKES || t->kind >= ITEM_EGGMAN || g_trap[i].times >= SPRING_TIMES)))) memset(&g_trap[i], 0, sizeof g_trap[i]);
    }
}
void f_818D1AAC(Cpu* c);                                   /* the setter of a racer's state */
/* The game's own jump (state 6, 81870A48): +0xBD8 the steps he rises, +0xBDC what his rise loses each step; its usual 18 steps become 36, four times as high */
static void spring_up(Cpu* c, uint32_t v, int keep) {
    Cpu t = *c;
    st32(v + 0xBD8u, 36u);
    st32(v + 0xBDCu, ld32(0x819C56A0u));
    st32(v + 0xBA8u, ld32(v + 0xBA8u) & 0xFFFF7F7Fu);      /* as at the game's own calls (8186DCE8) */
    st8(v + 0xA03u, ld8(v + 0xA03u) | 8u);
    st8(v + 0x1033u, 0);
    st16(v + 0x9F4u, 0);
    if (!keep) wf(v + 0xAACu, rf(v + 0xAACu) * 0.55f);   /* his own spring is a jump for tricks: he keeps his speed */
    t.r[1] -= 0x200u;
    t.r[3] = v; t.r[4] = 6u;
    f_818D1AAC(&t);
}
/* does he drive into one? */
static void traps_step(Cpu* c, uint32_t racer, int s) {
    const uint32_t step = ld32(STEP);
    if (ld8(racer + R_STATE) != 5u || beyond(s)) return;
    for (int i = 0; i < ITEM_TRAPS; i++) {
        ItemTrap* t = &g_trap[i].t;
        if (!t->kind || ((t->kind == ITEM_SPIKES || t->kind == ITEM_EGGMAN) && t->hit) || (g_trap[i].times >= SPRING_TIMES)) continue;
        float d[3], high = 0, flat = 0;
        for (int k = 0; k < 3; k++) { d[k] = rf(racer + 0x1E4u + 4u * (uint32_t)k) - t->at[k]; high += d[k] * t->up[k]; }
        for (int k = 0; k < 3; k++) { const float x = d[k] - high * t->up[k]; flat += x * x; }
        if (flat > 16.0f) g_trap[i].away |= 1u << s;
        if (t->kind == ITEM_BOMB) {                         /* a rival who touches it sets it off; whoever is near as it goes off is thrown down, but for who threw it */
            const int his = s == t->by || (ld32(KIND) == 300u && s / 2 == t->by / 2);
            if (t->hit) {
                if (his || step + 1u - t->hit > 3u || flat > (float)(BOMB_REACH * BOMB_REACH) || fabsf(high) > 4.0f || g_trap[i].had[s]) continue;
                g_trap[i].had[s] = step;
                rt_log("[items] step %u: racer %d is caught by player %d's bomb", step, s + 1, t->by + 1);
                chaos_crash(c, racer); items_hit(t->by, racer);
                return;
            }
            if (his || flat > 3.0f * 3.0f || fabsf(high) > 2.0f) continue;
            blast(i, step);
            sound(listener(racer) < 45.0f ? s : t->by, SND_BOOM);
            rt_log("[items] step %u: racer %d sets off player %d's bomb", step, s + 1, t->by + 1);
            continue;
        }
        if (flat > 1.45f * 1.45f || fabsf(high) > 1.6f || !(g_trap[i].away >> s & 1u) || (g_trap[i].had[s] && step - g_trap[i].had[s] < 120u)) continue;
        if (ld32(KIND) == 300u && s != t->by && s / 2 == t->by / 2) continue;   /* Tag Mode: not his partner */
        g_trap[i].had[s] = step;
        t->hit = step + 1u;
        g_trap[i].times++;
        rt_log("[items] step %u: racer %d drives into player %d's %s at %.0f km/h", step, s + 1, t->by + 1, k_items[t->kind].file, rf(racer + 0xAACu) * 216.0f);
        /* spikes: whoever it is, if a player is near enough to see it; a spring: also for the one who laid it, wherever he is (user, 2026-12-30) */
        if (listener(racer) < 45.0f || (t->kind == ITEM_SPRING && player(GAME_PLAYERS + (uint32_t)t->by * GAME_PLAYER_SIZE))) sound(s, t->kind == ITEM_SPIKES ? SND_SPIKES : t->kind == ITEM_EGGMAN ? SND_BOOM : SND_SPRING);
        if (t->kind == ITEM_SPIKES || t->kind == ITEM_EGGMAN) {
            const int kept = g_it[s].shield > 0 || (g_it[s].safe && (int32_t)(step - g_it[s].safe) < 0);
            chaos_crash(c, racer); items_hit(t->by, racer);
            if (t->kind == ITEM_EGGMAN && !kept && g_it[s].held) { rt_log("[items] step %u: the Eggman monitor takes racer %d's %s", step, s + 1, k_items[g_it[s].held].file); g_it[s].held = 0; }
        }
        else if (!items_block(racer, 0)) spring_up(c, racer, s == t->by);
        return;
    }
}
/* A computer racer with an item: shields, traps and the ghost when their time has come; what is aimed waits for somebody to aim at,
 * 15 s at most, then it is used or given up. */
static void cpu_use(Cpu* c, uint32_t racer, int s) {
    const int item = g_it[s].held;
    const uint32_t step = ld32(STEP), a = ahead_of(racer);
    const float far = a ? apart(a, racer) : 1e9f, yaw = rf(racer + 0x1F4u);
    const int late = step - g_it[s].got > 900u;
    float on_line = 0;
    int go = 1, back = 0;
    if (a && far > 0.1f) on_line = ((rf(a + 0x1E4u) - rf(racer + 0x1E4u)) * sinf(yaw) + (rf(a + 0x1ECu) - rf(racer + 0x1ECu)) * cosf(yaw)) / far;
    if (item == ITEM_MISSILE) go = (a && far < 45.0f && on_line > 0.95f) || late;
    else if (item == ITEM_HOMING || item == ITEM_SWAP || item == ITEM_LIGHTNING) { go = a != 0; if (!a && late) { g_it[s].held = 0; return; } }
    else if (item == ITEM_ROCKET) go = ld8(racer + 0x102Cu) >= 2u || late;
    else if (item == ITEM_BOMB) { go = (a && far > 12.0f && far < 40.0f && on_line > 0.8f) || late; back = !(a && far < 40.0f); }
    if (!go) { g_it[s].cpu_at = step + 20u; return; }
    use(c, racer, s, back);
    if (g_it[s].held) g_it[s].cpu_at = step + 50u;          /* the next missile, or it could not be used yet */
}
/* patches.txt 818160CC: every racer once a step */
void items_step(Cpu* c, uint32_t racer) {
    if (getenv("SR_CAPLOG")) { static uint32_t f[8]; const int q = seat_of(racer); const uint32_t v = ld32(racer + 0xBA8u) & 0x00200000u; if (q >= 0 && v != f[q]) { f[q] = v; rt_log("[caps] step %u: racer %d mark %s", ld32(STEP), q + 1, v ? "SET" : "clear"); } }
    const int s = seat_of(racer);
    if (s < 0) return;
    if (!shoes_race_started() || !on()) { g_hit[s] = 0; g_bolt_step = 0; memset(&g_it[s], 0, sizeof g_it[s]); memset(g_trap, 0, sizeof g_trap); return; }
    const uint32_t step = ld32(STEP);
    if (!s) traps_go(step);
    /* +0xBA8 bit 0x200000 = "has just taken a capsule": while it is set the game lets every other capsule go to waste. It is set before our item is
     * given and taken off 59 steps later by the prize's own code, which our item skips (user, 2026-12-30: only the first capsule of a race did something) */
    if (g_it[s].mark && step - g_it[s].mark >= 59u) { g_it[s].mark = 0; st32(racer + 0xBA8u, ld32(racer + 0xBA8u) & ~0x00200000u); }
    if (g_it[s].zap) {                                      /* Ivory Lightning: it strikes when he rides on the road */
        const uint32_t by = GAME_PLAYERS + (uint32_t)(g_it[s].zap - 1) * GAME_PLAYER_SIZE;
        if (ld8(racer + R_STATE) == 5u) {
            void chaos_shock(Cpu* c, uint32_t victim, uint32_t by);
            rt_log("[items] step %u: lightning of player %d strikes racer %d (place %u)", step, g_it[s].zap, s + 1, ld8(racer + 0x102Cu) + 1u);
            g_it[s].bolt = step + 1u;
            if (player(racer)) sound(s, SND_LIGHTNING);
            { const int kept = g_it[s].shield > 0 || beyond(s) || (g_it[s].safe && (int32_t)(step - g_it[s].safe) < 0);
              chaos_shock(c, racer, by); items_hit(g_it[s].zap - 1, racer);
              if (!kept && g_it[s].held) { rt_log("[items] step %u: the lightning takes racer %d's %s", step, s + 1, k_items[g_it[s].held].file); g_it[s].held = 0; } }
            g_it[s].zap = 0;
        } else if (step - g_it[s].zap_at > 240u) g_it[s].zap = 0;
    }
    if (g_it[s].rocket) {                                   /* Orange Rocket: full speed while it lasts, then he drives again */
        if ((int32_t)(step - g_it[s].rocket) >= 0) {
            if (g_it[s].cpu && !race_phase_finished()) st8(racer + R_CPU, 0);
            g_it[s].cpu = 0; g_it[s].rocket = 0; g_it[s].safe = step + SAFE_STEPS;
            sound(s, SND_END);
        } else {
            if (ld8(racer + R_STATE) == 5u && rf(racer + 0xAACu) < k_rocket_kmh / 216.0f) wf(racer + 0xAACu, fminf(k_rocket_kmh / 216.0f, rf(racer + 0xAACu) + 0.06f));
            for (uint32_t i = 0; i < 8u && i < ld32(0x8021B8C0u); i++) {   /* whoever is in its way is thrown down (as Mario Kart's Bullet Bill) */
                const uint32_t r = GAME_PLAYERS + i * GAME_PLAYER_SIZE;
                if (r == racer || partners((int)i, s) || ld8(r + R_STATE) != 5u || (g_it[s].ram[i] && step - g_it[s].ram[i] < 150u) || apart(r, racer) > 3.2f) continue;
                g_it[s].ram[i] = step;
                rt_log("[items] step %u: player %d's rocket runs into racer %d", step, s + 1, (int)i + 1);
                chaos_crash(c, r); items_hit(s, r);
            }
        }
    }
    if (g_it[s].dash) {                                     /* a Flame Shield's dash */
        if ((int32_t)(step - g_it[s].dash) >= 0) g_it[s].dash = 0;
        else if (ld8(racer + R_STATE) == 5u && rf(racer + 0xAACu) < g_it[s].dash_to) wf(racer + 0xAACu, fminf(g_it[s].dash_to, rf(racer + 0xAACu) + 0.08f));
    }
    if (g_it[s].drop == ITEM_SWAP) swap_step(c, racer, s);
    else if (g_it[s].drop && ld8(racer + R_STATE) == 5u) {
        if (g_it[s].drop == ITEM_SPIKES) { lay(racer, s, ITEM_SPIKES, -2.7f, 1); lay(racer, s, ITEM_SPIKES, 2.7f, 1); }   /* three across the road */
        lay(racer, s, g_it[s].drop, 0.0f, 0); g_it[s].drop = 0;
    }
    traps_step(c, racer, s);
    missile_item_step(c, racer);
    static int again = -1, at_once, rivals;
    if (again < 0) { again = env("SR_ITEM_GIVE"); at_once = env("SR_ITEM_USE"); rivals = env("SR_ITEM_RIVALS"); }
    if (g_it[s].pay && ld8(racer + R_STATE) >= 5u) {       /* not inside the collision pass that brought the hit */
        const uint32_t by = GAME_PLAYERS + ((g_it[s].pay & 0xFFu) - 1u) * GAME_PLAYER_SIZE;
        if (ld8(by + R_STATE) == 5u) { if (g_it[s].pay >> 8 == ITEM_FLAME) chaos_burn(c, by, racer); else { void chaos_shock(Cpu* c, uint32_t victim, uint32_t by); chaos_shock(c, by, racer); } items_hit(s, by); g_it[s].pay = 0; }
        else if (step - g_it[s].burst > 180u) g_it[s].pay = 0;
    }
    if (g_it[s].shield > 0) {
        if (g_it[s].shield == ITEM_THUNDER) current(racer, s);
        if ((int32_t)(g_it[s].until - step) <= 0) { g_it[s].shield = 0; sound(s, SND_END); }
        else if (g_it[s].shield == ITEM_THUNDER) { g_it[s].drew = 1; lv_magnet_start(c, racer); }
        else if (g_it[s].shield == ITEM_AQUA && !(ld32(racer + 0x9D4u) & 0x400u)) {   /* 40 % of his tank over its time; not for who runs on rings */
            const uint32_t tank = ld32(racer + 0x8DCu + ld8(racer + 0x102Eu) % 3u * 0x38u + 0x1Cu), air = ld32(racer + R_AIR), more = air + tank * 2u / 5u / SHIELD_STEPS;
            if ((int32_t)air > 0 && air < tank) st32(racer + R_AIR, more < tank ? more : tank);
        }
    }
    if (!player(racer)) {
        if (g_it[s].held && cpu_items() && (int32_t)(step - g_it[s].cpu_at) >= 0 && ld8(racer + R_STATE) == 5u && !race_phase_finished()) cpu_use(c, racer, s);
        if (rivals > 0 && rivals <= ITEM_AQUA && g_it[s].shield <= 0 && step - g_it[s].burst > 120u) { g_it[s].shield = rivals; g_it[s].until = step + SHIELD_STEPS; }
        return;
    }
    if (again > 0 && again < ITEMS && s == 0 && !g_it[s].held && g_it[s].shield <= 0 && step - g_it[s].gave > 200u) {   /* SR_ITEM_GIVE2: the two by turns */
        static int second = -1, turn;
        if (second < 0) second = env("SR_ITEM_GIVE2");
        g_it[s].gave = step; give(s, second > 0 && second < ITEMS && (turn++ & 1) ? second : again, "test");
    }
    const int y = (ld32(ld32(racer) + R_PAD_HELD) & PAD_Y) != 0, press = y && !g_it[s].y;
    g_it[s].y = y;
    static int behind = -1;                                 /* SR_ITEM_BACK=1 (tests): always backwards */
    if (behind < 0) behind = env("SR_ITEM_BACK");
    if (g_it[s].held && step - g_it[s].got == ROLL_STEPS) sound(s, SND_GET);   /* the slot has stopped */
    if (g_it[s].held && step - g_it[s].got >= ROLL_STEPS && ((press && !turb_button_prompt((unsigned)s)) || (at_once && step - g_it[s].got > 60u && step - g_it[s].asked > 45u))) {
        g_it[s].asked = g_it[s].held == ITEM_SWAP ? g_it[s].asked : step;
        use(c, racer, s, behind || (int8_t)ld8(ld32(racer) + 0x19u) < -40);
    } else if (!g_it[s].held && g_it[s].shield > 0 && step + SHIELD_STEPS - g_it[s].until > 30u && ((press && !turb_button_prompt((unsigned)s)) || (env("SR_ITEM_MOVE") && step + SHIELD_STEPS - g_it[s].until > (uint32_t)env("SR_ITEM_MOVE")))) shield_move(c, racer, s);
}
