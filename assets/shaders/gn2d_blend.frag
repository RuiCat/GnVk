#version 450
// GN_mini 2D 可分离混合片段着色器（2D_LIBRARY_PLAN P7，Q1=标准公式，反馈环架构）。
// 读 dst（input attachment 反馈环，GENERAL 布局 + 自依赖 BY_REGION），按 W3C Compositing
// 可分离混合公式计算，spec constant BLEND_MODE 选模式。输出 = mix(dst, blend(src,dst), srcA)。
layout(location=0) in vec2 fragUV;
layout(location=1) in vec4 fragColor;
layout(binding=1, set=0) uniform sampler2D texSampler;
layout(input_attachment_index=0, binding=2, set=0) uniform subpassInput dstInput;
layout(constant_id=0) const int BLEND_MODE = 3; // 3柔光 4黑蒙发光 7幻象 10反差半 12强光 13调和发光
layout(location=0) out vec4 outColor;

// W3C 可分离混合公式（src=Cb 前景, dst=Cs 背景；此处 s=src, d=dst）
float softLight(float d, float s) {
    if (s <= 0.5) return d - (1.0 - 2.0*s) * d * (1.0 - d);
    float dd = (d <= 0.25) ? ((16.0*d - 12.0)*d + 4.0)*d : sqrt(d);
    return d + (2.0*s - 1.0) * (dd - d);
}
float hardLight(float d, float s) { return (s <= 0.5) ? (2.0*s*d) : (1.0 - 2.0*(1.0-s)*(1.0-d)); }
float colorDodge(float d, float s) { return (d <= 0.0) ? 0.0 : ((s >= 1.0) ? 1.0 : min(1.0, d/(1.0-s))); }
float colorBurn(float d, float s) { return (d >= 1.0) ? 1.0 : ((s <= 0.0) ? 0.0 : 1.0 - min(1.0, (1.0-d)/s)); }
float difference(float d, float s) { return abs(d - s); }
float exclusion(float d, float s) { return d + s - 2.0*d*s; }
float screen(float d, float s) { return d + s - d*s; }

vec3 blendVec(vec3 d, vec3 s) {
    if (BLEND_MODE == 3) return vec3(softLight(d.r,s.r), softLight(d.g,s.g), softLight(d.b,s.b));
    if (BLEND_MODE == 12) return vec3(hardLight(d.r,s.r), hardLight(d.g,s.g), hardLight(d.b,s.b));
    if (BLEND_MODE == 13) return vec3(colorDodge(d.r,s.r), colorDodge(d.g,s.g), colorDodge(d.b,s.b)); // 调和发光→color-dodge（登记映射）
    if (BLEND_MODE == 4) return vec3(screen(d.r,s.r), screen(d.g,s.g), screen(d.b,s.b)); // 黑蒙发光→screen（登记）
    if (BLEND_MODE == 7) return vec3(colorBurn(d.r,s.r), colorBurn(d.g,s.g), colorBurn(d.b,s.b)); // 幻象→color-burn（登记近似）
    if (BLEND_MODE == 10) return vec3(exclusion(d.r,s.r), exclusion(d.g,s.g), exclusion(d.b,s.b)); // 反差半→exclusion（登记）
    return s;
}

void main() {
    vec4 src = texture(texSampler, fragUV) * fragColor;
    vec4 dst = subpassLoad(dstInput);
    vec3 blended = blendVec(dst.rgb, src.rgb);
    // 标准 alpha 合成：result = mix(dst, blended, srcA)；alpha = srcA + dstA(1-srcA)
    outColor.rgb = mix(dst.rgb, blended, src.a);
    outColor.a = src.a + dst.a * (1.0 - src.a);
}
