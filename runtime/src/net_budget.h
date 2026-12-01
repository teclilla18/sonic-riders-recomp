/* Input packet budget (netplay.c net_send_input_to; tested by tests/net_budget_test.c).
 *
 * How many frames one input packet may carry: its seats' inputs (8 bytes each per frame) after the 14-byte header,
 * with room kept for 8 checksums, inside the transport's budget. The relay server refuses DATA payloads above
 * RELAY_MAX_PAYLOAD (relay.h); other paths stay under NET_SAFE_UDP so no network has to split the datagram. Sending
 * the oldest frames first still makes progress: the next packet carries the rest. (A fixed 32 frames reached 1,102
 * bytes at 4 players, which the relay refused, so a room with a long round trip stopped; 2026-12-01.) */
#pragma once
#include <stdint.h>

enum { NET_SAFE_UDP = 1200, NET_INPUT_HEADER = 14, NET_SUMS_ROOM = 8 * 8, NET_MAX_BATCH = 32 };

static inline uint32_t netplay_input_batch(int seats, int budget) {
    int per_frame = (seats > 0 ? seats : 1) * 8;
    int n = (budget - NET_INPUT_HEADER - NET_SUMS_ROOM) / per_frame;
    return n < 1 ? 1u : n > NET_MAX_BATCH ? (uint32_t)NET_MAX_BATCH : (uint32_t)n;
}
