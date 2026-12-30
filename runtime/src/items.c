/* Items: a random capsule gives a player whose slot is empty an item instead of the game's own prize; with a full slot it gives that prize as before. Y uses it.
 * Computer racers get nothing yet. Offline only (it is game state no other machine knows of), not in Time Attack, Survival and missions.
 * The three shields: each takes one hit, whatever it is from (a boost, an ability), within SHIELD_STEPS.
 *   flame    whoever struck is charred          thunder  draws rings in as the game's Magnetic Barrier does; whoever struck crashes
 *   aqua     fills his air slowly               (bubbles, S3's shields; the pictures are its monitors)
 * Stars: for STARS_STEPS nothing stops or hits him, whoever he touches crashes, what a Power type breaks breaks, he is a little faster.
 * Power Sneakers: for SNEAKERS_STEPS far over his top speed, without using air.
 * Tests: SR_ITEM_ONLY=<n> every capsule holds that one; SR_ITEM_GIVE=<n> player 1 gets it again and again; SR_ITEM_USE=1 he uses what he holds at once;
 * SR_ITEM_RIVALS=<n> the computer racers have that shield. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "items.h"
#include "runtime.h"
#include "settings.h"

enum { STEP = 0x8021BB64, KIND = 0x81A16CA0, R_AIR = 0x984, R_CPU = 0xBC, R_STATE = 0x1034, R_PAD_HELD = 8, PAD_Y = 8, RANDOM_BOX = 11,
       SHIELD_STEPS = 1200, STARS_STEPS = 600, SNEAKERS_STEPS = 300, SAFE_STEPS = 75, BURST_STEPS = 26 };
static const struct { const char* file; int weight; } k_items[ITEMS] = {{"", 0}, {"flame", 10}, {"thunder", 10}, {"aqua", 10}, {"stars", 5}, {"sneakers", 11}};
static struct { uint32_t until; } g_run[8][2];   /* [seat][stars, sneakers] */
static uint32_t g_touched[8][8];
static struct { int held, shield, y, box, drew /* rings, by the Magnetic Barrier */; uint32_t got, until, safe, burst, gave, pay; float air; } g_it[8];   /* burst: step + 1; pay: seat + 1 of who struck */
static int g_snd[8];
enum { SND_GET, SND_BLOCK, SND_END, SND_SHIELD /* + item */, SND_STARS = 6, SND_SNEAKERS, SNDS };

int shoes_race_started(void);
int netplay_in_session(void);
int turb_button_prompt(unsigned racer_index);
int voice_bank_effect_load(const char* path, float gain_db, float loop_from, float loop_to);
void voice_bank_sound(int racer, int handle, int on);
void chaos_burn(Cpu* c, uint32_t victim, uint32_t by);     /* chaos_shadow.c */
void chaos_crash(Cpu* c, uint32_t victim);
void lv_magnet_start(Cpu* c, uint32_t racer);              /* game_levels.c */

