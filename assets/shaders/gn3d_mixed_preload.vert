// gn3d_mixed_preload.vert — 混排 MSAA 预载全屏三角形（无顶点缓冲，gl_VertexIndex 生成）。
// 把单采样延迟背景（hdrImage 色 + gDepthImage 深度）载入 MSAA 附件，供混排前向趟 LOAD。
#version 450
layout(location = 0) out vec2 fragUv;
void main() {
    vec2 pos = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    fragUv = pos;
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}