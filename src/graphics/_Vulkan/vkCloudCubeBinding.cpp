// vkCloudCubeBinding.cpp — 云块的引擎绑定层（V2 交叉层，VK_LAYER_SPLIT B3-4）。
// 核心在 modules/vkCloudCubeDraw.cpp（V1）；本文件负责引擎参数翻译
// （sCLOUD_CUBE_PARAMS 的 sMAT44/sVEC3 → 裸 float）、管线契约翻译（固定状态 + 预乘 alpha
// 自定义混合 + 动态视口）与帧状态。实例布局 static_assert 钉住与引擎同源。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkCloudCubeDraw.h"

#include <cstddef>
#include <cstdio>
#include <cstring>

namespace GNg {
namespace {

sCloudCubeDraw gCloudCube;

// 核心实例布局与引擎公共契约逐字段同源（防漂移）。
static_assert(sizeof(sCloudCubeInstanceRaw) == sizeof(sCLOUD_CUBE_INSTANCE), "cloud instance size drift");
static_assert(offsetof(sCloudCubeInstanceRaw, aCenter) == offsetof(sCLOUD_CUBE_INSTANCE, aCenter), "cloud aCenter drift");
static_assert(offsetof(sCloudCubeInstanceRaw, aHalfSize) == offsetof(sCLOUD_CUBE_INSTANCE, aHalfSize), "cloud aHalfSize drift");
static_assert(offsetof(sCloudCubeInstanceRaw, aTint) == offsetof(sCLOUD_CUBE_INSTANCE, aTint), "cloud aTint drift");
static_assert(offsetof(sCloudCubeInstanceRaw, aAlpha) == offsetof(sCLOUD_CUBE_INSTANCE, aAlpha), "cloud aAlpha drift");

VkPipeline cloudCubePipeCreate(const sCloudCubePipeReq &req, void * /*user*/) {
    GN3d::sPIPELINE_DESC desc;
    desc.aKind = GN3d::ePIPE_GRAPHICS;
    desc.aVertSpv = req.aVertSpv;
    desc.aVertSize = req.aVertSize;
    desc.aFragSpv = req.aFragSpv;
    desc.aFragSize = req.aFragSize;
    desc.aVertexLayout.Clear(); // 无顶点缓冲：gl_VertexIndex / gl_InstanceIndex 展开
    desc.aVertexLayout.aStride = 0;
    desc.aRenderPass = req.aRenderPass;
    desc.aSubpass = 0;
    desc.aLayout = req.aLayout;
    desc.aDepthTest = true;
    desc.aDepthWrite = false; // 半透明云不写深度
    desc.aDepthCompare = VK_COMPARE_OP_LESS_OR_EQUAL;
    desc.aDepthStencil = true;
    // 方块只是包围盒：反转绕序 + CULL_BACK 只保留背面（远侧表面），片元据此 raymarch。
    desc.aCullBack = true;
    desc.aFrontFace = VK_FRONT_FACE_CLOCKWISE; // 世界 CCW + Y 翻转
    desc.aBlend = GN3d::eBLEND_NONE;
    desc.aTopology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    desc.aSamples = req.aSamples;
    desc.aColorAttachmentCount = 1;
    desc.aDynamicViewport = true;
    desc.aDynamicScissor = true;
    // 预乘 alpha：dst' = C + dst × (1 - a)，a = 1 - 透射率（与片元输出一致）。
    desc.aCustomBlend = true;
    desc.aBlendSrcColor = VK_BLEND_FACTOR_ONE;
    desc.aBlendDstColor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    desc.aBlendSrcAlpha = VK_BLEND_FACTOR_ONE;
    desc.aBlendDstAlpha = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    VkPipeline pipe = GN_Vk.aPipelineCache.GetOrCreate(desc);
    if(pipe == VK_NULL_HANDLE) {
        fprintf(stderr, "[GN_Vk] 立方体云管线创建失败: %s\n", GN_Vk.aPipelineCache.GetLastError());
    }
    return pipe;
}

} // namespace

bool GN_VkDrawCloudCubes(const sCLOUD_CUBE_PARAMS &params) {
    if(!GN_Vk.initialized || !GN_Vk.in3DPass) return false;
    if(params.aInstances == nullptr || params.aCount == 0 ||
       params.aCount > CLOUD_CUBE_MAX_INSTANCES) {
        return false;
    }
    if(gCloudCube.aPipeline == VK_NULL_HANDLE) {
        if(!cloudCubeCreate(&gCloudCube, GN_Vk.device, GN_Vk.physicalDevice, GN_Vk.descriptorPool,
                            GN_Vk.renderPass3D, GN_Vk.msaaSamples, cloudCubePipeCreate, nullptr)) {
            GN_VkCloudCubeDestroy();
            return false;
        }
    }
    sCloudCubeParamsRaw raw;
    std::memcpy(raw.aViewProj, params.aViewProj.m, sizeof(raw.aViewProj));
    raw.aCameraPos[0] = params.aCameraPos.x;
    raw.aCameraPos[1] = params.aCameraPos.y;
    raw.aCameraPos[2] = params.aCameraPos.z;
    raw.aSunDir[0] = params.aSunDir.x;
    raw.aSunDir[1] = params.aSunDir.y;
    raw.aSunDir[2] = params.aSunDir.z;
    raw.aSunIntensity = params.aSunIntensity;
    raw.aAmbient[0] = params.aAmbient.x;
    raw.aAmbient[1] = params.aAmbient.y;
    raw.aAmbient[2] = params.aAmbient.z;
    raw.aFogColor[0] = params.aFogColor.x;
    raw.aFogColor[1] = params.aFogColor.y;
    raw.aFogColor[2] = params.aFogColor.z;
    raw.aFogDensity = params.aFogDensity;
    raw.aBaseAltitude = params.aBaseAltitude;
    raw.aOvercast = params.aOvercast;
    raw.aInstances = reinterpret_cast<const sCloudCubeInstanceRaw *>(params.aInstances);
    raw.aCount = params.aCount;

    uint32_t width = 0, height = 0;
    GN_VkGetSwapchainSize(&width, &height);
    return cloudCubeDraw(&gCloudCube, GN_Vk.commandBuffers[GN_Vk.currentFrame], raw, width, height);
}

void GN_VkCloudCubeDestroy() {
    cloudCubeDestroy(&gCloudCube);
}

} // namespace GNg
