// GN_CanvasStyle.cpp — 画布渐变/图案样式（canvas-c0-c7 C3，L2）。
//
// sCANVAS_STYLE 值对象（K1/15-interface-draft）的消费链，零新增后端路径：
//   纯色       → 既有 quad 顶点色（矩形走 ImageDraw xf，任意四边形走 ImageDraw4PColor）
//   线性多色标 → 水平/垂直且矩阵轴对齐：库 Draw2DLinearGradient（GN_2Ddraw.h:113）；
//                任意方向/含旋转：画布侧色标条带（矩形按色标半平面裁剪，四顶点色精确）→ 既有批
//   径向多色标 → 画布侧环带细分 ImageDraw4PColor（GN_2Ddraw.h:108/109；库 Draw2DRadialGradient
//                仅 inner/outer 双色不够，C20/G-C）：环界对齐色标 pos，innerR 内纯色盘，中心退化扇形
//   图案平铺   → 图像 + 周期：轴对齐且 alpha=1 走库 Draw2DTile（:116，需 wrap=REPEAT）；
//                含变换/半透明走 ImageDraw xf 同 UV 手法（零新增后端路径）
//   样式路径填充（CanvasFillStyle）→ 画布侧扫描带（1px 带 × 跨度四顶点色/UV）→ 既有批
// 边界（C20 退化语义，如实登记不静默）：非单调色标 / 色标<2 / 缺图案图像 / type 越界 /
// 非有限参数 / 径向 innerR<0 或 outerR<=innerR = CanvasSet*Style 拒绝（GN_LogErr + 守卫计数 +
// 保持原样式）；零宽高矩形 / 空路径 = no-op；图案平铺要求图像 wrap=REPEAT（CLAMP 时边缘拉伸，
// 与库 P3 同口径，不静默改采样器）；负缩放等镜像矩阵下 quad 绕向翻转由库固定剔除口径决定
//（M-engine-context-19，画布不在此翻转，如实登记）。零 GN_Vk 直引。
#include "GN_Canvas.h"
#include "GN_2Ddraw.h" // ImageDraw/ImageDraw4PColor/Draw2DLinearGradient/Draw2DTile/Draw2DCircle
#include "GN_File.h"   // GN_LogErr

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace GNg {

namespace {

// C3 样式守卫计数（非法样式拒绝；进程级，验收断言用）。
unsigned int sStyleGuardViolations = 0;

inline float styleClamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

// 逐通道线性插值（与库 GN_2Dgrad.cpp lerpColor 同口径：sRGB 字节空间四舍五入）。
unsigned int styleLerp(unsigned int a, unsigned int b, float t) {
    auto ch = [&](int sh) -> unsigned int {
        const float ca = (float)((a >> sh) & 0xff), cb = (float)((b >> sh) & 0xff);
        return (unsigned int)(ca + (cb - ca) * t + 0.5f) & 0xffu;
    };
    return (ch(24) << 24) | (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

// 色标求值：pos 钳制 [0,1] + 分段线性（与库 Draw2DLinearGradient 口径一致）。
unsigned int styleColorAt(const sCANVAS_STYLE &st, float t) {
    const int n = st.aStopCount;
    if (n < 2) return st.aColor;
    const float p0 = styleClamp01(st.aStops[0].pos);
    const float pn = styleClamp01(st.aStops[n - 1].pos);
    if (t <= p0) return st.aStops[0].color;
    if (t >= pn) return st.aStops[n - 1].color;
    int i = 1;
    while (i < n - 1 && t > styleClamp01(st.aStops[i].pos)) ++i;
    const float pa = styleClamp01(st.aStops[i - 1].pos), pb = styleClamp01(st.aStops[i].pos);
    const float k = (pb > pa) ? (t - pa) / (pb - pa) : 0.0f;
    return styleLerp(st.aStops[i - 1].color, st.aStops[i].color, k);
}

// 样式绘制上下文：参考矩形（rect 或路径包围盒）+ 合成状态 + 图案锚点/周期（局部单位）。
struct sSTYLE_CTX {
    const sCANVAS_STYLE *aStyle = nullptr;
    float aRx = 0.0f, aRy = 0.0f, aRw = 0.0f, aRh = 0.0f;
    unsigned short aBlend = 1;
    const sMAT33 *aXf = nullptr;
    float aAlpha = 1.0f;
    float aPatX = 0.0f, aPatY = 0.0f, aPatW = 1.0f, aPatH = 1.0f;
};

inline bool styleIdentity(const sMAT33 *xf) {
    return xf->m11 == 1.0f && xf->m22 == 1.0f && xf->m12 == 0.0f && xf->m21 == 0.0f &&
           xf->m31 == 0.0f && xf->m32 == 0.0f;
}

inline sVEC2 styleLerpPt(const sVEC2 &a, const sVEC2 &b, float t) {
    return sVEC2(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
}

inline sVEC2 stylePolar(float cx, float cy, float r, float deg) {
    const float rad = deg * 3.14159265f / 180.0f;
    return sVEC2(cx + r * cosf(rad), cy + r * sinf(rad));
}

// 线性/径向的渐变参数 t（局部空间；线性轴=过矩形中心、方向 aAngle，轴长=矩形投影长）。
float styleTAt(const sSTYLE_CTX &c, float x, float y) {
    const sCANVAS_STYLE &st = *c.aStyle;
    if (st.aType == eCANVAS_STYLE_LINEAR) {
        const float rad = st.aAngle * 3.14159265f / 180.0f;
        const float dx = cosf(rad), dy = sinf(rad);
        const float len = fabsf(c.aRw * dx) + fabsf(c.aRh * dy);
        if (len < 1e-6f) return 0.5f;
        const float cx = c.aRx + c.aRw * 0.5f, cy = c.aRy + c.aRh * 0.5f;
        return 0.5f + ((x - cx) * dx + (y - cy) * dy) / len;
    }
    const float cx = c.aRx + c.aRw * st.aCenterX;
    const float cy = c.aRy + c.aRh * st.aCenterY;
    const float ddx = x - cx, ddy = y - cy;
    const float r = sqrtf(ddx * ddx + ddy * ddy);
    const float range = st.aOuterR - st.aInnerR;
    if (range <= 1e-6f) return 0.0f;
    return (r - st.aInnerR) / range;
}

unsigned int stylePointColor(const sSTYLE_CTX &c, const sVEC2 &p) {
    const sCANVAS_STYLE &st = *c.aStyle;
    if (st.aType == eCANVAS_STYLE_SOLID) return st.aColor;
    return styleColorAt(st, styleTAt(c, p.x, p.y));
}

// 单 quad：纯色/线性/径向 = 四顶点样式求值（线性带内精确，径向调用方负责细分）；
// 图案 = 图像 + 角点 UV（轴对齐 quad：p0=(u1,v1)、p2=(u2,v2)，与库四顶点 UV 口径一致）。
void styleEmitQuad(const sSTYLE_CTX &c, const sVEC2 &p0, const sVEC2 &p1,
                   const sVEC2 &p2, const sVEC2 &p3) {
    const sCANVAS_STYLE &st = *c.aStyle;
    float vt[8] = {p0.x, p0.y, p1.x, p1.y, p2.x, p2.y, p3.x, p3.y};
    if (st.aType == eCANVAS_STYLE_PATTERN) {
        const float u1 = (p0.x - c.aPatX) / c.aPatW, v1 = (p0.y - c.aPatY) / c.aPatH;
        const float u2 = (p2.x - c.aPatX) / c.aPatW, v2 = (p2.y - c.aPatY) / c.aPatH;
        const unsigned int tint = canvasFoldAlpha(st.aColor, c.aAlpha);
        ImageDraw4PColor(st.aImage, vt, tint, tint, tint, tint, c.aBlend, u1, v1, u2, v2, c.aXf);
        return;
    }
    const unsigned int c0 = canvasFoldAlpha(stylePointColor(c, p0), c.aAlpha);
    const unsigned int c1 = canvasFoldAlpha(stylePointColor(c, p1), c.aAlpha);
    const unsigned int c2 = canvasFoldAlpha(stylePointColor(c, p2), c.aAlpha);
    const unsigned int c3 = canvasFoldAlpha(stylePointColor(c, p3), c.aAlpha);
    ImageDraw4PColor(nullptr, vt, c0, c1, c2, c3, c.aBlend, 0.0f, 0.0f, 1.0f, 1.0f, c.aXf);
}

// quad 按长轴细分（径向条带/路径扫描带角点色近似；step<=0 不细分）。
void styleEmitQuadSplit(const sSTYLE_CTX &c, const sVEC2 &p0, const sVEC2 &p1,
                        const sVEC2 &p2, const sVEC2 &p3, float step) {
    const float e1x = p1.x - p0.x, e1y = p1.y - p0.y;
    const float e2x = p3.x - p0.x, e2y = p3.y - p0.y;
    const float len1 = e1x * e1x + e1y * e1y, len2 = e2x * e2x + e2y * e2y;
    const float len = sqrtf(len1 >= len2 ? len1 : len2);
    int n = (step > 0.0f && len > step) ? (int)(len / step) + 1 : 1;
    if (n < 1) n = 1;
    if (n == 1) { styleEmitQuad(c, p0, p1, p2, p3); return; }
    const bool alongP0P1 = len1 >= len2;
    for (int i = 0; i < n; ++i) {
        const float t0 = (float)i / (float)n, t1 = (float)(i + 1) / (float)n;
        if (alongP0P1) {
            styleEmitQuad(c, styleLerpPt(p0, p1, t0), styleLerpPt(p0, p1, t1),
                          styleLerpPt(p3, p2, t1), styleLerpPt(p3, p2, t0));
        } else {
            styleEmitQuad(c, styleLerpPt(p0, p3, t0), styleLerpPt(p1, p2, t0),
                          styleLerpPt(p1, p2, t1), styleLerpPt(p0, p3, t1));
        }
    }
}

// 凸多边形按半平面裁剪（Sutherland–Hodgman）：f(p)=(p-c)·d-off，keepPositive 保留 f>=0。
void styleClipHalfPlane(std::vector<sVEC2> &poly, float cx, float cy, float dx, float dy,
                        float off, bool keepPositive) {
    std::vector<sVEC2> out;
    const size_t n = poly.size();
    for (size_t i = 0; i < n; ++i) {
        const sVEC2 &a = poly[i], &b = poly[(i + 1) % n];
        const float fa = (a.x - cx) * dx + (a.y - cy) * dy - off;
        const float fb = (b.x - cx) * dx + (b.y - cy) * dy - off;
        const bool ina = keepPositive ? (fa >= 0.0f) : (fa <= 0.0f);
        const bool inb = keepPositive ? (fb >= 0.0f) : (fb <= 0.0f);
        if (ina) out.push_back(a);
        if (ina != inb) {
            const float k = fa / (fa - fb);
            out.push_back(sVEC2(a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k));
        }
    }
    poly.swap(out);
}

// 凸多边形三角扇 → 逐顶点色 quad（p3=p2 退化三角形，与库中心扇形同口径）。
void styleEmitFan(const sSTYLE_CTX &c, const std::vector<sVEC2> &poly) {
    for (size_t i = 1; i + 1 < poly.size(); ++i)
        styleEmitQuad(c, poly[0], poly[i], poly[i + 1], poly[i + 1]);
}

// 线性任意方向：矩形按色标半平面裁成条带（首/尾纯色区 + 每对色标之间），四顶点色精确。
void styleLinearRect(const sSTYLE_CTX &c) {
    const sCANVAS_STYLE &st = *c.aStyle;
    if (st.aStopCount < 2 || c.aRw <= 0.0f || c.aRh <= 0.0f) return;
    const float rad = st.aAngle * 3.14159265f / 180.0f;
    const float dx = cosf(rad), dy = sinf(rad);
    const float len = fabsf(c.aRw * dx) + fabsf(c.aRh * dy);
    if (len < 1e-6f) return;
    const float cx = c.aRx + c.aRw * 0.5f, cy = c.aRy + c.aRh * 0.5f;
    const std::vector<sVEC2> rect = {sVEC2(c.aRx, c.aRy), sVEC2(c.aRx + c.aRw, c.aRy),
                                     sVEC2(c.aRx + c.aRw, c.aRy + c.aRh), sVEC2(c.aRx, c.aRy + c.aRh)};
    // 半平面 off = len*(t-0.5)：t 分区边界（首/尾纯色区由 styleColorAt 的钳制自然接管）。
    auto emitRegion = [&](float ta, float tb) {
        std::vector<sVEC2> poly = rect;
        if (ta > 0.0f) styleClipHalfPlane(poly, cx, cy, dx, dy, len * (ta - 0.5f), true);
        if (tb < 1.0f) styleClipHalfPlane(poly, cx, cy, dx, dy, len * (tb - 0.5f), false);
        if (poly.size() >= 3) styleEmitFan(c, poly);
    };
    const float p0 = styleClamp01(st.aStops[0].pos);
    const float pn = styleClamp01(st.aStops[st.aStopCount - 1].pos);
    if (p0 > 0.0f) emitRegion(0.0f, p0);
    for (int i = 1; i < st.aStopCount; ++i) {
        const float pa = styleClamp01(st.aStops[i - 1].pos), pb = styleClamp01(st.aStops[i].pos);
        if (pb > pa) emitRegion(pa, pb);
    }
    if (pn < 1.0f) emitRegion(pn, 1.0f);
}

// 线性轴对齐：库 Draw2DLinearGradient（契约：水平/垂直；矩形按当前矩阵轴对齐映射）。
bool styleLinearLibrary(const sSTYLE_CTX &c, int x, int y, int w, int h) {
    const sCANVAS_STYLE &st = *c.aStyle;
    const sMAT33 &m = *c.aXf;
    if (m.m12 != 0.0f || m.m21 != 0.0f || !(m.m11 > 0.0f) || !(m.m22 > 0.0f)) return false;
    float ang = fmodf(st.aAngle, 360.0f);
    if (ang < 0.0f) ang += 360.0f;
    if (ang != 0.0f && ang != 90.0f) return false;
    if (st.aStopCount < 2) return false;
    sGRAD_STOP stops[sCANVAS_STYLE::STOP_MAX];
    for (int i = 0; i < st.aStopCount; ++i) {
        stops[i].pos = st.aStops[i].pos;
        stops[i].color = canvasFoldAlpha(st.aStops[i].color, c.aAlpha);
    }
    const float fx = (float)x * m.m11 + m.m31, fy = (float)y * m.m22 + m.m32;
    Draw2DLinearGradient(fx, fy, (float)w * m.m11, (float)h * m.m22, stops, st.aStopCount,
                         ang == 90.0f, c.aBlend);
    return true;
}

// 径向多色标：环带细分（环界对齐色标 pos + 每段 <=6 局部单位细分），innerR 内纯色盘。
void styleRadialRect(const sSTYLE_CTX &c) {
    const sCANVAS_STYLE &st = *c.aStyle;
    const float cx = c.aRx + c.aRw * st.aCenterX;
    const float cy = c.aRy + c.aRh * st.aCenterY;
    const float innerR = st.aInnerR > 0.0f ? st.aInnerR : 0.0f;
    const float outerR = st.aOuterR;
    if (outerR <= 0.0f || outerR <= innerR) return;
    int segs = st.aSegments > 0 ? st.aSegments : ((int)(fabsf(outerR) * 1.6f) + 8);
    if (segs < 8) segs = 8;
    if (segs > 128) segs = 128;
    const float range = outerR - innerR;
    std::vector<float> bounds;
    bounds.push_back(innerR);
    for (int i = 0; i < st.aStopCount; ++i) {
        const float r = innerR + range * styleClamp01(st.aStops[i].pos);
        if (r > bounds.back() + 1e-4f && r < outerR - 1e-4f) bounds.push_back(r);
    }
    bounds.push_back(outerR);
    std::vector<float> rings;
    rings.push_back(bounds[0]);
    for (size_t i = 1; i < bounds.size(); ++i) {
        int k = (int)ceilf((bounds[i] - bounds[i - 1]) / 6.0f);
        if (k < 1) k = 1;
        for (int j = 1; j <= k; ++j)
            rings.push_back(bounds[i - 1] + (bounds[i] - bounds[i - 1]) * (float)j / (float)k);
    }
    if (innerR > 0.0f)
        Draw2DCircle(cx, cy, innerR, canvasFoldAlpha(styleColorAt(st, 0.0f), c.aAlpha),
                     c.aBlend, segs, c.aXf);
    for (size_t k = 1; k < rings.size(); ++k) {
        const float r0 = rings[k - 1], r1 = rings[k];
        for (int i = 0; i < segs; ++i) {
            const float a0 = 360.0f * (float)i / (float)segs;
            const float a1 = 360.0f * (float)(i + 1) / (float)segs;
            const sVEC2 pi0 = stylePolar(cx, cy, r0, a0), po0 = stylePolar(cx, cy, r1, a0);
            const sVEC2 po1 = stylePolar(cx, cy, r1, a1), pi1 = stylePolar(cx, cy, r0, a1);
            if (r0 <= 0.001f) styleEmitQuad(c, sVEC2(cx, cy), po0, po1, po1);
            else styleEmitQuad(c, pi0, po0, po1, pi1);
        }
    }
}

// 图案：轴对齐 + alpha=1 + repeat 走库 Draw2DTile（契约）；否则 ImageDraw xf 同 UV 手法。
void stylePatternRect(const sSTYLE_CTX &c, int x, int y, int w, int h) {
    const sCANVAS_STYLE &st = *c.aStyle;
    sIMAGE *img = st.aImage;
    if (!img || img->width <= 0 || img->height <= 0) return;
    const float ut = c.aRw / c.aPatW, vt = c.aRh / c.aPatH;
    if (!(ut > 0.0f) || !(vt > 0.0f)) return;
    if (st.aRepeat && c.aAlpha >= 1.0f && styleIdentity(c.aXf)) {
        Draw2DTile(img, x, y, w, h, ut, vt, c.aBlend);
        return;
    }
    const float u2 = st.aRepeat ? ut : 1.0f, v2 = st.aRepeat ? vt : 1.0f;
    ImageDraw(img, x, y, w, h, canvasFoldAlpha(st.aColor, c.aAlpha), 0, c.aBlend,
              0.0f, 0.0f, u2, v2, c.aXf);
}

// 样式上下文构造：参考矩形 + 合成状态 + 图案锚点/周期（no-repeat 时周期=参考矩形）。
sSTYLE_CTX styleMakeCtx(const sCANVAS_STATE &state, const sCANVAS_STYLE &style,
                        float rx, float ry, float rw, float rh) {
    sSTYLE_CTX c;
    c.aStyle = &style;
    c.aRx = rx;
    c.aRy = ry;
    c.aRw = rw;
    c.aRh = rh;
    c.aBlend = state.aBlend;
    c.aXf = &state.aTransform;
    c.aAlpha = state.aGlobalAlpha;
    c.aPatX = rx;
    c.aPatY = ry;
    const float imgW = (style.aImage && style.aImage->width > 0) ? (float)style.aImage->width : 0.0f;
    const float imgH = (style.aImage && style.aImage->height > 0) ? (float)style.aImage->height : 0.0f;
    if (style.aRepeat) {
        c.aPatW = style.aTileW > 0.0f ? style.aTileW : (imgW > 0.0f ? imgW : 1.0f);
        c.aPatH = style.aTileH > 0.0f ? style.aTileH : (imgH > 0.0f ? imgH : 1.0f);
    } else {
        c.aPatW = rw > 0.0f ? rw : 1.0f;
        c.aPatH = rh > 0.0f ? rh : 1.0f;
    }
    return c;
}

// 样式合法性（C20）：类型/有限值/色标单调与数量/图案图像/径向半径。
bool styleValid(const sCANVAS_STYLE &st) {
    if (st.aType > eCANVAS_STYLE_PATTERN) return false;
    if (!std::isfinite(st.aAngle) || !std::isfinite(st.aCenterX) || !std::isfinite(st.aCenterY)) return false;
    if (!std::isfinite(st.aInnerR) || !std::isfinite(st.aOuterR)) return false;
    if (!std::isfinite(st.aTileW) || !std::isfinite(st.aTileH)) return false;
    if (st.aType == eCANVAS_STYLE_SOLID) return true;
    if (st.aType == eCANVAS_STYLE_PATTERN) // 图案不消费色标（调制色 + 图像 + 周期）
        return st.aImage != nullptr && st.aImage->width > 0 && st.aImage->height > 0 &&
               st.aTileW >= 0.0f && st.aTileH >= 0.0f;
    if (st.aStopCount < 2 || st.aStopCount > sCANVAS_STYLE::STOP_MAX) return false;
    for (int i = 0; i < st.aStopCount; ++i) {
        if (!std::isfinite(st.aStops[i].pos)) return false;
        if (i > 0 && st.aStops[i].pos < st.aStops[i - 1].pos) return false;
    }
    if (st.aType == eCANVAS_STYLE_RADIAL) return st.aInnerR >= 0.0f && st.aOuterR > st.aInnerR;
    return true;
}

// 代表色（同步 aFillColor/aStrokeColor，使 C1/C2 显式 color 入口继续可用）。
unsigned int styleRepresentative(const sCANVAS_STYLE &st) {
    if (st.aType == eCANVAS_STYLE_LINEAR || st.aType == eCANVAS_STYLE_RADIAL) return st.aStops[0].color;
    return st.aColor;
}

} // namespace

// ── 样式状态（C3：按值拷入，Q5）─────────────────────────────────

void cCANVAS2D::CanvasSetFillStyle(const sCANVAS_STYLE *style) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasSetFillStyle: 画布未活跃（先 CanvasBegin）"); return; }
    if (!style) { aState.aFillStyle = sCANVAS_STYLE(); aState.aFillColor = 0xFFFFFFFFu; return; }
    if (!styleValid(*style)) {
        ++sStyleGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasSetFillStyle: 非法样式拒绝（type=%u stops=%d，守卫 #%u）",
                  (unsigned)style->aType, style->aStopCount, sStyleGuardViolations);
        return;
    }
    aState.aFillStyle = *style;
    aState.aFillColor = styleRepresentative(*style);
}

void cCANVAS2D::CanvasSetStrokeStyle(const sCANVAS_STYLE *style) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasSetStrokeStyle: 画布未活跃（先 CanvasBegin）"); return; }
    if (!style) { aState.aStrokeStyle = sCANVAS_STYLE(); aState.aStrokeColor = 0xFFFFFFFFu; return; }
    if (!styleValid(*style)) {
        ++sStyleGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasSetStrokeStyle: 非法样式拒绝（type=%u stops=%d，守卫 #%u）",
                  (unsigned)style->aType, style->aStopCount, sStyleGuardViolations);
        return;
    }
    aState.aStrokeStyle = *style;
    aState.aStrokeColor = styleRepresentative(*style);
}

