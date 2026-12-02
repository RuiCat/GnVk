// vkParticleComputeBinding.cpp — GPU 粒子的引擎绑定层（V2 交叉层，VK_LAYER_SPLIT B3）。
// 核心在 modules/vkParticleSim.cpp（V1）；本文件持全局实例、做引擎契约校验
// （容量上限/validateParticleSimDesc）、走引擎管线缓存，并保留绘制侧接线
// （particleDrawBindBuffer/UnbindBuffer 的调用顺序与原实现逐条一致）。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkParticleSim.h"

#include <cstdio>

namespace GNg {
namespace {

sParticleSim gParticle;

// 核心 workgroup 常量与引擎契约同源（防漂移）。
static_assert(64u == GN3d::PARTICLE_GPU_WORKGROUP_SIZE, "particle workgroup size drift");

VkPipeline particlePipeCreate(const uint32_t *spv, uint32_t sizeBytes, VkPipelineLayout layout,
                              void * /*user*/) {
    GN3d::sPIPELINE_DESC desc; // 计算管线忽略图形字段
    desc.aKind = GN3d::ePIPE_COMPUTE;
    desc.aCompSpv = spv;
    desc.aCompSize = sizeBytes;
    desc.aLayout = layout;
    VkPipeline pipe = GN_Vk.aPipelineCache.GetOrCreate(desc);
    if(!pipe) {
        fprintf(stderr, "[GN_Vk] 粒子计算管线创建失败: %s\n", GN_Vk.aPipelineCache.GetLastError());
    }
    return pipe;
}

} // namespace

bool init3DParticle() {
    if(gParticle.aPipeline != VK_NULL_HANDLE) return true;
    if(!GN_Vk.device) return false; // 注意：本函数在 GN_Vk.initialized 置位之前调用
    if(!particleSimInit(&gParticle, GN_Vk.device, GN_Vk.physicalDevice, GN_Vk.descriptorPool,
                        GN_Vk.commandPool, GN_Vk.graphicsQueue, particlePipeCreate, nullptr,
                        (uint32_t)sizeof(GN3d::sGPU_PARTICLE))) {
        destroyParticle();
        return false;
    }
    return true;
}

void destroyParticle() {
    particleDrawUnbindBuffer();
    particleSimDestroy(&gParticle);
}

bool GN_VkParticleCreate(uint32_t capacity, const GN3d::sPARTICLE_SIM_DESC &sim) {
    if(!GN_Vk.device || !GN_Vk.descriptorPool) return false;
    if(gParticle.aPipeline == VK_NULL_HANDLE) return false;
    if(capacity == 0 || capacity > GN3d::PARTICLE_GPU_MAX_CAPACITY) return false;
    if(!GN3d::validateParticleSimDesc(sim)) return false;

    particleDrawUnbindBuffer(); // 先解绑绘制侧（原 releaseParticleBuffers 顺序）
    sParticleSimParams params;
    params.aGravity[0] = sim.aGravity[0];
    params.aGravity[1] = sim.aGravity[1];
    params.aGravity[2] = sim.aGravity[2];
    params.aDrag = sim.aDrag;
    if(!particleSimCreate(&gParticle, capacity, params)) {
        particleDrawUnbindBuffer();
        return false;
    }
    if(!particleDrawBindBuffer(particleSimBuffer(&gParticle), capacity)) {
        particleDrawUnbindBuffer();
        particleSimReleaseBuffers(&gParticle);
        return false;
    }
    return true;
}

bool GN_VkParticleUpload(const GN3d::sGPU_PARTICLE *particles, uint32_t count, uint32_t offset) {
    return particleSimUpload(&gParticle, particles, count, offset);
}

bool GN_VkParticleSimulate(float dt) {
    return particleSimStep(&gParticle, dt);
}

const GN3d::sGPU_PARTICLE *GN_VkParticleData(uint32_t *outCount) {
    return (const GN3d::sGPU_PARTICLE *)particleSimData(&gParticle, outCount);
}

void GN_VkParticleDestroy() {
    particleDrawUnbindBuffer();
    particleSimReleaseBuffers(&gParticle);
}

} // namespace GNg
