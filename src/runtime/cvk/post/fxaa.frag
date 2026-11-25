#version 460
// CerezaPC cvk post-processing: FXAA (fast approximate anti-aliasing, the classic edge-directed form). Edges whose
// luma contrast passes the threshold are blurred along the edge, not across it; flat areas and text are left alone.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(set = 0, binding = 0) uniform sampler2D src;
layout(push_constant) uniform PC { vec2 src_size; vec2 dst_size; int mode; float sharp; };

const float REDUCE_MIN = 1.0 / 128.0, REDUCE_MUL = 1.0 / 8.0, SPAN_MAX = 8.0;
const float EDGE_THRESHOLD = 0.125, EDGE_THRESHOLD_MIN = 0.0312;

float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }

void main() {
    vec2 px = 1.0 / src_size;
    vec4 m = texture(src, uv);
    float lnw = luma(texture(src, uv + vec2(-1.0, -1.0) * px).rgb), lne = luma(texture(src, uv + vec2(1.0, -1.0) * px).rgb);
    float lsw = luma(texture(src, uv + vec2(-1.0, 1.0) * px).rgb), lse = luma(texture(src, uv + vec2(1.0, 1.0) * px).rgb);
    float lm = luma(m.rgb);
    float lmin = min(lm, min(min(lnw, lne), min(lsw, lse))), lmax = max(lm, max(max(lnw, lne), max(lsw, lse)));
    if (lmax - lmin < max(EDGE_THRESHOLD_MIN, lmax * EDGE_THRESHOLD)) {
        color = m;
        return;
    }
    vec2 dir = vec2(-((lnw + lne) - (lsw + lse)), (lnw + lsw) - (lne + lse));
    float reduce = max((lnw + lne + lsw + lse) * 0.25 * REDUCE_MUL, REDUCE_MIN);
    float rcp_min = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * rcp_min, vec2(-SPAN_MAX), vec2(SPAN_MAX)) * px;
    vec3 a = 0.5 * (texture(src, uv + dir * (1.0 / 3.0 - 0.5)).rgb + texture(src, uv + dir * (2.0 / 3.0 - 0.5)).rgb);
    vec3 b = a * 0.5 + 0.25 * (texture(src, uv - dir * 0.5).rgb + texture(src, uv + dir * 0.5).rgb);
    float lb = luma(b);
    color = vec4((lb < lmin || lb > lmax) ? a : b, m.a);
}
