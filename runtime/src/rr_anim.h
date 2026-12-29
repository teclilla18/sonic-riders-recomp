/* rr-anim: render-only character animation (rr_anim.c: the draw-time override; rr_pose.c: test tools;
 * rr_run.c: the running style) */
#ifndef RR_ANIM_H
#define RR_ANIM_H
#include <stdint.h>

#include "rr_math.h"

enum { RR_MAX_NODES = 160 };
#define RR_SHOES_ENTRY_SCALE 0.72f

extern int g_rr_override;  /* a racer's matrices are being replaced right now */
/* gx_fifo.c (GP thread): an indexed matrix load at stream position pos reads guest [pa, pa + 4): 1 = *w is ours */
int rr_anim_read(uint64_t pos, uint32_t pa, uint32_t* w);
uint64_t gx_stream_pos(void);  /* gx_fifo.c, game thread */
uint64_t gx_cmd_pos(void);     /* gx_fifo.c, GP thread: the stream position of the command being run */
/* gx_render.c (GP thread): a racer's CPU-skinned vertices drawn in our pose (hle_rr_skin); NULL = read guest RAM */
extern _Atomic int g_rr_skin_any;
const uint8_t* rr_anim_skin_map(uint64_t pos, uint32_t base, uint32_t* len);
/* gx_fifo.c: while g_rr_pipe, every write-gather pipe store (v, size) passes here first; v may be replaced */
extern int g_rr_pipe;
int rr_anim_pipe(uint32_t* v, int size);
/* patches.txt: GXLoadPosMtxImm / GXLoadNrmMtxImm / GXLoadTexMtxImm entries (source matrix) */
void rr_anim_gx_pos(uint32_t src);
void rr_anim_gx_nrm(uint32_t src);
void rr_anim_gx_tex(uint32_t src);

/* one racer's skeleton as drawn this frame (model space = the game's matrix list space) */
typedef struct {
    int n;
    uint32_t racer;                    /* guest address */
    int index;                         /* 0..7 */
    int menu;                          /* 0 race, 1 idle Player Entry preview, 2 confirmed Shoes preview */
    uint32_t flags[RR_MAX_NODES];
    int16_t pal[RR_MAX_NODES], parent[RR_MAX_NODES];
    RrMtx rest[RR_MAX_NODES];          /* bind pose world matrices (inverse of the inverse bind), model space */
    int has_rest[RR_MAX_NODES];
    uint32_t signature;                /* native node count, parents, flags and inverse binds */
    RrMtx game[RR_MAX_NODES];          /* the game's world matrices this frame */
    RrMtx view;                        /* Player Entry: the card's model-to-view matrix (measured, has_view) */
    int has_view;
} RrSkel;

typedef struct {
    float t[RR_MAX_NODES][3], q[RR_MAX_NODES][4], s[RR_MAX_NODES][3];
} RrPose;

/* rr_pose.c: test edits (SR_RRANIM_ROT / SR_RRANIM_HIDE) */
void rr_pose_apply(int racer, float* t, float* q, float* s, int n, const int16_t* parent);
/* rr_run.c: 1 = this racer is drawn in the running style (pose rewritten in place) */
int rr_run_apply(const RrSkel* sk, RrPose* p);
void rr_shadow_flight_apply(const RrSkel* sk, RrPose* p);
struct Cpu;
enum { RR_SKATE_NODES = 71, RR_SKATE_CLIPS = 87 };
int rr_skate_source(const struct Cpu* cpu, float* clips[RR_SKATE_CLIPS], unsigned samples[RR_SKATE_CLIPS]);
void rr_flight_prepare(const struct Cpu* cpu);
int rr_flight_retarget(const RrSkel* sk, RrPose* pose, unsigned tick, float weight);
int super_flight_uses_clip(uint32_t state, uint32_t animation);
/* rr_run.c: Super Sonic's flight clips (super-sonic/flight.rrflight) */
int rr_super_flight_ready(void);
void rr_super_flight_apply(const RrSkel* sk, RrPose* p, float stick);
/* preview of Running Gear Sonic's emerald ability (SR_EMERALDS=1, player 1, offline, picture only): Z starts it, Z again
 * ends it. Steps since the start, -1 = not on. EMERALD_GOLD: from here he is gold. */
enum { EMERALD_GOLD = 54, EMERALD_LAUNCH = 68, EMERALD_FLY = 102 };
/* Excalibur Sonic flies later: first he lands, swings the sword out and it bursts into light (excalibur/burst.rrflight; rr_run.c) */
int rr_excalibur_intro(uint32_t racer);  /* emerald_form.c: the change as his intro, its steps or -1 */
void excalibur_intro_tick(uint32_t racer);
enum { EXCALIBUR_BURST = EMERALD_GOLD + 32, EXCALIBUR_FLY = EMERALD_GOLD + 72 };
int rr_emerald_fly(uint32_t racer);  /* the step from which he flies: one of the two */
int rr_emerald_body(void);  /* Super Sonic's own head and body are there (gx_emeralds.h) */
int rr_emerald_age(uint32_t racer);
int rr_racer_mirrored(void);  /* rr_anim.c: the racer posed now is drawn as a mirror image */
int emerald_own(uint32_t racer);  /* emerald_form.c: an added character with emeralds and a form of its own */
int emerald_left_age(uint32_t racer);
int excalibur_slash(uint32_t racer, uint32_t* since);
float rr_slash_weight(int ri);
int rr_excalibur_burst(void);  /* the file of his entrance is there */
float rr_emerald_boost(int ri);  /* how far his pose is the boost's, 0..1 */
int excalibur_look(uint32_t racer);  /* 1 = he carries the sword, 2 = Excalibur Sonic */
int rr_excalibur_ready(void);        /* rr_run.c: excalibur/body.rrbody and its poses are there */
int emerald_circle(uint32_t racer);  /* emerald_form.c: before the race the emeralds circle him */
int rr_emerald_apply(const RrSkel* sk, RrPose* p, float stick);
/* rr_run.c: once per racer per game step (game_levels.c lv_racer_update): Running Shoes movement */
void rr_move_step(uint32_t racer);
/* patches.txt, the Player Entry preview (f_81941020): the model's node matrices, just computed from its motion */
void rr_anim_menu(uint32_t player_offset, uint32_t matlist, uint32_t obj);

#endif
