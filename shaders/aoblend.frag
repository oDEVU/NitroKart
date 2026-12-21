#version 450

// Temporal AO blend (half res). The SSAO pass rotates its kernel every frame
// (ssao.frag push params.w = frame index), so each frame's raw AO carries
// independent noise; blending it with the previous frame's result averages
// the speckle out. The history is gathered along the motion vector — the
// current pixel's world position projected through the PREVIOUS frame's
// view-projection — and a view-depth disocclusion guard rejects stale gathers
// when the surface under the pixel changed. Motion fade + warmup keep fast
// camera moves and the first frames after a (re)creation from ghosting.
// Output: (blended AO, view depth) — the new history for the next frame.
//
// Set 0: SceneUBO (camera basis + near/far — same block ssao.frag uses).
// Set 1: binding0 = raw AO image, binding1 = history image (NEAREST).
// Push (96 B): previous view-projection + params + half-res extent.

layout(location = 0) in vec2 vUV;

layout(binding = 0) uniform SceneUBO {
  mat4 viewProj;
  vec4 lightDir;
  vec4 cameraPos;
  vec4 fog;
  vec4 camFwd;
  vec4 camRight;
  vec4 camUp;
  vec4 timePad;
  vec4 screen; // x = width px, y = height px, z = near, w = far
} ubo;

layout(set = 1, binding = 0) uniform sampler2D rawTex;
layout(set = 1, binding = 1) uniform sampler2D histTex;

layout(push_constant) uniform Push {
  mat4 prevViewProj; // previous frame's projection (motion vectors)
  vec4 params;       // x = max history weight, y = motion fade (px, half-res),
                     // z = disocclusion depth eps (m), w = history valid (0/1)
  vec4 halfRes;      // x = half-res width px, y = half-res height px
} pc;

layout(location = 0) out vec4 outColor;

// Reconstruct the world position from UV + view depth. Same ray math as
// ssao.frag's worldFromUV (with the vertical NDC flip), minus the
// depth-buffer lookup — the view depth arrives in the raw image's .g.
vec3 pointFromUV(vec2 uv, float z) {
  vec2 ndc = vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
  vec3 rd = normalize(ubo.camFwd.xyz
                    + ubo.camRight.xyz * ndc.x * ubo.timePad.z
                    + ubo.camUp.xyz    * ndc.y * ubo.timePad.y);
  return ubo.cameraPos.xyz + rd * (z / dot(rd, ubo.camFwd.xyz));
}

void main() {
  vec4 raw = texture(rawTex, vUV);
  float ao = raw.r;
  float zP = raw.g;
  // Sky (ssao writes far depth) or warmup: nothing to stabilize / history
  // is not valid yet — pass the raw value through.
  if (zP >= ubo.screen.w - 0.5 || pc.params.w < 0.5) {
    outColor = vec4(ao, zP, 0.0, 1.0);
    return;
  }
  // Motion vector: where was this world point on screen in the previous frame?
  vec3 P = pointFromUV(vUV, zP);
  vec4 clip = pc.prevViewProj * vec4(P, 1.0);
  float w = 0.0;
  float histAO = ao;
  if (clip.w > 0.0) {
    vec2 prevUV = (clip.xy / clip.w) * 0.5 + 0.5;
    if (all(greaterThanEqual(prevUV, vec2(0.0))) &&
        all(lessThanEqual(prevUV, vec2(1.0)))) {
      vec4 hist = texture(histTex, prevUV);
      // Disocclusion guard: the history pixel must be the same surface
      // (view depth within eps). Written as !(x > eps) so NaN also rejects
      // (same trick ssao.frag uses for its degenerate-normal guard).
      if (!(abs(hist.g - zP) > pc.params.z)) {
        float motionPx = length((prevUV - vUV) * pc.halfRes.xy);
        w = pc.params.x * clamp(1.0 - motionPx / pc.params.y, 0.0, 1.0);
        histAO = hist.r;
      }
    }
  }
  outColor = vec4(mix(ao, histAO, w), zP, 0.0, 1.0);
}