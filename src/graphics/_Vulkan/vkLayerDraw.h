#pragma once
#ifndef _GN_VK_LAYER_DRAW_H_
#define _GN_VK_LAYER_DRAW_H_
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — 多层管线 canonical 路径最小绘制闭环（P3）      ║
// ╚══════════════════════════════════════════════════════════╝
//
// 用 canonical 绑定表（set0 场景 UBO + set1 材质 UBO）+ 128 B push constant
// 画一个中心四边形，证明「物体 → 不同着色器」的 GPU 通路（R1）。增量路径：
// 不改现有 GN_VkDraw3D*；与既有前向绘制共存于同一 3D pass。
#include "GN_3Dmath.h"

namespace GNg {

// 在 3D pass 内画 XY 平面中心四边形（[-0.5,0.5]，z=0）。albedo[4] 写入材质 UBO；
// altProgram=true 选 gn.layer.alt（固定品红），否则 gn.layer（输出 albedo）。
// 未初始化/pass 外/创建失败返回 false。
bool GN_VkLayerDrawQuad(const sMAT44 &viewProj, const sMAT44 &model, const float albedo[4],
                        bool altProgram);
// 释放本路径自有的缓冲/描述符集/布局（管线归 aPipelineCache）。可重复调用。
void GN_VkLayerDrawShutdown();

} // namespace GNg
#endif // _GN_VK_LAYER_DRAW_H_