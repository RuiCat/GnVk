// GN_CanvasStroke.cpp — 画布路径描边（canvas-c0-c7 C2，L2）。
//
// CanvasStroke(path)：细分轮廓 → 端点 CPU 过当前状态矩阵到屏幕空间（Draw2DLine 无 xf
// 重载，M-engine-context-17 口径）→ 垂直 quad 展开（Draw2DLine 手法，GN_2D.cpp:520）+
// join 补几何（miter/round/bevel）+ cap 补几何（butt/round/square），全 9 组合。
// 线宽=屏幕像素，不随矩阵缩放（GN_2Ddraw.h:92 口径）；float 半宽展开（不做 Draw2DLine
// 的 int 宽取整）。全部走 ImageDraw4P 浮点重载进既有批，零 GN_Vk 直引、零新增后端路径。
// 边界如实登记：①join 内侧相邻 quad 重叠，globalAlpha<1 时重叠区 double-blend（库 P1
// 贝塞尔描边 bezSeg 同口径；不透明色无影响）；②180° 反转 join：round 画整盘、miter/bevel
// 无补几何；③单点轮廓仅 round cap 画点（butt/square no-op）；④非法 cap/join 值分别按
// butt/miter 处理；⑤miterLimit=10（canvas 默认），超限退 bevel。
#include "GN_Canvas.h"
#include "GN_2Ddraw.h" // ImageDraw4P 浮点重载（P1 批入口）
#include "GN_File.h"   // GN_LogErr

#include <cmath>
#include <vector>

namespace GNg {

namespace {

constexpr float STROKE_PI = 3.14159265f;
constexpr float STROKE_MITER_LIMIT = 10.0f; // canvas 默认 miterLimit

// 2D 批管线背面剔除：正 shoelace（数学 CCW）为正面（库 Draw2DLine/ImageDraw4P 同口径）；
// 负绕向几何统一翻转后再进批，否则被剔除（左转 join/末端 cap/段 quad 方向随几何变化）。
inline void strokeQuad(const sVEC2 &a, const sVEC2 &b, const sVEC2 &c, const sVEC2 &d,
                       unsigned int color, unsigned short blend) {
    const float cr = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    float vt[8];
    if (cr >= 0.0f) {
        vt[0] = a.x; vt[1] = a.y; vt[2] = b.x; vt[3] = b.y;
        vt[4] = c.x; vt[5] = c.y; vt[6] = d.x; vt[7] = d.y;
    } else {
        vt[0] = a.x; vt[1] = a.y; vt[2] = d.x; vt[3] = d.y;
        vt[4] = c.x; vt[5] = c.y; vt[6] = b.x; vt[7] = b.y;
    }
    ImageDraw4P(nullptr, vt, color, 0, blend, 0.0f, 0.0f, 1.0f, 1.0f);
}
inline void strokeTri(const sVEC2 &a, const sVEC2 &b, const sVEC2 &c,
                      unsigned int color, unsigned short blend) {
    const float cr = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    const sVEC2 &p = cr >= 0.0f ? b : c;
    const sVEC2 &q = cr >= 0.0f ? c : b;
    float vt[8] = {a.x, a.y, p.x, p.y, q.x, q.y, q.x, q.y}; // 退化 quad（库 tri 手法）
    ImageDraw4P(nullptr, vt, color, 0, blend, 0.0f, 0.0f, 1.0f, 1.0f);
}
// 三角扇（round cap/join/单点盘）：段数=ceil(|sweep|/(π/16))，钳制 [2,64]。
void strokeFan(const sVEC2 &c, float r, float a0, float sweep,
               unsigned int color, unsigned short blend) {
    if (r <= 0.0f || fabsf(sweep) < 1e-6f) return;
    int segs = (int)ceilf(fabsf(sweep) / (STROKE_PI / 16.0f));
    if (segs < 2) segs = 2;
    if (segs > 64) segs = 64;
    const float step = sweep / (float)segs;
    sVEC2 prev(c.x + r * cosf(a0), c.y + r * sinf(a0));
    for (int i = 1; i <= segs; ++i) {
        const float a = a0 + step * (float)i;
        const sVEC2 cur(c.x + r * cosf(a), c.y + r * sinf(a));
        strokeTri(c, prev, cur, color, blend);
        prev = cur;
    }
}
// 半盘端帽：从法线角扫 π 到 -法线，方向取外朝向 out。
void strokeRoundCap(const sVEC2 &p, const sVEC2 &nor, const sVEC2 &out, float hw,
                    unsigned int color, unsigned short blend) {
    const float a0 = atan2f(nor.y, nor.x);
    const float cr = nor.x * out.y - nor.y * out.x;
    strokeFan(p, hw, a0, cr > 0.0f ? STROKE_PI : -STROKE_PI, color, blend);
}
// 方形端帽：沿外朝向延伸 hw 的矩形（宽 2hw）。
void strokeSquareCap(const sVEC2 &p, const sVEC2 &nor, const sVEC2 &out, float hw,
                     unsigned int color, unsigned short blend) {
    const sVEC2 off(nor.x * hw, nor.y * hw), ext(out.x * hw, out.y * hw);
    strokeQuad(p - off, p + off, p + off + ext, p - off + ext, color, blend);
}

// 单轮廓展开：段 quad + join（外角侧 side=cross>0?-1:+1）+ cap（开放轮廓两端）。
void strokeContour(const std::vector<sVEC2> &pts, bool closed, float hw,
                   unsigned char cap, unsigned char join, unsigned int color, unsigned short blend) {
    const int n = (int)pts.size();
    if (n == 0) return;
    if (n == 1) {
        if (!closed && cap == 1) strokeFan(pts[0], hw, 0.0f, 2.0f * STROKE_PI, color, blend);
        return;
    }
    const int segCount = closed ? n : n - 1;
    std::vector<sVEC2> dir(segCount), nor(segCount);
    for (int i = 0; i < segCount; ++i) {
        const sVEC2 &a = pts[i];
        const sVEC2 &b = pts[(i + 1) % n];
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float len = sqrtf(dx * dx + dy * dy); // dedupe 保证 len>=1e-6
        dir[i] = sVEC2(dx / len, dy / len);
        nor[i] = sVEC2(-dir[i].y, dir[i].x);
    }
    // 粗线段垂直 quad（居中，屏幕像素宽）
    for (int i = 0; i < segCount; ++i) {
        const sVEC2 &a = pts[i];
        const sVEC2 &b = pts[(i + 1) % n];
        const sVEC2 off(nor[i].x * hw, nor[i].y * hw);
        strokeQuad(a - off, a + off, b + off, b - off, color, blend);
    }
    // join：开放轮廓内顶点 1..n-2；闭合轮廓全部顶点（含回绕）
    const int joinCount = closed ? n : n - 2;
    for (int k = 0; k < joinCount; ++k) {
        const int j = closed ? k : k + 1;
        const int pi = (j - 1 + segCount) % segCount;
        const int ni = j % segCount;
        const sVEC2 &v = pts[j];
        const float cross = dir[pi].x * dir[ni].y - dir[pi].y * dir[ni].x;
        const float dot = dir[pi].x * dir[ni].x + dir[pi].y * dir[ni].y;
        if (fabsf(cross) < 1e-6f) {
            if (dot < 0.0f && join == 1) strokeFan(v, hw, 0.0f, 2.0f * STROKE_PI, color, blend);
            continue; // 共线：quad 自然相接；180° 反转见头注边界②
        }
        const float side = cross > 0.0f ? -1.0f : 1.0f; // 外角侧
        const sVEC2 np(nor[pi].x * side * hw, nor[pi].y * side * hw);
        const sVEC2 nn(nor[ni].x * side * hw, nor[ni].y * side * hw);
        if (join == 2) {
            strokeTri(v, v + np, v + nn, color, blend); // bevel
        } else if (join == 1) {
            strokeFan(v, hw, atan2f(np.y, np.x), atan2f(cross, dot), color, blend); // round
        } else {
            // miter：偏移线交点；超 miterLimit 退 bevel
            const float mx = np.x + nn.x, my = np.y + nn.y;
            const float ml = sqrtf(mx * mx + my * my);
            float len = 0.0f;
            if (ml > 1e-9f) {
                const float cosHalf = (mx / ml) * (np.x / hw) + (my / ml) * (np.y / hw);
                if (cosHalf > 1e-6f) len = hw / cosHalf;
            }
            if (len <= 0.0f || len > STROKE_MITER_LIMIT * hw) {
                strokeTri(v, v + np, v + nn, color, blend);
            } else {
                const sVEC2 tip(v.x + mx / ml * len, v.y + my / ml * len);
                strokeQuad(v, v + np, tip, v + nn, color, blend);
            }
        }
    }
    // cap（仅开放轮廓；butt 无补几何）
    if (!closed) {
        if (cap == 2) {
            strokeSquareCap(pts[0], nor[0], sVEC2(-dir[0].x, -dir[0].y), hw, color, blend);
            strokeSquareCap(pts[n - 1], nor[segCount - 1], dir[segCount - 1], hw, color, blend);
        } else if (cap == 1) {
            strokeRoundCap(pts[0], nor[0], sVEC2(-dir[0].x, -dir[0].y), hw, color, blend);
            strokeRoundCap(pts[n - 1], nor[segCount - 1], dir[segCount - 1], hw, color, blend);
        }
    }
}

} // namespace

void cCANVAS2D::CanvasSetStrokeColor(unsigned int color) {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasSetStrokeColor: 画布未活跃");
        return;
    }
    aState.aStrokeColor = color; // 消费 C0 预留字段（C3 接 sCANVAS_STYLE）
}

