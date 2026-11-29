// skyEnvironment.cpp — 环境快照派生：昼夜曲线、太阳透射率色、月光、雾色同源。
//
// 亮度口径（SKY_PIPELINE_PLAN §5）：夜视靠曝光 EV 不抬环境光；
// 月光强度取太阳的 1/1000（真实满月照度约太阳 1/400000，渲染域艺术压缩，桌面可调）。
#include "skyEnvironment.h"

#include <cmath>

namespace GN3d {

namespace {

const float kPi = 3.14159265358979f;
const float kDegToRad = kPi / 180.0f;

// 场景光照标定常量（与查看器/演示同一线性域；出处见 SKY_PIPELINE_PLAN §5/§7）。
// 口径：白天 EV0 下地面辐亮度 ~0.5（ACES 后 ~0.4）；夜 EV+7 放大 128×，
// 所有"夜可见"元素的线性值必须按 1/128 量级给，否则过曝（2026-11-29 首帧标定教训）。
const float kSunMaxIntensity = 12.0f;   // 正午方向光强度（场景标定）
const float kMoonMaxIntensity = 0.012f; // 满月方向光上限 = 太阳 1/1000（艺术压缩）
const float kNightExposureEV = 7.0f;    // 天文夜曝光补偿
const float kNightAmbientFloor = 0.005f;

float clamp01(float v) {
    if (!std::isfinite(v)) return 0.0f;
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

float smoothstep(float e0, float e1, float x) {
    const float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

GNg::sVEC3 mixVec(const GNg::sVEC3 &a, const GNg::sVEC3 &b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

GNg::sVEC3 scaleVec(const GNg::sVEC3 &v, float s) { return {v.x * s, v.y * s, v.z * s}; }

} // namespace

sSKY_ENVIRONMENT deriveSkyEnvironment(const sSKY_ENV_INPUT &input) {
    sSKY_ENVIRONMENT env;
    const sCELESTIAL_STATE &cel = input.celestial;
    const WeatherState &w = input.weather;
    const float sunAltDeg = cel.sunAltitude / kDegToRad;
    const float moonAltDeg = cel.moonAltitude / kDegToRad;
    const float overcast = clamp01(w.cloudCoverage * 0.7f +
                                   (w.rain > w.snow ? w.rain : w.snow) * 0.6f);

    // ── 夜空可见度：天文昏影终(-18°)→民用昏影(-6°) ──
    env.nightVis = 1.0f - smoothstep(-18.0f, -6.0f, sunAltDeg);
    const float dayFactor = smoothstep(-14.0f, -2.0f, sunAltDeg);

    // ── 曝光：白天 EV0 → 天文夜 +7；阴天略补 ──
    env.exposureEV = kNightExposureEV * (1.0f - dayFactor) + 0.7f * overcast;

    // ── 太阳光：颜色 = 大气透射率（日落自然红），强度按高度淡入 ──
    {
        const float origin[3] = {0.0f, input.atmosphere.groundRadius + input.cameraHeight, 0.0f};
        const float sunDir[3] = {cel.sunDir.x, cel.sunDir.y, cel.sunDir.z};
        float trans[3] = {1.0f, 1.0f, 1.0f};
        computeTransmittance(input.atmosphere, origin, sunDir, trans);
        env.sunLightColor = {trans[0], trans[1], trans[2]};
        // 阴天直射光全消光（overcast=1 ⇒ 0）：留 25% 直射会让雪面(albedo≈0.9)比灰天空还亮、
        // 观感"地面发亮"（2026-11-29 用户实测雪天）。全阴天只有漫射天光（环境光项）。
        env.sunLightIntensity = kSunMaxIntensity * clamp01(w.sunIntensity) *
                                smoothstep(-3.0f, 2.0f, sunAltDeg) * (1.0f - overcast);
    }

    // ── 月光：冷色、相位×高度×天气衰减 ──
    env.moonLightIntensity = kMoonMaxIntensity * clamp01(cel.moonIlluminated) *
                             smoothstep(-2.0f, 8.0f, moonAltDeg) * (1.0f - 0.8f * overcast);

    // ── 环境光：白天候曲线 → 夜 0.02（月夜按相位抬高），下限 0.005 ──
    const float dayAmbient = clamp01(1.0f - 0.35f * w.cloudCoverage -
                                     0.25f * (w.rain > w.snow ? w.rain : w.snow) -
                                     0.20f * w.fog);
    const float moonBoost = 0.03f * clamp01(cel.moonIlluminated) *
                            smoothstep(-2.0f, 8.0f, moonAltDeg);
    float ambient = dayAmbient * dayFactor + (0.02f + moonBoost) * (1.0f - dayFactor);
    if (ambient < kNightAmbientFloor) ambient = kNightAmbientFloor;
    env.ambientScale = ambient;
    const GNg::sVEC3 dayAmbColor = scaleVec({0.25f, 0.28f, 0.35f}, dayAmbient);
    const GNg::sVEC3 nightAmbColor = scaleVec({0.0004f, 0.0006f, 0.0012f},
                                              1.0f + 2.0f * clamp01(cel.moonIlluminated) *
                                                  smoothstep(-2.0f, 8.0f, moonAltDeg));
    env.ambientColor = mixVec(nightAmbColor, dayAmbColor, dayFactor);

    // ── 雾色：天空地平线辐亮度同源（LUT 可用时物理积分，否则解析回退）──
    {
        GNg::sVEC3 horizon{0.68f, 0.78f, 0.92f};
        const float azLen = std::sqrt(cel.sunDir.x * cel.sunDir.x + cel.sunDir.z * cel.sunDir.z);
        const float viewDir[3] = {azLen > 1e-4f ? cel.sunDir.x / azLen : 0.0f, 0.02f,
                                  azLen > 1e-4f ? cel.sunDir.z / azLen : 1.0f};
        const float sunDir[3] = {cel.sunDir.x, cel.sunDir.y, cel.sunDir.z};
        float rgb[3] = {0.0f, 0.0f, 0.0f};
        bool ok = false;
        if (input.transmittanceLut && input.lutWidth > 0 && input.lutHeight > 0) {
            ok = computeSkyRadiance(input.atmosphere, input.transmittanceLut, input.lutWidth,
                                    input.lutHeight, viewDir, sunDir, rgb);
        }
        if (ok) {
            horizon = {rgb[0], rgb[1], rgb[2]};
        } else {
            // 解析回退：白天偏蓝、黄昏偏暖、夜压暗（与 LUT 同量级的近似）。
            const float dusk = smoothstep(-8.0f, 2.0f, sunAltDeg) *
                               (1.0f - smoothstep(2.0f, 15.0f, sunAltDeg));
            horizon = mixVec({0.05f, 0.06f, 0.10f}, {0.68f, 0.78f, 0.92f}, dayFactor);
            horizon = mixVec(horizon, {0.85f, 0.45f, 0.25f}, dusk * 0.6f);
        }
        horizon = scaleVec(horizon, input.skyRadianceScale);
        // 浓雾向灰白靠拢（白天）/ 夜色（夜），与天气 fog 强度联动。
        const GNg::sVEC3 fogGray = mixVec({0.01f, 0.012f, 0.02f}, {0.5f, 0.52f, 0.55f}, dayFactor);
        env.fogColor = mixVec(horizon, fogGray, clamp01(w.fog) * 0.6f);
        env.fogColor = scaleVec(env.fogColor, 1.0f - 0.3f * overcast);
    }

    // ── 降水色调：白天白、夜暗、月光冷白 ──
    const GNg::sVEC3 nightTint = scaleVec({0.002f, 0.0024f, 0.004f},
                                          1.0f + 3.0f * clamp01(cel.moonIlluminated));
    env.precipTint = mixVec({1.0f, 1.0f, 1.0f}, nightTint, env.nightVis);

    env.aurora = clamp01(w.aurora);
    return env;
}

} // namespace GN3d
