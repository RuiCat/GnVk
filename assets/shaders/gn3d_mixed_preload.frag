// gn3d_mixed_preload.frag — 混排 MSAA 预载：采样延迟背景色与深度，写入 MSAA 颜色/深度。
// set 0 binding 0 = hdrImage（延迟光照色，SHADER_READ_ONLY）；binding 1 = gDepthImage（深度）。
// gl_FragDepth 写采样深度，使后续前向物体 against 真实 G-Buffer 深度做测试。
#version 450
layout(set = 0, binding = 0) uniform sampler2D hdrTex;
layout(set = 0, binding = 1) uniform sampler2D depthTex;
layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outColor;
void main() {
    outColor = texture(hdrTex, fragUv);
    gl_FragDepth = texture(depthTex, fragUv).r;
}