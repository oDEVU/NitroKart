#version 450

// Sky: fullscreen triangle via gl_VertexIndex (no vertex buffer needed).

layout(location = 0) out vec2 vUV;

void main() {
  // Vertex 0 -> (-1,-1), 1 -> (3,-1), 2 -> (-1,3) in clip space.
  vec2 pos = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
  vUV = pos; // 0..2 across the covered screen area
  gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}