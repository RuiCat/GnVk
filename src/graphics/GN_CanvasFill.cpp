// GN_CanvasFill.cpp — 画布路径填充（canvas-c0-c7 C2，L2；U3=画布侧带孔耳切）。
//
// CanvasFill(path,rule)：细分轮廓（路径空间）→ 包含树分组（nonzero 绕数 / evenodd 奇偶）
// → 无孔轮廓消费库 P1 Draw2DPolygon（GN_2Ddraw.h:84，xf 传值）；有孔轮廓走 bridge edges
// 耳切（mapbox earcut 公开算法 ISC 的 C++ 移植，库 GN_2Dprims.cpp polygonImpl 耳切思路扩展；
// z-order 加速省略，UI 规模 O(n²) 与库同量级）→ 三角形退化 quad 进既有批（ImageDraw4P+xf）。
// 分组不变量：root 的孔=全部直接子轮廓；子轮廓自身为 root（岛）时另行绘制 → 每点至多覆盖
// 一次（半透明无 double-blend）。边界如实登记：①部分重叠轮廓的 evenodd XOR 需排列拆分，
// 本批按并集填充（nonzero 部分重叠=并集，语义正确）；②包含判定=全顶点射线法，轮廓共享边/
// 触点可能误判（mapbox 同样假设良态输入）；③细分在路径空间（0.5px 弦距），大缩放矩阵下曲线
// 误差随缩放放大（库 P2 xf 同口径）。零 GN_Vk 直引、零新增后端路径。
#include "GN_Canvas.h"
#include "GN_2Ddraw.h" // Draw2DPolygon / ImageDraw4P xf 重载（P1/P2）
#include "GN_File.h"   // GN_LogErr

#include <algorithm>
#include <cmath>
#include <vector>

