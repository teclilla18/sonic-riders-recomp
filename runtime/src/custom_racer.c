/* Added characters, game-thread side (route B, docs/notes/custom-characters.md). For a racer that is an added
 * character, rr_anim.c hides the game's model (its pose collapses to a point) and sends this racer's transform,
 * the game's current animation id and the time in it to the render thread (gx_custom_racer.h), which draws the
 * character's own model with the clip that motion-map.ini assigns. Render only: game memory is never written.
 *
 * Until the roster entries exist, a test switch picks the racer: SR_CUSTOM_RACER=<racer>:<Character>[:<Gear>]
 * (e.g. 0:Silver:Psychic Wave) uses characters/<Character>/ and gear/<Gear>/ beside the game or in a mod. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "game_addrs.h"
#include "gx.h"
#include "runtime.h"
#include "voice_bank.h"

#define STEP_COUNTER 0x8021BB64u

int mods_count(void);
int mods_enabled(int);
const char* mods_base_dir(void);
const char* mods_folder(int);
void gx_custom_racer_set(unsigned racer, const char* character, const char* gear);

/* kind/<name>/ from the last enabled mod that has it, else beside the game */
int custom_racer_dir(const char* kind, const char* name, char* out, size_t n) {
    struct stat st;
    const char* root = getenv("SR_CUSTOM_ROOT");  /* tests: a content folder somewhere else */
    if (root) {
        snprintf(out, n, "%s/%s/%s", root, kind, name);
        if (stat(out, &st) == 0 && (st.st_mode & S_IFDIR)) return 1;
    }
    for (int i = mods_count(); i-- > 0;) {
        if (!mods_enabled(i)) continue;
        snprintf(out, n, "%s/%s/%s/%s", mods_base_dir(), mods_folder(i), kind, name);
        if (stat(out, &st) == 0 && (st.st_mode & S_IFDIR)) return 1;
    }
    snprintf(out, n, "%s/%s", kind, name);
    return stat(out, &st) == 0 && (st.st_mode & S_IFDIR);
}

static int g_test = -2;  /* -2 not read yet, -1 none, else the racer */

int registry_render_gltf(int racer);
const char* registry_racer_name(int racer);
const char* registry_gear_name(int gear);

/* An added character with render = gltf in its character.ini (char_slots.c registry): any racer whose stored id is
 * that character is drawn by our renderer and speaks with voices/<Name>. Its gear is drawn from gear/<Name>/gear.glb
 * when the racer rides an added gear; on a native gear only the character is drawn (the game's board is hidden with
 * the game's model: not handled yet). SR_CUSTOM_RACER=<racer>:<Character>[:<Gear>] is the old test switch, kept for
 * scripted tests without the registry. Called on the game thread every frame; the renderer and the voice bank are
 * told only when a racer's character or gear changes. */
int custom_racer_on(int racer) {
    static char cur_ch[8][32], cur_gear[8][32];
    if (racer < 0 || racer >= 8) return 0;
    if (g_test == -2) {
        g_test = -1;
        const char* e = getenv("SR_CUSTOM_RACER");
        char ch[32] = "", gear[32] = "";
        int r;
        if (e && sscanf(e, "%d:%31[^:]:%31[^\n]", &r, ch, gear) >= 2 && r >= 0 && r < 8) {
            g_test = r;
            gx_custom_racer_set((unsigned)r, ch, gear);
            voice_bank_set_racer(r, ch);
            rt_log("[custom] test: racer %d is drawn as %s%s%s", r, ch, gear[0] ? " on " : "", gear);
        }
    }
    if (racer == g_test) return 1;
    const char* ch = registry_render_gltf(racer) ? registry_racer_name(racer) : NULL;
    const char* gear = ch ? registry_gear_name(ld8(GAME_PLAYERS + (uint32_t)racer * GAME_PLAYER_SIZE + 0xBBu)) : NULL;
    if (!ch) ch = "";
    if (!gear) gear = "";
    if (strcmp(ch, cur_ch[racer]) || strcmp(gear, cur_gear[racer])) {
        snprintf(cur_ch[racer], sizeof cur_ch[racer], "%s", ch);
        snprintf(cur_gear[racer], sizeof cur_gear[racer], "%s", gear);
        gx_custom_racer_set((unsigned)racer, ch, gear);
        {   /* "<Name>/<folder>" (a model worn on the Running Shoes): the voice is the character's */
            char who[32];
            snprintf(who, sizeof who, "%s", ch);
            char* cut = strchr(who, '/');
            if (cut) *cut = 0;
            voice_bank_set_racer(racer, who[0] ? who : NULL);
        }
        if (ch[0]) rt_log("[custom] racer %d is %s%s%s (step %u)", racer, ch, gear[0] ? " on " : "", gear, ld32(0x8021BB64u));
    }
    return ch[0] != 0;
}

