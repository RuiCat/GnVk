#pragma once
#ifndef GN_STAR_CATALOG_H
#define GN_STAR_CATALOG_H
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — 亮星星表 + 星图 cubemap 烘焙（纯 CPU）        ║
// ╚══════════════════════════════════════════════════════════╝
//
// 职责：内嵌 Yale BSC5 亮星子集（V ≤ 5.0，1621 颗，公开域，见 starCatalogData.inc），
// 提供星等→辐亮度、B-V→颜色换算，并把星点烘焙到赤道系 cubemap（RGBA32F）。
// 赤道系约定：X=春分点、Y=RA 6h、Z=北天极；与 skyClock 的采样矩阵配套。
// 本层不碰 Vulkan；同输入结果逐位可重复。
#include <GN.h>
#include "GN_3Dmath.h"

#include <cstdint>
#include <vector>

namespace GN3d {

// 一颗恒星：ra/dec 为 J2000 弧度，mag 视星等，bv 为 B-V 色指数。
struct sSTAR {
    float ra;
    float dec;
    float mag;
    float bv;
};

uint32_t starCatalogCount();
const sSTAR *starCatalogData();

// 星等 → 相对辐亮度（织女星量级为 1；10^(-0.4·mag)，Pogson 公式）。
float starFlux(float mag);

// B-V → 线性 RGB 近似（热星偏蓝、冷星偏红；分段线性，端点见实现注释）。
GNg::sVEC3 starColorFromBv(float bv);

// 恒星赤道系单位方向（X=春分点 Y=RA6h Z=北天极）。
GNg::sVEC3 starEquatorialDir(const sSTAR &star);

// 烘焙星图 cubemap：rgba 输出 size²×6×4 个 float（面序 +X,-X,+Y,-Y,+Z,-Z，
// 与 Vulkan cubemap 层序一致；星点为能量归一化高斯 splat，σ=1.1 px）。
// size 非法（<64 / >2048 / 非 2 的幂）返回 false 并清空。
bool bakeStarCubemap(int size, std::vector<float> &rgba);

} // namespace GN3d
#endif // GN_STAR_CATALOG_H