unsigned int cCANVAS2D::CanvasStyleGuardViolations() { return sStyleGuardViolations; }

// ── 样式绘制（消费当前 fill/stroke 样式；矩阵/alpha/blend 按值传）─────────

void cCANVAS2D::CanvasFillRect(int x, int y, int w, int h) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasFillRect: 画布未活跃"); return; }
    if (w <= 0 || h <= 0) return;
    const sCANVAS_STYLE &st = aState.aFillStyle;
    const sSTYLE_CTX c = styleMakeCtx(aState, st, (float)x, (float)y, (float)w, (float)h);
    switch (st.aType) {
    case eCANVAS_STYLE_SOLID:
        ImageDraw(nullptr, x, y, w, h, canvasFoldAlpha(st.aColor, aState.aGlobalAlpha), 0,
                  aState.aBlend, 0.0f, 0.0f, 0.0f, 0.0f, &aState.aTransform);
        break;
    case eCANVAS_STYLE_LINEAR:
        if (!styleLinearLibrary(c, x, y, w, h)) styleLinearRect(c);
        break;
    case eCANVAS_STYLE_RADIAL:
        styleRadialRect(c);
        break;
    default:
        stylePatternRect(c, x, y, w, h);
        break;
    }
}

void cCANVAS2D::CanvasStrokeRect(int x, int y, int w, int h) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasStrokeRect: 画布未活跃"); return; }
    if (w <= 0 || h <= 0) return;
    const float hw = aState.aLineWidth * 0.5f;
    if (!(hw > 0.0f)) return;
    const sCANVAS_STYLE &st = aState.aStrokeStyle;
    const float fx = (float)x, fy = (float)y, fw = (float)w, fh = (float)h;
    const sSTYLE_CTX c = styleMakeCtx(aState, st, fx, fy, fw, fh);
    const float step = st.aType == eCANVAS_STYLE_RADIAL ? 4.0f : 0.0f;
    // 四条边带（宽=2*hw 居中于矩形边；角部由边带覆盖，与 C1 显式 color 版缺口口径不同）
    styleEmitQuadSplit(c, sVEC2(fx - hw, fy - hw), sVEC2(fx + fw + hw, fy - hw),
                       sVEC2(fx + fw + hw, fy + hw), sVEC2(fx - hw, fy + hw), step);
    styleEmitQuadSplit(c, sVEC2(fx - hw, fy + fh - hw), sVEC2(fx + fw + hw, fy + fh - hw),
                       sVEC2(fx + fw + hw, fy + fh + hw), sVEC2(fx - hw, fy + fh + hw), step);
    styleEmitQuadSplit(c, sVEC2(fx - hw, fy + hw), sVEC2(fx + hw, fy + hw),
                       sVEC2(fx + hw, fy + fh - hw), sVEC2(fx - hw, fy + fh - hw), step);
    styleEmitQuadSplit(c, sVEC2(fx + fw - hw, fy + hw), sVEC2(fx + fw + hw, fy + hw),
                       sVEC2(fx + fw + hw, fy + fh - hw), sVEC2(fx + fw - hw, fy + fh - hw), step);
}

