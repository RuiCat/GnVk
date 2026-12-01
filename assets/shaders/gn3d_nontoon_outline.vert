// gn3d_nontoon_outline.vert — NonToon 描边：屏幕空间恒定像素宽度（管线 CW 正面 + 剔背，等效剔正面）。
// 约定：sMATERIAL_UBO.aCustom[4] = (widthPx, color.rgb)；aCustom[10].xy = 视口像素尺寸（引擎每 draw 写入）。
// 宽度按投影后的屏幕像素计算：先求法线方向在屏幕上的投影方向，再沿该方向偏移 widthPx 像素，
// 近景/远景描边粗细一致（旧物体空间常量 0.006 在近景被放大到 30–50px）。
// 输出 UV/alphaCutoff（MASK 同款 alpha test）与世界位置/法线（片元掠射带剔除，
// 只留 |dot(N,V)| 小的轮廓带，丢掉凹处自重叠与单片布背面壳）。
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

layout(binding = 0, set = 1) uniform MaterialUBO {
    vec4 albedo;
    vec4 pbr;
    vec4 emissive;
    vec4 reserved;
    vec4 custom[12];
} mat;

layout(push_constant) uniform ModelPC {
    mat4 model;
} pc;

layout(location = 0) out vec3 fragColor;
layout(location = 1) out vec2 fragUV;
layout(location = 2) out float fragCutoff;
layout(location = 3) out vec3 fragWorldPos;
layout(location = 4) out vec3 fragNormalW;

void main() {
    float widthPx = mat.custom[4].x > 0.0 ? mat.custom[4].x : 2.0;
    vec2 viewport = mat.custom[10].xy;
    vec3 n = length(inNormal) > 1.0e-8 ? normalize(inNormal) : vec3(0.0, 0.0, 1.0);
    vec3 nW = mat3(pc.model) * n;
    nW = length(nW) > 1.0e-8 ? normalize(nW) : vec3(0.0, 0.0, 1.0);
    vec4 posW = pc.model * vec4(inPos, 1.0);
    vec4 clip = scene.viewProj * posW;
    if (viewport.x > 0.0 && viewport.y > 0.0 && clip.w > 1.0e-6) {
        // 法线投影求屏幕方向（只取方向，幅值归一）。
        vec4 clipN = scene.viewProj * vec4(posW.xyz + nW * 0.001, 1.0);
        vec2 delta = (clipN.xy / max(clipN.w, 1.0e-6) - clip.xy / clip.w) * viewport;
        float len = length(delta);
        vec2 dir = len > 1.0e-6 ? delta / len : vec2(0.0);
        // NDC 每像素 = 2/viewport；乘 clip.w 抵消透视除法，得到恒定屏幕宽度。
        clip.xy += dir * (widthPx * 2.0 / viewport) * clip.w;
    } else {
        // 视口未知（UBO 未写）时退回物体空间外扩，保证仍有描边。
        clip = scene.viewProj * (pc.model * vec4(inPos + n * 0.006, 1.0));
    }
    gl_Position = clip;
    fragColor = mat.custom[4].yzw;
    fragUV = inUV;
    fragCutoff = mat.albedo.a;
    fragWorldPos = posW.xyz;
    fragNormalW = nW;
}