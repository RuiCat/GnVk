// gn3d_pbr_canonical.frag — canonical 纹理 PBR 片段着色器（Phase A1：直光 + 纹理）。
//
// 绑定契约：
//   set0 binding0 = SceneUBO（viewProj/cameraPos/ambientLight）；binding2 = LightUBO（lights[8]）。
//   set1 binding0 = MaterialUBO（albedo/pbr/emissive）；binding1 = albedo 纹理；binding2 = normal 纹理。
// 直光 Cook-Torrance（GGX/Smith/Fresnel，复用 brdfLighting.glsl）+ 法线贴图 + alphaCutoff + 自发光。
// v1 不含阴影/IBL/雾（与 legacy 全量 parity 留 Phase A2）；ambient 用分析环境光近似。
#version 450
#define MAX_LIGHTS 8
#extension GL_GOOGLE_include_directive : require
#define PI 3.14159265359
#include "brdfLighting.glsl"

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
    vec4 shadowParams;      // x=分辨率 y=级数
    vec4 cascadeSplits;
    vec4 shadowTexelWorld;
    vec4 cubeShadowRange[MAX_LIGHTS];
} lightData;

// CSM 阴影（与 legacy 一致）：set0 binding4 = 阴影 2D 数组（0..3 级）。
layout(binding = 4, set = 0) uniform sampler2DArray shadowSampler;

// 雾（与 legacy FogUBO 一致）：set0 binding6 = 天气雾 + 大气参数（64 B）。
layout(binding = 6, set = 0) uniform FogUBO {
    vec4 fogColor;
    vec4 fogParams;    // x=density y=heightFalloff z=baseHeight w=maxOpacity
    vec4 atmosphere;   // xyz=太阳方向 w=太阳强度
    vec4 atmosphere2;  // x=地面半径 y=大气顶 z=相机高度 w=空气透视开关
} fog;

// skybox IBL（与 legacy gn3d_pbr.frag GI=0 分支一致）：set0 binding5 = 烘焙天空 cubemap。
layout(binding = 5, set = 0) uniform samplerCube skyboxCubemap;

// split-sum IBL（GI>0 分支，与 legacy 一致）：binding7 GIUBO + binding8 预滤波 cubemap + binding9 BRDF LUT。
layout(binding = 7, set = 0) uniform GIUBO {
    vec4 indirect;   // x=漫反射倍率 y=镜面倍率 z=AO 强度 w=SSAO 开关
    vec4 aoParams;
    vec4 envParams;  // x=环境旋转 y=预滤波 mip 数
    vec4 sh[9];
    mat4 invViewProj;
} gi;
layout(binding = 8, set = 0) uniform samplerCube envPrefilteredCube;
layout(binding = 9, set = 0) uniform sampler2D brdfLutTex;

layout(binding = 0, set = 1) uniform MaterialUBO {
    vec4 albedo;    // rgb + alphaCutoff
    vec4 pbr;       // roughness, metallic, ao, reserved
    vec4 emissive;  // rgb + intensity
    vec4 reserved;
    vec4 custom[12];
} mat;

layout(binding = 1, set = 1) uniform sampler2D albedoTex;
layout(binding = 2, set = 1) uniform sampler2D normalTex;

layout(location = 0) out vec4 outColor;

// 朝上表面把反射方向抬到地平线以上，避开天空盒下半球暗区（与 legacy iblReflection 一致）。
vec3 iblReflection(vec3 V, vec3 N) {
    vec3 R = reflect(-V, N);
    if (N.y > 0.7 && R.y < 0.02) {
        R.y = 0.02;
        R = normalize(R);
    }
    return R;
}

// SH9 辐照度（与 legacy sceneLighting.glsl evalSH9 逐式一致）。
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

