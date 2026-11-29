// gn3d_pbr_canonical.vert — canonical 纹理 PBR 顶点着色器（Phase A1）。
//
// 绑定契约：set0 binding0 = 场景 UBO（viewProj + cameraPos + ambientLight，VkSceneUBO）；
// push constant mat4 model(64)。顶点布局 = VkVertex3D（stride 44：pos/normal/tangent/uv）。
// 世界空间位置/法线/切线/UV + TBN，与 legacy gn3d_pbr.vert 逐行一致（仅顶点布局/绑定改 canonical）。
#version 450

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inTangent;
layout(location = 3) in vec2 inUV;

layout(binding = 0, set = 0) uniform SceneUBO {
    mat4 viewProj;
    vec4 cameraPos;
    vec4 ambientLight;
} scene;

layout(push_constant) uniform ModelPC {
    mat4 model;
} pc;

layout(location = 0) out vec3 fragWorldPos;
layout(location = 1) out vec3 fragNormal;
layout(location = 2) out vec2 fragUV;
layout(location = 3) out mat3 fragTBN;

mat3 normalMatrix(mat4 model) {
    mat3 linear = mat3(model);
    float det = determinant(linear);
    return abs(det) > 1.0e-8 ? transpose(inverse(linear)) : mat3(1.0);
}

void main() {
    vec4 worldPos = pc.model * vec4(inPos, 1.0);
    gl_Position = scene.viewProj * worldPos;
    fragWorldPos = worldPos.xyz;

    vec3 N = normalMatrix(pc.model) * inNormal;
    if (dot(N, N) < 1.0e-12) N = vec3(0.0, 0.0, 1.0);
    N = normalize(N);
    fragNormal = N;

    vec3 T = mat3(pc.model) * inTangent;
    T -= N * dot(T, N);
    if (dot(T, T) < 1.0e-8) {
        vec3 axis = abs(N.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        T = cross(axis, N);
    }
    T = normalize(T);
    vec3 B = cross(N, T);
    fragTBN = mat3(T, B, N);

    fragUV = inUV;
}