// vkPrecipDraw.h — V1 只依赖 vk 层：降水 billboard 绘制核心（槽环 + 固定视口管线 + push 录制）。
// VK_LAYER_SPLIT B3-3：自根层 vkPrecipitation.cpp 参数化。billboard 展开（消费引擎
// sPARTICLE/相机向量）与管线契约翻译留根层 vkPrecipitationBinding.cpp。
// 顶点布局契约：loc0 pos3 / loc1 uv2 / loc2 color4。
#ifndef GN_VK_PRECIP_DRAW_H
#define GN_VK_PRECIP_DRAW_H

#include <vulkan/vulkan.h>
#include <cstdint>
#include "vkVertexSlots.h"

namespace GNg {

struct sPrecipVertex {
    float aPosition[3];
    float aUv[2];
    float aColor[4];
};

struct sPrecipPipeReq {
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
typedef VkPipeline (*fnPrecipPipeCreate)(const sPrecipPipeReq &req, void *user);

struct sPrecipDraw {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkRenderPass aRenderPass = VK_NULL_HANDLE;
    VkSampleCountFlagBits aSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineLayout aPipelineLayout = VK_NULL_HANDLE;
    VkPipeline aPipeline = VK_NULL_HANDLE; // 归引擎管线缓存
    sVertexSlots aSlots;
    fnPrecipPipeCreate aCreatePipe = nullptr;
    void *aPipeUser = nullptr;
};

bool precipDrawCreatePipeline(sPrecipDraw *st, VkDevice device, VkPhysicalDevice physical,
                              VkRenderPass renderPass, VkSampleCountFlagBits samples,
                              uint32_t width, uint32_t height, fnPrecipPipeCreate createPipe,
                              void *user);
bool precipDrawRecreatePipeline(sPrecipDraw *st, uint32_t width, uint32_t height);
void precipDrawDestroy(sPrecipDraw *st);
void *precipDrawBegin(sPrecipDraw *st, uint32_t frameIndex, uint32_t vertexCount);
// push params：x = streakScale, y = alphaScale。
bool precipDrawRecord(sPrecipDraw *st, VkCommandBuffer cb, const float viewProj[16],
                      float streakScale, float alphaScale, uint32_t vertexCount);

} // namespace GNg

#endif // GN_VK_PRECIP_DRAW_H
