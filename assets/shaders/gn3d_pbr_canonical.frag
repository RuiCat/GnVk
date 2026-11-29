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
} lightData;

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
    vec3 H = normalize(V + Ldir);
    vec3 radiance = lightColor * attenuation;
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
    outColor = vec4(color, alpha);
}