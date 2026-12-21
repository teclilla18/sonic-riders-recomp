/*
 * Sonic Riders for the PlayStation 5 - C11 threads (<threads.h>) on pthreads.
 *
 * The SDK has FreeBSD's threads.h, but no module a title loads exports thrd_create, mtx_lock or cnd_wait
 * (FreeBSD keeps them in libstdthreads, which the console does not have). The runtime's scheduler, renderer
 * and device threads use them, so they are made here the way FreeBSD's libstdthreads makes them: each type
 * is the pthread type (threads.h: thrd_t is pthread_t, mtx_t pthread_mutex_t, cnd_t pthread_cond_t, tss_t
 * pthread_key_t, once_flag pthread_once_t). Threads made here go through the platform layer's
 * pthread_create wrap (tools/link-title.sh), so they get a 2 MiB stack in direct memory.
 *
 * SPDX-License-Identifier: MIT
 */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdlib.h>
#include <threads.h>
#include <time.h>

#include "sr_ps5.h"

int
timespec_get(struct timespec *ts, int base)
{
   if (base != TIME_UTC || clock_gettime(CLOCK_REALTIME, ts) != 0)
      return 0;
   return base;
}

struct start {
   thrd_start_t func;
   void *arg;
};

static void *
thread_start(void *p)
{
   struct start s = *(struct start *)p;
   free(p);
   return (void *)(intptr_t)s.func(s.arg);
}

int
thrd_create(thrd_t *thr, thrd_start_t func, void *arg)
{
   struct start *s = malloc(sizeof(*s));
   if (s == NULL)
      return thrd_nomem;
   s->func = func;
   s->arg = arg;
   const int r = pthread_create((pthread_t *)thr, NULL, thread_start, s);
   if (r != 0) {
      free(s);
      return r == EAGAIN ? thrd_nomem : thrd_error;
   }
   return thrd_success;
}

thrd_t
thrd_current(void)
{
   return (thrd_t)pthread_self();
}

int
thrd_detach(thrd_t thr)
{
   return pthread_detach((pthread_t)thr) == 0 ? thrd_success : thrd_error;
}

int
thrd_equal(thrd_t a, thrd_t b)
{
   return pthread_equal((pthread_t)a, (pthread_t)b);
}

_Noreturn void
thrd_exit(int res)
{
   pthread_exit((void *)(intptr_t)res);
}

int
thrd_join(thrd_t thr, int *res)
{
   void *value;
   if (pthread_join((pthread_t)thr, &value) != 0)
      return thrd_error;
   if (res != NULL)
      *res = (int)(intptr_t)value;
   return thrd_success;
}

int
thrd_sleep(const struct timespec *duration, struct timespec *remaining)
{
   if (nanosleep(duration, remaining) == 0)
      return 0;
   return errno == EINTR ? -1 : -2;
}

void
thrd_yield(void)
{
   sched_yield();
}

int
mtx_init(mtx_t *mtx, int type)
{
   pthread_mutexattr_t attr;
   if (pthread_mutexattr_init(&attr) != 0)
      return thrd_error;
   int kind = PTHREAD_MUTEX_NORMAL;
   if (type & mtx_recursive)
      kind = PTHREAD_MUTEX_RECURSIVE;
   if (pthread_mutexattr_settype(&attr, kind) != 0 || pthread_mutex_init((pthread_mutex_t *)mtx, &attr) != 0) {
      pthread_mutexattr_destroy(&attr);
      return thrd_error;
   }
   pthread_mutexattr_destroy(&attr);
   return thrd_success;
}

void
mtx_destroy(mtx_t *mtx)
{
   pthread_mutex_destroy((pthread_mutex_t *)mtx);
}

int
mtx_lock(mtx_t *mtx)
{
   return pthread_mutex_lock((pthread_mutex_t *)mtx) == 0 ? thrd_success : thrd_error;
}

int
mtx_timedlock(mtx_t *restrict mtx, const struct timespec *restrict ts)
{
   switch (pthread_mutex_timedlock((pthread_mutex_t *)mtx, ts)) {
   case 0:
      return thrd_success;
   case ETIMEDOUT:
      return thrd_timedout;
   default:
      return thrd_error;
   }
}

int
mtx_trylock(mtx_t *mtx)
{
   switch (pthread_mutex_trylock((pthread_mutex_t *)mtx)) {
   case 0:
      return thrd_success;
   case EBUSY:
      return thrd_busy;
   default:
      return thrd_error;
   }
}

int
mtx_unlock(mtx_t *mtx)
{
   return pthread_mutex_unlock((pthread_mutex_t *)mtx) == 0 ? thrd_success : thrd_error;
}

int
cnd_init(cnd_t *cond)
{
   switch (pthread_cond_init((pthread_cond_t *)cond, NULL)) {
   case 0:
      return thrd_success;
   case ENOMEM:
      return thrd_nomem;
   default:
      return thrd_error;
   }
}

void
cnd_destroy(cnd_t *cond)
{
   pthread_cond_destroy((pthread_cond_t *)cond);
}

int
cnd_broadcast(cnd_t *cond)
{
   return pthread_cond_broadcast((pthread_cond_t *)cond) == 0 ? thrd_success : thrd_error;
}

int
cnd_signal(cnd_t *cond)
{
   return pthread_cond_signal((pthread_cond_t *)cond) == 0 ? thrd_success : thrd_error;
}

int
cnd_wait(cnd_t *cond, mtx_t *mtx)
{
   return pthread_cond_wait((pthread_cond_t *)cond, (pthread_mutex_t *)mtx) == 0 ? thrd_success : thrd_error;
}

/* An absolute TIME_UTC time (timespec_get above reads CLOCK_REALTIME), which is the clock a condition
 * variable made with no attributes waits on. */
int
cnd_timedwait(cnd_t *restrict cond, mtx_t *restrict mtx, const struct timespec *restrict ts)
{
   switch (pthread_cond_timedwait((pthread_cond_t *)cond, (pthread_mutex_t *)mtx, ts)) {
   case 0:
      return thrd_success;
   case ETIMEDOUT:
      return thrd_timedout;
   default:
      return thrd_error;
   }
}

void
call_once(once_flag *flag, void (*func)(void))
{
   pthread_once((pthread_once_t *)flag, func);
}

int
tss_create(tss_t *key, tss_dtor_t dtor)
{
   return pthread_key_create((pthread_key_t *)key, dtor) == 0 ? thrd_success : thrd_error;
}

void
tss_delete(tss_t key)
{
   pthread_key_delete((pthread_key_t)key);
}

void *
tss_get(tss_t key)
{
   return pthread_getspecific((pthread_key_t)key);
}

int
tss_set(tss_t key, void *val)
{
   return pthread_setspecific((pthread_key_t)key, val) == 0 ? thrd_success : thrd_error;
}
