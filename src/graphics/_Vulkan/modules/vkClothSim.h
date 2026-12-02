// vkClothSim.h — V1 只依赖 vk 层：GPU 布料模拟核心（双 SSBO 乒乓 + compute + fence）。
// VK_LAYER_SPLIT B3：自根层 vkClothCompute.cpp 参数化。引擎耦合反转为入参：
// 设备/池/队列、顶点步长（裸字节，不认 sCLOTH_GPU_VERTEX）、模拟参数（裸 float/uint，
// 不认 sCLOTH_GPU_DESC）、compute 管线创建回调（base/vkComputePipe.h）。
// 引擎 API（GN_VkCloth*）与绘制侧接线见根层 vkClothComputeBinding.cpp。
#ifndef GN_VK_CLOTH_SIM_H
#define GN_VK_CLOTH_SIM_H

#include <vulkan/vulkan.h>
#include <cstdint>
#include "vkComputePipe.h"

namespace GNg {

// 模拟参数（与引擎 sCLOTH_GPU_DESC 字段同源；绑定层负责翻译与校验）。
struct sClothSimParams {
    float aGravity[3] = {0.0f, -9.81f, 0.0f};
    float aSpacing = 0.1f;
    float aDamping = 0.0f;
    uint32_t aWidth = 0;
    uint32_t aHeight = 0;
    uint32_t aIterations = 1;
};

struct sClothSim {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkPhysicalDevice aPhysical = VK_NULL_HANDLE;
    VkDescriptorPool aPool = VK_NULL_HANDLE;
    VkCommandPool aCmdPool = VK_NULL_HANDLE;
    VkQueue aQueue = VK_NULL_HANDLE;
    VkDescriptorSetLayout aSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout aPipelineLayout = VK_NULL_HANDLE;
    VkPipeline aPipeline = VK_NULL_HANDLE; // 归引擎管线缓存所有，销毁时只置空
    VkCommandBuffer aCmd = VK_NULL_HANDLE;
    VkFence aFence = VK_NULL_HANDLE;
    VkBuffer aBuffers[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkDeviceMemory aMemories[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    void *aMapped[2] = {nullptr, nullptr};
    VkDescriptorSet aSets[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    uint32_t aVertexCount = 0;
    uint32_t aVertexStride = 0;
    sClothSimParams aParams;
    fnComputePipeCreate aCreatePipe = nullptr;
    void *aPipeUser = nullptr;
};

// 创建 set/pipeline 布局 + compute 管线（回调）+ 命令缓冲 + fence。
bool clothSimInit(sClothSim *st, VkDevice device, VkPhysicalDevice physical,
                  VkDescriptorPool pool, VkCommandPool cmdPool, VkQueue queue,
                  fnComputePipeCreate createPipe, void *user, uint32_t vertexStride);
// 释放缓冲/描述符集/fence/命令缓冲/布局（管线置空，归缓存）。可重复调用。
void clothSimDestroy(sClothSim *st);
// 按 params 建双 SSBO（w*h 顶点）+ 乒乓描述符集；先释放旧缓冲。
bool clothSimCreate(sClothSim *st, const sClothSimParams &params);
// 上传 count 个顶点（count 必须等于 w*h）到 A 缓冲。
bool clothSimUpload(sClothSim *st, const void *vertices, uint32_t count);
// 积分 + 约束迭代 + 结果归 A，提交并等 fence（2s 超时）。
bool clothSimStep(sClothSim *st, float dt);
// 只读回读 A 缓冲映射指针；outCount 可为空。
void *clothSimData(sClothSim *st, uint32_t *outCount);
VkBuffer clothSimVertexBuffer(const sClothSim *st);
uint32_t clothSimVertexCount(const sClothSim *st);

} // namespace GNg

#endif // GN_VK_CLOTH_SIM_H
