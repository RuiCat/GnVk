// gn3d_nontoon_outline.frag — 纯色描边 + MASK alpha test + 掠射带剔除。
// 反壳厚块有两类来源，都在片元解决：
// ① MASK 镂空处本体不写深度 → 同款 alpha test 丢弃镂空壳；
// ② 壳投到本体表面（凹处自重叠 / 单片布背面被本体剔除后壳露出）→ 这些片段要么正面
//    朝向相机、要么背向相机；真正的轮廓带是掠射的（dot(N,V)≈0），只保留 |dot| 小的带。
#version 450
layout(binding = 0, set = 0) uniform SceneUBO {
    mat4 viewProj;
    vec4 cameraPos;
    vec4 ambientLight;
} scene;
layout(binding = 1, set = 1) uniform sampler2D albedoTex;
layout(location = 0) in vec3 fragColor;
layout(location = 1) in vec2 fragUV;
layout(location = 2) in float fragCutoff;
layout(location = 3) in vec3 fragWorldPos;
layout(location = 4) in vec3 fragNormalW;
layout(location = 0) out vec4 outColor;
void main() {
    if (fragCutoff > 0.0 && texture(albedoTex, fragUV).a < fragCutoff) discard;
    vec3 V = normalize(scene.cameraPos.xyz - fragWorldPos);
    float facing = dot(normalize(fragNormalW), V);
    if (facing > 0.35 || facing < -0.30) discard;
    outColor = vec4(fragColor, 1.0);
}