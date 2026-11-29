// gn3d_shadow_layer.vert — 多层管线 canonical 阴影层顶点着色器（P4 阴影趟）。
//
// 绑定契约 §3.4.4 阴影例外：set 0 仅 binding 12 = 当前 cascade 的 lightViewProj UBO；
// push constant 仅模型矩阵 64 B。深度专用（无片元阶段）。vec3 位置输入。
#version 450

layout(set = 0, binding = 12) uniform ShadowCascadeUBO {
    mat4 lightViewProj;
} shadow;

layout(push_constant) uniform ModelPC {
    mat4 model;
} pc;

layout(location = 0) in vec3 aPos;

void main() {
    gl_Position = shadow.lightViewProj * pc.model * vec4(aPos, 1.0);
}