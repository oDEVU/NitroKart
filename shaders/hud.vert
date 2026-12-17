#version 450

// HUD vertex shader: quads are already in NDC space (computed on CPU),
// so this just forwards attributes.

layout(location = 0) in vec2 inPos;   // NDC [-1,1]
layout(location = 1) in vec2 inUV;    // font atlas UV
layout(location = 2) in vec4 inColor; // rgb + alpha

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColor;

void main() {
  vUV = inUV;
  vColor = inColor;
  gl_Position = vec4(inPos, 0.0, 1.0);
}