#pragma once
#ifndef GN_SKY_CLOCK_H
#define GN_SKY_CLOCK_H
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — 天文时钟（纯 CPU，可单测）                    ║
// ╚══════════════════════════════════════════════════════════╝
//
// 职责：世界时间 + 测站经纬度 → 太阳/月亮世界方向、高度角、月相与本地恒星时。
// 公式取 Meeus《Astronomical Algorithms》低精度章（太阳 ~0.5°、月亮 ~1°），
// 渲染用途足够，不做天文导航级精度。本层不碰 Vulkan、不依赖时间源；
// 同输入结果逐位可重复。坐标约定：世界 y-up，x=东、z=北（见 AXIS_CONVENTIONS）。
#include <GN.h>
#include "GN_3Dmath.h"

namespace GN3d {

// 测站与时间输入。julianDay 为连续儒略日（UTC）；经纬度越界会被钳制。
struct sSKY_CLOCK_INPUT {
    double julianDay = 2451545.0; // J2000.0
    float latitudeDeg = 45.0f;    // 地理纬度（北正）
    float longitudeDeg = 0.0f;    // 地理经度（东正）
};

// 天体状态快照：方向均为单位向量、指向天体；高度角/恒星时/相位角为弧度。
struct sCELESTIAL_STATE {
    GNg::sVEC3 sunDir{0.0f, 1.0f, 0.0f};
    GNg::sVEC3 moonDir{0.0f, 1.0f, 0.0f};
    float sunAltitude = 0.0f;     // 太阳高度角（地平以上为正）
    float moonAltitude = 0.0f;
    float moonIlluminated = 0.0f; // 月面照亮比 0..1（(1-cos 距角)/2）
    float moonPhaseAngle = 0.0f;  // 日-月距角 0..π（0=新月 π=满月）
    float siderealAngle = 0.0f;   // 本地恒星时角（星空周日旋转用）
};

// UTC 日历 → 儒略日（Meeus ch.7；month 1..12，hour 0..23）。
double julianDayFromUtc(int year, int month, int day, int hour, int minute, double second);

// 计算天体状态。非法输入（非有限 JD / 越界经纬度）钳制后继续，不抛异常。
sCELESTIAL_STATE computeCelestialState(const sSKY_CLOCK_INPUT &input);

// 世界方向 → 赤道坐标系的采样矩阵（行主序 3×3）。
// 赤道系：X=春分点、Y=RA 6h、Z=北天极；星图 cubemap 在该系烘焙，
// 着色器用 eqDir = M * worldDir 采样即得正确周日旋转与纬度倾斜。
void celestialWorldToEq(const sCELESTIAL_STATE &state, float latitudeDeg,
                        float outRowMajor[9]);

} // namespace GN3d
#endif // GN_SKY_CLOCK_H
