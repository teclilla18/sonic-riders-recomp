/* cc -Iruntime/src -Iruntime/include tests/test_pc_balanced.c runtime/src/settings.c -o test_pc_balanced */
#include <assert.h>
#include <stdio.h>
#include "pc_picture.h"

static void samples(PcBudget* b, int frames, float ms, int limit) {
    for (int i = 0; i < frames; i++) pc_budget_sample(b, ms, limit);
}

static void test_recommendations(void) {
    PcBudget b = {0};
    assert(pc_suggest_preset(&b, 0, 3) == PC_BALANCED);
    b.last = 5;
    assert(pc_suggest_preset(&b, 0, 1) == PC_BALANCED);
    assert(pc_suggest_preset(&b, 0, 2) == PC_BALANCED);
    assert(pc_suggest_preset(&b, 0, 3) == PC_HIGH);
    assert(pc_suggest_preset(&b, 0, 4) == PC_HIGH);
    assert(pc_suggest_preset(&b, 1, 3) == PC_BALANCED);
    b.level = 1;
    assert(pc_suggest_preset(&b, 1, 3) == PC_BALANCED);
    b.level = 2;
    assert(pc_suggest_preset(&b, 2, 3) == PC_PERFORMANCE);
    b.level = 0;
    b.last = 16;
    assert(pc_suggest_preset(&b, 0, 2) == PC_PERFORMANCE);
}

static void test_budget(void) {
    PcBudget b;
    pc_budget_reset(&b);
    samples(&b, 90, 25, 3);
    samples(&b, 100, 150, 3);
    assert(!b.n && !b.level && !b.last);
    samples(&b, 1, 60, 3);
    samples(&b, 59, 12, 3);
    assert(!b.heavy && !b.level);
    samples(&b, 120, 19, 3);
    assert(b.level == 1);
    samples(&b, 480, 8, 3);
    assert(!b.level);
    samples(&b, 300, 20, 3);
    assert(b.level == 1 && b.retry);
    samples(&b, 600, 8, 3);
    assert(b.level == 1);
    samples(&b, 1200, 8, 3);
    assert(!b.level);
    samples(&b, 1500, 20, 2);
    assert(b.level == 2);
    samples(&b, 120, 20, 3);
    assert(b.level == 3);
    samples(&b, 720, 8, 3);
    assert(b.level == 3);
    samples(&b, 360, 5, 3);
    assert(b.level == 2);
    pc_budget_reset(&b);
    samples(&b, 1000, 30, 0);
    assert(!b.level);
}

const char* platform_settings_path(void) { return ""; }
void platform_set_handheld_gpu(int on) { (void)on; }
void game_mods_apply(void) {}
void lan_clean_name(char* dst, const char* src) { (void)dst; (void)src; }
int ppc_detclock(void) { return 0; }
void rt_log(const char* fmt, ...) { (void)fmt; }

int main(void) {
    test_budget();
    test_recommendations();
    assert(g_settings.pc_night_sky == 35 && g_settings.pc_galaxy);
    assert(settings_pc_fps_valid(117) && settings_pc_fps_valid(360));
    assert(!settings_pc_fps_valid(59) && !settings_pc_fps_valid(361));
    g_settings = (Settings){.pc_scale=3, .taa=3, .pc_lights=66, .pc_adapt=2, .pc_sky=85, .pc_clarity=44, .pc_night_sky=100,
                            .pc_day_clouds=0, .pc_night_stars=1, .pc_scatter=55, .pc_rough=80,
                            .pc_cloud_drift=1, .pc_volume=65};
    for (int i = 1; i < PC_PRESETS; i++) {
        settings_pc_preset(i);
        if (i == PC_ORIGINAL) {
            assert(!g_settings.pc_sky && !g_settings.pc_clarity);
            assert(!g_settings.pc_day_clouds && !g_settings.pc_night_stars);
            assert(!g_settings.pc_rough && !g_settings.pc_scatter);
            assert(!g_settings.pc_cloud_drift && !g_settings.pc_volume);
        }
        if (i == PC_BALANCED) assert(g_settings.pc_clarity == 70);
        assert(g_settings.pc_scale >= 1 && g_settings.pc_scale <= 4);
        g_settings.track_light[9] = 22;
    }
    g_settings.pc_effects = 49;
    g_settings.pc_night_sky = 35;
    g_settings.pc_galaxy = 1;
    settings_pc_compare();
    assert(g_settings.pc_night_sky == 100 && !g_settings.pc_galaxy);
    assert(settings_pc_comparing() && g_settings.pc_lights == 66 && g_settings.pc_effects == 0);
    settings_pc_compare();
    assert(g_settings.pc_night_sky == 35 && g_settings.pc_galaxy);
    assert(!settings_pc_comparing() && g_settings.pc_effects == 49);
    settings_pc_preset(PC_CUSTOM);
    assert(!g_settings.pc_day_clouds && g_settings.pc_night_stars);
    assert(g_settings.pc_scatter == 55 && g_settings.pc_rough == 80);
    assert(g_settings.pc_cloud_drift && g_settings.pc_volume == 65);
    assert(g_settings.pc_sky == 85 && g_settings.pc_clarity == 44);
    assert(g_settings.pc_lights == 66 && g_settings.pc_adapt == 2 && g_settings.track_light[9] == 22);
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