static int env(const char* n) { const char* e = getenv(n); return e ? atoi(e) : 0; }
static int seat_of(uint32_t r) { const uint32_t d = r - GAME_PLAYERS; return d < 8u * GAME_PLAYER_SIZE && d % GAME_PLAYER_SIZE == 0 ? (int)(d / GAME_PLAYER_SIZE) : -1; }
const char* item_file(int item) { return item > 0 && item < ITEMS ? k_items[item].file : ""; }
static int on(void) {
    const uint32_t kind = ld32(KIND);
    return g_settings.item_capsules && !netplay_in_session() && ld32(GAME_TOP_MODE) != 1u /* Time Attack */ && kind != 400u && kind != 500u && kind != 600u;
}
static int player(uint32_t racer) {
    const uint32_t pad = ld32(racer);
    static int ai = -1;
    if (ai < 0) ai = env("SR_ITEM_GIVE") > 0;              /* tests: also with the game driving */
    return pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + 4u * GAME_PAD_SIZE && (!ld8(racer + R_CPU) || (ai && racer == GAME_PLAYERS));
}
static void sound(int seat, int k) {
    static const struct { const char* file; float db; } f[SNDS] = {{"items/get.wav", -9}, {"items/block.wav", -6}, {"items/end.wav", -12}, {"items/flame.wav", -7}, {"items/thunder.wav", -8}, {"items/aqua.wav", -7}, {"items/stars.wav", -11}, {"items/sneakers.wav", -7}};
    static int tried;
    if (!tried) {
        tried = 1;
        for (int i = 0; i < SNDS; i++) g_snd[i] = voice_bank_effect_load(f[i].file, f[i].db, i == SND_STARS ? 0.001f : 0, i == SND_STARS ? 6.0f : 0);
    }
    if (k >= 0 && k < SNDS && g_snd[k] > 0) voice_bank_sound(seat, g_snd[k], 1);
}
static void give(int s, int item, const char* why) {
    g_it[s].held = item;
    g_it[s].got = ld32(STEP);
    sound(s, SND_GET);
    rt_log("[items] step %u: player %d gets %s (%s)", ld32(STEP), s + 1, k_items[item].file, why);
}
static int pick(uint32_t racer) {
    static int only = -1;
    if (only < 0) only = env("SR_ITEM_ONLY");
    if (only > 0 && only < ITEMS) return only;
    uint32_t x = ld32(STEP) * 2654435761u ^ (racer >> 4) * 40503u, sum = 0;
    x ^= x >> 15; x *= 0x2C1B3C6Du; x ^= x >> 12;
    for (int i = 1; i < ITEMS; i++) sum += (uint32_t)k_items[i].weight;
    x %= sum;
    for (int i = 1; i < ITEMS; i++) { if (x < (uint32_t)k_items[i].weight) return i; x -= (uint32_t)k_items[i].weight; }
    return 1;
}
/* patches.txt 81889CE0: a racer touches a capsule; type = what stands on it */
void items_box(uint32_t racer, uint32_t type) { const int s = seat_of(racer); if (s >= 0) g_it[s].box = (int)type; }
/* patches.txt 81889E98: before the prize: 1 = he has an item instead */
int items_take(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0 || g_it[s].box != RANDOM_BOX || g_it[s].held || !on() || !player(racer) || !shoes_race_started()) return 0;
    give(s, pick(racer), "capsule");
    return 1;
}
int items_timed(uint32_t racer, int item) {
    const int s = seat_of(racer), k = item - ITEM_STARS, left = s >= 0 && k >= 0 && k < 2 ? (int)(g_run[s][k].until - ld32(STEP)) : 0;
    return left > 0 && left <= STARS_STEPS ? left : 0;
}
/* emerald_form.c, at the setter of a racer's state: 1 = the stars let nothing stop him */
int items_guard(uint32_t racer, uint32_t state) { return (state == 22u || state == 23u) && items_timed(racer, ITEM_STARS); }
int items_block(uint32_t victim, uint32_t attacker) {
    if (items_timed(victim, ITEM_STARS)) return 1;
    const int s = seat_of(victim), a = seat_of(attacker);
    const uint32_t step = ld32(STEP);
    if (s < 0) return 0;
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
int items_shield(uint32_t racer, uint32_t* left, uint32_t* burst) {
    const int s = seat_of(racer);
    if (s < 0) return 0;
    const uint32_t n = ld32(STEP) + 1u - g_it[s].burst;
    *burst = g_it[s].burst && n < BURST_STEPS ? n : ~0u;
    *left = g_it[s].shield > 0 ? g_it[s].until - ld32(STEP) : 0;
    return g_it[s].shield > 0 ? g_it[s].shield : *burst != ~0u ? -g_it[s].shield : 0;
}
/* somebody has a shield, or one breaks (chaos_shadow.c draws them) */
int items_seen(void) {
    uint32_t a, b;
    for (uint32_t r = GAME_PLAYERS; r < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; r += GAME_PLAYER_SIZE) if (items_shield(r, &a, &b) || items_timed(r, ITEM_STARS) || items_timed(r, ITEM_SNEAKERS)) return 1;
    return 0;
}
int items_magnet_over(uint32_t racer) { const int s = seat_of(racer), was = s >= 0 && g_it[s].drew && g_it[s].shield != ITEM_THUNDER; if (was) g_it[s].drew = 0; return was; }
int items_magnet(uint32_t racer) { const int s = seat_of(racer); return s >= 0 && g_it[s].shield == ITEM_THUNDER; }
int item_held(unsigned seat, uint32_t* since) {
    if (seat >= 8u) return 0;
    *since = ld32(STEP) - g_it[seat].got;
    return g_it[seat].held;
}
static void use(Cpu* c, uint32_t racer, int s) {
    const int item = g_it[s].held;
    g_it[s].held = 0;
    (void)c;
    if (item >= ITEM_FLAME && item <= ITEM_AQUA) {
        g_it[s].shield = item;
        g_it[s].until = ld32(STEP) + SHIELD_STEPS;
        g_it[s].burst = 0;
        g_it[s].air = (float)ld32(racer + R_AIR);
        sound(s, SND_SHIELD + item - ITEM_FLAME);
    }
    if (item == ITEM_STARS || item == ITEM_SNEAKERS) {
        g_run[s][item - ITEM_STARS].until = ld32(STEP) + (item == ITEM_STARS ? STARS_STEPS : SNEAKERS_STEPS);
        memset(g_touched[s], 0, sizeof g_touched[s]);
        sound(s, item == ITEM_STARS ? SND_STARS : SND_SNEAKERS);
    }
    rt_log("[items] step %u: player %d uses %s", ld32(STEP), s + 1, k_items[item].file);
}
static float rf(uint32_t a) { return u32_as_f32(ld32(a)); }
static void wf(uint32_t a, float v) { uint32_t w; memcpy(&w, &v, 4); st32(a, w); }
/* what the stars and the sneakers do each step */
static void timed_step(Cpu* c, uint32_t racer, int s) {
    enum { R_SPEED = 0xAAC, PAD_LR = 0x600 };
    void voice_bank_sound_keep(int racer, int handle);
    const uint32_t step = ld32(STEP), state = ld8(racer + R_STATE);
    const int stars = items_timed(racer, ITEM_STARS), fast = items_timed(racer, ITEM_SNEAKERS);
    if (stars) {
        if (stars > 20 && g_snd[SND_STARS] > 0) voice_bank_sound_keep(s, g_snd[SND_STARS]);
        for (uint32_t v = GAME_PLAYERS; v < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; v += GAME_PLAYER_SIZE) {
            const int o = seat_of(v);
            float d2 = 0;
            if (v == racer || (uint32_t)o >= ld32(0x8021B8C0u) || ld8(v + R_STATE) != 5u || (ld32(KIND) == 300u && o / 2 == s / 2) || (g_touched[s][o] && step - g_touched[s][o] < 150u)) continue;
            for (uint32_t k = 0; k < 12; k += 4) { const float x = rf(v + 0x1E4u + k) - rf(racer + 0x1E4u + k); d2 += x * x; }
            if (d2 > 3.6f * 3.6f) continue;
            g_touched[s][o] = step;
            chaos_crash(c, v);
            sound(s, SND_BLOCK);
            rt_log("[items] step %u: player %d's stars throw racer %d", step, s + 1, o + 1);
        }
    }
    if ((stars || fast) && state >= 5u && state <= 7u && !(ld32(ld32(racer) + R_PAD_HELD) & PAD_LR)) {   /* L or R: he wants to be slow */
        const float top = rf(racer + 0x8DCu + ld8(racer + 0x102Eu) % 3u * 0x38u + 8u) * (fast ? 1.34f : 1.10f), v = rf(racer + R_SPEED);
        const float left = (float)(fast ? fast : stars), want = left < 60.0f ? top * (0.80f + 0.20f * left / 60.0f) : top;
        if (isfinite(v) && isfinite(top) && v > 60.0f / 216.0f && v < want) wf(racer + R_SPEED, fminf(want, v + (fast ? 2.4f : 1.2f) / 216.0f));
    }
}
/* patches.txt 818160CC: every racer once a step */
void items_step(Cpu* c, uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0) return;
    if (!shoes_race_started() || !on()) { memset(&g_it[s], 0, sizeof g_it[s]); memset(g_run[s], 0, sizeof g_run[s]); return; }
    timed_step(c, racer, s);
    const uint32_t step = ld32(STEP);
    static int again = -1, at_once, rivals;
    if (again < 0) { again = env("SR_ITEM_GIVE"); at_once = env("SR_ITEM_USE"); rivals = env("SR_ITEM_RIVALS"); }
    if (g_it[s].pay && ld8(racer + R_STATE) >= 5u) {       /* not inside the collision pass that brought the hit */
        const uint32_t by = GAME_PLAYERS + ((g_it[s].pay & 0xFFu) - 1u) * GAME_PLAYER_SIZE;
        if (ld8(by + R_STATE) == 5u) { if (g_it[s].pay >> 8 == ITEM_FLAME) chaos_burn(c, by, racer); else chaos_crash(c, by); g_it[s].pay = 0; }
        else if (step - g_it[s].burst > 180u) g_it[s].pay = 0;
    }
    if (g_it[s].shield > 0) {
        if ((int32_t)(g_it[s].until - step) <= 0) { g_it[s].shield = 0; sound(s, SND_END); }
        else if (g_it[s].shield == ITEM_THUNDER) { g_it[s].drew = 1; lv_magnet_start(c, racer); }
        else if (g_it[s].shield == ITEM_AQUA && !(ld32(racer + 0x9D4u) & 0x400u)) {   /* 40 % of his tank over its time; not for who runs on rings */
            const uint32_t tank = ld32(racer + 0x8DCu + ld8(racer + 0x102Eu) % 3u * 0x38u + 0x1Cu), air = ld32(racer + R_AIR), more = air + tank * 2u / 5u / SHIELD_STEPS;
            if ((int32_t)air > 0 && air < tank) st32(racer + R_AIR, more < tank ? more : tank);
        }
    }
    if (!player(racer)) {
        if (rivals > 0 && rivals <= ITEM_AQUA && g_it[s].shield <= 0 && step - g_it[s].burst > 120u) { g_it[s].shield = rivals; g_it[s].until = step + SHIELD_STEPS; }
        return;
    }
    if (again > 0 && again < ITEMS && s == 0 && !g_it[s].held && g_it[s].shield <= 0 && !items_timed(racer, ITEM_STARS) && !items_timed(racer, ITEM_SNEAKERS) && step - g_it[s].gave > 200u) { g_it[s].gave = step; give(s, again, "test"); }
    const int y = (ld32(ld32(racer) + R_PAD_HELD) & PAD_Y) != 0, press = y && !g_it[s].y;
    g_it[s].y = y;
    if (g_it[s].held && ((press && !turb_button_prompt((unsigned)s)) || (at_once && step - g_it[s].got > 60u))) use(c, racer, s);
}
