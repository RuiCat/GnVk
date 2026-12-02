// vkVertexSlots.cpp — V1 槽环实现（move-only 自 vkDecal/vkPrecipitation 的匿名槽位逻辑）。
#include "vkVertexSlots.h"
#include "vkMemUtil.h" // V0：缓冲创建

namespace GNg {
namespace {

void releaseSlot(sVertexSlots *st, sVertexSlot &slot) {
    if(st->aDevice != VK_NULL_HANDLE) {
        if(slot.aBuffer != VK_NULL_HANDLE) vkDestroyBuffer(st->aDevice, slot.aBuffer, nullptr);
        if(slot.aMemory != VK_NULL_HANDLE) vkFreeMemory(st->aDevice, slot.aMemory, nullptr);
    }
    slot.aBuffer = VK_NULL_HANDLE;
    slot.aMemory = VK_NULL_HANDLE;
    slot.aCapacity = 0;
}

// 容量不足时按 2× 扩容；旧缓冲在新缓冲创建成功后才释放（失败保留旧状态）。
bool ensureSlotCapacity(sVertexSlots *st, sVertexSlot &slot, uint32_t vertexCount) {
    if(vertexCount <= slot.aCapacity) return true;
    uint32_t newCapacity = slot.aCapacity ? slot.aCapacity : st->aInitialCapacity;
    while(newCapacity < vertexCount) {
        if(newCapacity > 0x7FFFFFFFu) return false;
        newCapacity *= 2;
    }
    VkBuffer newBuffer = VK_NULL_HANDLE;
    VkDeviceMemory newMemory = VK_NULL_HANDLE;
    vkMemCreateBuffer(st->aDevice, st->aPhysical,
                      (VkDeviceSize)newCapacity * st->aStride, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      &newBuffer, &newMemory);
    if(newBuffer == VK_NULL_HANDLE || newMemory == VK_NULL_HANDLE) {
        if(st->aDevice != VK_NULL_HANDLE) {
            if(newBuffer != VK_NULL_HANDLE) vkDestroyBuffer(st->aDevice, newBuffer, nullptr);
            if(newMemory != VK_NULL_HANDLE) vkFreeMemory(st->aDevice, newMemory, nullptr);
        }
        return false;
    }
    releaseSlot(st, slot);
    slot.aBuffer = newBuffer;
    slot.aMemory = newMemory;
    slot.aCapacity = newCapacity;
    return true;
}

} // namespace

void vertexSlotsInit(sVertexSlots *st, VkDevice device, VkPhysicalDevice physical,
                     uint32_t stride, uint32_t initialCapacity) {
    if(!st) return;
    st->aDevice = device;
    st->aPhysical = physical;
    st->aStride = stride;
    st->aInitialCapacity = initialCapacity ? initialCapacity : 512;
}

void vertexSlotsDestroy(sVertexSlots *st) {
    if(!st) return;
    for(uint32_t i = 0; i < 4; ++i) releaseSlot(st, st->aSlots[i]);
    st->aSlotFrame = 0xFFFFFFFFu;
    st->aCallInFrame = 0;
    st->aCurrent = 0;
}

void *vertexSlotsAcquireMapped(sVertexSlots *st, uint32_t frameIndex, uint32_t vertexCount) {
    if(!st || st->aDevice == VK_NULL_HANDLE || vertexCount == 0) return nullptr;
    if(frameIndex != st->aSlotFrame) {
        st->aSlotFrame = frameIndex;
        st->aCallInFrame = 0;
    }
    const uint32_t base = (st->aSlotFrame % 2u) * 2u;
    st->aCurrent = base + (st->aCallInFrame % 2u);
    ++st->aCallInFrame;
    sVertexSlot &slot = st->aSlots[st->aCurrent];
    if(!ensureSlotCapacity(st, slot, vertexCount)) return nullptr;
    const VkDeviceSize byteSize = (VkDeviceSize)vertexCount * st->aStride;
    void *mapped = nullptr;
    if(vkMapMemory(st->aDevice, slot.aMemory, 0, byteSize, 0, &mapped) != VK_SUCCESS ||
       mapped == nullptr) {
        return nullptr;
    }
    return mapped;
}

void vertexSlotsReleaseMapped(sVertexSlots *st) {
    if(!st || st->aDevice == VK_NULL_HANDLE) return;
    sVertexSlot &slot = st->aSlots[st->aCurrent];
    if(slot.aMemory != VK_NULL_HANDLE) vkUnmapMemory(st->aDevice, slot.aMemory);
}

VkBuffer vertexSlotsCurrentBuffer(const sVertexSlots *st) {
    return st ? st->aSlots[st->aCurrent].aBuffer : VK_NULL_HANDLE;
}

} // namespace GNg
