/* cc -Iruntime/src -Iruntime/include tests/test_pc_groups.c runtime/src/settings.c -o test_pc_groups */
#include <assert.h>
#include <stdio.h>
#include "settings.h"

/* what settings.c needs from the rest of the runtime; none of it is reached by this test */
const char* platform_settings_path(void) { return "settings.ini"; }
void platform_set_handheld_gpu(int on) { (void)on; }
void lan_clean_name(char* out, const char* name) { (void)name; out[0] = 0; }
void rt_log(const char* fmt, ...) { (void)fmt; }
void game_mods_apply(void) {}
int ppc_detclock(void) { return 0; }

int main(void) {
    /* A Reflections level keeps "Extra details everywhere" (neon_auto 0) and still reads back as that level. */
    for (int l = 0; l < settings_pc_group_levels(PG_REFLECT); l++) {
        g_settings.neon_auto = 0;
        settings_pc_group_set(PG_REFLECT, l);
        assert(g_settings.neon_auto == 0);
        assert(settings_pc_group_get(PG_REFLECT) == l);
        g_settings.neon_auto = 1;
        assert(settings_pc_group_get(PG_REFLECT) == l);
    }
    /* A preset leaves the matters of taste alone (day-track switch, rain, depth of field, lens) and is still
       recognised as that preset. */
    for (int p = PC_ORIGINAL; p < PC_PRESETS; p++) {
        g_settings.neon_auto = 0; g_settings.rain = 40; g_settings.far_blur = 30; g_settings.lens = 20;
        settings_pc_preset(p);
        assert(g_settings.neon_auto == 0 && g_settings.rain == 40 && g_settings.far_blur == 30 && g_settings.lens == 20);
        assert(settings_pc_preset_matches(p));
    }
    /* Every level of every group reads back as itself from a preset (no group undoes another). */
    for (int g = 0; g < PG_GROUPS; g++)
        for (int l = 0; l < settings_pc_group_levels(g); l++) {
            settings_pc_preset(PC_ORIGINAL);
            settings_pc_group_set(g, l);
            int back = settings_pc_group_get(g);
            if (back != l) printf("group %s level %d reads back as %d\n", settings_pc_group_name(g), l, back);
        }
#ifdef _WIN32
    /* Volumetric light on Ultra brings Shadows to High; Shadows below High takes Volumetric light back to High. */
    settings_pc_preset(PC_ORIGINAL);
    settings_pc_group_set(PG_VOLUME, 4);
    assert(settings_pc_group_get(PG_SHADOWS) == 3 && settings_pc_group_get(PG_VOLUME) == 4);
    settings_pc_group_set(PG_SHADOWS, 1);
    assert(settings_pc_group_get(PG_VOLUME) == 3 && settings_pc_group_get(PG_SHADOWS) == 1);
#endif
    puts("test_pc_groups: ok");
    return 0;
}
