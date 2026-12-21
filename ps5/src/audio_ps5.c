/*
 * Sonic Riders for the PlayStation 5 - sound: the mixed AX frames (32 kHz stereo, ax.c on the game's side)
 * to the console's 48 kHz output (src/platform.c's audio thread, 256 frames at a time).
 *
 * The game's 32 kHz is resampled 2:3 with linear interpolation, as on the Switch (audio_switch.c), into a ring
 * the output thread reads. The AI clock (dsp.c) keeps the game's pace, the output its own: when the ring is
 * full the newest sound is dropped instead of waiting, and when it runs dry the output plays silence, so neither
 * side ever waits on the other.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "platform.h"
#include "runtime.h"

#define RING 16384u     /* stereo frames at 48 kHz: 341 ms */
#define START_FILL 1536 /* 32 ms queued before the output starts, and again after it ran dry */
#define MAX_FILL 9600   /* 200 ms: more is dropped, so the delay stays short */

static uint32_t g_ring[RING]; /* left in the low half */
static _Atomic uint32_t g_head, g_tail; /* written by the output thread / the game's side */
static _Atomic int g_paused;
static _Atomic uint64_t g_dropped, g_short;
static int g_state; /* 0 not started, 1 running, -1 no output */
static int g_primed;
static int16_t g_last_l, g_last_r;
static uint32_t g_phase; /* 32 kHz -> 48 kHz position, 16.16 */

static void
fill(int16_t *frames, int count, void *user)
{
   (void)user;
   uint32_t head = atomic_load_explicit(&g_head, memory_order_relaxed);
   const uint32_t tail = atomic_load_explicit(&g_tail, memory_order_acquire);
   uint32_t have = tail - head;
   if (atomic_load(&g_paused)) {
      atomic_store_explicit(&g_head, tail, memory_order_release); /* what was queued is dropped */
      memset(frames, 0, (size_t)count * 4);
      return;
   }
   if (!g_primed) {
      if (have < START_FILL) {
         memset(frames, 0, (size_t)count * 4);
         return;
      }
      g_primed = 1;
   }
   int i = 0;
   for (; i < count && have; i++, have--) {
      const uint32_t v = g_ring[head++ % RING];
      frames[2 * i] = (int16_t)(v & 0xFFFF);
      frames[2 * i + 1] = (int16_t)(v >> 16);
   }
   if (i < count) {
      memset(frames + 2 * i, 0, (size_t)(count - i) * 4);
      atomic_fetch_add(&g_short, 1);
      g_primed = 0; /* wait for a little to queue again rather than click every grain */
   }
   atomic_store_explicit(&g_head, head, memory_order_release);
}

static void
put(int16_t l, int16_t r)
{
   const uint32_t tail = atomic_load_explicit(&g_tail, memory_order_relaxed);
   const uint32_t head = atomic_load_explicit(&g_head, memory_order_acquire);
   if (tail - head >= MAX_FILL) {
      atomic_fetch_add(&g_dropped, 1);
      return;
   }
   g_ring[tail % RING] = (uint32_t)(uint16_t)l | (uint32_t)(uint16_t)r << 16;
   atomic_store_explicit(&g_tail, tail + 1, memory_order_release);
}

void
platform_audio_push(const int16_t *lr, unsigned frames)
{
   int online_loading(void);
   if (online_loading() || atomic_load(&g_paused))
      return;
   if (g_state == 0) {
      g_state = audio_start(fill, NULL) ? 1 : -1;
      rt_log("[audio] %s", g_state > 0 ? "48 kHz output started (the game's 32 kHz resampled)" : "no sound output");
   }
   if (g_state < 0)
      return;
   /* each input frame advances 2/3 of an output frame: outputs at the positions between the last sample
    * and this one */
   for (unsigned i = 0; i < frames; i++) {
      const int16_t l = lr[2 * i], r = lr[2 * i + 1];
      while (g_phase < 0x10000) {
         const int64_t f = (int64_t)g_phase;
         put((int16_t)(g_last_l + (((int64_t)l - g_last_l) * f >> 16)),
             (int16_t)(g_last_r + (((int64_t)r - g_last_r) * f >> 16)));
         g_phase += 0x10000 * 2 / 3;
      }
      g_phase -= 0x10000;
      g_last_l = l;
      g_last_r = r;
   }
   static uint64_t last_report;
   const uint64_t now = platform_now_ns();
   if (now - last_report > 60000000000ull) {
      last_report = now;
      const uint64_t dropped = atomic_exchange(&g_dropped, 0), short_ = atomic_exchange(&g_short, 0);
      if (dropped || short_)
         rt_log("[audio] last minute: %llu frames dropped (output behind), %llu grains short (game behind)",
                (unsigned long long)dropped, (unsigned long long)short_);
   }
}

/* stop the output and drop what is queued (and take it up again) */
void
platform_audio_pause(int on)
{
   atomic_store(&g_paused, on != 0);
}

void
platform_audio_shutdown(void)
{
   if (g_state > 0)
      audio_stop();
   g_state = -1;
}
