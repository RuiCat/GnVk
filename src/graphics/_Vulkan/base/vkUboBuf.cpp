// vkUboBuf.cpp — V0 持久 UBO 缓冲实现（语义与原 vkPostProcess 缓冲管理逐条对齐）。
#include "vkUboBuf.h"
#include "vkMemUtil.h"

#include <cstring>

namespace GNg {

bool uboBufCreate(sUboBuf *st, VkDevice device, VkPhysicalDevice physical, VkDeviceSize size) {
    if(!st || device == VK_NULL_HANDLE || size == 0) return false;
    if(st->aBuffer != VK_NULL_HANDLE) return true;
    st->aDevice = device;
    st->aPhysical = physical;
    st->aSize = size;
    vkMemCreateBuffer(device, physical, size, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      &st->aBuffer, &st->aMemory);
    if(st->aBuffer == VK_NULL_HANDLE || st->aMemory == VK_NULL_HANDLE) {
        uboBufDestroy(st);
        return false;
    }
    if(vkMapMemory(device, st->aMemory, 0, VK_WHOLE_SIZE, 0, &st->aMapped) != VK_SUCCESS) {
        st->aMapped = nullptr;
        uboBufDestroy(st);
        return false;
    }
    return true;
}

void uboBufWrite(sUboBuf *st, const void *data, VkDeviceSize size) {
    if(!st || !st->aMapped || !data || size == 0 || size > st->aSize) return;
    std::memcpy(st->aMapped, data, size);
}

void uboBufDestroy(sUboBuf *st) {
    if(!st) return;
    if(st->aMapped && st->aDevice) {
        vkUnmapMemory(st->aDevice, st->aMemory);
    }
    st->aMapped = nullptr;
    if(st->aMemory && st->aDevice) {
        vkFreeMemory(st->aDevice, st->aMemory, 0);
    }
    st->aMemory = VK_NULL_HANDLE;
    if(st->aBuffer && st->aDevice) {
        vkDestroyBuffer(st->aDevice, st->aBuffer, 0);
    }
    st->aBuffer = VK_NULL_HANDLE;
    st->aSize = 0;
}

} // namespace GNg
