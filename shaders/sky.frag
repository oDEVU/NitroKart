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
  vec4 screen;  // x = width px, y = height px (vignette)
} ubo;

layout(location = 0) out vec4 outColor;

void main() {
  // vUV arrives in clip space [-1,1] across the visible screen (see sky.vert).
  // Flip Y: in Vulkan clip space y=-1 is the TOP of the screen, so screen-up
  // must map to +1 here for the ray to point toward the zenith.
  vec2 ndc = vec2(vUV.x, -vUV.y);
  // Match the projection matrix: horizontal spread uses tan(fovY/2)*aspect
  // (timePad.z), vertical uses tan(fovY/2) (timePad.y) — otherwise the sky
  // horizon lands at a different screen height than the track's vanishing line.
  vec3 rd = normalize(ubo.camFwd.xyz
                    + ubo.camRight.xyz * ndc.x * ubo.timePad.z
                    + ubo.camUp.xyz    * ndc.y * ubo.timePad.y);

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

  // Same gentle vignette as the scene pass, so sky and geometry darken
  // consistently toward the corners.
  vec2 sc = gl_FragCoord.xy / ubo.screen.xy;
  vec2 d2 = sc * 2.0 - 1.0;
  float vig = 1.0 - 0.20 * pow(dot(d2, d2) * 0.5, 2.5);
  col *= vig;

  outColor = vec4(col, 1.0);
}