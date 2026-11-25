#version 460
// CerezaPC cvk post-processing: SMAA 1x (reference library: third_party/smaa/SMAA.glsl, MIT), pass 3 of 3, neighborhood blending.
#define SMAA_GLSL_4
#define SMAA_PRESET_HIGH
#define SMAA_INCLUDE_PS 0
layout(push_constant) uniform PC { vec2 src_size; vec2 dst_size; int mode; float sharp; };
#define SMAA_RT_METRICS vec4(1.0 / src_size, src_size)
#include "SMAA.glsl"
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 offset;
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    SMAANeighborhoodBlendingVS(uv, offset);
}
