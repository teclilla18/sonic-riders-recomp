/* Sonic's Shoes: the extra Extreme Gear (docs/SONICS_SHOES_MASTER_SPEC.md, docs/notes/sonics-shoes-roadmap.md).
 *
 * The recompiler moves the game's gear table into free memory above the REL bss (config moves.txt), with room
 * for more records. After the REL is linked (loader.c) this file appends the shoes record there. Nothing is
 * appended yet: the counts the game's code checks (41 gears, 54 selector entries) still bound it. */
#include "recomp_table.h"
#include "runtime.h"

void rel_moves_linked(void) {}
