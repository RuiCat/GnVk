// gn3d_nontoon.frag — NonToon（lilxyzw, zlib 许可）核心着色模型的 Vulkan/GLSL 移植（P1）。
//
// 对应上游 Shaders/urp.hlsl + Modules/{Shade,Specular,RimLight,RimShade,Lighten}：
//   * 光照求和 + 背面光（backlight）+ 假屏空间边缘光（P1 无深度纹理，screenrim 固定 1）
//   * Ramp 阴影：NdotL -> smoothstep(shadeRange) -> 阴影色/亮色插值（P1 用程序化 ramp，
//     上游的共享 Gradient 纹理数组留 P2）
//   * 各向异性 GGX 高光（P1 用各向同性 GGX + TBN 法线）
//   * 边缘光（RimLight）、亮度提升（Lighten）用 material.custom 参数控制
// 复用 canonical PBR 的 set0（Scene/Light/Shadow/GI/Fog）与 set1（Material/albedo/normal）。
// 材质参数（sMATERIAL_UBO.custom）：
//   custom[0] = (shadeMin, shadeMax, rimMin, rimMax)
//   custom[1] = (rimColor.rgb, rimMultAlbedo)
//   custom[2] = (shadowTint.rgb, backlightSharpness)
//   custom[3] = (specColor.rgb, specStrength)
//   custom[4] = (outlineWidthPx, outlineColor.rgb)（描边 vert 用）
//   custom[5..7] = ramp 深影/影/受光（UBO 回退梯度）
//   custom[8].x = ramp 纹理行号（0 皮肤/1 布料/2 头发/3 通用）
//   custom[9].x = ramp 纹理可用标志（引擎写入）
//   custom[10].xy = 视口像素尺寸（引擎写入，描边 vert 用）
//   custom[11] = 调试开关：x>0.5 强制 ramp deep 档、y>0.5 关高光（推翻条件截图用）
#version 450
#define MAX_LIGHTS 8
#extension GL_GOOGLE_include_directive : require
#define PI 3.14159265359
#include "brdfLighting.glsl"

// 上游 hlsl 的 saturate 在 GLSL 里没有，补两个重载。
float saturate(float x) { return clamp(x, 0.0, 1.0); }
vec3 saturate(vec3 x) { return clamp(x, vec3(0.0), vec3(1.0)); }

layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec2 fragUV;
layout(location = 3) in mat3 fragTBN;

layout(binding = 0, set = 0) uniform SceneUBO {
    mat4 viewProj;
    vec4 cameraPos;
    vec4 ambientLight;
} scene;

struct Light {
    vec4 color;
    vec4 position;
    vec4 direction;
    vec4 attenuation;
    vec4 coneAngles;
};
layout(binding = 2, set = 0) uniform LightUBO {
    Light lights[MAX_LIGHTS];
    vec4 ambientLight;
    float lightCount;
    float _pad0, _pad1, _pad2;
    mat4 shadowLightVP[4];
    vec4 shadowParams;
    vec4 cascadeSplits;
    vec4 shadowTexelWorld;
    vec4 cubeShadowRange[MAX_LIGHTS];
} lightData;

layout(binding = 4, set = 0) uniform sampler2DArray shadowSampler;

layout(binding = 6, set = 0) uniform FogUBO {
    vec4 fogColor;
    vec4 fogParams;
    vec4 atmosphere;
    vec4 atmosphere2;
} fog;

layout(binding = 7, set = 0) uniform GIUBO {
    vec4 indirect;
    vec4 aoParams;
    vec4 envParams;
    vec4 sh[9];
    mat4 invViewProj;
} gi;

layout(binding = 0, set = 1) uniform MaterialUBO {
    vec4 albedo;
    vec4 pbr;
    vec4 emissive;
    vec4 reserved;
    vec4 custom[12];
} mat;

layout(binding = 1, set = 1) uniform sampler2D albedoTex;
layout(binding = 2, set = 1) uniform sampler2D normalTex;
// 共享遮罩（NonToon modules 的 mask 纹理；默认白图 = 全 1，不影响现有画面）。
// 通道约定（P2-lite）：r=rim、g=specular、b=backlight。
layout(binding = 4, set = 1) uniform sampler2D maskTex;
// ramp 纹理：64x4，行=材质类别（0 皮肤 / 1 布料 / 2 头发 / 3 通用），列=shade。
layout(binding = 3, set = 1) uniform sampler2D rampTex;

