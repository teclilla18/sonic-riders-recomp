/* Running Gear Sonic's emerald ability (the user's idea, 2026-12-26; docs/notes/super-sonic-flight.md).
 *
 * He carries the seven Chaos Emeralds and is a little weaker for it. With 150 rings Z turns him Super, Z again turns him back:
 * the best stats, all three types' abilities, and nothing on the track can hurt or stop him. Rings are his fuel; another
 * racer's hit does nothing to him but take rings. At 0 rings he turns back by himself. As often as he has the 150 rings
 * (user, 2026-12-27; it was once a race).
 *
 * Excalibur (user, 2026-12-27), his second ability: he carries the sword as himself, at his own strength, and attacks whoever
 * comes near by himself, as the game's Berserker gear does (special flag 0x1000). Hits raise his level, not rings: 3, then 2, and
 * 2 more turn him into Excalibur Sonic. Rings are not counted before that. Then he has 100, they drain as Super Sonic's, and
 * each hit gives 25. At 0 (or Z) he is himself again, at level 1. SR_EXCALIBUR_HITS=0 (test builds): Z changes him at any time.
 *
 * Every number is in k_em below. Decided on game steps from game memory (the racer, its controller struct). What a racer
 * has done is kept here, not in game memory, so it is OFF in online rooms and in replays for now.
 * SR_EMERALDS=1: on, for a player who took "Chaos Emeralds" on the gear card (gear_ability.c). SR_EMERALD_CARRY=1 (tests): every
 * player has them, without the list (2: Excalibur). SR_EMERALDS=2 (tests, pictures): Z works at any time, no rules.
 * SR_EMERALD_RINGS=<n> (tests): that many rings at GO. SR_EMERALD_HIT=<steps after GO> (tests): the next racer hits him. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "runtime.h"
#include "gear_ability.h"
#include "rr_anim.h"
#include "settings.h"
#include "voice_bank.h"

static const struct {
    uint32_t need_rings;                    /* Z works from here */
    float carry_speed; uint32_t carry_air;  /* while carrying: top speed and boost x this; air use in percent */
    float top, boost, drift, off_road;      /* km/h as Super */
    float accel, turn, grip;                /* acceleration and turning x this; the speed kept in a turn */
    uint32_t drain_per_ring;                /* steps a ring lasts */
    uint32_t boost_rings, hit_rings;        /* a boost, another racer's hit */
    uint32_t hit_again;                     /* steps before a hit counts again */
    uint32_t need_hits, back_hits;          /* Excalibur: the hits that change him; those he still needs after turning back */
    float hit_ratio;                        /* each hit's gain in his stats is this times the last one's */
    uint32_t start_rings, hit_gain;         /* his rings as Excalibur, and for each hit */
    float keep;                             /* above his top speed nothing takes more than this in a step (km/h) */
} k_em = {150u, 0.95f, 115u, 210.0f, 300.0f, 130.0f, 150.0f, 1.8f, 1.35f, 0.98f, 24u, 10u, 20u, 90u, 10u, 4u, 1.27f, 100u, 25u, 1.0f};

enum { FORM_NONE, FORM_CARRY, FORM_SUPER };
enum { BLOCKS = 3 * 0x38, R_BLOCKS = 0x8DC, R_CORNER = 0x998, R_RINGS = 0xB98, R_AIR = 0x984, R_SPEED = 0xAAC, R_FLAGS = 0xA28,
       R_TYPES = 0xBD0, R_STATE = 0x1034, F_BOOST = 0x400, PAD_Z = 0x800 /* the game's own held bits */, PAD_LR = 0x600 };
#define SCENE_STEP 0x8021BB64u
typedef struct {
    int kind;              /* ABILITY_EMERALDS, ABILITY_EXCALIBUR or ABILITY_OWN_EMERALDS */
    uint32_t hits;         /* Excalibur: rivals hit so far */
    int slash;             /* the sword attack that shows + 1 (a new one each time), from step slash_at */
    uint32_t slash_at, stood[2][3];  /* his and the rival's place in the scene while it stands still */
    int waited[2];         /* steps the scene has stood still, before the blow and after it */
    int earned, berserk;   /* he has the hits to change; the game's own flag is on */
    int form, before_go, held, boosting, built, half;
    uint32_t start, last, drain, rings, hit_at, types;
    int on_path;
    float speed;
    uint32_t full;         /* the rings he changed with: the boost bar's full length */
    int snd_boost, snd_super, yell;
    uint32_t left;         /* the step he turned back, + 1 */
    uint32_t saved[(BLOCKS + 12) / 4];  /* his own stat blocks and cornering, as built for this race */
} Form;
static Form g_form[8];

int rs_racer_row(uint32_t racer);
int shoes_racer_on(uint32_t racer);
int shoes_race_started(void);
int shoes_countdown_active(void);
int netplay_in_session(void);

static int mode(void) {
    static int m = -1;
    if (m < 0) { const char* e = getenv("SR_EMERALDS"); m = e ? atoi(e) : 0; }
    return m;
}
static int carry_all(void) {
    static int v = -1;
    if (v < 0) { const char* e = getenv("SR_EMERALD_CARRY"); v = e ? atoi(e) : 0; }
    return v;
}
static int any_time(void) {
    static int v = -1;
    if (v < 0) { const char* e = getenv("SR_EXCALIBUR_HITS"); v = e && !atoi(e); }
    return v;
}
int emerald_rules_on(void) {  /* somebody races with them: not a plain Time Attack run */
    for (int i = 0; i < 4; i++) if (ability_on(i) != ABILITY_NONE) return mode() == 1;
    return mode() == 1 && carry_all();
}
static int test_ai(void) {  /* SR_EMERALD_AI=1 (tests): player 1 keeps the ability while the game drives */
    static int v = -1;
    if (v < 0) { const char* e = getenv("SR_EMERALD_AI"); v = e && atoi(e); }
    return v;
}
static int seat_of(uint32_t racer) {
    const uint32_t d = racer - GAME_PLAYERS;
    return d < 8u * GAME_PLAYER_SIZE && d % GAME_PLAYER_SIZE == 0 ? (int)(d / GAME_PLAYER_SIZE) : -1;
}
/* After his finish the game drives him as a computer racer (+0xBC; +0xBD = one from the start): he stays what he is, sword and all
 * (user, 2026-12-27) */
