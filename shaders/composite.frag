#version 450

// Final composite (runs on the swapchain): scene + bloom glow + saturation
// lift + vignette. This is where the screen-space effects live now — the
// scene/sky shaders no longer vignette. Screen resolution comes via push
// constants (no UBO needed in the post chain).
// Push: params.x = bloom strength, params.y = saturation, params.z = AO gamma;
// screenRes.xy = px.

layout(location = 0) in vec2 vUV;

layout(set = 0, binding = 0) uniform sampler2D sceneTex;
layout(set = 0, binding = 1) uniform sampler2D bloomTex;
layout(set = 0, binding = 2) uniform sampler2D aoTex; // SSAO visibility (half res)

layout(push_constant) uniform Push {
  vec4 params;    // x = bloom strength, y = saturation, z = AO gamma
  vec4 screenRes; // x = width px, y = height px
} pc;

layout(location = 0) out vec4 outColor;

void main() {
  vec3 scene = texture(sceneTex, vUV).rgb;
  vec3 bloom = texture(bloomTex, vUV).rgb;
  // AO darkens crevices/contact shadows; bloom glow stays bright on top.
  // Gamma (params.z, the standard SSAO "power" knob, 1-3) deepens the
  // crevice band so occlusion reads as real shading instead of a faint tint.
  float ao = pow(texture(aoTex, vUV).r, pc.params.z);
  vec3 col = scene * ao + bloom * pc.params.x;

  // slight saturation lift (keeps colors from washing out after additive glow)
  float luma = dot(col, vec3(0.299, 0.587, 0.114));
  col = mix(vec3(luma), col, pc.params.y);

  // vignette: gentle corner falloff in screen space
  vec2 sc = gl_FragCoord.xy / pc.screenRes.xy;
  vec2 d = sc * 2.0 - 1.0;
  float vig = 1.0 - 0.30 * pow(dot(d, d) * 0.5, 2.0);
  col *= vig;

  outColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
