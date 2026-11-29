#pragma once
#ifndef GN_MMD_PMX_SOFTBODY_SIM_H
#define GN_MMD_PMX_SOFTBODY_SIM_H
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — PMX 软体 → 通用 XPBD 软体（P1.10）             ║
// ╚══════════════════════════════════════════════════════════╝
//
// PMX 2.1 软体原本由 Bullet btSoftBody（cluster + 空气动力学）驱动，参数极多。
// 本适配器不做 Bullet 复刻，而是把软体的**网格 + 固定点 + 质量**接到引擎通用
// XPBD 软体 cSOFTBODY：
//   * 网格 = targetMaterial 对应材质的三角网段（PMX 索引按材质分组）；
//     targetMaterial < 0 时用整个模型网格。
//   * pinVertices 逐个 pinVertex；anchors 的 relatedVertex 也一并固定。
//   * 质量取 softBody.mass（<=0 时退回默认）。
// 这是 v1 近似：cluster/空气动力学/碰撞 margin 等 Bullet 特性不在这里模拟。
#include "GN_3DsoftBody.h"
#include "pmxModel.h"

namespace mmd {

// 成功返回 true（软体已 create）；索引越界/无有效三角形返回 false。
bool buildSoftBodyFromPmx(const PmxModel &model, uint32_t softBodyIndex, GN3d::cSOFTBODY &out);

} // namespace mmd
#endif // GN_MMD_PMX_SOFTBODY_SIM_H