// vkPrecipitationBinding.cpp — 降水的引擎绑定层（V2 交叉层，VK_LAYER_SPLIT B3-3）。
// 核心在 modules/vkPrecipDraw.cpp（V1）；本文件负责 billboard 展开（sPARTICLE/相机向量）、
// 管线契约翻译与帧状态。旧接口与调用方零改动。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkPrecipDraw.h"

#include <cmath>
#include <cstddef>
#include <cstdio>

namespace GNg {
namespace {

sPrecipDraw gPrecip;

const float kMinDirectionLengthSq = 1.0e-8f;
// 四边形四角在 (侧向, 沿速度) 上的系数：沿速度 0 = 头部（亮），1 = 尾部（淡）。
const int32_t kCornerSide[4] = {-1, 1, 1, -1};
const int32_t kCornerAlong[4] = {0, 0, 1, 1};
const uint32_t kQuadOrder[6] = {0, 1, 2, 0, 2, 3};

void makeVec(float x, float y, float z, GNg::sVEC3 &out) {
    out.x = x; out.y = y; out.z = z;
}

float lengthSq(const GNg::sVEC3 &v) {
    return v.x * v.x + v.y * v.y + v.z * v.z;
}

void crossVec(const GNg::sVEC3 &a, const GNg::sVEC3 &b, GNg::sVEC3 &out) {
    makeVec(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, out);
}

bool normalizeVec(const GNg::sVEC3 &v, GNg::sVEC3 &out) {
    const float ls = lengthSq(v);
    if(!(ls > kMinDirectionLengthSq) || !std::isfinite(ls)) return false;
    const float inv = 1.0f / std::sqrt(ls);
    makeVec(v.x * inv, v.y * inv, v.z * inv, out);
    return true;
}

VkPipeline precipPipeCreate(const sPrecipPipeReq &req, void * /*user*/) {
    GN3d::sVERTEX_LAYOUT vertexLayout;
    vertexLayout.Add(0, (uint32_t)offsetof(sPrecipVertex, aPosition), VK_FORMAT_R32G32B32_SFLOAT);
    vertexLayout.Add(1, (uint32_t)offsetof(sPrecipVertex, aUv), VK_FORMAT_R32G32_SFLOAT);
    vertexLayout.Add(2, (uint32_t)offsetof(sPrecipVertex, aColor), VK_FORMAT_R32G32B32A32_SFLOAT);
    vertexLayout.aStride = (uint32_t)sizeof(sPrecipVertex);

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
    desc.aDepthTest = true; // 与场景几何做深度比较
    desc.aDepthWrite = false; // 半透明雨雪不写深度
    desc.aDepthCompare = VK_COMPARE_OP_LESS;
    desc.aDepthStencil = true;
    desc.aCullBack = false; // billboard 双面可见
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
        fprintf(stderr, "[GN_Vk] 降水管线创建失败: %s\n", GN_Vk.aPipelineCache.GetLastError());
    }
    return pipe;
}

void writeParticleQuad(sPrecipVertex *out, const GN3d::sPARTICLE &particle,
                       const sPRECIP_DRAW_PARAMS &params, const GNg::sVEC3 &forward) {
    GNg::sVEC3 streakDir;
    if(!normalizeVec(particle.aVelocity, streakDir)) {
        streakDir = params.aCameraUp; // 静止粒子：屏幕竖直
        if(!normalizeVec(streakDir, streakDir)) makeVec(0.0f, 1.0f, 0.0f, streakDir);
    }
    GNg::sVEC3 side;
    crossVec(streakDir, forward, side);
    if(!normalizeVec(side, side)) side = params.aCameraRight; // 正对视线：退回相机右向

    const float halfWidth = particle.aSize * 0.5f;
    const float halfLength = halfWidth * params.aStreakScale;
    const float alpha = particle.aColor.w * params.aAlphaScale;
    for(uint32_t i = 0; i < 6; ++i) {
        const uint32_t corner = kQuadOrder[i];
        const float sideSign = (float)kCornerSide[corner];
        const float alongSign = 1.0f - 2.0f * (float)kCornerAlong[corner]; // 头 +1 / 尾 -1
        out[i].aPosition[0] = particle.aPosition.x + side.x * sideSign * halfWidth +
                              streakDir.x * alongSign * halfLength;
        out[i].aPosition[1] = particle.aPosition.y + side.y * sideSign * halfWidth +
                              streakDir.y * alongSign * halfLength;
        out[i].aPosition[2] = particle.aPosition.z + side.z * sideSign * halfWidth +
                              streakDir.z * alongSign * halfLength;
        out[i].aUv[0] = sideSign * 0.5f + 0.5f;
        out[i].aUv[1] = (float)kCornerAlong[corner];
        out[i].aColor[0] = particle.aColor.x;
        out[i].aColor[1] = particle.aColor.y;
        out[i].aColor[2] = particle.aColor.z;
        out[i].aColor[3] = alpha;
    }
}

} // namespace

// 在已开启的 3D pass 内提交 aCount 个 billboard；pass 外/未初始化/参数非法返回 false。
bool GN_VkDrawPrecipitation(const sPRECIP_DRAW_PARAMS &params) {
    if(!GN_Vk.initialized || !GN_Vk.in3DPass) return false;
    if(params.aCount == 0 || params.aParticles == nullptr) return false;
    if(!(params.aStreakScale > 0.0f)) return false;
    if(params.aCount > 0xFFFFFFFFu / 6u) return false; // 顶点数溢出
    uint32_t width = 0, height = 0;
    GN_VkGetSwapchainSize(&width, &height);
    if(gPrecip.aPipeline == VK_NULL_HANDLE &&
       !precipDrawCreatePipeline(&gPrecip, GN_Vk.device, GN_Vk.physicalDevice, GN_Vk.renderPass3D,
                                 GN_Vk.msaaSamples, width, height, precipPipeCreate, nullptr)) {
        return false;
    }

    GNg::sVEC3 forward;
    crossVec(params.aCameraRight, params.aCameraUp, forward);
    if(!normalizeVec(forward, forward)) makeVec(0.0f, 0.0f, -1.0f, forward);

    const uint32_t vertexCount = params.aCount * 6u;
    sPrecipVertex *out = (sPrecipVertex *)precipDrawBegin(&gPrecip, GN_Vk.currentFrame, vertexCount);
    if(!out) return false;
    for(uint32_t i = 0; i < params.aCount; ++i) {
        writeParticleQuad(&out[i * 6u], params.aParticles[i], params, forward);
    }
    return precipDrawRecord(&gPrecip, GN_Vk.commandBuffers[GN_Vk.currentFrame], params.aViewProj.m,
                            params.aStreakScale, params.aAlphaScale, vertexCount);
}

// 释放四个槽位的顶点缓冲与 pipelineLayout；可重复调用（管线归 aPipelineCache）。
void GN_VkPrecipitationDestroy() {
    precipDrawDestroy(&gPrecip);
}

// task-26：按当前 swapchainExtent 重建降水固定视口管线（init 与 resize 共用）。
bool recreatePrecipitationPipeline() {
    uint32_t width = 0, height = 0;
    GN_VkGetSwapchainSize(&width, &height);
    return precipDrawRecreatePipeline(&gPrecip, width, height);
}

} // namespace GNg
