// gn3d_layer_alt.frag — 多层管线第二个程序 gn.layer.alt 的片元着色器（P3 多着色器闭环）。
//
// 与 gn3d_layer.frag 共用同一顶点着色器与 canonical 绑定，但输出固定品红，
// 证明「同一帧同一层两个不同程序各自正确」（R1）。材质 UBO 布局相同。
#version 450

layout(set = 1, binding = 0) uniform MaterialUBO {
    vec4 albedo;
    vec4 pbr;
    vec4 emissive;
    vec4 reserved;
    vec4 custom[12];
} mat;

layout(location = 0) out vec4 outColor;

void main() {
    outColor = vec4(1.0, 0.0, 1.0, 1.0); // 固定品红，与 albedo 无关
}