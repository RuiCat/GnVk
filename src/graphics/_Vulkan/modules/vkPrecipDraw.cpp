// vkPrecipDraw.cpp — V1 降水绘制核心（move-only 自根层 vkPrecipitation.cpp 的槽位/管线布局/录制逻辑）。
#include "vkPrecipDraw.h"
#include "vkSpvUtil.h" // V0：SPIR-V 读取

#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {
namespace {

// push constant：viewProj(64) + params(16)：x = streakScale, y = alphaScale。
struct sPRECIP_PUSH {
    float aViewProj[16];
    float aParams[4];
};

bool buildPipeline(sPrecipDraw *st, VkRenderPass renderPass, VkSampleCountFlagBits samples,
                   uint32_t width, uint32_t height) {
    std::vector<uint32_t> vertSpv, fragSpv;
    if(!vkLoadSpvFile("assets/shaders/precipitation.vert.spv", &vertSpv) ||
       !vkLoadSpvFile("assets/shaders/precipitation.frag.spv", &fragSpv)) {
        return false;
    }
    sPrecipPipeReq req;
    req.aVertSpv = vertSpv.data();
    req.aVertSize = (uint32_t)(vertSpv.size() * sizeof(uint32_t));
    req.aFragSpv = fragSpv.data();
    req.aFragSize = (uint32_t)(fragSpv.size() * sizeof(uint32_t));
    req.aRenderPass = renderPass;
    req.aLayout = st->aPipelineLayout;
    req.aSamples = samples;
    // 与场景一致的正高度视口：竖直方向由投影矩阵决定；负高度视口会让雨雪上下颠倒。
    req.aViewport = VkViewport{0.0f, 0.0f, (float)width, (float)height, 0.0f, 1.0f};
    req.aScissor = VkRect2D{{0, 0}, {width, height}};
    st->aPipeline = st->aCreatePipe(req, st->aPipeUser);
    return st->aPipeline != VK_NULL_HANDLE;
}

} // namespace

bool precipDrawCreatePipeline(sPrecipDraw *st, VkDevice device, VkPhysicalDevice physical,
                              VkRenderPass renderPass, VkSampleCountFlagBits samples,
                              uint32_t width, uint32_t height, fnPrecipPipeCreate createPipe,
                              void *user) {
    if(!st || device == VK_NULL_HANDLE || renderPass == VK_NULL_HANDLE || !createPipe) return false;
    if(st->aPipeline != VK_NULL_HANDLE) return true;
    st->aDevice = device;
    st->aRenderPass = renderPass;
    st->aSamples = samples;
    st->aCreatePipe = createPipe;
    st->aPipeUser = user;
    vertexSlotsInit(&st->aSlots, device, physical, (uint32_t)sizeof(sPrecipVertex), 512);

    VkPushConstantRange pushRange = {};
    pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pushRange.offset = 0;
    pushRange.size = sizeof(sPRECIP_PUSH);
    VkPipelineLayoutCreateInfo layoutInfo{}; layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 0;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;
    if(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &st->aPipelineLayout) != VK_SUCCESS) {
        st->aPipelineLayout = VK_NULL_HANDLE;
        return false;
    }
    if(!buildPipeline(st, renderPass, samples, width, height)) {
        vkDestroyPipelineLayout(device, st->aPipelineLayout, nullptr);
        st->aPipelineLayout = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

bool precipDrawRecreatePipeline(sPrecipDraw *st, uint32_t width, uint32_t height) {
    if(!st || st->aPipelineLayout == VK_NULL_HANDLE) return false;
    if(!buildPipeline(st, st->aRenderPass, st->aSamples, width, height)) {
        fprintf(stderr, "[GN_Vk] 降水管线重建失败\n");
        return false;
    }
    return true;
}

void precipDrawDestroy(sPrecipDraw *st) {
    if(!st) return;
    vertexSlotsDestroy(&st->aSlots);
    if(st->aDevice != VK_NULL_HANDLE && st->aPipelineLayout != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(st->aDevice, st->aPipelineLayout, nullptr);
    }
    st->aPipelineLayout = VK_NULL_HANDLE;
    st->aPipeline = VK_NULL_HANDLE;
}

void *precipDrawBegin(sPrecipDraw *st, uint32_t frameIndex, uint32_t vertexCount) {
    if(!st) return nullptr;
    return vertexSlotsAcquireMapped(&st->aSlots, frameIndex, vertexCount);
}

bool precipDrawRecord(sPrecipDraw *st, VkCommandBuffer cb, const float viewProj[16],
                      float streakScale, float alphaScale, uint32_t vertexCount) {
    if(!st || cb == VK_NULL_HANDLE || st->aPipeline == VK_NULL_HANDLE) return false;
    vertexSlotsReleaseMapped(&st->aSlots);
    sPRECIP_PUSH push = {};
    std::memcpy(push.aViewProj, viewProj, sizeof(push.aViewProj));
    push.aParams[0] = streakScale;
    push.aParams[1] = alphaScale;
    push.aParams[2] = 0.0f;
    push.aParams[3] = 0.0f;
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aPipeline);
    vkCmdPushConstants(cb, st->aPipelineLayout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push),
                       &push);
    VkDeviceSize offset = 0;
    VkBuffer buffer = vertexSlotsCurrentBuffer(&st->aSlots);
    vkCmdBindVertexBuffers(cb, 0, 1, &buffer, &offset);
    vkCmdDraw(cb, vertexCount, 1, 0, 0);
    return true;
}

} // namespace GNg