namespace GNg {

namespace {

// ── U3：mapbox earcut（ISC 公开算法）索引链表移植，孔洞桥接扩展 ──────────────

struct sEAR_NODE {
    int aI;         // 顶点索引（组顶点数组）
    float aX, aY;
    int aPrev, aNext;
    bool aSteiner;  // 桥接复制点
};

// mapbox area 口径：CCW 凸角为负（isEar 判凸用）。
inline float earArea(const std::vector<sEAR_NODE> &n, int a, int b, int c) {
    return (n[b].aY - n[a].aY) * (n[c].aX - n[b].aX) - (n[b].aX - n[a].aX) * (n[c].aY - n[b].aY);
}
inline int earSign(float v) { return v > 0.0f ? 1 : (v < 0.0f ? -1 : 0); }
inline bool earEquals(const std::vector<sEAR_NODE> &n, int a, int b) {
    return n[a].aX == n[b].aX && n[a].aY == n[b].aY;
}
inline bool earPointInTriangle(float ax, float ay, float bx, float by,
                               float cx, float cy, float px, float py) {
    return (cx - px) * (ay - py) - (ax - px) * (cy - py) >= 0.0f &&
           (ax - px) * (by - py) - (bx - px) * (ay - py) >= 0.0f &&
           (bx - px) * (cy - py) - (cx - px) * (by - py) >= 0.0f;
}
inline bool earIntersects(const std::vector<sEAR_NODE> &n, int a, int b, int c, int d) {
    if (earEquals(n, a, b) || earEquals(n, c, d)) return false;
    return earSign(earArea(n, a, b, c)) != earSign(earArea(n, a, b, d)) &&
           earSign(earArea(n, c, d, a)) != earSign(earArea(n, c, d, b));
}
void earRemove(std::vector<sEAR_NODE> &n, int i) {
    n[n[i].aPrev].aNext = n[i].aNext;
    n[n[i].aNext].aPrev = n[i].aPrev;
}
int earInsert(std::vector<sEAR_NODE> &n, int i, float x, float y, int last) {
    sEAR_NODE node;
    node.aI = i; node.aX = x; node.aY = y; node.aSteiner = false;
    const int idx = (int)n.size();
    if (last < 0) { node.aPrev = idx; node.aNext = idx; }
    else {
        node.aPrev = last;
        node.aNext = n[last].aNext;
        n[last].aNext = idx;
        n[node.aNext].aPrev = idx;
    }
    n.push_back(node);
    return idx;
}
// 建环：clockwise=true 要求 shoelace 正（外环 CCW），false 负（孔 CW）；不符则反向插入。
int earBuildRing(const std::vector<sVEC2> &pts, int base, bool clockwise, std::vector<sEAR_NODE> &n) {
    const int count = (int)pts.size();
    float a2 = 0.0f;
    for (int i = 0; i < count; ++i) {
        const sVEC2 &p = pts[i];
        const sVEC2 &q = pts[(i + 1) % count];
        a2 += p.x * q.y - q.x * p.y;
    }
    const bool forward = (a2 > 0.0f) == clockwise;
    int last = -1;
    for (int k = 0; k < count; ++k) {
        const int i = forward ? k : count - 1 - k;
        last = earInsert(n, base + i, pts[i].x, pts[i].y, last);
    }
    if (last >= 0 && earEquals(n, last, n[last].aNext)) {
        earRemove(n, last);
        last = n[last].aNext;
    }
    return last;
}
// 滤重复/共线点（mapbox filterPoints）。
int earFilter(std::vector<sEAR_NODE> &n, int start, int end) {
    if (start < 0) return start;
    if (end < 0) end = start;
    int p = start;
    bool again;
    do {
        again = false;
        if (!n[p].aSteiner && (earEquals(n, p, n[p].aNext) || earArea(n, n[p].aPrev, p, n[p].aNext) == 0.0f)) {
            earRemove(n, p);
            p = n[p].aPrev;
            end = p;
            if (p == n[p].aNext) break;
            again = true;
        } else p = n[p].aNext;
    } while (again || p != end);
    return end;
}
inline bool earLocallyInside(const std::vector<sEAR_NODE> &n, int a, int b) {
    return earArea(n, n[a].aPrev, a, n[a].aNext) < 0.0f
        ? earArea(n, a, b, n[a].aNext) >= 0.0f && earArea(n, a, n[a].aPrev, b) >= 0.0f
        : earArea(n, a, b, n[a].aPrev) < 0.0f || earArea(n, a, n[a].aNext, b) < 0.0f;
}
bool earIsEar(const std::vector<sEAR_NODE> &n, int ear) {
    const int a = n[ear].aPrev, b = ear, c = n[ear].aNext;
    if (earArea(n, a, b, c) >= 0.0f) return false; // 凹角
    int p = n[c].aNext;
    while (p != a) {
        if (earPointInTriangle(n[a].aX, n[a].aY, n[b].aX, n[b].aY, n[c].aX, n[c].aY, n[p].aX, n[p].aY) &&
            earArea(n, n[p].aPrev, p, n[p].aNext) >= 0.0f) return false;
        p = n[p].aNext;
    }
    return true;
}
bool earMiddleInside(const std::vector<sEAR_NODE> &n, int a, int b) {
    int p = a;
    bool inside = false;
    const float px = (n[a].aX + n[b].aX) * 0.5f, py = (n[a].aY + n[b].aY) * 0.5f;
    do {
        const int nx = n[p].aNext;
        if (((n[p].aY > py) != (n[nx].aY > py)) && n[nx].aY != n[p].aY &&
            px < (n[nx].aX - n[p].aX) * (py - n[p].aY) / (n[nx].aY - n[p].aY) + n[p].aX) inside = !inside;
        p = nx;
    } while (p != a);
    return inside;
}
bool earIntersectsPolygon(const std::vector<sEAR_NODE> &n, int a, int b) {
    int p = a;
    do {
        const int nx = n[p].aNext;
        if (n[p].aI != n[a].aI && n[nx].aI != n[a].aI && n[p].aI != n[b].aI && n[nx].aI != n[b].aI &&
            earIntersects(n, p, nx, a, b)) return true;
        p = nx;
    } while (p != a);
    return false;
}
inline bool earValidDiagonal(const std::vector<sEAR_NODE> &n, int a, int b) {
    return n[n[a].aNext].aI != n[b].aI && n[n[a].aPrev].aI != n[b].aI &&
           !earIntersectsPolygon(n, a, b) &&
           earLocallyInside(n, a, b) && earLocallyInside(n, b, a) && earMiddleInside(n, a, b) &&
           (earArea(n, n[a].aPrev, a, n[a].aNext) < 0.0f || earArea(n, n[b].aPrev, b, n[b].aNext) < 0.0f);
}
// 桥接分裂（mapbox splitPolygon）：a→b 直连，复制点 a2/b2 成另一侧环；返回 b2。
int earSplitPolygon(std::vector<sEAR_NODE> &n, int a, int b) {
    sEAR_NODE a2 = n[a], b2 = n[b];
    a2.aSteiner = true;
    b2.aSteiner = true;
    const int ai = (int)n.size();
    n.push_back(a2);
    const int bi = (int)n.size();
    n.push_back(b2);
    const int an = n[a].aNext, bp = n[b].aPrev;
    n[a].aNext = b; n[b].aPrev = a;
    n[ai].aNext = an; n[an].aPrev = ai;
    n[bi].aNext = ai; n[ai].aPrev = bi;
    n[bp].aNext = bi; n[bi].aPrev = bp;
    return bi;
}
int earLeftmost(const std::vector<sEAR_NODE> &n, int start) {
    int p = start, left = start;
    do {
        if (n[p].aX < n[left].aX || (n[p].aX == n[left].aX && n[p].aY < n[left].aY)) left = p;
        p = n[p].aNext;
    } while (p != start);
    return left;
}
// 孔桥接点搜索（mapbox findHoleBridge）：孔最左点向左射线找外环最近交边，
// 再在三角域内选局部可见、张角最小的顶点。
int earFindHoleBridge(const std::vector<sEAR_NODE> &n, int hole, int outerNode) {
    const float hx = n[hole].aX, hy = n[hole].aY;
    float qx = -1e30f;
    int m = -1, p = outerNode;
    do {
        const int nx = n[p].aNext;
        if (hy <= n[p].aY && hy >= n[nx].aY && n[nx].aY != n[p].aY) {
            const float x = n[p].aX + (hy - n[p].aY) * (n[nx].aX - n[p].aX) / (n[nx].aY - n[p].aY);
            if (x <= hx && x > qx) {
                qx = x;
                m = n[p].aX < n[nx].aX ? p : nx;
                if (x == hx) return m; // 孔触外环边：取左端点
            }
        }
        p = nx;
    } while (p != outerNode);
    if (m < 0) return -1;
    const int stop = m;
    const float mx = n[m].aX, my = n[m].aY;
    float tanMin = 1e30f;
    p = m;
    do {
        if (hx >= n[p].aX && n[p].aX >= mx && hx != n[p].aX &&
            earPointInTriangle(hy < my ? hx : qx, hy, mx, my, hy < my ? qx : hx, hy, n[p].aX, n[p].aY)) {
            const float tan = fabsf(hy - n[p].aY) / (hx - n[p].aX);
            if (earLocallyInside(n, p, hole) && (tan < tanMin || (tan == tanMin && n[p].aX > n[m].aX))) {
                m = p;
                tanMin = tan;
            }
        }
        p = n[p].aNext;
    } while (p != stop);
    return m;
}
int earEliminateHole(std::vector<sEAR_NODE> &n, int hole, int outerNode) {
    const int bridge = earFindHoleBridge(n, hole, outerNode);
    if (bridge < 0) return outerNode;
    const int rev = earSplitPolygon(n, bridge, hole);
    earFilter(n, rev, n[rev].aNext);
    return earFilter(n, bridge, n[bridge].aNext);
}
void earcutLinked(std::vector<sEAR_NODE> &n, int ear, std::vector<int> &tris, int pass);
// 局部相交治愈（mapbox cureLocalIntersections，pass 1）。
int earCure(std::vector<sEAR_NODE> &n, int start, std::vector<int> &tris) {
    int p = start;
    do {
        const int a = n[p].aPrev, b = n[n[p].aNext].aNext;
        if (!earEquals(n, a, b) && earIntersects(n, a, p, n[p].aNext, b) &&
            earLocallyInside(n, a, b) && earLocallyInside(n, b, a)) {
            tris.push_back(n[a].aI);
            tris.push_back(n[p].aI);
            tris.push_back(n[b].aI);
            earRemove(n, p);
            earRemove(n, n[p].aNext);
            p = b;
            start = b;
        }
        p = n[p].aNext;
    } while (p != start);
    return earFilter(n, p, -1);
}
// 对角线分裂兜底（mapbox splitEarcut，pass 2）。
void earSplitEarcut(std::vector<sEAR_NODE> &n, int start, std::vector<int> &tris) {
    int a = start;
    do {
        int b = n[n[a].aNext].aNext;
        while (b != n[a].aPrev) {
            if (n[a].aI != n[b].aI && earValidDiagonal(n, a, b)) {
                int c = earSplitPolygon(n, a, b);
                a = earFilter(n, a, n[a].aNext);
                c = earFilter(n, c, n[c].aNext);
                earcutLinked(n, a, tris, 0);
                earcutLinked(n, c, tris, 0);
                return;
            }
            b = n[b].aNext;
        }
        a = n[a].aNext;
    } while (a != start);
}
// 主耳切循环（mapbox earcutLinked，无 z-order；guard 防数值退化死循环，库同旨）。
void earcutLinked(std::vector<sEAR_NODE> &n, int ear, std::vector<int> &tris, int pass) {
    if (ear < 0) return;
    int stop = ear;
    int guard = (int)n.size() * (int)n.size() + 8;
    while (n[ear].aPrev != n[ear].aNext && guard-- > 0) {
        const int prev = n[ear].aPrev, next = n[ear].aNext;
        if (earIsEar(n, ear)) {
            tris.push_back(n[prev].aI);
            tris.push_back(n[ear].aI);
            tris.push_back(n[next].aI);
            earRemove(n, ear);
            ear = n[next].aNext;
            stop = ear;
            continue;
        }
        ear = next;
        if (ear == stop) {
            if (pass == 0) earcutLinked(n, earFilter(n, ear, -1), tris, 1);
            else if (pass == 1) earcutLinked(n, earCure(n, earFilter(n, ear, -1), tris), tris, 2);
            else if (pass == 2) earSplitEarcut(n, ear, tris);
            break;
        }
    }
}

// ── 包含树分组（nonzero 绕数 / evenodd 奇偶）──────────────────────────────

struct sFILL_CONTOUR {
    int aIdx;     // flat 索引
    float aArea2; // shoelace 有向面积×2
    int aParent;  // 最小面积完全包含者（-1 无）
    int aWinding; // nonzero 绕数（dir+父链）
    int aDepth;   // 包含深度
};

bool fillPointInPoly(const std::vector<sVEC2> &poly, const sVEC2 &p) {
    bool inside = false;
    const int count = (int)poly.size();
    for (int i = 0, j = count - 1; i < count; j = i++) {
        const sVEC2 &a = poly[i];
        const sVEC2 &b = poly[j];
        if (((a.y > p.y) != (b.y > p.y)) &&
            p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) inside = !inside;
    }
    return inside;
}
bool fillContains(const std::vector<sVEC2> &outer, const std::vector<sVEC2> &inner) {
    for (const sVEC2 &p : inner) {
        if (!fillPointInPoly(outer, p)) return false;
    }
    return true;
}

} // namespace

void cCANVAS2D::CanvasSetFillColor(unsigned int color) {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasSetFillColor: 画布未活跃");
        return;
    }
    aState.aFillColor = color; // 消费 C0 预留字段（C3 接 sCANVAS_STYLE）
}