static int finished(uint32_t racer) { return ld8(racer + 0xBCu) && !ld8(racer + 0xBDu) && (!test_ai() || ld8(0x81A16CB4u)); }
int registry_super(int racer);
int emerald_own(uint32_t racer) { return seat_of(racer) >= 0 && registry_super(seat_of(racer)); }  /* an added character with emeralds and a form of its own */
static int may_use(uint32_t racer) {  /* a player's Sonic, or a character with a form of its own, on the Running Gear, offline */
    const uint32_t pad = ld32(racer);
    return mode() > 0 && !netplay_in_session() && shoes_racer_on(racer) && (ld8(racer + GAME_RACER_CHARACTER) == 0 || emerald_own(racer)) &&
           pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + 4u * GAME_PAD_SIZE && (mode() == 2 || !ld8(racer + 0xBCu) || finished(racer) || test_ai());
}
static float rf(uint32_t a) { return u32_as_f32(ld32(a)); }
static void wf(uint32_t a, float v) { uint32_t w; memcpy(&w, &v, 4); st32(a, w); }

static int kind_of(uint32_t racer);
/* Before the countdown Sonic with Excalibur does his change as his intro (the game's animation 86, about 130 steps on the screen): he
 * curls up, bursts open in the armour, lands and swings the sword out (excalibur_burst.py); at the countdown he is himself again (user,
 * 2026-12-27). The steps of the change, -1 = not now. The change runs half as fast again to leave time for the swing. */
static struct { uint32_t start, last; int told; } g_intro[8];
static int intro_scene(uint32_t racer) {
    return seat_of(racer) >= 0 && mode() == 1 && may_use(racer) && kind_of(racer) == ABILITY_EXCALIBUR && !shoes_race_started() && !shoes_countdown_active();
}
int rr_excalibur_intro(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0 || ld32(racer + 0x764u) != 86u || !intro_scene(racer) || !rr_super_flight_ready() || !rr_excalibur_ready() || !rr_excalibur_burst()) return -1;
    const uint32_t step = ld32(SCENE_STEP);
    if (step < 30u) return -1;  /* the countdown's first step still has the animation */
    if (step - g_intro[s].last > 2u) { g_intro[s].start = step; g_intro[s].told = -1; }
    g_intro[s].last = step;
    const int t = (int)(step - g_intro[s].start);
    return t < EMERALD_GOLD * 2 / 3 ? t * 3 / 2 : t + EMERALD_GOLD / 3;
}
/* the game's own line there is not spoken: he says "Now I'll show you" (user, 2026-12-27) */
int excalibur_intro_line(uint32_t racer) { return intro_scene(racer) != 0; }
/* Steps since Super Sonic's transformation started, -1 = he is not Super (pictures: rr_run.c, rr_anim.c). */
int rr_emerald_age(uint32_t racer) {
    const int s = seat_of(racer), intro = rr_excalibur_intro(racer);
    if (intro >= 0) return intro;
    return s < 0 || g_form[s].form != FORM_SUPER || !rr_super_flight_ready() ? -1 : (int)(ld32(SCENE_STEP) - g_form[s].start);
}
static int kind_of(uint32_t racer) {  /* what he took */
    if (emerald_own(racer)) return carry_all() ? ABILITY_OWN_EMERALDS : ability_on_racer(racer);
    return carry_all() == 2 ? ABILITY_EXCALIBUR : carry_all() ? ABILITY_EMERALDS : ability_on_racer(racer);
}
/* 0 = no Excalibur, 1 = he carries the sword, 2 = Excalibur Sonic (pictures) */
int excalibur_look(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0 || mode() != 1 || !may_use(racer) || kind_of(racer) != ABILITY_EXCALIBUR) return 0;
    return g_form[s].form == FORM_SUPER || rr_excalibur_intro(racer) >= 0 ? 2 : 1;
}
int rr_emerald_fly(uint32_t racer) { return rr_excalibur_intro(racer) >= 0 ? 1 << 20 : EMERALD_FLY; }  /* in his intro he holds the sword out until the cut */
/* The sword attack he shows now: 0, 1, 2 by the level he hit at, and the steps since; -1 = none (rr_run.c) */
int excalibur_slash(uint32_t racer, uint32_t* since) {
    const int s = seat_of(racer);
    if (s < 0 || !g_form[s].slash || g_form[s].form != FORM_CARRY) return -1;
    *since = ld32(SCENE_STEP) - g_form[s].slash_at;
    return *since < 120u ? g_form[s].slash - 1 : -1;
}
/* patches.txt 818972C0: a racer's attack has hit another racer */
int excalibur_blue(uint32_t racer);
int rr_slash_count(void);
static void hit_stats(uint32_t racer, const Form* f);
/* any of the mod's attacks but the one before (user, 2026-12-27: "cycle a new random animation") */
static int next_slash(int was, uint32_t step) {
    const uint32_t n = (uint32_t)rr_slash_count(), r = step * 2654435761u >> 12;
    static int only = -1;  /* SR_EXCALIBUR_SLASH=<1..> (tests): always this one */
    if (only < 0) { const char* e = getenv("SR_EXCALIBUR_SLASH"); only = e ? atoi(e) : 0; }
    if (only > 0) return only;
    if (n < 2) return 1;
    return was ? (int)(((uint32_t)was - 1u + 1u + r % (n - 1u)) % n) + 1 : (int)(r % n) + 1;
}
void excalibur_hit(uint32_t attacker) {
    const int s = seat_of(attacker);
    if (s < 0 || !excalibur_look(attacker)) return;
    Form* f = &g_form[s];
    if (f->form == FORM_SUPER) {
        f->rings += k_em.hit_gain;
        st32(attacker + R_RINGS, f->rings);
    } else if (f->form == FORM_CARRY && !f->earned) {
        f->slash = next_slash(f->slash, ld32(SCENE_STEP));
        f->slash_at = ld32(SCENE_STEP);
        f->waited[0] = f->waited[1] = 0;
        if (++f->hits >= k_em.need_hits) f->earned = 1;
        else hit_stats(attacker, f);
    }
    rt_log("[excalibur] step %u: player %d hits a rival: %u left, attack %d, rings %u, top %.0f, boost %.0f%s", ld32(SCENE_STEP), s + 1, k_em.need_hits - f->hits, f->slash,
           ld32(attacker + R_RINGS), rf(attacker + R_BLOCKS + 8) * 216.0f, rf(attacker + R_BLOCKS + 0x34) * 216.0f, f->earned ? ", changes" : "");
}
int rr_slash_waits(int c, int after);
/* patches.txt 818917E4: the attack scene (state 21) has done its step. Its counter (+0x8D9, 0 to 55; the blow falls at 26) and the frame
 * of the game's own animation (+0x770, and +0x8A4 against its length) stand still for a while before the blow and after it, for a combo longer than the scene. */
