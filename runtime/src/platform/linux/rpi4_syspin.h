/* rpi4_syspin.h: SDL's own helper threads on cpu0 on the Raspberry Pi 4 build (SR_RPI4; included by render_vk.c
 * only, around the SDL_Init in render_start).
 *
 * The thread that calls SDL_Init is not pinned (all 4 cores), so the threads SDL makes there inherit all 4 too.
 * SDLHotplugALSA (SDL2's ALSA backend) wakes every few seconds and enumerates the sound devices for ~4 ms: in a
 * replay it took cpu2 from the game thread mid step (logs/lg3_sched_sum.txt, 2026-12-16). Here SDL_Init runs with
 * the calling thread on cpu0 for a moment, so what SDL makes inside it is born on cpu0 (the core of the OS and
 * PipeWire, see pwpin.sh); then the thread gets its old mask back. Later threads (the audio device's, opened
 * elsewhere) are not affected. The launcher does the same for the system services (syspin.sh).
 *
 * SR_NO_SYSPIN=1: as before. */
#ifndef RPI4_SYSPIN_H
#define RPI4_SYSPIN_H
#include <sched.h>
#include <stdlib.h>

static int rpi4_syspin_begin(cpu_set_t* old) {
    if (getenv("SR_NO_SYSPIN") || getenv("SR_NOPIN")) return 0;
    if (sched_getaffinity(0, sizeof *old, old)) return 0;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(0, &set);
    return sched_setaffinity(0, sizeof set, &set) == 0;
}

static void rpi4_syspin_end(int on, const cpu_set_t* old) {
    if (!on) return;
    sched_setaffinity(0, sizeof *old, old);
    rt_log("[linux] SDL helper threads made on cpu0 (SR_NO_SYSPIN=1: all cores)");
}
#endif
