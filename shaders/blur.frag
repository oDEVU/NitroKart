#version 450

// Separable 9-tap Gaussian blur for the bloom chain (runs at half res).
// Two iterations (H+V each) give a soft, wide glow.
// Push: x = texel step X, y = texel step Y (in UV units).

layout(location = 0) in vec2 vUV;

layout(set = 0, binding = 0) uniform sampler2D srcTex;

layout(push_constant) uniform Push {
  vec4 params; // x = step X, y = step Y
} pc;

layout(location = 0) out vec4 outColor;

void main() {
  // 9-tap Gaussian, sigma = 2, normalized (offsets 0..4).
  const float w[5] = float[](0.2041, 0.1802, 0.1238, 0.0663, 0.0276);
  vec3 acc = texture(srcTex, vUV).rgb * w[0];
  for (int k = 1; k <= 4; k++) {
    vec2 off = float(k) * pc.params.xy;
    acc += (texture(srcTex, vUV + off).rgb + texture(srcTex, vUV - off).rgb) * w[k];
  }
  outColor = vec4(acc, 1.0);
}