void cCANVAS2D::CanvasStroke(const cPATH2D &path) {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasStroke: 画布未活跃（先 CanvasBegin）");
        return;
    }
    const float lw = aState.aLineWidth;
    if (!(lw > 0.0f)) return; // <=0/NaN no-op（C1 设值口径）
    std::vector<cPATH2D::sFLAT_CONTOUR> flat;
    path.PathFlatten(flat);
    const unsigned int color = canvasFoldAlpha(aState.aStrokeColor, aState.aGlobalAlpha);
    const float hw = lw * 0.5f;
    for (const cPATH2D::sFLAT_CONTOUR &f : flat) {
        // 端点 CPU 过矩阵到屏幕空间后展开 → 线宽屏幕像素不随矩阵缩放
        std::vector<sVEC2> pts;
        for (const sVEC2 &p : f.aPts) {
            sVEC2 q;
            M33TransformCoord(&q, &p, &aState.aTransform);
            if (!pts.empty()) {
                const float dx = q.x - pts.back().x, dy = q.y - pts.back().y;
                if (dx * dx + dy * dy < 1e-12f) continue; // 连续重复去除（退化守卫）
            }
            pts.push_back(q);
        }
        if (f.aClosed && pts.size() > 1) {
            const float dx = pts.front().x - pts.back().x, dy = pts.front().y - pts.back().y;
            if (dx * dx + dy * dy < 1e-12f) pts.pop_back(); // 回绕重复点（闭合边隐含）
        }
        strokeContour(pts, f.aClosed, hw, aState.aLineCap, aState.aLineJoin, color, aState.aBlend);
    }
}

} // namespace GNg