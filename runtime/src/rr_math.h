/* rr-anim math: 3x4 matrices (GameCube Mtx layout: rows, column vectors, column 3 = translation), quaternions
 * (x y z w) and small vector helpers. Header-only, shared by rr_anim.c and the pose sources. */
#ifndef RR_MATH_H
#define RR_MATH_H
#include <math.h>
#include <string.h>

typedef float RrMtx[3][4];

static inline void rr_m_mul(RrMtx o, const RrMtx a, const RrMtx b) {
    RrMtx t;
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 4; k++)
            t[r][k] = a[r][0] * b[0][k] + a[r][1] * b[1][k] + a[r][2] * b[2][k] + (k == 3 ? a[r][3] : 0.0f);
    memcpy(o, t, sizeof t);
}

static inline int rr_m_inv(RrMtx o, const RrMtx m) {
    float a = m[0][0], b = m[0][1], c = m[0][2], d = m[1][0], e = m[1][1], f = m[1][2], g = m[2][0], h = m[2][1],
          i = m[2][2];
    float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    float det = a * A + b * B + c * C;
    if (fabsf(det) < 1e-12f) return 0;
    float s = 1.0f / det;
    RrMtx t;
    t[0][0] = A * s; t[0][1] = -(b * i - c * h) * s; t[0][2] = (b * f - c * e) * s;
    t[1][0] = B * s; t[1][1] = (a * i - c * g) * s;  t[1][2] = -(a * f - c * d) * s;
    t[2][0] = C * s; t[2][1] = -(a * h - b * g) * s; t[2][2] = (a * e - b * d) * s;
    for (int r = 0; r < 3; r++) t[r][3] = -(t[r][0] * m[0][3] + t[r][1] * m[1][3] + t[r][2] * m[2][3]);
    memcpy(o, t, sizeof t);
    return 1;
}

/* T(t) * R(q) * S(s) */
static inline void rr_m_trs(RrMtx o, const float t[3], const float q[4], const float s[3]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float R[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
                     {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
                     {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)}};
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) o[r][k] = R[r][k] * s[k];
        o[r][3] = t[r];
    }
}

static inline void rr_q_mul(float* o, const float* a, const float* b) {
    float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    float y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    float z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    o[0] = x; o[1] = y; o[2] = z; o[3] = w;
}

static inline void rr_q_norm(float* q) {
    float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (l < 1e-12f) { q[0] = q[1] = q[2] = 0; q[3] = 1; return; }
    for (int i = 0; i < 4; i++) q[i] /= l;
}

/* rotation of a 3x3 (scale removed column by column) as a quaternion */
static inline void rr_q_from_m(float* q, const RrMtx m) {
    float c[3][3];
    for (int k = 0; k < 3; k++) {
        float l = sqrtf(m[0][k] * m[0][k] + m[1][k] * m[1][k] + m[2][k] * m[2][k]);
        if (l < 1e-20f) l = 1;
        for (int r = 0; r < 3; r++) c[r][k] = m[r][k] / l;
    }
    float tr = c[0][0] + c[1][1] + c[2][2];
    if (tr > 0) {
        float s = sqrtf(tr + 1.0f) * 2;
        q[3] = 0.25f * s; q[0] = (c[2][1] - c[1][2]) / s; q[1] = (c[0][2] - c[2][0]) / s; q[2] = (c[1][0] - c[0][1]) / s;
    } else if (c[0][0] > c[1][1] && c[0][0] > c[2][2]) {
        float s = sqrtf(1.0f + c[0][0] - c[1][1] - c[2][2]) * 2;
        q[3] = (c[2][1] - c[1][2]) / s; q[0] = 0.25f * s; q[1] = (c[0][1] + c[1][0]) / s; q[2] = (c[0][2] + c[2][0]) / s;
    } else if (c[1][1] > c[2][2]) {
        float s = sqrtf(1.0f + c[1][1] - c[0][0] - c[2][2]) * 2;
        q[3] = (c[0][2] - c[2][0]) / s; q[0] = (c[0][1] + c[1][0]) / s; q[1] = 0.25f * s; q[2] = (c[1][2] + c[2][1]) / s;
    } else {
        float s = sqrtf(1.0f + c[2][2] - c[0][0] - c[1][1]) * 2;
        q[3] = (c[1][0] - c[0][1]) / s; q[0] = (c[0][2] + c[2][0]) / s; q[1] = (c[1][2] + c[2][1]) / s; q[2] = 0.25f * s;
    }
    rr_q_norm(q);
}

/* axis-angle (axis need not be unit), radians */
static inline void rr_q_axis(float* q, const float* axis, float ang) {
    float l = sqrtf(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    if (l < 1e-12f) { q[0] = q[1] = q[2] = 0; q[3] = 1; return; }
    float s = sinf(ang * 0.5f) / l;
    q[0] = axis[0] * s; q[1] = axis[1] * s; q[2] = axis[2] * s; q[3] = cosf(ang * 0.5f);
}

/* the shortest rotation taking direction a to direction b */
static inline void rr_q_from_to(float* q, const float* a, const float* b) {
    float la = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), lb = sqrtf(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
    if (la < 1e-12f || lb < 1e-12f) { q[0] = q[1] = q[2] = 0; q[3] = 1; return; }
    float u[3] = {a[0] / la, a[1] / la, a[2] / la}, v[3] = {b[0] / lb, b[1] / lb, b[2] / lb};
    float d = u[0] * v[0] + u[1] * v[1] + u[2] * v[2];
    if (d < -0.999999f) {  /* opposite: any perpendicular axis */
        float ax[3] = {0, -u[2], u[1]};
        if (fabsf(u[0]) > 0.9f) { ax[0] = u[2]; ax[1] = 0; ax[2] = -u[0]; }
        rr_q_axis(q, ax, 3.14159265f);
        return;
    }
    q[0] = u[1] * v[2] - u[2] * v[1];
    q[1] = u[2] * v[0] - u[0] * v[2];
    q[2] = u[0] * v[1] - u[1] * v[0];
    q[3] = 1.0f + d;
    rr_q_norm(q);
}

static inline void rr_q_rotate(float* o, const float* q, const float* v) {
    float p[4] = {v[0], v[1], v[2], 0}, qc[4] = {-q[0], -q[1], -q[2], q[3]}, t[4], r[4];
    rr_q_mul(t, q, p);
    rr_q_mul(r, t, qc);
    o[0] = r[0]; o[1] = r[1]; o[2] = r[2];
}

static inline void rr_q_slerp(float* o, const float* a, const float* b, float t) {
    float bb[4] = {b[0], b[1], b[2], b[3]};
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    if (d < 0) { d = -d; for (int i = 0; i < 4; i++) bb[i] = -bb[i]; }
    float ka, kb;
    if (d > 0.9995f) { ka = 1 - t; kb = t; }
    else {
        float th = acosf(d), s = sinf(th);
        ka = sinf((1 - t) * th) / s;
        kb = sinf(t * th) / s;
    }
    for (int i = 0; i < 4; i++) o[i] = ka * a[i] + kb * bb[i];
    rr_q_norm(o);
}

static inline float rr_len3(const float* v) { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
static inline void rr_norm3(float* v) {
    float l = rr_len3(v);
    if (l > 1e-12f) { v[0] /= l; v[1] /= l; v[2] /= l; }
}
static inline void rr_cross(float* o, const float* a, const float* b) {
    float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    o[0] = x; o[1] = y; o[2] = z;
}
static inline float rr_dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

#endif
