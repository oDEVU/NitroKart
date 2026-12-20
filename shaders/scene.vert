#version 450

// Scene vertex shader: transforms vertices by the per-draw model matrix
// (push constant) and outputs world-space position/normal + tinted color.

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec4 inColor;
layout(location = 2) in vec3 inNormal;
layout(location = 3) in float inMat; // stylized material coeff (fresnel rim)

layout(location = 0) out vec3 vColor;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vWorldPos;
layout(location = 3) out float vMat;

layout(binding = 0) uniform SceneUBO {
  mat4 viewProj;    // offset 0,  64 bytes
  vec4 lightDir;    // offset 64, direction TOWARD the sun (normalized)
  vec4 cameraPos;   // offset 80
  vec4 fog;         // offset 96, rgb = fog color, a = fog density
  vec4 camFwd;      // offset 112
  vec4 camRight;    // offset 128
  vec4 camUp;       // offset 144
  vec4 timePad;     // offset 160, x = time, y = tan(fovY/2), z = tan(fovY/2)*aspect
  vec4 screen;      // offset 176, x = width px, y = height px (vignette)
} ubo;

layout(push_constant) uniform Push {
  mat4 model;       // 64 bytes
  vec4 tint;        // 16 bytes (multiplied into vertex color)
} push;

void main() {
  vec4 world = push.model * vec4(inPos, 1.0);
  vWorldPos = world.xyz;
  vColor = (inColor * push.tint).rgb;
  vNormal = mat3(push.model) * inNormal;
  vMat = inMat;
  gl_Position = ubo.viewProj * world;
}