#version 450

// Screen-space ambient occlusion (half res). Reconstructs world positions
// from the depth buffer via the camera basis (no inverse matrix needed),
// estimates normals from depth gradients, and samples a 32-point hemisphere
// kernel rotated per pixel (position hash — stable, no temporal flicker).
// Output: AO visibility (1 = unoccluded); the composite multiplies the scene
// by it, so crevices and contact shadows darken.
//
// Set 0: SceneUBO (cameraPos/camFwd/camRight/camUp/timePad/screen; screen.zw
// = near/far). Set 1: depth sampler (NEAREST). Push: params + halfRes.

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

layout(set = 1, binding = 0) uniform sampler2D depthTex;

layout(push_constant) uniform Push {
  vec4 params;  // x = radius (m), y = bias (m), z = strength, w = unused
  vec4 halfRes; // x = half-res width, y = half-res height
} pc;

layout(location = 0) out vec4 outColor;

// Linearize a [0,1] depth-buffer value to view-space distance (m).
float linearDepth(float d) {
  float near = ubo.screen.z, far = ubo.screen.w;
  float ndc = 2.0 * d - 1.0;
  return (2.0 * near * far) / ((far + near) - ndc * (far - near));
}

// Reconstruct the world position of a pixel from UV + depth, using the
// camera basis. vUV comes from post.vert: y=0 at the screen TOP, y=1 at the
// bottom (Vulkan clip -1 = top). The vertical NDC term must therefore be
// FLIPPED relative to uv (screen-up = +1 ray) — the same flip sky.frag
// applies. Without it the rays mirror vertically and the road half
// reconstructs as points above the camera (garbage normals -> dark speckle
// band across the middle of the screen).
vec3 worldFromUV(vec2 uv, float d) {
  vec2 ndc = vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
  vec3 rd = normalize(ubo.camFwd.xyz
                    + ubo.camRight.xyz * ndc.x * ubo.timePad.z
                    + ubo.camUp.xyz    * ndc.y * ubo.timePad.y);
  float z = linearDepth(d);
  return ubo.cameraPos.xyz + rd * (z / dot(rd, ubo.camFwd.xyz));
}

void main() {
  float d0 = texture(depthTex, vUV).r;
  // Sky (depth 1.0): no geometry to occlude.
  if (d0 >= 0.999999) {
    outColor = vec4(1.0);
    return;
  }
  vec3 P = worldFromUV(vUV, d0);

  // Normal from depth gradients (finite differences, one half-res pixel).
  vec2 texel = 1.0 / pc.halfRes.xy;
  vec3 Px = worldFromUV(vUV + vec2(texel.x, 0.0),
                        texture(depthTex, vUV + vec2(texel.x, 0.0)).r);
  vec3 Py = worldFromUV(vUV + vec2(0.0, texel.y),
                        texture(depthTex, vUV + vec2(0.0, texel.y)).r);
  vec3 N = normalize(cross(Px - P, Py - P));
  // Face the normal toward the camera (front faces only).
  if (dot(N, ubo.cameraPos.xyz - P) < 0.0) N = -N;
  // Degenerate reconstruction (flat/zero gradient): skip AO. Written as
  // !(x >= 0.5) so NaN also trips the guard (NaN comparisons are false).
  if (!(dot(N, N) >= 0.5)) {
    outColor = vec4(1.0);
    return;
  }

  // Per-pixel kernel rotation from a position hash (stable across frames).
  float ang = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453)
              * 6.2831853;
  float ca = cos(ang), sa = sin(ang);

  // Orthonormal basis around N (pick the world axis least parallel to N).
  vec3 ref = abs(N.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
  vec3 T = normalize(cross(ref, N));
  vec3 B = cross(N, T);

  float radius = pc.params.x, bias = pc.params.y;
  float zP = dot(P - ubo.cameraPos.xyz, ubo.camFwd.xyz); // view dist of centre
  float occ = 0.0;
  const int K = 32;
  for (int i = 0; i < K; i++) {
    // Fibonacci hemisphere sample, linear radial distribution (kz >= 0).
    float fi = float(i) + 0.5;
    float kz = 1.0 - fi / float(K);
    float kr = sqrt(max(0.0, 1.0 - kz * kz));
    float theta = fi * 2.39996323; // golden angle
    vec2 plane = vec2(kr * cos(theta), kr * sin(theta));
    vec2 rot = vec2(plane.x * ca - plane.y * sa, plane.x * sa + plane.y * ca);
    vec3 dir = T * rot.x + B * rot.y + N * kz;
    vec3 S = P + dir * (radius * fi / float(K));

    // Project the sample; skip if off-screen or behind the camera.
    vec4 clip = ubo.viewProj * vec4(S, 1.0);
    if (clip.w <= 0.0) continue;
    vec2 suv = (clip.xy / clip.w) * 0.5 + 0.5;
    if (any(lessThan(suv, vec2(0.0))) || any(greaterThan(suv, vec2(1.0)))) continue;

    float sz = linearDepth(texture(depthTex, suv).r); // depth at sample pixel
    float zS = dot(S - ubo.cameraPos.xyz, ubo.camFwd.xyz);
    // Occluded: something in front of the sample (with bias). The range
    // check falls off smoothly past the radius (smoothstep) instead of a
    // hard `zS - sz < radius` cutoff, which paints visible halo borders
    // wherever occluders sit near the radius limit.
    if (sz < zS - bias) {
      float diff = zS - sz;
      occ += smoothstep(0.0, 1.0, radius / max(diff, 1e-4));
    }
  }
  float ao = 1.0 - occ / float(K);
  ao = mix(1.0, ao, pc.params.z); // strength
  outColor = vec4(ao, ao, ao, 1.0);
}
