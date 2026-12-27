/* Picture test: ways to draw for a phone chip that shows something wrong. Test builds set PICTEST_UI to 1: the menu gets a
 * "Next picture test" button (the game restarts by itself) and the number is on the screen. SR_PICTEST=<1-5> picks one in
 * any build. render_vk.c does the drawing.
 * First round (2026-12-27, Mi Note 10 Lite, Adreno 618): a picture the chip does not keep compressed cured the scrambled
 * race display; now used on those chips. Second round, for its missing rings, boards and turbulence (objects with a shiny
 * second layer): 1 as released, 2 the layer's direction worked out another way, 3 one fixed spot of the layer, 4 no layer
 * picture either, 5 as before both fixes. */
#ifndef PICTEST_H
#define PICTEST_H
#define PICTEST_UI 0
enum { PT_NORMAL = 1, PT_SHINE_OWN, PT_SHINE_FIXED, PT_SHINE_NONE, PT_BEFORE, PT_COUNT = PT_BEFORE };
#endif