void excalibur_scene_step(uint32_t racer) {
    const int s = seat_of(racer), n = (int)ld8(racer + 0x8D9u);
    uint32_t since = 0;
    if (s < 0 || excalibur_slash(racer, &since) < 0) return;
    Form* f = &g_form[s];
    const int after = n >= 44;
    if (n == 13 || n == 44) {
        /* the scene ends when the rival's stagger (state 22, +0xF3C) does: it waits with him */
        const uint32_t who[2] = {racer, ld32(racer + 0xF3Cu)};
        const int two = who[1] >= GAME_PLAYERS && who[1] < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE && ld8(who[1] + R_STATE) == 22u ? 2 : 1;
        if (!f->waited[after])
            for (int k = 0; k < two; k++) { f->stood[k][0] = ld32(who[k] + 0x770u); f->stood[k][1] = ld32(who[k] + 0x8A4u); f->stood[k][2] = ld8(who[k] + 0x8D9u); }
        if (f->waited[after] < rr_slash_waits(f->slash - 1, after)) {
            f->waited[after]++;
            for (int k = 0; k < two; k++) {
                st32(who[k] + 0x770u, f->stood[k][0]);
                st32(who[k] + 0x8A4u, f->stood[k][1]);
                st8(who[k] + 0x8D9u, (uint8_t)(k ? f->stood[k][2] : (uint32_t)n - 1u));
            }
        }
    }
}
uint32_t emerald_ring_capsule(uint32_t racer, uint32_t flags) {
    const int s = seat_of(racer), on = s >= 0 && mode() == 1 && may_use(racer) && kind_of(racer) != ABILITY_NONE;
    if (getenv("SR_CAPLOG") && s == 0) rt_log("[caps] step %u: player 1 takes a random capsule: %s", ld32(SCENE_STEP), on || (flags & 0x400u) ? "rings" : "air");
    return on ? flags | 0x400u : flags;
}
/* A rival's attack has hit him: one hit more to go (user, 2026-12-27) */
void excalibur_struck(uint32_t victim) {
    if (excalibur_blue(victim) && g_form[seat_of(victim)].hits && !g_form[seat_of(victim)].earned) {
        const uint32_t got = --g_form[seat_of(victim)].hits;
        hit_stats(victim, &g_form[seat_of(victim)]);
        rt_log("[excalibur] step %u: player %d is hit: %u left", ld32(SCENE_STEP), seat_of(victim) + 1, k_em.need_hits - got);
    }
}
int excalibur_no_spin(uint32_t racer, uint32_t id) { return id == 0xA9011E00u && excalibur_look(racer) != 0; }
/* Before the race the seven emeralds circle him while he does his move; as the countdown starts they go into him (user,
 * 2026-12-26). 0..255 = how far they have gone in, -1 = not drawn. Picture only, asked while drawing. */
int emerald_circle(uint32_t racer) {
    enum { CLOSE_STEPS = 45 };
    static uint32_t from[8], last[8];
    static uint8_t closing[8];
    const int s = seat_of(racer);
    if (s < 0 || mode() != 1 || shoes_race_started() || !may_use(racer) || g_form[s].form == FORM_SUPER) return -1;
    if (kind_of(racer) != ABILITY_EMERALDS && kind_of(racer) != ABILITY_OWN_EMERALDS) return -1;
    const uint32_t step = ld32(SCENE_STEP);
    if (!shoes_countdown_active()) { closing[s] = 0; return 0; }
    if (!closing[s] || step < last[s]) { closing[s] = 1; from[s] = step; }
    last[s] = step;
    const uint32_t t = step - from[s];
    return t >= CLOSE_STEPS ? -1 : (int)(255u * t / CLOSE_STEPS);
}
int emerald_super(uint32_t racer) {  /* 1 = Super by this ability */
    const int s = seat_of(racer);
    return s >= 0 && g_form[s].form == FORM_SUPER;
}
/* 1 = Super by this ability: no level-up sound and effects, no LEVEL DOWN (user, 2026-12-27). The game's own Super Sonic keeps his. A level
 * panel still open (LEVEL DOWN) is told to close, as the skipped branch does (81836144-81836160): its count towards the lower
 * level never ended once the level had gone up, and the game stood still. */
