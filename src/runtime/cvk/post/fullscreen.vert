#version 460
// CerezaPC cvk post-processing: one triangle that covers the viewport; uv 0..1 over it (top-left 0, 0).
layout(location = 0) out vec2 uv;

void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
