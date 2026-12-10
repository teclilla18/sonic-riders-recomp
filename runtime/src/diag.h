/* Diagnostic capture for one player's device (diag.c; on with SR_DIAG=1). */
#pragma once
#include "drop_report.h"
#ifdef __cplusplus
extern "C" {
#endif
int diag_enabled(void);
void diag_start(void);
/* every presented game frame (drop_report_frame calls it) */
void diag_frame(const DropFrame* f, int in_race, int paused);
#ifdef __cplusplus
}
#endif
