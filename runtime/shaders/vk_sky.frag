// Vulkan (render_vk.c, phones): the optional sky panorama over the 3D picture's far pixels, as render_gl.c's
// composite does for the day sky (stages under an open sky). Drawn as a screen quad with a depth test (LEQUAL at
// 0.99999: only where the EFB depth is at the far plane), blended by pc.color.a (the setting's amount).
// pc.shape: the projection (x scale, x offset, y scale, y offset as render_gl.c's u_skyp); pc.ax/ay/az: the camera's
// basis rows (render_gl.c u_skyx/y/z), ax.w the cloud turn; pc.color.rgb: the day tint.
layout(location = 0) in vec2 v_uv;
#ifdef QUAD_DK  // deko3d (render_deko.c): not used there; kept compilable
layout(binding = 0) uniform sampler2D u_tex;
layout(std140, binding = 3) uniform PC { vec4 rect; vec4 uv; vec4 color; vec4 shape; vec4 rot; vec4 ax; vec4 ay; vec4 az; } pc;
#else
layout(set = 0, binding = 0) uniform sampler2D u_tex;
layout(push_constant) uniform PC { vec4 rect; vec4 uv; vec4 color; vec4 shape; vec4 rot; vec4 ax; vec4 ay; vec4 az; } pc;
#endif
layout(location = 0) out vec4 o_color;
void main() {
  // v_uv runs top-down here (bottom-up in render_gl.c's post passes)
  vec2 q = vec2(v_uv.x * 2.0 - 1.0, 1.0 - v_uv.y * 2.0);
  vec3 d = vec3(q.x * pc.shape.x + pc.shape.y, q.y * pc.shape.z + pc.shape.w, -1.0);
  vec3 dir = normalize(d.x * pc.ax.xyz + d.y * pc.ay.xyz + d.z * pc.az.xyz);
  vec2 uv = vec2(atan(dir.x, -dir.z) * 0.15915494 + 0.5, acos(clamp(dir.y, -1.0, 1.0)) * 0.31830989);
  uv = vec2(uv.x + pc.ax.w, clamp(uv.y * 0.84, 0.0, 0.5));
  vec3 sky = textureLod(u_tex, uv, 0.0).rgb * pc.color.rgb;
  o_color = vec4(pow(sky / (1.0 + sky), vec3(0.4545)), pc.color.a);
  gl_FragDepth = 0.99999;
}