int emerald_quiet_level(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0) return 0;
    /* Excalibur's rings running out are no lost level: quiet for two seconds after he turned back too (user, 2026-12-27) */
    const int just_back = g_form[s].form == FORM_CARRY && g_form[s].kind == ABILITY_EXCALIBUR && g_form[s].left && ld32(SCENE_STEP) + 1u - g_form[s].left < 120u;
    if (g_form[s].form != FORM_SUPER && !just_back) return 0;
    const uint32_t seat = ld8(racer + 0x1029u), panel = seat < 8u ? ld32(0x81A16BC0u + 0xC4u + 4u * seat) : 0u;
    if ((panel & 0xC0000000u) == 0x80000000u && ld8(panel + 0x14u)) {
        const uint32_t work = ld32(panel + 0x10u);
        st8(panel + 0x14u, 0);
        if ((work & 0xC0000000u) == 0x80000000u) st8(work + 0x0Eu, 1);
    }
    return 1;
}
/* Steps since he turned back, -1 = not lately (picture: a ring of light, rr_anim.c) */
int emerald_left_age(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0 || !g_form[s].left || g_form[s].form == FORM_SUPER) return -1;
    const uint32_t age = ld32(SCENE_STEP) + 1u - g_form[s].left;
    return age < 30u ? (int)age : -1;
}
static int ready(uint32_t racer, const Form* f) {  /* he may change now */
    return f->kind == ABILITY_EXCALIBUR ? any_time() : ld32(racer + R_RINGS) >= k_em.need_rings;
}
/* 1 = the Z button shows: he may change */
int emerald_prompt(unsigned seat) {
    int chaos_prompt(unsigned seat);  /* chaos_shadow.c: Shadow's Z */
    if (chaos_prompt(seat)) return 1;
    int extra_stages_converted(void);
    if (seat >= 8 || mode() != 1 || g_form[seat].form != FORM_CARRY || !shoes_race_started() || extra_stages_converted()) return 0;
    return ready(GAME_PLAYERS + seat * GAME_PLAYER_SIZE, &g_form[seat]);
}

/* The boost bar (shoes_gear.c shoes_boost_meter): how much of his time as Super is left, 0..1; -1 = not Super */
float emerald_meter(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0 || g_form[s].form != FORM_SUPER) return -1.0f;
    if (mode() == 2 || !g_form[s].full) return 1.0f;
    const float v = (float)ld32(racer + R_RINGS) / (float)g_form[s].full;
    return v > 1.0f ? 1.0f : v;
}

/* His sounds (super-sonic/<name>.wav, tools/super_flight/effects.py), laid over the game's own on this device only. */
enum { SND_GATHER, SND_CHANGE, SND_AURA, SND_BOOST, SND_BOOM, SND_LOOP, SND_GUARD, SND_VOICE, SND_YELL, SNDS };
enum { YELL_STEPS = 105 };
static int snd(int k) {
    static const struct { const char* name; float db, from, to; } k_snd[SNDS] = {
        {"gather", -8.0f, 0, 0}, {"change", -5.0f, 0, 0}, {"aura", -19.0f, 0.001f, 2.925f}, {"boost-start", -12.0f, 0, 0},
        {"boost-boom", -9.0f, 0, 0}, {"boost-loop", -8.0f, 0.777f, 2.602f}, {"guard", -8.0f, 0, 0}, {"voice", -5.0f, 0, 0}, {"charge", -5.0f, 0, 0}};
    static int h[SNDS], tried;
    if (!tried) {
        tried = 1;
        int n = 0;
        for (int i = 0; i < SNDS; i++) {
            char path[96];
            snprintf(path, sizeof path, "super-sonic/%s.wav", k_snd[i].name);
            n += (h[i] = i >= SND_VOICE ? voice_bank_sound_load(path, k_snd[i].db)  /* on the voice volume */
                                        : voice_bank_effect_load(path, k_snd[i].db, k_snd[i].from, k_snd[i].to)) > 0;
        }
        rt_log("[emeralds] %d of %d sounds loaded", n, SNDS);
    }
    return h[k];
}
static void intro_sounds(uint32_t racer, int s) {  /* once a step (emerald_step) or a picture (rr_run.c), whichever comes */
    static int line, tried;
    if (!tried) { tried = 1; line = voice_bank_sound_load("excalibur/intro-voice.wav", -5.0f); }
    const int age = rr_excalibur_intro(racer), was = g_intro[s].told;
    if (age < 0) {
        if (was >= 0) { voice_bank_sound(s, line, 0); g_intro[s].told = -1; }  /* skipped with a button */
        return;
    }
    if (age <= was) return;
    if (was < 0) {
        voice_bank_sound(s, snd(SND_GATHER), 1); voice_bank_sound(s, line, 1);
        rt_log("[excalibur] step %u: player %d changes in his intro", ld32(SCENE_STEP), s + 1);
    }
    if (was < EMERALD_GOLD - 6 && age >= EMERALD_GOLD - 6) voice_bank_sound(s, snd(SND_CHANGE), 1);
    if (was < EXCALIBUR_BURST && age >= EXCALIBUR_BURST) { voice_bank_sound(s, snd(SND_BOOST), 1); voice_bank_sound(s, snd(SND_BOOM), 1); }
    g_intro[s].told = age;
}
void excalibur_intro_tick(uint32_t racer) { const int s = seat_of(racer); if (s >= 0 && mode() == 1) intro_sounds(racer, s); }
static void sounds(uint32_t racer, Form* f, int s) {
    if (f->form != FORM_SUPER) {
        if (f->snd_boost) voice_bank_sound(s, snd(SND_LOOP), 0);
        if (f->snd_super) voice_bank_sound(s, snd(SND_VOICE), 0);  /* he turned back while still shouting */
        if (f->snd_super && f->yell > YELL_STEPS) voice_bank_sound(s, snd(SND_YELL), 0);
        f->snd_boost = f->snd_super = f->yell = 0;
        return;
    }
    const uint32_t age = ld32(SCENE_STEP) - f->start;
    const int own = f->kind == ABILITY_OWN_EMERALDS || emerald_own(racer);  /* never Sonic's voice; its boost has its own sound */
    f->snd_super = !own;
    if (age == 0) { voice_bank_sound(s, snd(SND_GATHER), 1); if (!own) voice_bank_sound(s, snd(SND_VOICE), 1); }
    if (age == EMERALD_GOLD - 6) voice_bank_sound(s, snd(SND_CHANGE), 1);
    if (age < EMERALD_GOLD) return;
    voice_bank_sound_keep(s, snd(SND_AURA));
    if (own) return;
    const int boost = (ld32(racer + R_FLAGS) & F_BOOST) != 0;
    if (boost && !f->snd_boost) { voice_bank_sound(s, snd(SND_BOOST), 1); voice_bank_sound(s, snd(SND_BOOM), 1); voice_bank_sound(s, snd(SND_LOOP), 1); }
    if (boost) voice_bank_sound_keep(s, snd(SND_LOOP));
    else if (f->snd_boost) voice_bank_sound(s, snd(SND_LOOP), 0);
    f->snd_boost = boost;
    /* the boost button held for 1.75 seconds in a boost: his yell, once a hold (user, 2026-12-27) */
    const int holds = f->kind == ABILITY_EMERALDS && !finished(racer) && (ld32(ld32(racer) + 8u) & 6u) && (boost || f->yell);
    f->yell = holds ? f->yell + 1 : 0;
    if (f->yell == YELL_STEPS) {
        voice_bank_sound(s, snd(SND_YELL), 1);
        rt_log("[emeralds] step %u: player %d yells in his boost", ld32(SCENE_STEP), s + 1);
    }
}

