/* Picture test (2026-12-27): ways to draw for a phone whose race display comes out scrambled (a Mi Note 10 Lite, Adreno
 * 618, player report). Test builds set PICTEST_UI to 1: the menu gets a "Next picture test" button (the game restarts by
 * itself) and the number is on the screen. SR_PICTEST=<1-7> picks one in any build. render_vk.c does the drawing.
 * 2 waits between passes, 3 a picture the chip does not keep compressed, 4 no effects and no combined draws, 5 one-colour
 * blending, 6 passes over the whole picture, 7 all of it. (A picture kept in rows froze the Android emulator: not offered.) */
#ifndef PICTEST_H
#define PICTEST_H
#define PICTEST_UI 0
enum { PT_NORMAL = 1, PT_WAIT, PT_PLAIN, PT_SIMPLE, PT_ONEBLEND, PT_FULLAREA, PT_ALL, PT_COUNT = PT_ALL };
#endif
