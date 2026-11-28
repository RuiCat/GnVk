#pragma once
#ifndef GN_SKY_ENVIRONMENT_H
#define GN_SKY_ENVIRONMENT_H
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — 天空环境快照（纯 CPU，可单测）                ║
// ╚══════════════════════════════════════════════════════════╝
//
// 职责：天文状态 + 天气状态 + 大气参数 → 渲染层消费的单一环境快照
// （夜空可见度、曝光 EV、太阳/月光照、环境光、雾色、降水色调）。
// 所有 pass 消费同一份快照，保证「天/雾/降水/环境光」同源（SKY_PIPELINE_PLAN §3）。
// 本层不碰 Vulkan；同输入结果逐位可重复。
#include <GN.h>
#include "GN_3Dmath.h"
#include "skyClock.h"
#include "weather.h"
#include "atmosphereParams.h"

namespace GN3d {

struct sSKY_ENV_INPUT {
    sCELESTIAL_STATE celestial;
    WeatherState weather;
    sATMOSPHERE_PARAMS atmosphere;      // 已经 mapWeatherToAtmosphere 映射
    const float *transmittanceLut = nullptr; // 可选 CPU 透射率 LUT（雾色用；空则解析回退）
    int lutWidth = 0;
    int lutHeight = 0;
    float cameraHeight = 2.0f;          // 相机离地高度（m）
    float skyRadianceScale = 1.8f;      // 与天空 shader atmosphereIntensity 同值（同线性域）
};

struct sSKY_ENVIRONMENT {
    float nightVis = 0.0f;         // 夜空可见度 0..1（太阳高度 -18°..-6° 过渡）
    float exposureEV = 0.0f;       // 曝光补偿（白天 0 → 天文夜 +7）
    float ambientScale = 1.0f;     // 环境光整体缩放（夜 ~0.02，下限 0.005）
    GNg::sVEC3 sunLightColor{1.0f, 1.0f, 1.0f};
    float sunLightIntensity = 0.0f;
    GNg::sVEC3 moonLightColor{0.62f, 0.72f, 1.0f};
    float moonLightIntensity = 0.0f;
    GNg::sVEC3 ambientColor{0.25f, 0.28f, 0.35f}; // 环境光颜色（线性域，含昼夜）
    GNg::sVEC3 fogColor{0.68f, 0.78f, 0.92f};     // 与天空地平线辐亮度同源
    GNg::sVEC3 precipTint{1.0f, 1.0f, 1.0f};      // 降水色调（夜暗、月光冷白）
    float aurora = 0.0f;           // 极光强度（天气透传）
};

// 派生环境快照。输入非法（非有限值）按钳制处理；LUT 为空时雾色走解析回退。
sSKY_ENVIRONMENT deriveSkyEnvironment(const sSKY_ENV_INPUT &input);

} // namespace GN3d
#endif // GN_SKY_ENVIRONMENT_H
