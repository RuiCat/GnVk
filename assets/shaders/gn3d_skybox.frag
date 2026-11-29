#version 450
#extension GL_GOOGLE_include_directive : require
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — 天空盒片段着色器                              ║
// ║  大气 sky-view LUT / 解析式天空 + 太阳（云由 L5 体积云接管） ║
// ╚══════════════════════════════════════════════════════════╝
//
// 与 C++ 的 GNg::VkSkyParams 逐字段对应（UBO 共 144 B，前 64 B 是顶点阶段用的 viewProj）。
// L4：atmosphereParams.x >= 0.5 时基色改为采样 sky-view LUT（契约 §5），否则保持旧解析渐变。

#define PI 3.14159265359

layout(location = 0) in vec3 fragWorldDir;
layout(location = 0) out vec4 outColor;

layout(binding = 0, set = 0) uniform SkyboxUBO {
    mat4 viewProj;          // 64 B（片元阶段不用，仅为对齐 C++ 结构）
    vec4 sunDirection;      // xyz = 指向太阳的单位方向, w = 太阳强度
    vec4 horizonColor;      // rgb = 地平线颜色, w = 云覆盖度 0..1
    vec4 zenithColor;       // rgb = 天顶颜色, w = 云锐度 0..1
    vec4 timeParams;        // x = 时间(秒), y/z = 风(x,z), w = 曝光（旧路径用）
    vec4 atmosphereParams;  // x=atmosphereMix(0=旧解析/1=LUT), y=辐亮度倍率, z/w=保留
} skybox;

// L4 大气 LUT（契约 §4：天空盒 set0 binding 2/3）。
// 透射率 LUT 在 skybox v1 不采样（保留给后续太阳透射率/环境一致性），sky-view 是天空基色来源。
layout(binding = 2, set = 0) uniform sampler2D transmittanceLut;
layout(binding = 3, set = 0) uniform sampler2D skyViewLut;

// P2–P4：夜空层（星空/银河/月亮/极光；binding 4/5 在其内声明）。
#include "skyNight.glsl"

// 契约 §5：世界方向 → sky-view LUT uv（与 CPU skyViewUv / computeSkyViewLut 同一参数化）。
// u = wrap(az - azSun, -PI, PI)/(2PI) + 0.5，v = 1 - clamp(dir.y, 0, 1)（LUT 只覆盖上半球）。
vec2 skyViewUv(vec3 dir, vec3 sunDir) {
    float azSun = atan(sunDir.x, sunDir.z);
    float az = atan(dir.x, dir.z);
    float delta = az - azSun;
    delta -= 2.0 * PI * floor(delta / (2.0 * PI) + 0.5); // 环绕到 [-PI, PI)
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

    // ── 天空基色：sky-view LUT（大气）或 地平线 → 天顶（旧解析）──
    vec3 sky;
    if (useAtmosphere) {
        vec3 lut = textureLod(skyViewLut, skyViewUv(dir, sunDir), 0.0).rgb
                 * max(skybox.atmosphereParams.y, 0.0);
        // 防黑兜底：LUT 未就绪/暮光近零时回落解析渐变。必须**平滑混合**且随太阳强度收零：
        // 硬切换会在暮光 LUT 穿过 1e-4 的方向上产生整片解析色"楔形片"扫过天空
        // （2026-11-29 用户实测"白色云层飞过去"的真根因，不是云）。
        float lutMax = max(max(lut.r, lut.g), lut.b);
        float up = clamp(dir.y, 0.0, 1.0);
        vec3 fallback = mix(skybox.horizonColor.rgb, skybox.zenithColor.rgb, pow(up, 0.55))
                      * clamp(sunIntensity, 0.0, 1.0);
        lut = mix(fallback, lut, smoothstep(1.0e-5, 1.0e-3, lutMax));
        // 地平线以下不得纯黑：LUT 只覆盖上半球，回落 horizonColor（契约 §5）。
        sky = dir.y < 0.0 ? skybox.horizonColor.rgb : lut;
    } else {
        float upAmount = clamp(dir.y, 0.0, 1.0);
        float t = pow(upAmount, 0.55);
        sky = mix(skybox.horizonColor.rgb, skybox.zenithColor.rgb, t);
    }

    // ── 阴天：天空整体压灰 + 太阳隐没 ────────────────
    // S-27：不要再用 sunIntensity 当阴天代理——夜间 sunIntensity≈0 会被误判为全阴天，
    // 天空被压成灰色。天气系统已经把云覆盖度写进 horizonColor.w（VkSkyParams.cloudCoverage），
    // 用它作为“阴天程度”；太阳圆盘仍单独按 sunIntensity² 衰减。
    float cloudCoverage = clamp(skybox.horizonColor.w, 0.0, 1.0);
    float overcast = clamp(cloudCoverage * 1.2, 0.0, 1.0);
    {
        float upAmount = clamp(dir.y, 0.0, 1.0);
        vec3 flatSky = mix(skybox.horizonColor.rgb, skybox.zenithColor.rgb, pow(upAmount, 0.55));
        sky = mix(sky, flatSky * 1.15, 0.85 * overcast);
    }

    // ── 夜空层（P2–P4）：星空/银河/月亮/极光 × 大气透射率；nightVis=0 时零贡献 ──
    sky += nightSkyLayer(dir, transmittanceLut);

    // ── 太阳：圆盘 + 光晕（解析式保留，v1 不乘太阳透射率）──
    float sunDot = max(dot(dir, sunDir), 0.0);
    float sunDisc = smoothstep(0.9994, 0.99985, sunDot);
    float sunGlow = pow(sunDot, 32.0) * 0.25 + pow(sunDot, 256.0) * 0.8;
    vec3 sunColor = vec3(1.0, 0.88, 0.70);
    // 平方衰减：sunIntensity 0.3 时圆盘只剩 9%，被云盖遮住后不会"透出一个白点"。
    sky += sunColor * (sunDisc * 2.2 + sunGlow) * sunIntensity * sunIntensity;

    // ── 云已由 L5 体积云（gn3d_cloud_vol）接管：本 shader 不再绘制 FBM 云 ──

    // ── 地平线雾霭 / 地平线以下压暗 ────────────────
    // edge0 < edge1：反向 smoothstep 在 GLSL 规范里结果未定义。
    float haze = (1.0 - smoothstep(-0.02, 0.18, dir.y)) * 0.55;
    sky = mix(sky, skybox.horizonColor.rgb, haze);
    // 地平线以下回落色必须随昼夜变暗：环境烘焙 capture 全球，白天尺度灰下半球
    // 会在夜间把 SH9/预滤波 IBL 抬亮（2026-11-29 夜地面过曝根因）。nightVis=0 时逐位不变。
    float dayAmt = 1.0 - clamp(night.aNight.x, 0.0, 1.0);
    vec3 belowBase = mix(vec3(0.0004, 0.0005, 0.0009), vec3(0.25, 0.26, 0.28), dayAmt);
    vec3 below = mix(belowBase, skybox.horizonColor.rgb, smoothstep(-0.5, 0.0, dir.y));
    sky = mix(below, sky, smoothstep(-0.02, 0.02, dir.y));

    // ── 曝光 ───────────────────────────────────────
    // 契约 §0：LUT 大气路径输出线性 HDR 辐亮度，曝光由 composite 统一施加，这里不乘；
    // 契约 §5：旧解析路径逐行不动（保留原曝光烘焙）。
    if (!useAtmosphere) sky *= skybox.timeParams.w;
    outColor = vec4(sky, 1.0);
}