layout(location = 0) out vec4 outColor;

// SH9 辐照度（与 canonical PBR 逐式一致）。
vec3 evalSH9(vec3 n) {
    float b0 = 0.2820947918;
    float b1 = 0.4886025119 * n.y;
    float b2 = 0.4886025119 * n.z;
    float b3 = 0.4886025119 * n.x;
    float b4 = 1.0925484306 * n.x * n.y;
    float b5 = 1.0925484306 * n.y * n.z;
    float b6 = 0.3153915653 * (3.0 * n.z * n.z - 1.0);
    float b7 = 1.0925484306 * n.x * n.z;
    float b8 = 0.5462742153 * (n.x * n.x - n.y * n.y);
    vec3 irr = (PI * b0) * gi.sh[0].rgb;
    irr += (2.0 * PI / 3.0) * (b1 * gi.sh[1].rgb + b2 * gi.sh[2].rgb + b3 * gi.sh[3].rgb);
    irr += (PI / 4.0) * (b4 * gi.sh[4].rgb + b5 * gi.sh[5].rgb + b6 * gi.sh[6].rgb
                         + b7 * gi.sh[7].rgb + b8 * gi.sh[8].rgb);
    return max(irr, vec3(0.0));
}

int selectCascade(vec3 worldPos) {
    int cascadeCount = int(clamp(lightData.shadowParams.y, 1.0, 4.0));
    for (int i = 0; i < cascadeCount; ++i) {
        vec4 clip = lightData.shadowLightVP[i] * vec4(worldPos, 1.0);
        if (clip.w <= 0.0) continue;
        vec3 ndc = clip.xyz / clip.w;
        if (ndc.x >= -1.0 && ndc.x <= 1.0 && ndc.y >= -1.0 && ndc.y <= 1.0 &&
            ndc.z >= 0.0 && ndc.z <= 1.0)
            return i;
    }
    return -1;
}

float shadowCompare(vec2 uv, float layer, float receiver) {
    float occluder = textureLod(shadowSampler, vec3(uv, layer), 0.0).r;
    return receiver <= occluder ? 1.0 : 0.0;
}

float shadowFactorCSM(vec3 worldPos, vec3 N, vec3 L) {
    int cascade = selectCascade(worldPos);
    if (cascade < 0) return 1.0;
    float texelWorld = lightData.shadowTexelWorld[cascade];
    vec4 fragPosLight = lightData.shadowLightVP[cascade] * vec4(worldPos + N * texelWorld * 2.0, 1.0);
    vec3 ndc = fragPosLight.xyz / max(fragPosLight.w, 0.0001);
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || ndc.z < 0.0 || ndc.z > 1.0)
        return 1.0;
    float bias = max(0.002 * (1.0 - dot(N, L)), 0.0005);
    float texel = 1.0 / max(lightData.shadowParams.x, 1.0);
    float receiver = ndc.z - bias;
    float shadow = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            shadow += shadowCompare(uv + vec2(float(x), float(y)) * texel, float(cascade), receiver);
    return shadow / 9.0;
}

float fogAmountAt(vec3 worldPosition) {
    float distanceToCamera = length(worldPosition - scene.cameraPos.xyz);
    float heightScale = exp(-fog.fogParams.y * max(worldPosition.y - fog.fogParams.z, 0.0));
    float amount = 1.0 - exp(-fog.fogParams.x * heightScale * distanceToCamera);
    return clamp(amount, 0.0, fog.fogParams.w);
}

