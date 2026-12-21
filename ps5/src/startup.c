/*
 * Sonic Riders for the PlayStation 5 - what runs before main.
 *
 * The runtime has its own main (runtime/src/main.c), so the console's start-up is a constructor, as in
 * PS5_Dusklight and the Brawl Recompiled port: standard error into klog and the splash dismissed, and the
 * floating-point state every other x86-64 system starts in. ps5_title_notify puts a line on the console's
 * screen (a missing disc image, a fatal error).
 *
 * SPDX-License-Identifier: MIT
 */
#include <ps5platform/fp.h>

#include <stddef.h>
#include <string.h>

#include "platform.h"

/* The notification request as PS5 payloads send it (libkernel_web exports the call). */
struct ps5_notify_request {
   char reserved[45];
   char message[3075];
};
int sceKernelSendNotificationRequest(int device, struct ps5_notify_request *request, size_t size,
                                     int blocking);

void
ps5_title_notify(const char *text)
{
   struct ps5_notify_request request;
   memset(&request, 0, sizeof(request));
   strncpy(request.message, text, sizeof(request.message) - 1);
   ps5_say("notify: %s", text);
   (void)sceKernelSendNotificationRequest(0, &request, sizeof(request), 0);
}

__attribute__((constructor)) static void
ps5_startup(void)
{
   ps5_console_init(PS5_TITLE_NAME);
   /* A title starts with MXCSR 0x9fe0 (flush-to-zero and denormals-are-zero on). The recompiled game is
    * written for 0x1f80, as every PC build runs it. Threads made through the platform pthread_create wrap
    * inherit this. */
   ps5_fp_ieee();
}
