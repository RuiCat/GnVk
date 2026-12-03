// GN_2Dprims.cpp — 2D 图元补全（2D_LIBRARY_PLAN P1，L2 后端无关细分层）。
//
// 路线：CPU 细分 → 既有三角形批。任意三角形走「退化 quad」（第 4 顶点重复第 3），
// 经 ImageDraw4P 浮点重载进批——零批处理改动、零着色器改动、零 GN_Vk 直引。
// 圆/弧/环按角度自适应细分；多边形耳切（支持凹）；贝塞尔自适应细分成粗线段；
// 圆角矩形 = 中心矩形 + 边矩形 + 四角扇形。
#include "GN_2Ddraw.h"
#include "GN_2Dmath.h"
#include "GN_2D.h" // Draw2DLine 带色 int 重载（贝塞尔描边用）

#include <cmath>
#include <vector>

namespace GNg {

namespace {

// 任意三角形 → 退化 quad（vt[3]==vt[2]，第二个三角形面积为零）。
inline sVEC2 xfPoint(const sMAT33 *xf, const sVEC2 &p) {
    if(!xf) return p;
    sVEC2 q;
    q.x = p.x * xf->m11 + p.y * xf->m21 + xf->m31;
    q.y = p.x * xf->m12 + p.y * xf->m22 + xf->m32;
    return q;
}
inline void tri(const sVEC2 &a, const sVEC2 &b, const sVEC2 &c,
                unsigned int color, unsigned short blend, const sMAT33 *xf = nullptr) {
    sVEC2 pa = xfPoint(xf, a), pb = xfPoint(xf, b), pc = xfPoint(xf, c);
    float vt[8] = {pa.x, pa.y, pb.x, pb.y, pc.x, pc.y, pc.x, pc.y};
    ImageDraw4P(0, vt, color, 0, blend, 0.0f, 0.0f, 1.0f, 1.0f);
}
inline void quad4(const sVEC2 &a, const sVEC2 &b, const sVEC2 &c, const sVEC2 &d,
                  unsigned int color, unsigned short blend, const sMAT33 *xf = nullptr) {
    sVEC2 pa = xfPoint(xf, a), pb = xfPoint(xf, b), pc = xfPoint(xf, c), pd = xfPoint(xf, d);
    float vt[8] = {pa.x, pa.y, pb.x, pb.y, pc.x, pc.y, pd.x, pd.y};
    ImageDraw4P(0, vt, color, 0, blend, 0.0f, 0.0f, 1.0f, 1.0f);
}
inline float cross2(const sVEC2 &o, const sVEC2 &a, const sVEC2 &b) {
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}
// 自适应段数：周长每 ~4px 一段，钳制 [8,128]；弧按扫掠比例折减。
inline int autoSegs(float radius, float sweepDeg) {
    int n = (int)(fabsf(radius) * 1.6f) + 8;
    if (n < 8) n = 8;
    if (n > 128) n = 128;
    float f = fabsf(sweepDeg) / 360.0f;
    if (f < 1.0f) { n = (int)(n * f) + 2; if (n < 4) n = 4; }
    return n;
}
inline sVEC2 polar(float cx, float cy, float r, float deg) {
    float rad = deg * 3.14159265f / 180.0f;
    sVEC2 p; p.x = cx + r * cosf(rad); p.y = cy + r * sinf(rad);
    return p;
}

} // namespace

static void pointImpl(float x, float y, float size, unsigned int color, unsigned short blend, const sMAT33 *xf) {
    float hs = size * 0.5f;
    if(!xf) { ImageDraw(0, (int)(x - hs), (int)(y - hs), (int)size, (int)size, color, 0, blend); return; }
    sVEC2 a(x - hs, y - hs), b(x + hs, y - hs), c(x + hs, y + hs), d(x - hs, y + hs);
    quad4(a, b, c, d, color, blend, xf);
}

static void circleImpl(float cx, float cy, float radius, unsigned int color,
                  unsigned short blend, int segments, const sMAT33 *xf) {
    if (radius <= 0.0f) return;
    int n = segments > 0 ? segments : autoSegs(radius, 360.0f);
    sVEC2 c; c.x = cx; c.y = cy;
    sVEC2 prev = polar(cx, cy, radius, 0.0f);
    for (int i = 1; i <= n; ++i) {
        sVEC2 cur = polar(cx, cy, radius, 360.0f * i / n);
        tri(c, prev, cur, color, blend, xf);
        prev = cur;
    }
}

static void ringImpl(float cx, float cy, float innerR, float outerR, unsigned int color,
                unsigned short blend, int segments, const sMAT33 *xf) {
    if (outerR <= 0.0f || outerR <= innerR) return;
    if (innerR < 0.0f) innerR = 0.0f;
    int n = segments > 0 ? segments : autoSegs(outerR, 360.0f);
    for (int i = 0; i < n; ++i) {
        float a0 = 360.0f * i / n, a1 = 360.0f * (i + 1) / n;
        quad4(polar(cx, cy, innerR, a0), polar(cx, cy, outerR, a0),
              polar(cx, cy, outerR, a1), polar(cx, cy, innerR, a1), color, blend, xf);
    }
}

static void arcImpl(float cx, float cy, float radius, float startDeg, float endDeg,
               float width, unsigned int color, unsigned short blend, int segments, const sMAT33 *xf) {
    if (radius <= 0.0f || width <= 0.0f) return;
    float sweep = endDeg - startDeg;
    if (fabsf(sweep) < 1e-6f) return;
    float innerR = radius - width * 0.5f, outerR = radius + width * 0.5f;
    if (innerR < 0.0f) innerR = 0.0f;
    int n = segments > 0 ? segments : autoSegs(outerR, sweep);
    for (int i = 0; i < n; ++i) {
        float a0 = startDeg + sweep * i / n, a1 = startDeg + sweep * (i + 1) / n;
        quad4(polar(cx, cy, innerR, a0), polar(cx, cy, outerR, a0),
              polar(cx, cy, outerR, a1), polar(cx, cy, innerR, a1), color, blend, xf);
    }
}

static void polygonImpl(const sVEC2 *pts, int count, unsigned int color, unsigned short blend, const sMAT33 *xf) {
    if (!pts || count < 3) return;
    if (count == 3) { tri(pts[0], pts[1], pts[2], color, blend, xf); return; }
    // 耳切（简单多边形，无孔洞；O(n²)，顶点量级为 UI/图表规模）。
    float area2 = 0.0f;
    for (int i = 0; i < count; ++i) {
        const sVEC2 &a = pts[i]; const sVEC2 &b = pts[(i + 1) % count];
        area2 += a.x * b.y - b.x * a.y;
    }
    if (fabsf(area2) < 1e-9f) return; // 退化（零面积）
    bool ccw = area2 > 0.0f;
    std::vector<int> idx((size_t)count);
    for (int i = 0; i < count; ++i) idx[(size_t)i] = i;
    int guard = count * count + 8;
    while (idx.size() > 3 && guard-- > 0) {
        bool cut = false;
        size_t m = idx.size();
        for (size_t i = 0; i < m; ++i) {
            int a = idx[(i + m - 1) % m], b = idx[i], c = idx[(i + 1) % m];
            float cr = cross2(pts[a], pts[b], pts[c]);
            if (ccw ? cr <= 1e-9f : cr >= -1e-9f) continue; // 凹角/共线跳过
            bool contains = false;
            for (size_t k = 0; k < m; ++k) {
                int j = idx[k];
                if (j == a || j == b || j == c) continue;
                float d1 = cross2(pts[a], pts[b], pts[j]);
                float d2 = cross2(pts[b], pts[c], pts[j]);
                float d3 = cross2(pts[c], pts[a], pts[j]);
                bool neg = (d1 < 0) || (d2 < 0) || (d3 < 0);
                bool pos = (d1 > 0) || (d2 > 0) || (d3 > 0);
                if (!(neg && pos)) { contains = true; break; }
            }
            if (contains) continue;
            tri(pts[a], pts[b], pts[c], color, blend, xf);
            idx.erase(idx.begin() + (long)i);
            cut = true;
            break;
        }
        if (!cut) break; // 数值退化兜底：剩余部分放弃（如实登记，不静默画错）
    }
    if (idx.size() == 3) tri(pts[idx[0]], pts[idx[1]], pts[idx[2]], color, blend, xf);
}

static void roundRectImpl(float x, float y, float w, float h, float radius,
                     unsigned int color, unsigned short blend, const sMAT33 *xf) {
    if (w <= 0.0f || h <= 0.0f) return;
    float r = radius;
    float maxR = (w < h ? w : h) * 0.5f;
    if (r > maxR) r = maxR;
    if (r <= 0.5f) {
        if(!xf) ImageDraw(0, (int)x, (int)y, (int)w, (int)h, color, 0, blend);
        else quad4(sVEC2(x, y), sVEC2(x + w, y), sVEC2(x + w, y + h), sVEC2(x, y + h), color, blend, xf);
        return;
    }
    // 中心 + 左右边矩形（xf 时走变换 quad，无 xf 保持旧 ImageDraw 路径逐位不变）
    if(!xf) {
        ImageDraw(0, (int)(x + r), (int)y, (int)(w - 2 * r), (int)h, color, 0, blend);
        ImageDraw(0, (int)x, (int)(y + r), (int)r, (int)(h - 2 * r), color, 0, blend);
        ImageDraw(0, (int)(x + w - r), (int)(y + r), (int)r, (int)(h - 2 * r), color, 0, blend);
    } else {
        quad4(sVEC2(x + r, y), sVEC2(x + w - r, y), sVEC2(x + w - r, y + h), sVEC2(x + r, y + h), color, blend, xf);
        quad4(sVEC2(x, y + r), sVEC2(x + r, y + r), sVEC2(x + r, y + h - r), sVEC2(x, y + h - r), color, blend, xf);
        quad4(sVEC2(x + w - r, y + r), sVEC2(x + w, y + r), sVEC2(x + w, y + h - r), sVEC2(x + w - r, y + h - r), color, blend, xf);
    }
    // 四角 90° 扇形
    const float cx[4] = {x + r, x + w - r, x + w - r, x + r};
    const float cy[4] = {y + r, y + r, y + h - r, y + h - r};
    const float a0[4] = {180.0f, 270.0f, 0.0f, 90.0f};
    int n = autoSegs(r, 90.0f);
    for (int k = 0; k < 4; ++k) {
        sVEC2 c; c.x = cx[k]; c.y = cy[k];
        sVEC2 prev = polar(cx[k], cy[k], r, a0[k]);
        for (int i = 1; i <= n; ++i) {
            sVEC2 cur = polar(cx[k], cy[k], r, a0[k] + 90.0f * i / n);
            tri(c, prev, cur, color, blend, xf);
            prev = cur;
        }
    }
}

namespace {

inline void bezSeg(const sVEC2 &a, const sVEC2 &b, float width,
                   unsigned int color, unsigned short blend, const sMAT33 *xf) {
    int lw = (int)(width > 1.0f ? width : 1.0f);
    sVEC2 pa = xfPoint(xf, a), pb = xfPoint(xf, b);
    Draw2DLine(0, (int)pa.x, (int)pa.y, (int)pb.x, (int)pb.y, lw, 0.5f, color, 0, blend);
}
inline float distToLine(const sVEC2 &p, const sVEC2 &a, const sVEC2 &b) {
    float dx = b.x - a.x, dy = b.y - a.y;
    float len2 = dx * dx + dy * dy;
    if (len2 < 1e-9f) { float ex = p.x - a.x, ey = p.y - a.y; return sqrtf(ex * ex + ey * ey); }
    return fabsf((p.x - a.x) * dy - (p.y - a.y) * dx) / sqrtf(len2);
}
// de Casteljau 自适应细分：控制点离弦 < 0.5px 即直段化（深度上限 12 防退化输入死递归）。
void subBez(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2, const sVEC2 &p3,
            float width, unsigned int color, unsigned short blend, int depth, const sMAT33 *xf) {
    if (depth >= 12 ||
        (distToLine(p1, p0, p3) < 0.5f && distToLine(p2, p0, p3) < 0.5f)) {
        bezSeg(p0, p3, width, color, blend, xf);
        return;
    }
    sVEC2 m01, m12, m23, m012, m123, mid;
    m01.x = (p0.x + p1.x) * 0.5f; m01.y = (p0.y + p1.y) * 0.5f;
    m12.x = (p1.x + p2.x) * 0.5f; m12.y = (p1.y + p2.y) * 0.5f;
    m23.x = (p2.x + p3.x) * 0.5f; m23.y = (p2.y + p3.y) * 0.5f;
    m012.x = (m01.x + m12.x) * 0.5f; m012.y = (m01.y + m12.y) * 0.5f;
    m123.x = (m12.x + m23.x) * 0.5f; m123.y = (m12.y + m23.y) * 0.5f;
    mid.x = (m012.x + m123.x) * 0.5f; mid.y = (m012.y + m123.y) * 0.5f;
    subBez(p0, m01, m012, mid, width, color, blend, depth + 1, xf);
    subBez(mid, m123, m23, p3, width, color, blend, depth + 1, xf);
}

} // namespace

static void bezierImpl(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2, const sVEC2 &p3,
                  float width, unsigned int color, unsigned short blend, const sMAT33 *xf) {
    subBez(p0, p1, p2, p3, width, color, blend, 0, xf);
}

static void bezierQuadImpl(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2,
                      float width, unsigned int color, unsigned short blend, const sMAT33 *xf) {
    // 二次升三次：c1 = p0 + 2/3(p1-p0)，c2 = p2 + 2/3(p1-p2)
    sVEC2 c1, c2;
    c1.x = p0.x + (p1.x - p0.x) * (2.0f / 3.0f); c1.y = p0.y + (p1.y - p0.y) * (2.0f / 3.0f);
    c2.x = p2.x + (p1.x - p2.x) * (2.0f / 3.0f); c2.y = p2.y + (p1.y - p2.y) * (2.0f / 3.0f);
    subBez(p0, c1, c2, p2, width, color, blend, 0, xf);
}

// ── 公共入口：旧签名转发（符号不变）+ P2 xf 重载（Q5 传值）──
void Draw2DPoint(float x, float y, float size, unsigned int color, unsigned short blend) { pointImpl(x, y, size, color, blend, nullptr); }
void Draw2DPoint(float x, float y, float size, unsigned int color, unsigned short blend, const sMAT33 *xf) { pointImpl(x, y, size, color, blend, xf); }
void Draw2DCircle(float cx, float cy, float radius, unsigned int color, unsigned short blend, int segments) { circleImpl(cx, cy, radius, color, blend, segments, nullptr); }
void Draw2DCircle(float cx, float cy, float radius, unsigned int color, unsigned short blend, int segments, const sMAT33 *xf) { circleImpl(cx, cy, radius, color, blend, segments, xf); }
void Draw2DRing(float cx, float cy, float innerR, float outerR, unsigned int color, unsigned short blend, int segments) { ringImpl(cx, cy, innerR, outerR, color, blend, segments, nullptr); }
void Draw2DRing(float cx, float cy, float innerR, float outerR, unsigned int color, unsigned short blend, int segments, const sMAT33 *xf) { ringImpl(cx, cy, innerR, outerR, color, blend, segments, xf); }
void Draw2DArc(float cx, float cy, float radius, float startDeg, float endDeg, float width, unsigned int color, unsigned short blend, int segments) { arcImpl(cx, cy, radius, startDeg, endDeg, width, color, blend, segments, nullptr); }
void Draw2DArc(float cx, float cy, float radius, float startDeg, float endDeg, float width, unsigned int color, unsigned short blend, int segments, const sMAT33 *xf) { arcImpl(cx, cy, radius, startDeg, endDeg, width, color, blend, segments, xf); }
void Draw2DPolygon(const sVEC2 *pts, int count, unsigned int color, unsigned short blend) { polygonImpl(pts, count, color, blend, nullptr); }
void Draw2DPolygon(const sVEC2 *pts, int count, unsigned int color, unsigned short blend, const sMAT33 *xf) { polygonImpl(pts, count, color, blend, xf); }
void Draw2DRoundRect(float x, float y, float w, float h, float radius, unsigned int color, unsigned short blend) { roundRectImpl(x, y, w, h, radius, color, blend, nullptr); }
void Draw2DRoundRect(float x, float y, float w, float h, float radius, unsigned int color, unsigned short blend, const sMAT33 *xf) { roundRectImpl(x, y, w, h, radius, color, blend, xf); }
void Draw2DBezier(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2, const sVEC2 &p3, float width, unsigned int color, unsigned short blend) { bezierImpl(p0, p1, p2, p3, width, color, blend, nullptr); }
void Draw2DBezier(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2, const sVEC2 &p3, float width, unsigned int color, unsigned short blend, const sMAT33 *xf) { bezierImpl(p0, p1, p2, p3, width, color, blend, xf); }
void Draw2DBezierQuad(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2, float width, unsigned int color, unsigned short blend) { bezierQuadImpl(p0, p1, p2, width, color, blend, nullptr); }
void Draw2DBezierQuad(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2, float width, unsigned int color, unsigned short blend, const sMAT33 *xf) { bezierQuadImpl(p0, p1, p2, width, color, blend, xf); }

} // namespace GNg
