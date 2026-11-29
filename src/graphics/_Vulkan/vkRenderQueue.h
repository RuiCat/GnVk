#pragma once
#ifndef _GN_VK_RENDER_QUEUE_H_
#define _GN_VK_RENDER_QUEUE_H_
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — 多层管线 GPU 层队列执行器（P4 地基）           ║
// ╚══════════════════════════════════════════════════════════╝
//
// 把 CPU 层队列（GN_RenderQueue：层掩码解析 + 层内排序）接到 GPU：逐项按解析出的
// 程序（item.aLayerProgram[layer] → material.aProgram）走 canonical 绑定路径绘制。
// 这是「同一物体多层多趟、逐层不同着色器」（R3）的执行核心。增量路径，不改现有
// GN_VkDraw3D*。v1 只支持静态 vec3 位置几何 + gn.layer / gn.layer.alt 两个内置程序。
#include "GN_3Dmath.h"
#include "GN_RenderQueue.h"

#include <vulkan/vulkan.h>

namespace GNg {

// 程序运行时：三条管线变体。程序对象（sSHADER_PROGRAM）的 aRuntime 指向它；
// 内置与外部加载程序共用此结构，于是都能经 GN_VkFlushLayer 绘制。管线归 aPipelineCache。
//   aOpaque  ：深度写开/LESS/无混合（阴影/G-Buffer/前向不透明）；
//   aOverlay ：深度写关/LESS_OR_EQUAL/无混合（描边/效果，共面叠层）；
//   aBlend   ：深度写关/LESS_OR_EQUAL/标准 alpha 混合（前向透明层）。
struct sLAYER_RUNTIME {
    VkPipeline aOpaque;
    VkPipeline aOverlay;
    VkPipeline aBlend;
};

// 在当前 3D pass 内执行某层：收集 queue 中该层可绘项（层内排序），逐项绘制。
// 返回实际绘制项数；未初始化/pass 外/未就绪返回 0。flush 不消费队列（可多层重复 flush）。
uint32_t GN_VkFlushLayer(const GN3d::sRENDER_QUEUE &queue, GN3d::eRENDER_LAYER layer,
                         const sMAT44 &viewProj);
// 显式初始化（建管线/程序对象/缓冲）；成功返回 true。首次 flush 也会自动初始化。
bool GN_VkRenderQueueInit();
// 在指定 cascade 的阴影 pass 内执行 SHADOW 层：Begin→收集→canonical 深度管线绘制→End。
// 返回绘制项数；flush 不消费队列（4 级各调一次同一队列）。lightVP 写入本级 UBO 槽。
uint32_t GN_VkFlushShadowLayer(const GN3d::sRENDER_QUEUE &queue, const sMAT44 &lightViewProj,
                               uint32_t cascadeIndex);
// 在 G-Buffer pass 内执行 GBUFFER 层（Begin3DPassDeferred→绘制→DeferredLighting）。
// 渲染项索引须 G-Buffer 正面绕序（CCW/BA）；albedo/PBR 取自材质 UBO。返回绘制项数。
uint32_t GN_VkFlushGBufferLayer(const GN3d::sRENDER_QUEUE &queue, const sMAT44 &viewProj,
                                const sVEC3 &cameraPos, const void *lightUBO, uint32_t lightUBOSize);
// P6 混排：前置 G-Buffer+DeferredLighting 已完成；在 mixedRenderPass（LOAD hdr+gDepth）
// 内执行前向层，深度测试 against G-Buffer 深度（更近覆盖、更远被遮）。返回绘制项数。
uint32_t GN_VkFlushMixedLayer(const GN3d::sRENDER_QUEUE &queue, GN3d::eRENDER_LAYER layer,
                              const sMAT44 &viewProj);
// 两个内置程序对象（aRuntime 持 VkPipeline）；供构造 sMATERIAL_INSTANCE/sRENDER_ITEM。
const GN3d::sSHADER_PROGRAM *GN_VkLayerProgram();    // gn.layer：输出 albedo
const GN3d::sSHADER_PROGRAM *GN_VkLayerAltProgram(); // gn.layer.alt：固定品红
const GN3d::sSHADER_PROGRAM *GN_VkShadowProgram();   // gn.depth：SHADOW 入口（深度专用）
const GN3d::sSHADER_PROGRAM *GN_VkGBufferProgram();  // gn.gbuffer：GBUFFER 入口（3 MRT）
// 释放执行器自有资源（管线归 aPipelineCache）。可重复调用。
void GN_VkRenderQueueShutdown();

} // namespace GNg
#endif // _GN_VK_RENDER_QUEUE_H_