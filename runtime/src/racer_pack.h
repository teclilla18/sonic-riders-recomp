/* Racer packs of added characters (racer_pack.c). */
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct { unsigned type, slot; const uint8_t* data; size_t size; } RacerPart;
typedef struct { int from, to; } RacerRebind;

/* parts of an unpacked Riders archive; returns the count */
int racer_pack_parts(const uint8_t* f, size_t n, RacerPart* out, int max);
/* the character's pack completed with the gear-node meshes of `gear` (a native pack, may be NULL) and the rebinds;
 * `ref` (may be NULL): the base racer's reference pack (its first board's), with it gear worn on the body (skates)
 * is added too; malloc'd unpacked archive, NULL on failure; report: one line for the log */
uint8_t* racer_pack_compose(const uint8_t* chr, size_t chn, const uint8_t* gear, size_t gn, const uint8_t* ref, size_t refn,
                            const RacerRebind* rebind, int nrebind, size_t* outn, char* report, size_t rn);
/* a packed (or already unpacked) disc file unpacked by the game's own decompressor; malloc'd */
uint8_t* racer_pack_unpack(const uint8_t* raw, size_t size, size_t* outn);
/* its joints' inverse bind matrices (3 x 4 floats each) into out; the number of joints, 0 = not a pack */
int racer_pack_rest(const uint8_t* pack, size_t n, float* out, int max);
/* the unpacked pack without its gear-node meshes, in place; sets removed, -1 = not a pack */
int racer_pack_strip_gear(uint8_t* pack, size_t n);
/* the gear joint of `pack` rests where `from` has it: motions made for that gear may leave it. 1 = done */
int racer_pack_gear_rest(uint8_t* pack, size_t n, const uint8_t* from, size_t fn);
/* the walk-up before the countdown (the clip *_start.gnm) of the riding set `from` put into `set`, both unpacked; a new pack (free it), NULL = one has none */
uint8_t* racer_pack_swap_start(const uint8_t* set, size_t n, const uint8_t* from, size_t fn, size_t* outn);
