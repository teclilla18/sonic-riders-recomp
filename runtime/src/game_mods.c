/* Gameplay options (settings.h) applied to the game's own data while it runs; the disc is untouched.
 *
 * Data found for these (NOTES.md): the Extreme Gear table (_Main.rel data, 41 records of 0x1D0 bytes
 * at GAME_GEAR_TABLE: +0x00 the characters that may ride the gear, +0x10 a top speed modifier, three
 * per-level blocks at +0x64/+0x80/+0x9C with the boost speed at +0x18; speeds x216 = speedometer) and
 * the racers (GAME_PLAYERS). */
#include <stdio.h>
#include <stdlib.h>
#include "game_addrs.h"
#include "runtime.h"
#include "settings.h"

static int g_linked;  /* _Main.rel is in place (OSLink) */
void mods_apply_link(void);   /* mods_data.c */
void mods_apply_frame(void);
void shoes_gear_frame(void);
uint32_t rel_retarget(uint32_t address);

static uint32_t g_emerald_mask;
static int g_shadow_allowed_by_disc;
static int g_shadow_default_model = -1;

/* Super Shadow is allowed online too since NET_COMPAT 21 (the name is kept: every caller asks "may he be used") */
static int super_shadow_offline(void) {
    return 1;
}
/* Which Shadow model the game loads for the skates: his skate model when the local skate motions are there. In an
 * online session it is always the skate model, so the choice never depends on a file one player may not have
 * (game memory must match on every machine). */
int shadow_skate_model(void) {
    return netplay_in_session() || shadow_skates_ready();
}

int super_shadow_racer(uint32_t racer) {
    return ld8(racer + GAME_RACER_CHARACTER) == GAME_CHAR_SHADOW &&
           ld8(racer + GAME_RACER_GEAR) == GAME_GEAR_CHAOS_EMERALD &&
           super_shadow_offline();
}

/* The stock gear-18 branches remap the character or its preview letter to Super Sonic. */
uint32_t super_shadow_sonic_gear(uint32_t racer, uint32_t gear) {
    return super_shadow_racer(racer) ? 0 : gear;
}

static int model_exists(const char* path) {
    uint32_t offset, size;
    return disc_find(path, &offset, &size);
}

int super_shadow_uses_default_model(void) {
    if (g_shadow_default_model < 0) g_shadow_default_model = !model_exists("PD18");
    return g_shadow_default_model;
}

/* DVDConvertPathToEntrynum sees the effective FST, including files from mods. Only substitute when
 * the requested entry is missing. A supplied full model can also serve the lighter multiplayer request. */
void super_shadow_path(Cpu* cpu) {
    uint32_t name = cpu->r[3];
    if (!super_shadow_offline() || (name & 0xC0000000u) != 0x80000000u) return;
    if (ld8(name) != 'P' || ld8(name + 1) != 'D' || ld8(name + 2) != '1' || ld8(name + 3) != '8') return;
    uint8_t suffix = ld8(name + 4);
    if (suffix && (suffix != 'M' || ld8(name + 5))) return;
    if (suffix && model_exists("PD18M")) return;
    if (!super_shadow_uses_default_model()) {
        if (suffix) st8(name + 4, 0);
        return;
    }
    /* his own skates model when the skate motions are ready (rr_anim.c), else the board model with the board hidden */
    shadow_skates_prepare(cpu);
    const char model = shadow_skate_model() ? '7' : '0';
    st8(name + 2, (uint8_t)model);
    st8(name + 3, '0');
}

void game_mods_apply(void) {}

/* the Chaos Emerald's owned byte before the option unlocked it in this run, -1 = the option did nothing. Only read
 * (achievements.c): never written back, a save loaded since may really own it. */
static int g_emerald_before = -1;
int game_mods_emerald_before(void) { return g_emerald_before; }

/* once a presented frame */
void game_mods_frame(void) {
    if (!g_linked) return;  /* before OSLink the REL's bss is other memory (the OS arena) */
    mods_apply_frame();  /* Gecko codes from mods (mods_data.c) */
    shoes_gear_frame();  /* Sonic's Shoes owned from the start (shoes_gear.c) */
    {   /* SR_MODELOG=1: a line per menu screen change with the mode word (which race mode a menu belongs to) */
        static int on = -1, last = -2;
        if (on < 0) on = getenv("SR_MODELOG") && atoi(getenv("SR_MODELOG"));
        int game_menu_screen(void);
        int screen = on ? game_menu_screen() : -2;
        if (on && screen != last) {
            last = screen;
            rt_log("[modelog] screen %d top mode %u", screen, ld32(GAME_TOP_MODE));
            uint32_t netplay_menu_work(void);
            uint32_t w = netplay_menu_work();
            if (w >= 0x80000000u && w < 0x81C00000u) {
                char hex[0x180 * 2 + 1];
                for (unsigned i = 0; i < 0x180; i++) snprintf(hex + i * 2, 3, "%02X", ld8(w + i));
                rt_log("[modelog] work %08X %s", w, hex);
            }
        }
    }
    /* the Chaos Emerald gear unlocked: owned at once (bit 0, as a Shop purchase sets it), no Shop step (user,
     * 2026-12-11: players did not find the Shop step) */
    const uint32_t emerald_status = GAME_GEAR_STATUS + GAME_GEAR_CHAOS_EMERALD;
    if (g_settings.chaos_emerald && !settings_original_rules() && !(ld8(emerald_status) & 1)) {
        g_emerald_before = ld8(emerald_status);
        st8(emerald_status, (uint8_t)(g_emerald_before | 3));
    }
    if (g_emerald_mask && !g_shadow_allowed_by_disc) {
        const uint32_t shadow = 1u << GAME_CHAR_SHADOW;
        uint32_t mask = ld32(g_emerald_mask);
        /* Shadow may always take the Emerald (Super Shadow): the gear list only shows it once it is owned, whether
         * earned in the game or unlocked by the option (user, 2026-12-11). The same on every machine online. */
        uint32_t allowed = super_shadow_offline() ? mask | shadow : mask & ~shadow;
        if (allowed != mask) {
            st32(g_emerald_mask, allowed);
            rt_log("[emerald] riders allowed on the Chaos Emerald: %08X -> %08X (owned %u)", mask, allowed,
                   ld8(GAME_GEAR_STATUS + GAME_GEAR_CHAOS_EMERALD) & 1u);
        }
    }
}

void game_mods_linked(void) {
    g_linked = 1;
    mods_apply_link();  /* data mods (mods_data.c): gear stats, [memory] */
    const uint32_t emerald = GAME_GEAR_CHAOS_EMERALD * 0x1D0u;
    g_emerald_mask = rel_retarget(GAME_GEAR_TABLE + emerald);
    g_shadow_allowed_by_disc = (ld32(g_emerald_mask) & (1u << GAME_CHAR_SHADOW)) != 0;
}
