#version 460
// CerezaPC cvk post-processing: SMAA 1x (reference library: third_party/smaa/SMAA.glsl, MIT), pass 3 of 3, neighborhood blending.
#define SMAA_GLSL_4
#define SMAA_PRESET_HIGH
#define SMAA_INCLUDE_VS 0
layout(push_constant) uniform PC { vec2 src_size; vec2 dst_size; int mode; float sharp; };
#define SMAA_RT_METRICS vec4(1.0 / src_size, src_size)
#include "SMAA.glsl"
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 offset;
layout(location = 0) out vec4 color;
layout(set = 0, binding = 0) uniform sampler2D color_tex;
layout(set = 0, binding = 1) uniform sampler2D blend_tex;
void main() {
    color = SMAANeighborhoodBlendingPS(uv, offset, color_tex, blend_tex);
}
