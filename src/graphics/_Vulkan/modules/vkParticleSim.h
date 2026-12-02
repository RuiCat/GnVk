// vkParticleSim.h — V1 只依赖 vk 层：GPU 粒子模拟核心（SSBO + UBO + compute + fence）。
// VK_LAYER_SPLIT B3：自根层 vkParticleCompute.cpp 参数化。引擎耦合反转为入参：
// 设备/池/队列、粒子步长（裸字节，不认 sGPU_PARTICLE）、模拟参数（裸 float）、
// compute 管线创建回调。容量上限/参数校验与绘制侧接线留根层 vkParticleComputeBinding.cpp。
#ifndef GN_VK_PARTICLE_SIM_H
#define GN_VK_PARTICLE_SIM_H

#include <vulkan/vulkan.h>
#include <cstdint>
#include "vkComputePipe.h"

namespace GNg {

struct sParticleSimParams {
    float aGravity[3] = {0.0f, 0.0f, 0.0f};
    float aDrag = 0.0f;
};

struct sParticleSim {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkPhysicalDevice aPhysical = VK_NULL_HANDLE;
    VkDescriptorPool aPool = VK_NULL_HANDLE;
    VkCommandPool aCmdPool = VK_NULL_HANDLE;
    VkQueue aQueue = VK_NULL_HANDLE;
    VkDescriptorSetLayout aSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout aPipelineLayout = VK_NULL_HANDLE;
    VkPipeline aPipeline = VK_NULL_HANDLE; // 归引擎管线缓存所有
    VkCommandBuffer aCmd = VK_NULL_HANDLE;
    VkFence aFence = VK_NULL_HANDLE;
    VkBuffer aBuffer = VK_NULL_HANDLE;
    VkDeviceMemory aMemory = VK_NULL_HANDLE;
    void *aMapped = nullptr;
    uint32_t aCapacity = 0;
    VkBuffer aUboBuffer = VK_NULL_HANDLE;
    VkDeviceMemory aUboMemory = VK_NULL_HANDLE;
    void *aUboMapped = nullptr;
    VkDescriptorSet aSet = VK_NULL_HANDLE;
    uint32_t aCountHint = 0;
    sParticleSimParams aParams;
    float aSimTime = 0.0f;
    uint32_t aStride = 0;
    fnComputePipeCreate aCreatePipe = nullptr;
    void *aPipeUser = nullptr;
};

bool particleSimInit(sParticleSim *st, VkDevice device, VkPhysicalDevice physical,
                     VkDescriptorPool pool, VkCommandPool cmdPool, VkQueue queue,
                     fnComputePipeCreate createPipe, void *user, uint32_t stride);
// 释放缓冲/UBO/描述符集（保留管线/fence/cmd/布局）；可重复调用。
void particleSimReleaseBuffers(sParticleSim *st);
// 全量销毁（缓冲 + fence/cmd/布局；管线置空归缓存）。
void particleSimDestroy(sParticleSim *st);
// 建粒子 SSBO（capacity*stride）+ 参数 UBO + 描述符集；先释放旧缓冲。
bool particleSimCreate(sParticleSim *st, uint32_t capacity, const sParticleSimParams &params);
bool particleSimUpload(sParticleSim *st, const void *particles, uint32_t count, uint32_t offset);
bool particleSimStep(sParticleSim *st, float dt);
void *particleSimData(sParticleSim *st, uint32_t *outCount);
VkBuffer particleSimBuffer(const sParticleSim *st);

} // namespace GNg

#endif // GN_VK_PARTICLE_SIM_H
