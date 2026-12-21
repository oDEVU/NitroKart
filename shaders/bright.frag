#version 450

// Bloom bright pass: soft-knee luminance threshold (learnopengl-style
// bloom chain, adapted to the LDR scene target). Bright things — the sun
// disc, boost pads, item boxes, fresnel rims — contribute glow; mid tones
// (fog, asphalt, grass) contribute nothing.
// Push: x = threshold, y = knee width.

layout(location = 0) in vec2 vUV;

layout(set = 0, binding = 0) uniform sampler2D sceneTex;

layout(push_constant) uniform Push {
  vec4 params; // x = threshold, y = knee
} pc;

layout(location = 0) out vec4 outColor;

void main() {
  vec3 c = texture(sceneTex, vUV).rgb;
  float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
  float knee = pc.params.y;
  float soft = clamp(luma - pc.params.x + knee, 0.0, 2.0 * knee);
  soft = soft * soft / (4.0 * knee + 1e-4);
  float contrib = max(luma - pc.params.x, soft);
  vec3 bright = c * (contrib / max(luma, 1e-4));
  outColor = vec4(bright, 1.0);
}