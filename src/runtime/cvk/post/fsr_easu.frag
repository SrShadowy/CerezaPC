#version 460
// CerezaPC cvk post-processing: FSR 1 EASU (edge-adaptive spatial upsampling; third_party/ffx_fsr1, AMD, MIT), fp32.
// The constants come from FsrEasuCon on the CPU (cvk_fsr.c); gl_FragCoord is relative to the output rectangle.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(set = 0, binding = 0) uniform sampler2D src;
layout(push_constant) uniform PC { uvec4 con0, con1, con2, con3; vec2 origin; };
#define A_GPU 1
#define A_GLSL 1
#include "ffx_a.h"
#define FSR_EASU_F 1
AF4 FsrEasuRF(AF2 p) { return textureGather(src, p, 0); }
AF4 FsrEasuGF(AF2 p) { return textureGather(src, p, 1); }
AF4 FsrEasuBF(AF2 p) { return textureGather(src, p, 2); }
#include "ffx_fsr1.h"
void main() {
    AF3 c;
    FsrEasuF(c, AU2(gl_FragCoord.xy - origin), con0, con1, con2, con3);
    color = vec4(c, 1.0);
}
