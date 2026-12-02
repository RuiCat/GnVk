// vkDecalBinding.cpp — 贴花的引擎绑定层（V2 交叉层，VK_LAYER_SPLIT B3-3）。
// 核心在 modules/vkDecalDraw.cpp（V1，槽环/管线布局/录制）；本文件负责：
// 引擎契约翻译（sDECAL_RENDER_ITEM → 四边形展开）、管线回调（sVERTEX_LAYOUT + 固定状态）、
// 帧状态（initialized/in3DPass/currentFrame/commandBuffers）。旧接口与调用方零改动。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkDecalDraw.h"

#include <cstddef>
#include <cstdio>

namespace GNg {
namespace {

sDecalDraw gDecal;

const uint32_t kQuadOrder[6] = {0, 1, 2, 0, 2, 3};
const float kCornerX[4] = {-1.0f, 1.0f, 1.0f, -1.0f};
const float kCornerZ[4] = {-1.0f, -1.0f, 1.0f, 1.0f};

// 管线回调：vk-纯请求 → 引擎契约（固定状态与原 makePipelineDesc 逐字段一致）。
VkPipeline decalPipeCreate(const sDecalPipeReq &req, void * /*user*/) {
    GN3d::sVERTEX_LAYOUT vertexLayout;
    vertexLayout.Add(0, (uint32_t)offsetof(sDecalVertex, aPosition), VK_FORMAT_R32G32B32_SFLOAT);
    vertexLayout.Add(1, (uint32_t)offsetof(sDecalVertex, aUv), VK_FORMAT_R32G32_SFLOAT);
    vertexLayout.Add(2, (uint32_t)offsetof(sDecalVertex, aColor), VK_FORMAT_R32G32B32A32_SFLOAT);
    vertexLayout.Add(3, (uint32_t)offsetof(sDecalVertex, aKind), VK_FORMAT_R32_SFLOAT);
    vertexLayout.aStride = (uint32_t)sizeof(sDecalVertex);

    GN3d::sPIPELINE_DESC desc;
    desc.aKind = GN3d::ePIPE_GRAPHICS;
    desc.aVertexLayout = vertexLayout;
    desc.aVertSpv = req.aVertSpv;
    desc.aVertSize = req.aVertSize;
    desc.aFragSpv = req.aFragSpv;
    desc.aFragSize = req.aFragSize;
    desc.aRenderPass = req.aRenderPass;
    desc.aSubpass = 0;
    desc.aLayout = req.aLayout;
    desc.aDepthTest = true;
    desc.aDepthWrite = false;
    desc.aDepthCompare = VK_COMPARE_OP_LESS_OR_EQUAL; // 与地面共面也可通过
    desc.aDepthStencil = true;
    desc.aCullBack = false;
    desc.aFrontFace = VK_FRONT_FACE_CLOCKWISE; // 世界 CCW + Y 翻转
    desc.aBlend = GN3d::eBLEND_ALPHA;
    desc.aTopology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    desc.aSamples = req.aSamples;
    desc.aColorAttachmentCount = 1;
    desc.aDynamicViewport = false;
    desc.aDynamicScissor = false;
    desc.aViewport = req.aViewport;
    desc.aScissor = req.aScissor;
    desc.aCustomBlend = false;
    VkPipeline pipe = GN_Vk.aPipelineCache.GetOrCreate(desc);
    if(pipe == VK_NULL_HANDLE) {
        fprintf(stderr, "[GN_Vk] 贴花管线创建失败: %s\n", GN_Vk.aPipelineCache.GetLastError());
    }
    return pipe;
}

// 一条贴花写成 6 个顶点（世界 XZ 平面）。
void writeDecalQuad(sDecalVertex *out, const GN3d::sDECAL_RENDER_ITEM &item, float alphaScale) {
    const float halfSize = item.aSize * 0.5f;
    const float alpha = item.aColor[3] * alphaScale;
    for(uint32_t i = 0; i < 6; ++i) {
        const uint32_t corner = kQuadOrder[i];
        const float sx = kCornerX[corner];
        const float sz = kCornerZ[corner];
        out[i].aPosition[0] = item.aPosition[0] + sx * halfSize;
        out[i].aPosition[1] = item.aPosition[1];
        out[i].aPosition[2] = item.aPosition[2] + sz * halfSize;
        out[i].aUv[0] = sx * 0.5f + 0.5f;
        out[i].aUv[1] = sz * 0.5f + 0.5f;
        out[i].aColor[0] = item.aColor[0];
        out[i].aColor[1] = item.aColor[1];
        out[i].aColor[2] = item.aColor[2];
        out[i].aColor[3] = alpha;
        out[i].aKind = (float)item.aKind;
    }
}

} // namespace

bool GN_VkDrawDecals(const sDECAL_DRAW_PARAMS &params) {
    if(!GN_Vk.initialized || !GN_Vk.in3DPass) return false;
    if(params.aCount == 0 || params.aItems == nullptr) return false;
    if(params.aCount > 0xFFFFFFFFu / 6u) return false;
    uint32_t width = 0, height = 0;
    GN_VkGetSwapchainSize(&width, &height);
    if(gDecal.aPipeline == VK_NULL_HANDLE &&
       !decalDrawCreatePipeline(&gDecal, GN_Vk.device, GN_Vk.physicalDevice, GN_Vk.renderPass3D,
                                GN_Vk.msaaSamples, width, height, decalPipeCreate, nullptr)) {
        return false;
    }

    const uint32_t vertexCount = params.aCount * 6u;
    sDecalVertex *out = (sDecalVertex *)decalDrawBegin(&gDecal, GN_Vk.currentFrame, vertexCount);
    if(!out) return false;
    for(uint32_t i = 0; i < params.aCount; ++i) {
        writeDecalQuad(&out[i * 6u], params.aItems[i], params.aAlphaScale);
    }
    return decalDrawRecord(&gDecal, GN_Vk.commandBuffers[GN_Vk.currentFrame], params.aViewProj.m,
                           params.aAlphaScale, vertexCount);
}

void GN_VkDecalDestroy() {
    decalDrawDestroy(&gDecal);
}

// task-26：按当前 swapchainExtent 重建贴花固定视口管线（init 与 resize 共用）。
bool recreateDecalPipeline() {
    uint32_t width = 0, height = 0;
    GN_VkGetSwapchainSize(&width, &height);
    return decalDrawRecreatePipeline(&gDecal, width, height);
}

} // namespace GNg
