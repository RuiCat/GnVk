// vkDescUtil.h — V0 vk 底层：描述符集写入助手（纯 Vulkan，设备参数化）。
// VK_LAYER_SPLIT B1-2：自 vkPostProcess（UBO 绑定）与 vkAtmosphereBindings（LUT 像对）
// 抽出的通用写法；set 为空时静默跳过（与原实现一致）。
#ifndef GN_VK_DESC_UTIL_H
#define GN_VK_DESC_UTIL_H

#include <vulkan/vulkan.h>
#include <cstdint>

namespace GNg {

// 写单个缓冲描述符（UBO/SSBO 等）；set/buffer 为空时静默跳过。
void vkWriteDescriptorBuffer(VkDevice device, VkDescriptorSet set, uint32_t binding,
                             VkBuffer buffer, VkDeviceSize offset, VkDeviceSize range,
                             VkDescriptorType type);

// 写单个 combined-image-sampler；set/view 为空时静默跳过。
void vkWriteDescriptorImage(VkDevice device, VkDescriptorSet set, uint32_t binding,
                            VkSampler sampler, VkImageView view, VkImageLayout layout);

// 写连续两个 combined-image-sampler（firstBinding 与 firstBinding+1）；set 为空时静默跳过。
void vkWriteDescriptorImagePair(VkDevice device, VkDescriptorSet set, uint32_t firstBinding,
                                const VkDescriptorImageInfo *pair);

} // namespace GNg

#endif // GN_VK_DESC_UTIL_H