/* rr_anim.c: the confirmed Player Entry card of an added character (seat = racer): animation id -1 = the motion map's
 * card clip (else its default), its own clock from the first card frame */
void custom_racer_card(int seat, const float* board, const float* ground) {
    /* the guest's time base: the race step counter stands still in the menus */
    static uint64_t start[8], last[8];
    const uint64_t now = rt_ticks(), sec = 40500000u;
    if (seat < 0 || seat >= 8) return;
    if (now - last[seat] > sec / 4 || now < start[seat]) start[seat] = now;
    last[seat] = now;
    gx_custom_racer(board, ground, (unsigned)seat, -1, (float)((double)(now - start[seat]) / (double)sec));
}

/* rr_anim.c: a confirmed Player Entry card with the character's Running Shoes model; it follows the pose sent before */
void custom_racer_card_model(int seat, const char* model, const float* place) {
    static char cur[8][96];
    static uint64_t last[8];
    if (seat < 0 || seat >= 8 || !model) return;
    const uint64_t now = rt_ticks();
    /* (after a race the seat may hold another model: set again when the card comes back) */
    if (strcmp(cur[seat], model) || now - last[seat] > 40500000u / 2) { snprintf(cur[seat], sizeof cur[seat], "%s", model); gx_custom_racer_set((unsigned)seat, model, ""); }
    last[seat] = now;
    gx_custom_racer(place, place, (unsigned)seat, 0, 0.0f);
}

/* An added gear under a racer drawn by the game (a native-model character): draw gear/<Name>/gear.glb rigid at
 * view = model-to-view of the game's gear node (3x4 rows). Call once per draw of that racer, on the game thread, from
 * where the game's own gear meshes are hidden. gear NULL / "" = nothing. */
void custom_gear_send(int ri, const char* gear, const float* view) {
    static char cur[8][32];
    void gx_custom_gear_set(unsigned racer, const char* gear);
    if (ri < 0 || ri >= 8) return;
    if (!gear) gear = "";
    if (strcmp(gear, cur[ri])) {
        snprintf(cur[ri], sizeof cur[ri], "%s", gear);
        gx_custom_gear_set((unsigned)ri, gear);
    }
    if (gear[0]) gx_custom_racer(view, view, (unsigned)ri, -2, 0.0f);
}

/* the same for a bike: how far its wheels and its fork are turned */
static void bike_words(int ri, const char* gear, const float* view, const float* in, int n) {
    void gx_custom_gear_set(unsigned racer, const char* gear);
    static char cur[8][32];
    if (ri < 0 || ri >= 8 || !gear) return;
    if (strcmp(gear, cur[ri])) { custom_gear_send(ri, NULL, NULL); snprintf(cur[ri], sizeof cur[ri], "%s", gear); custom_gear_send(ri, gear, view); }
    float turn[12] = {0};
    memcpy(turn, in, sizeof(float) * (size_t)(n < 12 ? n : 12));
    gx_custom_racer(view, turn, (unsigned)ri, -3, 0.0f);
}
void custom_bike_send(int ri, const char* gear, const float* view, float spin, float steer) { const float v[2] = {spin, steer}; bike_words(ri, gear, view, v, 2); }
void custom_mech_send(int ri, const char* gear, const float* view, const float* in, int n) { bike_words(ri, gear, view, in, n); }  /* MechIn (mech_pose.h) */

