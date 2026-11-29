// GN_3DsoftBody.cpp — 通用软体 XPBD（任意三角网，P1.10）。
//
// 约束建法：
//   * 结构：三角网每条**唯一边**一个距离约束（rest = 初始边长）。
//   * 弯曲（可选）：共享边的两个三角形，其"对顶点"之间一个距离约束，
//     抵抗沿共享边的折叠（rest = 两对顶点初始距离）。
// 积分与 cCLOTH 同：v += g*h → x += v*h → XPBD 距离约束（aIterations 轮）→ v=(x-xPrev)/h。
#include <GN.h>
#include "GN_3DsoftBody.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace GN3d {
namespace {

const float kEpsilon = 1e-8f;
const float kMaxDt = 0.1f;

GNg::sVEC3 sub(const GNg::sVEC3 &a, const GNg::sVEC3 &b) {
    return GNg::sVEC3{a.x - b.x, a.y - b.y, a.z - b.z};
}
GNg::sVEC3 add(const GNg::sVEC3 &a, const GNg::sVEC3 &b) {
    return GNg::sVEC3{a.x + b.x, a.y + b.y, a.z + b.z};
}
GNg::sVEC3 mul(const GNg::sVEC3 &v, float s) {
    return GNg::sVEC3{v.x * s, v.y * s, v.z * s};
}
float dot(const GNg::sVEC3 &a, const GNg::sVEC3 &b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
float length(const GNg::sVEC3 &v) { return std::sqrt(dot(v, v)); }

uint64_t edgeKey(uint32_t a, uint32_t b) {
    if(a > b) std::swap(a, b);
    return ((uint64_t)a << 32) | (uint64_t)b;
}

} // namespace

cSOFTBODY::cSOFTBODY() {}

bool cSOFTBODY::create(const GNg::sVEC3 *positions, uint32_t vertexCount,
                       const uint32_t *indices, uint32_t indexCount, const sSOFTBODY_DESC &desc) {
    if(!positions || vertexCount < 3 || !indices || indexCount < 3 || indexCount % 3 != 0)
        return false;
    if(!(desc.aMass > 0.0f) || !std::isfinite(desc.aMass)) return false;
    if(!(desc.aCompliance >= 0.0f) || !std::isfinite(desc.aCompliance)) return false;
    for(uint32_t i = 0; i < vertexCount; ++i)
        if(!std::isfinite(positions[i].x) || !std::isfinite(positions[i].y) ||
           !std::isfinite(positions[i].z))
            return false;

    aDesc = desc;
    if(aDesc.aSubsteps < 1) aDesc.aSubsteps = 1;
    if(aDesc.aSubsteps > 16) aDesc.aSubsteps = 16;
    if(aDesc.aIterations < 1) aDesc.aIterations = 1;
    if(aDesc.aIterations > 16) aDesc.aIterations = 16;
    if(aDesc.aDamping < 0.0f) aDesc.aDamping = 0.0f;
    if(aDesc.aDamping >= 1.0f) aDesc.aDamping = 0.99f;

    aPositions.assign(positions, positions + vertexCount);
    aInitial = aPositions;
    aPrevious = aPositions;
    aVelocities.assign(vertexCount, GNg::sVEC3{0.0f, 0.0f, 0.0f});
    aInvMass.assign(vertexCount, 1.0f / desc.aMass);
    buildConstraints(indices, indexCount);
    aLambdas.assign(aConstraints.size(), 0.0f);
    return !aConstraints.empty();
}

void cSOFTBODY::buildConstraints(const uint32_t *indices, uint32_t indexCount) {
    aConstraints.clear();
    const uint32_t n = (uint32_t)aPositions.size();
    std::set<uint64_t> seenEdges;
    // 结构约束：每条唯一边一个距离约束。
    auto addStructural = [&](uint32_t a, uint32_t b) {
        const uint64_t key = edgeKey(a, b);
        if(seenEdges.insert(key).second) {
            const float rest = length(sub(aPositions[a], aPositions[b]));
            if(rest > kEpsilon) aConstraints.push_back(sDISTANCE{a, b, rest});
        }
    };
    for(uint32_t t = 0; t + 2 < indexCount; t += 3) {
        const uint32_t i0 = indices[t], i1 = indices[t + 1], i2 = indices[t + 2];
        if(i0 >= n || i1 >= n || i2 >= n) continue;
        if(i0 == i1 || i1 == i2 || i0 == i2) continue;
        addStructural(i0, i1);
        addStructural(i1, i2);
        addStructural(i2, i0);
    }
    if(aDesc.aBending) {
        // 弯曲约束：共享边的两个三角形的对顶点之间建距离约束。
        std::vector<std::pair<uint64_t, uint32_t>> edgeOpp; // (边 key, 对顶点)
        for(uint32_t t = 0; t + 2 < indexCount; t += 3) {
            const uint32_t i0 = indices[t], i1 = indices[t + 1], i2 = indices[t + 2];
            if(i0 >= n || i1 >= n || i2 >= n) continue;
            if(i0 == i1 || i1 == i2 || i0 == i2) continue;
            edgeOpp.push_back({edgeKey(i0, i1), i2});
            edgeOpp.push_back({edgeKey(i1, i2), i0});
            edgeOpp.push_back({edgeKey(i2, i0), i1});
        }
        std::sort(edgeOpp.begin(), edgeOpp.end());
        std::set<uint64_t> bendSeen;
        for(size_t i = 0; i + 1 < edgeOpp.size(); ++i) {
            if(edgeOpp[i].first != edgeOpp[i + 1].first) continue;
            const uint32_t o0 = edgeOpp[i].second, o1 = edgeOpp[i + 1].second;
            if(o0 == o1) continue;
            const uint64_t bkey = edgeKey(o0, o1);
            if(!bendSeen.insert(bkey).second) continue;
            const float rest = length(sub(aPositions[o0], aPositions[o1]));
            if(rest > kEpsilon) aConstraints.push_back(sDISTANCE{o0, o1, rest});
            ++i; // 一条边只取一对
        }
    }
}

void cSOFTBODY::pinVertex(uint32_t index) {
    if(index < aInvMass.size()) aInvMass[index] = 0.0f;
}

void cSOFTBODY::reset() {
    if(aInitial.empty()) return;
    aPositions = aInitial;
    aPrevious = aInitial;
    for(size_t i = 0; i < aVelocities.size(); ++i)
        aVelocities[i] = GNg::sVEC3{0.0f, 0.0f, 0.0f};
}

void cSOFTBODY::integrate(float h) {
    const float keep = 1.0f - aDesc.aDamping;
    for(size_t i = 0; i < aPositions.size(); ++i) {
        if(aInvMass[i] <= 0.0f) {
            aVelocities[i] = GNg::sVEC3{0.0f, 0.0f, 0.0f};
            continue;
        }
        aVelocities[i] = mul(add(aVelocities[i], mul(aDesc.aGravity, h)), keep);
        aPositions[i] = add(aPositions[i], mul(aVelocities[i], h));
    }
}

void cSOFTBODY::solveConstraints(float h) {
    const float alphaTilde = aDesc.aCompliance / (h * h);
    for(size_t c = 0; c < aConstraints.size(); ++c) {
        const sDISTANCE &con = aConstraints[c];
        const float wA = aInvMass[con.aVertexA];
        const float wB = aInvMass[con.aVertexB];
        const float wSum = wA + wB;
        if(wSum <= 0.0f) continue;
        const GNg::sVEC3 delta = sub(aPositions[con.aVertexA], aPositions[con.aVertexB]);
        const float len = length(delta);
        if(len < kEpsilon) continue;
        const GNg::sVEC3 grad = mul(delta, 1.0f / len);
        const float error = len - con.aRestLength;
        const float denom = wSum + alphaTilde;
        if(denom < kEpsilon) continue;
        const float dl = (-error - alphaTilde * aLambdas[c]) / denom;
        aLambdas[c] += dl;
        aPositions[con.aVertexA] = add(aPositions[con.aVertexA], mul(grad, dl * wA));
        aPositions[con.aVertexB] = sub(aPositions[con.aVertexB], mul(grad, dl * wB));
    }
}

void cSOFTBODY::step(float dt) {
    if(aPositions.empty() || !(dt > 0.0f)) return;
    if(dt > kMaxDt) dt = kMaxDt;
    const float h = dt / (float)aDesc.aSubsteps;
    for(int s = 0; s < aDesc.aSubsteps; ++s) {
        aPrevious = aPositions;
        integrate(h);
        for(size_t i = 0; i < aLambdas.size(); ++i) aLambdas[i] = 0.0f;
        for(int it = 0; it < aDesc.aIterations; ++it) solveConstraints(h);
        for(size_t i = 0; i < aPositions.size(); ++i) {
            if(aInvMass[i] <= 0.0f) continue;
            aVelocities[i] = mul(sub(aPositions[i], aPrevious[i]), 1.0f / h);
        }
    }
}

} // namespace GN3d