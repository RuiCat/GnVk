// vkDecalDraw.h — V1 只依赖 vk 层：地面贴花绘制核心（槽环 + 固定视口管线 + push 录制）。
// VK_LAYER_SPLIT B3-3：自根层 vkDecal.cpp 参数化。四边形展开（消费引擎 sDECAL_RENDER_ITEM）
// 与管线契约翻译留根层 vkDecalBinding.cpp；核心只认裸顶点/float。
// 顶点布局契约（绑定层按 offsetof 建 sVERTEX_LAYOUT）：loc0 pos3 / loc1 uv2 / loc2 color4 / loc3 kind1。
#ifndef GN_VK_DECAL_DRAW_H
#define GN_VK_DECAL_DRAW_H

#include <vulkan/vulkan.h>
#include <cstdint>
#include "vkVertexSlots.h"

namespace GNg {

struct sDecalVertex {
    float aPosition[3];
    float aUv[2];
    float aColor[4];
    float aKind;
};

// vk-纯管线请求（固定状态——深度 LESS_OR_EQUAL/写关/不剔除/CW/ALPHA 混合——由绑定层按契约填）。
struct sDecalPipeReq {
    const uint32_t *aVertSpv = nullptr;
    uint32_t aVertSize = 0;
    const uint32_t *aFragSpv = nullptr;
    uint32_t aFragSize = 0;
    VkRenderPass aRenderPass = VK_NULL_HANDLE;
    VkPipelineLayout aLayout = VK_NULL_HANDLE;
    VkSampleCountFlagBits aSamples = VK_SAMPLE_COUNT_1_BIT;
    VkViewport aViewport{};
    VkRect2D aScissor{};
};
typedef VkPipeline (*fnDecalPipeCreate)(const sDecalPipeReq &req, void *user);

struct sDecalDraw {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkRenderPass aRenderPass = VK_NULL_HANDLE; // 创建时记录，resize 重建用
    VkSampleCountFlagBits aSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineLayout aPipelineLayout = VK_NULL_HANDLE;
    VkPipeline aPipeline = VK_NULL_HANDLE; // 归引擎管线缓存
    sVertexSlots aSlots;
    fnDecalPipeCreate aCreatePipe = nullptr;
    void *aPipeUser = nullptr;
};

// 惰性创建 pipelineLayout + 管线（已建则直接 true）；失败回滚布局。
bool decalDrawCreatePipeline(sDecalDraw *st, VkDevice device, VkPhysicalDevice physical,
                             VkRenderPass renderPass, VkSampleCountFlagBits samples,
                             uint32_t width, uint32_t height, fnDecalPipeCreate createPipe,
                             void *user);
// resize：按新尺寸重建管线（布局须已存在）。
bool decalDrawRecreatePipeline(sDecalDraw *st, uint32_t width, uint32_t height);
void decalDrawDestroy(sDecalDraw *st);
// 取槽 + 扩容 + 映射 vertexCount 个顶点；调用方写入后必须 decalDrawRecord 或自行解映射。
void *decalDrawBegin(sDecalDraw *st, uint32_t frameIndex, uint32_t vertexCount);
// 解映射 + 绑定管线/push/顶点缓冲 + 绘制 vertexCount 顶点。
bool decalDrawRecord(sDecalDraw *st, VkCommandBuffer cb, const float viewProj[16],
                     float alphaScale, uint32_t vertexCount);

} // namespace GNg

#endif // GN_VK_DECAL_DRAW_H
