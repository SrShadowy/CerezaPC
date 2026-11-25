#version 460
// CerezaPC cvk post-processing: the game's picture resampled to the window rectangle.
// mode: 0 nearest, 1 bilinear, 2 bicubic (Catmull-Rom), 3 zero-tangent cubic, 4 B-spline, 5 Mitchell-Netravali,
//       6 Gaussian, 7 Lanczos (3 lobes), 8 area (exact coverage of each window pixel).
// Downscaling (a resolution scale above 1) widens every kernel by the ratio, so all of them average the extra pixels
// (supersampling); upscaling keeps the kernel at one source texel.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(set = 0, binding = 0) uniform sampler2D src;
layout(push_constant) uniform PC { vec2 src_size; vec2 dst_size; int mode; float sharp; };

const float PI = 3.14159265358979;

// Mitchell-Netravali family (B, C): Catmull-Rom (0, 1/2), zero-tangent (0, 0), B-spline (1, 0), Mitchell (1/3, 1/3)
float cubic(float x, float B, float C) {
    x = abs(x);
    if (x < 1.0) return ((12.0 - 9.0 * B - 6.0 * C) * x * x * x + (-18.0 + 12.0 * B + 6.0 * C) * x * x + (6.0 - 2.0 * B)) / 6.0;
    if (x < 2.0) return ((-B - 6.0 * C) * x * x * x + (6.0 * B + 30.0 * C) * x * x + (-12.0 * B - 48.0 * C) * x + (8.0 * B + 24.0 * C)) / 6.0;
    return 0.0;
}

float sinc(float x) { return x == 0.0 ? 1.0 : sin(PI * x) / (PI * x); }

float kernel(float x) {
    if (mode == 2) return cubic(x, 0.0, 0.5);
    if (mode == 3) return cubic(x, 0.0, 0.0);
    if (mode == 4) return cubic(x, 1.0, 0.0);
    if (mode == 5) return cubic(x, 1.0 / 3.0, 1.0 / 3.0);
    if (mode == 6) return exp(-2.0 * x * x);                     // sigma 0.5 texel
    if (mode == 7) return abs(x) < 3.0 ? sinc(x) * sinc(x / 3.0) : 0.0;
    return 0.0;
}

float support() { return mode == 7 ? 3.0 : mode == 6 ? 1.5 : 2.0; }

// the length of [a, b] inside texel t (area filter)
float overlap(float a, float b, float t) { return max(0.0, min(b, t + 1.0) - max(a, t)); }

vec4 area_filter(vec2 p) {
    vec2 r = src_size / dst_size;                                // source texels per window pixel
    vec2 lo = p * src_size - 0.5 * max(r, vec2(1.0)), hi = lo + max(r, vec2(1.0));
    vec4 sum = vec4(0.0);
    float wsum = 0.0;
    for (float y = floor(lo.y); y < hi.y; y += 1.0) {
        for (float x = floor(lo.x); x < hi.x; x += 1.0) {
            float w = overlap(lo.x, hi.x, x) * overlap(lo.y, hi.y, y);
            sum += w * texelFetch(src, clamp(ivec2(x, y), ivec2(0), ivec2(src_size) - 1), 0);
            wsum += w;
        }
    }
    return sum / max(wsum, 1e-6);
}

vec4 kernel_filter(vec2 p) {
    vec2 scale = max(src_size / dst_size, vec2(1.0));            // kernel width in source texels
    vec2 c = p * src_size - 0.5;
    vec2 reach = ceil(support() * scale);
    vec4 sum = vec4(0.0);
    float wsum = 0.0;
    for (float j = -reach.y; j <= reach.y + 1.0; j += 1.0) {
        float ty = floor(c.y) + j, wy = kernel((ty - c.y) / scale.y);
        if (wy == 0.0) continue;
        for (float i = -reach.x; i <= reach.x + 1.0; i += 1.0) {
            float tx = floor(c.x) + i, w = wy * kernel((tx - c.x) / scale.x);
            if (w == 0.0) continue;
            sum += w * texelFetch(src, clamp(ivec2(tx, ty), ivec2(0), ivec2(src_size) - 1), 0);
            wsum += w;
        }
    }
    return sum / (abs(wsum) > 1e-6 ? wsum : 1.0);
}

void main() {
    if (mode == 0) color = texelFetch(src, clamp(ivec2(uv * src_size), ivec2(0), ivec2(src_size) - 1), 0);
    else if (mode == 1) color = texture(src, uv);
    else if (mode == 8) color = area_filter(uv);
    else color = kernel_filter(uv);
    color = clamp(color, 0.0, 1.0);
}
