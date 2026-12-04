/* rr-anim pose sources (render only, see rr_anim.c).
 *
 * Testing / exploring Sonic's skeleton (R1):
 *   SR_RRANIM_ROT="node:x,y,z;node:x,y,z"  turn nodes by these degrees (applied after the game's rotation)
 *   SR_RRANIM_HIDE="a,b,c"                 scale these nodes to zero (and everything under them) */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "rr_anim.h"

enum { MAXN = 160 };

static int g_init;
static float g_rot[MAXN][3];
static unsigned char g_has_rot[MAXN], g_hide[MAXN];

static void parse_env(void) {
    if (g_init) return;
    g_init = 1;
    const char* e = getenv("SR_RRANIM_ROT");
    while (e && *e) {
        int node = atoi(e);
        const char* c = strchr(e, ':');
        if (!c) break;
        float v[3] = {0, 0, 0};
        v[0] = (float)atof(c + 1);
        const char* p = strchr(c + 1, ',');
        const char* end = strchr(c + 1, ';');
        if (p && (!end || p < end)) {
            v[1] = (float)atof(p + 1);
            p = strchr(p + 1, ',');
            if (p && (!end || p < end)) v[2] = (float)atof(p + 1);
        }
        if (node >= 0 && node < MAXN) {
            memcpy(g_rot[node], v, sizeof v);
            g_has_rot[node] = 1;
        }
        e = end ? end + 1 : NULL;
    }
    e = getenv("SR_RRANIM_HIDE");
    while (e && *e) {
        int node = atoi(e);
        if (node >= 0 && node < MAXN) g_hide[node] = 1;
        e = strchr(e, ',');
        if (e) e++;
    }
}

static void q_mul(float* o, const float* a, const float* b) {
    float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    float y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    float z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    o[0] = x; o[1] = y; o[2] = z; o[3] = w;
}

/* rotation X then Y then Z (degrees), as a quaternion */
static void q_euler(float* q, const float* deg) {
    const float k = 3.14159265f / 360.0f;
    float qx[4] = {sinf(deg[0] * k), 0, 0, cosf(deg[0] * k)};
    float qy[4] = {0, sinf(deg[1] * k), 0, cosf(deg[1] * k)};
    float qz[4] = {0, 0, sinf(deg[2] * k), cosf(deg[2] * k)};
    float t[4];
    q_mul(t, qz, qy);
    q_mul(q, t, qx);
}

void rr_pose_apply(int racer, float* t, float* q, float* s, int n, const int16_t* parent) {
    (void)racer;
    (void)t;
    parse_env();
    for (int i = 0; i < n && i < MAXN; i++) {
        if (g_has_rot[i]) {
            float d[4], r[4];
            q_euler(d, g_rot[i]);
            q_mul(r, q + 4 * i, d);
            memcpy(q + 4 * i, r, sizeof r);
        }
        int hidden = g_hide[i];
        for (int p = parent[i]; !hidden && p >= 0 && p < i; p = parent[p]) hidden = g_hide[p];
        if (hidden) s[3 * i] = s[3 * i + 1] = s[3 * i + 2] = 0.0f;
    }
}
