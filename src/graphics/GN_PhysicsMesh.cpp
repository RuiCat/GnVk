// GN_PhysicsMesh.cpp — 静态三角网碰撞（v1：球 / 胶囊对三角网，BVH 宽相）。
//
// 边界：
//   * 输入网格按 VkVertex3D 布局（每顶点 11 floats），只取前 3 个 float 作为位置；网格必须已是世界坐标。
//   * 三角形用 BVH（`cBVH`）按包围盒宽相筛选，再逐个做窄相。
//   * 球：球心到三角形最近点；胶囊：线段上到三角形最近点（距离函数沿线段凸，三分法求全局最小）。
//   * 盒：主路径是"盒角穿透三角形正面"（落地/贴墙/上坡）。P1.8 补了两类兜底：
//     ① 尖刺——三角形顶点扎进盒内时按顶点到盒最近面推出；② 边-边——盒棱搁在
//     三角棱上时取两棱最近点对、法线为棱方向叉积。两者仅在盒角路径无接触时触发。
//   * 三角网接触不参与 warm start（每次冷启动求解）。
//   * 接触的 A 端是一个不在 aBodies 里的静态代理刚体（invMass/invInertia 全 0），因此求解器无需改。
#include <GN.h>
#include "GN_Physics.h"
#include "GN_3Dmodel.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace GN3d {

