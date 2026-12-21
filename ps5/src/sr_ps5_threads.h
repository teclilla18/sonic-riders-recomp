/*
 * Sonic Riders for the PlayStation 5 - the runtime's C11 threads are this port's (src/c11threads.c).
 *
 * Mesa's RADV archive, which the title links whole, carries its own C11 threads (src/c11/impl/threads_posix.c)
 * under the same names. Its constants are Mesa's (c11/threads.h: thrd_success 0, thrd_timedout 1), and the
 * runtime is compiled against the SDK's threads.h, which is FreeBSD's (thrd_success 4, thrd_timedout 5): calling
 * Mesa's would turn every success into a failure. So the runtime's calls, and src/c11threads.c's definitions, are
 * renamed here (tools/configure_ps5.py passes -include for the runtime's and the console layer's C files), and
 * Mesa keeps its own for itself. C++ is left alone: no C++ file uses C11 threads, and std::call_once must keep
 * its name.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once
#ifndef __cplusplus
#define call_once sr_call_once
#define cnd_broadcast sr_cnd_broadcast
#define cnd_destroy sr_cnd_destroy
#define cnd_init sr_cnd_init
#define cnd_signal sr_cnd_signal
#define cnd_timedwait sr_cnd_timedwait
#define cnd_wait sr_cnd_wait
#define mtx_destroy sr_mtx_destroy
#define mtx_init sr_mtx_init
#define mtx_lock sr_mtx_lock
#define mtx_timedlock sr_mtx_timedlock
#define mtx_trylock sr_mtx_trylock
#define mtx_unlock sr_mtx_unlock
#define thrd_create sr_thrd_create
#define thrd_current sr_thrd_current
#define thrd_detach sr_thrd_detach
#define thrd_equal sr_thrd_equal
#define thrd_exit sr_thrd_exit
#define thrd_join sr_thrd_join
#define thrd_sleep sr_thrd_sleep
#define thrd_yield sr_thrd_yield
#define tss_create sr_tss_create
#define tss_delete sr_tss_delete
#define tss_get sr_tss_get
#define tss_set sr_tss_set
#endif
