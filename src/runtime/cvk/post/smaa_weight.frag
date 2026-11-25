#version 460
// CerezaPC cvk post-processing: SMAA 1x (reference library: third_party/smaa/SMAA.glsl, MIT), pass 2 of 3, blending weights (area table: linear sampler, search table: nearest).
#define SMAA_GLSL_4
#define SMAA_PRESET_HIGH
#define SMAA_INCLUDE_VS 0
layout(push_constant) uniform PC { vec2 src_size; vec2 dst_size; int mode; float sharp; };
#define SMAA_RT_METRICS vec4(1.0 / src_size, src_size)
#include "SMAA.glsl"
layout(location = 0) in vec2 uv;
layout(location = 1) in vec2 pix;
layout(location = 2) in vec4 offset[3];
layout(location = 0) out vec4 weights;
layout(set = 0, binding = 0) uniform sampler2D edges_tex;
layout(set = 0, binding = 1) uniform sampler2D area_tex;
layout(set = 0, binding = 2) uniform sampler2D search_tex;
void main() {
    weights = SMAABlendingWeightCalculationPS(uv, pix, offset, edges_tex, area_tex, search_tex, vec4(0.0));
}