/* The added gear this racer rides when that gear has its own model (gear/<Name>/gear.glb), else NULL. The file check
 * is remembered per gear id. For racers drawn by the game: rr_anim.c draws the gear at the game's gear node. */
const char* custom_gear_for(int ri) {
    static signed char has[256];  /* 0 not checked, 1 yes, -1 no */
    if (ri < 0 || ri >= 8) return NULL;
    unsigned gear = ld8(GAME_PLAYERS + (uint32_t)ri * GAME_PLAYER_SIZE + 0xBBu);
    const char* name = registry_gear_name((int)gear);
    if (!name) return NULL;
    if (!has[gear]) {
        char dir[512], path[600];
        struct stat st;
        has[gear] = -1;
        if (custom_racer_dir("gear", name, dir, sizeof dir)) {
            snprintf(path, sizeof path, "%s/gear.glb", dir);
            if (stat(path, &st) == 0) has[gear] = 1;
        }
    }
    return has[gear] > 0 ? name : NULL;
}

void gx_custom_racer_state(unsigned racer, int state_id, float state_time);
/* SR_TESTSTATE=<state>:<from step>:<to step> (tests): racer 0 counts as being in that state during those race steps,
 * for the drawing only (the attack pose and its effect can be looked at without setting up a real attack) */
uint32_t custom_racer_state(uint32_t racer) {
    static int st = -2;
    static uint32_t from, to;
    if (st == -2) {
        const char* e = getenv("SR_TESTSTATE");
        unsigned a = 0, b = 0, c = 0;
        st = e && sscanf(e, "%u:%u:%u", &a, &b, &c) == 3 ? (int)a : -1;
        from = b; to = c;
    }
    const uint32_t step = ld32(STEP_COUNTER);
    if (st >= 0 && racer == 0x81A0D740u && step >= from && step <= to) return (uint32_t)st;
    return ld8(racer + 0x1034u);
}
/* rr_anim.c, once per draw of an added character: board = the game's board base (node 1), ground = the racer's base,
 * both model-to-view (3x4 rows) */