void cCANVAS2D::CanvasFill(const cPATH2D &path, eCANVAS_FILL_RULE rule) {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasFill: 画布未活跃（先 CanvasBegin）");
        return;
    }
    std::vector<cPATH2D::sFLAT_CONTOUR> flat;
    path.PathFlatten(flat);
    // 退化轮廓过滤（<3 点 / 零面积：无填充贡献）
    std::vector<sFILL_CONTOUR> cs;
    for (int i = 0; i < (int)flat.size(); ++i) {
        const std::vector<sVEC2> &pts = flat[i].aPts;
        if (pts.size() < 3) continue;
        float a2 = 0.0f;
        for (int k = 0; k < (int)pts.size(); ++k) {
            const sVEC2 &p = pts[k];
            const sVEC2 &q = pts[(k + 1) % (int)pts.size()];
            a2 += p.x * q.y - q.x * p.y;
        }
        if (fabsf(a2) < 1e-9f) continue;
        sFILL_CONTOUR c;
        c.aIdx = i; c.aArea2 = a2; c.aParent = -1; c.aWinding = 0; c.aDepth = 0;
        cs.push_back(c);
    }
    if (cs.empty()) return;
    // 包含树：parent=完全包含且面积最小者（面积严格大于子，保证父先算）
    for (int i = 0; i < (int)cs.size(); ++i) {
        float best = 0.0f;
        int bp = -1;
        for (int j = 0; j < (int)cs.size(); ++j) {
            if (i == j || fabsf(cs[j].aArea2) <= fabsf(cs[i].aArea2)) continue;
            if (!fillContains(flat[cs[j].aIdx].aPts, flat[cs[i].aIdx].aPts)) continue;
            if (bp < 0 || fabsf(cs[j].aArea2) < best) {
                best = fabsf(cs[j].aArea2);
                bp = j;
            }
        }
        cs[i].aParent = bp;
    }
    std::vector<int> order(cs.size());
    for (int i = 0; i < (int)cs.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        return fabsf(cs[a].aArea2) > fabsf(cs[b].aArea2);
    });
    for (int i : order) {
        const int dir = cs[i].aArea2 > 0.0f ? 1 : -1;
        const int p = cs[i].aParent;
        cs[i].aWinding = dir + (p >= 0 ? cs[p].aWinding : 0);
        cs[i].aDepth = p >= 0 ? cs[p].aDepth + 1 : 0;
    }
    const unsigned int color = canvasFoldAlpha(aState.aFillColor, aState.aGlobalAlpha);
    const unsigned short blend = aState.aBlend;
    for (int i = 0; i < (int)cs.size(); ++i) {
        const bool root = rule == eCANVAS_FILL_EVENODD ? (cs[i].aDepth % 2 == 0) : (cs[i].aWinding != 0);
        if (!root) continue;
        // 孔=全部直接子轮廓；子自身为 root（岛）时另行绘制 → 无重复覆盖
        std::vector<int> holes;
        for (int j = 0; j < (int)cs.size(); ++j) {
            if (cs[j].aParent == i) holes.push_back(j);
        }
        const std::vector<sVEC2> &outer = flat[cs[i].aIdx].aPts;
        if (holes.empty()) {
            Draw2DPolygon(outer.data(), (int)outer.size(), color, blend, &aState.aTransform);
            continue;
        }
        // 有孔：桥接耳切（外环 CCW + 孔 CW，左most 排序逐个 eliminateHole）
        std::vector<sVEC2> verts = outer;
        std::vector<int> holeBase;
        for (int h : holes) {
            holeBase.push_back((int)verts.size());
            const std::vector<sVEC2> &hp = flat[cs[h].aIdx].aPts;
            verts.insert(verts.end(), hp.begin(), hp.end());
        }
        std::vector<sEAR_NODE> nodes;
        int outerNode = earBuildRing(outer, 0, true, nodes);
        std::vector<int> queue;
        for (int k = 0; k < (int)holes.size(); ++k) {
            const std::vector<sVEC2> &hp = flat[cs[holes[k]].aIdx].aPts;
            const int ring = earBuildRing(hp, holeBase[k], false, nodes);
            if (ring == nodes[ring].aNext) nodes[ring].aSteiner = true;
            queue.push_back(earLeftmost(nodes, ring));
        }
        std::sort(queue.begin(), queue.end(), [&](int a, int b) { return nodes[a].aX < nodes[b].aX; });
        for (int q : queue) outerNode = earEliminateHole(nodes, q, outerNode);
        std::vector<int> tris;
        earcutLinked(nodes, earFilter(nodes, outerNode, -1), tris, 0);
        // 三角形→退化 quad 进既有批（库 tri 手法；xf 传值，Q5）
        for (int k = 0; k + 2 < (int)tris.size(); k += 3) {
            const sVEC2 &a = verts[tris[k]];
            const sVEC2 &b = verts[tris[k + 1]];
            const sVEC2 &c = verts[tris[k + 2]];
            float vt[8] = {a.x, a.y, b.x, b.y, c.x, c.y, c.x, c.y};
            ImageDraw4P(nullptr, vt, color, 0, blend, 0.0f, 0.0f, 1.0f, 1.0f, &aState.aTransform);
        }
    }
}

} // namespace GNg