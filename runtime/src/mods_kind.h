/* The kinds of mod the menus sort by (mods.c mods_kind; the launcher has its own copy of the rules). */
#pragma once
enum { MOD_KIND_TEXTURES, MOD_KIND_GEAR, MOD_KIND_STAGES, MOD_KIND_MUSIC, MOD_KIND_OTHER, MOD_KIND_COUNT };
#ifdef __cplusplus
extern "C" {
#endif
int mods_kind(int i);
#ifdef __cplusplus
}
#endif