/* The end of the game's stat constructor (shoes_gear.c rs_stats_built, after the Running Gear's own percentages). */
void emerald_stats_built(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0) return;
    Form* f = &g_form[s];
    if (mode() != 1 || !may_use(racer)) { f->built = 0; return; }
    for (unsigned i = 0; i < BLOCKS / 4; i++) f->saved[i] = ld32(racer + R_BLOCKS + 4 * i);
    for (unsigned i = 0; i < 3; i++) f->saved[BLOCKS / 4 + i] = ld32(racer + R_CORNER + 4 * i);
    f->built = 1;
}
/* His top speed and boost (km/h) as Super; Excalibur Sonic has at least what Lv. 5 would give him (Lv. 3 x 215/180 and x 1.2, as in
 * game_levels.c), as the last hits before bring him to Lv. 4 (user, 2026-12-27) */
static float super_top(const Form* f) {
    return f->kind == ABILITY_EXCALIBUR ? fmaxf(k_em.top, u32_as_f32(f->saved[(2 * 0x38 + 8) / 4]) * 216.0f * 215.0f / 180.0f) : k_em.top;
}
static float super_boost(const Form* f) {
    return f->kind == ABILITY_EXCALIBUR ? fmaxf(k_em.boost, u32_as_f32(f->saved[(2 * 0x38 + 0x34) / 4]) * 216.0f * 1.2f) : k_em.boost;
}
static void stats(uint32_t racer, Form* f, int form) {
    if (!f->built) return;
    for (unsigned i = 0; i < BLOCKS / 4; i++) st32(racer + R_BLOCKS + 4 * i, f->saved[i]);
    for (unsigned i = 0; i < 3; i++) st32(racer + R_CORNER + 4 * i, f->saved[BLOCKS / 4 + i]);
    for (unsigned lv = 0; lv < 3; lv++) {
        const uint32_t b = racer + R_BLOCKS + lv * 0x38u, best = racer + R_BLOCKS + 2 * 0x38u;
        if (form == FORM_CARRY && f->kind == ABILITY_EXCALIBUR) break;  /* the sword weighs nothing */
        if (form == FORM_CARRY) {  /* the last speed step (+0x08) is the top speed; +0x34 the boost */
            for (unsigned k = 0; k < 3; k++) wf(b + 4 * k, rf(b + 4 * k) * k_em.carry_speed);
            wf(b + 0x34u, rf(b + 0x34u) * k_em.carry_speed);
            st32(b + 0x20u, ld32(b + 0x20u) * k_em.carry_air / 100u);
            st32(b + 0x24u, ld32(b + 0x24u) * k_em.carry_air / 100u);
            st32(b + 0x28u, ld32(b + 0x28u) * k_em.carry_air / 100u);
        } else if (form == FORM_SUPER) {
            const float up = super_top(f) / 216.0f / rf(best + 8u);
            for (unsigned k = 0; k < 3; k++) {
                wf(b + 4 * k, u32_as_f32(f->saved[(2 * 0x38 + 4 * k) / 4]) * up);
                float a = 0;  /* the best of his three levels, and more */
                for (unsigned l = 0; l < 3; l++) a = fmaxf(a, u32_as_f32(f->saved[(l * 0x38 + 0x0C + 4 * k) / 4]));
                wf(b + 0x0Cu + 4 * k, a * k_em.accel);
            }
            wf(b + 0x18u, k_em.off_road / 216.0f);
            wf(b + 0x30u, k_em.drift / 216.0f);
            wf(b + 0x34u, super_boost(f) / 216.0f);
        }
    }
    if (form == FORM_SUPER) {
        wf(racer + R_CORNER, fmaxf(rf(racer + R_CORNER), k_em.grip));
        wf(racer + R_CORNER + 4, rf(racer + R_CORNER + 4) * k_em.turn);
        wf(racer + R_CORNER + 8, rf(racer + R_CORNER + 8) * k_em.turn);
    }
}
/* Blue Sonic with Excalibur: every hit makes him stronger, a little at first and more each time, from his Lv. 1 to what Lv. 4 is
 * (game_levels.c: Lv. 3 and more top speed, drift and boost). The game itself keeps him at Lv. 1, so nothing of a level-up shows or
 * sounds (user, 2026-12-27). */
