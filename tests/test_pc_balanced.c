/* cc -Iruntime/src -Iruntime/include tests/test_pc_balanced.c runtime/src/settings.c -o test_pc_balanced */
#include <assert.h>
#include <stdio.h>
#include "settings.h"

const char* platform_settings_path(void) { return ""; }
void platform_set_handheld_gpu(int on) { (void)on; }
void game_mods_apply(void) {}
void lan_clean_name(char* dst, const char* src) { (void)dst; (void)src; }
int ppc_detclock(void) { return 0; }
void rt_log(const char* fmt, ...) { (void)fmt; }

int main(void) {
    g_settings = (Settings){.pc_fps=180, .framerate=FR_60, .pc_scale=4, .msaa=4, .taa=3, .sharpness=75,
                            .speed_blur=90, .far_blur=75, .lens=63, .gi=65, .ao=67, .rt_ao=55,
                            .rt_shadows=100, .sun_shadows=70, .wet=43, .neon=59, .fov=110};
    settings_pc_balanced(1);
    assert(g_settings.pc_fps == 180);
    settings_pc_balanced(0);
    assert(g_settings.pc_fps == 0 && g_settings.framerate == FR_AUTO && g_settings.pc_scale == 3);
    assert(g_settings.taa == 3 && g_settings.msaa == 1 && g_settings.sharpness == 50);
    assert(g_settings.speed_blur == 25 && !g_settings.far_blur && g_settings.lens == 20);
    assert(!g_settings.gi && !g_settings.rt_ao && g_settings.ao == 55);
    assert(!g_settings.sun_shadows && g_settings.rt_shadows == 100);
    assert(g_settings.wet == 43 && g_settings.neon == 59 && g_settings.fov == 110);
    settings_pc_balanced(0);
    g_settings.vol_music = 23;
    g_settings.fov = 120;
    settings_pc_balanced(1);
    assert(g_settings.pc_fps == 180 && g_settings.framerate == FR_60 && g_settings.pc_scale == 4);
    assert(g_settings.taa == 3 && g_settings.msaa == 4 && g_settings.sharpness == 75);
    assert(g_settings.speed_blur == 90 && g_settings.far_blur == 75 && g_settings.lens == 63);
    assert(g_settings.gi == 65 && g_settings.rt_ao == 55 && g_settings.ao == 67);
    assert(g_settings.sun_shadows == 70 && g_settings.vol_music == 23 && g_settings.fov == 120);

    g_settings = (Settings){.pc_scale=2, .sun_shadows=40, .speed_blur=10};
    settings_pc_balanced(0);
    assert(g_settings.pc_scale == 2 && !g_settings.taa && g_settings.sun_shadows == 40);
    assert(!g_settings.ao && g_settings.speed_blur == 10);
    puts("Balanced PC settings and undo passed");
    return 0;
}