void cCANVAS2D::CanvasFillStyle(const cPATH2D &path, eCANVAS_FILL_RULE rule) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasFillStyle: 画布未活跃"); return; }
    const sCANVAS_STYLE &st = aState.aFillStyle;
    if (st.aType == eCANVAS_STYLE_SOLID) { CanvasFill(path, rule); return; } // 纯色委托 C2
    std::vector<cPATH2D::sFLAT_CONTOUR> contours;
    path.PathFlatten(contours);
    if (contours.empty()) return;
    float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
    bool any = false;
    for (const auto &contour : contours)
        for (const auto &p : contour.aPts) {
            if (!any) { minX = maxX = p.x; minY = maxY = p.y; any = true; }
            else {
                if (p.x < minX) minX = p.x;
                if (p.x > maxX) maxX = p.x;
                if (p.y < minY) minY = p.y;
                if (p.y > maxY) maxY = p.y;
            }
        }
    if (!any) return;
    const sSTYLE_CTX c = styleMakeCtx(aState, st, minX, minY, maxX - minX, maxY - minY);
    const float step = st.aType == eCANVAS_STYLE_RADIAL ? 4.0f : 0.0f;
    std::vector<std::pair<float, int>> xs;
    for (int yb = (int)floorf(minY); yb < (int)ceilf(maxY); ++yb) {
        const float yc = (float)yb + 0.5f;
        xs.clear();
        for (const auto &contour : contours) {
            const std::vector<sVEC2> &pts = contour.aPts;
            const size_t n = pts.size();
            if (n < 3) continue;
            for (size_t i = 0; i < n; ++i) {
                const sVEC2 &p = pts[i], &q = pts[(i + 1) % n];
                if ((p.y <= yc) == (q.y <= yc)) continue;
                xs.push_back(std::pair<float, int>(p.x + (yc - p.y) * (q.x - p.x) / (q.y - p.y),
                                                  q.y > p.y ? 1 : -1));
            }
        }
        std::sort(xs.begin(), xs.end(),
                  [](const std::pair<float, int> &a, const std::pair<float, int> &b) {
                      return a.first < b.first;
                  });
        int winding = 0;
        bool inside = false;
        for (size_t i = 0; i + 1 < xs.size(); ++i) {
            winding += xs[i].second;
            inside = (rule == eCANVAS_FILL_EVENODD) ? !inside : (winding != 0);
            if (!inside) continue;
            const float x0 = xs[i].first, x1 = xs[i + 1].first;
            if (x1 - x0 <= 1e-4f) continue;
            styleEmitQuadSplit(c, sVEC2(x0, (float)yb), sVEC2(x1, (float)yb),
                               sVEC2(x1, (float)yb + 1.0f), sVEC2(x0, (float)yb + 1.0f), step);
        }
    }
}

} // namespace GNg