static void hit_stats(uint32_t racer, const Form* f) {
    if (!f->built) return;
    const float q = k_em.hit_ratio, last = (float)(k_em.need_hits - 1u);
    const float t = fminf(1.0f, (powf(q, (float)f->hits) - 1.0f) / (powf(q, last) - 1.0f));
    const uint32_t tank = ld32(racer + R_BLOCKS + 0x1Cu);
    for (unsigned o = 0; o < 0x38u; o += 4) {
        const uint32_t one = f->saved[o / 4], three = f->saved[(2 * 0x38 + o) / 4];
        uint32_t now;
        if (o >= 0x1Cu && o < 0x30u) now = (uint32_t)((float)one + ((float)three - (float)one) * t + 0.5f);  /* air: tank and costs */
        else {
            const float more = o == 0x08u ? 200.0f / 180.0f : o == 0x30u || o == 0x34u ? 1.10f : 1.0f;
            const float a = u32_as_f32(one), b = u32_as_f32(three) * more, v = a + (b - a) * t;
            memcpy(&now, &v, 4);
        }
        for (unsigned l = 0; l < 3; l++) st32(racer + R_BLOCKS + l * 0x38u + o, now);
    }
    /* the air he has grows and shrinks with its tank */
    const uint32_t full = ld32(racer + R_BLOCKS + 0x1Cu);
    if (tank && full != tank) st32(racer + R_AIR, (uint32_t)((double)ld32(racer + R_AIR) * full / tank));
}
static void change(uint32_t racer, Form* f, int s, int form) {
    const int back = f->form == FORM_SUPER;
    if (form == FORM_SUPER) {
        f->types = ld32(racer + R_TYPES);
        st32(racer + R_TYPES, f->types | 7u);  /* 1 speed (rails), 2 fly (ramps), 4 power (smashes) */
        f->start = ld32(SCENE_STEP);
        f->drain = 0;
        if (f->kind == ABILITY_EXCALIBUR) st32(racer + R_RINGS, k_em.start_rings);
        f->full = ld32(racer + R_RINGS);
    } else if (f->form == FORM_SUPER) {
        st32(racer + R_TYPES, f->types);
        f->left = ld32(SCENE_STEP) + 1u;
    }
    f->form = form;
    f->hits = back && f->kind == ABILITY_EXCALIBUR ? k_em.need_hits - k_em.back_hits : 0;
    f->slash = 0;
    f->earned = 0;
    stats(racer, f, form);
    if (form == FORM_CARRY && f->kind == ABILITY_EXCALIBUR) hit_stats(racer, f);
    static const char* const name[3] = {"off", "carries", "is Super"};
    rt_log("[emeralds] step %u: player %d %s (rings %u, top %.0f, boost %.0f km/h, turning %.4f / %.4f, grip %.2f, types %X)", ld32(SCENE_STEP), s + 1,
           name[form], ld32(racer + R_RINGS), rf(racer + R_BLOCKS + 8) * 216.0f, rf(racer + R_BLOCKS + 0x34) * 216.0f,
           rf(racer + R_CORNER + 4), rf(racer + R_CORNER + 8), rf(racer + R_CORNER), ld32(racer + R_TYPES));
}
static uint32_t take(uint32_t racer, uint32_t n) {
    const uint32_t r = ld32(racer + R_RINGS), left = r > n ? r - n : 0;
    st32(racer + R_RINGS, left);
    return left;
}

/* patches.txt 818D1AAC (before): the game puts a racer into another state. 1 = not Super Sonic: 22 is the knockdown by another
 * racer's hit, 23 a crash into something on the track. The hit takes rings, the crash nothing. */
int emerald_guard(uint32_t racer, uint32_t state) {
    const int s = seat_of(racer);
    if ((state != 22u && state != 23u) || s < 0 || g_form[s].form != FORM_SUPER || mode() != 1) return 0;
    Form* f = &g_form[s];
    const uint32_t step = ld32(SCENE_STEP);
    if (state == 22u && step - f->start > (uint32_t)rr_emerald_fly(racer) && step - f->hit_at > k_em.hit_again) {
        f->hit_at = step;
        f->rings = take(racer, k_em.hit_rings);
        voice_bank_sound(s, snd(SND_GUARD), 1);
        rt_log("[emeralds] step %u: player %d is hit by a racer: %u left", step, s + 1, f->rings);
    } else if (state == 23u) rt_log("[emeralds] step %u: player %d goes on through what would have stopped him", step, s + 1);
    return 1;
}

void f_81896E54(Cpu* c);  /* the boost attack: r3 attacker, r4 rival, r5 1 */
static void test_hit(Cpu* c, uint32_t racer, uint32_t since_go) {
    static int at = -1;
    if (at < 0) { const char* e = getenv("SR_EMERALD_HIT"); at = e ? atoi(e) : 0; }
    if (!at || racer != GAME_PLAYERS || since_go != (uint32_t)at) return;
    Cpu t = *c;
    t.r[1] -= 0x200u;
    t.r[3] = GAME_PLAYERS + GAME_PLAYER_SIZE; t.r[4] = racer; t.r[5] = 1;
    f_81896E54(&t);
    rt_log("[emeralds] test: racer 2 hits player 1: state %u, rings %u", ld8(racer + R_STATE), ld32(racer + R_RINGS));
}

static void form_step(Cpu* c, uint32_t racer, int s, Form* f);
/* patches.txt 818160CC: every racer once per step, after the step has spent and gained air and rings */
void emerald_step(Cpu* c, uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0 || !mode()) return;
    form_step(c, racer, s, &g_form[s]);
    sounds(racer, &g_form[s], s);
    intro_sounds(racer, s);
}
/* Nothing takes his speed, so against a wall he met head-on he stayed pinned at full speed, and the stick could not turn him
 * away (user, 2026-12-26). When he drives but gets nowhere he turns along the wall: to the side the stick is held, else to
 * the side he slips to, else back towards where he was going before; on until he moves again.
 * Racer +0x1E4 position, +0x1F4 heading (0 = +z, a quarter turn = +x). */
