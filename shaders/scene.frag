#version 450

// Scene fragment shader: directional lighting + ambient + distance fog.

layout(location = 0) in vec3 vColor;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vWorldPos;

layout(binding = 0) uniform SceneUBO {
  mat4 viewProj;
  vec4 lightDir;
  vec4 cameraPos;
  vec4 fog;
  vec4 camFwd;
  vec4 camRight;
  vec4 camUp;
  vec4 timePad;
} ubo;

layout(location = 0) out vec4 outColor;

void main() {
  vec3 N = normalize(vNormal);
  float ndl = max(dot(N, ubo.lightDir.xyz), 0.0);
  vec3 lit = vColor * (0.38 + 0.78 * ndl);

  float dist = length(vWorldPos - ubo.cameraPos.xyz);
  float d = dist * ubo.fog.w;
  float fogFactor = clamp(1.0 - exp(-d * d), 0.0, 1.0);

  vec3 col = mix(lit, ubo.fog.xyz, fogFactor);
  outColor = vec4(col, 1.0);
}