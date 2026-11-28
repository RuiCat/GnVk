// starCatalog.cpp — 亮星星表访问 + 星图 cubemap 烘焙（能量归一化高斯 splat）。
//
// 数据来源：Yale BSC5（公开域），由 tools/genStarCatalog.py 生成 starCatalogData.inc；
// 星等→辐亮度用 Pogson 公式（织女星量级=1）；B-V→颜色为分段线性近似（非精确黑体）。
#include "starCatalog.h"

#include <cmath>

namespace GN3d {

namespace {

#include "starCatalogData.inc"

// B-V 端点表（热→冷）：近似主序星色，端点取自典型 O/B/A/F/G/K/M 星观感。
const float kBvTable[][4] = {
    {-0.40f, 0.60f, 0.70f, 1.00f}, // O/B：蓝
    {0.00f, 0.78f, 0.84f, 1.00f},  // A：蓝白（织女星）
    {0.30f, 0.92f, 0.94f, 1.00f},  // F：白
    {0.60f, 1.00f, 0.98f, 0.92f},  // G：黄白（太阳）
    {1.00f, 1.00f, 0.88f, 0.72f},  // K：橙
    {1.60f, 1.00f, 0.70f, 0.48f},  // M：红
};
const int kBvTableCount = 6;

const float kSplatSigma = 1.1f; // 星点高斯半径（px）：≥1 防走样，<2 防糊成团

// 赤道系方向 → cubemap 面号与像素坐标（标准 +X,-X,+Y,-Y,+Z,-Z 布局）。
bool dirToFacePixel(const GNg::sVEC3 &d, int size, int &face, float &px, float &py) {
    const float ax = std::fabs(d.x), ay = std::fabs(d.y), az = std::fabs(d.z);
    float s = 0.0f, t = 0.0f;
    if (ax >= ay && ax >= az) {
        if (d.x > 0.0f) { face = 0; s = -d.z / ax; t = -d.y / ax; }
        else { face = 1; s = d.z / ax; t = -d.y / ax; }
    } else if (ay >= ax && ay >= az) {
        if (d.y > 0.0f) { face = 2; s = d.x / ay; t = d.z / ay; }
        else { face = 3; s = d.x / ay; t = -d.z / ay; }
    } else {
        if (d.z > 0.0f) { face = 4; s = d.x / az; t = -d.y / az; }
        else { face = 5; s = -d.x / az; t = -d.y / az; }
    }
    px = (s * 0.5f + 0.5f) * size - 0.5f;
    py = (t * 0.5f + 0.5f) * size - 0.5f;
    return true;
}

} // namespace

uint32_t starCatalogCount() {
    return static_cast<uint32_t>(sizeof(kStarCatalog) / sizeof(kStarCatalog[0]));
}

const sSTAR *starCatalogData() { return kStarCatalog; }

float starFlux(float mag) { return std::pow(10.0f, -0.4f * mag); }

GNg::sVEC3 starColorFromBv(float bv) {
    if (!std::isfinite(bv)) bv = 0.0f;
    if (bv <= kBvTable[0][0]) return {kBvTable[0][1], kBvTable[0][2], kBvTable[0][3]};
    for (int i = 1; i < kBvTableCount; ++i) {
        if (bv <= kBvTable[i][0]) {
            const float f = (bv - kBvTable[i - 1][0]) / (kBvTable[i][0] - kBvTable[i - 1][0]);
            return {kBvTable[i - 1][1] + (kBvTable[i][1] - kBvTable[i - 1][1]) * f,
                    kBvTable[i - 1][2] + (kBvTable[i][2] - kBvTable[i - 1][2]) * f,
                    kBvTable[i - 1][3] + (kBvTable[i][3] - kBvTable[i - 1][3]) * f};
        }
    }
    const int last = kBvTableCount - 1;
    return {kBvTable[last][1], kBvTable[last][2], kBvTable[last][3]};
}

GNg::sVEC3 starEquatorialDir(const sSTAR &star) {
    const float cd = std::cos(star.dec);
    return {cd * std::cos(star.ra), cd * std::sin(star.ra), std::sin(star.dec)};
}

bool bakeStarCubemap(int size, std::vector<float> &rgba) {
    rgba.clear();
    if (size < 64 || size > 2048 || (size & (size - 1)) != 0) return false;
    rgba.assign(static_cast<size_t>(size) * size * 6 * 4, 0.0f);

    const int radius = 3; // ceil(3σ)
    const float invTwoSigmaSq = 1.0f / (2.0f * kSplatSigma * kSplatSigma);
    const uint32_t count = starCatalogCount();
    const sSTAR *stars = starCatalogData();
    for (uint32_t i = 0; i < count; ++i) {
        const GNg::sVEC3 dir = starEquatorialDir(stars[i]);
        int face = 0; float px = 0.0f, py = 0.0f;
        dirToFacePixel(dir, size, face, px, py);
        const GNg::sVEC3 color = starColorFromBv(stars[i].bv);
        const float flux = starFlux(stars[i].mag);
        const int cx = static_cast<int>(std::floor(px + 0.5f));
        const int cy = static_cast<int>(std::floor(py + 0.5f));
        // 先算离散高斯权重和，再归一化 ⇒ 每颗星的总能量 = flux（与采样分辨率无关）。
        float weights[7 * 7];
        float weightSum = 0.0f;
        int wn = 0;
        for (int dy = -radius; dy <= radius; ++dy) {
            for (int dx = -radius; dx <= radius; ++dx) {
                const float ddx = cx + dx - px, ddy = cy + dy - py;
                const float w = std::exp(-(ddx * ddx + ddy * ddy) * invTwoSigmaSq);
                weights[wn++] = w;
                weightSum += w;
            }
        }
        if (!(weightSum > 0.0f)) continue;
        wn = 0;
        for (int dy = -radius; dy <= radius; ++dy) {
            const int y = cy + dy;
            if (y < 0 || y >= size) { wn += 2 * radius + 1; continue; }
            for (int dx = -radius; dx <= radius; ++dx, ++wn) {
                const int x = cx + dx;
                if (x < 0 || x >= size) continue;
                const float e = flux * weights[wn] / weightSum;
                float *texel = &rgba[(static_cast<size_t>(face) * size * size +
                                      static_cast<size_t>(y) * size + x) * 4];
                texel[0] += color.x * e;
                texel[1] += color.y * e;
                texel[2] += color.z * e;
                texel[3] = 1.0f;
            }
        }
    }
    return true;
}

} // namespace GN3d
