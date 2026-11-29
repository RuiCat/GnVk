#pragma once
#ifndef _GN_3DSOFTBODY_H_
#define _GN_3DSOFTBODY_H_
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — 通用软体（XPBD，任意三角网，CPU；P1.10）       ║
// ╚══════════════════════════════════════════════════════════╝
//
// 与 cCLOTH 的区别：布料是规则 nx×ny 网格；软体是**任意三角网**（PMX 软体、
// 不规则网格）。约束沿三角网的**唯一边**建距离约束（结构），可选弯曲约束
// （共享边的两个三角形对顶点）。同样用 XPBD（柔度 aCompliance，0=刚性）。
//
// 契约：
//   * create 复制顶点位置；索引每 3 个一组（三角形）。退化/越界三角形跳过。
//   * pinVertex 把顶点 invMass 置 0（Step 后位置不变）；可在 create 后调用。
//   * step 固定子步积分：v += gravity*h → x += v*h → XPBD 距离约束 → v=(x-xPrev)/h。
//   * 无碰撞体（v1）：软体只受重力/约束，不与外部几何碰撞。需要碰撞请用 cCLOTH。
//   * 输出指针在下一次 create/reset 前有效。
#include "GN_3Dmath.h"

#include <cstdint>
#include <vector>

namespace GN3d {

struct sSOFTBODY_DESC {
    float aMass = 0.1f;          // 每顶点质量（>0）
    float aCompliance = 0.0f;    // XPBD 柔度（>=0；0=刚性）
    int aSubsteps = 4;           // 子步数（钳 1..16）
    int aIterations = 8;         // 每子步约束迭代（钳 1..16）
    GNg::sVEC3 aGravity = {0.0f, -9.81f, 0.0f};
    float aDamping = 0.02f;      // 速度阻尼 [0,1)
    bool aBending = true;        // 是否建弯曲约束（共享边对顶点）
};

class cSOFTBODY {
  public:
    cSOFTBODY();

    bool create(const GNg::sVEC3 *positions, uint32_t vertexCount,
                const uint32_t *indices, uint32_t indexCount, const sSOFTBODY_DESC &desc);
    void reset(); // 回到 create 时的初始位置与零速度（保留 pin）
    bool isCreated() const { return !aPositions.empty(); }
    void pinVertex(uint32_t index); // 固定顶点（invMass=0）
    void step(float dt);

    uint32_t vertexCount() const { return (uint32_t)aPositions.size(); }
    uint32_t constraintCount() const { return (uint32_t)aConstraints.size(); }
    const GNg::sVEC3 *positions() const { return aPositions.empty() ? 0 : &aPositions[0]; }
    bool pinned(uint32_t index) const { return index < aInvMass.size() && aInvMass[index] <= 0.0f; }

  private:
    struct sDISTANCE {
        uint32_t aVertexA;
        uint32_t aVertexB;
        float aRestLength;
    };
    void buildConstraints(const uint32_t *indices, uint32_t indexCount);
    void integrate(float h);
    void solveConstraints(float h);

    sSOFTBODY_DESC aDesc;
    std::vector<GNg::sVEC3> aPositions;
    std::vector<GNg::sVEC3> aInitial;
    std::vector<GNg::sVEC3> aPrevious;
    std::vector<GNg::sVEC3> aVelocities;
    std::vector<float> aInvMass;
    std::vector<sDISTANCE> aConstraints;
    std::vector<float> aLambdas;
};

} // namespace GN3d
#endif // _GN_3DSOFTBODY_H_