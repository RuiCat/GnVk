// gn3d_layer.vert — 多层管线 canonical 路径顶点着色器（P3 最小闭环）。
//
// 绑定契约（docs/MULTILAYER_RENDER_PIPELINE_PLAN.md §3.4）：
//   set 0 binding 0 = 场景 UBO（首字段 mat4 viewProj）；
//   push constant 128 B：mat4 model(64) + vec4 override(16) + 余量。
// 只静态使用 set0 binding0；其余 canonical 槽位本程序不采样，无需写描述符。
#version 450

layout(set = 0, binding = 0) uniform SceneUBO {
    mat4 viewProj;
} scene;

layout(push_constant) uniform LayerPC {
    mat4 model;
    vec4 override0;
} pc;

layout(location = 0) in vec3 aPos;

void main() {
    gl_Position = scene.viewProj * pc.model * vec4(aPos, 1.0);
}