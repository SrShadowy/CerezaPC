#version 460
// CerezaPC cvk post-processing: FSR 1 RCAS (robust contrast-adaptive sharpening; third_party/ffx_fsr1, AMD, MIT), fp32.
// sharpness (graphics.ini): con0 from FsrRcasCon; gl_FragCoord relative to the output rectangle.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(set = 0, binding = 0) uniform sampler2D src;
layout(push_constant) uniform PC { uvec4 con0, con1, con2, con3; vec2 origin; };
#define A_GPU 1
#define A_GLSL 1
#include "ffx_a.h"
#define FSR_RCAS_F 1
AF4 FsrRcasLoadF(ASU2 p) { return texelFetch(src, p, 0); }
void FsrRcasInputF(inout AF1 r, inout AF1 g, inout AF1 b) {}
#include "ffx_fsr1.h"
void main() {
    AF3 c;
    FsrRcasF(c.r, c.g, c.b, AU2(gl_FragCoord.xy - origin), con0);
    color = vec4(c, 1.0);
}
