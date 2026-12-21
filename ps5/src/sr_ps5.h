/*
 * Sonic Riders for the PlayStation 5 - included first in every compile of the port (tools/configure_ps5.py
 * passes -include sr_ps5.h). The payload SDK's C library is FreeBSD's from before C11's timespec_get: the
 * runtime waits with timespec_get(&ts, TIME_UTC) (render_vk.c, sched.c), and src/c11threads.c defines it.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include <time.h>
#ifndef TIME_UTC
#define TIME_UTC 1
#ifdef __cplusplus
extern "C" {
#endif
int timespec_get(struct timespec *ts, int base);
#ifdef __cplusplus
}
#endif
#endif
