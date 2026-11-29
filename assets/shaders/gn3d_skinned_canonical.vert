// gn3d_skinned_canonical.vert — 蒙皮 canonical 路径（P6）：4 关节 LBS，骨调色板在 set2。
//
// 绑定契约（docs/MULTILAYER_RENDER_PIPELINE_PLAN.md §3.4 / gn.skinned.pbr）：
//   set 0 binding 0 = 场景 UBO（首字段 mat4 viewProj）；
//   set 2 binding 0 = SSBO `mat4 joints[]`（eSKIN_SSBO，索引钳到 4095）；
//   push constant：mat4 model(64) + vec4 color(16)。
// 顶点布局与 GN3d::sSKINNED_VERTEX 逐字段对应；蒙皮数学与 gn3d_skinned_ssbo.vert 逐行一致，
// 仅骨调色板绑定从 set0 binding1 迁到 canonical set2 binding0。
#version 450

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;
layout(location = 3) in vec3 inTangent;
layout(location = 4) in uvec4 inJoints;
layout(location = 5) in vec4 inWeights;

layout(binding = 0, set = 0) uniform SceneUBO {
    mat4 viewProj;
} scene;

layout(binding = 0, set = 2) readonly buffer SkinPaletteSSBO {
    mat4 joints[];
} skin;

layout(push_constant) uniform ModelPC {
    mat4 model;
    vec4 color;
} pc;

layout(location = 0) out vec3 fragNormal;
layout(location = 1) out vec2 fragUv;
layout(location = 2) out vec3 fragWorldPos;

mat3 normalMatrix(mat4 model) {
    mat3 linear = mat3(model);
    float det = determinant(linear);
    return abs(det) > 1.0e-8 ? transpose(inverse(linear)) : mat3(1.0);
}

void main() {
    vec3 skinnedPosition = vec3(0.0);
    vec3 skinnedNormal = vec3(0.0);
    float weightSum = 0.0;

    for(uint slot = 0; slot < 4; ++slot) {
        float weight = max(inWeights[slot], 0.0);
        if(weight <= 0.0) continue;
        uint joint = min(inJoints[slot], 4095u);
        mat4 palette = skin.joints[joint];
        skinnedPosition += (palette * vec4(inPos, 1.0)).xyz * weight;
        skinnedNormal += (mat3(palette) * inNormal) * weight;
        weightSum += weight;
    }

    vec3 localPosition = inPos;
    vec3 localNormal = inNormal;
    if(dot(localNormal, localNormal) < 1.0e-12) localNormal = vec3(0.0, 0.0, 1.0);
    localNormal = normalize(localNormal);
    if(weightSum > 1e-6) {
        localPosition = skinnedPosition / weightSum;
        if(dot(skinnedNormal, skinnedNormal) > 1.0e-12) localNormal = normalize(skinnedNormal);
    }

    vec4 worldPosition = pc.model * vec4(localPosition, 1.0);
    gl_Position = scene.viewProj * worldPosition;
    fragWorldPos = worldPosition.xyz;
    vec3 n = normalMatrix(pc.model) * localNormal;
    if(dot(n, n) < 1.0e-12) n = vec3(0.0, 0.0, 1.0);
    fragNormal = normalize(n);
    fragUv = inUv;
}