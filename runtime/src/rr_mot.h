/* The compiled one-keyframe subset of rrmot. Clips carry authored corrections
 * and a native skeleton signature. Native rest matrices are read from the model. */
#ifndef RR_MOT_H
#define RR_MOT_H

#include "rr_anim.h"

typedef struct {
    unsigned node;
    RrMtx correction;
} RrMotTrack;

#include "rrmot_sonic_start.h"

static int rr_mot_sonic_start(const RrSkel* sk, RrPose* pose) {
    if (sk->n != SONIC_START_NODE_COUNT || sk->signature != SONIC_START_SIGNATURE) return 0;
    RrPose result;
    unsigned track = 0;
    for (int node = 0; node < sk->n; node++) {
        int parent = sk->parent[node];
        if (!sk->has_rest[node]) return 0;
        RrMtx model, local;
        memcpy(model, sk->rest[node], sizeof model);
        if (track < sizeof sonic_start_tracks / sizeof sonic_start_tracks[0] &&
            sonic_start_tracks[track].node == (unsigned)node)
            rr_m_mul(model, sonic_start_tracks[track++].correction, model);
        if (parent >= 0) {
            RrMtx inverse;
            if (!rr_m_inv(inverse, sk->rest[parent])) return 0;
            rr_m_mul(local, inverse, model);
        } else {
            memcpy(local, model, sizeof local);
        }
        for (int i = 0; i < 3; i++) {
            float column[3] = {local[0][i], local[1][i], local[2][i]};
            result.s[node][i] = rr_len3(column);
            result.t[node][i] = local[i][3];
        }
        rr_q_from_m(result.q[node], local);
    }
    for (int i = 0; i < 3; i++) result.t[0][i] += sonic_start_root[i];
    /* Hide the stock board on its own native node. */
    memset(result.s[2], 0, sizeof result.s[2]);
    memcpy(pose->t, result.t, (size_t)sk->n * sizeof result.t[0]);
    memcpy(pose->q, result.q, (size_t)sk->n * sizeof result.q[0]);
    memcpy(pose->s, result.s, (size_t)sk->n * sizeof result.s[0]);
    return 1;
}

#endif
