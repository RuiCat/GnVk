// vkClothComputeBinding.cpp — GPU 布料的引擎绑定层（V2 交叉层，VK_LAYER_SPLIT B3）。
// 核心在 modules/vkClothSim.cpp（V1，设备/步长/参数化 + compute 管线回调）；
// 本文件持全局实例、做引擎契约校验/翻译（sCLOTH_GPU_DESC/VERTEX）、走引擎管线缓存，
// 并保留绘制侧接线（destroyClothDraw 先行、clothGpu* 访问器）。旧接口与调用方零改动。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkClothSim.h"

#include <cstdio>

namespace GNg {
namespace {

sClothSim gCloth;
GN3d::sCLOTH_GPU_DESC gClothDesc = {};

// compute 管线回调：SPIR-V + 布局 → 引擎契约（与原 createClothPipelines 逐字段一致）。
VkPipeline clothPipeCreate(const uint32_t *spv, uint32_t sizeBytes, VkPipelineLayout layout,
                           void * /*user*/) {
    GN3d::sPIPELINE_DESC desc;
    desc.aKind = GN3d::ePIPE_COMPUTE;
    desc.aCompSpv = spv;
    desc.aCompSize = sizeBytes;
    desc.aLayout = layout;
    VkPipeline pipe = GN_Vk.aPipelineCache.GetOrCreate(desc);
    if(!pipe) {
        fprintf(stderr, "[GN_Vk] 布料计算管线创建失败: %s\n", GN_Vk.aPipelineCache.GetLastError());
    }
    return pipe;
}

} // namespace

bool init3DCloth() {
    if(gCloth.aPipeline != VK_NULL_HANDLE) return true;
    if(!GN_Vk.device || !GN_Vk.descriptorPool) return false; // 早于 GN_Vk.initialized 置位
    return clothSimInit(&gCloth, GN_Vk.device, GN_Vk.physicalDevice, GN_Vk.descriptorPool,
                        GN_Vk.commandPool, GN_Vk.graphicsQueue, clothPipeCreate, nullptr,
                        (uint32_t)sizeof(GN3d::sCLOTH_GPU_VERTEX));
}

void destroyCloth() {
    destroyClothDraw(); // 先释放绘制侧的描述符集/索引缓冲（引用了 A 缓冲）
    clothSimDestroy(&gCloth);
    gClothDesc = GN3d::sCLOTH_GPU_DESC();
}

bool GN_VkClothCreate(const GN3d::sCLOTH_GPU_DESC &desc) {
    if(!GN_Vk.device) return false;
    if(!GN3d::validateClothGpuDesc(desc)) return false;
    if(!init3DCloth()) return false;
    sClothSimParams params;
    params.aGravity[0] = desc.aGravity[0];
    params.aGravity[1] = desc.aGravity[1];
    params.aGravity[2] = desc.aGravity[2];
    params.aSpacing = desc.aSpacing;
    params.aDamping = desc.aDamping;
    params.aWidth = desc.aWidth;
    params.aHeight = desc.aHeight;
    params.aIterations = desc.aIterations;
    if(!clothSimCreate(&gCloth, params)) {
        gClothDesc = GN3d::sCLOTH_GPU_DESC();
        return false;
    }
    gClothDesc = desc;
    return true;
}

bool GN_VkClothUpload(const GN3d::sCLOTH_GPU_VERTEX *vertices, uint32_t count) {
    return clothSimUpload(&gCloth, vertices, count);
}

bool GN_VkClothSimulate(float dt) {
    return clothSimStep(&gCloth, dt);
}

const GN3d::sCLOTH_GPU_VERTEX *GN_VkClothData(uint32_t *outCount) {
    return (const GN3d::sCLOTH_GPU_VERTEX *)clothSimData(&gCloth, outCount);
}

VkBuffer clothGpuVertexBuffer() { return clothSimVertexBuffer(&gCloth); }

uint32_t clothGpuVertexCount() { return clothSimVertexCount(&gCloth); }

const GN3d::sCLOTH_GPU_DESC *clothGpuDesc() { return &gClothDesc; }

// 公开释放入口（GN_Vk.h）：与内部 destroyCloth 同一实现，可重复调用。
void GN_VkClothDestroy() { destroyCloth(); }

} // namespace GNg
