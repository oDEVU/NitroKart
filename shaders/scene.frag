#version 450

// Scene fragment shader: directional lighting + ambient + distance fog,
// plus two stylized screen/surface effects:
//  - fresnel rim: grazing angles catch a cool rim light, scaled per-vertex
//    by `mat` (0 = matte terrain/road, ~0.55 = kart paint, 1 = polished
//    metal wheels/hubs). Not a PBR shader — a cheap stylized accent.
//  - vignette: gentle screen-space corner darkening (subtle, not heavy).

layout(location = 0) in vec3 vColor;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vWorldPos;
layout(location = 3) in float vMat;

layout(binding = 0) uniform SceneUBO {
  mat4 viewProj;
  vec4 lightDir;
  vec4 cameraPos;
  vec4 fog;
  vec4 camFwd;
  vec4 camRight;
  vec4 camUp;
  vec4 timePad;
  vec4 screen; // x = width px, y = height px
} ubo;

layout(location = 0) out vec4 outColor;

void main() {
  vec3 N = normalize(vNormal);
  float ndl = max(dot(N, ubo.lightDir.xyz), 0.0);
  vec3 lit = vColor * (0.38 + 0.78 * ndl);

  // Fresnel rim (Schlick approximation, cheap): cool light at grazing angles.
  vec3 V = normalize(ubo.cameraPos.xyz - vWorldPos);
  float ndv = clamp(dot(N, V), 0.0, 1.0);
  float rim = pow(1.0 - ndv, 3.0);
  lit += vec3(0.42, 0.55, 0.80) * (rim * vMat * 0.50);

  float dist = length(vWorldPos - ubo.cameraPos.xyz);
  float d = dist * ubo.fog.w;
  float fogFactor = clamp(1.0 - exp(-d * d), 0.0, 1.0);

  vec3 col = mix(lit, ubo.fog.xyz, fogFactor);

  // Vignette: gentle corner falloff in screen space.
  vec2 sc = gl_FragCoord.xy / ubo.screen.xy;
  vec2 d2 = sc * 2.0 - 1.0;
  float vig = 1.0 - 0.20 * pow(dot(d2, d2) * 0.5, 2.5);
  col *= vig;

  outColor = vec4(col, 1.0);
}