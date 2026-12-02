// vkDescUtil.cpp — V0 描述符写入助手实现（move-only 自 V2 两处匿名/局部助手）。
#include "vkDescUtil.h"

namespace GNg {

void vkWriteDescriptorBuffer(VkDevice device, VkDescriptorSet set, uint32_t binding,
                             VkBuffer buffer, VkDeviceSize offset, VkDeviceSize range,
                             VkDescriptorType type) {
    if(set == VK_NULL_HANDLE || buffer == VK_NULL_HANDLE) return;
    VkDescriptorBufferInfo dbi = {buffer, offset, range};
    VkWriteDescriptorSet w{}; w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set;
    w.dstBinding = binding;
    w.descriptorType = type;
    w.descriptorCount = 1;
    w.pBufferInfo = &dbi;
    vkUpdateDescriptorSets(device, 1, &w, 0, 0);
}

void vkWriteDescriptorImage(VkDevice device, VkDescriptorSet set, uint32_t binding,
                            VkSampler sampler, VkImageView view, VkImageLayout layout) {
    if(set == VK_NULL_HANDLE || view == VK_NULL_HANDLE) return;
    VkDescriptorImageInfo ii = {sampler, view, layout};
    VkWriteDescriptorSet w{}; w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set;
    w.dstBinding = binding;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.descriptorCount = 1;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(device, 1, &w, 0, 0);
}

void vkWriteDescriptorImagePair(VkDevice device, VkDescriptorSet set, uint32_t firstBinding,
                                const VkDescriptorImageInfo *pair) {
    if(set == VK_NULL_HANDLE || !pair) return;
    VkWriteDescriptorSet w[2]{}; w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    for(int i = 0; i < 2; ++i) {
        w[i].dstSet = set;
        w[i].dstBinding = firstBinding + (uint32_t)i;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[i].descriptorCount = 1;
        w[i].pImageInfo = &pair[i];
    }
    vkUpdateDescriptorSets(device, 2, w, 0, 0);
}

} // namespace GNg
