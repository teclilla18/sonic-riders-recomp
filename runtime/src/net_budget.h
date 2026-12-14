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

/* PROTO 7 (netplay.c net_send_input_to): a 24-byte header (MAXP = 4 acknowledgements) and one section per player
 * (6-byte head + 8 bytes a frame); every section carries the same number of frames at most. */
enum { NET_INPUT_HEADER_V7 = 8 + 4 * 4, NET_SECTION_HEAD = 6 };
static inline uint32_t netplay_input_batch_v7(int sections, int budget) {
    int s = sections > 0 ? sections : 1;
    int n = (budget - NET_INPUT_HEADER_V7 - NET_SUMS_ROOM - s * NET_SECTION_HEAD) / (s * 8);
    return n < 1 ? 1u : n > NET_MAX_BATCH ? (uint32_t)NET_MAX_BATCH : (uint32_t)n;
}
static inline uint32_t netplay_input_batch(int seats, int budget) {
    int per_frame = (seats > 0 ? seats : 1) * 8;
    int n = (budget - NET_INPUT_HEADER - NET_SUMS_ROOM) / per_frame;
    return n < 1 ? 1u : n > NET_MAX_BATCH ? (uint32_t)NET_MAX_BATCH : (uint32_t)n;
}
