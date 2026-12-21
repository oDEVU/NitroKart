#version 450

// Post-process fullscreen triangle (same trick as sky.vert): the three
// vertices cover clip space [-1,1]; vUV is the [0,1] texture coordinate.
// Shared vertex stage for the bright / blur / composite fragment stages.

layout(location = 0) out vec2 vUV;

void main() {
  // Vertex 0 -> (-1,-1), 1 -> (3,-1), 2 -> (-1,3) in clip space.
  vec2 pos = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
  vec2 clip = pos * 2.0 - 1.0;
  vUV = clip * 0.5 + 0.5;
  gl_Position = vec4(clip, 0.0, 1.0);
}