static void off_the_wall(uint32_t racer, int s, float v) {
    static struct { float at[3], go[3], was; int side, blocked; uint32_t step; } w[8];
    enum { R_POS = 0x1E4, R_YAW = 0x1F4 };
    const uint32_t step = ld32(SCENE_STEP);
    const float yaw = rf(racer + R_YAW), hx = sinf(yaw), hz = cosf(yaw);
    float d[3], far = 0;
    for (int k = 0; k < 3; k++) {
        const float p = rf(racer + R_POS + 4u * (uint32_t)k);
        d[k] = p - w[s].at[k];
        w[s].at[k] = p;
        far += d[k] * d[k];
    }
    if (step - w[s].step != 1u || !(far < 25.0f) || !(v > 60.0f / 216.0f) || !isfinite(yaw)) {  /* new here: as if he moved freely */
        w[s].step = step;
        w[s].go[0] = hx * v; w[s].go[1] = 0; w[s].go[2] = hz * v;
        w[s].was = yaw;
        w[s].side = w[s].blocked = 0;
        return;
    }
    w[s].step = step;
    for (int k = 0; k < 3; k++) w[s].go[k] += (d[k] - w[s].go[k]) * 0.15f;
    const float* g = w[s].go;
    if (sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]) > 0.5f * v) {
        w[s].side = w[s].blocked = 0;
        w[s].was += sinf(yaw - w[s].was) * 0.02f;  /* where he has been heading, slowly */
        return;
    }
    if (!w[s].side) {
        const int stick = (int8_t)ld8(ld32(racer) + 0x18u);
        const float slip = g[0] * hz - g[2] * hx, back = sinf(w[s].was - yaw);  /* + = towards a larger heading */
        w[s].side = stick > 30 ? -1 : stick < -30 ? 1 : fabsf(slip) > 0.12f * v ? (slip > 0 ? 1 : -1) : back < 0 ? -1 : 1;
        rt_log("[emeralds] step %u: player %d turns off a wall to the %s", step, s + 1, w[s].side < 0 ? "right" : "left");
    }
    w[s].blocked++;
    wf(racer + R_YAW, yaw + (float)w[s].side * 0.065f);
}
/* SR_EXCALIBUR_RIVAL=<steps> (tests): every that many steps one of the others is put on the road just ahead of player 1 */
static void test_rival(uint32_t racer, uint32_t since) {
    static int every = -1;
    if (every < 0) { const char* e = getenv("SR_EXCALIBUR_RIVAL"); every = e ? atoi(e) : 0; }
    if (every <= 0 || since < 60u || since % (uint32_t)every || ld8(racer + R_STATE) != 5u) return;
    const uint32_t other = racer + GAME_PLAYER_SIZE * (1u + since / (uint32_t)every % 7u);
    if (ld8(other + R_STATE) != 5u) return;
    const float yaw = rf(racer + 0x1F4u);
    wf(other + 0x1E4u, rf(racer + 0x1E4u) + 5.0f * sinf(yaw));
    wf(other + 0x1E8u, rf(racer + 0x1E8u) + 0.2f);
    wf(other + 0x1ECu, rf(racer + 0x1ECu) + 5.0f * cosf(yaw));
    wf(other + 0x1F4u, yaw);
    wf(other + R_SPEED, 0.75f * rf(racer + R_SPEED));
}
/* His attack is always on, so he struck every rival first and nobody could hit him: a rival who comes at him in a boost has the first
 * blow, unless he boosts too (user, 2026-12-27: "still attackable") */
int excalibur_yields(uint32_t racer) {
    if (ld32(racer + R_FLAGS) & F_BOOST) return 0;
    for (uint32_t v = GAME_PLAYERS; v < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; v += GAME_PLAYER_SIZE) {
        if (v == racer || ld8(v + R_STATE) != 5 || !(ld32(v + R_FLAGS) & F_BOOST)) continue;
        float d2 = 0;
        for (uint32_t k = 0; k < 3; k++) { const float x = rf(v + 0x1E4u + 4 * k) - rf(racer + 0x1E4u + 4 * k); d2 += x * x; }
        if (d2 < 10.0f * 10.0f) return 1;
    }
    return 0;
}
/* Sonic with Excalibur, once a step. The game raises and lowers the level by the rings (30, 60), with its own show: he has the
 * none until he changes, and what he picks up is gone the same step. */
static void excalibur_step(uint32_t racer, Form* f, int started) {
    enum { R_SPECIAL = 0x9D4, BERSERK = 0x1000 };
    const int blue = f->form == FORM_CARRY;
    if (blue) st32(racer + R_RINGS, 0);
    if (blue && started && !excalibur_yields(racer)) { st32(racer + R_SPECIAL, ld32(racer + R_SPECIAL) | BERSERK); f->berserk = 1; }
    else if (f->berserk) { st32(racer + R_SPECIAL, ld32(racer + R_SPECIAL) & ~(uint32_t)BERSERK); f->berserk = 0; }
}
/* The race screen (patches.txt, fn 8183172C): hits in the ring counter, the hits this level needs after it, and as Excalibur the
 * rings alone, without a level. */
