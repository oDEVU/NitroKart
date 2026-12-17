#version 450

// Sky fragment: vertical gradient (horizon -> zenith) + sun disc/glow.
// Horizon color matches the fog color so distant geometry blends in.

layout(location = 0) in vec2 vUV;

layout(binding = 0) uniform SceneUBO {
  mat4 viewProj;
  vec4 lightDir;
  vec4 cameraPos;
  vec4 fog;
  vec4 camFwd;
  vec4 camRight;
  vec4 camUp;
  vec4 timePad; // x = time, y = tan(fovY/2), z = tan(fovY/2)*aspect
} ubo;

layout(location = 0) out vec4 outColor;

void main() {
  vec2 ndc = vUV * 2.0 - 1.0;
  vec3 rd = normalize(ubo.camFwd.xyz
                    + ubo.camRight.xyz * ndc.x * ubo.timePad.y
                    + ubo.camUp.xyz    * ndc.y * ubo.timePad.z);

  vec3 zenith  = vec3(0.24, 0.48, 0.92);
  vec3 horizon = ubo.fog.xyz;
  vec3 col = mix(horizon, zenith, smoothstep(-0.08, 0.45, rd.y));

  // ground half: darken slightly toward the bottom for depth
  if (rd.y < 0.0) {
    col = mix(col, horizon * 0.85, clamp(-rd.y * 2.0, 0.0, 1.0));
  }

  float s = max(dot(rd, ubo.lightDir.xyz), 0.0);
  col += vec3(1.00, 0.95, 0.70) * pow(s, 350.0) * 1.2;  // sun disc
  col += vec3(1.00, 0.85, 0.55) * pow(s, 10.0) * 0.18;  // halo

  outColor = vec4(col, 1.0);
}