/* Picture test: ways to draw for a phone chip that shows something wrong. Test builds set PICTEST_UI to 1: the menu gets a
 * "Next picture test" button (the game restarts by itself) and the number is on the screen. SR_PICTEST=<1-4> picks one in
 * any build. render_vk.c does the drawing.
 * First round (2026-12-27, Mi Note 10 Lite, Adreno 618): a picture the chip does not keep compressed cured the scrambled
 * race display; now used on those chips. Second round, for its missing rings, boards and turbulence (objects with two
 * textures): where the second one is read, or a blank one in its place, made no difference. Third round: 1 as released
 * (each texture handed over by itself, in descriptor sets), 2 the same as push descriptors, 3 the one big shader for
 * everything (slow), 4 the same and no alpha test or blending for objects with a shiny layer (they show as they come out). */
#ifndef PICTEST_H
#define PICTEST_H
#define PICTEST_UI 0
enum { PT_NORMAL = 1, PT_PUSH, PT_NOSPEC, PT_NOALPHA, PT_COUNT = PT_NOALPHA };
#endif
