// vkMemUtil.cpp — V0 vk 底层实现（move-only 自 modules/vkRtTemporal.cpp 匿名助手）。
#include "vkMemUtil.h"

namespace GNg {

uint32_t vkMemFindType(VkPhysicalDevice physical, uint32_t typeBits,
                       VkMemoryPropertyFlags required) {
    VkPhysicalDeviceMemoryProperties props;
    vkGetPhysicalDeviceMemoryProperties(physical, &props);
    for(uint32_t i = 0; i < props.memoryTypeCount; ++i) {
        if((typeBits & (1u << i)) &&
           (props.memoryTypes[i].propertyFlags & required) == required) {
            return i;
        }
    }
    return UINT32_MAX;
}

bool vkMemCreateBuffer(VkDevice device, VkPhysicalDevice physical, VkDeviceSize size,
                       VkBufferUsageFlags usage, VkMemoryPropertyFlags props,
                       VkBuffer *buffer, VkDeviceMemory *memory, void **mapped) {
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = size;
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if(vkCreateBuffer(device, &bci, nullptr, buffer) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, *buffer, &req);
    const uint32_t type = vkMemFindType(physical, req.memoryTypeBits, props);
    if(type == UINT32_MAX) return false;
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = type;
    if(vkAllocateMemory(device, &mai, nullptr, memory) != VK_SUCCESS) return false;
    if(vkBindBufferMemory(device, *buffer, *memory, 0) != VK_SUCCESS) return false;
    if(mapped && vkMapMemory(device, *memory, 0, size, 0, mapped) != VK_SUCCESS) return false;
    return true;
}

} // namespace GNg
