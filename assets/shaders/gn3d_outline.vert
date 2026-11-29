// gn3d_outline.vert — 多层管线描边层顶点着色器（P4 描边趟）。
//
// 反向外扩壳的简化容器可验版本：把位置按外扩系数放大并略向远处推（z+0.02），
// 配合描边层「深度写关 + LEQUAL」状态，使外扩壳只在主体轮廓之外（深度缓冲仍为远平面）
// 显示，主体内部因深度更近而被拒。生产描边用沿法线外扩 + 正面剔除（闭合网格）；
// 本砖用放大 + 深度偏移在平面四边形上产生可见边框。
// 外扩系数走 push override0.x（来自材质 aCustom[0].x）；<=0 时回退默认 1.4。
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
    float scale = pc.override0.x > 0.0 ? pc.override0.x : 1.4; // 外扩系数（参数化，默认 1.4）
    vec3 p = aPos * scale;
    p.z += 0.02;         // 略推远（深度更大）：只在主体轮廓外通过 LEQUAL 深度测试
    gl_Position = scene.viewProj * pc.model * vec4(p, 1.0);
}