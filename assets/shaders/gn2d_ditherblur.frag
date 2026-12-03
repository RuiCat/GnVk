#version 450
// GN_mini 2D 抖动模糊片段着色器（2D_LIBRARY_PLAN P7，Q4=实现）。
// 模糊 = 源纹理 3×3 高斯多 tap（偏移随 blur 半径缩放，不需读 dst）；
// 抖动 = Bayer 4×4 有序矩阵加色（dither 幅度）。push constant 传 texel/blur/dither。
layout(location=0) in vec2 fragUV;
layout(location=1) in vec4 fragColor;
layout(binding=1, set=0) uniform sampler2D texSampler;
layout(push_constant) uniform BlurPC {
    vec2 texel;   // 1/宽, 1/高
    float blur;   // 模糊半径（像素），0=不模糊
    float dither; // 抖动幅度 0..1
} pc;
layout(location=0) out vec4 outColor;

const float bayer[16] = float[16](
     0.0/16.0,  8.0/16.0,  2.0/16.0, 10.0/16.0,
    12.0/16.0,  4.0/16.0, 14.0/16.0,  6.0/16.0,
     3.0/16.0, 11.0/16.0,  1.0/16.0,  9.0/16.0,
    15.0/16.0,  7.0/16.0, 13.0/16.0,  5.0/16.0);

void main() {
    vec2 off = pc.texel * max(pc.blur, 0.0);
    // 3×3 高斯核 [1 2 1; 2 4 2; 1 2 1]/16
    vec4 c = texture(texSampler, fragUV) * 4.0;
    c += texture(texSampler, fragUV + vec2( off.x, 0.0)) * 2.0;
    c += texture(texSampler, fragUV + vec2(-off.x, 0.0)) * 2.0;
    c += texture(texSampler, fragUV + vec2(0.0,  off.y)) * 2.0;
    c += texture(texSampler, fragUV + vec2(0.0, -off.y)) * 2.0;
    c += texture(texSampler, fragUV + vec2( off.x,  off.y));
    c += texture(texSampler, fragUV + vec2(-off.x,  off.y));
    c += texture(texSampler, fragUV + vec2( off.x, -off.y));
    c += texture(texSampler, fragUV + vec2(-off.x, -off.y));
    c /= 16.0;
    c *= fragColor;
    // Bayer 有序抖动（按屏幕像素索引）
    ivec2 fc = ivec2(gl_FragCoord.xy);
    float th = bayer[(fc.x & 3) + ((fc.y & 3) << 2)] - 0.5;
    c.rgb += th * pc.dither;
    outColor = c;
}
