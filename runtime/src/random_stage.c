/* Track Select in Free Race has one more picture behind the last track (user, 2026-12-30): a question mark, Random Stage. A there takes one of the
 * courses this save has open, day or night, and nothing shows which until the race begins. Coming back from Player Entry the question mark is
 * chosen again, so B does not tell either.
 *
 * The game's task (81938DC4, state 3: work +0x0C ready from 2 on, +0x0D the cursor, +0x18 the first picture shown, +0x1C how many, +0x0E 0 = the row,
 * 1 Rule Settings, 2 the pair; the stage chosen now 81A16CA8, 1-16) stays on its last picture; ours is kept here. gx_random_stage.h makes the picture
 * from the row's own pieces. Not in a room, not in a recording (offline only). */
#include <stdatomic.h>
#include <stdlib.h>
#include "random_stage.h"
#include "runtime.h"

#define STEP      0x8021BB64u
#define STAGE     0x81A16CA8u
#define OPEN      0x81AAD003u   /* + stage: this save has it */
enum { LEFT = 0x4040, RIGHT = 0x8080, A = 1, SE_MOVE = 0xA9000000u, SE_OK = 0xA9000100u };

static _Atomic unsigned g_shown;    /* for the picture: 1 there | on << 1 | how far << 8 | the step << 16 */
static int g_on, g_far, g_picked;   /* the cursor is on it; how far the row has gone over, of 10; its course is the one the menu holds */
static uint32_t g_step;
static unsigned g_past[3];

int netplay_cheats_ok(void);       /* neither in a room nor in a recording */
void f_80089120(Cpu* c);
static void sound(Cpu* c, uint32_t id) { Cpu t = *c; t.r[3] = id; f_80089120(&t); }

int random_stage_state(int* on, float* gone) {
    const unsigned s = atomic_load(&g_shown);
    if (!(s & 1u) || ((ld32(STEP) - (s >> 16)) & 0xFFFFu) > 60u) return 0;
    *on = s >> 1 & 1;
    *gone = (float)(s >> 8 & 0xFFu) / 10.0f;
    return 1;
}
static unsigned draw(void) {
    unsigned open[16], n = 0;
    for (unsigned k = 1; k <= 16; k++) if (ld8(OPEN + k) && k != g_past[0] && k != g_past[1] && k != g_past[2]) open[n++] = k;
    if (!n) return 0;
    uint32_t x = ld32(STEP) * 2654435761u ^ (uint32_t)(platform_now_ns() / 1000u);
    x ^= x >> 15; x *= 0x2C1B3C6Du; x ^= x >> 12; x *= 0x297A2D39u; x ^= x >> 15;
    const unsigned k = open[x % n];
    g_past[2] = g_past[1]; g_past[1] = g_past[0]; g_past[0] = k;
    return k;
}
/* 81938F50, before the task looks at the buttons (in = the menu's input, +4 pressed, +0xC directions). 0 the game's step, 1 this step is ours,
 * 2 = it goes on with the course that is chosen now, as it does with a track that has no pair (81939248) */
int random_stage_tracks(Cpu* c, uint32_t work, uint32_t in) {
    const unsigned count = ld8(work + 0x1Cu), last = count - 1u;
    if (ld8(work + 0x1Bu) != 0u || count < 5u || count > 8u || !netplay_cheats_ok() || getenv("SR_NORANDOM")) return 0;
    const uint32_t step = ld32(STEP), dirs = ld32(in + 0xCu), press = ld32(in + 4u);
    if (step - g_step > 20u) {                              /* the screen has just come up */
        g_on = g_picked && ld32(STAGE) == g_past[0];
        g_far = g_on ? 10 : 0;
        g_picked = 0;
        if (g_on) { st8(work + 0x0Du, (uint8_t)last); st8(work + 0x18u, (uint8_t)(count - 5u)); st32(STAGE, count); }   /* the last track's place again, not the course it was */
    }
    g_step = step;
    int ours = 0;
    if (ld8(work + 0x0Cu) >= 2u && ld8(work + 0x0Eu) == 0u) {
        const unsigned at = ld8(work + 0x0Du);
        if (at != last) g_on = 0;
        if (g_on) {
            if (dirs & LEFT) { g_on = 0; ours = 1; sound(c, SE_MOVE); }
            else if (press & A) {
                ours = 1;
                const unsigned k = draw();
                if (k) {
                    st32(STAGE, k);
                    g_picked = 1;
                    sound(c, SE_OK);
                    rt_log("[random] a course is chosen");
                    if (getenv("SR_RANDOMLOG")) rt_log("[random] it is %u", k);
                    ours = 2;
                }
            } else if (dirs & RIGHT) ours = 1;               /* anything else is the game's: Rule Settings, back */
        } else if (at == last && (dirs & RIGHT)) {
            g_on = ours = 1;
            sound(c, SE_MOVE);
        }
    }
    if (g_on ? g_far < 10 : g_far > 0) g_far += g_on ? 1 : -1;
    atomic_store(&g_shown, 1u | (unsigned)g_on << 1 | (unsigned)g_far << 8 | (step & 0xFFFFu) << 16);
    return ours;
}