namespace {

const float kMeshSlop = 1e-6f;
const float kMeshEpsilon = 1e-12f;
// "点的投影是否落在三角形 footprint 内"的容差（1e-3 米）。
// 用绝对值的理由见 cloth 里的同名常量：布料/刚体的特征尺寸通常在毫米~米量级，
// 1e-3 已经小到不会把"真在内部"误判成"在边上"。
const float kFootprintToleranceSq = 1.0e-6f;
const int kCapsuleSegmentIterations = 40;

GNg::sVEC3 makeVec3(float x, float y, float z) {
    GNg::sVEC3 v = {x, y, z};
    return v;
}

GNg::sVEC3 addVec(const GNg::sVEC3 &a, const GNg::sVEC3 &b) {
    return makeVec3(a.x + b.x, a.y + b.y, a.z + b.z);
}

GNg::sVEC3 subVec(const GNg::sVEC3 &a, const GNg::sVEC3 &b) {
    return makeVec3(a.x - b.x, a.y - b.y, a.z - b.z);
}

GNg::sVEC3 scaleVec(const GNg::sVEC3 &v, float s) {
    return makeVec3(v.x * s, v.y * s, v.z * s);
}

float dotVec(const GNg::sVEC3 &a, const GNg::sVEC3 &b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

GNg::sVEC3 crossVec(const GNg::sVEC3 &a, const GNg::sVEC3 &b) {
    return makeVec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

float lengthSqVec(const GNg::sVEC3 &v) {
    return dotVec(v, v);
}

bool normalizeVec(const GNg::sVEC3 &v, GNg::sVEC3 &out) {
    const float lengthSq = lengthSqVec(v);
    if(lengthSq < kMeshEpsilon) return false;
    out = scaleVec(v, 1.0f / sqrtf(lengthSq));
    return true;
}

// 三角形面法线；退化三角形返回 false。
bool triangleNormal(const GNg::sVEC3 &a, const GNg::sVEC3 &b, const GNg::sVEC3 &c, GNg::sVEC3 &out) {
    return normalizeVec(crossVec(subVec(b, a), subVec(c, a)), out);
}

// 点到三角形最近点（Ericson 区域判定，覆盖顶点/边/面内部）。
GNg::sVEC3 closestPointOnTriangle(const GNg::sVEC3 &point, const GNg::sVEC3 &a, const GNg::sVEC3 &b,
                                  const GNg::sVEC3 &c) {
    const GNg::sVEC3 ab = subVec(b, a);
    const GNg::sVEC3 ac = subVec(c, a);
    const GNg::sVEC3 ap = subVec(point, a);
    const float d1 = dotVec(ab, ap);
    const float d2 = dotVec(ac, ap);
    if(d1 <= 0.0f && d2 <= 0.0f) return a;

    const GNg::sVEC3 bp = subVec(point, b);
    const float d3 = dotVec(ab, bp);
    const float d4 = dotVec(ac, bp);
    if(d3 >= 0.0f && d4 <= d3) return b;

    const float vc = d1 * d4 - d3 * d2;
    if(vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) return addVec(a, scaleVec(ab, d1 / (d1 - d3)));

    const GNg::sVEC3 cp = subVec(point, c);
    const float d5 = dotVec(ab, cp);
    const float d6 = dotVec(ac, cp);
    if(d6 >= 0.0f && d5 <= d6) return c;

    const float vb = d5 * d2 - d1 * d6;
    if(vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) return addVec(a, scaleVec(ac, d2 / (d2 - d6)));

    const float va = d3 * d6 - d5 * d4;
    if(va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        return addVec(b, scaleVec(subVec(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));
    }

    const float denominator = 1.0f / (va + vb + vc);
    return addVec(a, addVec(scaleVec(ab, vb * denominator), scaleVec(ac, vc * denominator)));
}

float distanceSqPointTriangle(const GNg::sVEC3 &point, const GNg::sVEC3 &a, const GNg::sVEC3 &b,
                              const GNg::sVEC3 &c) {
    return lengthSqVec(subVec(point, closestPointOnTriangle(point, a, b, c)));
}

// 球（center/radius）与三角形接触；法线由三角形指向球心（A=三角网 → B=球）。
bool sphereTriangleContact(const GNg::sVEC3 &center, float radius, const GNg::sVEC3 &a,
                           const GNg::sVEC3 &b, const GNg::sVEC3 &c, sCONTACT_MANIFOLD &out) {
    const GNg::sVEC3 closest = closestPointOnTriangle(center, a, b, c);
    const GNg::sVEC3 delta = subVec(center, closest);
    const float distanceSq = lengthSqVec(delta);
    if(distanceSq > (radius + kMeshSlop) * (radius + kMeshSlop)) return false;
    GNg::sVEC3 normal;
    if(!normalizeVec(delta, normal)) {
        if(!triangleNormal(a, b, c, normal)) return false; // 球心落在三角形平面上：取面法线
    }
    const float distance = sqrtf(distanceSq);
    float penetration = radius - distance;
    if(!(penetration >= 0.0f)) penetration = 0.0f;
    out.aNormal = normal;
    out.aCount = 1;
    out.aPoints[0].aPoint = closest;
    out.aPoints[0].aPenetration = penetration;
    return true;
}

// 胶囊（线段 e0→e1 + 半径）与三角形接触；在线段上求到三角形距离的全局最小点。
bool capsuleTriangleContact(const GNg::sVEC3 &e0, const GNg::sVEC3 &e1, float radius,
                            const GNg::sVEC3 &a, const GNg::sVEC3 &b, const GNg::sVEC3 &c,
                            sCONTACT_MANIFOLD &out) {
    float low = 0.0f;
    float high = 1.0f;
    for(int iteration = 0; iteration < kCapsuleSegmentIterations; ++iteration) {
        const float first = low + (high - low) / 3.0f;
        const float second = high - (high - low) / 3.0f;
        const GNg::sVEC3 pointFirst = addVec(e0, scaleVec(subVec(e1, e0), first));
        const GNg::sVEC3 pointSecond = addVec(e0, scaleVec(subVec(e1, e0), second));
        if(distanceSqPointTriangle(pointFirst, a, b, c) <
           distanceSqPointTriangle(pointSecond, a, b, c)) {
            high = second;
        } else {
            low = first;
        }
    }
    const GNg::sVEC3 segmentPoint = addVec(e0, scaleVec(subVec(e1, e0), 0.5f * (low + high)));
    return sphereTriangleContact(segmentPoint, radius, a, b, c, out);
}

// ── 盒对三角网 ────────────────────────────────────────────

// 盒的 8 个世界坐标角点。位索引：bit0 = x 方向，bit1 = y，bit2 = z。
void boxWorldCorners(const sRIGID_BODY &box, GNg::sVEC3 out[8]) {
    GNg::sVEC3 axis[3];
    const GNg::sVEC3 unit[3] = {makeVec3(1.0f, 0.0f, 0.0f), makeVec3(0.0f, 1.0f, 0.0f),
                                makeVec3(0.0f, 0.0f, 1.0f)};
    for(int i = 0; i < 3; ++i) {
        GNg::QuatRotateVec3(&axis[i], &unit[i], &box.aRot);
    }
    const float half[3] = {box.aHalfExtent.x, box.aHalfExtent.y, box.aHalfExtent.z};
    for(int corner = 0; corner < 8; ++corner) {
        GNg::sVEC3 point = box.aPos;
        for(int k = 0; k < 3; ++k) {
            const float sign = ((corner >> k) & 1) ? 1.0f : -1.0f;
            point = addVec(point, scaleVec(axis[k], sign * half[k]));
        }
        out[corner] = point;
    }
}

// 点的"投影"是否落在三角形内部。
// 判据：把点沿法线投影到三角形平面，若投影与"最近点"重合，说明最近点在面内；
// 若最近点在边/顶点上，说明投影落在 footprint 之外。
bool projectionInsideTriangle(const GNg::sVEC3 &point, const GNg::sVEC3 &a, const GNg::sVEC3 &b,
                             const GNg::sVEC3 &c, const GNg::sVEC3 &normal) {
    const GNg::sVEC3 closest = closestPointOnTriangle(point, a, b, c);
    const float offset = dotVec(subVec(point, a), normal);
    const GNg::sVEC3 projected = subVec(point, scaleVec(normal, offset));
    return lengthSqVec(subVec(projected, closest)) <= kFootprintToleranceSq;
}

// P1.8：三角形顶点扎进盒内（尖刺）。求顶点到盒最近面的推出方向与深度。
// 法线方向 = 把盒推离顶点的方向（与"三角网指向盒"约定一致）。
bool spikeVertexContact(const sRIGID_BODY &box, const GNg::sVEC3 &v, sCONTACT_MANIFOLD &out) {
    GNg::sQUAT invRot;
    GNg::QuatInverse(&invRot, &box.aRot);
    GNg::sVEC3 rel = subVec(v, box.aPos);
    GNg::sVEC3 lp;
    GNg::QuatRotateVec3(&lp, &rel, &invRot); // 盒局部坐标
    const float half[3] = {box.aHalfExtent.x, box.aHalfExtent.y, box.aHalfExtent.z};
    const float l[3] = {lp.x, lp.y, lp.z};
    // 在盒内才处理；留 kMeshSlop 容差。
    for(int k = 0; k < 3; ++k)
        if(l[k] > half[k] + kMeshSlop || l[k] < -half[k] - kMeshSlop) return false;
    // 最近面 = half[k]-|l[k]| 最小的轴。
    int axis = 0;
    float best = half[0] - fabsf(l[0]);
    for(int k = 1; k < 3; ++k) {
        const float d = half[k] - fabsf(l[k]);
        if(d < best) { best = d; axis = k; }
    }
    float penetration = best;
    if(penetration < 0.0f) penetration = 0.0f;
    // 推出方向（局部）：把盒移向 -sign(l[axis]) 使顶点从最近面脱出。
    GNg::sVEC3 localN = makeVec3(0.0f, 0.0f, 0.0f);
    const float s = (l[axis] >= 0.0f) ? -1.0f : 1.0f;
    if(axis == 0) localN.x = s;
    else if(axis == 1) localN.y = s;
    else localN.z = s;
    GNg::sVEC3 worldN;
    GNg::QuatRotateVec3(&worldN, &localN, &box.aRot);
    out.aNormal = worldN;
    out.aCount = 1;
    out.aPoints[0].aPoint = v;
    out.aPoints[0].aPenetration = penetration;
    return true;
}

// P1.8：线段-线段最近距离（Ericson, Real-Time Collision Detection）。
// 返回最近点对 pA（在 p0→p1 上）/pB（在 q0→q1 上）与距离平方。
float segmentSegmentDistanceSq(const GNg::sVEC3 &p0, const GNg::sVEC3 &p1,
                               const GNg::sVEC3 &q0, const GNg::sVEC3 &q1,
                               GNg::sVEC3 &pA, GNg::sVEC3 &pB) {
    const GNg::sVEC3 d1 = subVec(p1, p0);
    const GNg::sVEC3 d2 = subVec(q1, q0);
    const GNg::sVEC3 r = subVec(p0, q0);
    const float a = dotVec(d1, d1);
    const float e = dotVec(d2, d2);
    const float f = dotVec(d2, r);
    float s = 0.0f, t = 0.0f;
    if(a <= 1e-12f && e <= 1e-12f) { pA = p0; pB = q0; return lengthSqVec(r); }
    if(a <= 1e-12f) {
        s = 0.0f;
        t = f / e; if(t < 0.0f) t = 0.0f; if(t > 1.0f) t = 1.0f;
    } else {
        const float c = dotVec(d1, r);
        if(e <= 1e-12f) {
            t = 0.0f;
            s = -c / a; if(s < 0.0f) s = 0.0f; if(s > 1.0f) s = 1.0f;
        } else {
            const float b = dotVec(d1, d2);
            const float denom = a * e - b * b;
            if(denom > 1e-12f) {
                s = (b * f - c * e) / denom;
                if(s < 0.0f) s = 0.0f; if(s > 1.0f) s = 1.0f;
            } else s = 0.0f;
            t = (b * s + f) / e;
            if(t < 0.0f) { t = 0.0f; s = -c / a; if(s < 0.0f) s = 0.0f; if(s > 1.0f) s = 1.0f; }
            else if(t > 1.0f) { t = 1.0f; s = (b - c) / a; if(s < 0.0f) s = 0.0f; if(s > 1.0f) s = 1.0f; }
        }
    }
    pA = addVec(p0, scaleVec(d1, s));
    pB = addVec(q0, scaleVec(d2, t));
    return lengthSqVec(subVec(pA, pB));
}

// 盒（有朝向）与三角形接触：法线取**三角形平面法线**，方向由"三角网指向盒"决定。
// 只收集"盒角穿透三角形正面且投影落在三角形内"的接触，最多 4 个。
//
// 为什么法线只用三角形法线：一个流形只能有一个法线（求解器按单法线累加冲量）。
// 盒贴墙、落地、上坡都是"三角网平面顶住盒"，用平面法线是对的。
// 代价：盒棱搁在三角形棱上的边-边姿态、以及三角形尖刺扎进盒内的情形都不精确，
// 详见文件头。
bool boxTriangleContact(const sRIGID_BODY &box, const GNg::sVEC3 &a, const GNg::sVEC3 &b,
                        const GNg::sVEC3 &c, sCONTACT_MANIFOLD &out) {
    GNg::sVEC3 normal;
    if(!triangleNormal(a, b, c, normal)) return false; // 退化三角形
    GNg::sVEC3 corners[8];
    boxWorldCorners(box, corners);
    // 盒心在平面哪一侧：法线永远"从三角网指向盒"，这样求解器不必关心谁在上面。
    const float centerDistance = dotVec(subVec(box.aPos, a), normal);
    const float side = (centerDistance >= 0.0f) ? 1.0f : -1.0f;
    out.aNormal = scaleVec(normal, side);
    out.aCount = 0;
    for(int corner = 0; corner < 8 && out.aCount < 4; ++corner) {
        const float offset = dotVec(subVec(corners[corner], a), normal);
        const float alongOutward = offset * side; // <0 表示这个角已经穿到三角网的另一侧
        if(alongOutward >= kMeshSlop) continue;
        if(!projectionInsideTriangle(corners[corner], a, b, c, normal)) continue;
        const float penetration = -alongOutward;
        if(penetration < 0.0f) continue;
        out.aPoints[out.aCount].aPoint = subVec(corners[corner], scaleVec(normal, offset));
        out.aPoints[out.aCount].aPenetration = penetration;
        ++out.aCount;
    }
    if(out.aCount > 0) return true;

    // P1.8 尖刺：没有盒角穿透三角形时，检查三角形顶点是否扎进盒内。
    const GNg::sVEC3 triVerts[3] = {a, b, c};
    for(int i = 0; i < 3; ++i) {
        if(spikeVertexContact(box, triVerts[i], out)) return true;
    }

    // P1.8 边-边：盒棱搁在三角形棱上。12 条盒棱 × 3 条三角棱，取最近一对；
    // 距离小于容差时生成接触，法线取两棱方向叉积（指向盒心一侧）。
    const GNg::sVEC3 triEdge[3][2] = {{a, b}, {b, c}, {c, a}};
    float bestDistSq = 1e30f;
    GNg::sVEC3 bestPA, bestPB, bestEdgeDir;
    bool found = false;
    // 盒 12 条棱（角点索引相差一个 bit）：X/Y/Z 各 4 条。
    const int boxEdges[12][2] = {{0,1},{2,3},{4,5},{6,7},
                                 {0,2},{1,3},{4,6},{5,7},
                                 {0,4},{1,5},{2,6},{3,7}};
    for(int e = 0; e < 12; ++e) {
        const int c0 = boxEdges[e][0];
        const int c1 = boxEdges[e][1];
        const GNg::sVEC3 edgeDir = subVec(corners[c1], corners[c0]);
        for(int te = 0; te < 3; ++te) {
            GNg::sVEC3 pA, pB;
            const float dSq = segmentSegmentDistanceSq(corners[c0], corners[c1],
                                                       triEdge[te][0], triEdge[te][1], pA, pB);
            if(dSq < bestDistSq) {
                bestDistSq = dSq; bestPA = pA; bestPB = pB;
                bestEdgeDir = edgeDir; found = true;
            }
        }
    }
    const float edgeTol = 1e-3f;
    if(found && bestDistSq < edgeTol * edgeTol) {
        GNg::sVEC3 triDir = subVec(triEdge[0][1], triEdge[0][0]);
        GNg::sVEC3 n = crossVec(bestEdgeDir, triDir);
        if(!normalizeVec(n, n)) return false;
        // 指向盒心一侧。
        if(dotVec(subVec(box.aPos, bestPA), n) < 0.0f) n = scaleVec(n, -1.0f);
        out.aNormal = n;
        out.aCount = 1;
        out.aPoints[0].aPoint = scaleVec(addVec(bestPA, bestPB), 0.5f);
        out.aPoints[0].aPenetration = edgeTol - sqrtf(bestDistSq);
        return true;
    }
    return false;
}

// 静态代理刚体：不在 aBodies 中，只作为三角网接触的 A 端（无限质量）。
void initMeshProxy(sRIGID_BODY &body) {
    body = sRIGID_BODY();
    body.aType = eBODY_STATIC;
    body.aShape = eSHAPE_BOX;
    body.aMass = 0.0f;
    body.aInvMass = 0.0f;
    body.aPos = makeVec3(0.0f, 0.0f, 0.0f);
    body.aRot = GNg::sQUAT();
    body.aLinVel = makeVec3(0.0f, 0.0f, 0.0f);
    body.aAngVel = makeVec3(0.0f, 0.0f, 0.0f);
    body.aInvInertiaLocal.Init(false);
    body.aInvInertiaWorld.Init(false);
    body.aFriction = 0.5f;
    body.aRestitution = 0.0f;
    body.aLinearDamping = 0.0f;
    body.aAngularDamping = 0.0f;
    body.aRadius = 0.0f;
    body.aHalfExtent = makeVec3(0.0f, 0.0f, 0.0f);
    body.aSleeping = true;
    body.aSleepTime = 0.0f;
}

} // namespace

void cPHYSICS_WORLD::resetMesh() {
    initMeshProxy(aMeshProxyBody);
    aMeshVertices.clear();
    aMeshTriangleBounds.clear();
    aMeshBvh.Clear();
}

void cPHYSICS_WORLD::AddStaticMesh(const sMESH &mesh) {
    if(mesh.aVertices == 0 || mesh.aIndices == 0) return;
    const uint32_t triangleCount = mesh.aIndexCount / 3u;
    for(uint32_t triangle = 0; triangle < triangleCount; ++triangle) {
        const uint32_t i0 = mesh.aIndices[triangle * 3u];
        const uint32_t i1 = mesh.aIndices[triangle * 3u + 1u];
        const uint32_t i2 = mesh.aIndices[triangle * 3u + 2u];
        if(i0 >= mesh.aVertexCount || i1 >= mesh.aVertexCount || i2 >= mesh.aVertexCount) continue;
        const float *p0 = mesh.aVertices + i0 * 11u;
        const float *p1 = mesh.aVertices + i1 * 11u;
        const float *p2 = mesh.aVertices + i2 * 11u;
        const GNg::sVEC3 a = makeVec3(p0[0], p0[1], p0[2]);
        const GNg::sVEC3 b = makeVec3(p1[0], p1[1], p1[2]);
        const GNg::sVEC3 c = makeVec3(p2[0], p2[1], p2[2]);
        GNg::sVEC3 normal;
        if(!triangleNormal(a, b, c, normal)) continue; // 退化三角形
        sAABB bounds;
        bounds.aMin.x = (a.x < b.x) ? (a.x < c.x ? a.x : c.x) : (b.x < c.x ? b.x : c.x);
        bounds.aMin.y = (a.y < b.y) ? (a.y < c.y ? a.y : c.y) : (b.y < c.y ? b.y : c.y);
        bounds.aMin.z = (a.z < b.z) ? (a.z < c.z ? a.z : c.z) : (b.z < c.z ? b.z : c.z);
        bounds.aMax.x = (a.x > b.x) ? (a.x > c.x ? a.x : c.x) : (b.x > c.x ? b.x : c.x);
        bounds.aMax.y = (a.y > b.y) ? (a.y > c.y ? a.y : c.y) : (b.y > c.y ? b.y : c.y);
        bounds.aMax.z = (a.z > b.z) ? (a.z > c.z ? a.z : c.z) : (b.z > c.z ? b.z : c.z);
        aMeshVertices.push_back(a);
        aMeshVertices.push_back(b);
        aMeshVertices.push_back(c);
        aMeshTriangleBounds.push_back(bounds);
    }
    aMeshBvh.Clear();
    if(!aMeshTriangleBounds.empty()) {
        aMeshBvh.Build(&aMeshTriangleBounds[0], (uint32_t)aMeshTriangleBounds.size());
    }
}

// 宽相：动态刚体的世界 AABB 查 BVH；窄相：球/胶囊对三角形。
void cPHYSICS_WORLD::buildMeshContacts() {
    if(aMeshTriangleBounds.empty()) return;
    std::vector<uint32_t> candidates;
    for(size_t i = 0; i < aBodies.size(); ++i) {
        if(!aUsed[i]) continue;
        sRIGID_BODY &body = aBodies[i];
        if(body.aType != eBODY_DYNAMIC || body.aSleeping) continue;
        if(body.aShape != eSHAPE_SPHERE && body.aShape != eSHAPE_CAPSULE &&
           body.aShape != eSHAPE_BOX) {
            continue; // 未实现的形状（当前枚举里只有这三种）
        }
        candidates.clear();
        aMeshBvh.QueryAABB(body.aWorldAABB, candidates);
        for(size_t candidate = 0; candidate < candidates.size(); ++candidate) {
            const uint32_t triangle = candidates[candidate];
            if(triangle * 3u + 2u >= aMeshVertices.size()) continue;
            const GNg::sVEC3 &a = aMeshVertices[triangle * 3u];
            const GNg::sVEC3 &b = aMeshVertices[triangle * 3u + 1u];
            const GNg::sVEC3 &c = aMeshVertices[triangle * 3u + 2u];
            sCONTACT_MANIFOLD manifold = sCONTACT_MANIFOLD(); // 值初始化，窄相失败时也不会读到未初始化字段
            bool hit = false;
            if(body.aShape == eSHAPE_SPHERE) {
                hit = sphereTriangleContact(body.aPos, body.aRadius, a, b, c, manifold);
            } else if(body.aShape == eSHAPE_BOX) {
                hit = boxTriangleContact(body, a, b, c, manifold);
            } else {
                GNg::sVEC3 up = makeVec3(0.0f, 1.0f, 0.0f);
                GNg::sVEC3 axis;
                GNg::QuatRotateVec3(&axis, &up, &body.aRot);
                const float halfHeight = body.aHalfExtent.y > 0.0f ? body.aHalfExtent.y : 0.0f;
                const GNg::sVEC3 e0 = subVec(body.aPos, scaleVec(axis, halfHeight));
                const GNg::sVEC3 e1 = addVec(body.aPos, scaleVec(axis, halfHeight));
                hit = capsuleTriangleContact(e0, e1, body.aRadius, a, b, c, manifold);
            }
            if(!hit) continue;
            sCONTACT_CONSTRAINT constraint;
            constraint.aBodyA = &aMeshProxyBody;
            constraint.aBodyB = &body;
            constraint.aManifold = manifold;
            for(int k = 0; k < 4; ++k) {
                constraint.aAccNormal[k] = 0.0f;
                constraint.aAccTangent[k] = 0.0f;
            }
            aConstraints.push_back(constraint);
            aConstraintBodyLo.push_back(INVALID_HANDLE); // 三角网接触不缓存 warm start
            aConstraintBodyHi.push_back(INVALID_HANDLE);
        }
    }
}

bool querySphereTriangle(const GNg::sVEC3 &center, float radius, const GNg::sVEC3 &a,
                         const GNg::sVEC3 &b, const GNg::sVEC3 &c, sCONTACT_MANIFOLD &out) {
    return sphereTriangleContact(center, radius, a, b, c, out);
}

bool queryCapsuleTriangle(const GNg::sVEC3 &e0, const GNg::sVEC3 &e1, float radius,
                          const GNg::sVEC3 &a, const GNg::sVEC3 &b, const GNg::sVEC3 &c,
                          sCONTACT_MANIFOLD &out) {
    return capsuleTriangleContact(e0, e1, radius, a, b, c, out);
}

bool queryBoxTriangle(const sRIGID_BODY &box, const GNg::sVEC3 &a, const GNg::sVEC3 &b,
                      const GNg::sVEC3 &c, sCONTACT_MANIFOLD &out) {
    return boxTriangleContact(box, a, b, c, out);
}

bool queryPointTriangle(const GNg::sVEC3 &point, const GNg::sVEC3 &a, const GNg::sVEC3 &b,
                        const GNg::sVEC3 &c, GNg::sVEC3 *outClosest, GNg::sVEC3 *outNormal) {
    if(outClosest == 0 || outNormal == 0) return false;
    if(!triangleNormal(a, b, c, *outNormal)) return false; // 退化三角形：没有法线
    *outClosest = closestPointOnTriangle(point, a, b, c);
    return true;
}

} // namespace GN3d
