// gn3d_layer.frag — 多层管线 canonical 路径片元着色器（P3 最小闭环，gn.layer 程序）。
//
// set 1 binding 0 = 材质 UBO（256 B，sMATERIAL_UBO：albedo/pbr/emissive/reserved/custom[12]）。
// 输出 albedo.rgb（不采样纹理）；证明 canonical set0+set1 UBO 绑定 + push constant 通路。
#version 450

layout(set = 1, binding = 0) uniform MaterialUBO {
    vec4 albedo;    // rgb + alphaCutoff
    vec4 pbr;       // roughness, metallic, ao, reserved
    vec4 emissive;
    vec4 reserved;
    vec4 custom[12];
} mat;

layout(location = 0) out vec4 outColor;

void main() {
    outColor = vec4(mat.albedo.rgb, mat.albedo.a);
}