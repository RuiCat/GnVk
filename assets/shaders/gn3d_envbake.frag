#version 450
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — 环境烘焙专用天空片段（IBL capture）            ║
// ║  与 gn3d_skybox.frag 同基色/同下半球契约，但夜空层用解析   ║
// ║  近似（月盘+夜天光），不做星图采样/极光 raymarch：         ║
// ║  ① 128²×6 的 IBL 不需要逐像素星点；② 单采样变体在软渲染    ║
// ║  下对重 raymarch 的 JIT 不稳定（2026-11-29 段错误根因）。  ║
// ╚══════════════════════════════════════════════════════════╝
#define PI 3.14159265359

layout(location = 0) in vec3 fragWorldDir;
layout(location = 0) out vec4 outColor;

layout(binding = 0, set = 0) uniform SkyboxUBO {
    mat4 viewProj;
    vec4 sunDirection;
    vec4 horizonColor;
    vec4 zenithColor;
    vec4 timeParams;
    vec4 atmosphereParams;
} skybox;

layout(binding = 2, set = 0) uniform sampler2D transmittanceLut;
layout(binding = 3, set = 0) uniform sampler2D skyViewLut;

// 与 skyNight.glsl / sNIGHT_SKY_PARAMS 同布局（160 B），仅取夜视/月亮字段。
layout(binding = 5, set = 0) uniform NightSkyUBO {
    vec4 aWorldToEq0;
    vec4 aWorldToEq1;
    vec4 aWorldToEq2;
    vec4 aNight;
    vec4 aMoon;
    vec4 aMoon2;
    vec4 aAurora;
    vec4 aSun;
    vec4 aCamera;
    vec4 aFlags;
} night;

vec2 skyViewUv(vec3 dir, vec3 sunDir) {
    float azSun = atan(sunDir.x, sunDir.z);
    float az = atan(dir.x, dir.z);
    float delta = az - azSun;
    delta -= 2.0 * PI * floor(delta / (2.0 * PI) + 0.5);
    float u = delta / (2.0 * PI) + 0.5;
    float v = 1.0 - clamp(dir.y, 0.0, 1.0);
    return vec2(u, v);
}

void main() {
    vec3 dir = normalize(fragWorldDir);
    vec3 sunDir = normalize(skybox.sunDirection.xyz);
    float sunIntensity = skybox.sunDirection.w;
    float atmosphereMix = clamp(skybox.atmosphereParams.x, 0.0, 1.0);
    bool useAtmosphere = atmosphereMix >= 0.5;

    vec3 sky;
    if (useAtmosphere) {
        vec3 lut = textureLod(skyViewLut, skyViewUv(dir, sunDir), 0.0).rgb
                 * max(skybox.atmosphereParams.y, 0.0);
        // 与主天空同契约：平滑混合兜底 + 随太阳强度收零（避免暮光解析色块进 IBL）。
        float lutMax = max(max(lut.r, lut.g), lut.b);
        float up = clamp(dir.y, 0.0, 1.0);
        vec3 fallback = mix(skybox.horizonColor.rgb, skybox.zenithColor.rgb, pow(up, 0.55))
                      * clamp(skybox.sunDirection.w, 0.0, 1.0);
        lut = mix(fallback, lut, smoothstep(1.0e-5, 1.0e-3, lutMax));
        sky = dir.y < 0.0 ? skybox.horizonColor.rgb : lut;
    } else {
        float upAmount = clamp(dir.y, 0.0, 1.0);
        sky = mix(skybox.horizonColor.rgb, skybox.zenithColor.rgb, pow(upAmount, 0.55));
    }

    float cloudCoverage = clamp(skybox.horizonColor.w, 0.0, 1.0);
    float overcast = clamp(cloudCoverage * 1.2, 0.0, 1.0);
    {
        float upAmount = clamp(dir.y, 0.0, 1.0);
        vec3 flatSky = mix(skybox.horizonColor.rgb, skybox.zenithColor.rgb, pow(upAmount, 0.55));
        sky = mix(sky, flatSky * 1.15, 0.85 * overcast);
    }

    // ── 夜空解析近似：月盘 + 月晕 + 微弱夜天光（IBL 尺度，与主 pass 同量级）──
    // 与主 pass nightSkyLayer 对齐：enable 开关 + 阴天衰减 + 大气消光 + 月相缩放。
    float nightVis = clamp(night.aNight.x, 0.0, 1.0);
    if (night.aFlags.y > 0.5 && nightVis > 0.001) {
        nightVis *= (1.0 - night.aFlags.x * 0.95); // 阴天衰减（与 nightSkyLayer 同式）
        if (nightVis > 0.001) {
            // 大气消光（透射率 LUT：u=mu*0.5+0.5, v=高度归一化；与 nightSkyLayer 同参数化）
            vec3 T = textureLod(transmittanceLut, vec2(dir.y * 0.5 + 0.5, night.aCamera.w), 0.0).rgb;
            float moonAtten = (1.0 - night.aFlags.x * 0.85); // 月亮的阴天衰减（薄云可透，浓云遮）
            vec3 moonDir = normalize(night.aMoon.xyz);
            float md = max(dot(dir, moonDir), 0.0);
            float angR = max(night.aMoon2.z, 0.004);
            float disc = smoothstep(cos(angR * 1.15), cos(angR * 0.85), md);
            float glow = (pow(md, 64.0) * 0.06 + pow(md, 8.0) * 0.012) * night.aMoon2.x; // 月相照亮比
            vec3 moonCol = vec3(0.9, 0.92, 1.0) * night.aMoon.w;
            sky += (moonCol * disc + moonCol * glow) * nightVis * moonAtten * T;
            sky += vec3(0.0002, 0.0003, 0.0008) * nightVis * clamp(dir.y, 0.0, 1.0);
        }
    }

    float sunDot = max(dot(dir, sunDir), 0.0);
    float sunDisc = smoothstep(0.9994, 0.99985, sunDot);
    float sunGlow = pow(sunDot, 32.0) * 0.25 + pow(sunDot, 256.0) * 0.8;
    vec3 sunColor = vec3(1.0, 0.88, 0.70);
    sky += sunColor * (sunDisc * 2.2 + sunGlow) * sunIntensity * sunIntensity;

    float haze = (1.0 - smoothstep(-0.02, 0.18, dir.y)) * 0.55;
    sky = mix(sky, skybox.horizonColor.rgb, haze);
    float dayAmt = 1.0 - nightVis;
    vec3 belowBase = mix(vec3(0.0004, 0.0005, 0.0009), vec3(0.25, 0.26, 0.28), dayAmt);
    vec3 below = mix(belowBase, skybox.horizonColor.rgb, smoothstep(-0.5, 0.0, dir.y));
    sky = mix(below, sky, smoothstep(-0.02, 0.02, dir.y));

    if (!useAtmosphere) sky *= skybox.timeParams.w;
    outColor = vec4(sky, 1.0);
}