// ── CSM PCSS 软阴影（与 legacy gn3d_pbr.frag 逐式一致）──
#define PCSS_BLOCKER_SAMPLES 12
#define PCSS_PCF_SAMPLES 8
const float PCSS_SEARCH_TEXELS = 12.0;
const float PCSS_DEPTH_TO_TEXELS = 400.0;
const float PCSS_MIN_TEXELS = 1.0;
const float PCSS_MAX_TEXELS = 24.0;
const float SHADOW_NORMAL_OFFSET_TEXELS = 2.0;
const vec2 poissonDisk[16] = vec2[](
    vec2(-0.94201624, -0.39906216), vec2(0.94558609, -0.76890725),
    vec2(-0.094184101, -0.92938870), vec2(0.34495938, 0.29387760),
    vec2(-0.91588581, 0.45771432), vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543, 0.27676845), vec2(0.97484398, 0.75648379),
    vec2(0.44323325, -0.97511554), vec2(0.53742981, -0.47373420),
    vec2(-0.26496911, -0.41893023), vec2(0.79197514, 0.19090188),
    vec2(-0.24188840, 0.99706507), vec2(-0.81409955, 0.91437590),
    vec2(0.19984126, 0.78641367), vec2(0.14383161, -0.14100790));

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
float ShadowCalculation(vec4 fragPosLightSpace, float layer, vec3 N, vec3 L) {
    vec3 ndc = fragPosLightSpace.xyz / max(fragPosLightSpace.w, 0.0001);
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || ndc.z < 0.0 || ndc.z > 1.0)
        return 1.0;
    float bias = max(0.002 * (1.0 - dot(N, L)), 0.0005);
    float smSize = max(lightData.shadowParams.x, 1.0);
    float texel = 1.0 / smSize;
    float receiver = ndc.z - bias;
    float angle = fract(sin(dot(fragWorldPos.xy, vec2(12.9898, 78.233))) * 43758.5453) * 2.0 * PI;
    float cosA = cos(angle);
    float sinA = sin(angle);
    float blockerSum = 0.0;
    float blockerCount = 0.0;
    for (int i = 0; i < PCSS_BLOCKER_SAMPLES; i++) {
        vec2 diskOffset = vec2(poissonDisk[i].x * cosA - poissonDisk[i].y * sinA,
                               poissonDisk[i].x * sinA + poissonDisk[i].y * cosA);
        float occluder = textureLod(shadowSampler,
                                    vec3(uv + diskOffset * texel * PCSS_SEARCH_TEXELS, layer), 0.0).r;
        if (occluder < receiver) {
            blockerSum += occluder;
            blockerCount += 1.0;
        }
    }
    if (blockerCount < 0.5) return 1.0;
    float blocker = blockerSum / blockerCount;
    float filterSize = clamp((receiver - blocker) * PCSS_DEPTH_TO_TEXELS, PCSS_MIN_TEXELS,
                             PCSS_MAX_TEXELS);
    float shadow = 0.0;
    for (int i = 0; i < PCSS_PCF_SAMPLES; i++) {
        vec2 diskOffset = vec2(poissonDisk[i].x * cosA - poissonDisk[i].y * sinA,
                               poissonDisk[i].x * sinA + poissonDisk[i].y * cosA);
        shadow += shadowCompare(uv + diskOffset * texel * filterSize, layer, receiver);
    }
    return shadow / float(PCSS_PCF_SAMPLES);
}

// 天气雾量（与 legacy sceneLighting.glsl fogAmountAt 逐式一致；AP 空气透视留后续）。
float fogAmountAt(vec3 worldPosition) {
    float distanceToCamera = length(worldPosition - scene.cameraPos.xyz);
    float heightScale = exp(-fog.fogParams.y * max(worldPosition.y - fog.fogParams.z, 0.0));
    float amount = 1.0 - exp(-fog.fogParams.x * heightScale * distanceToCamera);
    return clamp(amount, 0.0, fog.fogParams.w);
}

