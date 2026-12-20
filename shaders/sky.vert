#version 450

// Sky: fullscreen triangle via gl_VertexIndex (no vertex buffer needed).
// vUV carries CLIP-space coords: the visible screen region is clip [-1,1]^2,
// so the fragment shader receives ndc in [-1,1] (the triangle's off-screen
// extension to clip 3 never reaches the screen; raw `pos` would only span
// [0,1] across the visible area and squeeze a quarter of ray space).

layout(location = 0) out vec2 vUV;

void main() {
  // Vertex 0 -> (-1,-1), 1 -> (3,-1), 2 -> (-1,3) in clip space.
  vec2 pos = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
  vUV = pos * 2.0 - 1.0; // clip space: [-1,1] across the visible screen
  gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
