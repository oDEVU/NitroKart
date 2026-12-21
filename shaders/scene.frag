#version 450

// Scene fragment shader — stylized "toon-lite" look:
//  - cel shading: directional light quantized into soft-edged bands
//    (shadow / mid / lit) instead of a smooth ramp.
//  - halftone: a screen-space dot grid darkens shadowed areas (comic-book
//    texture), strength scaled by how dark the pixel is.
//  - fresnel rim: grazing angles catch a cool rim light, scaled per-vertex
//    by `mat` (0 = matte terrain/road, ~0.55 = kart paint, 1 = polished
//    metal). Bright enough that the bloom bright-pass picks the rims up.
//  - distance fog (unchanged). Vignette moved to the composite pass.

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
  vec4 screen; // x = width px, y = height px (unused here; composite uses it)
} ubo;

layout(location = 0) out vec4 outColor;

// Quantize a 0..1 light value into three soft-edged cel bands.
float celBand(float x) {
  float mid  = smoothstep(0.18, 0.34, x); // shadow -> mid
  float high = smoothstep(0.52, 0.68, x); // mid -> lit
  return 0.34 + 0.33 * mid + 0.33 * high; // ~0.34 / 0.67 / 1.0
}

void main() {
  vec3 N = normalize(vNormal);
  float ndl = max(dot(N, ubo.lightDir.xyz), 0.0);

  // Cel shading: quantized light, softer ambient so shadows stay readable.
  float band = celBand(ndl);
  vec3 lit = vColor * (0.42 + 0.72 * band);

  // Fresnel rim (Schlick): cool light at grazing angles. Boosted so bright
  // rims cross the bloom threshold and glow.
  vec3 V = normalize(ubo.cameraPos.xyz - vWorldPos);
  float ndv = clamp(dot(N, V), 0.0, 1.0);
  float rim = pow(1.0 - ndv, 3.0);
  lit += vec3(0.50, 0.62, 0.90) * (rim * vMat * 0.85);

  // Halftone: screen-space dot grid — comic-book ink texture in shadows.
  // Dot radius grows with darkness; dot pixels darken, gaps stay bright, so
  // shadowed areas read as dotted shading instead of a flat ramp.
  float darkness = clamp(1.0 - band, 0.0, 1.0);
  vec2 grid = gl_FragCoord.xy / 8.0;
  vec2 cell = fract(grid) - 0.5;
  float d = length(cell);
  float r = 0.45 * darkness;                        // dot radius grows with darkness
  float dots = smoothstep(r + 0.10, r - 0.05, d);   // 1 inside dot, 0 outside
  lit *= mix(1.0, 0.48, darkness * dots * 0.72);    // dots = ink = darker

  float dist = length(vWorldPos - ubo.cameraPos.xyz);
  float dd = dist * ubo.fog.w;
  float fogFactor = clamp(1.0 - exp(-dd * dd), 0.0, 1.0);

  vec3 col = mix(lit, ubo.fog.xyz, fogFactor);

  outColor = vec4(col, 1.0);
}
