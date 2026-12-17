#version 450

// HUD fragment: sample the 8x8 font atlas (R8, nearest). Pixels with
// value >= 0.5 are drawn with the vertex color; the rest is discarded
// (alpha test instead of blending, so HUD ordering never matters).

layout(binding = 0) uniform sampler2D fontAtlas;

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 outColor;

void main() {
  float a = texture(fontAtlas, vUV).r;
  if (a < 0.5) discard;
  outColor = vec4(vColor.rgb, vColor.a);
}