// GN_2Dpath.cpp — 2D 样条路径与路径动画实现（2D_LIBRARY_PLAN P6）。
#include "GN_2Dpath.h"

#include <cmath>
#include <cstring>

namespace GNg {

namespace {
inline sVEC2 lerp2(const sVEC2 &a, const sVEC2 &b, float t) {
    return sVEC2(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
}
// Catmull-Rom 段（p0..p3，t 在 p1→p2 之间）
inline sVEC2 catmull(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2, const sVEC2 &p3, float t) {
    float t2 = t * t, t3 = t2 * t;
    sVEC2 o;
    o.x = 0.5f * ((2 * p1.x) + (-p0.x + p2.x) * t + (2 * p0.x - 5 * p1.x + 4 * p2.x - p3.x) * t2 + (-p0.x + 3 * p1.x - 3 * p2.x + p3.x) * t3);
    o.y = 0.5f * ((2 * p1.y) + (-p0.y + p2.y) * t + (2 * p0.y - 5 * p1.y + 4 * p2.y - p3.y) * t2 + (-p0.y + 3 * p1.y - 3 * p2.y + p3.y) * t3);
    return o;
}
inline sVEC2 bezier3(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2, const sVEC2 &p3, float t) {
    sVEC2 a = lerp2(p0, p1, t), b = lerp2(p1, p2, t), c = lerp2(p2, p3, t);
    sVEC2 d = lerp2(a, b, t), e = lerp2(b, c, t);
    return lerp2(d, e, t);
}
} // namespace

GN_API bool SampleSpline2D(const sVEC2 *pts, int count, float t, sVEC2 &out,
                                bool closed, eSPLINE2D_MODE mode) {
    if (!pts || count < 2) return false;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    if (mode == eSPLINE2D_BEZIER) {
        if (count < 4 || (count - 1) % 3 != 0) return false;
        int segs = (count - 1) / 3;
        float ft = t * segs;
        int si = (int)ft;
        if (si >= segs) si = segs - 1;
        float lt = ft - si;
        if (t >= 1.0f) { si = segs - 1; lt = 1.0f; }
        const sVEC2 *p = pts + si * 3;
        out = bezier3(p[0], p[1], p[2], p[3], lt);
        return true;
    }
    // Catmull-Rom
    int segs = closed ? count : count - 1;
    float ft = t * segs;
    int si = (int)ft;
    if (si >= segs) si = segs - 1;
    float lt = ft - si;
    if (t >= 1.0f && !closed) { si = segs - 1; lt = 1.0f; }
    auto at = [&](int i) -> sVEC2 {
        if (closed) return pts[((i % count) + count) % count];
        if (i < 0) return lerp2(pts[0], pts[1], (float)i); // 镜像虚拟点：p(-1)=2p0-p1
        if (i >= count) return lerp2(pts[count - 1], pts[count - 2], (float)(count - 1 - i));
        return pts[i];
    };
    out = catmull(at(si - 1), at(si), at(si + 1), at(si + 2), lt);
    return true;
}

cPATH_ANIM2D::cPATH_ANIM2D()
    : aPts(0), aCount(0), aDuration(0), aTime(0), aClosed(false), aLoop(false),
      aReady(false), aEase(eEASE_LINEAR), aMode(eSPLINE2D_CATMULL_ROM) {}

bool cPATH_ANIM2D::Init(const sVEC2 *pts, int count, float durationMs, bool closed,
                        eEASE_TYPE ease, eSPLINE2D_MODE mode, bool loop) {
    if (!pts || count < 2 || durationMs <= 0) return false;
    if (mode == eSPLINE2D_BEZIER && (count < 4 || (count - 1) % 3 != 0)) return false;
    delete[] aPts;
    aPts = new sVEC2[count];
    std::memcpy(aPts, pts, sizeof(sVEC2) * count);
    aCount = count; aDuration = durationMs; aTime = 0;
    aClosed = closed; aEase = ease; aMode = mode; aLoop = loop; aReady = true;
    return true;
}

void cPATH_ANIM2D::UpdateRun(float dtMs) {
    if (!aReady || !(dtMs > 0)) return; // NaN/负/零不推进
    aTime += dtMs;
    if (aLoop) {
        while (aTime >= aDuration) aTime -= aDuration;
    } else if (aTime > aDuration) aTime = aDuration;
}

bool cPATH_ANIM2D::PosGet(sVEC2 &out) const {
    if (!aReady) return false;
    float t = aDuration > 0 ? aTime / aDuration : 1.0f;
    float e = EaseValue(aEase, t);
    // 缓动越界（back/elastic）时钳制采样参数，位置仍按样条外推安全段
    if (e < 0) e = 0;
    if (e > 1) e = 1;
    return SampleSpline2D(aPts, aCount, e, out, aClosed, aMode);
}

float cPATH_ANIM2D::Progress() const {
    if (!aReady || aDuration <= 0) return 0;
    float t = aTime / aDuration;
    return t > 1 ? 1 : t;
}

bool cPATH_ANIM2D::Done() const { return aReady && !aLoop && aTime >= aDuration; }
void cPATH_ANIM2D::Restart() { aTime = 0; }
void cPATH_ANIM2D::SetLoop(bool loop) { aLoop = loop; }

} // namespace GNg
