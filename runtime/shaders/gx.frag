// GX ubershader (part of the shared GLSL; see runtime/shaders/README.md for the prelude macros)
VARY(0) in vec4 v_col0;
VARY(1) in vec4 v_col1;
VARY(2) in vec3 v_tex0;
 VARY(3) in vec3 v_tex1;
 VARY(4) in vec3 v_tex2;
 VARY(5) in vec3 v_tex3;

VARY(6) in vec3 v_tex4;
 VARY(7) in vec3 v_tex5;
 VARY(8) in vec3 v_tex6;
 VARY(9) in vec3 v_tex7;
#ifdef PERPIXEL_LIGHT
/* PC per-pixel lighting (setting char_light): the XF colour channels evaluated per pixel for lit 3D draws
   (characters, boards, objects) from the interpolated position and normal, instead of per vertex */
in vec3 v_pv; in vec3 v_n; in vec4 v_vc0; in vec4 v_vc1;
uniform int u_perpixel;
uniform sampler2D u_city;
uniform vec4 u_local_light;  /* inverse viewport size, intensity, reserved */
vec4 g_col0, g_col1;
#define COL0 g_col0
#define COL1 g_col1
//@gx_light
#else
#define COL0 v_col0
#define COL1 v_col1
#endif

SAMPLER(0) uniform sampler2D u_tex0;
SAMPLER(1) uniform sampler2D u_tex1;
SAMPLER(2) uniform sampler2D u_tex2;
SAMPLER(3) uniform sampler2D u_tex3;
SAMPLER(4) uniform sampler2D u_tex4;
SAMPLER(5) uniform sampler2D u_tex5;
SAMPLER(6) uniform sampler2D u_tex6;
SAMPLER(7) uniform sampler2D u_tex7;
layout(location = 0) out vec4 o_color;            // color, and the alpha the EFB stores
#ifdef GX_SINGLE_SOURCE
vec4 o_blend;  // no dualSrcBlend feature: dead private output, removed by the SPIR-V compiler
#else
layout(location = 0, index = 1) out vec4 o_blend;  // .a: the TEV alpha the blend factors use
#endif
vec3 coord(uint i) {
  return i == 0u ? v_tex0 : i == 1u ? v_tex1 : i == 2u ? v_tex2 : i == 3u ? v_tex3 :
         i == 4u ? v_tex4 : i == 5u ? v_tex5 : i == 6u ? v_tex6 : v_tex7;
}
#if GX_INDIRECT
vec2 map_size(uint m) {
  ivec2 s = m == 0u ? textureSize(u_tex0, 0) : m == 1u ? textureSize(u_tex1, 0) : m == 2u ? textureSize(u_tex2, 0) :
            m == 3u ? textureSize(u_tex3, 0) : m == 4u ? textureSize(u_tex4, 0) : m == 5u ? textureSize(u_tex5, 0) :
            m == 6u ? textureSize(u_tex6, 0) : textureSize(u_tex7, 0);
  return vec2(s);
}
#endif
vec4 sample_map(uint m, vec2 uv) {
  if (m == 0u) return texture(u_tex0, uv); if (m == 1u) return texture(u_tex1, uv);
  if (m == 2u) return texture(u_tex2, uv); if (m == 3u) return texture(u_tex3, uv);
  if (m == 4u) return texture(u_tex4, uv); if (m == 5u) return texture(u_tex5, uv);
  if (m == 6u) return texture(u_tex6, uv); return texture(u_tex7, uv);
}
// Control registers (what decides the shader's control flow) are read with CBP(): the uniform here;
// in a specialized build (tools/gen_shaders.py, SPECIALIZED) a generated function of constants, so
// the compiler folds the branches away. Register values (colors, refs, matrices) stay BP().
#ifndef SPECIALIZED
#define CBP(i) BP(i)
#endif
// No runtime indexing of vectors or local arrays below: uam (deko3d) miscompiles it or spills it
// to scratch memory (see gx_common.glsl), so components and TEV inputs are picked with selects.
/* a GX 20-bit float (11-bit mantissa, 8-bit exponent, sign at bit 19), as the fog registers hold them */
float gx_float(uint v) { return uintBitsToFloat((bits(v, 19, 1) << 31) | (bits(v, 11, 8) << 23) | (bits(v, 0, 11) << 12)); }
float comp(vec4 v, uint c) { return c == 0u ? v.x : c == 1u ? v.y : c == 2u ? v.z : v.w; }
vec4 swizzle(vec4 c, uint table) {
  uint lo = CBP(0xF6 + int(table) * 2), hi = CBP(0xF7 + int(table) * 2);
  return vec4(comp(c, bits(lo, 0, 2)), comp(c, bits(lo, 2, 2)), comp(c, bits(hi, 0, 2)), comp(c, bits(hi, 2, 2)));
}
float s11(uint v) { return float(int(v << 21u) >> 21) / 255.0; }
vec4 tev_reg(int r) {  /* r: 0 PREV, 1-3 C0-C2 (initial values) */
  uint ra = BP(0xE0 + 2 * r), bg = BP(0xE1 + 2 * r);
  return vec4(s11(bits(ra, 0, 11)), s11(bits(bg, 12, 11)), s11(bits(bg, 0, 11)), s11(bits(ra, 12, 11)));
}
vec4 konst_reg(int k) {
  uint ra = KR(2 * k), bg = KR(2 * k + 1);
  return vec4(float(bits(ra, 0, 8)), float(bits(bg, 12, 8)), float(bits(bg, 0, 8)), float(bits(ra, 12, 8))) / 255.0;
}
vec3 kcolor(uint sel) {
  if (sel < 8u) return vec3(1.0 - float(sel) / 8.0);
  if (sel >= 12u && sel < 16u) return konst_reg(int(sel) - 12).rgb;
  if (sel >= 16u) { vec4 k = konst_reg(int(sel & 3u)); return vec3(comp(k, (sel - 16u) >> 2)); }
  return vec3(0.0);
}
float kalpha(uint sel) {
  if (sel < 8u) return 1.0 - float(sel) / 8.0;
  if (sel >= 16u) { vec4 k = konst_reg(int(sel & 3u)); return comp(k, (sel - 16u) >> 2); }
  return 0.0;
}
bool acmp(float a, uint f, float ref) {
  if (f == 0u) return false; if (f == 1u) return a < ref; if (f == 2u) return a == ref; if (f == 3u) return a <= ref;
  if (f == 4u) return a > ref; if (f == 5u) return a != ref; if (f == 6u) return a >= ref; return true;
}
#if GX_INDIRECT
float si11(uint v) { return float(int(v << 21u) >> 21); }
// indirect stage k (0-3): its texture (RAS1_IREF) at its texture coordinate scaled down by RAS1_SS,
// as the 0-255 values of .abg (s, t, u)
vec3 ind_lookup(int k) {
  uint iref = CBP(0x27), ss = CBP(0x25 + k / 2);
  uint m = bits(iref, 6 * k, 3), c = bits(iref, 6 * k + 3, 3);
  uint s = bits(ss, (k & 1) * 8, 4), t = bits(ss, (k & 1) * 8 + 4, 4);
  vec3 tc = coord(c);
  vec2 uv = tc.xy / (tc.z == 0.0 ? 1.0 : tc.z) / vec2(float(1u << s), float(1u << t));
  return floor(sample_map(m, uv).abg * 255.0 + 0.5);
}
// a TEV stage's indirect offset in texels (IND_CMD `cmd`): format mask, bias, static matrix (1-3);
// the dynamic S/T matrices are not implemented
vec2 ind_offset(uint cmd, vec3 i0, vec3 i1, vec3 i2, vec3 i3) {
  uint bt = bits(cmd, 0, 2), fmt = bits(cmd, 2, 2), bias = bits(cmd, 4, 3), mid = bits(cmd, 9, 4);
  vec3 it = bt == 0u ? i0 : bt == 1u ? i1 : bt == 2u ? i2 : i3;
  it = fmt == 0u ? it : fmt == 1u ? mod(it, 32.0) : fmt == 2u ? mod(it, 16.0) : mod(it, 8.0);
  float bv = fmt == 0u ? -128.0 : 1.0;
  if (bits(bias, 0, 1) != 0u) it.x += bv;
  if (bits(bias, 1, 1) != 0u) it.y += bv;
  if (bits(bias, 2, 1) != 0u) it.z += bv;
  if (mid < 1u || mid > 3u) return vec2(0.0);
  int r = 0x06 + 3 * int(mid - 1u);
  uint ra = BP(r), rb = BP(r + 1), rc = BP(r + 2);
  int sc = int(bits(ra, 22, 2) | (bits(rb, 22, 2) << 2) | (bits(rc, 22, 2) << 4));
  vec2 o = vec2(si11(bits(ra, 0, 11)) * it.x + si11(bits(rb, 0, 11)) * it.y + si11(bits(rc, 0, 11)) * it.z,
                si11(bits(ra, 11, 11)) * it.x + si11(bits(rb, 11, 11)) * it.y + si11(bits(rc, 11, 11)) * it.z);
  return o / 1024.0 * exp2(float(sc - 17));
}
float wrap_ind(float t, uint w) { return w == 0u ? t : w >= 6u ? 0.0 : mod(t, float(512u >> w)); }
#endif
float q8(float v) { return floor(clamp(v, 0.0, 1.0) * 255.0 + 0.5); }
vec4 reg(vec4 r0, vec4 r1, vec4 r2, vec4 r3, uint i) { return i == 0u ? r0 : i == 1u ? r1 : i == 2u ? r2 : r3; }
/* TEV color input (0-15): PREV, APREV, C0, A0, C1, A1, C2, A2, TEXC, TEXA, RASC, RASA, ONE, HALF, KONST, ZERO */
vec3 cinput(uint i, vec4 r0, vec4 r1, vec4 r2, vec4 r3, vec4 tex, vec4 ras, vec3 kc) {
  if (i < 8u) { vec4 r = reg(r0, r1, r2, r3, i >> 1); return (i & 1u) != 0u ? vec3(r.a) : r.rgb; }
  if (i == 8u) return tex.rgb; if (i == 9u) return vec3(tex.a);
  if (i == 10u) return ras.rgb; if (i == 11u) return vec3(ras.a);
  if (i == 12u) return vec3(1.0); if (i == 13u) return vec3(0.5);
  if (i == 14u) return kc; return vec3(0.0);
}
/* TEV alpha input (0-7): APREV, A0, A1, A2, TEXA, RASA, KONST, ZERO */
float ainput(uint i, vec4 r0, vec4 r1, vec4 r2, vec4 r3, vec4 tex, vec4 ras, float ka) {
  if (i < 4u) return reg(r0, r1, r2, r3, i).a;
  if (i == 4u) return tex.a; if (i == 5u) return ras.a; if (i == 6u) return ka; return 0.0;
}
/* one TEV stage; s is a constant in a specialized build (the stages are called one by one) */
void tev_stage(int s, inout vec4 r0, inout vec4 r1, inout vec4 r2, inout vec4 r3
#if GX_INDIRECT
               , int nind, vec3 i0, vec3 i1, vec3 i2, vec3 i3, inout vec2 ind_prev
#endif
               ) {
    uint order = CBP(0x28 + s / 2) >> uint((s & 1) * 12);
    uint cenv = CBP(0xC0 + 2 * s), aenv = CBP(0xC1 + 2 * s);
    vec4 tex = vec4(0.0);
    if (bits(order, 6, 1) != 0u) {
      vec3 tc = coord(bits(order, 3, 3));
      uint map = bits(order, 0, 3);
      vec2 uv = tc.xy / (tc.z == 0.0 ? 1.0 : tc.z);
#if GX_INDIRECT
      uint icmd = CBP(0x10 + s);
      if (nind > 0 && (bits(icmd, 9, 4) != 0u || bits(icmd, 13, 6) != 0u || bits(icmd, 20, 1) != 0u)) {
        vec2 size = map_size(map), t = uv * size;
        t = vec2(wrap_ind(t.x, bits(icmd, 13, 3)), wrap_ind(t.y, bits(icmd, 16, 3)));
        t += ind_offset(icmd, i0, i1, i2, i3);
        if (bits(icmd, 20, 1) != 0u) t += ind_prev;
        ind_prev = t;
        uv = t / size;
      }
#endif
      tex = swizzle(sample_map(map, uv), bits(aenv, 2, 2));
    }
    uint ch = bits(order, 7, 3);
    vec4 ras = ch == 0u ? COL0 : ch == 1u ? COL1 : vec4(0.0);
    ras = swizzle(clamp(ras, 0.0, 1.0), bits(aenv, 0, 2));
    uint ksel = CBP(0xF6 + s / 2);
    vec3 kc = kcolor(bits(ksel, (s & 1) != 0 ? 14 : 4, 5));
    float ka = kalpha(bits(ksel, (s & 1) != 0 ? 19 : 9, 5));
    /* color */
    vec3 ca = clamp(cinput(bits(cenv, 12, 4), r0, r1, r2, r3, tex, ras, kc), 0.0, 1.0);
    vec3 cb = clamp(cinput(bits(cenv, 8, 4), r0, r1, r2, r3, tex, ras, kc), 0.0, 1.0);
    vec3 cc = clamp(cinput(bits(cenv, 4, 4), r0, r1, r2, r3, tex, ras, kc), 0.0, 1.0);
    vec3 cd = cinput(bits(cenv, 0, 4), r0, r1, r2, r3, tex, ras, kc);
    uint cbias = bits(cenv, 16, 2), cop = bits(cenv, 18, 1), cscale = bits(cenv, 20, 2);
    vec3 cres;
    if (cbias != 3u) {
      vec3 l = mix(ca, cb, cc);
      cres = cd + (cop != 0u ? -l : l) + (cbias == 1u ? 0.5 : cbias == 2u ? -0.5 : 0.0);
      cres *= cscale == 0u ? 1.0 : cscale == 1u ? 2.0 : cscale == 2u ? 4.0 : 0.5;
    } else {
      uint mode = (cscale << 1) | cop; bool t;
      vec3 qa = vec3(q8(ca.r), q8(ca.g), q8(ca.b)), qb = vec3(q8(cb.r), q8(cb.g), q8(cb.b));
      if (mode < 6u) {
        float va = mode < 2u ? qa.r : mode < 4u ? qa.r + qa.g * 256.0 : qa.r + qa.g * 256.0 + qa.b * 65536.0;
        float vb = mode < 2u ? qb.r : mode < 4u ? qb.r + qb.g * 256.0 : qb.r + qb.g * 256.0 + qb.b * 65536.0;
        t = (mode & 1u) != 0u ? va == vb : va > vb;
        cres = cd + (t ? cc : vec3(0.0));
      } else {
        bvec3 bt = (mode & 1u) != 0u ? equal(qa, qb) : greaterThan(qa, qb);
        cres = cd + vec3(bt.x ? cc.r : 0.0, bt.y ? cc.g : 0.0, bt.z ? cc.b : 0.0);
      }
    }
    cres = bits(cenv, 19, 1) != 0u ? clamp(cres, 0.0, 1.0) : clamp(cres, -1024.0 / 255.0, 1023.0 / 255.0);
    /* alpha */
    float aa = clamp(ainput(bits(aenv, 13, 3), r0, r1, r2, r3, tex, ras, ka), 0.0, 1.0);
    float ab = clamp(ainput(bits(aenv, 10, 3), r0, r1, r2, r3, tex, ras, ka), 0.0, 1.0);
    float ac = clamp(ainput(bits(aenv, 7, 3), r0, r1, r2, r3, tex, ras, ka), 0.0, 1.0);
    float ad = ainput(bits(aenv, 4, 3), r0, r1, r2, r3, tex, ras, ka);
    uint abias = bits(aenv, 16, 2), aop = bits(aenv, 18, 1), ascale = bits(aenv, 20, 2);
    float ares;
    if (abias != 3u) {
      float l = mix(aa, ab, ac);
      ares = ad + (aop != 0u ? -l : l) + (abias == 1u ? 0.5 : abias == 2u ? -0.5 : 0.0);
      ares *= ascale == 0u ? 1.0 : ascale == 1u ? 2.0 : ascale == 2u ? 4.0 : 0.5;
    } else {
      uint mode = (ascale << 1) | aop; bool t;
      if (mode >= 6u) t = (mode & 1u) != 0u ? q8(aa) == q8(ab) : q8(aa) > q8(ab);
      else t = (mode & 1u) != 0u ? q8(ca.r) == q8(cb.r) : q8(ca.r) > q8(cb.r);
      ares = ad + (t ? ac : 0.0);
    }
    ares = bits(aenv, 19, 1) != 0u ? clamp(ares, 0.0, 1.0) : clamp(ares, -1024.0 / 255.0, 1023.0 / 255.0);
    /* debugging (PC, SR_TEVDEBUG): 2 = stage 1's texture sample as the colour */
    if (DEBUG_TEV == 2 && s == 1) cres = tex.rgb;
    if (DEBUG_TEV == 6 && s == 1 && bits(order, 6, 1) != 0u) {  /* stage 1's coordinates: u, v, out of range */
      vec3 tc6 = coord(bits(order, 3, 3)); vec2 uv6 = tc6.xy / (tc6.z == 0.0 ? 1.0 : tc6.z);
      cres = vec3(clamp(uv6, 0.0, 1.0), any(lessThan(uv6, vec2(0.0))) || any(greaterThan(uv6, vec2(1.0))) ? 1.0 : 0.0);
    }
    uint cdst = bits(cenv, 22, 2), adst = bits(aenv, 22, 2);
    if (cdst == 0u) r0.rgb = cres; else if (cdst == 1u) r1.rgb = cres; else if (cdst == 2u) r2.rgb = cres; else r3.rgb = cres;
    if (adst == 0u) r0.a = ares; else if (adst == 1u) r1.a = ares; else if (adst == 2u) r2.a = ares; else r3.a = ares;
}
void main() {
#ifdef PERPIXEL_LIGHT
  g_col0 = v_col0; g_col1 = v_col1;
  if (u_perpixel != 0 && XR(0x26) == 0u) {
    vec3 n = dot(v_n, v_n) > 0.0 ? normalize(v_n) : v_n;
    uint nchan = bits(XR(0x09), 0, 2);
    if (nchan >= 1u && (bits(XR(0x0E), 1, 1) | bits(XR(0x10), 1, 1)) != 0u) g_col0 = channel(0, v_vc0, v_pv, n);
    /* racers (XR 0x76) keep the second channel from the vertices: it holds the game's shine, and worked out per pixel
       it drew a thin bright streak down Sonic's quills, the glossy plastic look (user picture, 2026-12-22; with
       Classic lighting the same shine is broad and soft) */
    if (nchan >= 2u && XR(0x76) == 0u && (bits(XR(0x0F), 1, 1) | bits(XR(0x11), 1, 1)) != 0u) g_col1 = channel(1, v_vc1, v_pv, n);
  }
#endif
  vec4 r0 = tev_reg(0), r1 = tev_reg(1), r2 = tev_reg(2), r3 = tev_reg(3);
#if GX_INDIRECT
  /* indirect texturing: the indirect stages' lookups, and the running coordinate for "add prev" */
  int nind = int(bits(CBP(0x00), 16, 3));
  vec3 i0 = nind > 0 ? ind_lookup(0) : vec3(0.0), i1 = nind > 1 ? ind_lookup(1) : vec3(0.0);
  vec3 i2 = nind > 2 ? ind_lookup(2) : vec3(0.0), i3 = nind > 3 ? ind_lookup(3) : vec3(0.0);
  vec2 ind_prev = vec2(0.0);
#endif
#if GX_INDIRECT
#define TEV_STAGE(n) tev_stage(n, r0, r1, r2, r3, nind, i0, i1, i2, i3, ind_prev)
#else
#define TEV_STAGE(n) tev_stage(n, r0, r1, r2, r3)
#endif
#ifdef SPECIALIZED
  SPEC_STAGES  /* TEV_STAGE(0); TEV_STAGE(1); ... for this state's stage count */
#else
  int stages = int(bits(CBP(0x00), 10, 4)) + 1;
  if (DEBUG_TEV == 3) stages = 1;  /* debugging: stage 0's result only */
  for (int s = 0; s < 16; s++) {
    if (s >= stages) break;
    TEV_STAGE(s);
  }
#endif
  vec4 o = clamp(r0, 0.0, 1.0);
  /* alpha test */
  uint ac = BP(0xF3), acc = CBP(0xF3);  /* refs (values) / compare functions and logic (control) */
  float a8 = q8(o.a);
  bool t0 = acmp(a8, bits(acc, 16, 3), float(bits(ac, 0, 8))), t1 = acmp(a8, bits(acc, 19, 3), float(bits(ac, 8, 8)));
  uint lg = bits(acc, 22, 2);
  bool pass = lg == 0u ? (t0 && t1) : lg == 1u ? (t0 || t1) : lg == 2u ? (t0 != t1) : (t0 == t1);
  if (!pass) discard;
  /* fog (BP 0xEE-0xF2), as Dolphin's pixel shader (WriteFog): the EFB depth turned into eye distance
     (perspective: A / (B_mag - (z >> B_shift)); orthographic: A * z), minus C, through the selected
     curve, then a blend toward the fog colour. Read with BP(): a run-time branch in every variant.
     The range adjustment (BP 0xE8-0xED, wider fog towards the screen sides) is not done. */
#ifdef PERPIXEL_LIGHT
  /* PC "Modern" character lighting (char_light 2): on lit 3D draws (colour channel 0 lit), a soft shine from the
     farthest light (the sun) and a light rim along the silhouette, added to the finished colour (before fog) */
  if (u_perpixel == 2 && XR(0x26) == 0u && XR(0x76) != 0u && dot(v_n, v_n) > 0.0) {
    vec3 n = normalize(v_n), vv = normalize(-v_pv);
    if (dot(n, vv) < -0.2) n = -n;
    uint cc = XR(0x0E);
    uint mask = bits(cc, 2, 4) | (bits(cc, 11, 4) << 4);
    vec3 L = vec3(0.0, 1.0, 0.0), lc = vec3(1.0);
    float best = 0.0;
    for (int i = 0; i < 8; i++) {
      if ((mask & (1u << uint(i))) == 0u) continue;
      int b = 0x600 + i * 16;
      vec3 lp = vec3(XM(b + 10), XM(b + 11), XM(b + 12));
      float l2 = dot(lp, lp);
      if (l2 > best) { best = l2; L = lp; lc = rgba8(XMU(b + 3)).rgb; }
    }
    L = best > 0.0 ? normalize(L) : L;
    /* kept subtle (user, 2026-12-14: skin and fur looked plastic and too reflective): a narrow shine only on the
       sunlit side, a thin light-coloured edge, and a soft fill so camera-facing sides away from the sun are not
       left nearly black */
    float ndl = max(dot(n, L), 0.0), facing = clamp(dot(n, vv), 0.0, 1.0);
    /* halved again (user, 2026-12-22: racers too glossy with the picture settings on; measured on the racers alone,
       frozen frames: Modern made them 9 to 19 % brighter than the game's own lighting, 26 % at the start line) */
    /* no added shine at all (user, 2026-12-22, a second time: Sonic still glossy): the game's own highlight is enough */
    float spec = 0.0;
    float rim = pow(1.0 - facing, 3.0) * (0.02 + 0.03 * ndl);
    float lum = dot(o.rgb, vec3(0.299, 0.587, 0.114));
    /* stronger and over a wider range of tones (user, 2026-12-18: with the sun ahead the racer's back, the side the
       player looks at all race, went too dark and looked unnatural) */
    float fill = facing * (1.0 - ndl) * (1.0 - smoothstep(0.10, 0.62, lum));
    o.rgb = o.rgb * (1.0 + 0.20 * fill) + 0.01 * fill * lc;
    o.rgb += spec * lc + rim * lc;
    if (u_local_light.z > 0.0) {
      // The previous glow pyramid is a cheap approximation of nearby emissive surfaces.
      vec2 uv = gl_FragCoord.xy * u_local_light.xy;
      vec3 left = textureLod(u_city, uv + vec2(-0.10, -0.07), 0.0).rgb;
      vec3 right = textureLod(u_city, uv + vec2(0.10, -0.07), 0.0).rgb;
      vec3 incident = mix(left, right, n.x * 0.5 + 0.5);
      float fresnel = pow(1.0 - clamp(dot(n, vv), 0.0, 1.0), 2.0);
      /* nearby screen light tints the racer mostly at grazing angles; capped low so fur and skin stay matte */
      o.rgb += u_local_light.z * min(incident * (0.25 + 0.55 * fresnel), vec3(0.04));
    }
  }
#endif
  uint f3 = BP(0xF1), fsel = bits(f3, 21, 3);
  if (fsel != 0u && DEBUG_TEV != 9) {  /* 9: fog off (debugging) */
    float fa = gx_float(BP(0xEE)), fc = gx_float(f3);
    uint zi = uint(clamp(gl_FragCoord.z, 0.0, 1.0) * 16777215.0 + 0.5);
    float ze = bits(f3, 20, 1) == 0u
      ? fa * 16777216.0 / float(int(bits(BP(0xEF), 0, 24)) - int(zi >> bits(BP(0xF0), 0, 5)))
      : fa * float(zi) / 16777216.0;
    float fog = clamp(ze - fc, 0.0, 1.0);
    if (fsel == 4u) fog = 1.0 - exp2(-8.0 * fog);
    else if (fsel == 5u) fog = 1.0 - exp2(-8.0 * fog * fog);
    else if (fsel == 6u) fog = exp2(-8.0 * (1.0 - fog));
    else if (fsel == 7u) { float r = 1.0 - fog; fog = exp2(-8.0 * r * r); }
    float ifog = floor(fog * 256.0 + 0.5);
    uint fcol = BP(0xF2);
    vec3 fogc = vec3(float(bits(fcol, 16, 8)), float(bits(fcol, 8, 8)), float(bits(fcol, 0, 8)));
    o.rgb = floor((floor(o.rgb * 255.0 + 0.5) * (256.0 - ifog) + fogc * ifog) / 256.0) / 255.0;
    if (DEBUG_TEV == 11) o.rgb = vec3(clamp((gl_FragCoord.z - 0.9) * 10.0, 0.0, 1.0), float(bits(BP(0xEF), 0, 24)) / 8388608.0, fa * 5000.0);
    if (DEBUG_TEV == 10) o.rgb = vec3(fog, gl_FragCoord.z > 0.999 ? 1.0 : 0.0, ze > 1.0 ? 1.0 : 0.0);  /* debugging: fog amount */
  }
  /* a track's colour lift in races (gx_render.h GX_XR_GRADE, set for Metal City): 3D draws only, after the fog */
  uint grade = XR(0x73);
  if (bits(grade, 24, 8) != 0u && XR(0x26) == 0u) {
    float sat = float(bits(grade, 24, 8)) / 100.0, con = float(bits(grade, 16, 8)) / 100.0;
    float bright = float(bits(grade, 8, 8)) / 100.0, warm = float(bits(grade, 0, 8)) / 100.0;
    float luma = dot(o.rgb, vec3(0.299, 0.587, 0.114));
    vec3 c = mix(vec3(luma), o.rgb, sat);
    c = (c - 0.5) * con + 0.5;
    c *= bright * vec3(1.0 + warm, 1.0, 1.0 - warm);
    o.rgb = clamp(c, 0.0, 1.0);
  }
  /* Party Race's menus (grade 1, gx_render.c): a dark mode. The flat draws' blues and greys lose most of their colour and go down a steep
     curve (light backgrounds dark graphite, panels grey, the dark plates black); white letters stay white, black ones black, and strong
     other colours (the lit row, faces, pictures) stay as they are. */
  if (grade == 1u && XR(0x26) != 0u && XR(0x7A) == 0u && XR(0x76) == 0u) {   /* not a card's racer or gear (GX_XR_ENTRY_PREVIEW), not a racer's model (GX_XR_RACER) */
    float hi = max(o.r, max(o.g, o.b)), lo = min(o.r, min(o.g, o.b));
    float sat = hi > 0.001 ? (hi - lo) / hi : 0.0;
    float luma = dot(o.rgb, vec3(0.299, 0.587, 0.114));
    float bluish = smoothstep(-0.06, 0.04, o.b - max(o.r, o.g));
    float w = max(1.0 - smoothstep(0.15, 0.35, sat), bluish);
    float steep = mix(1.6, 2.8, smoothstep(0.12, 0.40, sat));   /* greys (letters, panels) gently, the blue backgrounds steeply */
    float down = luma > 0.001 ? pow(luma, steep) / luma : 0.0;
    vec3 dark = mix(vec3(luma), o.rgb, 0.30) * down * vec3(0.93, 0.97, 1.10) + vec3(0.020, 0.022, 0.030);
    o.rgb = mix(o.rgb, clamp(dark, 0.0, 1.0), w);
  }
  /* blending uses the TEV alpha (second source); the "destination alpha" register only sets the
     alpha the EFB stores. (The backends read DSTALPHA as 1 when the EFB format has no alpha.) */
  o_blend = vec4(0.0, 0.0, 0.0, o.a);
  uint cm1 = BP(0x42);
#if !defined(GX_SINGLE_SOURCE) || defined(GX_ALPHA_PASS)
  if (bits(CBP(0x42), 8, 1) != 0u) o.a = float(bits(cm1, 0, 8)) / 255.0;
#endif
  if (DEBUG_TEV == 8 && bits(XR(0x0F), 1, 1) != 0u) { o = vec4(clamp(v_col1.rgb, 0.0, 1.0), 1.0); o_blend = vec4(1.0); }  /* debugging: lit colour 1, where it is lit */
  if (DEBUG_TEV == 1) { o = vec4(clamp(v_col0.rgb, 0.0, 1.0), 1.0); o_blend = vec4(1.0); }  /* debugging: lit colour 0 */
  if (DEBUG_SHOW_ALPHA != 0) { o = vec4(vec3(clamp(r0.a, 0.0, 1.0)), 1.0); o_blend = vec4(1.0); }  /* the TEV alpha as gray */
  o_color = o;
}