void custom_racer_send(int ri, uint32_t racer, const float* board, const float* ground) {
    static uint32_t last_anim[8], start[8];
    uint32_t anim = ld32(racer + 0x764u), step = ld32(STEP_COUNTER);
    if (ri < 0 || ri >= 8) return;
    if (anim != last_anim[ri] || step < start[ri]) { last_anim[ri] = anim; start[ri] = step; }
    /* The game's own animation state, as its racers are drawn (rr_anim.c skates, notes/game-addresses.md): the
     * current clip +0x760 at frame +0x770 blends to the next clip +0x764 at frame +0x774 by +0x77C (0 -> 1 over 10-20
     * steps, then the next clip becomes the current one). With both the same clip, frame A is the pose; in a jump or
     * trick (states 6-13) it moves from frame A to frame B by the fraction +0x778. Frames advance 0.5 a step: 30 a
     * second. Showing only the next clip on a clock of our own left out standing still and every blend, and played
     * jumps and tricks through instead of holding their frames (user, 2026-12-22). */
    const uint32_t cur = ld32(racer + 0x760u), state = ld8(racer + 0x1034u);
    float fa = ldf32(racer + 0x770u), fb = ldf32(racer + 0x774u), w = ldf32(racer + 0x77Cu);
    if (cur == anim) {
        if (state >= 6 && state <= 13 && fa != fb) w = ldf32(racer + 0x778u);
        else { fb = fa; w = 1.0f; }
    }
    if (!isfinite(w) || w < 0) w = 0;
    if (w > 1) w = 1;
    const unsigned na = 0, nb = 0;
    float pa = isfinite(fa) && fa >= 0 ? fa / 30.0f : -1.0f, pb = isfinite(fb) && fb >= 0 ? fb / 30.0f : -1.0f;
    /* The game restarts a looping clip's frame at its own clip's length, which is not our clip's: following the frame
     * itself cut our loops short (a visible jump) or ran a short one-shot clip several times. So each clip gets a
     * clock that follows the game's frame while it moves on and simply keeps running when the game's frame restarts;
     * our clip then loops at its own length (or holds, "once" / "end" in the motion map). Jumps and tricks keep the
     * game's frames: there the frame is the pose. */
    if (!(cur == anim && state >= 6 && state <= 13 && ld32(racer + 0x770u) != ld32(racer + 0x774u))) {
        static struct { uint32_t id, step; float frame, t; } ck[8][2];
        const uint32_t ids[2] = {cur, anim};
        const float fr[2] = {fa, fb};
        float out[2] = {pa, pb};
        typeof(ck[0][0]) nw[2];
        for (int k = 0; k < 2; k++) {
            nw[k].id = ids[k]; nw[k].step = step; nw[k].frame = fr[k]; nw[k].t = out[k];
            if (out[k] < 0) continue;
            for (int j = 0; j < 2; j++) {
                if (ck[ri][j].id != ids[k] || step - ck[ri][j].step > 4u) continue;
                const float d = fr[k] - ck[ri][j].frame, dt = (float)(step - ck[ri][j].step) / 60.0f;
                if (d < 0 && getenv("SR_CRLOG") && ri == 0)
                    rt_log("[crlog] step %u: clip %u restarted by the game at frame %.1f", step, ids[k], (double)ck[ri][j].frame);
                nw[k].t = ck[ri][j].t + (d >= 0 && d < 8.0f ? d / 30.0f : dt);
                break;
            }
            out[k] = nw[k].t;
        }
        if (cur == anim) nw[1] = nw[0], out[1] = out[0];
        memcpy(ck[ri], nw, sizeof nw);
        pa = out[0]; pb = out[1];
    }
    {
        static uint32_t seen_a[8] = {~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u}, seen_b[8];
        static int on = -1;
        if (on < 0) on = getenv("SR_CRLOG") != NULL;
        if (on && ri == 0 && (seen_a[ri] != cur || seen_b[ri] != anim)) {
            seen_a[ri] = cur; seen_b[ri] = anim;
            (void)na; (void)nb;
            rt_log("[crlog] step %u state %u: clip %u at %.1f -> clip %u at %.1f, weight %.2f (77C %.2f, 778 %.2f)",
                   step, state, cur, (double)fa, anim, (double)fb, (double)w,
                   (double)ldf32(racer + 0x77Cu), (double)ldf32(racer + 0x778u));
        }
    }
    {   /* a clip named for the racer's state in the motion map ("state21 = <clip>": the attack) wins over the
         * animation ids while that state lasts; sent as the pseudo id 1000 + state with the state's own clock. The
         * renderer falls back to the real id when the map names no such clip. */
        static uint32_t st_last[8] = {~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u}, st_step[8];
        uint32_t shown = custom_racer_state(racer);
        {   /* pseudo state 200: boosting at a gear level whose boost passes through rivals (character.ini boost_pass),
             * while cruising: the motion map may give it a pose of its own ("gesture200", "state200") */
            int char_slots_boost_pass(uint32_t racer);
            if (shown == 5u && (ld32(racer + 0xA28u) & 0x400u) && char_slots_boost_pass(racer)) shown = 200u;
        }
        if (st_last[ri] != shown || step < st_step[ri]) { st_last[ri] = shown; st_step[ri] = step; }
        gx_custom_racer_state((unsigned)ri, 1000 + (int)shown, (float)(step - st_step[ri]) / 60.0f);
    }
    gx_custom_racer_blend(board, ground, (unsigned)ri, (int)anim, (float)(step - start[ri]) / 60.0f, (int)cur, pa, pb, w);
}
