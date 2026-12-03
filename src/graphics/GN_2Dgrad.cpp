// GN_2Dgrad.cpp — 2D 渐变/填充扩展（2D_LIBRARY_PLAN P3，L2 后端无关细分层）。
// 径向渐变 = 环带细分 + 逐顶点色（ImageDraw4PColor）；多色标线性 = 条带细分复用四角渐变；
// 图案平铺 = UV 放大 + REPEAT wrap。零着色器改动、零 GN_Vk 直引。
#include "GN_2Ddraw.h"
#include "GN_2Dmath.h"

#include <cmath>

namespace GNg {

namespace {

inline unsigned int lerpColor(unsigned int a, unsigned int b, float t) {
    auto ch = [&](int sh) -> unsigned int {
        float ca = (float)((a >> sh) & 0xff), cb = (float)((b >> sh) & 0xff);
        return (unsigned int)(ca + (cb - ca) * t + 0.5f) & 0xffu;
    };
    return (ch(24) << 24) | (ch(16) << 16) | (ch(8) << 8) | ch(0);
}
inline sVEC2 polar(float cx, float cy, float r, float deg) {
    float rad = deg * 3.14159265f / 180.0f;
    return sVEC2(cx + r * cosf(rad), cy + r * sinf(rad));
}
inline int autoSegs(float radius) {
    int n = (int)(fabsf(radius) * 1.6f) + 8;
    if (n < 8) n = 8;
    if (n > 128) n = 128;
    return n;
}
// 环带 quad：inner a0 → outer a0 → outer a1 → inner a1，内缘色 ci 外缘色 co
inline void bandQuad(float cx, float cy, float r0, float r1, float a0, float a1,
                     unsigned int ci, unsigned int co, unsigned short blend) {
    sVEC2 p0 = polar(cx, cy, r0, a0), p1 = polar(cx, cy, r1, a0);
    sVEC2 p2 = polar(cx, cy, r1, a1), p3 = polar(cx, cy, r0, a1);
    float vt[8] = {p0.x, p0.y, p1.x, p1.y, p2.x, p2.y, p3.x, p3.y};
    ImageDraw4PColor(0, vt, ci, co, co, ci, blend, 0, 0, 1, 1);
}

} // namespace

void Draw2DRadialGradient(float cx, float cy, float innerR, float outerR,
                          unsigned int innerColor, unsigned int outerColor,
                          unsigned short blend, int segments, int rings) {
    if (outerR <= 0.0f || outerR <= innerR) return;
    if (innerR < 0.0f) innerR = 0.0f;
    if (rings < 1) rings = 1;
    if (rings > 64) rings = 64;
    int n = segments > 0 ? segments : autoSegs(outerR);
    // 内盘纯色
    if (innerR > 0.0f) Draw2DCircle(cx, cy, innerR, innerColor, blend, n);
    for (int k = 0; k < rings; ++k) {
        float t0 = (float)k / rings, t1 = (float)(k + 1) / rings;
        float r0 = innerR + (outerR - innerR) * t0;
        float r1 = innerR + (outerR - innerR) * t1;
        unsigned int c0 = lerpColor(innerColor, outerColor, t0);
        unsigned int c1 = lerpColor(innerColor, outerColor, t1);
        for (int i = 0; i < n; ++i) {
            float a0 = 360.0f * i / n, a1 = 360.0f * (i + 1) / n;
            if (r0 <= 0.001f) {
                // 中心扇形：退化 quad（中心点重复），中心色 c0
                sVEC2 p1 = polar(cx, cy, r1, a0), p2 = polar(cx, cy, r1, a1);
                float vt[8] = {cx, cy, p1.x, p1.y, p2.x, p2.y, p2.x, p2.y};
                ImageDraw4PColor(0, vt, c0, c1, c1, c1, blend, 0, 0, 1, 1);
            } else {
                bandQuad(cx, cy, r0, r1, a0, a1, c0, c1, blend);
            }
        }
    }
}

void Draw2DLinearGradient(float x, float y, float w, float h, const sGRAD_STOP *stops,
                          int count, bool vertical, unsigned short blend) {
    if (!stops || count < 2 || w <= 0.0f || h <= 0.0f) return;
    // 色标必须单调（pos 允许越界，钳制到 [0,1]；非单调如实拒绝，不静默画错）
    for (int i = 1; i < count; ++i)
        if (stops[i].pos < stops[i - 1].pos) return;
    float p0 = stops[0].pos < 0 ? 0 : (stops[0].pos > 1 ? 1 : stops[0].pos);
    float pN = stops[count - 1].pos < 0 ? 0 : (stops[count - 1].pos > 1 ? 1 : stops[count - 1].pos);
    // 首尾之外的纯色区
    if (p0 > 0.0f) {
        if (!vertical) ImageDraw(0, (int)x, (int)y, (int)(w * p0), (int)h, stops[0].color, 0, blend);
        else ImageDraw(0, (int)x, (int)y, (int)w, (int)(h * p0), stops[0].color, 0, blend);
    }
    if (pN < 1.0f) {
        if (!vertical) ImageDraw(0, (int)(x + w * pN), (int)y, (int)(w * (1 - pN)) + 1, (int)h, stops[count - 1].color, 0, blend);
        else ImageDraw(0, (int)x, (int)(y + h * pN), (int)w, (int)(h * (1 - pN)) + 1, stops[count - 1].color, 0, blend);
    }
    for (int i = 1; i < count; ++i) {
        float pa = stops[i - 1].pos < 0 ? 0 : (stops[i - 1].pos > 1 ? 1 : stops[i - 1].pos);
        float pb = stops[i].pos < 0 ? 0 : (stops[i].pos > 1 ? 1 : stops[i].pos);
        if (pb <= pa) continue;
        unsigned int ca = stops[i - 1].color, cb = stops[i].color;
        if (!vertical) {
            float xa = x + w * pa, xb = x + w * pb;
            // 四角：TL=ca TR=cb BR=cb BL=ca（水平条带）
            ImageDraw4P(0, (int)xa, (int)y, (int)(xb - xa) + 1, (int)h, ca, cb, cb, ca, blend);
        } else {
            float ya = y + h * pa, yb = y + h * pb;
            // 四角：TL=ca TR=ca BR=cb BL=cb（垂直条带）
            ImageDraw4P(0, (int)x, (int)ya, (int)w, (int)(yb - ya) + 1, ca, ca, cb, cb, blend);
        }
    }
}

void Draw2DTile(sIMAGE *img, int x, int y, int w, int h, float uTiles, float vTiles,
                unsigned short blend) {
    if (!img || uTiles <= 0.0f || vTiles <= 0.0f) return;
    // 显式 UV [0,uTiles]×[0,vTiles]；REPEAT wrap 时即平铺（CLAMP 时边缘拉伸，见头注释）
    ImageDraw(img, x, y, w, h, 0xffffffffu, 0, blend, 0.0f, 0.0f, uTiles, vTiles);
}

} // namespace GNg