void main() {
    vec4 albedoSample = texture(albedoTex, fragUV);
    vec4 sharedMask = texture(maskTex, fragUV);
    vec3 texNormal = texture(normalTex, fragUV).rgb;
    float alphaCutoff = mat.albedo.a;
    float alpha = albedoSample.a * mat.pbr.w;
    if (alphaCutoff > 0.0 && alpha < alphaCutoff) discard;

    vec3 N = normalize(fragNormal);
    if (!all(greaterThan(texNormal, vec3(0.999))) && length(texNormal) > 0.01) {
        texNormal = normalize(texNormal * 2.0 - 1.0);
        N = normalize(fragTBN * texNormal);
    }
    vec3 V = normalize(scene.cameraPos.xyz - fragWorldPos);
    vec3 albedo = albedoSample.rgb * mat.albedo.rgb;
    float roughness = clamp(mat.pbr.x, 0.04, 1.0);
    float metallic = clamp(mat.pbr.y, 0.0, 1.0);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);

    // 参数：custom 全零时用 NonToon 默认值（Shade 默认 range、白高光、冷阴影）。
    vec2 shadeRange = mat.custom[0].xy;
    if (shadeRange.x >= shadeRange.y) shadeRange = vec2(0.15, 0.75);
    vec2 rimRange = mat.custom[0].zw;
    if (rimRange.x >= rimRange.y) rimRange = vec2(0.55, 0.95);
    vec3 rimColor = mat.custom[1].rgb;
    if (dot(rimColor, rimColor) <= 0.0) rimColor = vec3(0.55, 0.60, 0.75);
    float rimMultAlbedo = clamp(mat.custom[1].a, 0.0, 1.0);
    // 3 段 Gradient（P2-lite）：custom[5]=深影、custom[6]=影（旧 shadowTint）、custom[7]=受光。
    vec3 deepShade = mat.custom[5].rgb;
    if (dot(deepShade, deepShade) <= 0.0) deepShade = vec3(0.42, 0.40, 0.52);
    vec3 shadeColor = mat.custom[6].rgb;
    if (dot(shadeColor, shadeColor) <= 0.0) shadeColor = mat.custom[2].rgb;
    if (dot(shadeColor, shadeColor) <= 0.0) shadeColor = vec3(0.60, 0.64, 0.78);
    vec3 litColor = mat.custom[7].rgb;
    if (dot(litColor, litColor) <= 0.0) litColor = vec3(1.0);
    float backlightSharpness = mat.custom[2].a > 0.0 ? mat.custom[2].a : 1.5;
    vec3 specColor = mat.custom[3].rgb;
    if (dot(specColor, specColor) <= 0.0) specColor = vec3(1.0);
    float specStrength = mat.custom[3].a > 0.0 ? mat.custom[3].a : 0.35;
    if (mat.custom[11].y > 0.5) specStrength = 0.0; // 调试：关高光（皮肤塑料感推翻条件）

    // ── 光照求和（NonToon SCCalculateLight：背面光并入灯色）──
    vec3 lightDirSum = vec3(0.0);
    vec3 lightColorSum = vec3(0.0);
    vec3 specSum = vec3(0.0);
    float NdotV = max(dot(N, V), 0.0);
    int count = int(lightData.lightCount);
    for (int i = 0; i < count && i < MAX_LIGHTS; i++) {
        Light L = lightData.lights[i];
        vec3 lightColor = L.color.rgb * L.color.a;
        vec3 Ldir;
        float attenuation = 1.0;
        if (L.position.w < 0.5) {
            Ldir = normalize(-L.direction.xyz);
        } else if (L.position.w < 1.5) {
            vec3 toLight = L.position.xyz - fragWorldPos;
            float dist = length(toLight);
            if (L.attenuation.w > 0.0 && dist > L.attenuation.w) continue;
            Ldir = toLight / max(dist, 0.0001);
            attenuation = 1.0 / (L.attenuation.x + L.attenuation.y * dist + L.attenuation.z * dist * dist);
        } else {
            vec3 toLight = L.position.xyz - fragWorldPos;
            float dist = length(toLight);
            if (L.attenuation.w > 0.0 && dist > L.attenuation.w) continue;
            Ldir = toLight / max(dist, 0.0001);
            float theta = dot(-Ldir, normalize(L.direction.xyz));
            float epsilon = L.coneAngles.x - L.coneAngles.y;
            float spot = clamp((theta - L.coneAngles.y) / max(epsilon, 0.0001), 0.0, 1.0);
            attenuation = spot / (L.attenuation.x + L.attenuation.y * dist + L.attenuation.z * dist * dist);
        }
        float shadowType = L.direction.w;
        float shadow = 1.0;
        if (shadowType > 0.5 && shadowType < 1.5) shadow = shadowFactorCSM(fragWorldPos, N, Ldir);
        vec3 radiance = lightColor * attenuation * shadow;
        // 背面光：仅对带阴影的方向光（与上游 SCCalculateLight 一致）
        if (shadowType > 0.5 && shadowType < 1.5) {
            float factor = saturate(dot(Ldir, V) + 0.25);
            factor *= factor;
            float NdotL = dot(N, Ldir);
            float NdotV = dot(N, V);
            float mixv = (0.75 - NdotV + NdotL) * backlightSharpness + 0.5;
            float rim = saturate(mixv - (factor * 0.75 + 0.25));
            radiance *= saturate(factor + rim * rim) * sharedMask.b; // b=backlight mask
        }
        // 高光逐灯累积（NonToon Specular：只用直光，不混环境光；避免大面积死白）。
        {
            vec3 H = normalize(V + Ldir);
            float NdotLp = saturate(dot(N, Ldir));
            float specRough = max(roughness, 0.35); // 皮肤这类光滑材质也不至于像塑料
            float D = DistributionGGX(N, H, specRough);
            float G = GeometrySmith(N, V, Ldir, specRough);
            vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);
            float spec = D * G / (4.0 * max(NdotV, 0.001) * max(NdotLp, 0.001));
            specSum += spec * NdotLp * radiance * sharedMask.g;
        }
        lightDirSum += Ldir * dot(radiance, vec3(0.333333));
        lightColorSum += radiance;
    }

    // ── 环境光（SH9；GI 关闭时退回 scene/light ambient）──
    vec3 envColor;
    if (gi.indirect.x > 0.0) {
        envColor = evalSH9(N) * 0.31830988618 * gi.indirect.x * clamp(mat.pbr.z, 0.0, 1.0);
    } else {
        envColor = scene.ambientLight.rgb * lightData.ambientLight.rgb;
    }
    envColor *= 1.0;

    // ── NonToon：L 偏移 + Ramp 阴影 ──
    vec3 L = normalize(lightDirSum + V * 1.5 + vec3(0.0, 1.0, 0.0));
    float NdotLraw = dot(N, L);
    float NdotL = NdotLraw * 0.5 + 0.5;
    NdotL = min(NdotL, shadeRange.y);
    float shade = smoothstep(shadeRange.x, shadeRange.y, NdotL);
    if (mat.custom[11].x > 0.5) shade = 0.0; // 调试：强制 deep 档（皮肤塑料感推翻条件）
    vec3 rampUbo = shade < 0.5 ? mix(deepShade, shadeColor, shade * 2.0)
                               : mix(shadeColor, litColor, (shade - 0.5) * 2.0);
    // 优先采样 ramp 纹理（aCustom[8].x = 行号 0..3）；纹理缺失（白图）时回退 UBO 梯度。
    int rampRow = clamp(int(mat.custom[8].x), 0, 3);
    vec3 rampTexCol = texture(rampTex, vec2(clamp(shade, 0.0, 1.0),
                                            (float(rampRow) + 0.5) / 4.0)).rgb;
    vec3 ramp = (mat.custom[9].x > 0.5) ? rampTexCol : rampUbo; // 引擎在 UBO 里标记 ramp 纹理可用
    // 引擎灯是 PBR radiance 口径：直接光按 1/PI 归一，albedo*lightColor 才不过曝。
    vec3 lightColor = envColor + lightColorSum * (1.0 / PI) * mix(0.5, 1.0, saturate(1.0 / max(dot(lightColorSum, vec3(1.0)), 1e-4)));
    vec3 col = albedo * ramp * lightColor;

    // ── 高光：逐灯累积结果（见上面的 specSum）──
    col += specSum * specColor * specStrength; // g=spec mask

    // ── 边缘光（RimLight）──
    float rim = smoothstep(rimRange.x, rimRange.y, 1.0 - NdotV);
    col += rim * rimColor * mix(vec3(1.0), albedo, rimMultAlbedo) * (0.3 + 0.7 * shade) * sharedMask.r; // r=rim mask

    col += mat.emissive.rgb * mat.emissive.a;

    float fogAmount = fogAmountAt(fragWorldPos);
    vec3 fogged = mix(fog.fogColor.rgb, col, 1.0 - fogAmount);
    outColor = vec4(fogged, mix(alpha, 1.0, fogAmount));
}