vec3 CalcPBRLight(Light L, vec3 N, vec3 V, vec3 albedo, float roughness, float metallic, vec3 F0) {
    vec3 lightColor = L.color.rgb * L.color.a;
    vec3 Ldir;
    float attenuation = 1.0;
    if (L.position.w < 0.5) {
        Ldir = normalize(-L.direction.xyz);
    } else if (L.position.w < 1.5) {
        vec3 toLight = L.position.xyz - fragWorldPos;
        float dist = length(toLight);
        if (L.attenuation.w > 0.0 && dist > L.attenuation.w) return vec3(0.0);
        Ldir = toLight / max(dist, 0.0001);
        attenuation = 1.0 / (L.attenuation.x + L.attenuation.y * dist + L.attenuation.z * dist * dist);
    } else {
        vec3 toLight = L.position.xyz - fragWorldPos;
        float dist = length(toLight);
        if (L.attenuation.w > 0.0 && dist > L.attenuation.w) return vec3(0.0);
        Ldir = toLight / max(dist, 0.0001);
        float theta = dot(-Ldir, normalize(L.direction.xyz));
        float epsilon = L.coneAngles.x - L.coneAngles.y;
        float spot = clamp((theta - L.coneAngles.y) / max(epsilon, 0.0001), 0.0, 1.0);
        attenuation = spot / (L.attenuation.x + L.attenuation.y * dist + L.attenuation.z * dist * dist);
    }
    float NdotL = max(dot(N, Ldir), 0.0);
    if (NdotL <= 0.0) return vec3(0.0);
    // CSM 阴影（shadowType==1）：选级 + 法线偏移 + PCSS（与 legacy 一致；cube shadow 留后续）。
    float shadow = 1.0;
    float shadowType = L.direction.w;
    if (shadowType > 0.5 && shadowType < 1.5) {
        int cascade = selectCascade(fragWorldPos);
        if (cascade >= 0) {
            float texelWorld = lightData.shadowTexelWorld[cascade];
            vec3 shadowWorldPos = fragWorldPos + N * (texelWorld * SHADOW_NORMAL_OFFSET_TEXELS);
            vec4 fragPosLight = lightData.shadowLightVP[cascade] * vec4(shadowWorldPos, 1.0);
            shadow = ShadowCalculation(fragPosLight, float(cascade), N, Ldir);
        }
    }
    vec3 H = normalize(V + Ldir);
    vec3 radiance = lightColor * attenuation * shadow;
    float NDF = DistributionGGX(N, H, roughness);
    float G = GeometrySmith(N, V, Ldir, roughness);
    vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);
    vec3 numerator = NDF * G * F;
    float denominator = 4.0 * max(dot(N, V), 0.0) * max(dot(N, Ldir), 0.0) + 0.0001;
    vec3 specularBRDF = numerator / denominator;
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    return (kD * albedo / PI + specularBRDF) * radiance * NdotL;
}

void main() {
    vec4 albedoSample = texture(albedoTex, fragUV);
    vec3 texNormal = texture(normalTex, fragUV).rgb;
    float alphaCutoff = mat.albedo.a;
    float alpha = albedoSample.a;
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
    float ao = clamp(mat.pbr.z, 0.0, 1.0);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);

    vec3 Lo = vec3(0.0);
    int count = int(lightData.lightCount);
    for (int i = 0; i < count && i < MAX_LIGHTS; i++)
        Lo += CalcPBRLight(lightData.lights[i], N, V, albedo, roughness, metallic, F0);

    // ambient：GI>0 走 split-sum（SH9 + 预滤波 cubemap × BRDF LUT），否则 skybox IBL。
    // 与 legacy gn3d_pbr.frag 两分支逐式一致（v1 无阴影/雾）。
    float NdotV = max(dot(N, V), 0.0);
    vec3 F = FresnelSchlick(NdotV, F0);
    vec3 kD = (vec3(1.0) - F0) * (1.0 - metallic);
    vec3 ambient;
    if (gi.indirect.x + gi.indirect.y <= 0.0) {
        vec3 ambientColor = scene.ambientLight.rgb * lightData.ambientLight.rgb;
        vec3 skyDiffuse = texture(skyboxCubemap, N).rgb;
        vec3 R = iblReflection(V, N);
        vec3 skySpecular = texture(skyboxCubemap, R).rgb;
        vec3 diffuseIBL = kD * albedo * mix(ambientColor, skyDiffuse, 0.7) * ao;
        float specularOcclusion = 1.0 - roughness * 0.7;
        vec3 specularIBL = skySpecular * F * specularOcclusion * 0.5;
        ambient = diffuseIBL + specularIBL;
    } else {
        vec3 diffuseIBL = kD * albedo * evalSH9(N) * 0.31830988618 * gi.indirect.x * ao;
        vec3 R = iblReflection(V, N);
        float maxMip = max(gi.envParams.y - 1.0, 0.0);
        vec3 prefiltered = textureLod(envPrefilteredCube, R, roughness * maxMip).rgb;
        vec2 ab = texture(brdfLutTex, vec2(NdotV, roughness)).rg;
        vec3 specularIBL = prefiltered * (F0 * ab.x + ab.y) * gi.indirect.y;
        ambient = diffuseIBL + specularIBL;
    }

    vec3 color = ambient + Lo + mat.emissive.rgb * mat.emissive.a;
    // 天气雾（与 legacy 一致；AP 空气透视需 transmittanceLut，留后续）。
    float fogAmount = fogAmountAt(fragWorldPos);
    vec3 fogged = mix(fog.fogColor.rgb, color, 1.0 - fogAmount);
    outColor = vec4(fogged, mix(alpha, 1.0, fogAmount));
}