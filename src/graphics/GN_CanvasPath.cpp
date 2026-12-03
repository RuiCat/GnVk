// GN_CanvasPath.cpp — 2D 画布保留路径 cPATH2D 实现（canvas-c0-c7 C2，L2）。
//
// 记录：轮廓=起点+段序列（直线/三次）+闭合标志；弧/椭圆/圆角记录时转三次段
//（≤90°/段，k=4/3·tan(Δ/4)，带符号 k 天然处理反向扫掠），仿射变换对控制点精确。
// 细分：与库 P1（GN_2Dprims.cpp subBez）同口径——控制点离弦 <0.5px 直段化，深度 ≤12。
// PathTransform 纯函数（Q5）：拷贝后逐点 M33TransformCoord，原路径逐位不变。
// 语义登记：弧扫掠归一按 canvas arc 口径（|Δ|>=360 整圆）；整圆/整椭圆轮廓闭合；
// arcTo 终点=切点 T1；close 后当前点=轮廓起点，后续 LineTo 自该点起新轮廓。
#include "GN_CanvasPath.h"

#include <cmath>
#include <utility>

namespace GNg {

namespace {

constexpr float PATH_PI = 3.14159265f;
constexpr float PATH_DEG2RAD = PATH_PI / 180.0f;

inline sVEC2 pathPolar(float cx, float cy, float r, float deg) {
    const float rad = deg * PATH_DEG2RAD;
    return sVEC2(cx + r * cosf(rad), cy + r * sinf(rad));
}
inline float pathDistToLine(const sVEC2 &p, const sVEC2 &a, const sVEC2 &b) {
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float len2 = dx * dx + dy * dy;
    if (len2 < 1e-9f) {
        const float ex = p.x - a.x, ey = p.y - a.y;
        return sqrtf(ex * ex + ey * ey);
    }
    return fabsf((p.x - a.x) * dy - (p.y - a.y) * dx) / sqrtf(len2);
}
// 追加折线点（连续重复去除：dist²<1e-12，防退化段/NaN 下游）。
inline void pathPushPt(std::vector<sVEC2> &pts, const sVEC2 &p) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) return; // NaN/Inf 守卫（防污染批）
    if (!pts.empty()) {
        const sVEC2 &q = pts.back();
        const float dx = p.x - q.x, dy = p.y - q.y;
        if (dx * dx + dy * dy < 1e-12f) return;
    }
    pts.push_back(p);
}
// 三次自适应细分（de Casteljau，库 P1 同口径）：叶子推终点，中点由相邻叶子共享。
void pathFlatCubic(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2, const sVEC2 &p3,
                   int depth, std::vector<sVEC2> &out) {
    if (depth >= 12 || (pathDistToLine(p1, p0, p3) < 0.5f && pathDistToLine(p2, p0, p3) < 0.5f)) {
        pathPushPt(out, p3);
        return;
    }
    const sVEC2 m01((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    const sVEC2 m12((p1.x + p2.x) * 0.5f, (p1.y + p2.y) * 0.5f);
    const sVEC2 m23((p2.x + p3.x) * 0.5f, (p2.y + p3.y) * 0.5f);
    const sVEC2 m012((m01.x + m12.x) * 0.5f, (m01.y + m12.y) * 0.5f);
    const sVEC2 m123((m12.x + m23.x) * 0.5f, (m12.y + m23.y) * 0.5f);
    const sVEC2 mid((m012.x + m123.x) * 0.5f, (m012.y + m123.y) * 0.5f);
    pathFlatCubic(p0, m01, m012, mid, depth + 1, out);
    pathFlatCubic(mid, m123, m23, p3, depth + 1, out);
}
// 弧扫掠归一（canvas arc 口径，度）：!ccw 正向（屏幕顺时针），ccw 负向；|Δ|>=360 整圆。
float pathArcSweep(float startDeg, float endDeg, bool ccw) {
    if (!ccw) {
        float d = endDeg - startDeg;
        if (d >= 360.0f) return 360.0f;
        d = fmodf(d, 360.0f);
        if (d < 0.0f) d += 360.0f;
        return d;
    }
    float d = startDeg - endDeg;
    if (d >= 360.0f) return -360.0f;
    d = fmodf(d, 360.0f);
    if (d < 0.0f) d += 360.0f;
    return -d;
}

} // namespace

// ── 记录助手 ─────────────────────────────────────────────

sVEC2 cPATH2D::pathCurPoint() const {
    if (aContours.empty()) return sVEC2(0.0f, 0.0f);
    const sCONTOUR &c = aContours.back();
    if (c.aClosed || c.aSegs.empty()) return c.aStart;
    const sSEG &s = c.aSegs.back();
    return s.aKind == 0 ? s.aP[0] : s.aP[2];
}
bool cPATH2D::pathHasOpen() const { return !aContours.empty() && !aContours.back().aClosed; }
void cPATH2D::pathNewContour(float x, float y) {
    sCONTOUR c;
    c.aStart = sVEC2(x, y);
    c.aClosed = false;
    aContours.push_back(std::move(c));
}
void cPATH2D::pathEnsureOpen(float x, float y) {
    if (aContours.empty()) { pathNewContour(x, y); return; }
    if (aContours.back().aClosed) {
        const sVEC2 p = pathCurPoint(); // 闭合轮廓起点（close 语义）
        pathNewContour(p.x, p.y);
    }
}
void cPATH2D::pathAddLine(float x, float y) {
    sSEG s;
    s.aKind = 0;
    s.aP[0] = sVEC2(x, y);
    s.aP[1] = sVEC2(0.0f, 0.0f);
    s.aP[2] = sVEC2(0.0f, 0.0f);
    aContours.back().aSegs.push_back(s);
}
void cPATH2D::pathAddCubic(const sVEC2 &c1, const sVEC2 &c2, const sVEC2 &p3) {
    sSEG s;
    s.aKind = 1;
    s.aP[0] = c1;
    s.aP[1] = c2;
    s.aP[2] = p3;
    aContours.back().aSegs.push_back(s);
}
// 圆弧→三次段（≤90°/段）：c1=p0+k·r·t(a0)，c2=p3−k·r·t(a1)，t=(-sin,cos)，k 带符号。
void cPATH2D::pathAddArc(float cx, float cy, float r, float startDeg, float sweepDeg) {
    if (r <= 0.0f || fabsf(sweepDeg) < 1e-6f) return;
    int n = (int)ceilf(fabsf(sweepDeg) / 90.0f);
    if (n < 1) n = 1;
    const float step = sweepDeg / (float)n;
    const float k = (4.0f / 3.0f) * tanf(step * 0.25f * PATH_DEG2RAD);
    for (int i = 0; i < n; ++i) {
        const float a0 = startDeg + step * (float)i, a1 = a0 + step;
        const sVEC2 p0 = pathPolar(cx, cy, r, a0), p3 = pathPolar(cx, cy, r, a1);
        const float r0 = a0 * PATH_DEG2RAD, r1 = a1 * PATH_DEG2RAD;
        const sVEC2 c1(p0.x - k * r * sinf(r0), p0.y + k * r * cosf(r0));
        const sVEC2 c2(p3.x + k * r * sinf(r1), p3.y - k * r * cosf(r1));
        pathAddCubic(c1, c2, p3);
    }
}
// 椭圆弧→三次段：局部极径 (rx·cos,ry·sin)，切向 (-rx·sin,ry·cos)，旋转 rot 后同 k 公式。
void cPATH2D::pathAddEllipseArc(float cx, float cy, float rx, float ry, float rotRad,
                                float startDeg, float sweepDeg) {
    if (rx <= 0.0f || ry <= 0.0f || fabsf(sweepDeg) < 1e-6f) return;
    const float cr = cosf(rotRad), sr = sinf(rotRad);
    int n = (int)ceilf(fabsf(sweepDeg) / 90.0f);
    if (n < 1) n = 1;
    const float step = sweepDeg / (float)n;
    const float k = (4.0f / 3.0f) * tanf(step * 0.25f * PATH_DEG2RAD);
    for (int i = 0; i < n; ++i) {
        const float a0 = (startDeg + step * (float)i) * PATH_DEG2RAD;
        const float a1 = a0 + step * PATH_DEG2RAD;
        const float l0x = rx * cosf(a0), l0y = ry * sinf(a0);
        const float l3x = rx * cosf(a1), l3y = ry * sinf(a1);
        const float t0x = -rx * sinf(a0), t0y = ry * cosf(a0);
        const float t1x = -rx * sinf(a1), t1y = ry * cosf(a1);
        const sVEC2 p0(cx + cr * l0x - sr * l0y, cy + sr * l0x + cr * l0y);
        const sVEC2 p3(cx + cr * l3x - sr * l3y, cy + sr * l3x + cr * l3y);
        const sVEC2 c1(p0.x + k * (cr * t0x - sr * t0y), p0.y + k * (sr * t0x + cr * t0y));
        const sVEC2 c2(p3.x - k * (cr * t1x - sr * t1y), p3.y - k * (sr * t1x + cr * t1y));
        pathAddCubic(c1, c2, p3);
    }
}

// ── 公共记录 API ─────────────────────────────────────────

void cPATH2D::PathMoveTo(float x, float y) { pathNewContour(x, y); }
void cPATH2D::PathLineTo(float x, float y) {
    pathEnsureOpen(x, y); // 无轮廓→起于 (x,y)（零长段细分时去除）；闭合后→起于闭合点
    pathAddLine(x, y);
}
void cPATH2D::PathClose() {
    if (pathHasOpen()) aContours.back().aClosed = true;
}
void cPATH2D::PathClear() { aContours.clear(); }
bool cPATH2D::PathEmpty() const { return aContours.empty(); }
int cPATH2D::PathContourCount() const { return (int)aContours.size(); }

void cPATH2D::PathRect(float x, float y, float w, float h) {
    pathNewContour(x, y);
    pathAddLine(x + w, y);
    pathAddLine(x + w, y + h);
    pathAddLine(x, y + h);
    aContours.back().aClosed = true;
}
void cPATH2D::PathRoundRect(float x, float y, float w, float h, float radius) {
    if (w <= 0.0f || h <= 0.0f) return; // 库 Draw2DRoundRect 同口径
    float r = radius;
    const float maxR = (w < h ? w : h) * 0.5f;
    if (r > maxR) r = maxR;
    if (r <= 0.5f) { PathRect(x, y, w, h); return; }
    pathNewContour(x + r, y);
    pathAddLine(x + w - r, y);
    pathAddArc(x + w - r, y + r, r, 270.0f, 90.0f);
    pathAddLine(x + w, y + h - r);
    pathAddArc(x + w - r, y + h - r, r, 0.0f, 90.0f);
    pathAddLine(x + r, y + h);
    pathAddArc(x + r, y + h - r, r, 90.0f, 90.0f);
    pathAddLine(x, y + r);
    pathAddArc(x + r, y + r, r, 180.0f, 90.0f);
    aContours.back().aClosed = true;
}
void cPATH2D::PathArc(float cx, float cy, float radius, float startDeg, float endDeg, bool ccw) {
    if (radius <= 0.0f) return;
    const float sweep = pathArcSweep(startDeg, endDeg, ccw);
    const sVEC2 p0 = pathPolar(cx, cy, radius, startDeg);
    if (pathHasOpen()) pathAddLine(p0.x, p0.y); // canvas：开放轮廓先直线连到弧起点
    else pathNewContour(p0.x, p0.y);
    pathAddArc(cx, cy, radius, startDeg, sweep);
    if (fabsf(sweep) >= 360.0f - 1e-6f) aContours.back().aClosed = true;
}
void cPATH2D::PathEllipse(float cx, float cy, float rx, float ry,
                          float rotationDeg, float startDeg, float endDeg, bool ccw) {
    if (rx <= 0.0f || ry <= 0.0f) return;
    const float sweep = pathArcSweep(startDeg, endDeg, ccw);
    const float rot = rotationDeg * PATH_DEG2RAD;
    const float a0 = startDeg * PATH_DEG2RAD;
    const float lx = rx * cosf(a0), ly = ry * sinf(a0);
    const float cr = cosf(rot), sr = sinf(rot);
    const sVEC2 p0(cx + cr * lx - sr * ly, cy + sr * lx + cr * ly);
    if (pathHasOpen()) pathAddLine(p0.x, p0.y);
    else pathNewContour(p0.x, p0.y);
    pathAddEllipseArc(cx, cy, rx, ry, rot, startDeg, sweep);
    if (fabsf(sweep) >= 360.0f - 1e-6f) aContours.back().aClosed = true;
}
void cPATH2D::PathBezier(float c1x, float c1y, float c2x, float c2y, float x, float y) {
    pathEnsureOpen(c1x, c1y);
    pathAddCubic(sVEC2(c1x, c1y), sVEC2(c2x, c2y), sVEC2(x, y));
}
void cPATH2D::PathQuadratic(float cx, float cy, float x, float y) {
    pathEnsureOpen(cx, cy);
    const sVEC2 p0 = pathCurPoint(), c(cx, cy), p3(x, y);
    // 二次升三次：c1=p0+2/3(c−p0)，c2=p3+2/3(c−p3)（库 bezierQuadImpl 同式）
    const sVEC2 c1(p0.x + (c.x - p0.x) * (2.0f / 3.0f), p0.y + (c.y - p0.y) * (2.0f / 3.0f));
    const sVEC2 c2(p3.x + (c.x - p3.x) * (2.0f / 3.0f), p3.y + (c.y - p3.y) * (2.0f / 3.0f));
    pathAddCubic(c1, c2, p3);
}
void cPATH2D::PathArcTo(float x1, float y1, float x2, float y2, float radius) {
    if (!pathHasOpen()) pathNewContour(x1, y1);
    const sVEC2 p0 = pathCurPoint(), p1(x1, y1), p2(x2, y2);
    const float d0x = p0.x - p1.x, d0y = p0.y - p1.y;
    const float d1x = p2.x - p1.x, d1y = p2.y - p1.y;
    const float l0 = sqrtf(d0x * d0x + d0y * d0y), l1 = sqrtf(d1x * d1x + d1y * d1y);
    if (radius <= 0.0f || l0 < 1e-6f || l1 < 1e-6f) { pathAddLine(x1, y1); return; }
    const float u0x = d0x / l0, u0y = d0y / l0, u1x = d1x / l1, u1y = d1y / l1;
    const float cross = u0x * u1y - u0y * u1x;
    if (fabsf(cross) < 1e-6f) { pathAddLine(x1, y1); return; } // 共线/反转退化
    float dot = u0x * u1x + u0y * u1y;
    if (dot > 1.0f) dot = 1.0f;
    if (dot < -1.0f) dot = -1.0f;
    const float angle = acosf(dot); // (0,π)
    const float dist = radius / tanf(angle * 0.5f);
    const sVEC2 t0(p1.x + u0x * dist, p1.y + u0y * dist);
    const sVEC2 t1(p1.x + u1x * dist, p1.y + u1y * dist);
    const float bx = u0x + u1x, by = u0y + u1y;
    const float bl = sqrtf(bx * bx + by * by);
    const float cd = radius / sinf(angle * 0.5f);
    const sVEC2 center(p1.x + bx / bl * cd, p1.y + by / bl * cd);
    pathAddLine(t0.x, t0.y);
    const float startDeg = atan2f(t0.y - center.y, t0.x - center.x) / PATH_DEG2RAD;
    const float sweep = (cross > 0.0f ? -angle : angle) / PATH_DEG2RAD;
    pathAddArc(center.x, center.y, radius, startDeg, sweep); // 终点=T1（非拐角）
}

// ── 纯函数变换 / 细分 ────────────────────────────────────

cPATH2D cPATH2D::PathTransform(const sMAT33 *xf) const {
    cPATH2D out = *this;
    if (!xf) return out; // nullptr=恒等副本（K1）
    for (sCONTOUR &c : out.aContours) {
        sVEC2 t;
        M33TransformCoord(&t, &c.aStart, xf);
        c.aStart = t;
        for (sSEG &s : c.aSegs) {
            const int n = s.aKind == 0 ? 1 : 3;
            for (int i = 0; i < n; ++i) {
                M33TransformCoord(&t, &s.aP[i], xf);
                s.aP[i] = t;
            }
        }
    }
    return out;
}
void cPATH2D::PathFlatten(std::vector<sFLAT_CONTOUR> &out) const {
    for (const sCONTOUR &c : aContours) {
        sFLAT_CONTOUR f;
        f.aClosed = c.aClosed;
        pathPushPt(f.aPts, c.aStart);
        sVEC2 cur = c.aStart;
        for (const sSEG &s : c.aSegs) {
            if (s.aKind == 0) {
                pathPushPt(f.aPts, s.aP[0]);
                cur = s.aP[0];
            } else {
                pathFlatCubic(cur, s.aP[0], s.aP[1], s.aP[2], 0, f.aPts);
                cur = s.aP[2];
            }
        }
        out.push_back(std::move(f));
    }
}

} // namespace GNg