int excalibur_blue(uint32_t racer) {
    const int s = seat_of(racer);
    return s >= 0 && g_form[s].kind == ABILITY_EXCALIBUR && g_form[s].form == FORM_CARRY && !finished(racer) && excalibur_look(racer) == 1;
}
int excalibur_changed(uint32_t racer) { return excalibur_look(racer) == 2; }
int excalibur_hits_left(uint32_t racer) { return excalibur_blue(racer) ? (int)(k_em.need_hits - g_form[seat_of(racer)].hits) : 0; }
uint32_t excalibur_hud_count(uint32_t racer, uint32_t rings) { return excalibur_blue(racer) ? (uint32_t)excalibur_hits_left(racer) : rings; }
uint32_t excalibur_hud_shown(uint32_t racer, uint32_t shown) { return excalibur_blue(racer) && !shoes_race_started() ? (uint32_t)excalibur_hits_left(racer) : shown; }  /* the game counts up from 0 at GO */
uint32_t excalibur_hud_level(uint32_t racer, uint32_t level) { return excalibur_look(racer) ? 2u : level; }  /* no "/030" */
uint32_t excalibur_hud_drop(uint32_t racer) { return excalibur_blue(racer) ? 20u : 0u; }  /* the number close to its words (user, 2026-12-27) */
int excalibur_hud_no_level(uint32_t racer) { return excalibur_look(racer) != 0; }
static void form_step(Cpu* c, uint32_t racer, int s, Form* f) {
    const uint32_t step = ld32(SCENE_STEP), state = ld8(racer + R_STATE);
    const int started = shoes_race_started();
    if (step - f->last > 60u) {
        /* the step counter starts again from the intro to the countdown (he stays as he is) and in another race (he does not) */
        if (f->form == FORM_SUPER && f->before_go && !started) f->start = step - 2u * EXCALIBUR_FLY;
        else if (!(f->form != FORM_NONE && finished(racer))) f->form = FORM_NONE;
    }
    f->last = step;
    if (may_use(racer) && finished(racer) && f->form != FORM_NONE) {
        if (f->berserk) { st32(racer + 0x9D4u, ld32(racer + 0x9D4u) & ~0x1000u); f->berserk = 0; }
        return;  /* no attack, no drain, no way back */
    }
    if (!may_use(racer)) {
        if (f->form == FORM_SUPER) change(racer, f, s, FORM_NONE);
        f->form = FORM_NONE;
        f->before_go = !started;
        return;
    }
    static uint32_t go[8];
    if (f->before_go && started) {
        go[s] = step;
        const char* e = getenv("SR_EMERALD_RINGS");
        if (e) st32(racer + R_RINGS, (uint32_t)atoi(e));
    }
    f->before_go = !started;
    if (f->form == FORM_NONE && mode() == 1 && f->built && kind_of(racer) != ABILITY_NONE) {
        f->kind = kind_of(racer);
        change(racer, f, s, FORM_CARRY);
    }

    const uint32_t held = ld32(ld32(racer) + 8u);
    int extra_stages_converted(void);
    const int z = (held & PAD_Z) != 0 && !extra_stages_converted() /* Z is the Gravity Dive there (user, 2026-12-27) */, pressed = z && !f->held, riding = state >= 5 && state <= 7;
    f->held = z;
    if (mode() == 2) {
        if (pressed && f->form != FORM_SUPER && (riding || state == 1)) change(racer, f, s, FORM_SUPER);
        else if (pressed && f->form == FORM_SUPER && step - f->start > EMERALD_FLY) change(racer, f, s, FORM_NONE);
        return;
    }
    if (started) test_hit(c, racer, step - go[s]);
    if (f->kind == ABILITY_EXCALIBUR) excalibur_step(racer, f, started);
    if (started && s == 0) test_rival(racer, step - go[s]);
    /* the last hit's swing is seen before he changes */
    if (f->form == FORM_CARRY && started && riding && !(f->earned && f->slash && step - f->slash_at < 24u) && ((pressed && ready(racer, f)) || (f->kind == ABILITY_EXCALIBUR && f->earned))) {
        change(racer, f, s, FORM_SUPER);
        f->rings = ld32(racer + R_RINGS);
        f->speed = rf(racer + R_SPEED);
        f->half = f->boosting = 0;
    } else if (f->form == FORM_SUPER && pressed && riding && step - f->start >= (uint32_t)rr_emerald_fly(racer)) change(racer, f, s, FORM_CARRY);
    if (f->form != FORM_SUPER) return;

    uint32_t rings = ld32(racer + R_RINGS);
    if (rings > f->rings) {  /* picked up: every second one counts */
        const uint32_t got = rings - f->rings + (uint32_t)f->half;
        f->half = (int)(got & 1u);
        rings = f->rings + got / 2u;
        st32(racer + R_RINGS, rings);
    }
    const int changing = step - f->start < (uint32_t)rr_emerald_fly(racer), boosting = (ld32(racer + R_FLAGS) & F_BOOST) != 0;
    if (!changing) {
        if (boosting && !f->boosting) rings = take(racer, k_em.boost_rings);
        /* Excalibur: not in the air, not on a rail and not on an auto path (state 0, 17 its spins; user, 2026-12-27) */
        const int path = state == 0 || state == 17;
        const int resting = f->kind == ABILITY_EXCALIBUR && (path || (state >= 6 && state <= 13) || state == 0x12 || state == 0x13);
        if (path != f->on_path) rt_log("[excalibur] step %u: player %d %s an auto path, rings %u", step, s + 1, path ? "enters" : "leaves", rings);
        f->on_path = path;
        if (!resting) f->drain += boosting ? 2u : 1u;  /* a held boost burns twice as fast */
        if (f->drain >= k_em.drain_per_ring) { f->drain -= k_em.drain_per_ring; rings = take(racer, 1); }
    }
    f->boosting = boosting;
    f->rings = rings;
    /* his air never runs out: the rings are the fuel */
    const uint32_t lv = ld8(racer + 0x102Eu) % 3u;
    st32(racer + R_AIR, ld32(racer + R_BLOCKS + lv * 0x38u + 0x1Cu));
    /* walls, obstacles, rough ground and a bad landing cannot take his speed: he keeps up to his top speed until he brakes
     * (L, R; without Auto Accelerate also by letting the stick go), and a boost's speed fades slowly. His speed from
     * before a jump is kept through it. A fall off the track starts him from nothing, as everybody. */
    float v = rf(racer + R_SPEED);
    if (state == 5) {
        const float top = super_top(f) / 216.0f, floor_v = f->speed > top ? fmaxf(top, f->speed - k_em.keep / 216.0f) : f->speed;
        const int goes = !(held & PAD_LR) && (g_settings.shoes_auto_accel || (int8_t)ld8(ld32(racer) + 0x19u) > 20);
        if (goes && isfinite(v) && v < floor_v) wf(racer + R_SPEED, v = floor_v);
        f->speed = isfinite(v) ? fminf(v, super_boost(f) / 216.0f) : 0.0f;
        if (goes) off_the_wall(racer, s, f->speed);
    } else if (state <= 4) f->speed = 0.0f;
    if (!rings) change(racer, f, s, FORM_CARRY);
}
