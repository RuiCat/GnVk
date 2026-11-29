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

// cube 阴影（点光/聚光，shadowType==2）：binding12 = cube 数组（每灯一层）。
layout(binding = 12, set = 0) uniform samplerCubeArray cubeShadowSampler;
// 空气透视 AP：binding10 = 透射率 LUT（binding11 skyView 预留，v1 前向不采样）。
layout(binding = 10, set = 0) uniform sampler2D transmittanceLut;
layout(binding = 11, set = 0) uniform sampler2D skyViewLut;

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

// ── cube 阴影（与 legacy sceneLighting.glsl cubeShadowFactor 逐式一致）──
float cubeDepthToNdc(float dist, float nearZ, float farZ) {
    float n = max(nearZ, 1e-4);
    float f = max(farZ, n + 1e-3);
    float d = max(dist, n);
    return clamp(f / (f - n) * (1.0 - n / d), 0.0, 1.0);
}
float cubeShadowFactor(vec3 worldPos, vec3 lightPos, vec3 N, float lightRadius,
                       float nearZ, float farZ, int layer) {
    if(!(farZ > nearZ) || nearZ <= 0.0) return 1.0;
    if(layer < 0) return 1.0;
    vec3 toFrag = worldPos - lightPos;
    float dist = length(toFrag);
    if(dist < 1e-4) return 1.0;
    vec3 biasedPos = worldPos + N * max(dist * 0.0025, 0.002);
    float refDist = length(biasedPos - lightPos);
    float refZ = cubeDepthToNdc(refDist, nearZ, farZ);
    vec3 baseDir = normalize(biasedPos - lightPos);
    vec3 up = abs(baseDir.y) < 0.95 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(up, baseDir));
    vec3 bitangent = cross(baseDir, tangent);
    float radius = max(lightRadius, 0.002);
    const float kMaxSearchAngle = 0.10;
    float searchAngle = clamp(radius / max(dist, 0.05), 0.0, kMaxSearchAngle);
    const int kBlockerSamples = 8;
    float blockerSum = 0.0;
    float blockerCount = 0.0;
    for(int i = 0; i < kBlockerSamples; ++i) {
        float angle = float(i) * 0.78539816339;
        float radial = (i == 0) ? 0.0 : 1.0;
        vec3 sampleDir = normalize(baseDir + (tangent * cos(angle) * radial +
                                             bitangent * sin(angle) * radial) * searchAngle);
        float occluder = textureLod(cubeShadowSampler, vec4(sampleDir, float(layer)), 0.0).r;
        if(occluder < refZ - 1e-4) {
            blockerSum += occluder;
            blockerCount += 1.0;
        }
    }
    if(blockerCount < 0.5) return 1.0;
    float blockerNdc = blockerSum / blockerCount;
    float k = (farZ - nearZ) / farZ;
    float denom = 1.0 - blockerNdc * k;
    float blockerDist = denom > 1e-4 ? nearZ / denom : farZ;
    float penumbraWorld = (refDist - blockerDist) * radius / max(blockerDist, 1e-4);
    float penumbraAngle = clamp(penumbraWorld / max(refDist, 1e-3), 0.0015, kMaxSearchAngle);
    const int kPcfSamples = 8;
    float lit = 0.0;
    for(int i = 0; i < kPcfSamples; ++i) {
        float angle = float(i) * 0.78539816339;
        float radial = (i == 0) ? 0.0 : 1.0;
        vec3 sampleDir = normalize(baseDir + (tangent * cos(angle) * radial +
                                             bitangent * sin(angle) * radial) * penumbraAngle);
        float occluder = textureLod(cubeShadowSampler, vec4(sampleDir, float(layer)), 0.0).r;
        lit += (refZ <= occluder + 1e-4) ? 1.0 : 0.0;
    }
    return lit / float(kPcfSamples);
}

