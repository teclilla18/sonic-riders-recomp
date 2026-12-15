// GX lighting (XF colour channels): pasted by tools/embed_shaders.py where gx.vert has //@gx_light, and
// into gx.frag for the PC build only (PERPIXEL_LIGHT: per-pixel lighting, render_gl.c)
/* the lit sum (ambient + lights), clamped; colour channels use .rgb, alpha channels .a. Returning a
   vec4 for both: uam (deko3d) mixed up components of the old `alpha ? vec3(sum.a) : sum.rgb` once
   both calls were inlined, and characters came out teal on the Switch (red lost; #11); the loop also
   keeps no vec4 running sum seeded with the ambient and has no `continue` */
vec4 lights(uint ctrl, vec3 pos, vec3 n, vec4 amb) {
  vec3 acc = vec3(0.0); float acca = 0.0;  /* the lights' part; the ambient is added after the loop */
  uint mask = bits(ctrl, 2, 4) | (bits(ctrl, 11, 4) << 4);
  if (mask != 0u) {
    uint diff_fn = bits(ctrl, 7, 2);
#ifndef GX_VS_DIFFONLY
    bool atten = bits(ctrl, 9, 1) != 0u; bool spot = bits(ctrl, 10, 1) != 0u;
#endif
    for (int i = 0; i < 8; i++) {
      if ((mask & (1u << uint(i))) != 0u) {
#if defined(XF_UBO) && defined(GX_LINUX_VK)
        /* 0x600 + i*16 -> xfi = 0x280 + i*16 -> uvec4 index q = 160 + i*4 */
        int q = 160 + i * 4;
        uvec4 w0 = xf[q];
        uvec4 w2 = xf[q + 2];
        uvec4 w3 = xf[q + 3];
        vec4 lc = rgba8(w0.w);
        vec3 lp = vec3(uintBitsToFloat(w2.z), uintBitsToFloat(w2.w), uintBitsToFloat(w3.x));
#ifndef GX_VS_DIFFONLY
        uvec4 w1 = xf[q + 1];
        vec3 ca = uintBitsToFloat(w1.xyz);
        vec3 da = vec3(uintBitsToFloat(w1.w), uintBitsToFloat(w2.x), uintBitsToFloat(w2.y));
        vec3 ld = uintBitsToFloat(w3.yzw);
#endif
#else
        int b = 0x600 + i * 16;
        vec4 lc = rgba8(XMU(b + 3));
        vec3 lp = vec3(XM(b + 10), XM(b + 11), XM(b + 12));
#ifndef GX_VS_DIFFONLY
        vec3 ca = vec3(XM(b + 4), XM(b + 5), XM(b + 6)), da = vec3(XM(b + 7), XM(b + 8), XM(b + 9));
        vec3 ld = vec3(XM(b + 13), XM(b + 14), XM(b + 15));
#endif
#endif
        vec3 l; float att = 1.0;
#ifdef GX_VS_DIFFONLY
        l = normalize(lp - pos);
#else
        if (atten && spot) {
          l = lp - pos; float d2 = dot(l, l); float d = sqrt(d2); l = l / max(d, 1e-6);
          float c = max(0.0, dot(l, ld));
          att = max(0.0, ca.x + ca.y * c + ca.z * c * c) / max(1e-6, da.x + da.y * d + da.z * d2);
        } else if (atten) {
          /* specular: the light's direction from the vertex, as Dolphin. normalize(lp) alone was NaN for the
             usual specular light at (0, 0, 0) and the term vanished: characters had no highlights (#11) */
          l = DEBUG_TEV == 7 ? normalize(lp) : normalize(lp - pos);  /* 7: the old way (debugging) */
          float c = dot(n, l) >= 0.0 ? max(0.0, dot(n, ld)) : 0.0;
          att = max(0.0, ca.x + ca.y * c + ca.z * c * c) / max(1e-6, da.x + da.y * c + da.z * c * c);
        } else {
          l = normalize(lp - pos);
        }
#endif
        float df = dot(l, n);
        df = diff_fn == 0u ? 1.0 : (diff_fn == 1u ? df : max(0.0, df));
        acc += (att * df) * lc.rgb; acca += (att * df) * lc.a;
      }
    }
  }
  return clamp(amb + vec4(acc, acca), 0.0, 1.0);
}
vec4 channel(int c, vec4 vcol, vec3 pos, vec3 n) {
  uint cc = XR(0x0E + c), ac = XR(0x10 + c);
  vec4 matr = rgba8(XR(0x0C + c)), ambr = rgba8(XR(0x0A + c));
  vec3 mat = bits(cc, 0, 1) != 0u ? vcol.rgb : matr.rgb;
  float mata = bits(ac, 0, 1) != 0u ? vcol.a : matr.a;
  vec3 rgb = mat; float a = mata;
#if defined(GX_TEST_NOLIGHT) || defined(GX_VS_NOLIGHT)
  return vec4(rgb, a);
#else
  if (bits(cc, 1, 1) != 0u) rgb = mat * lights(cc, pos, n, vec4(bits(cc, 6, 1) != 0u ? vcol.rgb : ambr.rgb, 0.0)).rgb;
#ifndef GX_VS_NOALPHALIGHT
  if (bits(ac, 1, 1) != 0u) a = mata * lights(ac, pos, n, vec4(0.0, 0.0, 0.0, bits(ac, 6, 1) != 0u ? vcol.a : ambr.a)).a;
#endif
  return vec4(rgb, a);
#endif
}
