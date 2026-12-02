// vkMemUtil.h — V0 vk 底层：内存类型查找 + 缓冲创建（设备参数化，纯 Vulkan）。
// VK_LAYER_SPLIT B1：自 vkRtDenoise/vkRtTemporal 的两份同名匿名助手抽公共（去重）；
// 供 V1 模块与后续参数化原语共用。失败语义与原实现一致（返回 false/UINT32_MAX）。
#ifndef GN_VK_MEM_UTIL_H
#define GN_VK_MEM_UTIL_H

#include <vulkan/vulkan.h>
#include <cstdint>

namespace GNg {

// 找满足 required 属性的内存类型索引；无匹配返回 UINT32_MAX。
uint32_t vkMemFindType(VkPhysicalDevice physical, uint32_t typeBits,
                       VkMemoryPropertyFlags required);

// 创建缓冲 + 分配绑定内存；mapped 非空时顺带 vkMapMemory（host-visible 用）。
// 任一步失败返回 false（已建资源不回滚，调用方负责销毁——与原匿名助手语义一致）。
bool vkMemCreateBuffer(VkDevice device, VkPhysicalDevice physical, VkDeviceSize size,
                       VkBufferUsageFlags usage, VkMemoryPropertyFlags props,
                       VkBuffer *buffer, VkDeviceMemory *memory, void **mapped = nullptr);

} // namespace GNg

#endif // GN_VK_MEM_UTIL_H
