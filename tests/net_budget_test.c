/* The input packet budget (runtime/src/net_budget.h): for 1-16 seats on both transports, every packet fits and no
 * smaller batch was chosen than fits. Build and run: cc -Iruntime/src tests/net_budget_test.c -o net_budget_test */
#include <stdio.h>
#include "net_budget.h"

enum { RELAY_MAX_PAYLOAD = 1024 }; /* relay.h and server/relay/proto.go maxPayload */

int main(void) {
    const int budgets[2] = {RELAY_MAX_PAYLOAD, NET_SAFE_UDP};
    int bad = 0;
    for (int b = 0; b < 2; b++)
        for (int seats = 1; seats <= 16; seats++) {
            uint32_t n = netplay_input_batch(seats, budgets[b]);
            int size = NET_INPUT_HEADER + (int)n * seats * 8 + NET_SUMS_ROOM;
            int bigger = NET_INPUT_HEADER + (int)(n + 1) * seats * 8 + NET_SUMS_ROOM;
            if (n < 1 || n > NET_MAX_BATCH || size > budgets[b] || (n < NET_MAX_BATCH && bigger <= budgets[b])) {
                printf("FAIL: %d seats, budget %d: %u frames = %d bytes\n", seats, budgets[b], n, size);
                bad++;
            }
        }
    if (netplay_input_batch(4, RELAY_MAX_PAYLOAD) >= 32) {
        printf("FAIL: 4 seats still get 32 frames\n");
        bad++;
    }
    for (int b = 0; b < 2; b++)  /* PROTO 7: one section per player (MAXP 4: up to 3 sections from the host) */
        for (int sec = 1; sec <= 4; sec++) {
            uint32_t n = netplay_input_batch_v7(sec, budgets[b]);
            int size = NET_INPUT_HEADER_V7 + sec * (NET_SECTION_HEAD + (int)n * 8) + NET_SUMS_ROOM;
            if (n < 1 || n > NET_MAX_BATCH || size > budgets[b]) {
                printf("FAIL v7: %d sections, budget %d: %u frames = %d bytes\n", sec, budgets[b], n, size);
                bad++;
            }
        }
    if (bad) printf("net_budget_test: %d failures\n", bad);
    else printf("net_budget_test: all budgets fit (1-16 seats, relay and UDP)\n");
    return bad != 0;
}