// ── 空气透视 AP（与 legacy sceneLighting.glsl 逐式一致）──
const vec3 RAYLEIGH_SCATTERING = vec3(5.802e-6, 13.558e-6, 33.100e-6);
const float RAYLEIGH_SCALE_HEIGHT = 8000.0;
const float MIE_SCATTERING = 3.996e-6;
const float MIE_ABSORPTION = 4.400e-6;
const float MIE_EXTINCTION = MIE_SCATTERING + MIE_ABSORPTION;
const float MIE_SCALE_HEIGHT = 1200.0;
const float MIE_ANISOTROPY = 0.8;
const vec3 OZONE_ABSORPTION = vec3(0.650e-6, 1.881e-6, 0.085e-6);
const int AERIAL_STEPS = 8;
vec3 sampleSunTransmittance(vec3 p, vec3 planetCenter, float groundRadius,
                            float atmosphereRadius, vec3 sunDir) {
    vec3 up = normalize(p - planetCenter);
    float height = max(length(p - planetCenter) - groundRadius, 0.0);
    float mu = dot(up, sunDir);
    float height01 = clamp(height / max(atmosphereRadius - groundRadius, 1.0), 0.0, 1.0);
    return textureLod(transmittanceLut, vec2(mu * 0.5 + 0.5, height01), 0.0).rgb;
}
vec3 applyAerialPerspective(vec3 litColor, vec3 worldPos) {
    vec3 cameraPos = scene.cameraPos.xyz;
    vec3 delta = worldPos - cameraPos;
    float tMax = length(delta);
    if (tMax < 1e-4) return litColor;
    vec3 viewDir = delta / tMax;
    float groundRadius = max(fog.atmosphere2.x, 1.0);
    float atmosphereRadius = max(fog.atmosphere2.y, groundRadius + 1.0);
    float cameraHeight = max(fog.atmosphere2.z, 0.0);
    vec3 planetCenter = vec3(0.0, cameraPos.y - cameraHeight - groundRadius, 0.0);
    vec3 sunDir = normalize(fog.atmosphere.xyz);
    float sunIntensity = max(fog.atmosphere.w, 0.0);
    float muView = dot(viewDir, sunDir);
    float phaseR = rayleighPhase(muView);
    float phaseM = miePhase(muView, MIE_ANISOTROPY);
    float stepLen = tMax / float(AERIAL_STEPS);
    vec3 viewTransmittance = vec3(1.0);
    vec3 inscatter = vec3(0.0);
    for (int i = 0; i < AERIAL_STEPS; ++i) {
        vec3 p = cameraPos + viewDir * ((float(i) + 0.5) * stepLen);
        float height = max(length(p - planetCenter) - groundRadius, 0.0);
        float dR = exp(-height / RAYLEIGH_SCALE_HEIGHT);
        float dM = exp(-height / MIE_SCALE_HEIGHT);
        float dO = ozoneDensity(height);
        vec3 sunT = sampleSunTransmittance(p, planetCenter, groundRadius, atmosphereRadius, sunDir);
        vec3 scatter = RAYLEIGH_SCATTERING * (dR * phaseR) + vec3(MIE_SCATTERING * dM * phaseM);
        inscatter += viewTransmittance * scatter * sunT * stepLen;
        vec3 extinction = RAYLEIGH_SCATTERING * dR + vec3(MIE_EXTINCTION * dM)
                        + OZONE_ABSORPTION * dO;
        viewTransmittance *= exp(-extinction * stepLen);
    }
    viewTransmittance = clamp(viewTransmittance, 0.0, 1.0);
    vec3 aerialColor = litColor * viewTransmittance + inscatter * sunIntensity;
    float opacity = clamp(1.0 - min(viewTransmittance.r,
                            min(viewTransmittance.g, viewTransmittance.b)), 0.0, 1.0);
    float cap = clamp(fog.fogParams.w, 0.0, 1.0);
    float blend = (opacity > 1e-5) ? min(1.0, cap / opacity) : 1.0;
    return mix(litColor, aerialColor, blend);
}

vec3 CalcPBRLight(Light L, vec3 N, vec3 V, vec3 albedo, float roughness, float metallic, vec3 F0,
                  int lightSlot) {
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
    } else if (shadowType > 1.5 && shadowType < 2.5) {
        // cube 阴影（点光/聚光）：每灯自己的层与深度范围（与 legacy 一致）。
        float lightRadius = L.coneAngles.z;
        if (lightRadius <= 0.0) lightRadius = 0.1;
        vec4 cubeInfo = lightData.cubeShadowRange[lightSlot];
        shadow = cubeShadowFactor(fragWorldPos, L.position.xyz, N, lightRadius,
                                  cubeInfo.x, cubeInfo.y, int(cubeInfo.z));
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
    float alpha = albedoSample.a * mat.pbr.w; // pbr.w=opacity（BLEND 不透明度，默认 1）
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
        Lo += CalcPBRLight(lightData.lights[i], N, V, albedo, roughness, metallic, F0, i);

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
    // 空气透视 AP（atmosphere2.w 开关 + 太阳强度>0）+ 天气雾（与 legacy 输出一致）。
    vec3 baseColor = color;
    if (fog.atmosphere2.w > 0.5 && fog.atmosphere.w > 0.0)
        baseColor = applyAerialPerspective(color, fragWorldPos);
    float fogAmount = fogAmountAt(fragWorldPos);
    vec3 fogged = mix(fog.fogColor.rgb, baseColor, 1.0 - fogAmount);
    outColor = vec4(fogged, mix(alpha, 1.0, fogAmount));
}